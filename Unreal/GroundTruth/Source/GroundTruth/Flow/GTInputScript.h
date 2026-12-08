#pragma once

// A scripted "gamepad pilot" for unattended checks (gt-input, 2026-11-10). A small text file of timed button, key and axis events is laid OVER the
// devices' raw state (FGTRawInput), so the script drives the game through exactly the path a visitor's pad and keyboard take: the flow's input
// mapper, the flight input mapper, the dead zones, the wall assist and the flight core. It is not the autopilot (that replaces the input layer).
// Plain C++, header-only, tested. The Unreal side: -GTInputScript=<file> (AGTFlowDirector), which installs the overlay in GTFillRawInput.
//
// File format (groundtruth.input_script/1), one event per line, '#' starts a comment:
//   <state> <seconds> <what> [value] [hold seconds]
//   state     Wall Choose Drop Brief Fly Scan Debrief Recap: seconds count from the start of the FIRST visit to that state; or Any: seconds since
//             the script started (real time).
//   what      a control name (PadA PadB PadX PadY PadLB PadRB PadStart PadBack PadDUp PadDDown PadDLeft PadDRight KeyEnter KeySpace KeyEsc KeyX KeyT
//             KeyW KeyA KeyS KeyD KeyUp KeyDown KeyLeft KeyRight KeyQ KeyE KeyP KeyR KeyComma KeyPeriod KeyShift KeyCtrl KeyI KeyJ KeyK KeyL KeyU KeyO KeyN KeyM): held down for the hold time
//             (default 0.15 s; the value is ignored);
//             an axis (LeftX LeftY RightX RightY LT RT): set to the value (-1..1, triggers 0..1) for the hold time (default 0.15 s);
//             shot: a screenshot named by the value (letters, digits, '_' and '-');  quit: a clean exit (every script must have one).
//   Example:  Brief 1.0 PadA      |  Fly 3.0 LeftY 1.0 3.0   (full stick up for 3 s, 3 s into the flight)  |  Fly 6.2 shot climb  |  Fly 20 quit

#include <array>
#include <cmath>
#include <cstdlib>
#include <sstream>
#include <string>
#include <vector>

#include "Flow/GTFlowSnapshot.h"
#include "Flow/GTInputLayer.h"

class FGTInputScript
{
public:
	enum class EKind : uint8_t { Control, Axis, Shot, Quit };
	enum class EAxis : uint8_t { LeftX, LeftY, RightX, RightY, LT, RT, Count };

	struct FEvent
	{
		bool bAnyState = false;
		EGTFlowState State = EGTFlowState::Wall;
		double AtSeconds = 0.0;
		double HoldSeconds = 0.15;
		EKind Kind = EKind::Control;
		EGTControl Control = EGTControl::PadA;
		EAxis Axis = EAxis::LeftX;
		double Value = 0.0;
		std::string Name;
		int Line = 0;
	};

	/** What one Advance asks the host to do. */
	struct FActions
	{
		std::vector<std::string> Shots;
		bool bQuit = false;
	};

	/** Parses the whole file. False with a message naming the line on the first error; a script without a quit line is an error. */
	bool Parse(const std::string& Text, std::string& OutError)
	{
		Events.clear();
		std::istringstream In(Text);
		std::string Line;
		int Number = 0;
		bool bHasQuit = false;
		while (std::getline(In, Line))
		{
			++Number;
			const size_t Hash = Line.find('#');
			if (Hash != std::string::npos) { Line.erase(Hash); }
			std::istringstream Words(Line);
			std::vector<std::string> W;
			for (std::string Word; Words >> Word;) { W.push_back(Word); }
			if (W.empty()) { continue; }
			FEvent E;
			E.Line = Number;
			auto Fail = [&](const std::string& Why) { OutError = "input script line " + std::to_string(Number) + ": " + Why; Events.clear(); return false; };
			if (W.size() < 3) { return Fail("expected <state> <seconds> <what> [value] [hold]"); }
			if (W[0] == "Any") { E.bAnyState = true; }
			else if (!StateFromName(W[0], E.State)) { return Fail("unknown state '" + W[0] + "'"); }
			if (!ParseNumber(W[1], E.AtSeconds) || E.AtSeconds < 0.0) { return Fail("bad time '" + W[1] + "'"); }
			const std::string& What = W[2];
			if (What == "shot")
			{
				if (W.size() < 4 || !SafeName(W[3])) { return Fail("shot needs a name of letters, digits, '_' or '-'"); }
				E.Kind = EKind::Shot;
				E.Name = W[3];
			}
			else if (What == "quit")
			{
				E.Kind = EKind::Quit;
				bHasQuit = true;
			}
			else if (AxisFromName(What, E.Axis))
			{
				E.Kind = EKind::Axis;
				if (W.size() < 4 || !ParseNumber(W[3], E.Value)) { return Fail("an axis needs a value"); }
				const bool bTrigger = E.Axis == EAxis::LT || E.Axis == EAxis::RT;
				if (E.Value < (bTrigger ? 0.0 : -1.0) || E.Value > 1.0) { return Fail("axis value out of range"); }
				if (W.size() >= 5 && (!ParseNumber(W[4], E.HoldSeconds) || E.HoldSeconds <= 0.0)) { return Fail("bad hold time"); }
			}
			else if (ControlFromName(What, E.Control))
			{
				E.Kind = EKind::Control;
				if (W.size() >= 5 && (!ParseNumber(W[4], E.HoldSeconds) || E.HoldSeconds <= 0.0)) { return Fail("bad hold time"); }
			}
			else
			{
				return Fail("unknown control, axis or command '" + What + "'");
			}
			Events.push_back(E);
		}
		if (!bHasQuit) { OutError = "input script: no quit line (every script must end the game itself)"; Events.clear(); return false; }
		Fired.assign(Events.size(), false);
		FirstSerial.fill(0);
		bSeen.fill(false);
		return true;
	}

	/**
	 * Once per frame: the flow's state, its serial (a new visit has a new serial), the seconds in that state and the seconds since the script
	 * began. Works out the held controls and axes for Overlay() and returns the one-shot actions (shots, quit) that came due.
	 */
	FActions Advance(EGTFlowState State, uint32_t Serial, double StateSeconds, double ScriptSeconds)
	{
		FActions Out;
		const size_t S = static_cast<size_t>(State);
		if (!bSeen[S]) { bSeen[S] = true; FirstSerial[S] = Serial; }
		const bool bFirstVisit = FirstSerial[S] == Serial;
		Held = FGTRawInput();
		bAxisSet.fill(false);
		for (size_t I = 0; I < Events.size(); ++I)
		{
			const FEvent& E = Events[I];
			const bool bStateMatch = E.bAnyState || (E.State == State && bFirstVisit);
			if (!bStateMatch) { continue; }
			const double T = E.bAnyState ? ScriptSeconds : StateSeconds;
			if (T < E.AtSeconds) { continue; }
			switch (E.Kind)
			{
			case EKind::Shot: if (!Fired[I]) { Fired[I] = true; Out.Shots.push_back(E.Name); } break;
			case EKind::Quit: if (!Fired[I]) { Fired[I] = true; Out.bQuit = true; } break;
			case EKind::Control: if (T < E.AtSeconds + E.HoldSeconds) { Held.Set(E.Control, true); } Fired[I] = true; break;
			case EKind::Axis:
				if (T < E.AtSeconds + E.HoldSeconds) { SetAxis(Held, E.Axis, static_cast<float>(E.Value)); bAxisSet[static_cast<size_t>(E.Axis)] = true; }
				Fired[I] = true;
				break;
			}
		}
		return Out;
	}

	/** Lays the held controls and axes of the last Advance over a raw device state (a held button is down; a scripted axis replaces the device's). */
	void Overlay(FGTRawInput& Raw) const
	{
		for (size_t I = 0; I < static_cast<size_t>(EGTControl::Count); ++I) { if (Held.Down[I]) { Raw.Down[I] = true; } }
		for (size_t A = 0; A < static_cast<size_t>(EAxis::Count); ++A)
		{
			if (bAxisSet[A]) { SetAxis(Raw, static_cast<EAxis>(A), GetAxis(Held, static_cast<EAxis>(A))); }
		}
	}

	const std::vector<FEvent>& GetEvents() const { return Events; }

	static bool ControlFromName(const std::string& Name, EGTControl& Out)
	{
		static const char* const Names[] = {"PadA", "PadB", "PadX", "PadY", "PadLB", "PadRB", "PadStart", "PadBack", "PadDUp", "PadDDown", "PadDLeft", "PadDRight",
			"KeyEnter", "KeySpace", "KeyEsc", "KeyBackspace", "KeyX", "KeyT", "KeyV", "KeyW", "KeyA", "KeyS", "KeyD", "KeyUp", "KeyDown", "KeyLeft", "KeyRight", "KeyQ", "KeyE", "KeyP", "KeyR",
			"KeyComma", "KeyPeriod", "KeyShift", "KeyCtrl", "KeyI", "KeyJ", "KeyK", "KeyL", "KeyU", "KeyO", "KeyN", "KeyM", "KeyTab",
			// ARCADE: the cabinet's controls (the Arc block of EGTControl, same order). A script presses P1's and P2's separately; they act only while the cabinet input profile is on.
			"ArcP1Up", "ArcP1Down", "ArcP1Left", "ArcP1Right", "ArcP1B1", "ArcP1B2", "ArcP1B3", "ArcP1B4", "ArcP1B5", "ArcP1B6", "ArcP1B7", "ArcP1B8", "ArcP1Start", "ArcP1Coin",
			"ArcP2Up", "ArcP2Down", "ArcP2Left", "ArcP2Right", "ArcP2B1", "ArcP2B2", "ArcP2B3", "ArcP2B4", "ArcP2B5", "ArcP2B6", "ArcP2B7", "ArcP2B8", "ArcP2Start", "ArcP2Coin",
			"ArcAdminA", "ArcAdminB"};
		static_assert(sizeof(Names) / sizeof(Names[0]) == static_cast<size_t>(EGTControl::Count), "every EGTControl needs a script name");
		for (size_t I = 0; I < static_cast<size_t>(EGTControl::Count); ++I) { if (Name == Names[I]) { Out = static_cast<EGTControl>(I); return true; } }
		return false;
	}

private:
	static bool StateFromName(const std::string& Name, EGTFlowState& Out)
	{
		for (int I = 0; I <= static_cast<int>(EGTFlowState::Recap); ++I)
		{
			if (Name == GTFlowStateName(static_cast<EGTFlowState>(I))) { Out = static_cast<EGTFlowState>(I); return true; }
		}
		return false;
	}
	static bool AxisFromName(const std::string& Name, EAxis& Out)
	{
		static const char* const Names[] = {"LeftX", "LeftY", "RightX", "RightY", "LT", "RT"};
		for (size_t I = 0; I < static_cast<size_t>(EAxis::Count); ++I) { if (Name == Names[I]) { Out = static_cast<EAxis>(I); return true; } }
		return false;
	}
	static bool ParseNumber(const std::string& Text, double& Out)
	{
		char* End = nullptr;
		Out = std::strtod(Text.c_str(), &End);
		return End && *End == 0 && !Text.empty() && std::isfinite(Out);
	}
	static bool SafeName(const std::string& Name)
	{
		if (Name.empty() || Name.size() > 48) { return false; }
		for (char C : Name) { if (!((C >= 'a' && C <= 'z') || (C >= 'A' && C <= 'Z') || (C >= '0' && C <= '9') || C == '_' || C == '-')) { return false; } }
		return true;
	}
	static void SetAxis(FGTRawInput& Raw, EAxis Axis, float V)
	{
		switch (Axis)
		{
		case EAxis::LeftX: Raw.LeftX = V; break;
		case EAxis::LeftY: Raw.LeftY = V; break;
		case EAxis::RightX: Raw.RightX = V; break;
		case EAxis::RightY: Raw.RightY = V; break;
		case EAxis::LT: Raw.LeftTrigger = V; break;
		case EAxis::RT: Raw.RightTrigger = V; break;
		case EAxis::Count: break;
		}
	}
	static float GetAxis(const FGTRawInput& Raw, EAxis Axis)
	{
		switch (Axis)
		{
		case EAxis::LeftX: return Raw.LeftX;
		case EAxis::LeftY: return Raw.LeftY;
		case EAxis::RightX: return Raw.RightX;
		case EAxis::RightY: return Raw.RightY;
		case EAxis::LT: return Raw.LeftTrigger;
		case EAxis::RT: return Raw.RightTrigger;
		case EAxis::Count: break;
		}
		return 0.0f;
	}

	std::vector<FEvent> Events;
	std::vector<bool> Fired;
	std::array<uint32_t, 10> FirstSerial{};   // one slot per EGTFlowState (Wall..Recap = 10; these were 8, so Debrief and Recap wrote past the array)
	std::array<bool, 10> bSeen{};
	FGTRawInput Held;
	std::array<bool, static_cast<size_t>(EAxis::Count)> bAxisSet{};
};
