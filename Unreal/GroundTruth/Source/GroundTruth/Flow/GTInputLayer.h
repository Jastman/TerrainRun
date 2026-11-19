#pragma once

// The booth's input layer (WS5, gt-flow): ONE action layer between the devices (gamepad, keyboard, mouse or touch through the UI's pointer
// targets) and the game. Plain C++, header-only, tested without the editor. The Unreal side only fills FGTRawInput from the player
// controller and feeds pointer actions from the UI; the autopilot, the tests and the click-through smoke test use the same layer.
//
// Parts:
//   FGTFlowInputMapper    raw devices -> the loop's button edges (FGTFlowInput): confirm, move, lens, floor, replay, back.
//   FGTFlightInputMapper  raw devices -> the pilot's stick axes (FGTPilotInput), with a short ramp on keyboard keys.
//   GTMergeFlowInput      pointer input (Flow/GTUIInputAdapter.h: a click or touch on a UI target) merged with the devices' edges.
//   FGTQuitGuard          when the game may exit: Esc in development, never in kiosk; a staff chord held 2 s in both.
//
// Gamepad names are the Xbox ones (A confirm, B back, X lens, Y radar floor, LB and RB replay, Back and Start staff-only, LS and the D-pad
// move, RT and LT the triggers). Start and Back do nothing in the game except the staff chord, so a staff member holding them never also
// starts, launches or skips anything.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

#include "Flight/GTMath.h"
#include "Flight/GTPilot.h"
#include "Flow/GTFlowController.h"

enum class EGTControl : uint8_t
{
	PadA, PadB, PadX, PadY, PadLB, PadRB, PadStart, PadBack, PadDUp, PadDDown, PadDLeft, PadDRight,
	KeyEnter, KeySpace, KeyEsc, KeyX, KeyT, KeyW, KeyA, KeyS, KeyD, KeyUp, KeyDown, KeyLeft, KeyRight, KeyQ, KeyE, KeyP, KeyR, KeyComma, KeyPeriod, KeyShift, KeyCtrl,
	KeyI, KeyJ, KeyK, KeyL, KeyU, KeyO, KeyN, KeyM,   // the TARGET ACQUISITION keys (A B X Y LB RB LT RT in that order); nothing else uses them
	Count
};

/** The state of every control this frame (digital: down or not; analog: -1..1 sticks, 0..1 triggers). */
struct FGTRawInput
{
	std::array<bool, static_cast<size_t>(EGTControl::Count)> Down{};
	float LeftX = 0.0f, LeftY = 0.0f, RightX = 0.0f, RightY = 0.0f, LeftTrigger = 0.0f, RightTrigger = 0.0f;

	bool IsDown(EGTControl C) const { return Down[static_cast<size_t>(C)]; }
	void Set(EGTControl C, bool bDown) { Down[static_cast<size_t>(C)] = bDown; }
};

// ---------------------------------------------------------------------------------------------------------------------
// Pointer (mouse and touch): the UI reports targets (UI/GTUIInput.h); Flow/GTUIInputAdapter.h turns each into an FGTFlowInput, merged here.
// ---------------------------------------------------------------------------------------------------------------------

/** Merges B into A (digital edges OR together, selections and seeks take B's when set). */
inline void GTMergeFlowInput(FGTFlowInput& A, const FGTFlowInput& B)
{
	A.bConfirm = A.bConfirm || B.bConfirm;
	A.bAnyButton = A.bAnyButton || B.bAnyButton;
	if (B.MoveX != 0) { A.MoveX = B.MoveX; }
	if (B.MoveY != 0) { A.MoveY = B.MoveY; }
	A.bToggleFloor = A.bToggleFloor || B.bToggleFloor;
	A.bCycleLens = A.bCycleLens || B.bCycleLens;
	A.bReplayPlayPause = A.bReplayPlayPause || B.bReplayPlayPause;
	A.bReplayRate = A.bReplayRate || B.bReplayRate;
	if (B.ReplayScrub != 0) { A.ReplayScrub = B.ReplayScrub; }
	A.bBack = A.bBack || B.bBack;
	A.AcqPressMask |= B.AcqPressMask;
	if (B.SelectIndex >= 0) { A.SelectIndex = B.SelectIndex; }
	if (B.ChoosePin >= 0) { A.ChoosePin = B.ChoosePin; }
	if (B.InitialsCursor >= 0) { A.InitialsCursor = B.InitialsCursor; }
	if (B.ReplaySetRate > 0) { A.ReplaySetRate = B.ReplaySetRate; }
	if (B.ReplaySeek >= 0.0) { A.ReplaySeek = B.ReplaySeek; }
}

// ---------------------------------------------------------------------------------------------------------------------
// Devices -> the loop's button edges
// ---------------------------------------------------------------------------------------------------------------------

class FGTFlowInputMapper
{
public:
	/** One frame: the edges (pressed this frame) and the held scrub. Pointer actions are merged by the caller with GTMergeFlowInput. */
	FGTFlowInput Update(const FGTRawInput& Now)
	{
		using C = EGTControl;
		FGTFlowInput In;
		auto Edge = [&](C Control) { return Now.IsDown(Control) && !Prev.IsDown(Control); };
		In.bConfirm = Edge(C::PadA) || Edge(C::KeyEnter) || Edge(C::KeySpace);
		const bool bLeft = Edge(C::PadDLeft) || Edge(C::KeyLeft) || Edge(C::KeyA);
		const bool bRight = Edge(C::PadDRight) || Edge(C::KeyRight) || Edge(C::KeyD);
		const bool bUp = Edge(C::PadDUp) || Edge(C::KeyUp) || Edge(C::KeyW);
		const bool bDown = Edge(C::PadDDown) || Edge(C::KeyDown) || Edge(C::KeyS);
		// The left stick gives one step when it crosses StickThreshold and re-arms only after it falls back under StickRelease (hysteresis: a stick
		// resting near the threshold does not chatter). Stick steps are ONLY directions: they move the Choose selection and the Debrief initials,
		// where the prompts show the stick. They never confirm, skip or wake anything (Jake, 2026-11-10: "only the keys that you see on screen").
		auto Latch = [](bool& bLatched, double V) { const bool bWas = bLatched; bLatched = bLatched ? V > StickRelease : V > StickThreshold; return bLatched && !bWas; };
		const bool bStickEdgeLeft = Latch(PrevStickLeft, -Now.LeftX), bStickEdgeRight = Latch(PrevStickRight, Now.LeftX);
		const bool bStickEdgeUp = Latch(PrevStickUp, Now.LeftY), bStickEdgeDown = Latch(PrevStickDown, -Now.LeftY);
		In.MoveX = ((bRight || bStickEdgeRight) ? 1 : 0) - ((bLeft || bStickEdgeLeft) ? 1 : 0);
		In.MoveY = ((bUp || bStickEdgeUp) ? 1 : 0) - ((bDown || bStickEdgeDown) ? 1 : 0);
		In.bToggleFloor = Edge(C::PadY) || Edge(C::KeyT);
		In.bCycleLens = Edge(C::PadX) || Edge(C::KeyX);
		In.bReplayPlayPause = Edge(C::PadLB) || Edge(C::KeyP);
		In.bReplayRate = Edge(C::PadRB) || Edge(C::KeyR);
		const bool bScrubBack = Now.LeftTrigger > 0.5f || Now.IsDown(C::KeyComma);
		const bool bScrubForward = Now.RightTrigger > 0.5f || Now.IsDown(C::KeyPeriod);
		In.ReplayScrub = (bScrubForward ? 1 : 0) - (bScrubBack ? 1 : 0);
		In.bBack = Edge(C::PadB) || Edge(C::KeyEsc);
		// bAnyButton: a BUTTON or KEY was pressed this frame (activity only: the kiosk cursor and the logs may use it). Since 2026-11-10 it advances
		// nothing: the Wall and the Recap move on only with the confirm button they show (A, Enter or Space, or a click). Stick movement is never
		// part of it, nor the staff-only buttons (Start, Back), Esc (quit in development) or the modifier keys (the staff chord, the flight keys).
		bool bAny = In.bConfirm || In.bToggleFloor || In.bCycleLens || In.bReplayPlayPause || In.bReplayRate;
		for (size_t I = 0; I < static_cast<size_t>(C::Count) && !bAny; ++I)
		{
			const C Control = static_cast<C>(I);
			if (Control == C::PadStart || Control == C::PadBack || Control == C::KeyEsc || Control == C::KeyShift || Control == C::KeyCtrl) { continue; }
			bAny = Edge(Control);
		}
		In.bAnyButton = bAny;
		// TARGET ACQUISITION presses (the flow reads them only in Acquire). Bit order is EGTAcqInput: A B X Y LB RB LT RT. Pad buttons and the keyboard keys
		// I J K L U O N M both map, whichever the visitor holds. The triggers go through FGTAcqTriggerEdge (hysteresis, one press per pull; a trigger held
		// from the flight must be released first). A stick is never an acquisition input. AcqDevice follows the last device touched, for the glyphs.
		static constexpr C PadAcq[6] = {C::PadA, C::PadB, C::PadX, C::PadY, C::PadLB, C::PadRB};
		static constexpr C KeyAcq[8] = {C::KeyI, C::KeyJ, C::KeyK, C::KeyL, C::KeyU, C::KeyO, C::KeyN, C::KeyM};
		uint32_t Mask = 0;
		for (uint32_t Bit = 0; Bit < 6; ++Bit) { if (Edge(PadAcq[Bit])) { Mask |= 1u << Bit; } }
		for (uint32_t Bit = 0; Bit < 8; ++Bit) { if (Edge(KeyAcq[Bit])) { Mask |= 1u << Bit; } }
		if (LeftTriggerEdge.Update(Now.LeftTrigger)) { Mask |= 1u << 6; LastDevice = EGTAcqDevice::Pad; }
		if (RightTriggerEdge.Update(Now.RightTrigger)) { Mask |= 1u << 7; LastDevice = EGTAcqDevice::Pad; }
		// The last pad control or key pressed is the device in use. A stick or trigger moved past a small deadzone is the pad too (a visitor flies with the
		// sticks and presses no pad button, so a key pressed earlier would otherwise leave the keyboard glyphs up). Esc and the modifier keys say nothing.
		for (size_t I = 0; I < static_cast<size_t>(C::Count); ++I)
		{
			const C Control = static_cast<C>(I);
			if (Control == C::KeyEsc || Control == C::KeyShift || Control == C::KeyCtrl) { continue; }
			if (Edge(Control)) { LastDevice = Control <= C::PadDRight ? EGTAcqDevice::Pad : EGTAcqDevice::Keyboard; }
		}
		constexpr float kPadAxisDeadzone = 0.3f;
		if (std::fabs(Now.LeftX) > kPadAxisDeadzone || std::fabs(Now.LeftY) > kPadAxisDeadzone || std::fabs(Now.RightX) > kPadAxisDeadzone || std::fabs(Now.RightY) > kPadAxisDeadzone
			|| Now.LeftTrigger > kPadAxisDeadzone || Now.RightTrigger > kPadAxisDeadzone) { LastDevice = EGTAcqDevice::Pad; }
		In.AcqPressMask = Mask;
		In.AcqDevice = LastDevice;
		Prev = Now;
		return In;
	}

private:
	static constexpr double StickThreshold = 0.6;
	static constexpr double StickRelease = 0.35;
	FGTRawInput Prev;
	FGTAcqTriggerEdge LeftTriggerEdge, RightTriggerEdge;
	EGTAcqDevice LastDevice = EGTAcqDevice::Pad;
	bool PrevStickLeft = false, PrevStickRight = false, PrevStickUp = false, PrevStickDown = false;
};

// ---------------------------------------------------------------------------------------------------------------------
// Devices -> the pilot's sticks
// ---------------------------------------------------------------------------------------------------------------------

class FGTFlightInputMapper
{
public:
	/**
	 * Gamepad and keyboard to the pilot's axes (each -1..1). The control scheme of 2026-11-10 (FLIGHT.md, UI.md; one stick never does two jobs
	 * on the HUD):
	 * Fixed wing (PETREL, HALCYON):
	 *   left stick X, A/D or Left/Right     steer (bank to turn)
	 *   left stick Y, W/S or Up/Down        climb and descend (stick up or W = climb; a climb RATE while held, the height holds on release)
	 *   RT, Shift or E                      faster (held: up to the boost speed; released: back to cruise)  -> FGTPilotInput::bAbsoluteThrottle
	 *   LT, Ctrl or Q                       slower (held: down to the slow speed, well above the stall)
	 *   right stick                         unused (a fixed wing does not yaw on its own; the left stick already turns)
	 * Multirotor (LANTERN, MOTH): left stick or WASD/arrows move and strafe; right stick X or Q/E turns; RT or Space/Shift up, LT or Ctrl down.
	 * Sticks: dead zone StickDeadZone (radial per axis, then rescaled to full range) and a mild expo. Triggers: TriggerDeadZone.
	 * Keyboard keys ramp over about a quarter second so a key press is not an instant full stick; the core rate-limits the roll-in too.
	 */
	FGTPilotInput Update(const FGTRawInput& Raw, bool bFixedWing, double DeltaSeconds)
	{
		using C = EGTControl;
		auto Key = [&](C Positive, C PositiveAlt, C Negative, C NegativeAlt) { return (Raw.IsDown(Positive) || Raw.IsDown(PositiveAlt) ? 1.0 : 0.0) - (Raw.IsDown(Negative) || Raw.IsDown(NegativeAlt) ? 1.0 : 0.0); };
		const double LX = Shape(Raw.LeftX), LY = Shape(Raw.LeftY), RX = Shape(Raw.RightX);
		const double RT = Trigger(Raw.RightTrigger), LT = Trigger(Raw.LeftTrigger);
		const double Right = Key(C::KeyD, C::KeyRight, C::KeyA, C::KeyLeft);
		FGTPilotInput In;
		if (bFixedWing)
		{
			const double Climb = Key(C::KeyW, C::KeyUp, C::KeyS, C::KeyDown);
			const double Speed = (Raw.IsDown(C::KeyShift) || Raw.IsDown(C::KeyE) ? 1.0 : 0.0) - (Raw.IsDown(C::KeyCtrl) || Raw.IsDown(C::KeyQ) ? 1.0 : 0.0);
			KeyRight = Ramp(KeyRight, Right, DeltaSeconds);
			KeyClimb = Ramp(KeyClimb, Climb, DeltaSeconds);
			KeyForward = Ramp(KeyForward, Speed, DeltaSeconds);
			In.Right = Clamp(LX + KeyRight);
			In.Yaw = 0.0;
			In.Climb = Clamp(LY + KeyClimb);
			In.Forward = Clamp(RT - LT + KeyForward);
			In.bAbsoluteThrottle = true;
		}
		else
		{
			const double Move = Key(C::KeyW, C::KeyUp, C::KeyS, C::KeyDown);
			const double Turn = Key(C::KeyE, C::KeyE, C::KeyQ, C::KeyQ);
			const double Lift = (Raw.IsDown(C::KeySpace) || Raw.IsDown(C::KeyShift) ? 1.0 : 0.0) - (Raw.IsDown(C::KeyCtrl) ? 1.0 : 0.0);
			KeyRight = Ramp(KeyRight, Right, DeltaSeconds);
			KeyForward = Ramp(KeyForward, Move, DeltaSeconds);
			KeyYaw = Ramp(KeyYaw, Turn, DeltaSeconds);
			KeyClimb = Ramp(KeyClimb, Lift, DeltaSeconds);
			In.Forward = Clamp(LY + KeyForward);
			In.Right = Clamp(LX + KeyRight);
			In.Yaw = Clamp(RX + KeyYaw);
			In.Climb = Clamp(RT - LT + KeyClimb);
		}
		return In;
	}

	void Reset() { KeyForward = KeyRight = KeyYaw = KeyClimb = 0.0; }

	/** Stick dead zone (a worn booth pad rests at up to about 0.1) and trigger dead zone. */
	static constexpr double StickDeadZone = 0.15;
	static constexpr double TriggerDeadZone = 0.06;

	/** Dead zone with the rest of the range rescaled, then a mild expo (half stick gives about 0.33, full stick 1). */
	static double Shape(double V)
	{
		const double M = std::fabs(V);
		if (!(M > StickDeadZone)) { return 0.0; }   // also NaN
		return (V < 0.0 ? -1.0 : 1.0) * std::pow(std::min((M - StickDeadZone) / (1.0 - StickDeadZone), 1.0), 1.3);
	}
	/** 0..1 trigger after its dead zone, rescaled to the full range. */
	static double Trigger(double V)
	{
		if (!(V > TriggerDeadZone)) { return 0.0; }
		return std::min((V - TriggerDeadZone) / (1.0 - TriggerDeadZone), 1.0);
	}

private:
	static double Clamp(double V) { return GT::Clamp(V, -1.0, 1.0); }
	static double Ramp(double Current, double Target, double Dt)
	{
		const double Rate = std::fabs(Target) > std::fabs(Current) ? 4.0 : 8.0;
		const double Step = Rate * (Dt > 0.0 ? Dt : 0.0);
		return Current + GT::Clamp(Target - Current, -Step, Step);
	}

	double KeyForward = 0.0, KeyRight = 0.0, KeyYaw = 0.0, KeyClimb = 0.0;
};

// ---------------------------------------------------------------------------------------------------------------------
// Quit
// ---------------------------------------------------------------------------------------------------------------------

enum class EGTQuitReason : uint8_t
{
	None,
	/** Esc pressed in development mode. */
	DevEscape,
	/** The staff chord was held for the full time (gamepad Back and Start together, or the keyboard chord Ctrl, Shift and Q). */
	StaffChord
};

/**
 * Decides when the game may exit.
 *   Development (the default): Esc exits (the caller uses the engine's exit path), and the window's own close button works (the engine's).
 *   Kiosk (the booth): Esc and every pilot control do nothing; only the staff chord exits.
 * The staff chord is held for HoldSeconds (2 s) without a break: gamepad Back and Start together, or the keyboard chord Ctrl, Shift and Q.
 * It works in both modes. No flight or loop action uses Back, Start, Ctrl+Shift+Q as a combination, and neither Back nor Start alone does anything.
 */
class FGTQuitGuard
{
public:
	bool bKiosk = false;
	double HoldSeconds = 2.0;

	EGTQuitReason Update(double DeltaSeconds, const FGTRawInput& Raw)
	{
		const bool bEscEdge = Raw.IsDown(EGTControl::KeyEsc) && !bPrevEsc;
		bPrevEsc = Raw.IsDown(EGTControl::KeyEsc);
		const bool bChord = (Raw.IsDown(EGTControl::PadBack) && Raw.IsDown(EGTControl::PadStart)) ||
			(Raw.IsDown(EGTControl::KeyCtrl) && Raw.IsDown(EGTControl::KeyShift) && Raw.IsDown(EGTControl::KeyQ));
		if (bChord) { Held += DeltaSeconds > 0.0 ? DeltaSeconds : 0.0; }
		else { Held = 0.0; bLatched = false; }
		if (!bLatched && Held >= HoldSeconds - 1.0e-9)
		{
			bLatched = true;
			return EGTQuitReason::StaffChord;
		}
		if (!bKiosk && bEscEdge) { return EGTQuitReason::DevEscape; }
		return EGTQuitReason::None;
	}

	/** Quit decision for a click on the development-mode "Esc to quit" hint: the same rule as Esc (never in kiosk mode). */
	bool AllowsUiQuit() const { return !bKiosk; }

	/** 0..1 progress of the staff chord (for a subtle indicator for staff only). */
	double GetChordProgress() const { return HoldSeconds > 0.0 ? std::min(1.0, Held / HoldSeconds) : 0.0; }

private:
	bool bPrevEsc = false;
	bool bLatched = false;
	double Held = 0.0;
};
