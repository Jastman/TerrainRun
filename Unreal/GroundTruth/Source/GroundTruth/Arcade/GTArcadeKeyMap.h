#pragma once

// TERRAIN RUN ARCADE: the cabinet's KEY MAP as data (ARCADE.md "Hardware" and Task 2). Plain C++ and header-only, no Unreal types. One row per control of the Rec Room Masters
// Xtension 2 Player controller in Keyboard mode: which keyboard key the encoder sends for it. The Unreal side (Greybox/GTRawInputUnreal.cpp) reads the keyboard through this table
// and nothing else while the cabinet profile is on, so correcting the map is an edit of this table only.
//
// >>> EVERY ROW IS UNVERIFIED (2026-12-07). <<<
// The controller has not been attached to a PC running this game. The keys below are the MAME defaults the brief EXPECTS the encoder to send; nobody has seen the unit send them.
// To verify: run the game with -GTKeyLog on the cabinet (windows\Run-ArcadeKeyLog.ps1), press every control, copy the key names it prints into the UEKey column and set bVerified
// in the same edit. Until then the glyph UI, the prompts and anything else that names a physical cap must treat this table as a guess.
//
// UEKey is Unreal's own name for the key (FKey::GetFName(), exactly what -GTKeyLog prints): "LeftControl" and "RightControl" are different keys, "One" is the 1 above the letters
// (the number pad's is "NumPadOne"), "SpaceBar", "Enter", "Escape", "Up".

#include <cstring>

#include "Arcade/GTArcadeInputFold.h"
#include "Flow/GTInputLayer.h"

namespace GTArcade
{
	struct FKeyBinding
	{
		EGTControl Control;    // the input layer's control this key drives
		int Player;            // 0 = P1 (left side), 1 = P2 (right side), -1 = shared (the admin buttons)
		const char* Role;      // what the control is on the panel
		const char* UEKey;     // Unreal's key name
		const char* Mame;      // how the MAME default is usually written
		bool bVerified;        // true only once the key has been read off the real unit
	};

	inline constexpr int kKeyMapCount = 2 * kControlsPerSide + 2;

	/** Row Index of the table, in the order of the Arc controls of EGTControl (P1's 14, P2's 14, the 2 admin buttons). Out-of-range indices clamp. */
	inline const FKeyBinding& KeyBinding(int Index)
	{
		using C = EGTControl;
		static const FKeyBinding Table[kKeyMapCount] = {
			// P1, the left side.                                                    UNVERIFIED, every row
			{C::ArcP1Up, 0, "P1 stick up", "Up", "Up arrow", false},
			{C::ArcP1Down, 0, "P1 stick down", "Down", "Down arrow", false},
			{C::ArcP1Left, 0, "P1 stick left", "Left", "Left arrow", false},
			{C::ArcP1Right, 0, "P1 stick right", "Right", "Right arrow", false},
			{C::ArcP1B1, 0, "P1 button 1", "LeftControl", "LCtrl", false},
			{C::ArcP1B2, 0, "P1 button 2", "LeftAlt", "LAlt", false},
			{C::ArcP1B3, 0, "P1 button 3", "SpaceBar", "Space", false},
			{C::ArcP1B4, 0, "P1 button 4", "LeftShift", "LShift", false},
			{C::ArcP1B5, 0, "P1 button 5", "Z", "Z", false},
			{C::ArcP1B6, 0, "P1 button 6", "X", "X", false},
			{C::ArcP1B7, 0, "P1 button 7", "C", "C", false},
			{C::ArcP1B8, 0, "P1 button 8", "V", "V", false},
			{C::ArcP1Start, 0, "P1 Start", "One", "1", false},
			{C::ArcP1Coin, 0, "P1 coin", "Five", "5", false},
			// P2, the right side.                                                   UNVERIFIED, every row
			{C::ArcP2Up, 1, "P2 stick up", "R", "R", false},
			{C::ArcP2Down, 1, "P2 stick down", "F", "F", false},
			{C::ArcP2Left, 1, "P2 stick left", "D", "D", false},
			{C::ArcP2Right, 1, "P2 stick right", "G", "G", false},
			{C::ArcP2B1, 1, "P2 button 1", "A", "A", false},
			{C::ArcP2B2, 1, "P2 button 2", "S", "S", false},
			{C::ArcP2B3, 1, "P2 button 3", "Q", "Q", false},
			{C::ArcP2B4, 1, "P2 button 4", "W", "W", false},
			{C::ArcP2B5, 1, "P2 button 5", "I", "I", false},
			{C::ArcP2B6, 1, "P2 button 6", "K", "K", false},
			{C::ArcP2B7, 1, "P2 button 7", "J", "J", false},
			{C::ArcP2B8, 1, "P2 button 8", "L", "L", false},
			{C::ArcP2Start, 1, "P2 Start", "Two", "2", false},
			{C::ArcP2Coin, 1, "P2 coin", "Six", "6", false},
			// The two admin buttons (held together for 2 s: the staff exit).        UNVERIFIED, both rows
			{C::ArcAdminA, -1, "Admin A", "Escape", "Esc", false},
			{C::ArcAdminB, -1, "Admin B", "Enter", "Enter", false},
		};
		return Table[Index < 0 ? 0 : (Index >= kKeyMapCount ? kKeyMapCount - 1 : Index)];
	}

	/** The row of a cabinet control, or nullptr for a control that is not the cabinet's. */
	inline const FKeyBinding* FindKeyBinding(EGTControl Control)
	{
		if (!IsArcadeControl(Control)) { return nullptr; }
		return &KeyBinding(static_cast<int>(Control) - static_cast<int>(EGTControl::ArcP1Up));
	}

	/** The row whose key has this Unreal name (exact, case-sensitive: the names -GTKeyLog prints), or nullptr when the table does not use the key. */
	inline const FKeyBinding* FindKeyBindingForKey(const char* UEKey)
	{
		if (!UEKey) { return nullptr; }
		for (int I = 0; I < kKeyMapCount; ++I) { if (std::strcmp(KeyBinding(I).UEKey, UEKey) == 0) { return &KeyBinding(I); } }
		return nullptr;
	}

	/** How many rows have not been read off the real unit yet. */
	inline int UnverifiedKeyCount()
	{
		int N = 0;
		for (int I = 0; I < kKeyMapCount; ++I) { if (!KeyBinding(I).bVerified) { ++N; } }
		return N;
	}

	/** True only when every row has been verified on the unit. Anything that draws a physical cap or names a key should say so while this is false. */
	inline bool KeyMapVerified() { return UnverifiedKeyCount() == 0; }
}
