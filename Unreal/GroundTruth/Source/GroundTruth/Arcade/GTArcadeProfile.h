#pragma once

// TERRAIN RUN ARCADE: the cabinet's input profile (ARCADE.md feature 2; a Rec Room Masters Xtension 2 Player controller in Keyboard mode). Plain C++ and header-only, no Unreal types
// and no input-layer types (Flow/GTInputLayer.h includes Arcade/GTArcadeInputFold.h, which includes this file). Tested in GroundTruthTests/Test_ArcadeInput.cpp.
//
// The cabinet has two sides, P1 on the left and P2 on the right. Each side is one digital 8-way stick, 8 buttons, a Start button and a coin button; two admin buttons are shared.
//   * WHICH KEY each control sends is the key-map table in Arcade/GTArcadeKeyMap.h (the expected MAME defaults; every entry UNVERIFIED until it is read off the unit with -GTKeyLog).
//   * WHAT each control does is the data in this file: the stick's fixed rates, the menu role and the flight role of each of the 8 buttons, and the staff rules.
//   * HOW it reaches the game is Arcade/GTArcadeInputFold.h (the translation into the input layer's own controls) and Arcade/GTArcadeInput.h (the per-player mapper).
//
// NOT VERIFIED (2026-12-07): the controller has never been attached to the PC this was written on. The key map, the physical order of the 8 buttons and how the rates below feel at the
// stick are all unknown. Every value here is a starting point for the first session at the cabinet, and nothing in this file has been flown by a person.

#include <array>
#include <cstdint>

/** One of the loop's eight abstract inputs, in the bit order of FGTFlowInput::AcqPressMask (EGTAcqInput): A B X Y LB RB LT RT. A side's 8 buttons map onto them one to one, so each side
 *  is a whole "pad" on the menu screens (A confirms, B goes back, Y changes the view ...) and in the finale scan (8 caps, 8 inputs). */
enum class EGTArcadePad : uint8_t { A, B, X, Y, LB, RB, LT, RT };

/** What a button does while flying. Faster and Slower are the fixed wing's boost and brake and the multirotor's climb and descend. Left and Right are the fixed wing's bounded rudder and
 *  the multirotor's turn (or its strafe when the stick turns it: FGTArcadeProfile::bMultirotorStickTurns). */
enum class EGTArcadeFlight : uint8_t { None, Faster, Slower, Left, Right };

struct FGTArcadeProfile
{
	// ---- The 8-way stick. It is digital (on a gate or centred), so it flies through the ramped key path of FGTFlightInputMapper with FIXED rates, in stick units per second
	// (1.0 = centre to full deflection in one second). Attack is toward a larger deflection, release toward a smaller one. UNTUNED: chosen on paper, never felt at the stick.
	double BankAttackPerSecond = 4.0;      // steer (and the multirotor's strafe): full command 0.25 s after the stick reaches the gate
	double BankReleasePerSecond = 8.0;     // centred again 0.125 s after it is let go
	double PitchAttackPerSecond = 3.0;     // pitch (and the multirotor's forward and back): full command after 0.33 s, softer than the bank so a tap is a small correction
	double PitchReleasePerSecond = 8.0;
	/** A diagonal never exceeds unit deflection: with two directions held each axis commands 0.71 (not 1 and 1), and the pair stays inside the unit circle while the ramps cross. */
	bool bUnitCircleDiagonal = true;
	/** Fixed wing: pull the stick back (toward the player) to climb and push it forward to dive, the way a yoke works (the default for sticks since 2026-11-30). False: up climbs.
	 *  The stick flies through the key path, so the player setting "pitch keys inverted" (development settings menu) turns whichever is chosen here around once more. */
	bool bYokePitch = true;
	/** Multirotor (LANTERN). False: the stick moves and strafes and the Left / Right buttons turn (the booth keyboard's scheme: WASD and Q E). True: the stick's left and right TURN
	 *  and the Left / Right buttons strafe. Open decision for the first session at the cabinet. */
	bool bMultirotorStickTurns = false;

	// ---- The 8 buttons of one side; index 0 is button 1. Both sides use the same roles.
	/** Menus and the finale scan: button 1 confirms (A), button 2 goes back (B), then X, Y (the view), LB, RB, LT, RT. The order is also the scan's bit order, so any permutation
	 *  still gives every cap exactly one of the eight scan inputs. */
	std::array<EGTArcadePad, 8> MenuButtons = {EGTArcadePad::A, EGTArcadePad::B, EGTArcadePad::X, EGTArcadePad::Y, EGTArcadePad::LB, EGTArcadePad::RB, EGTArcadePad::LT, EGTArcadePad::RT};
	/** Flight: button 1 is faster (boost, or the multirotor's climb), button 2 slower (brake, or descend), buttons 5 and 6 are left and right (rudder, or the multirotor's turn).
	 *  Button 4 changes the view through its menu role (Y); the rest do nothing in flight. Which caps these are on the panel is NOT known yet. */
	std::array<EGTArcadeFlight, 8> FlightButtons = {EGTArcadeFlight::Faster, EGTArcadeFlight::Slower, EGTArcadeFlight::None, EGTArcadeFlight::None,
		EGTArcadeFlight::Left, EGTArcadeFlight::Right, EGTArcadeFlight::None, EGTArcadeFlight::None};
	/** A side's Start button also confirms on the menu screens. It always counts as a start press on the Wall, and the per-player mapper reports it on its own (1P or 2P, joining). */
	bool bStartConfirms = true;
};

namespace GTArcade
{
	/** The arcade build reads its devices through the cabinet profile (the Unreal side: GTFillRawInput sets FGTRawInput::bArcadeProfile; -GTInputProfile=booth turns it off and gives
	 *  the booth's plain keyboard back for development). The gamepad works in both. */
	inline constexpr bool kInputProfile = true;

	/** Staff exit: both admin buttons held this long, without a break (the same 2 s as the booth's chord, FGTQuitGuard::HoldSeconds). */
	inline constexpr double kStaffChordSeconds = 2.0;
	/** Esc never quits while the cabinet profile is on: Esc is (expected to be) one of the two admin buttons, in reach of every player. */
	inline constexpr bool kEscQuits = false;

	inline constexpr int kPlayers = 2;          // P1 = 0 (left side), P2 = 1 (right side)
	inline constexpr int kButtonsPerSide = 8;

	/** The live profile (one for the game; the defaults above). Game thread only. Tests that change it put it back. */
	inline FGTArcadeProfile& Profile()
	{
		static FGTArcadeProfile P;
		return P;
	}

	/** Which button (0..7) of a side carries a menu / scan input, or -1 when the table gives it to none (a broken table: the tests check the default is a permutation). */
	inline int ButtonForPad(const FGTArcadeProfile& P, EGTArcadePad Input)
	{
		for (int I = 0; I < kButtonsPerSide; ++I) { if (P.MenuButtons[static_cast<size_t>(I)] == Input) { return I; } }
		return -1;
	}

	/** Which button (0..7) of a side carries a flight role, or -1 when none does. */
	inline int ButtonForFlight(const FGTArcadeProfile& P, EGTArcadeFlight Role)
	{
		if (Role == EGTArcadeFlight::None) { return -1; }
		for (int I = 0; I < kButtonsPerSide; ++I) { if (P.FlightButtons[static_cast<size_t>(I)] == Role) { return I; } }
		return -1;
	}
}
