// TERRAIN RUN ARCADE input (ARCADE.md feature 2 and task 2): the cabinet's key-map table and profile (Arcade/GTArcadeKeyMap.h, GTArcadeProfile.h), the translation of each side of the
// cabinet into the booth's input layer (Arcade/GTArcadeInputFold.h, the seams in Flow/GTInputLayer.h), the per-player mapper (Arcade/GTArcadeInput.h), the staff exit and the key
// logger's model (Arcade/GTArcadeInputKeyLog.h). Everything here injects FGTRawInput: the real controller has never been attached, so which KEY each control sends is not tested
// anywhere (the table is the expected MAME defaults, every row UNVERIFIED). The booth (FGTRawInput::bArcadeProfile false) must come out of every test here exactly as it went in.
#include <algorithm>
#include <cmath>
#include <set>
#include <string>
#include <vector>

#include "Arcade/GTArcadeInput.h"
#include "Arcade/GTArcadeInputFold.h"
#include "Arcade/GTArcadeInputKeyLog.h"
#include "Arcade/GTArcadeKeyMap.h"
#include "Arcade/GTArcadeProfile.h"
#include "Flight/GTFlightRun.h"
#include "Flow/GTFlowController.h"
#include "Flow/GTInputLayer.h"
#include "Flow/GTInputScript.h"
#include "GTTestHarness.h"
#include "GTTestSupport.h"
#include "Scoring/GTRandom.h"

namespace
{
	using C = EGTControl;
	using namespace GTTest;
	constexpr double kAIDt = 1.0 / 60.0;

	/** A frame read through the cabinet profile, with these controls down. */
	FGTRawInput GTAICab(std::initializer_list<EGTControl> Controls = {})
	{
		FGTRawInput R;
		R.bArcadeProfile = true;
		for (EGTControl K : Controls) { R.Set(K, true); }
		return R;
	}
	/** The same controls without the profile: what the booth build would see if something set them. */
	FGTRawInput GTAIBooth(std::initializer_list<EGTControl> Controls = {})
	{
		FGTRawInput R = GTAICab(Controls);
		R.bArcadeProfile = false;
		return R;
	}
	EGTControl GTAIStick(int Player, int Direction) { return GTArcade::SideControl(Player, Direction); }                  // GTArcade::SideUp ...
	EGTControl GTAIButton(int Player, int Number) { return GTArcade::ButtonControl(Player, Number - 1); }                 // Number 1..8
	EGTControl GTAIStart(int Player) { return GTArcade::SideControl(Player, GTArcade::SideStart); }
	EGTControl GTAICoin(int Player) { return GTArcade::SideControl(Player, GTArcade::SideCoin); }

	/** One press: a frame with nothing down, then a frame with Down; the edges of the second. */
	FGTFlowInput GTAIPress(FGTFlowInputMapper& M, const FGTRawInput& Down)
	{
		M.Update(GTAICab());
		return M.Update(Down);
	}

	bool GTAIFlowEmpty(const FGTFlowInput& In)
	{
		return !In.bConfirm && !In.bAnyButton && !In.bStartPress && In.MoveX == 0 && In.MoveY == 0 && !In.bToggleFloor && !In.bToggleCamera && !In.bCycleLens && !In.bReplayPlayPause
			&& !In.bReplayRate && In.ReplayScrub == 0 && !In.bBack && !In.bOpenSettings && In.AcqPressMask == 0 && In.InitialsHoldY == 0 && !In.bAttractInterrupt;
	}
	bool GTAIPilotZero(const FGTPilotInput& P) { return P.Forward == 0.0 && P.Right == 0.0 && P.Climb == 0.0 && P.Yaw == 0.0 && P.LookX == 0.0 && P.LookY == 0.0 && !P.bMultirotorBoost; }

	/** Holds a raw state for a number of 60 Hz frames; the last pilot input. */
	FGTPilotInput GTAIFly(FGTFlightInputMapper& M, const FGTRawInput& Raw, bool bFixedWing, int Frames)
	{
		FGTPilotInput In;
		for (int I = 0; I < Frames; ++I) { In = M.Update(Raw, bFixedWing, kAIDt); }
		return In;
	}

	/** Puts the live profile back when a test that changes it ends. */
	struct FGTAIProfileGuard
	{
		FGTArcadeProfile Saved = GTArcade::Profile();
		~FGTAIProfileGuard() { GTArcade::Profile() = Saved; }
	};

	EGTQuitReason GTAIHold(FGTQuitGuard& G, const FGTRawInput& Raw, double Seconds, double* OutAt = nullptr)
	{
		double T = 0.0;
		for (int I = 0; I < static_cast<int>(Seconds * 60.0 + 0.5); ++I)
		{
			T += kAIDt;
			const EGTQuitReason R = G.Update(kAIDt, Raw);
			if (R != EGTQuitReason::None) { if (OutAt) { *OutAt = T; } return R; }
		}
		return EGTQuitReason::None;
	}

	/** The 8-way stick of one side as a raw frame: X -1 left, +1 right; Y +1 up (away from the player), -1 down. */
	void GTAISetStick(FGTRawInput& R, int Player, int X, int Y)
	{
		R.Set(GTAIStick(Player, GTArcade::SideLeft), X < 0);
		R.Set(GTAIStick(Player, GTArcade::SideRight), X > 0);
		R.Set(GTAIStick(Player, GTArcade::SideUp), Y > 0);
		R.Set(GTAIStick(Player, GTArcade::SideDown), Y < 0);
	}
}

// ---------------------------------------------------------------------------------------------------------------------
// The table and the profile
// ---------------------------------------------------------------------------------------------------------------------

GT_TEST(arcade_input_key_map_is_the_expected_mame_defaults_and_every_row_is_unverified)
{
	GT_CHECK_EQ(GTArcade::kKeyMapCount, 30);
	std::set<std::string> Keys;
	for (int I = 0; I < GTArcade::kKeyMapCount; ++I)
	{
		const GTArcade::FKeyBinding& B = GTArcade::KeyBinding(I);
		GT_CHECK_MSG(static_cast<int>(B.Control) == static_cast<int>(C::ArcP1Up) + I, "row %d is not in the order of the Arc controls", I);
		GT_CHECK_MSG(B.Player == GTArcade::PlayerOfControl(B.Control), "row %d (%s) names the wrong side", I, B.Role);
		GT_CHECK_MSG(B.UEKey && B.UEKey[0] && B.Mame && B.Mame[0] && B.Role && B.Role[0], "row %d has an empty field", I);
		GT_CHECK_MSG(Keys.insert(B.UEKey).second, "key %s is bound twice", B.UEKey);
		// The controller has never been attached to this game: no row may claim otherwise until someone has read the unit with -GTKeyLog.
		GT_CHECK_MSG(!B.bVerified, "row %d (%s) claims to be verified", I, B.Role);
		GT_CHECK(GTArcade::FindKeyBinding(B.Control) == &B && GTArcade::FindKeyBindingForKey(B.UEKey) == &B);
	}
	GT_CHECK_EQ(GTArcade::UnverifiedKeyCount(), 30);
	GT_CHECK(!GTArcade::KeyMapVerified());
	// ARCADE.md, "Hardware": the MAME defaults the unit is EXPECTED to send in Keyboard mode.
	struct FExpect { EGTControl Control; const char* Key; };
	const FExpect Expect[] = {
		{C::ArcP1Up, "Up"}, {C::ArcP1Down, "Down"}, {C::ArcP1Left, "Left"}, {C::ArcP1Right, "Right"},
		{C::ArcP1B1, "LeftControl"}, {C::ArcP1B2, "LeftAlt"}, {C::ArcP1B3, "SpaceBar"}, {C::ArcP1B4, "LeftShift"}, {C::ArcP1B5, "Z"}, {C::ArcP1B6, "X"}, {C::ArcP1B7, "C"}, {C::ArcP1B8, "V"},
		{C::ArcP1Start, "One"}, {C::ArcP1Coin, "Five"},
		{C::ArcP2Up, "R"}, {C::ArcP2Down, "F"}, {C::ArcP2Left, "D"}, {C::ArcP2Right, "G"},
		{C::ArcP2B1, "A"}, {C::ArcP2B2, "S"}, {C::ArcP2B3, "Q"}, {C::ArcP2B4, "W"}, {C::ArcP2B5, "I"}, {C::ArcP2B6, "K"}, {C::ArcP2B7, "J"}, {C::ArcP2B8, "L"},
		{C::ArcP2Start, "Two"}, {C::ArcP2Coin, "Six"},
		{C::ArcAdminA, "Escape"}, {C::ArcAdminB, "Enter"}};
	GT_CHECK_EQ(sizeof(Expect) / sizeof(Expect[0]), 30);
	for (const FExpect& E : Expect)
	{
		const GTArcade::FKeyBinding* B = GTArcade::FindKeyBinding(E.Control);
		GT_CHECK_MSG(B && std::string(B->UEKey) == E.Key, "control %d should be the key %s", static_cast<int>(E.Control), E.Key);
	}
	// Left and right modifiers are different keys, names are exact, and a control that is not the cabinet's has no row.
	GT_CHECK(GTArcade::FindKeyBindingForKey("LeftControl") && !GTArcade::FindKeyBindingForKey("RightControl") && !GTArcade::FindKeyBindingForKey("RightAlt") && !GTArcade::FindKeyBindingForKey("RightShift"));
	GT_CHECK(!GTArcade::FindKeyBindingForKey("leftcontrol") && !GTArcade::FindKeyBindingForKey("") && !GTArcade::FindKeyBindingForKey(nullptr) && !GTArcade::FindKeyBindingForKey("NumPadOne"));
	GT_CHECK(!GTArcade::FindKeyBinding(C::PadA) && !GTArcade::FindKeyBinding(C::KeyTab) && !GTArcade::FindKeyBinding(C::Count));
	GT_CHECK(GTArcade::KeyBinding(-5).Control == C::ArcP1Up && GTArcade::KeyBinding(999).Control == C::ArcAdminB);   // out of range clamps, never reads outside the table
}

GT_TEST(arcade_input_profile_gives_each_side_a_whole_pad_and_holds_the_staff_rules)
{
	const FGTArcadeProfile P;
	// The 8 buttons are a permutation of the 8 menu and scan inputs: every cap has exactly one.
	uint32_t Seen = 0;
	for (int B = 0; B < GTArcade::kButtonsPerSide; ++B) { Seen |= 1u << static_cast<int>(P.MenuButtons[static_cast<size_t>(B)]); }
	GT_CHECK_EQ(Seen, 0xFFu);
	GT_CHECK_EQ(GTArcade::ButtonForPad(P, EGTArcadePad::A), 0);     // button 1 confirms
	GT_CHECK_EQ(GTArcade::ButtonForPad(P, EGTArcadePad::B), 1);     // button 2 goes back
	for (int I = 0; I < 8; ++I) { GT_CHECK(GTArcade::ButtonForPad(P, static_cast<EGTArcadePad>(I)) >= 0); }
	// Flight: each role sits on one button, and no two roles share one.
	GT_CHECK_EQ(GTArcade::ButtonForFlight(P, EGTArcadeFlight::Faster), 0);
	GT_CHECK_EQ(GTArcade::ButtonForFlight(P, EGTArcadeFlight::Slower), 1);
	GT_CHECK_EQ(GTArcade::ButtonForFlight(P, EGTArcadeFlight::Left), 4);
	GT_CHECK_EQ(GTArcade::ButtonForFlight(P, EGTArcadeFlight::Right), 5);
	GT_CHECK_EQ(GTArcade::ButtonForFlight(P, EGTArcadeFlight::None), -1);
	for (EGTArcadeFlight Role : {EGTArcadeFlight::Faster, EGTArcadeFlight::Slower, EGTArcadeFlight::Left, EGTArcadeFlight::Right})
	{
		int Count = 0;
		for (int B = 0; B < 8; ++B) { if (P.FlightButtons[static_cast<size_t>(B)] == Role) { ++Count; } }
		GT_CHECK_EQ(Count, 1);
	}
	// The stick's rates are fixed constants, never instant (a rate of 60 or more would be full deflection in one frame).
	for (double Rate : {P.BankAttackPerSecond, P.BankReleasePerSecond, P.PitchAttackPerSecond, P.PitchReleasePerSecond}) { GT_CHECK_RANGE(Rate, 1.0, 20.0); }
	GT_CHECK(P.bUnitCircleDiagonal && P.bYokePitch);
	const FGTDigitalStick S = GTArcade::DigitalStick();
	GT_CHECK(S.BankAttack == GTArcade::Profile().BankAttackPerSecond && S.BankRelease == GTArcade::Profile().BankReleasePerSecond && S.PitchAttack == GTArcade::Profile().PitchAttackPerSecond
		&& S.PitchRelease == GTArcade::Profile().PitchReleasePerSecond && S.bUnitCircle == GTArcade::Profile().bUnitCircleDiagonal);
	// The booth's own rates did not move: the keyboard still ramps at 7 and 8 without a unit circle.
	const FGTDigitalStick Booth;
	GT_CHECK(Booth.BankAttack == 7.0 && Booth.BankRelease == 8.0 && Booth.PitchAttack == 7.0 && Booth.PitchRelease == 8.0 && !Booth.bUnitCircle);
	// Staff: 2 s, the same as the booth's chord; Esc is not a way out; the arcade build reads the cabinet profile.
	GT_CHECK(GTArcade::kStaffChordSeconds == 2.0 && GTArcade::kStaffChordSeconds == FGTQuitGuard().HoldSeconds);
	GT_CHECK(!GTArcade::kEscQuits && GTArcade::kInputProfile);
	GT_CHECK(GTArcade::kPlayers == 2 && GTArcade::kButtonsPerSide == 8 && GTArcade::kControlsPerSide == 14);
	// The block layout the translation relies on.
	GT_CHECK(GTArcade::SideControl(0, GTArcade::SideUp) == C::ArcP1Up && GTArcade::SideControl(1, GTArcade::SideUp) == C::ArcP2Up);
	GT_CHECK(GTArcade::ButtonControl(0, 0) == C::ArcP1B1 && GTArcade::ButtonControl(0, 7) == C::ArcP1B8 && GTArcade::ButtonControl(1, 0) == C::ArcP2B1 && GTArcade::ButtonControl(1, 7) == C::ArcP2B8);
	GT_CHECK(GTArcade::SideControl(0, GTArcade::SideStart) == C::ArcP1Start && GTArcade::SideControl(1, GTArcade::SideCoin) == C::ArcP2Coin);
	GT_CHECK(GTArcade::PlayerOfControl(C::ArcP1B3) == 0 && GTArcade::PlayerOfControl(C::ArcP2Start) == 1 && GTArcade::PlayerOfControl(C::ArcAdminA) == -1 && GTArcade::PlayerOfControl(C::PadA) == -1);
	GT_CHECK(GTArcade::IsArcadeControl(C::ArcP1Up) && GTArcade::IsArcadeControl(C::ArcAdminB) && !GTArcade::IsArcadeControl(C::KeyTab) && !GTArcade::IsArcadeControl(C::Count));
}

// ---------------------------------------------------------------------------------------------------------------------
// Menus and the finale scan, per side
// ---------------------------------------------------------------------------------------------------------------------

GT_TEST(arcade_input_each_side_works_the_menus_through_the_booth_mapper)
{
	for (int P = 0; P < 2; ++P)
	{
		// The stick: one step per push, never a repeat, never a confirm or a start press.
		struct FDir { int Direction; int X, Y; };
		const FDir Dirs[] = {{GTArcade::SideLeft, -1, 0}, {GTArcade::SideRight, 1, 0}, {GTArcade::SideUp, 0, 1}, {GTArcade::SideDown, 0, -1}};
		for (const FDir& D : Dirs)
		{
			FGTFlowInputMapper M;
			const FGTFlowInput In = GTAIPress(M, GTAICab({GTAIStick(P, D.Direction)}));
			GT_CHECK_MSG(In.MoveX == D.X && In.MoveY == D.Y, "P%d stick direction %d moved (%d, %d)", P + 1, D.Direction, In.MoveX, In.MoveY);
			GT_CHECK(!In.bConfirm && !In.bBack && !In.bStartPress);
			const FGTFlowInput Held = M.Update(GTAICab({GTAIStick(P, D.Direction)}));
			GT_CHECK(Held.MoveX == 0 && Held.MoveY == 0);                       // an edge, not a repeat
			GT_CHECK_EQ(Held.InitialsHoldY, D.Y);                               // but the held up or down is reported for the initials
		}
		// The 8 buttons are the pad's A B X Y LB RB LT RT.
		FGTFlowInputMapper M;
		FGTFlowInput In = GTAIPress(M, GTAICab({GTAIButton(P, 1)}));
		GT_CHECK(In.bConfirm && In.bAnyButton && !In.bBack);
		GT_CHECK(!M.Update(GTAICab({GTAIButton(P, 1)})).bConfirm);              // held: one confirm
		In = GTAIPress(M, GTAICab({GTAIButton(P, 2)}));
		GT_CHECK(In.bBack && !In.bConfirm);
		In = GTAIPress(M, GTAICab({GTAIButton(P, 3)}));
		GT_CHECK(In.bCycleLens && !In.bConfirm && !In.bBack);
		In = GTAIPress(M, GTAICab({GTAIButton(P, 4)}));
		GT_CHECK(In.bToggleFloor && In.bToggleCamera);                          // the view, as the pad's Y
		In = GTAIPress(M, GTAICab({GTAIButton(P, 5)}));
		GT_CHECK(In.bReplayPlayPause);
		In = GTAIPress(M, GTAICab({GTAIButton(P, 6)}));
		GT_CHECK(In.bReplayRate);
		In = GTAIPress(M, GTAICab({GTAIButton(P, 7)}));
		GT_CHECK(In.ReplayScrub == -1 && In.bAnyButton && !In.bConfirm);
		GT_CHECK(M.Update(GTAICab({GTAIButton(P, 7)})).ReplayScrub == -1);      // the scrub is held, not an edge
		In = GTAIPress(M, GTAICab({GTAIButton(P, 8)}));
		GT_CHECK(In.ReplayScrub == 1);
		GT_CHECK(GTAIFlowEmpty(GTAIPress(M, GTAICab({GTAIStart(P)}))));
		GT_CHECK(GTAIFlowEmpty(GTAIPress(M, GTAICab({GTAICoin(P)}))));
		// No single control opens Settings.
		for (int Offset = 0; Offset < GTArcade::kControlsPerSide; ++Offset) { GT_CHECK(!GTAIPress(M, GTAICab({GTArcade::SideControl(P, Offset)})).bOpenSettings); }
	}
}

GT_TEST(arcade_input_each_button_is_exactly_one_scan_input_once_per_push)
{
	const FGTArcadeProfile& P = GTArcade::Profile();
	for (int Side = 0; Side < 2; ++Side)
	{
		uint32_t All = 0;
		for (int B = 1; B <= 8; ++B)
		{
			FGTFlowInputMapper M;
			const uint32_t Mask = GTAIPress(M, GTAICab({GTAIButton(Side, B)})).AcqPressMask;
			GT_CHECK_MSG(Mask == (1u << static_cast<int>(P.MenuButtons[static_cast<size_t>(B - 1)])), "P%d button %d gave the scan mask %u", Side + 1, B, Mask);
			All |= Mask;
			GT_CHECK_EQ(M.Update(GTAICab({GTAIButton(Side, B)})).AcqPressMask, 0);             // held: no second press
			M.Update(GTAICab());
			GT_CHECK_EQ(M.Update(GTAICab({GTAIButton(Side, B)})).AcqPressMask, Mask);          // released and pushed again: one more
		}
		GT_CHECK_EQ(All, 0xFFu);
		// Start and the coin button are never scan inputs.
		for (int Offset : {GTArcade::SideStart, GTArcade::SideCoin})
		{
			FGTFlowInputMapper M;
			GT_CHECK_EQ(GTAIPress(M, GTAICab({GTArcade::SideControl(Side, Offset)})).AcqPressMask, 0);
		}
	}
	// Two different buttons in the same frame are two inputs; the same input from both sides in one frame is one.
	FGTFlowInputMapper M;
	GT_CHECK_EQ(GTAIPress(M, GTAICab({C::ArcP1B1, C::ArcP1B7})).AcqPressMask, (1u << 0) | (1u << 6));
	GT_CHECK_EQ(GTAIPress(M, GTAICab({C::ArcP1B3, C::ArcP2B3})).AcqPressMask, 1u << 2);
}

GT_TEST(arcade_input_each_side_scans_cardinals_independently_and_rejects_diagonals)
{
	FGTArcadeInputMapper M;
	auto Sample = [&M](const FGTRawInput& Raw) { return M.Update(Raw, 1.0 / 60.0, true, true); };
	for (int Side = 0; Side < 2; ++Side)
	{
		for (int Dir = GTArcade::SideUp; Dir <= GTArcade::SideRight; ++Dir)
		{
			const FGTRawInput Raw = GTAICab({GTAIStick(Side, Dir)});
			const auto In = Sample(Raw);
			GT_CHECK_EQ(In.Player[Side].Flow.AcqPressMask, 1u << (GTAcqButtonPool + Dir));
			GT_CHECK_EQ(In.Player[1 - Side].Flow.AcqPressMask, 0u);
			GT_CHECK_EQ(Sample(Raw).Player[Side].Flow.AcqPressMask, 0u);
			Sample(GTAICab());
		}
	}
	const auto Mixed = Sample(GTAICab({C::ArcP1Up, C::ArcP1Right, C::ArcP2Down}));
	GT_CHECK_EQ(Mixed.Player[0].Flow.AcqPressMask, 0u);
	GT_CHECK_EQ(Mixed.Player[1].Flow.AcqPressMask, 1u << static_cast<int>(EGTAcqInput::Down));
	GT_CHECK_EQ(Sample(GTAICab({C::ArcP1Right})).Player[0].Flow.AcqPressMask, 0u); // rolling off the diagonal is not a new press
	Sample(GTAICab());
	GT_CHECK_EQ(Sample(GTAICab({C::ArcP1Right, C::ArcP1B1})).Player[0].Flow.AcqPressMask,
		(1u << static_cast<int>(EGTAcqInput::Right)) | (1u << static_cast<int>(EGTAcqInput::A)));

	FGTFlowInputMapper Shared; // the director's finale accepts either side of the cabinet
	GT_CHECK_EQ(GTAIPress(Shared, GTAICab({C::ArcP1Up})).AcqPressMask, 1u << static_cast<int>(EGTAcqInput::Up));
	GT_CHECK_EQ(GTAIPress(Shared, GTAICab({C::ArcP2Down})).AcqPressMask, 1u << static_cast<int>(EGTAcqInput::Down));
}

GT_TEST(arcade_input_scan_gamepad_and_keyboard_require_neutral_between_directions)
{
	FGTFlowInputMapper M;
	M.bAcqDirections = true;
	FGTRawInput Raw;
	Raw.LeftX = 0.7f;
	Raw.LeftY = 0.7f;
	GT_CHECK_EQ(M.Update(Raw).AcqPressMask, 0u);
	Raw.LeftY = 0.0f;
	GT_CHECK_EQ(M.Update(Raw).AcqPressMask, 0u);
	Raw.LeftX = 0.0f;
	M.Update(Raw);
	Raw.LeftX = -0.8f;
	Raw.LeftY = 0.4f;
	GT_CHECK_EQ(M.Update(Raw).AcqPressMask, 1u << static_cast<int>(EGTAcqInput::Left));
	Raw.LeftX = -0.5f;
	GT_CHECK_EQ(M.Update(Raw).AcqPressMask, 0u);
	Raw.LeftX = -0.8f;
	GT_CHECK_EQ(M.Update(Raw).AcqPressMask, 0u);
	Raw = FGTRawInput();
	M.Update(Raw);
	Raw.Set(C::PadDUp, true);
	GT_CHECK_EQ(M.Update(Raw).AcqPressMask, 1u << static_cast<int>(EGTAcqInput::Up));
	Raw.Set(C::PadDUp, false);
	Raw.Set(C::KeyDown, true);
	GT_CHECK_EQ(M.Update(Raw).AcqPressMask, 0u);
	M.Update(FGTRawInput());
	GT_CHECK_EQ(M.Update(Raw).AcqPressMask, 1u << static_cast<int>(EGTAcqInput::Down));
}

GT_TEST(arcade_input_admin_buttons_alone_do_nothing_and_the_cabinet_reads_as_the_pad)
{
	// One admin button, or both, never confirms, backs out, moves, starts or presses a scan input: they are the staff exit and nothing else.
	for (const FGTRawInput& Raw : {GTAICab({C::ArcAdminA}), GTAICab({C::ArcAdminB}), GTAICab({C::ArcAdminA, C::ArcAdminB})})
	{
		FGTFlowInputMapper M;
		GT_CHECK(GTAIFlowEmpty(GTAIPress(M, Raw)));
		FGTFlightInputMapper F;
		GT_CHECK(GTAIPilotZero(GTAIFly(F, Raw, true, 60)) && GTAIPilotZero(GTAIFly(F, Raw, false, 60)));
	}
	// The scan glyphs: a side's buttons stand for the pad's inputs, so any cabinet control (Start too) leaves the pad as the device in use.
	for (EGTControl Control : {C::ArcP1Start, C::ArcP2Start, C::ArcP1B7, C::ArcP2B8, C::ArcP1Left, C::ArcP2Coin, C::ArcP1B1})
	{
		FGTFlowInputMapper M;
		M.Update(GTAICab({C::KeyEnter}));                                                       // a scripted booth key first: the keyboard
		GT_CHECK(M.Update(GTAICab()).AcqDevice == EGTAcqDevice::Keyboard);
		GT_CHECK_MSG(M.Update(GTAICab({Control})).AcqDevice == EGTAcqDevice::Pad, "control %d left the keyboard glyphs up", static_cast<int>(Control));
		GT_CHECK(M.Update(GTAICab()).AcqDevice == EGTAcqDevice::Pad);                           // and it stays after the release
	}
}

GT_TEST(arcade_input_only_button_one_of_either_side_starts_the_wall)
{
	auto Wall = []()
	{
		FGTFlowController F;
		F.Config.bModeSelect = true;
		F.SetFinishedAircraft({EGTAircraftId::Petrel, EGTAircraftId::Halcyon});
		F.Reset();
		const FGTFlowHostStatus Host;
		F.Tick(1.0, FGTFlowInput(), Host);   // past the Wall guard
		return F;
	};
	const FGTFlowHostStatus Host;
	for (int P = 0; P < 2; ++P)
	{
		for (int Offset = 0; Offset < GTArcade::kControlsPerSide; ++Offset)
		{
			FGTFlowController F = Wall();
			FGTFlowInputMapper M;                                                               // the single-player game's mapper: both sides
			F.Tick(kAIDt, GTAIPress(M, GTAICab({GTArcade::SideControl(P, Offset)})), Host);
			const bool bConfirm = Offset == GTArcade::SideButton1;
			GT_CHECK_MSG((F.GetState() != EGTFlowState::Wall) == bConfirm, "P%d control %d must %sstart", P + 1, Offset, bConfirm ? "" : "not ");
		}
	}
	for (EGTControl Admin : {C::ArcAdminA, C::ArcAdminB})
	{
		FGTFlowController F = Wall();
		FGTFlowInputMapper M;
		F.Tick(kAIDt, GTAIPress(M, GTAICab({Admin})), Host);
		GT_CHECK(F.GetState() == EGTFlowState::Wall);
	}
}

// ---------------------------------------------------------------------------------------------------------------------
// The per-player mapper
// ---------------------------------------------------------------------------------------------------------------------

GT_TEST(arcade_input_per_player_mapper_keeps_p1_and_p2_apart)
{
	// Every control of one side, one at a time, held for half a second: the OTHER side's flow input stays empty and its pilot input stays zero on every frame, for both aircraft kinds.
	for (int P = 0; P < 2; ++P)
	{
		const int Other = 1 - P;
		for (int Offset = 0; Offset < GTArcade::kControlsPerSide; ++Offset)
		{
			for (bool bFixedWing : {true, false})
			{
				FGTArcadeInputMapper Mapper;
				Mapper.Update(GTAICab(), kAIDt, bFixedWing, bFixedWing);
				bool bOwnSawIt = false, bOtherQuiet = true;
				for (int Frame = 0; Frame < 30; ++Frame)
				{
					const FGTArcadeInputFrame F = Mapper.Update(GTAICab({GTArcade::SideControl(P, Offset)}), kAIDt, bFixedWing, bFixedWing);
					const FGTArcadePlayerInput& Own = F.Player[P];
					const FGTArcadePlayerInput& Idle = F.Player[Other];
					bOwnSawIt = bOwnSawIt || !GTAIFlowEmpty(Own.Flow) || !GTAIPilotZero(Own.Pilot) || Own.bStartPressed || Own.bCoinPressed;
					bOtherQuiet = bOtherQuiet && GTAIFlowEmpty(Idle.Flow) && GTAIPilotZero(Idle.Pilot) && !Idle.bStartPressed && !Idle.bCoinPressed && !Idle.bAnyDown
						&& Idle.StickX == 0 && Idle.StickY == 0 && Idle.ButtonsDown == 0;
					GT_CHECK(Own.bAnyDown);
				}
				GT_CHECK_MSG(bOwnSawIt, "P%d control %d did nothing for its own side", P + 1, Offset);
				GT_CHECK_MSG(bOtherQuiet, "P%d control %d reached P%d", P + 1, Offset, Other + 1);
			}
		}
	}
	// Both sides at once: each gets its own, at the same time. P1 confirms and steers right; P2 goes back and pulls the stick back (climb, the yoke).
	FGTArcadeInputMapper Mapper;
	Mapper.Update(GTAICab(), kAIDt, true, true);
	FGTArcadeInputFrame F = Mapper.Update(GTAICab({C::ArcP1B1, C::ArcP1Right, C::ArcP2B2, C::ArcP2Down}), kAIDt, true, true);
	GT_CHECK(F.Player[0].Flow.bConfirm && !F.Player[0].Flow.bBack && F.Player[0].Flow.MoveX == 1 && F.Player[0].Flow.MoveY == 0);
	GT_CHECK(F.Player[1].Flow.bBack && !F.Player[1].Flow.bConfirm && F.Player[1].Flow.MoveY == -1 && F.Player[1].Flow.MoveX == 0);
	GT_CHECK(F.Player[0].StickX == 1 && F.Player[0].StickY == 0 && F.Player[1].StickX == 0 && F.Player[1].StickY == -1);
	GT_CHECK_EQ(F.Player[0].ButtonsDown, 0x01);
	GT_CHECK_EQ(F.Player[1].ButtonsDown, 0x02);
	for (int I = 0; I < 60; ++I) { F = Mapper.Update(GTAICab({C::ArcP1B1, C::ArcP1Right, C::ArcP2B2, C::ArcP2Down}), kAIDt, true, true); }
	GT_CHECK_NEAR(F.Player[0].Pilot.Right, 1.0, 1e-12); GT_CHECK_NEAR(F.Player[0].Pilot.Climb, 0.0, 1e-12); GT_CHECK_NEAR(F.Player[0].Pilot.Forward, 1.0, 1e-12);    // button 1: faster
	GT_CHECK_NEAR(F.Player[1].Pilot.Right, 0.0, 1e-12); GT_CHECK_NEAR(F.Player[1].Pilot.Climb, 1.0, 1e-12); GT_CHECK_NEAR(F.Player[1].Pilot.Forward, -1.0, 1e-12);   // button 2: slower
	// The two sides can fly different kinds of aircraft: P1 a wing, P2 a multirotor (stick up is forward there).
	FGTArcadeInputMapper Mixed;
	for (int I = 0; I < 60; ++I) { F = Mixed.Update(GTAICab({C::ArcP1Up, C::ArcP2Up}), kAIDt, true, false); }
	GT_CHECK_NEAR(F.Player[0].Pilot.Climb, -1.0, 1e-12); GT_CHECK_NEAR(F.Player[0].Pilot.Forward, 0.0, 1e-12);     // yoke: forward dives
	GT_CHECK_NEAR(F.Player[1].Pilot.Forward, 1.0, 1e-12); GT_CHECK_NEAR(F.Player[1].Pilot.Climb, 0.0, 1e-12);
	// Start and coin are reported per side, as edges.
	FGTArcadeInputMapper Starts;
	Starts.Update(GTAICab(), kAIDt, true, true);
	F = Starts.Update(GTAICab({C::ArcP2Start}), kAIDt, true, true);
	GT_CHECK(F.Player[1].bStartPressed && !F.Player[0].bStartPressed && !F.Player[1].bCoinPressed);
	F = Starts.Update(GTAICab({C::ArcP2Start, C::ArcP1Coin}), kAIDt, true, true);
	GT_CHECK(!F.Player[1].bStartPressed && F.Player[0].bCoinPressed && !F.Player[0].bStartPressed);                 // P2's Start is held: no second edge
	F = Starts.Update(GTAICab({C::ArcP1Start}), kAIDt, true, true);
	GT_CHECK(F.Player[0].bStartPressed && !F.Player[1].bStartPressed);
	// A new run for one side centres that side's stick ramps and leaves the other's alone.
	FGTArcadeInputMapper Reset;
	for (int I = 0; I < 60; ++I) { F = Reset.Update(GTAICab({C::ArcP1Right, C::ArcP2Right}), kAIDt, true, true); }
	Reset.ResetFlight(0);
	F = Reset.Update(GTAICab(), kAIDt, true, true);
	GT_CHECK_NEAR(F.Player[0].Pilot.Right, 0.0, 1e-12);
	GT_CHECK(F.Player[1].Pilot.Right > 0.5);
}

GT_TEST(arcade_input_development_devices_belong_to_p1_unless_asked)
{
	// The gamepad (and scripted booth keys) beside the cabinet: P1 by default, never P2.
	FGTRawInput Pad = GTAICab({C::PadA});
	Pad.LeftX = 1.0f;
	FGTArcadeInputMapper Mapper;
	Mapper.Update(GTAICab(), kAIDt, true, true);
	FGTArcadeInputFrame F = Mapper.Update(Pad, kAIDt, true, true);
	GT_CHECK(F.Player[0].Flow.bConfirm && F.Player[0].Flow.MoveX == 1 && F.Player[0].Pilot.Right > 0.9);
	GT_CHECK(GTAIFlowEmpty(F.Player[1].Flow) && GTAIPilotZero(F.Player[1].Pilot));
	// Asked for: the pad works both.
	FGTArcadeInputMapper Both;
	Both.SetDevDevices(1, true);
	Both.Update(GTAICab(), kAIDt, true, true);
	F = Both.Update(Pad, kAIDt, true, true);
	GT_CHECK(F.Player[0].Flow.bConfirm && F.Player[1].Flow.bConfirm && F.Player[1].Pilot.Right > 0.9);
	// Without the cabinet profile (-GTInputProfile=booth) there is one set of devices: P1 has the booth's keyboard and pad, P2 has nothing.
	FGTArcadeInputMapper Booth;
	Booth.Update(GTAIBooth(), kAIDt, true, true);
	F = Booth.Update(GTAIBooth({C::KeyEnter, C::KeyD}), kAIDt, true, true);
	GT_CHECK(F.Player[0].Flow.bConfirm && F.Player[0].Flow.MoveX == 1 && F.Player[0].Pilot.Right > 0.0);
	GT_CHECK(GTAIFlowEmpty(F.Player[1].Flow) && GTAIPilotZero(F.Player[1].Pilot) && !F.Player[0].bStartPressed && !F.Player[0].bAnyDown);
	// A scripted booth key still reaches the game while the cabinet profile is on (other sessions' input scripts keep working).
	FGTFlowInputMapper M;
	GT_CHECK(GTAIPress(M, GTAICab({C::KeyEnter})).bConfirm && GTAIPress(M, GTAICab({C::KeyBackspace})).bBack);
}

GT_TEST(arcade_input_single_player_mappers_read_both_sides)
{
	// The director's flow mapper and the pawn's flight mapper keep ArcadePlayer -1: until the flow knows who pressed Start, either side works the one loop and the one aircraft.
	FGTFlowInputMapper M;
	GT_CHECK_EQ(M.ArcadePlayer, -1);
	GT_CHECK(GTAIPress(M, GTAICab({C::ArcP1B1})).bConfirm && GTAIPress(M, GTAICab({C::ArcP2B1})).bConfirm);
	GT_CHECK(GTAIPress(M, GTAICab({C::ArcP2Left})).MoveX == -1 && GTAIPress(M, GTAICab({C::ArcP1Up})).MoveY == 1);
	FGTFlightInputMapper F;
	GT_CHECK_EQ(F.ArcadePlayer, -1);
	GT_CHECK_NEAR(GTAIFly(F, GTAICab({C::ArcP2Right}), true, 60).Right, 1.0, 1e-12);
	GT_CHECK_NEAR(GTAIFly(F, GTAICab({C::ArcP1Left}), true, 60).Right, -1.0, 1e-12);
	GT_CHECK_NEAR(GTAIFly(F, GTAICab({C::ArcP1Left, C::ArcP2Right}), true, 60).Right, 0.0, 1e-12);                   // pulling against each other cancels
	// A mapper told to read one side ignores the other completely.
	FGTFlowInputMapper P2Only;
	P2Only.ArcadePlayer = 1;
	P2Only.bArcadeDevDevices = false;
	GT_CHECK(GTAIFlowEmpty(GTAIPress(P2Only, GTAICab({C::ArcP1B1, C::ArcP1Start, C::ArcP1Left, C::PadA, C::KeyEnter}))));
	GT_CHECK(GTAIPress(P2Only, GTAICab({C::ArcP2B1})).bConfirm);
}

// ---------------------------------------------------------------------------------------------------------------------
// Flight: the digital stick
// ---------------------------------------------------------------------------------------------------------------------

GT_TEST(arcade_input_digital_stick_ramps_at_the_fixed_rates_of_the_profile)
{
	const FGTArcadeProfile P = GTArcade::Profile();
	for (int Side = 0; Side < 2; ++Side)
	{
		// Bank: never an instant full stick. One frame is one frame's worth of the attack rate; full deflection arrives after 1 / rate seconds and not before.
		FGTFlightInputMapper M;
		M.ArcadePlayer = Side;
		const FGTRawInput Right = GTAICab({GTAIStick(Side, GTArcade::SideRight)});
		GT_CHECK_NEAR(M.Update(Right, true, kAIDt).Right, P.BankAttackPerSecond * kAIDt, 1e-12);
		const int BankFrames = static_cast<int>(std::ceil(60.0 / P.BankAttackPerSecond - 1e-9));             // 15 at 4 per second
		FGTPilotInput In = GTAIFly(M, Right, true, BankFrames - 3);
		GT_CHECK_MSG(In.Right < 0.99, "the bank reached %.3f two frames early", In.Right);
		In = GTAIFly(M, Right, true, 3);
		GT_CHECK_NEAR(In.Right, 1.0, 1e-12);
		GT_CHECK_NEAR(In.Climb, 0.0, 1e-12); GT_CHECK_NEAR(In.Yaw, 0.0, 1e-12); GT_CHECK_NEAR(In.Forward, 0.0, 1e-12);
		GT_CHECK(In.bAbsoluteThrottle);
		// Release: back to centre at the release rate.
		GT_CHECK_NEAR(M.Update(GTAICab(), true, kAIDt).Right, 1.0 - P.BankReleasePerSecond * kAIDt, 1e-12);
		const int ReleaseFrames = static_cast<int>(std::ceil(60.0 / P.BankReleasePerSecond - 1e-9));
		GT_CHECK_NEAR(GTAIFly(M, GTAICab(), true, ReleaseFrames + 1).Right, 0.0, 1e-12);
		// Pitch has its own rate. Yoke (the default): pulling the stick back (down) climbs, pushing it forward (up) dives.
		const FGTRawInput Back = GTAICab({GTAIStick(Side, GTArcade::SideDown)});
		GT_CHECK_NEAR(M.Update(Back, true, kAIDt).Climb, P.PitchAttackPerSecond * kAIDt, 1e-12);
		const int PitchFrames = static_cast<int>(std::ceil(60.0 / P.PitchAttackPerSecond - 1e-9));           // 20 at 3 per second
		In = GTAIFly(M, Back, true, PitchFrames - 3);
		GT_CHECK(In.Climb < 0.99);
		In = GTAIFly(M, Back, true, 3);
		GT_CHECK_NEAR(In.Climb, 1.0, 1e-12); GT_CHECK_NEAR(In.Right, 0.0, 1e-12);
		GT_CHECK_NEAR(GTAIFly(M, GTAICab({GTAIStick(Side, GTArcade::SideUp)}), true, 120).Climb, -1.0, 1e-12);
	}
	GT_INFO("cabinet stick, centre to full: bank %.3f s, pitch %.3f s; back to centre %.3f s (UNTUNED: never felt at the stick)", 1.0 / P.BankAttackPerSecond, 1.0 / P.PitchAttackPerSecond, 1.0 / P.BankReleasePerSecond);
	// The rates and the pitch sense are data: changing the profile changes the stick.
	FGTAIProfileGuard Guard;
	GTArcade::Profile().BankAttackPerSecond = 2.0;
	GTArcade::Profile().bYokePitch = false;
	FGTFlightInputMapper M;
	GT_CHECK_NEAR(M.Update(GTAICab({C::ArcP1Right}), true, kAIDt).Right, 2.0 * kAIDt, 1e-12);
	GT_CHECK_NEAR(GTAIFly(M, GTAICab({C::ArcP1Right}), true, 28).Right, 29.0 * 2.0 * kAIDt, 1e-9);            // still on its way after 29 frames
	GT_CHECK_NEAR(GTAIFly(M, GTAICab({C::ArcP1Up}), true, 120).Climb, 1.0, 1e-12);                            // up climbs now
	// The saved booth preference must not reverse the cabinet's profile.
	FGTFlightInputMapper Inverted;
	Inverted.bInvertKeyPitch = true;
	GT_CHECK_NEAR(GTAIFly(Inverted, GTAICab({C::ArcP1Up}), true, 120).Climb, 1.0, 1e-12);
}

GT_TEST(arcade_input_first_pitch_matches_brief_for_mapped_and_raw_arrows)
{
	GTArcade::ResetSessionStickSettings();
	for (bool bFlip : {false, true})
	{
		GTArcade::InvertPitchSession(0) = bFlip;
		GT_CHECK(GTArcade::PullBackClimbs(0) == !bFlip);
		for (bool bDown : {false, true})
		{
			const auto* Binding = GTArcade::FindKeyBindingForKey(bDown ? "Down" : "Up");
			GT_CHECK(Binding);
			if (!Binding) { continue; }
			for (C Key : {Binding->Control, bDown ? C::KeyDown : C::KeyUp})
			{
				FGTFlightInputMapper M;
				M.bArcadeTuning = true;
				M.bInvertKeyPitch = true;
				const double Climb = M.Update(GTAICab({Key}), true, kAIDt).Climb;
				GT_CHECK(bDown != bFlip ? Climb > 0.0 : Climb < 0.0);
			}
		}
	}
	GTArcade::ResetSessionStickSettings();
}

GT_TEST(arcade_input_diagonals_never_exceed_unit_deflection)
{
	const double Half = 0.70710678118654752;
	for (bool bFixedWing : {true, false})
	{
		// The second axis of the stick's pair: the wing's climb, the multirotor's forward.
		auto Second = [&](const FGTPilotInput& In) { return bFixedWing ? In.Climb : In.Forward; };
		// Every one of the 8 directions held from centre for a second: inside the unit circle on every frame; a cardinal ends at 1, a diagonal at 0.71 on both axes.
		for (int X = -1; X <= 1; ++X)
		{
			for (int Y = -1; Y <= 1; ++Y)
			{
				if (X == 0 && Y == 0) { continue; }
				FGTFlightInputMapper M;
				FGTRawInput Raw = GTAICab();
				GTAISetStick(Raw, 0, X, Y);
				FGTPilotInput In;
				double Peak = 0.0;
				for (int Frame = 0; Frame < 60; ++Frame)
				{
					In = M.Update(Raw, bFixedWing, kAIDt);
					Peak = std::max(Peak, std::hypot(In.Right, Second(In)));
				}
				GT_CHECK_MSG(Peak <= 1.0 + 1e-12, "stick (%d, %d) reached a deflection of %.6f", X, Y, Peak);
				const double Want = (X != 0 && Y != 0) ? Half : 1.0;
				GT_CHECK_NEAR(std::fabs(In.Right), X != 0 ? Want : 0.0, 1e-12);
				GT_CHECK_NEAR(std::fabs(Second(In)), Y != 0 ? Want : 0.0, 1e-12);
				GT_CHECK(In.Right * X >= 0.0);
				// The wing's yoke: down (Y -1) climbs. The multirotor: up is forward.
				GT_CHECK(Second(In) * (bFixedWing ? -Y : Y) >= 0.0);
				GT_CHECK_NEAR(std::hypot(In.Right, Second(In)), 1.0, 1e-12);                                 // a held direction is exactly one unit
			}
		}
		// A stick thrown around at random for two minutes, a new position every 1 to 12 frames (the ramps are always in transit): still never outside the circle.
		FGTRandom Random;
		Random.Seed(bFixedWing ? 2026u : 1207u);
		FGTFlightInputMapper M;
		FGTRawInput Raw = GTAICab();
		double Peak = 0.0, PeakAxis = 0.0;
		int Next = 0, Changes = 0;
		for (int Frame = 0; Frame < 60 * 120; ++Frame)
		{
			if (Frame >= Next)
			{
				GTAISetStick(Raw, 0, static_cast<int>(Random.Uniform() * 3.0) - 1, static_cast<int>(Random.Uniform() * 3.0) - 1);
				Next = Frame + 1 + static_cast<int>(Random.Uniform() * 12.0);
				++Changes;
			}
			const FGTPilotInput In = M.Update(Raw, bFixedWing, kAIDt);
			Peak = std::max(Peak, std::hypot(In.Right, Second(In)));
			PeakAxis = std::max(PeakAxis, std::max(std::fabs(In.Right), std::fabs(Second(In))));
		}
		GT_CHECK_MSG(Peak <= 1.0 + 1e-12, "the %s stick left the unit circle: %.6f", bFixedWing ? "wing's" : "multirotor's", Peak);
		GT_CHECK(PeakAxis > 0.9);   // and it did reach the gates
		GT_INFO("%s: %d random stick positions over 120 s, peak deflection %.6f", bFixedWing ? "fixed wing" : "multirotor", Changes, Peak);
	}
	// Two opposite switches at once (a worn or bridged stick) are no deflection.
	FGTFlightInputMapper Faulty;
	GT_CHECK(GTAIPilotZero(GTAIFly(Faulty, GTAICab({C::ArcP1Left, C::ArcP1Right, C::ArcP1Up, C::ArcP1Down}), true, 60)));
	// With the option off the stick is the pad's square: a diagonal is full on both axes (Jake's decision for the pad, 2026-12-02; here it is a choice).
	FGTAIProfileGuard Guard;
	GTArcade::Profile().bUnitCircleDiagonal = false;
	FGTFlightInputMapper Square;
	const FGTPilotInput In = GTAIFly(Square, GTAICab({C::ArcP1Right, C::ArcP1Down}), true, 60);
	GT_CHECK_NEAR(In.Right, 1.0, 1e-12); GT_CHECK_NEAR(In.Climb, 1.0, 1e-12);
}

GT_TEST(arcade_input_flight_buttons_follow_the_aircraft_kind)
{
	for (int Side = 0; Side < 2; ++Side)
	{
		// Fixed wing: button 1 faster, button 2 slower (absolute throttle, ramped); buttons 5 and 6 the bounded rudder, ramped, never an instant yaw.
		FGTFlightInputMapper W;
		FGTPilotInput In = W.Update(GTAICab({GTAIButton(Side, 1)}), true, kAIDt);
		GT_CHECK(In.Forward > 0.0 && In.Forward < 0.2 && In.bAbsoluteThrottle);
		GT_CHECK_NEAR(GTAIFly(W, GTAICab({GTAIButton(Side, 1)}), true, 60).Forward, 1.0, 1e-12);
		GT_CHECK_NEAR(GTAIFly(W, GTAICab({GTAIButton(Side, 2)}), true, 60).Forward, -1.0, 1e-12);
		GT_CHECK_NEAR(GTAIFly(W, GTAICab(), true, 60).Forward, 0.0, 1e-12);                                  // released: back to cruise
		In = W.Update(GTAICab({GTAIButton(Side, 6)}), true, kAIDt);
		GT_CHECK(In.Yaw > 0.0 && In.Yaw < 0.2);
		GT_CHECK_NEAR(In.Right, 0.0, 1e-12);                                                                  // the rudder does not bank
		GT_CHECK_NEAR(GTAIFly(W, GTAICab({GTAIButton(Side, 6)}), true, 60).Yaw, 1.0, 1e-12);
		GT_CHECK_NEAR(GTAIFly(W, GTAICab({GTAIButton(Side, 5)}), true, 60).Yaw, -1.0, 1e-12);
		// Buttons 4, 7 and 8 fly nothing (4 is the view, through the flow mapper).
		FGTFlightInputMapper Quiet;
		GT_CHECK(GTAIPilotZero(GTAIFly(Quiet, GTAICab({GTAIButton(Side, 3), GTAIButton(Side, 4), GTAIButton(Side, 7), GTAIButton(Side, 8), GTAIStart(Side), GTAICoin(Side)}), true, 60)));
		GT_CHECK(GTAIPilotZero(GTAIFly(Quiet, GTAICab({GTAIButton(Side, 4), GTAIButton(Side, 7), GTAIButton(Side, 8), GTAIStart(Side), GTAICoin(Side)}), false, 60)));
		// Multirotor: the stick moves and strafes (forward is never inverted), buttons 1 and 2 climb and descend, buttons 5 and 6 turn. All ramped.
		FGTFlightInputMapper R;
		In = GTAIFly(R, GTAICab({GTAIStick(Side, GTArcade::SideUp)}), false, 60);
		GT_CHECK_NEAR(In.Forward, 1.0, 1e-12); GT_CHECK_NEAR(In.Right, 0.0, 1e-12); GT_CHECK_NEAR(In.Yaw, 0.0, 1e-12); GT_CHECK(!In.bAbsoluteThrottle);
		In = GTAIFly(R, GTAICab({GTAIStick(Side, GTArcade::SideDown)}), false, 60);
		GT_CHECK_NEAR(In.Forward, -1.0, 1e-12);
		In = GTAIFly(R, GTAICab({GTAIStick(Side, GTArcade::SideLeft)}), false, 60);
		GT_CHECK_NEAR(In.Right, -1.0, 1e-12); GT_CHECK_NEAR(In.Yaw, 0.0, 1e-12); GT_CHECK_NEAR(In.Forward, 0.0, 1e-12);
		In = GTAIFly(R, GTAICab({GTAIButton(Side, 1)}), false, 60);
		GT_CHECK_NEAR(In.Climb, 1.0, 1e-12); GT_CHECK_NEAR(In.Right, 0.0, 1e-12);
		GT_CHECK_NEAR(GTAIFly(R, GTAICab({GTAIButton(Side, 2)}), false, 60).Climb, -1.0, 1e-12);
		FGTFlightInputMapper Turn;
		In = Turn.Update(GTAICab({GTAIButton(Side, 6)}), false, kAIDt);
		GT_CHECK(In.Yaw > 0.0 && In.Yaw < 0.2);                                                               // ramped: no instant turn
		GT_CHECK_NEAR(GTAIFly(Turn, GTAICab({GTAIButton(Side, 6)}), false, 60).Yaw, 1.0, 1e-12);
		GT_CHECK_NEAR(GTAIFly(Turn, GTAICab({GTAIButton(Side, 5)}), false, 60).Yaw, -1.0, 1e-12);
	}

	// With the alternate layout the stick turns and buttons 5 and 6 strafe.
	FGTAIProfileGuard Guard;
	GTArcade::Profile().bMultirotorStickTurns = true;
	FGTFlightInputMapper M;
	FGTPilotInput In = GTAIFly(M, GTAICab({C::ArcP1Right}), false, 60);
	GT_CHECK_NEAR(In.Yaw, 1.0, 1e-12); GT_CHECK_NEAR(In.Right, 0.0, 1e-12);
	In = GTAIFly(M, GTAICab({C::ArcP1B5}), false, 60);
	GT_CHECK_NEAR(In.Right, -1.0, 1e-12); GT_CHECK_NEAR(In.Yaw, 0.0, 1e-12);
	FGTFlightInputMapper W;
	In = GTAIFly(W, GTAICab({C::ArcP1Right}), true, 60);
	GT_CHECK_NEAR(In.Right, 1.0, 1e-12); GT_CHECK_NEAR(In.Yaw, 0.0, 1e-12);
}

GT_TEST(arcade_input_multirotor_boost_is_held_and_independent_of_lift)
{
	for (int Side = 0; Side < 2; ++Side)
	{
		FGTFlightInputMapper Mapper;
		Mapper.ArcadePlayer = Side;
		const FGTRawInput Held = GTAICab({GTAIButton(Side, 3), GTAIButton(Side, 1), GTAIStick(Side, GTArcade::SideUp)});
		const FGTPilotInput In = GTAIFly(Mapper, Held, false, 60);
		GT_CHECK(In.bMultirotorBoost && In.Forward > 0.9 && In.Climb > 0.9);
		GT_CHECK(!Mapper.Update(GTAICab({GTAIButton(1 - Side, 3)}), false, kAIDt).bMultirotorBoost);
		const FGTPilotInput Wing = Mapper.Update(GTAICab({GTAIButton(Side, 3)}), true, kAIDt);
		GT_CHECK(!Wing.bMultirotorBoost);
	}
	for (C Boost : {C::KeyX, C::PadX})
	{
		FGTFlightInputMapper Mapper;
		FGTRawInput Raw;
		Raw.Set(Boost, true);
		Raw.LeftTrigger = 1.0;
		const FGTPilotInput In = Mapper.Update(Raw, false, kAIDt);
		GT_CHECK(In.bMultirotorBoost && In.Climb < -0.9 && In.Forward == 0.0);
		Raw.Set(Boost, false);
		GT_CHECK(!Mapper.Update(Raw, false, kAIDt).bMultirotorBoost);
	}
}

GT_TEST(arcade_input_cabinet_stick_flies_petrel_inside_the_fixed_wing_rules)
{
	// FLIGHT.md guard rails with the cabinet as the only device: no hover, no strafe, no reverse, no instant yaw. Two PETRELs in open air, one per side, each flown by a stick thrown
	// to a new gate and buttons mashed every 0.1 to 1.2 s for two minutes, through the per-player mapper (60 Hz input, 120 Hz flight).
	FFlatGround Ground(0.0);
	FGTFlightRun Run[2];
	for (FGTFlightRun& R : Run) { R.Start(OpenAirMission(EGTAircraftId::Petrel, 3000.0), &Ground, nullptr); }
	const FGTAircraftSpec& S = Run[0].GetSpec();
	const FGTArcadeProfile Profile = GTArcade::Profile();
	FGTArcadeInputMapper Mapper;
	FGTRandom Random[2];
	Random[0].Seed(11); Random[1].Seed(47);
	FGTRawInput Raw = GTAICab();
	int Next[2] = {0, 0};
	double MinSpeed = 1e9, MinForward = 1e9, MaxSideslip = 0.0, MaxStepDeg = 0.0, MaxVertical = 0.0, PeakRight = 0.0, PeakYaw = 0.0, PeakDeflection = 0.0;
	double MaxDRight = 0.0, MaxDClimb = 0.0, MaxDYaw = 0.0, MaxDForward = 0.0;
	FGTPilotInput PrevIn[2];
	double PrevTrack[2] = {TrackOf(Run[0].GetVelocityMps()), TrackOf(Run[1].GetVelocityMps())};
	for (int Frame = 0; Frame < 60 * 120; ++Frame)
	{
		for (int P = 0; P < 2; ++P)
		{
			if (Frame < Next[P]) { continue; }
			GTAISetStick(Raw, P, static_cast<int>(Random[P].Uniform() * 3.0) - 1, static_cast<int>(Random[P].Uniform() * 3.0) - 1);
			for (int B = 1; B <= 8; ++B) { Raw.Set(GTAIButton(P, B), Random[P].Uniform() < 0.3); }
			Next[P] = Frame + 6 + static_cast<int>(Random[P].Uniform() * 66.0);
		}
		const FGTArcadeInputFrame F = Mapper.Update(Raw, kAIDt, true, true);
		for (int P = 0; P < 2; ++P)
		{
			const FGTPilotInput& In = F.Player[P].Pilot;
			PeakRight = std::max(PeakRight, std::fabs(In.Right));
			PeakYaw = std::max(PeakYaw, std::fabs(In.Yaw));
			PeakDeflection = std::max(PeakDeflection, std::hypot(In.Right, In.Climb));
			MaxDRight = std::max(MaxDRight, std::fabs(In.Right - PrevIn[P].Right));
			MaxDClimb = std::max(MaxDClimb, std::fabs(In.Climb - PrevIn[P].Climb));
			MaxDYaw = std::max(MaxDYaw, std::fabs(In.Yaw - PrevIn[P].Yaw));
			MaxDForward = std::max(MaxDForward, std::fabs(In.Forward - PrevIn[P].Forward));
			PrevIn[P] = In;
			for (int Tick = 0; Tick < 2; ++Tick)
			{
				Run[P].StepTick(In);
				const FGTVec3 V = Run[P].GetVelocityMps();
				const FGTVec3 Nose = Run[P].GetModel().Attitude.GetForwardVector();
				const FGTVec3 Side = Run[P].GetModel().Attitude.GetSideVector();
				MinSpeed = std::min(MinSpeed, V.Size());
				MinForward = std::min(MinForward, V.Dot(Nose));
				MaxSideslip = std::max(MaxSideslip, std::fabs(std::atan2(V.Dot(Side), std::max(0.1, V.Dot(Nose)))));
				MaxVertical = std::max(MaxVertical, std::fabs(V.Z));
				const double Track = TrackOf(V);
				MaxStepDeg = std::max(MaxStepDeg, GT::RadToDeg(std::fabs(GT::UnwindRadians(Track - PrevTrack[P]))));
				PrevTrack[P] = Track;
			}
		}
	}
	// For the comparison printed below only: the same aircraft under the booth's own abuse (the analog pad thrown at random with no ramp at all, as
	// petrel_never_hovers_strafes_reverses_or_drops_below_minimum_airspeed flies it). In deep dives the ground track of either turns faster than the level turn-rate limit, so the
	// largest step of a random run is printed, not checked; "no instant yaw" is checked the booth's way further down.
	double BoothStepDeg = 0.0;
	{
		FGTFlightRun Reference;
		Reference.Start(OpenAirMission(EGTAircraftId::Petrel, 3000.0), &Ground, nullptr);
		FGTRandom R;
		R.Seed(99);
		FGTPilotInput In;
		double Prev = TrackOf(Reference.GetVelocityMps());
		for (int K = 0; K < 120 * 120; ++K)
		{
			if (K % 90 == 0) { In.Forward = (R.Uniform() < 0.4) ? -1.0 : R.Uniform() * 2.0 - 1.0; In.Right = R.Uniform() * 2.0 - 1.0; In.Climb = R.Uniform() * 2.0 - 1.0; In.Yaw = R.Uniform() < 0.2 ? 1.0 : 0.0; }
			Reference.StepTick(In);
			const double Track = TrackOf(Reference.GetVelocityMps());
			BoothStepDeg = std::max(BoothStepDeg, GT::RadToDeg(std::fabs(GT::UnwindRadians(Track - Prev))));
			Prev = Track;
		}
	}
	GT_INFO("2 x 120 s of cabinet stick and buttons on PETREL: min speed %.1f m/s (stall %.1f), min along the nose %.1f, max sideslip %.1f deg, max |vertical| %.1f m/s (limit %.1f)",
		MinSpeed, Run[0].GetModel().GetStallSpeedMps(), MinForward, GT::RadToDeg(MaxSideslip), MaxVertical, S.MaxClimbMps);
	GT_INFO("largest change of the pilot input in one 60 Hz frame: bank %.4f, pitch %.4f, rudder %.4f, speed %.4f; largest ground-track change in one tick %.3f deg (the booth's analog pad under its own random abuse: %.3f)",
		MaxDRight, MaxDClimb, MaxDYaw, MaxDForward, MaxStepDeg, BoothStepDeg);
	GT_CHECK(Run[0].IsRunning() && Run[1].IsRunning());
	GT_CHECK(PeakRight > 0.99 && PeakYaw > 0.99);                         // the stick and the rudder buttons really were at their stops
	GT_CHECK(PeakDeflection <= 1.0 + 1e-12);                              // bank and pitch together never left the unit circle
	GT_CHECK(MinSpeed > Run[0].GetModel().GetStallSpeedMps());            // never below stall: no hover
	GT_CHECK(MinForward > 0.8 * S.MinSpeedMps);                           // no reverse flight
	GT_CHECK(GT::RadToDeg(MaxSideslip) < 12.0);                           // no strafing
	GT_CHECK(MaxVertical <= S.MaxClimbMps * 1.3);                         // no unrestricted climb or dive
	// Nothing at the stick is instant: every axis of the pilot input moves by a ramp step a frame, never by a jump (a jump to a gate would be 1, a reversal 2). The rudder and the
	// speed buttons are pure ramps. Bank and pitch add the pull of the unit circle to their ramp step: at most sqrt(2) ramp steps more.
	const double RampStep = std::max({Profile.BankAttackPerSecond, Profile.BankReleasePerSecond, Profile.PitchAttackPerSecond, Profile.PitchReleasePerSecond, 8.0}) * kAIDt;
	GT_CHECK(MaxDYaw <= RampStep + 1e-9 && MaxDForward <= RampStep + 1e-9);
	GT_CHECK(MaxDRight <= RampStep * (1.0 + std::sqrt(2.0)) + 1e-9 && MaxDClimb <= RampStep * (1.0 + std::sqrt(2.0)) + 1e-9);

	// No instant yaw, by the booth's own definition (petrel_no_instant_yaw): from level flight the stick is thrown hard over and held for 6 s. The heading barely moves in the first
	// 0.1 s, and no 120 Hz tick turns it faster than the aircraft's turn-rate limit (with a rudder button held as well: than that limit plus the bounded rudder).
	for (int Mode = 0; Mode < 2; ++Mode)
	{
		FGTFlightRun Level;
		Level.Start(OpenAirMission(EGTAircraftId::Petrel, 3000.0), &Ground, nullptr);
		FGTFlightInputMapper M;
		for (int K = 0; K < 240; ++K) { Level.StepTick(FGTPilotInput()); }
		const double Heading0 = TrackOf(Level.GetVelocityMps());
		const FGTRawInput HardOver = Mode == 0 ? GTAICab({C::ArcP1Right}) : GTAICab({C::ArcP1Right, C::ArcP1B6});   // button 6: right rudder
		const double LimitDegPerTick = (S.TurnRateDegPerSec + (Mode == 1 ? GT::RadToDeg(S.MaxRudderYawRateRps) : 0.0)) / 120.0;
		double Prev = Heading0, Step = 0.0, After100ms = 0.0;
		for (int Frame = 0; Frame < 360; ++Frame)
		{
			const FGTPilotInput In = M.Update(HardOver, true, kAIDt);
			for (int Tick = 0; Tick < 2; ++Tick)
			{
				Level.StepTick(In);
				const double Heading = TrackOf(Level.GetVelocityMps());
				Step = std::max(Step, GT::RadToDeg(std::fabs(GT::UnwindRadians(Heading - Prev))));
				Prev = Heading;
			}
			if (Frame == 5) { After100ms = GT::RadToDeg(std::fabs(GT::UnwindRadians(Prev - Heading0))); }
		}
		GT_INFO("cabinet stick hard over%s: heading change after 0.1 s %.2f deg, largest in one tick %.3f deg (limit %.3f)", Mode == 1 ? " with the rudder button" : "", After100ms, Step, LimitDegPerTick);
		GT_CHECK(After100ms < 2.0);
		GT_CHECK(Step < LimitDegPerTick * 1.2);
	}
}

GT_TEST(arcade_input_one_side_cannot_disturb_the_other_sides_aircraft)
{
	// P1 flies the same stick sequence twice; the second time P2 mashes everything. P1's aircraft ends in exactly the same place.
	FFlatGround Ground(0.0);
	FGTVec3 End[2], Vel[2];
	double Travelled = 0.0;
	for (int Pass = 0; Pass < 2; ++Pass)
	{
		FGTFlightRun Run;
		Run.Start(OpenAirMission(EGTAircraftId::Petrel, 3000.0), &Ground, nullptr);
		FGTArcadeInputMapper Mapper;
		FGTRandom Mine, Theirs;
		Mine.Seed(5); Theirs.Seed(6);
		FGTRawInput Raw = GTAICab();
		for (int Frame = 0; Frame < 60 * 30; ++Frame)
		{
			if (Frame % 20 == 0)
			{
				GTAISetStick(Raw, 0, static_cast<int>(Mine.Uniform() * 3.0) - 1, static_cast<int>(Mine.Uniform() * 3.0) - 1);
				for (int B = 1; B <= 8; ++B) { Raw.Set(GTAIButton(0, B), Mine.Uniform() < 0.3); }
			}
			if (Pass == 1 && Frame % 7 == 0)
			{
				GTAISetStick(Raw, 1, static_cast<int>(Theirs.Uniform() * 3.0) - 1, static_cast<int>(Theirs.Uniform() * 3.0) - 1);
				for (int B = 1; B <= 8; ++B) { Raw.Set(GTAIButton(1, B), Theirs.Uniform() < 0.5); }
				Raw.Set(C::ArcP2Start, Theirs.Uniform() < 0.5);
				Raw.Set(C::ArcP2Coin, Theirs.Uniform() < 0.5);
			}
			const FGTArcadeInputFrame F = Mapper.Update(Raw, kAIDt, true, true);
			Run.StepTick(F.Player[0].Pilot); Run.StepTick(F.Player[0].Pilot);
			if (Pass == 0) { Travelled += Run.GetSpeedMps() * kAIDt; }
		}
		GT_CHECK(Run.IsRunning());
		End[Pass] = Run.GetPositionM();
		Vel[Pass] = Run.GetVelocityMps();
	}
	GT_CHECK(End[0].X == End[1].X && End[0].Y == End[1].Y && End[0].Z == End[1].Z);
	GT_CHECK(Vel[0].X == Vel[1].X && Vel[0].Y == Vel[1].Y && Vel[0].Z == Vel[1].Z);
	GT_CHECK(Travelled > 300.0);   // and it did fly somewhere
}

// ---------------------------------------------------------------------------------------------------------------------
// Quit
// ---------------------------------------------------------------------------------------------------------------------

GT_TEST(arcade_input_staff_exit_is_both_admin_buttons_for_two_seconds_and_esc_never_quits)
{
	const FGTRawInput Chord = GTAICab({C::ArcAdminA, C::ArcAdminB});
	for (bool bKiosk : {false, true})
	{
		FGTQuitGuard G;
		G.bKiosk = bKiosk;
		GT_CHECK(GTAIHold(G, Chord, 1.95) == EGTQuitReason::None);                                       // not yet
		GT_CHECK(GTAIHold(G, Chord, 0.2) == EGTQuitReason::StaffChord);                                  // 2 s reached
		GT_CHECK(GTAIHold(G, Chord, 5.0) == EGTQuitReason::None);                                        // latched: one request per hold
		G.Update(kAIDt, GTAICab());
		GT_CHECK(GTAIHold(G, Chord, 1.9) == EGTQuitReason::None);
		GT_CHECK(GTAIHold(G, Chord, 0.2) == EGTQuitReason::StaffChord);                                  // released and held again: a new 2 s
		// A break resets it: 1.5 s, one frame with only one of the two, 1.5 s again.
		FGTQuitGuard B;
		B.bKiosk = bKiosk;
		GT_CHECK(GTAIHold(B, Chord, 1.5) == EGTQuitReason::None);
		B.Update(kAIDt, GTAICab({C::ArcAdminA}));
		GT_CHECK(GTAIHold(B, Chord, 1.5) == EGTQuitReason::None);
		GT_CHECK_NEAR(B.GetChordProgress(), 0.75, 0.02);
		// Players leaning on everything while the staff hold the two buttons does not stop the exit.
		FGTQuitGuard Busy;
		Busy.bKiosk = bKiosk;
		FGTRawInput Crowd = Chord;
		for (int P = 0; P < 2; ++P) { for (int Offset = 0; Offset < GTArcade::kControlsPerSide; ++Offset) { Crowd.Set(GTArcade::SideControl(P, Offset), true); } }
		GT_CHECK(GTAIHold(Busy, Crowd, 2.1) == EGTQuitReason::StaffChord);
		// One admin button alone, for a minute: nothing.
		for (EGTControl One : {C::ArcAdminA, C::ArcAdminB})
		{
			FGTQuitGuard Alone;
			Alone.bKiosk = bKiosk;
			GT_CHECK(GTAIHold(Alone, GTAICab({One}), 60.0) == EGTQuitReason::None);
		}
		// Esc never quits while the cabinet profile is on, in development mode either: a press, ten minutes held, or hammered (a scripted or stray Esc; the cabinet's own Esc is an admin button).
		FGTQuitGuard Esc;
		Esc.bKiosk = bKiosk;
		GT_CHECK(Esc.Update(kAIDt, GTAICab()) == EGTQuitReason::None);
		GT_CHECK(Esc.Update(kAIDt, GTAICab({C::KeyEsc})) == EGTQuitReason::None);
		GT_CHECK(GTAIHold(Esc, GTAICab({C::KeyEsc}), 600.0) == EGTQuitReason::None);
		for (int I = 0; I < 50; ++I) { GT_CHECK(Esc.Update(kAIDt, GTAICab()) == EGTQuitReason::None && Esc.Update(kAIDt, GTAICab({C::KeyEsc})) == EGTQuitReason::None); }
		GT_CHECK(GTAIHold(Esc, GTAICab({C::KeyEsc, C::ArcAdminA}), 60.0) == EGTQuitReason::None);
		// The booth's keyboard chord is three player buttons on the cabinet (LCtrl, LShift and Q are P1 button 1, P1 button 4 and P2 button 3): never an exit, as booth keys or as cabinet controls.
		FGTQuitGuard Keys;
		Keys.bKiosk = bKiosk;
		GT_CHECK(GTAIHold(Keys, GTAICab({C::KeyCtrl, C::KeyShift, C::KeyQ}), 60.0) == EGTQuitReason::None);
		GT_CHECK(GTAIHold(Keys, GTAICab({C::ArcP1B1, C::ArcP1B4, C::ArcP2B3}), 60.0) == EGTQuitReason::None);
		// Every player control of both sides held with ONE admin button, and Esc as well: a minute, no exit.
		for (EGTControl One : {C::ArcAdminA, C::ArcAdminB})
		{
			FGTQuitGuard All;
			All.bKiosk = bKiosk;
			FGTRawInput Everything = GTAICab({One, C::KeyEsc});
			for (int P = 0; P < 2; ++P) { for (int Offset = 0; Offset < GTArcade::kControlsPerSide; ++Offset) { Everything.Set(GTArcade::SideControl(P, Offset), true); } }
			GT_CHECK(GTAIHold(All, Everything, 60.0) == EGTQuitReason::None);
		}
		// The development gamepad's Back and Start are still the chord.
		FGTQuitGuard Pad;
		Pad.bKiosk = bKiosk;
		double At = 0.0;
		GT_CHECK(GTAIHold(Pad, GTAICab({C::PadBack, C::PadStart}), 3.0, &At) == EGTQuitReason::StaffChord);
		GT_CHECK_RANGE(At, 1.98, 2.03);
	}
	// The exit time is 2.0 s.
	FGTQuitGuard G;
	double At = 0.0;
	GT_CHECK(GTAIHold(G, Chord, 3.0, &At) == EGTQuitReason::StaffChord);
	GT_CHECK_RANGE(At, 1.98, 2.03);
	GT_CHECK(GTArcade::StaffChordDown(Chord) && !GTArcade::StaffChordDown(GTAICab({C::ArcAdminA})) && !GTArcade::StaffChordDown(GTAICab({C::KeyCtrl, C::KeyShift, C::KeyQ})));
}

// ---------------------------------------------------------------------------------------------------------------------
// The booth is untouched
// ---------------------------------------------------------------------------------------------------------------------

GT_TEST(arcade_input_booth_is_unchanged_while_the_profile_is_off)
{
	// Without the profile flag the cabinet's controls are just unnamed buttons: activity and a start press, never a confirm, a back, a step, a scan input or a flight command.
	for (int I = static_cast<int>(C::ArcP1Up); I <= static_cast<int>(C::ArcAdminB); ++I)
	{
		const C Control = static_cast<C>(I);
		FGTFlowInputMapper M;
		M.Update(FGTRawInput());
		const FGTFlowInput In = M.Update(GTAIBooth({Control}));
		GT_CHECK_MSG(!In.bConfirm && !In.bBack && In.MoveX == 0 && In.MoveY == 0 && In.AcqPressMask == 0 && !In.bCycleLens && !In.bToggleFloor && !In.bToggleCamera && !In.bReplayPlayPause
			&& !In.bReplayRate && In.ReplayScrub == 0 && !In.bOpenSettings && In.InitialsHoldY == 0, "control %d acts in the booth", I);
		FGTFlightInputMapper F;
		GT_CHECK_MSG(GTAIPilotZero(GTAIFly(F, GTAIBooth({Control}), true, 30)) && GTAIPilotZero(GTAIFly(F, GTAIBooth({Control}), false, 30)), "control %d flies in the booth", I);
	}
	// The booth's staff exit and Esc are what they were: the admin buttons mean nothing there.
	FGTQuitGuard Admin;
	GT_CHECK(GTAIHold(Admin, GTAIBooth({C::ArcAdminA, C::ArcAdminB}), 60.0) == EGTQuitReason::None);
	FGTQuitGuard Dev;
	GT_CHECK(Dev.Update(kAIDt, GTAIBooth({C::KeyEsc})) == EGTQuitReason::DevEscape);
	FGTQuitGuard Keys;
	GT_CHECK(GTAIHold(Keys, GTAIBooth({C::KeyCtrl, C::KeyShift, C::KeyQ}), 2.1) == EGTQuitReason::StaffChord);
	// The booth keyboard's flight ramp: 7 per second toward a key, 8 back, and two keys together are full on BOTH axes (no unit circle), exactly as before.
	FGTFlightInputMapper K;
	GT_CHECK_NEAR(K.Update(GTAIBooth({C::KeyD}), true, 0.05).Right, 0.35, 1e-12);
	GT_CHECK_NEAR(K.Update(GTAIBooth({C::KeyD}), true, 0.05).Right, 0.70, 1e-12);
	GT_CHECK_NEAR(K.Update(GTAIBooth(), true, 0.05).Right, 0.30, 1e-12);
	FGTFlightInputMapper Diagonal;
	FGTPilotInput In = GTAIFly(Diagonal, GTAIBooth({C::KeyRight, C::KeyUp}), true, 60);
	GT_CHECK_NEAR(In.Right, 1.0, 1e-12); GT_CHECK_NEAR(In.Climb, 1.0, 1e-12);                             // Up climbs on the booth keyboard: no yoke there
	In = GTAIFly(Diagonal, GTAIBooth({C::KeyA, C::KeyW}), false, 60);
	GT_CHECK_NEAR(In.Right, -1.0, 1e-12); GT_CHECK_NEAR(In.Forward, 1.0, 1e-12);
	// The same booth keys with the cabinet profile on (a script, or a dev keyboard through the table) take the cabinet stick's rates and unit circle: one rule for every digital stick there.
	FGTFlightInputMapper Cab;
	In = GTAIFly(Cab, GTAICab({C::KeyRight, C::KeyUp}), true, 60);
	GT_CHECK_NEAR(In.Right, 0.70710678118654752, 1e-12); GT_CHECK_NEAR(In.Climb, -0.70710678118654752, 1e-12);
	// A booth mapper never copies or changes the device state: the translation hands the same object back.
	const FGTRawInput Booth = GTAIBooth({C::PadA, C::ArcP1B1});
	FGTRawInput Scratch;
	GT_CHECK(&GTArcade::FoldForFlow(Booth, -1, true, Scratch) == &Booth && &GTArcade::FoldForFlight(Booth, -1, true, true, Scratch) == &Booth);
	// And with the profile on, what comes out is plain booth vocabulary: no cabinet control, no profile flag.
	const FGTRawInput Cabinet = GTAICab({C::ArcP1B1, C::ArcP2Left, C::ArcAdminB, C::PadB});   // Admin B: Admin A held alone silences the players (the staff Settings combo, Test_ArcadeSettings.cpp)
	const FGTRawInput& Folded = GTArcade::FoldForFlow(Cabinet, -1, true, Scratch);
	GT_CHECK(&Folded == &Scratch && !Folded.bArcadeProfile && Folded.IsDown(C::PadA) && Folded.IsDown(C::PadDLeft) && Folded.IsDown(C::PadB));
	for (int I = static_cast<int>(C::ArcP1Up); I <= static_cast<int>(C::ArcAdminB); ++I) { GT_CHECK(!Folded.IsDown(static_cast<C>(I))); }
}

// ---------------------------------------------------------------------------------------------------------------------
// The input script presses P1 and P2 separately
// ---------------------------------------------------------------------------------------------------------------------

GT_TEST(arcade_input_script_names_every_cabinet_control_and_presses_one_side_only)
{
	const char* const Parts[] = {"Up", "Down", "Left", "Right", "B1", "B2", "B3", "B4", "B5", "B6", "B7", "B8", "Start", "Coin"};
	for (int P = 0; P < 2; ++P)
	{
		for (int Offset = 0; Offset < GTArcade::kControlsPerSide; ++Offset)
		{
			const std::string Name = std::string(P == 0 ? "ArcP1" : "ArcP2") + Parts[Offset];
			EGTControl Parsed = C::PadA;
			GT_CHECK_MSG(FGTInputScript::ControlFromName(Name, Parsed) && Parsed == GTArcade::SideControl(P, Offset), "script name %s", Name.c_str());
		}
	}
	EGTControl Parsed = C::PadA;
	GT_CHECK(FGTInputScript::ControlFromName("ArcAdminA", Parsed) && Parsed == C::ArcAdminA);
	GT_CHECK(FGTInputScript::ControlFromName("ArcAdminB", Parsed) && Parsed == C::ArcAdminB);
	GT_CHECK(!FGTInputScript::ControlFromName("ArcP3Up", Parsed) && !FGTInputScript::ControlFromName("ArcP1B9", Parsed));
	GT_CHECK(FGTInputScript::ControlFromName("KeyTab", Parsed) && Parsed == C::KeyTab && FGTInputScript::ControlFromName("PadA", Parsed) && Parsed == C::PadA);   // the booth's names did not move
	// A script line presses P2's button 1 only: laid over a frame of the cabinet profile, P2 confirms and P1 sees nothing.
	FGTInputScript Script;
	std::string Error;
	GT_CHECK_MSG(Script.Parse("Wall 1.0 ArcP2B1 0 0.5\nWall 3.0 ArcP1Left 0 0.5\nWall 5.0 ArcAdminA 0 3\nWall 5.0 ArcAdminB 0 3\nAny 30 quit\n", Error), "%s", Error.c_str());
	FGTArcadeInputMapper Mapper;
	FGTQuitGuard Guard;
	bool bP2Confirmed = false, bP1Moved = false, bP1SawP2 = false, bP2SawP1 = false, bChord = false;
	double ChordAt = 0.0;
	for (int Frame = 0; Frame < 60 * 9; ++Frame)
	{
		const double T = Frame * kAIDt;
		Script.Advance(EGTFlowState::Wall, 1, T, T);
		FGTRawInput Raw = GTAICab();
		Script.Overlay(Raw);
		const FGTArcadeInputFrame F = Mapper.Update(Raw, kAIDt, true, true);
		if (T < 2.5) { bP2Confirmed = bP2Confirmed || F.Player[1].Flow.bConfirm; bP1SawP2 = bP1SawP2 || !GTAIFlowEmpty(F.Player[0].Flow); }
		else if (T < 4.5) { bP1Moved = bP1Moved || F.Player[0].Flow.MoveX == -1; bP2SawP1 = bP2SawP1 || !GTAIFlowEmpty(F.Player[1].Flow); }
		if (Guard.Update(kAIDt, Raw) == EGTQuitReason::StaffChord) { bChord = true; ChordAt = T; }
	}
	GT_CHECK(bP2Confirmed && !bP1SawP2 && bP1Moved && !bP2SawP1);
	GT_CHECK(bChord);
	GT_CHECK_RANGE(ChordAt, 6.95, 7.1);                                                                    // both admin buttons from 5.0 s: the exit at 7.0 s
}

// ---------------------------------------------------------------------------------------------------------------------
// The key logger's model
// ---------------------------------------------------------------------------------------------------------------------

GT_TEST(arcade_keylog_keeps_first_seen_order_held_keys_and_ignores_repeats)
{
	FGTArcadeKeyLog Log;
	GT_CHECK(Log.GetKeys().empty() && Log.HeldCount() == 0 && Log.HeldText().empty() && Log.ExitProgress() == 0.0);
	GT_CHECK(Log.Down("LeftControl", false));
	GT_CHECK(!Log.Down("LeftControl", true));                       // the keyboard's auto-repeat
	GT_CHECK(!Log.Down("LeftControl", false));                      // a second down without an up is a repeat as well
	GT_CHECK(Log.Down("LeftAlt", false));
	GT_CHECK(Log.Down("Z", false));
	GT_CHECK_EQ(Log.HeldCount(), 3);
	GT_CHECK(Log.HeldText() == "LeftControl + LeftAlt + Z");
	Log.Up("LeftAlt");
	GT_CHECK(Log.HeldText() == "LeftControl + Z");
	GT_CHECK(Log.Down("LeftAlt", false));                           // pressed again: it is now the newest held key, but keeps its place in the first-seen order
	GT_CHECK(Log.HeldText() == "LeftControl + Z + LeftAlt");
	GT_CHECK(Log.HeldText(" ") == "LeftControl Z LeftAlt");
	GT_CHECK_EQ(Log.GetKeys().size(), 3);
	GT_CHECK(Log.GetKeys()[0].Name == "LeftControl" && Log.GetKeys()[1].Name == "LeftAlt" && Log.GetKeys()[2].Name == "Z");
	GT_CHECK(Log.GetKeys()[0].Presses == 1 && Log.GetKeys()[0].Repeats == 2 && Log.GetKeys()[1].Presses == 2 && Log.GetKeys()[2].Presses == 1);
	// Left and right are different keys.
	GT_CHECK(Log.Down("RightControl", false));
	GT_CHECK_EQ(Log.GetKeys().size(), 4);
	// A key-up for a key never seen going down (held before the logger started) is ignored; a repeat for one is its first press.
	Log.Up("F13");
	GT_CHECK_EQ(Log.GetKeys().size(), 4);
	GT_CHECK(Log.Down("Five", true));
	GT_CHECK(Log.GetKeys().back().Name == "Five" && Log.GetKeys().back().Presses == 1 && Log.GetKeys().back().bHeld);
	// Losing the keyboard releases everything (the key-ups will never arrive).
	Log.ReleaseAll();
	GT_CHECK(Log.HeldCount() == 0 && Log.HeldText().empty());
	GT_CHECK(Log.Down("LeftControl", false));                       // and the next down is a press again
	GT_CHECK_EQ(Log.GetKeys()[0].Presses, 2);
	// An empty name is never kept, and the list is bounded.
	GT_CHECK(Log.Down("", false) && Log.GetKeys().size() == 5);
	FGTArcadeKeyLog Full;
	for (int I = 0; I < 500; ++I) { Full.Down("Key" + std::to_string(I), false); }
	GT_CHECK_EQ(Full.GetKeys().size(), FGTArcadeKeyLog::MaxKeys);
}

GT_TEST(arcade_keylog_ends_after_one_key_is_held_for_three_seconds)
{
	FGTArcadeKeyLog Log;
	Log.Down("One", false);
	double T = 0.0;
	bool bExit = false;
	for (int I = 0; I < 60 * 10 && !bExit; ++I) { T += kAIDt; bExit = Log.Tick(kAIDt); if (!bExit && T < 2.9) { GT_CHECK(!Log.HasExited()); } }
	GT_CHECK(bExit && Log.HasExited() && Log.GetExitKey() == "One");
	GT_CHECK_RANGE(T, 2.98, 3.03);
	GT_CHECK_NEAR(Log.ExitProgress(), 1.0, 1e-12);
	GT_CHECK(!Log.Tick(kAIDt));                                     // once
	// Taps and short holds never end it: a key pressed for 2.5 s again and again for a minute, and many keys tapped in turn.
	FGTArcadeKeyLog Taps;
	for (int Round = 0; Round < 20; ++Round)
	{
		Taps.Down("LeftShift", false);
		for (int I = 0; I < 150; ++I) { GT_CHECK(!Taps.Tick(kAIDt)); }
		GT_CHECK_RANGE(Taps.ExitProgress(), 0.80, 0.86);
		Taps.Up("LeftShift");
		GT_CHECK(!Taps.Tick(kAIDt));
		GT_CHECK_EQ(Taps.ExitProgress(), 0.0);
	}
	// Auto-repeat while held does not restart the clock; losing the keyboard does.
	FGTArcadeKeyLog Repeat;
	Repeat.Down("Z", false);
	bool bRepeatExit = false;
	for (int I = 0; I < 60 * 4 && !bRepeatExit; ++I) { Repeat.Down("Z", true); bRepeatExit = Repeat.Tick(kAIDt); }
	GT_CHECK(bRepeatExit);
	FGTArcadeKeyLog Focus;
	Focus.Down("Z", false);
	for (int I = 0; I < 150; ++I) { Focus.Tick(kAIDt); }
	Focus.ReleaseAll();
	for (int I = 0; I < 600; ++I) { GT_CHECK(!Focus.Tick(kAIDt)); }
	GT_CHECK(!Focus.Tick(-1.0) && !Focus.Tick(0.0));                // a bad frame time is no time
	// An axis (a trackball rolling, a pad's stick held over) shows as held but never ends the session, however long it lasts; a key still does while the axis moves.
	FGTArcadeKeyLog Axis;
	GT_CHECK(Axis.Down("MouseX", false, true) && Axis.IsHeld("MouseX") && Axis.GetKeys()[0].bAxis);
	for (int I = 0; I < 600; ++I) { GT_CHECK(!Axis.Tick(kAIDt)); }
	GT_CHECK_EQ(Axis.ExitProgress(), 0.0);
	GT_CHECK(Axis.Down("LeftControl", false) && !Axis.GetKeys()[1].bAxis);
	bool bAxisExit = false;
	for (int I = 0; I < 200 && !bAxisExit; ++I) { bAxisExit = Axis.Tick(kAIDt); }
	GT_CHECK(bAxisExit && Axis.GetExitKey() == "LeftControl");
	Axis.Up("MouseX");
	GT_CHECK(!Axis.IsHeld("MouseX") && Axis.IsHeld("LeftControl") && !Axis.IsHeld("NeverSeen"));
}

GT_TEST(arcade_keylog_lines_name_the_expected_control_and_the_report_lists_what_was_not_pressed)
{
	GT_CHECK(FGTArcadeKeyLog::Role("LeftControl") == "P1 button 1" && FGTArcadeKeyLog::Role("Two") == "P2 Start" && FGTArcadeKeyLog::Role("Escape") == "Admin A");
	GT_CHECK(FGTArcadeKeyLog::Role("RightControl").empty() && FGTArcadeKeyLog::Role("Tab").empty());
	FGTArcadeKeyLog Log;
	Log.Down("LeftControl", false);
	Log.Down("LeftAlt", false);
	const std::string Line = Log.EventLine("down", "LeftAlt", 164, 0);
	GT_CHECK_MSG(Line == "GTKEYLOG down LeftAlt  vk 164  char 0  held LeftControl + LeftAlt  table P1 button 2 (UNVERIFIED)", "%s", Line.c_str());
	Log.Up("LeftAlt");
	Log.Up("LeftControl");
	GT_CHECK(Log.EventLine("up", "LeftControl", 162, 0) == "GTKEYLOG up LeftControl  vk 162  char 0  held -  table P1 button 1 (UNVERIFIED)");
	Log.Down("Tab", false);
	GT_CHECK(Log.EventLine("down", "Tab", 9, 9) == "GTKEYLOG down Tab  vk 9  char 9  held Tab  table -");
	// The report: the keys in the order first pressed, then every table row with pressed or NOT pressed, then the keys the table does not use.
	const std::vector<std::string> Report = Log.Report();
	GT_CHECK_EQ(Report.size(), 1 + 3 + 1 + 30 + 1);
	GT_CHECK(Report[0].find("3 different key(s)") != std::string::npos);
	GT_CHECK(Report[1].find(" 1  LeftControl") != std::string::npos && Report[1].find("P1 button 1") != std::string::npos);
	GT_CHECK(Report[3].find(" 3  Tab") != std::string::npos);
	GT_CHECK(Report[4].find("30 of 30 rows UNVERIFIED") != std::string::npos);
	int Pressed = 0, NotPressed = 0;
	for (size_t I = 5; I < 35; ++I)
	{
		if (Report[I].find("NOT pressed") != std::string::npos) { ++NotPressed; }
		else if (Report[I].find("pressed") != std::string::npos) { ++Pressed; }
	}
	GT_CHECK_EQ(Pressed, 2);
	GT_CHECK_EQ(NotPressed, 28);
	GT_CHECK(Report[5 + 4].find("P1 button 1") != std::string::npos && Report[5 + 4].find("expects LeftControl") != std::string::npos && Report[5 + 4].find("NOT") == std::string::npos);
	GT_CHECK(Report.back() == "GTKEYLOG keys pressed that the table does not use: Tab");
	FGTArcadeKeyLog Empty;
	GT_CHECK(Empty.Report().back() == "GTKEYLOG keys pressed that the table does not use: none");
	// No line is anything a player would read as part of the game, and none names the conference.
	for (const std::string& L : Report) { GT_CHECK(L.rfind("GTKEYLOG", 0) == 0 && L.find("ITSEC") == std::string::npos); }
}
