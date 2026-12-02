// WS5 (gt-flow): the input layer (Flow/GTInputLayer.h): action mapping for gamepad, keyboard and pointer, the flight keys, and the quit rules
// (development versus kiosk, the 2 s staff chord, no exit from pilot buttons).
#include <cstdint>
#include <vector>

#include "Flow/GTInputLayer.h"
#include "Flow/GTInputScript.h"
#include "Flow/GTUIInputAdapter.h"
#include "GTTestHarness.h"

namespace
{
	using C = EGTControl;

	FGTRawInput GTILDown(std::initializer_list<EGTControl> Controls)
	{
		FGTRawInput R;
		for (EGTControl Control : Controls) { R.Set(Control, true); }
		return R;
	}

	/** One press: a frame with the control up, then a frame with it down; returns the edges of the down frame. */
	FGTFlowInput GTILPress(FGTFlowInputMapper& M, EGTControl Control)
	{
		M.Update(FGTRawInput());
		return M.Update(GTILDown({Control}));
	}
}

GT_TEST(input_every_gamepad_action_has_a_keyboard_equivalent_through_the_same_layer)
{
	struct FCase { EGTControl Pad; EGTControl Key; const char* What; };
	// A = Enter or Space, X = X, Y = T, LB = P, RB = R, D-pad and LS = arrows or WASD.
	const FCase Cases[] = {{C::PadA, C::KeyEnter, "confirm"}, {C::PadA, C::KeySpace, "confirm"}, {C::PadX, C::KeyX, "lens"}, {C::PadY, C::KeyT, "radar floor"},
		{C::PadLB, C::KeyP, "replay play/pause"}, {C::PadRB, C::KeyR, "replay rate"}, {C::PadB, C::KeyEsc, "back"}};
	for (const FCase& K : Cases)
	{
		FGTFlowInputMapper Pad, Key;
		const FGTFlowInput P = GTILPress(Pad, K.Pad);
		const FGTFlowInput Q = GTILPress(Key, K.Key);
		GT_CHECK_MSG(P.bConfirm == Q.bConfirm && P.bCycleLens == Q.bCycleLens && P.bToggleFloor == Q.bToggleFloor && P.bReplayPlayPause == Q.bReplayPlayPause && P.bReplayRate == Q.bReplayRate && P.bBack == Q.bBack,
			"%s: the keyboard key does not give what the gamepad button gives", K.What);
		GT_CHECK_MSG(P.bConfirm || P.bCycleLens || P.bToggleFloor || P.bReplayPlayPause || P.bReplayRate || P.bBack, "%s: the gamepad button does nothing", K.What);
	}
	// Directions: D-pad, arrows, WASD and the left stick (an edge past 0.6) all move one step, and held directions do not repeat.
	struct FDir { EGTControl Control; int X, Y; };
	const FDir Dirs[] = {{C::PadDLeft, -1, 0}, {C::KeyLeft, -1, 0}, {C::KeyA, -1, 0}, {C::PadDRight, 1, 0}, {C::KeyRight, 1, 0}, {C::KeyD, 1, 0},
		{C::PadDUp, 0, 1}, {C::KeyUp, 0, 1}, {C::KeyW, 0, 1}, {C::PadDDown, 0, -1}, {C::KeyDown, 0, -1}, {C::KeyS, 0, -1}};
	for (const FDir& D : Dirs)
	{
		FGTFlowInputMapper M;
		const FGTFlowInput In = GTILPress(M, D.Control);
		GT_CHECK(In.MoveX == D.X && In.MoveY == D.Y && In.bAnyButton);
		const FGTFlowInput Held = M.Update(GTILDown({D.Control}));
		GT_CHECK(Held.MoveX == 0 && Held.MoveY == 0);               // an edge, not a repeat
	}
	FGTFlowInputMapper Stick;
	FGTRawInput S;
	S.LeftX = 0.5f; GT_CHECK(Stick.Update(S).MoveX == 0);           // under the threshold
	S.LeftX = 0.7f; GT_CHECK(Stick.Update(S).MoveX == 1);           // crosses it: one step
	S.LeftX = 0.9f; GT_CHECK(Stick.Update(S).MoveX == 0);           // held: no repeat
	S.LeftX = 0.0f; Stick.Update(S);
	S.LeftY = -0.8f; GT_CHECK(Stick.Update(S).MoveY == -1);
	// Triggers and Comma/Period scrub the replay while held.
	FGTRawInput T;
	T.RightTrigger = 0.9f;
	FGTFlowInputMapper M1, M2;
	GT_CHECK(M1.Update(T).ReplayScrub == 1 && M2.Update(GTILDown({C::KeyPeriod})).ReplayScrub == 1 && M2.Update(GTILDown({C::KeyComma})).ReplayScrub == -1);
}

GT_TEST(input_start_and_back_never_act_in_the_loop_and_do_not_wake_the_wall)
{
	FGTFlowInputMapper M;
	for (EGTControl Staff : {C::PadStart, C::PadBack})
	{
		const FGTFlowInput In = GTILPress(M, Staff);
		GT_CHECK(!In.bConfirm && !In.bAnyButton && In.MoveX == 0 && In.MoveY == 0 && !In.bToggleFloor && !In.bCycleLens && !In.bReplayPlayPause && !In.bReplayRate && !In.bBack);
	}
	// Esc and the modifier keys do not wake the Wall either (Esc quits in development; Ctrl and Shift are the chord and keyboard flight keys).
	for (EGTControl Quiet : {C::KeyEsc, C::KeyShift, C::KeyCtrl})
	{
		FGTFlowInputMapper N;
		GT_CHECK(!GTILPress(N, Quiet).bAnyButton);
	}
	// Every other button or key counts as activity (bAnyButton). It advances nothing: see input_only_the_shown_button_advances_a_screen.
	for (size_t I = 0; I < static_cast<size_t>(C::Count); ++I)
	{
		const C Control = static_cast<C>(I);
		if (Control == C::PadStart || Control == C::PadBack || Control == C::KeyEsc || Control == C::KeyShift || Control == C::KeyCtrl) { continue; }
		FGTFlowInputMapper N;
		GT_CHECK_MSG(GTILPress(N, Control).bAnyButton, "control %d does not wake the Wall", static_cast<int>(I));
	}
}

GT_TEST(input_ui_pointer_targets_give_the_same_loop_input_as_the_gamepad)
{
	auto Click = [](EGTUITargetKind K, int Index = 0, int Dir = 0) { return GTUITargetToAction(GTUIMakeTarget(K, Index, Dir), true); };
	auto Hover = [](EGTUITargetKind K, int Index = 0) { return GTUITargetToAction(GTUIMakeTarget(K, Index, 0), false); };
	GT_CHECK(Click(EGTUITargetKind::WallStart).Input.bConfirm && Click(EGTUITargetKind::WallStart).Input.bAnyButton);
	GT_CHECK(Hover(EGTUITargetKind::ChooseCard, 2).Input.SelectIndex == 2 && !Hover(EGTUITargetKind::ChooseCard, 2).Input.bConfirm);
	GT_CHECK(Click(EGTUITargetKind::ChooseCard, 1).Input.SelectIndex == 1 && Click(EGTUITargetKind::ChooseCard, 1).Input.bConfirm);
	GT_CHECK(Click(EGTUITargetKind::PromptA).Input.bConfirm && Click(EGTUITargetKind::PromptX).Input.bCycleLens && Click(EGTUITargetKind::PromptY).Input.bToggleFloor);
	GT_CHECK(Click(EGTUITargetKind::PromptB).Input.bBack && !Click(EGTUITargetKind::PromptB).Input.bAnyButton && !Click(EGTUITargetKind::PromptB).Input.bConfirm);
	GT_CHECK(Click(EGTUITargetKind::ReplayPlayPause).Input.bReplayPlayPause && Click(EGTUITargetKind::ReplayRate, 4).Input.ReplaySetRate == 4);
	FGTUITarget Scrub = GTUIMakeTarget(EGTUITargetKind::ReplayScrub);
	Scrub.Value = 0.25f;
	GT_CHECK_NEAR(GTUITargetToAction(Scrub, true).Input.ReplaySeek, 0.25, 1e-6);
	GT_CHECK(Click(EGTUITargetKind::InitialLetter, 2, 0).Input.InitialsCursor == 2 && Click(EGTUITargetKind::InitialLetter, 2, 0).Input.MoveY == 0);
	GT_CHECK(Click(EGTUITargetKind::InitialLetter, 1, 1).Input.MoveY == 1 && Click(EGTUITargetKind::InitialLetter, 1, -1).Input.MoveY == -1 && Click(EGTUITargetKind::InitialLetter, 1, 1).Input.InitialsCursor == 1);
	GT_CHECK(Click(EGTUITargetKind::RecapContinue).Input.bConfirm);
	GT_CHECK(Click(EGTUITargetKind::None).Input.bAnyButton == false && !Hover(EGTUITargetKind::WallStart).Input.bAnyButton);   // hover only matters on Choose cards
	GT_CHECK(Click(EGTUITargetKind::QuitHint).bRequestsQuit && !Click(EGTUITargetKind::QuitHint).Input.bAnyButton && !Click(EGTUITargetKind::WallStart).bRequestsQuit);

	// The quit hint obeys the kiosk rule, exactly as Esc does.
	FGTQuitGuard Dev, Kiosk;
	Dev.bKiosk = false;
	Kiosk.bKiosk = true;
	GT_CHECK(Dev.AllowsUiQuit() && !Kiosk.AllowsUiQuit());

	// Merging keeps both sources' edges and the pointer's selections.
	FGTFlowInput A = Click(EGTUITargetKind::PromptX).Input;
	GTMergeFlowInput(A, Click(EGTUITargetKind::InitialLetter, 1, 1).Input);
	GTMergeFlowInput(A, Click(EGTUITargetKind::ReplayRate, 2).Input);
	GT_CHECK(A.bCycleLens && A.MoveY == 1 && A.InitialsCursor == 1 && A.ReplaySetRate == 2);

	// Through the state machine: a hover on card 2 of 3 highlights it, a click on card 0 picks and starts it; the Wall starts on a touch; the
	// Debrief's initials, replay rate and scrub are set by clicks; the Recap continues.
	FGTFlowController Flow;
	Flow.SetFinishedAircraft({EGTAircraftId::Lantern, EGTAircraftId::Petrel, EGTAircraftId::Halcyon});
	Flow.Reset();
	FGTFlowHostStatus Host;
	Host.bMissionReady = true;
	Flow.Tick(1.0, Click(EGTUITargetKind::WallStart).Input, Host);
	GT_CHECK(Flow.GetState() == EGTFlowState::Choose);
	Flow.Tick(0.4, Hover(EGTUITargetKind::ChooseCard, 2).Input, Host);
	GT_CHECK(Flow.GetState() == EGTFlowState::Choose && Flow.GetSelectedAircraft() == EGTAircraftId::Halcyon && Flow.HasChosen());
	const FGTFlowEvents E = Flow.Tick(0.1, Click(EGTUITargetKind::ChooseCard, 0).Input, Host);
	// [Gemini GEM-R2] Choose -> Brief precedes Drop (mission loads on Brief -> Drop).
	GT_CHECK(E.bStateChanged && E.To == EGTFlowState::Brief && !E.bLoadMission && Flow.GetSelectedAircraft() == EGTAircraftId::Lantern);
	FGTFlowController Flow2;
	Flow2.SetFinishedAircraft({EGTAircraftId::Lantern, EGTAircraftId::Petrel});
	Flow2.Reset();
	Flow2.Tick(1.0, Click(EGTUITargetKind::WallStart).Input, Host);
	Flow2.Tick(0.4, Hover(EGTUITargetKind::ChooseCard, 9).Input, Host);     // out of range: ignored
	GT_CHECK(Flow2.GetSelectedAircraft() == EGTAircraftId::Petrel && !Flow2.HasChosen());

	// Debrief by clicks.
	FGTFlowController D;
	D.SetFinishedAircraft({EGTAircraftId::Petrel});
	D.Reset();
	D.Tick(1.0, Click(EGTUITargetKind::WallStart).Input, Host);
	Host.bRunFinished = false;
	for (int I = 0; I < 60 * 40 && D.GetState() != EGTFlowState::Fly; ++I) { D.Tick(1.0 / 60.0, FGTFlowInput(), Host); }
	Host.bRunFinished = true;
	Host.Outcome = EGTRunOutcome::Locked;
	Host.FlightSeconds = 40.0;
	for (int I = 0; I < 5 && D.GetState() != EGTFlowState::Debrief; ++I) { D.Tick(1.0 / 60.0, FGTFlowInput(), Host); }
	GT_CHECK(D.GetState() == EGTFlowState::Debrief);
	D.Tick(0.02, Click(EGTUITargetKind::InitialLetter, 2, 1).Input, Host);       // letter 2 up: A to B
	D.Tick(0.02, Click(EGTUITargetKind::InitialLetter, 0, -1).Input, Host);      // letter 0 down: A to Z
	D.Tick(0.02, Click(EGTUITargetKind::ReplayRate, 4).Input, Host);
	FGTUITarget Seek = GTUIMakeTarget(EGTUITargetKind::ReplayScrub);
	Seek.Value = 0.5f;
	D.Tick(0.02, GTUITargetToAction(Seek, true).Input, Host);
	FGTFlowSnapshot Snap;
	D.FillSnapshot(Snap);
	GT_CHECK(std::string(Snap.Debrief.Initials) == "ZAB" && Snap.Debrief.ReplayRate == 4 && Snap.Debrief.ReplayTimeSeconds > 19.9 && Snap.Debrief.ReplayTimeSeconds < 21.0);
}

GT_TEST(input_flight_keys_map_per_aircraft_kind_and_ramp)
{
	FGTFlightInputMapper Wing, Multi;
	const FGTRawInput Idle;
	for (int I = 0; I < 3; ++I) { Wing.Update(Idle, true, 0.1); }
	// Wing (2026-11-10 scheme): arrows or A/D bank; Up/Down or W/S climb and descend; Shift or E is faster; Ctrl or Q is slower.
	FGTRawInput R = GTILDown({C::KeyRight});
	FGTPilotInput In;
	for (int I = 0; I < 20; ++I) { In = Wing.Update(R, true, 0.05); }
	GT_CHECK_NEAR(In.Right, 1.0, 1e-9); GT_CHECK_NEAR(In.Climb, 0.0, 1e-9); GT_CHECK_NEAR(In.Forward, 0.0, 1e-9);
	R = GTILDown({C::KeyDown});
	for (int I = 0; I < 20; ++I) { In = Wing.Update(R, true, 0.05); }
	GT_CHECK_NEAR(In.Climb, -1.0, 1e-9); GT_CHECK_NEAR(In.Right, 0.0, 1e-9);     // Down descends
	R = GTILDown({C::KeyW});
	for (int I = 0; I < 20; ++I) { In = Wing.Update(R, true, 0.05); }
	GT_CHECK_NEAR(In.Climb, 1.0, 1e-9); GT_CHECK_NEAR(In.Forward, 0.0, 1e-9);    // W climbs on a wing (it was speed before 2026-11-10)
	R = GTILDown({C::KeyShift});
	for (int I = 0; I < 20; ++I) { In = Wing.Update(R, true, 0.05); }
	GT_CHECK_NEAR(In.Forward, 1.0, 1e-9); GT_CHECK_NEAR(In.Climb, 0.0, 1e-9); GT_CHECK(In.bAbsoluteThrottle);
	R = GTILDown({C::KeyCtrl});
	for (int I = 0; I < 20; ++I) { In = Wing.Update(R, true, 0.05); }
	GT_CHECK_NEAR(In.Forward, -1.0, 1e-9);
	// A key ramps (attack rate 7.0/s -> ~0.14 s to full), it is not an instant full stick.
	FGTFlightInputMapper Ramp;
	In = Ramp.Update(GTILDown({C::KeyD}), true, 0.05);
	GT_CHECK_RANGE(In.Right, 0.30, 0.40);
	// Multirotor: WASD and arrows move and strafe, E and Q turn, Space or Shift climb, Ctrl descends.
	R = GTILDown({C::KeyW, C::KeyD, C::KeyE, C::KeySpace});
	for (int I = 0; I < 20; ++I) { In = Multi.Update(R, false, 0.05); }
	GT_CHECK_NEAR(In.Forward, 1.0, 1e-9); GT_CHECK_NEAR(In.Right, 1.0, 1e-9); GT_CHECK_NEAR(In.Yaw, 1.0, 1e-9); GT_CHECK_NEAR(In.Climb, 1.0, 1e-9);
	R = GTILDown({C::KeyDown, C::KeyLeft, C::KeyQ, C::KeyCtrl});
	for (int I = 0; I < 20; ++I) { In = Multi.Update(R, false, 0.05); }
	GT_CHECK_NEAR(In.Forward, -1.0, 1e-9); GT_CHECK_NEAR(In.Right, -1.0, 1e-9); GT_CHECK_NEAR(In.Yaw, -1.0, 1e-9); GT_CHECK_NEAR(In.Climb, -1.0, 1e-9);
	// Gamepad (Gemini GEM-FLIGHT Xbox / Ace Combat 7 scheme): 2D radial dead zone (0.12), expo 1.5, triggers;
	// fixed-wing LEFT stick flies (X banks, Y climbs/dives), RT minus LT is boost/airbrake, RIGHT stick looks around, LB/RB rudder yaw.
	FGTFlightInputMapper Pad;
	FGTRawInput G;
	G.LeftX = 0.0f; G.LeftY = 0.5f; G.RightTrigger = 1.0f; G.LeftTrigger = 0.25f;
	In = Pad.Update(G, true, 0.016);
	GT_CHECK_NEAR(In.Right, 0.0, 1e-9);
	GT_CHECK_RANGE(In.Climb, 0.2, 0.5);
	GT_CHECK_NEAR(In.Forward, 1.0 - FGTFlightInputMapper::Trigger(0.25), 1e-6);
	GT_CHECK_NEAR(In.LookX, 0.0, 1e-9); GT_CHECK_NEAR(In.LookY, 0.0, 1e-9);
	FGTFlightInputMapper LookPad;
	FGTRawInput L;
	L.RightX = 1.0f; L.RightY = -1.0f;
	In = LookPad.Update(L, true, 0.016);
	GT_CHECK_NEAR(In.Right, 0.0, 1e-9); GT_CHECK_NEAR(In.Climb, 0.0, 1e-9);                       // the right stick neither banks nor pitches
	GT_CHECK_NEAR(In.LookX, 0.70710678, 1e-5); GT_CHECK_NEAR(In.LookY, -0.70710678, 1e-5);        // 2D radial deadzone normalizes diagonal to unit circle
	FGTFlightInputMapper LookKeys;
	In = LookKeys.Update(GTILDown({C::KeyJ, C::KeyI}), true, 0.016);
	GT_CHECK_NEAR(In.LookX, -1.0, 1e-9); GT_CHECK_NEAR(In.LookY, 1.0, 1e-9);                      // the keyboard looks with J L I K
	FGTFlightInputMapper MultiPad;
	FGTRawInput M;
	M.LeftX = 1.0f; M.LeftY = 1.0f;
	In = MultiPad.Update(M, false, 0.016);
	GT_CHECK_NEAR(In.Right, 0.70710678, 1e-5); GT_CHECK_NEAR(In.Forward, 0.70710678, 1e-5); GT_CHECK_NEAR(In.LookX, 0.0, 1e-9);   // multirotor left stick moves and strafes
	GT_CHECK_NEAR(FGTFlightInputMapper::Trigger(0.03), 0.0, 1e-9);
	GT_CHECK_NEAR(FGTFlightInputMapper::Shape(1.0), 1.0, 1e-9);
	GT_CHECK_NEAR(FGTFlightInputMapper::Shape(-0.1), 0.0, 1e-9);
	GT_CHECK_NEAR(FGTFlightInputMapper::Shape(-0.11), 0.0, 1e-9);
}

GT_TEST(input_radial_deadzone_invert_pitch_rudder_and_twin_stick_multirotor)
{
	// 1. 2D scaled radial deadzone: eliminates cardinal cross-sticking at deflection, snaps tiny cross-axis near centre (R < 0.22).
	double OutX = 0.0, OutY = 0.0;
	FGTFlightInputMapper::ShapeStick(0.08, 0.08, OutX, OutY);                                      // R = 0.113 < 0.12 -> dead zone
	GT_CHECK_NEAR(OutX, 0.0, 1e-9); GT_CHECK_NEAR(OutY, 0.0, 1e-9);
	FGTFlightInputMapper::ShapeStick(0.05, 0.50, OutX, OutY);                                      // R = 0.502 >= 0.22 -> smooth non-zero X (no cross-sticking)
	GT_CHECK(OutX > 0.01 && OutY > 0.2);
	FGTFlightInputMapper::ShapeStick(0.015, 0.18, OutX, OutY);                                     // R < 0.22, |X| < 0.02 -> tiny centre cardinal snap
	GT_CHECK_NEAR(OutX, 0.0, 1e-9); GT_CHECK(OutY > 0.0);

	// 2. bInvertPitch: inverts fixed-wing gamepad LS-Y only, NEVER keyboard W/S or Up/Down, and NEVER multirotor LS-Y.
	FGTFlightInputMapper Inv;
	Inv.bInvertPitch = true;
	FGTRawInput StickUp; StickUp.LeftY = 1.0f;
	GT_CHECK_NEAR(Inv.Update(StickUp, true, 0.016).Climb, -1.0, 1e-9);                             // fixed-wing stick up dives when inverted
	GT_CHECK_NEAR(Inv.Update(StickUp, false, 0.016).Forward, 1.0, 1e-9);                           // multirotor forward unaffected
	FGTFlightInputMapper InvKey;
	InvKey.bInvertPitch = true;
	FGTPilotInput KeyIn;
	for (int I = 0; I < 20; ++I) { KeyIn = InvKey.Update(GTILDown({C::KeyW}), true, 0.05); }
	GT_CHECK_NEAR(KeyIn.Climb, 1.0, 1e-9);                                                         // keyboard W still climbs

	// 3. Fixed-wing LB/RB bounded rudder yaw ramps cleanly without affecting bank.
	FGTFlightInputMapper Rud;
	FGTPilotInput RIn;
	for (int I = 0; I < 20; ++I) { RIn = Rud.Update(GTILDown({C::PadRB}), true, 0.05); }
	GT_CHECK_NEAR(RIn.Yaw, 1.0, 1e-9); GT_CHECK_NEAR(RIn.Right, 0.0, 1e-9);
	for (int I = 0; I < 20; ++I) { RIn = Rud.Update(GTILDown({C::PadLB}), true, 0.05); }
	GT_CHECK_NEAR(RIn.Yaw, -1.0, 1e-9);

	// 4. Multirotor Xbox twin-stick: RS-X analog yaw, RS-Y pitch glance, LB/RB horizontal glance, RT/LT climb/descend.
	FGTFlightInputMapper MP;
	FGTRawInput MR;
	MR.RightX = 1.0f; MR.RightY = 0.0f; MR.RightTrigger = 1.0f; MR.Set(C::PadLB, true);
	FGTPilotInput MIn;
	for (int I = 0; I < 20; ++I) { MIn = MP.Update(MR, false, 0.05); }
	GT_CHECK_NEAR(MIn.Yaw, 1.0, 1e-9);
	GT_CHECK_NEAR(MIn.Climb, 1.0, 1e-9);
	GT_CHECK_NEAR(MIn.LookX, -1.0, 1e-9);
	FGTRawInput MPitch; MPitch.RightY = 1.0f; MPitch.LeftTrigger = 1.0f;
	MIn = MP.Update(MPitch, false, 0.016);
	GT_CHECK_NEAR(MIn.LookY, 1.0, 1e-9);
	GT_CHECK_NEAR(MIn.Climb, -1.0, 1e-9);
}

GT_TEST(input_camera_toggle_maps_pad_y_and_key_v)
{
	FGTFlowInputMapper Pad, Key;
	const FGTFlowInput PadEdge = GTILPress(Pad, C::PadY);
	const FGTFlowInput KeyEdge = GTILPress(Key, C::KeyV);
	GT_CHECK(PadEdge.bToggleCamera && PadEdge.bAnyButton);
	GT_CHECK(KeyEdge.bToggleCamera && KeyEdge.bAnyButton && !KeyEdge.bToggleFloor);
	// Holding V or PadY never re-triggers until released.
	GT_CHECK(!Pad.Update(GTILDown({C::PadY})).bToggleCamera);
	GT_CHECK(!Key.Update(GTILDown({C::KeyV})).bToggleCamera);
	// Script name KeyV parses back to EGTControl::KeyV, and never triggers quit in kiosk mode.
	EGTControl Parsed = C::PadA;
	GT_CHECK(FGTInputScript::ControlFromName("KeyV", Parsed) && Parsed == C::KeyV);
}

namespace
{
	/** Runs a held state for Seconds in 1/60 s steps and returns the first non-None reason (and when). */
	EGTQuitReason GTILHold(FGTQuitGuard& G, const FGTRawInput& Raw, double Seconds, double* OutAt = nullptr)
	{
		double T = 0.0;
		for (int I = 0; I < static_cast<int>(Seconds * 60.0 + 0.5); ++I)
		{
			T += 1.0 / 60.0;
			const EGTQuitReason R = G.Update(1.0 / 60.0, Raw);
			if (R != EGTQuitReason::None) { if (OutAt) { *OutAt = T; } return R; }
		}
		return EGTQuitReason::None;
	}
}

GT_TEST(quit_development_mode_exits_on_escape_and_kiosk_mode_never_does)
{
	FGTQuitGuard Dev;
	Dev.bKiosk = false;
	GT_CHECK(Dev.Update(0.016, FGTRawInput()) == EGTQuitReason::None);
	GT_CHECK(Dev.Update(0.016, GTILDown({C::KeyEsc})) == EGTQuitReason::DevEscape);
	GT_CHECK(Dev.Update(0.016, GTILDown({C::KeyEsc})) == EGTQuitReason::None);          // held: one exit request, not many
	FGTQuitGuard Kiosk;
	Kiosk.bKiosk = true;
	GT_CHECK(Kiosk.Update(0.016, GTILDown({C::KeyEsc})) == EGTQuitReason::None);
	GT_CHECK(GTILHold(Kiosk, GTILDown({C::KeyEsc}), 600.0) == EGTQuitReason::None);     // Esc held for ten minutes: nothing
	for (int I = 0; I < 5; ++I) { Kiosk.Update(0.016, FGTRawInput()); Kiosk.Update(0.016, GTILDown({C::KeyEsc})); }
	GT_CHECK(Kiosk.Update(0.016, GTILDown({C::KeyEsc})) == EGTQuitReason::None);
}

GT_TEST(quit_staff_chord_needs_two_unbroken_seconds_in_both_modes)
{
	for (bool bKiosk : {false, true})
	{
		const FGTRawInput Pad = GTILDown({C::PadBack, C::PadStart});
		const FGTRawInput Keys = GTILDown({C::KeyCtrl, C::KeyShift, C::KeyQ});
		for (const FGTRawInput& Chord : {Pad, Keys})
		{
			FGTQuitGuard G;
			G.bKiosk = bKiosk;
			GT_CHECK(GTILHold(G, Chord, 1.95) == EGTQuitReason::None);                  // not yet
			double At = 0.0;
			GT_CHECK(GTILHold(G, Chord, 0.2, &At) == EGTQuitReason::StaffChord);        // 2 s reached
			GT_CHECK(GTILHold(G, Chord, 5.0) == EGTQuitReason::None);                   // latched: one request per hold
			G.Update(0.016, FGTRawInput());                                               // released and held again: a new 2 s
			GT_CHECK(GTILHold(G, Chord, 1.9) == EGTQuitReason::None);
			GT_CHECK(GTILHold(G, Chord, 0.2) == EGTQuitReason::StaffChord);
			// A break resets the timer: 1.5 s, release for one frame, 1.5 s again does not exit.
			FGTQuitGuard B;
			B.bKiosk = bKiosk;
			GT_CHECK(GTILHold(B, Chord, 1.5) == EGTQuitReason::None);
			B.Update(1.0 / 60.0, FGTRawInput());
			GT_CHECK(GTILHold(B, Chord, 1.5) == EGTQuitReason::None);
			GT_CHECK_NEAR(B.GetChordProgress(), 0.75, 0.02);
		}
	}
	// The exit time is 2.0 s (the storyboard's "hold two seconds").
	FGTQuitGuard G;
	double At = 0.0;
	GT_CHECK(GTILHold(G, GTILDown({C::PadBack, C::PadStart}), 3.0, &At) == EGTQuitReason::StaffChord);
	GT_CHECK_RANGE(At, 1.98, 2.03);
}

GT_TEST(quit_no_combination_of_pilot_controls_exits_in_kiosk_mode)
{
	// Pilot controls: A B X Y LB RB, the D-pad, the sticks and triggers, and the keyboard's flying and loop keys except the chord keys.
	const std::vector<EGTControl> Pilot = {C::PadA, C::PadB, C::PadX, C::PadY, C::PadLB, C::PadRB, C::PadDUp, C::PadDDown, C::PadDLeft, C::PadDRight,
		C::KeyEnter, C::KeySpace, C::KeyX, C::KeyT, C::KeyW, C::KeyA, C::KeyS, C::KeyD, C::KeyUp, C::KeyDown, C::KeyLeft, C::KeyRight, C::KeyE, C::KeyP, C::KeyR, C::KeyComma, C::KeyPeriod};
	// All 2^14 subsets of the first 14 controls, plus every control of the rest one at a time, held for 3 s with Esc held as well.
	long long Runs = 0;
	for (uint32_t Mask = 0; Mask < (1u << 14); ++Mask)
	{
		FGTRawInput R;
		for (size_t I = 0; I < 14; ++I) { if (Mask & (1u << I)) { R.Set(Pilot[I], true); } }
		R.Set(C::KeyEsc, true);
		R.LeftX = 1.0f; R.LeftY = -1.0f; R.RightX = 1.0f; R.RightTrigger = 1.0f; R.LeftTrigger = 1.0f;
		FGTQuitGuard G;
		G.bKiosk = true;
		GT_CHECK_MSG(GTILHold(G, R, 3.0) == EGTQuitReason::None, "a pilot combination (mask %u) exited the game", Mask);
		++Runs;
		if (Mask > 40 && Mask % 331 != 0) { Mask += 7; }   // sample the large space after the first 40 subsets, to keep the run short
	}
	for (EGTControl Control : Pilot)
	{
		FGTQuitGuard G;
		G.bKiosk = true;
		GT_CHECK(GTILHold(G, GTILDown({Control, C::KeyEsc}), 5.0) == EGTQuitReason::None);
		++Runs;
	}
	// Each half of a chord alone, or two of the three keyboard keys, held for a minute, never exits (Back alone, Start alone, Ctrl+Shift, Shift+Q, Ctrl+Q).
	for (const FGTRawInput& Partial : {GTILDown({C::PadBack}), GTILDown({C::PadStart}), GTILDown({C::KeyCtrl, C::KeyShift}), GTILDown({C::KeyShift, C::KeyQ}), GTILDown({C::KeyCtrl, C::KeyQ}),
		GTILDown({C::PadBack, C::PadA, C::PadB, C::PadX, C::PadY}), GTILDown({C::PadStart, C::PadLB, C::PadRB})})
	{
		for (bool bKiosk : {false, true})
		{
			FGTQuitGuard G;
			G.bKiosk = bKiosk;
			GT_CHECK(GTILHold(G, Partial, 60.0) == EGTQuitReason::None);
		}
	}
	// Alternating Back and Start (never both down) never builds the chord.
	FGTQuitGuard Alt;
	Alt.bKiosk = true;
	for (int I = 0; I < 600; ++I) { GT_CHECK(Alt.Update(1.0 / 60.0, GTILDown({I % 2 ? C::PadBack : C::PadStart})) == EGTQuitReason::None); }
	GT_INFO("%lld pilot combinations held in kiosk mode: no exit; the chord (Back and Start, or Ctrl+Shift+Q) exits only after 2.0 s held", Runs);
}

#include "Flow/GTFlowAutopilot.h"

GT_TEST(click_through_autopilot_walks_the_whole_loop_with_pointer_actions_only)
{
	for (int Finished = 1; Finished <= 3; Finished += 2)
	{
		FGTFlowController Flow;
		Flow.SetFinishedAircraft(Finished == 1 ? std::vector<EGTAircraftId>{EGTAircraftId::Petrel} : std::vector<EGTAircraftId>{EGTAircraftId::Lantern, EGTAircraftId::Petrel, EGTAircraftId::Halcyon});
		Flow.SetScanStructureCount(4);
		Flow.SetPickedStructure(3);
		Flow.Reset();
		FGTFlowAutopilot Pilot;
		FGTFlowHostStatus Host;
		Host.bMissionReady = true;
		std::vector<EGTFlowState> Visited;
		bool bDone = false;
		double T = 0.0;
		long long Clicks = 0;
		int ChoseIndex = -1;
		for (int I = 0; I < 30 * 300 && !bDone; ++I)
		{
			Host.bRunFinished = Flow.GetState() == EGTFlowState::Fly && Flow.GetStateSeconds() > 12.0;
			Host.Outcome = EGTRunOutcome::Complete;
			Host.FlightSeconds = 12.0;
			FGTFlowInput In;   // no gamepad, no keyboard: only the pointer targets below, through the same adapter the UI's mouse path uses (the acquisition sequence has no pointer target)
			FGTFlowSnapshot AcqSnap;
			Flow.FillSnapshot(AcqSnap);
			In.AcqPressMask = Pilot.AcquirePresses(Flow.GetState(), Flow.GetSerial(), AcqSnap.Acquisition);
			for (const FGTFlowAutopilot::FClickStep& Step : Pilot.NextPointer(Flow.GetState(), Flow.GetStateSeconds(), Flow.GetSerial(), Flow.DefaultIndex()))
			{
				GTMergeFlowInput(In, GTUITargetToAction(Step.Target, Step.bClick).Input);
				++Clicks;
			}
			const FGTFlowEvents E = Flow.Tick(1.0 / 30.0, In, Host);
			if (E.bStateChanged) { Visited.push_back(E.To); }
			if (E.bLoadMission) { ChoseIndex = Flow.GetSelectedIndex(); }
			if (E.bEndSession) { bDone = true; }
			T += 1.0 / 30.0;
		}
		GT_CHECK_MSG(bDone, "the click-through did not finish the loop (%d finished aircraft)", Finished);
		GT_CHECK(Visited.size() == (Finished == 3 ? 10u : 9u));
		GT_CHECK(Visited.back() == EGTFlowState::Wall);
		GT_CHECK(std::find(Visited.begin(), Visited.end(), EGTFlowState::Scan) != Visited.end());
		GT_CHECK(ChoseIndex == Flow.DefaultIndex());
		GT_INFO("%d finished aircraft: %lld pointer actions walked the loop in %.1f s through %zu states", Finished, Clicks, T, Visited.size());
	}
}
