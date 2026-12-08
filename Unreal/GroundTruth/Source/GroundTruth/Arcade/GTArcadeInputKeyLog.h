#pragma once

// TERRAIN RUN ARCADE: the key logger's model (ARCADE.md hardware note and task 2: "verify the real key map on the unit first"). Plain C++ and header-only, no Unreal types. The
// Unreal side (Arcade/GTArcadeInputKeyLogSubsystem.cpp, started with -GTKeyLog) feeds it every raw key event and draws it. Tested in GroundTruthTests/Test_ArcadeInput.cpp.
//
// It keeps every different key in the order it was FIRST pressed (press the cabinet's controls in the order of the key-map table and the list is the table's key column), which
// keys are held now and for how long. One key held for ExitHoldSeconds ends the session: no key is reserved for leaving, because no key of the cabinet is known yet.

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include "Arcade/GTArcadeKeyMap.h"

struct FGTKeyLogKey
{
	std::string Name;            // Unreal's key name (FKey::GetFName): "LeftControl", "SpaceBar", "One", "Gamepad_FaceButton_Bottom" ...
	int Presses = 0;             // presses (the device's auto-repeat does not count)
	int Repeats = 0;             // auto-repeat events while held
	bool bHeld = false;
	double HeldSeconds = 0.0;    // this press, while held
	uint64_t PressSerial = 0;    // when this press began, against the other keys
	bool bAxis = false;          // an analog axis or the pointer ("MouseX", "Gamepad_LeftX"): "held" while it is off centre or moving; it can never end the session
};

class FGTArcadeKeyLog
{
public:
	static constexpr double ExitHoldSeconds = 3.0;
	static constexpr size_t MaxKeys = 120;   // more different keys than any cabinet has; a later new key is still reported by Down() but not kept

	/** A key-down event. True for a new press; false for a repeat (the device's flag while the key is held, or a second down without an up). bAxis: an analog axis or the
	 *  pointer leaving its rest (a trackball rolled for 3 s must not end the session). */
	bool Down(const std::string& Name, bool bRepeat, bool bAxis = false)
	{
		FGTKeyLogKey* K = Find(Name, true);
		if (!K) { return !bRepeat; }
		if (bAxis) { K->bAxis = true; }
		if (K->bHeld) { ++K->Repeats; return false; }
		K->bHeld = true;
		K->HeldSeconds = 0.0;
		K->PressSerial = ++Serial;
		++K->Presses;
		return true;
	}

	/** A key-up event. A key that was never seen going down (held before the logger started) is ignored. */
	void Up(const std::string& Name)
	{
		if (FGTKeyLogKey* K = Find(Name, false)) { K->bHeld = false; K->HeldSeconds = 0.0; }
	}

	/** The window lost the keyboard: the key-up events will not arrive, so nothing is held any more. */
	void ReleaseAll()
	{
		for (FGTKeyLogKey& K : Keys) { K.bHeld = false; K.HeldSeconds = 0.0; }
	}

	/** Once per frame. True exactly once: when some key (never an axis) has been held for ExitHoldSeconds without a break (GetExitKey says which). */
	bool Tick(double DeltaSeconds)
	{
		const double Dt = DeltaSeconds > 0.0 ? DeltaSeconds : 0.0;
		bool bReached = false;
		for (FGTKeyLogKey& K : Keys)
		{
			if (!K.bHeld) { continue; }
			K.HeldSeconds += Dt;
			if (!K.bAxis && !bExit && K.HeldSeconds >= ExitHoldSeconds - 1.0e-9) { bExit = true; ExitKey = K.Name; bReached = true; }
		}
		return bReached;
	}

	bool IsHeld(const std::string& Name) const
	{
		const FGTKeyLogKey* K = FindConst(Name.c_str());
		return K && K->bHeld;
	}

	/** Every different key, in the order first pressed. */
	const std::vector<FGTKeyLogKey>& GetKeys() const { return Keys; }
	bool HasExited() const { return bExit; }
	const std::string& GetExitKey() const { return ExitKey; }

	int HeldCount() const
	{
		int N = 0;
		for (const FGTKeyLogKey& K : Keys) { if (K.bHeld) { ++N; } }
		return N;
	}

	/** The keys held now, in the order they went down: "LeftControl + LeftAlt + Z". Empty when none is. */
	std::string HeldText(const char* Separator = " + ") const
	{
		std::vector<const FGTKeyLogKey*> Held;
		for (const FGTKeyLogKey& K : Keys) { if (K.bHeld) { Held.push_back(&K); } }
		for (size_t I = 1; I < Held.size(); ++I)   // a handful of keys: insertion sort by press order
		{
			const FGTKeyLogKey* V = Held[I];
			size_t J = I;
			for (; J > 0 && Held[J - 1]->PressSerial > V->PressSerial; --J) { Held[J] = Held[J - 1]; }
			Held[J] = V;
		}
		std::string Out;
		for (const FGTKeyLogKey* K : Held) { if (!Out.empty()) { Out += Separator; } Out += K->Name; }
		return Out;
	}

	/** 0..1: how far the longest-held key is toward ending the session (an axis does not count). */
	double ExitProgress() const
	{
		double Longest = 0.0;
		for (const FGTKeyLogKey& K : Keys) { if (K.bHeld && !K.bAxis && K.HeldSeconds > Longest) { Longest = K.HeldSeconds; } }
		return Longest >= ExitHoldSeconds ? 1.0 : Longest / ExitHoldSeconds;
	}

	/** What the key-map table (Arcade/GTArcadeKeyMap.h) expects this key to be ("P1 button 1"), or "" when the table does not use the key. */
	static std::string Role(const std::string& Name)
	{
		const GTArcade::FKeyBinding* B = GTArcade::FindKeyBindingForKey(Name.c_str());
		return B ? std::string(B->Role) : std::string();
	}

	/** One event as a log line: "GTKEYLOG down LeftAlt  vk 164  char 0  held LeftControl + LeftAlt  table P1 button 2 (UNVERIFIED)". What is "down" or "up" ("axis" and "rest"
	 *  for an axis); call it after Down() or Up() so the held list includes the event. "table" is the control the key-map table EXPECTS that key to be, not the control that
	 *  was pressed: the logger cannot know which control sent a key. */
	std::string EventLine(const char* What, const std::string& Name, int KeyCode, int CharCode) const
	{
		const GTArcade::FKeyBinding* B = GTArcade::FindKeyBindingForKey(Name.c_str());
		const std::string Held = HeldText();
		std::string Out = std::string("GTKEYLOG ") + What + " " + Name + "  vk " + std::to_string(KeyCode) + "  char " + std::to_string(CharCode) + "  held " + (Held.empty() ? std::string("-") : Held) + "  table ";
		if (B) { Out += std::string(B->Role) + (B->bVerified ? " (verified)" : " (UNVERIFIED)"); }
		else { Out += "-"; }
		return Out;
	}

	/** The session as log lines: the keys in the order first pressed, then the key-map table row by row (pressed or not), then the pressed keys the table does not use. */
	std::vector<std::string> Report() const
	{
		std::vector<std::string> Lines;
		char Buf[256];
		std::snprintf(Buf, sizeof(Buf), "GTKEYLOG summary: %d different key(s), in the order first pressed", static_cast<int>(Keys.size()));
		Lines.push_back(Buf);
		for (size_t I = 0; I < Keys.size(); ++I)
		{
			const std::string R = Role(Keys[I].Name);
			std::snprintf(Buf, sizeof(Buf), "GTKEYLOG   %2d  %-28s presses %-3d table: %s", static_cast<int>(I + 1), Keys[I].Name.c_str(), Keys[I].Presses, R.empty() ? "-" : R.c_str());
			Lines.push_back(Buf);
		}
		std::snprintf(Buf, sizeof(Buf), "GTKEYLOG key-map table check (Arcade/GTArcadeKeyMap.h, %d of %d rows UNVERIFIED): was the expected key of each row pressed?", GTArcade::UnverifiedKeyCount(), GTArcade::kKeyMapCount);
		Lines.push_back(Buf);
		for (int I = 0; I < GTArcade::kKeyMapCount; ++I)
		{
			const GTArcade::FKeyBinding& B = GTArcade::KeyBinding(I);
			const FGTKeyLogKey* K = FindConst(B.UEKey);
			std::snprintf(Buf, sizeof(Buf), "GTKEYLOG   %-16s expects %-14s %s", B.Role, B.UEKey, (K && K->Presses > 0) ? "pressed" : "NOT pressed");
			Lines.push_back(Buf);
		}
		std::string Others;
		for (const FGTKeyLogKey& K : Keys) { if (!GTArcade::FindKeyBindingForKey(K.Name.c_str())) { if (!Others.empty()) { Others += ", "; } Others += K.Name; } }
		Lines.push_back("GTKEYLOG keys pressed that the table does not use: " + (Others.empty() ? std::string("none") : Others));
		return Lines;
	}

private:
	FGTKeyLogKey* Find(const std::string& Name, bool bAdd)
	{
		for (FGTKeyLogKey& K : Keys) { if (K.Name == Name) { return &K; } }
		if (!bAdd || Name.empty() || Keys.size() >= MaxKeys) { return nullptr; }
		Keys.emplace_back();
		Keys.back().Name = Name;
		return &Keys.back();
	}
	const FGTKeyLogKey* FindConst(const char* Name) const
	{
		for (const FGTKeyLogKey& K : Keys) { if (K.Name == Name) { return &K; } }
		return nullptr;
	}

	std::vector<FGTKeyLogKey> Keys;
	uint64_t Serial = 0;
	bool bExit = false;
	std::string ExitKey;
};
