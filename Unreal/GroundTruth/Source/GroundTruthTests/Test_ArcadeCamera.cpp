// TERRAIN RUN ARCADE camera and cue logic (2026-12-08): the trackball's free-look gimbal, the ghost intro, the score to beat, the EASY chevron trail, and the instant retry in the flow.
#include "Arcade/GTArcadeCamera.h"
#include "Flow/GTFlowController.h"
#include "GTTestHarness.h"
#include "UI/GTUILogic.h"

namespace
{
	void GTACRun(GTArcade::FBallLook& L, double Seconds, double CountsX, double CountsY)
	{
		for (double T = 0.0; T < Seconds; T += 1.0 / 60.0) { L.Update(1.0 / 60.0, CountsX, CountsY, true); }
	}
}

GT_TEST(arcade_camera_ball_travel_pans_the_gimbal_clamped_and_smoothed)
{
	GTArcade::FBallLook L;
	L.Update(1.0 / 60.0, 20.0, 0.0, true);
	GT_CHECK(L.X > 0.0 && L.X < 0.05);                                 // one flick moves it a little, not at once
	GTACRun(L, 1.0, 40.0, 40.0);                                       // hard travel for a second
	GT_CHECK(L.X <= GTArcade::kBallLookMaxYaw + 1.e-9 && L.X > 0.95);
	GT_CHECK(L.Y <= GTArcade::kBallLookMaxPitch + 1.e-9 && L.Y > 0.7);
	GTACRun(L, 1.0, -80.0, -80.0);
	GT_CHECK(L.X < 0.0 && L.X >= -GTArcade::kBallLookMaxYaw - 1.e-9);
}

GT_TEST(arcade_camera_ball_look_holds_then_rubber_bands_back_after_one_and_a_half_seconds)
{
	GTArcade::FBallLook L;
	GTACRun(L, 0.5, 120.0, 0.0);
	const double Held = L.X;
	GT_CHECK(Held > 0.5);
	GTACRun(L, 1.4, 0.0, 0.0);                                         // 1.4 s of nothing: still where it was left
	GT_CHECK(std::fabs(L.X - Held) < 0.01);
	GTACRun(L, 0.3, 0.0, 0.0);                                         // past 1.5 s: on its way back
	GT_CHECK(L.X < Held - 0.02);
	GTACRun(L, 3.0, 0.0, 0.0);
	GT_CHECK(std::fabs(L.X) < 0.01 && std::fabs(L.Y) < 0.01);        // back behind the tail
	// new travel during the return takes over from where it is, and the idle clock restarts
	GTArcade::FBallLook M;
	GTACRun(M, 0.4, 150.0, 0.0);
	GTACRun(M, 1.8, 0.0, 0.0);
	const double Mid = M.X;
	GTACRun(M, 0.2, 100.0, 0.0);
	GT_CHECK(M.X > Mid);
}

GT_TEST(arcade_camera_ball_look_is_off_when_not_a_solo_flight)
{
	GTArcade::FBallLook L;
	GTACRun(L, 0.5, 120.0, 0.0);
	L.Update(1.0 / 60.0, 500.0, 0.0, false);
	GT_CHECK(L.X == 0.0 && L.Y == 0.0 && L.IsOff());
}

GT_TEST(arcade_camera_ghost_intro_runs_out_hold_back_then_the_countdown_may_start)
{
	GTArcade::FGhostIntro I;
	I.Begin(true);
	GT_CHECK(I.IsActive() && I.Blend() == 0.0);
	double T = 0.0;
	double Peak = 0.0;
	bool bHeld = false;
	while (I.IsActive() && T < 20.0)
	{
		I.Tick(1.0 / 60.0, false);
		T += 1.0 / 60.0;
		Peak = std::max(Peak, I.Blend());
		if (I.GetStage() == GTArcade::FGhostIntro::EStage::Hold) { bHeld = true; GT_CHECK(I.Blend() == 1.0); }
	}
	GT_CHECK(bHeld && Peak == 1.0);
	GT_CHECK(!I.IsActive() && I.Blend() == 0.0);
	const double Total = GTArcade::kGhostIntroOutSeconds + GTArcade::kGhostIntroHoldSeconds + GTArcade::kGhostIntroBackSeconds;
	GT_CHECK(std::fabs(T - Total) < 0.05);
	GT_CHECK(GTArcade::kGhostIntroHoldSeconds >= 2.4 && GTArcade::kGhostIntroHoldSeconds <= 2.6);   // the ~2.5 s hold
}

GT_TEST(arcade_camera_ghost_intro_without_a_ghost_is_no_intro_and_any_button_skips_with_a_quick_pan_back)
{
	GTArcade::FGhostIntro None;
	None.Begin(false);
	GT_CHECK(!None.IsActive());
	GTArcade::FGhostIntro I;
	I.Begin(true);
	for (int K = 0; K < 90; ++K) { I.Tick(1.0 / 60.0, false); }          // 1.5 s: in the hold
	GT_CHECK(I.GetStage() == GTArcade::FGhostIntro::EStage::Hold);
	I.Tick(1.0 / 60.0, true);                                          // a button
	GT_CHECK(I.GetStage() == GTArcade::FGhostIntro::EStage::Back);
	double T = 0.0;
	double Last = I.Blend();
	while (I.IsActive() && T < 5.0)
	{
		I.Tick(1.0 / 60.0, false);
		T += 1.0 / 60.0;
		GT_CHECK(I.Blend() <= Last + 1.e-9);                           // a smooth way back, never a jump forward
		Last = I.Blend();
	}
	GT_CHECK(!I.IsActive() && T < 0.6);
	// the press that started the Launch is not a skip
	GTArcade::FGhostIntro J;
	J.Begin(true);
	J.Tick(1.0 / 60.0, true);
	GT_CHECK(J.GetStage() == GTArcade::FGhostIntro::EStage::Out);
}

GT_TEST(arcade_camera_intro_shot_looks_at_the_aircraft_from_ahead_and_to_the_side)
{
	const FGTVec3 P(100.0, 200.0, 50.0);
	const FGTChaseCameraPose S = GTArcade::IntroShot(P, 0.0, 2.4, 0.0);   // heading north
	GT_CHECK(S.PositionM.Y > P.Y && S.PositionM.X > P.X && S.PositionM.Z > P.Z);
	const FGTVec3 ToAircraft = (P - S.PositionM).GetSafeNormal();
	GT_CHECK(S.ForwardDir.Dot(ToAircraft) > 0.98);
}

GT_TEST(arcade_camera_intro_shot_fills_most_of_the_screen_for_a_drone_a_wing_and_a_jet)
{
	const double Sizes[3] = { 0.33, 2.6, 14.0 };
	for (const double Size : Sizes)
	{
		const FGTVec3 P(0.0, 0.0, 100.0);
		const FGTChaseCameraPose S = GTArcade::IntroShot(P, 0.7, Size, 0.0);
		const double D = (P - S.PositionM).Size();
		// The aircraft's size over the width of the view at that distance is the fill: 70 percent, in every case.
		const double Width = 2.0 * D * std::tan(0.5 * S.FovDegrees * 3.14159265358979323846 / 180.0);
		GT_CHECK(std::fabs(Size / Width - GTArcade::kGhostIntroFillFraction) < 0.05);
	}
}

GT_TEST(arcade_camera_score_to_beat_is_the_best_stored_row_of_that_aircraft)
{
	std::vector<FGTLeaderRow> Rows(3);
	Rows[0].Aircraft = "PETREL"; Rows[0].Points = 9000;
	Rows[1].Aircraft = "LANTERN"; Rows[1].Points = 8000;
	Rows[2].Aircraft = "LANTERN"; Rows[2].Points = 7000;
	GT_CHECK(GTArcade::ScoreToBeat(Rows, "LANTERN") == 8000);
	GT_CHECK(GTArcade::ScoreToBeat(Rows, "PETREL") == 9000);
	GT_CHECK(GTArcade::ScoreToBeat(Rows, "MOTH") == -1);
	GT_CHECK(GTArcade::ScoreToBeat({}, "LANTERN") == -1);
}

GT_TEST(arcade_camera_easy_is_the_multirotors_exactly_as_the_mission_list_says)
{
	for (int I = 0; I < static_cast<int>(EGTAircraftId::Count); ++I)
	{
		const EGTAircraftId Id = static_cast<EGTAircraftId>(I);
		GT_CHECK(GTArcade::IsEasyAircraft(Id) == (std::string(GTUI::DifficultyOf(GTAircraftName(Id))) == "EASY"));
	}
}

GT_TEST(arcade_camera_chevron_trail_flows_between_two_gates_and_fades_with_distance)
{
	const FGTVec3 A(0.0, 0.0, 100.0), B(0.0, 400.0, 100.0);
	GTArcade::FChevronConfig C;
	std::vector<GTArcade::FChevron> Near, Later, Far, Short;
	GTArcade::ChevronTrail(A, B, FGTVec3(0.0, -10.0, 105.0), 1.0, C, Near);
	GT_CHECK(Near.size() >= 6 && static_cast<int>(Near.size()) <= C.MaxCount);
	for (const GTArcade::FChevron& V : Near)
	{
		GT_CHECK(V.PositionM.Y > 0.0 && V.PositionM.Y < 400.0);        // between the gates
		GT_CHECK(V.Dir.Y > 0.99);                                      // pointing at the next gate
		GT_CHECK(V.Alpha > 0.0 && V.Alpha <= C.BaseAlpha + 1.e-9);     // subtle
	}
	GTArcade::ChevronTrail(A, B, FGTVec3(0.0, -10.0, 105.0), 1.5, C, Later);
	GT_CHECK(!Later.empty() && Later[0].PositionM.Y != Near[0].PositionM.Y);   // it moves
	// the same inputs give the same stream
	std::vector<GTArcade::FChevron> Again;
	GTArcade::ChevronTrail(A, B, FGTVec3(0.0, -10.0, 105.0), 1.0, C, Again);
	GT_CHECK(Again.size() == Near.size() && Again[0].PositionM.Y == Near[0].PositionM.Y);
	// seen from far away the same chevrons are fainter (or gone)
	GTArcade::ChevronTrail(A, B, FGTVec3(0.0, 0.0, 100.0 + 550.0), 1.0, C, Far);
	double NearSum = 0.0, FarSum = 0.0;
	for (const GTArcade::FChevron& V : Near) { NearSum += V.Alpha; }
	for (const GTArcade::FChevron& V : Far) { FarSum += V.Alpha; }
	GT_CHECK(FarSum < NearSum);
	GTArcade::ChevronTrail(A, FGTVec3(0.0, 10.0, 100.0), FGTVec3(0.0, -10.0, 105.0), 1.0, C, Short);
	GT_CHECK(Short.empty());                                           // gates too close for a trail
	// straight up: no degenerate side vector
	std::vector<GTArcade::FChevron> Up;
	GTArcade::ChevronTrail(A, FGTVec3(0.0, 0.0, 300.0), FGTVec3(10.0, 0.0, 120.0), 1.0, C, Up);
	GT_CHECK(!Up.empty() && std::fabs(Up[0].Side.Size() - 1.0) < 1.e-6);
}

namespace
{
	FGTFlowController GTACMakeCrashed(bool bInstant)
	{
		FGTFlowController C;
		C.Config.bInstantRetry = bInstant;
		C.SetFinishedAircraft({EGTAircraftId::Petrel});
		C.Reset();
		return C;
	}

	/** Walks a controller to the crashed Debrief (Wall -> Choose -> Brief -> Drop -> Launch -> Fly -> Debrief) and returns it there. */
	void GTACToCrashDebrief(FGTFlowController& C)
	{
		FGTFlowHostStatus Host;
		FGTFlowInput Press;
		auto Tick = [&](double Dt, const FGTFlowInput& In) { return C.Tick(Dt, In, Host); };
		Host.bMissionReady = true;
		Press.bConfirm = true;
		for (int K = 0; K < 60 && C.GetState() != EGTFlowState::Fly; ++K)
		{
			Tick(1.0, (K % 2 == 0) ? Press : FGTFlowInput());
		}
		GT_CHECK(C.GetState() == EGTFlowState::Fly);
		Host.bRunFinished = true;
		Host.Outcome = EGTRunOutcome::Crashed;
		for (int K = 0; K < 10 && C.GetState() == EGTFlowState::Fly; ++K) { Tick(1.0, FGTFlowInput()); }
		GT_CHECK(C.GetState() == EGTFlowState::Debrief);
	}
}

GT_TEST(arcade_camera_instant_retry_goes_from_the_crash_screen_straight_to_fly_in_the_press_frame)
{
	FGTFlowController C = GTACMakeCrashed(true);
	GTACToCrashDebrief(C);
	FGTFlowHostStatus Host;
	Host.bRunFinished = true;
	Host.Outcome = EGTRunOutcome::Crashed;
	FGTFlowInput Press;
	Press.bConfirm = true;
	const FGTFlowEvents Early = C.Tick(0.25, Press, Host);
	GT_CHECK(!Early.bInstantRetry && C.GetState() == EGTFlowState::Debrief);
	C.Tick(0.25, FGTFlowInput(), Host);
	const FGTFlowEvents E = C.Tick(1.0 / 60.0, Press, Host);
	GT_CHECK(E.bFlyAgain && E.bInstantRetry && E.bStartRun);
	GT_CHECK(C.GetState() == EGTFlowState::Fly);
}

GT_TEST(arcade_camera_instant_retry_button_two_held_one_second_retries_and_a_tap_is_exit)
{
	FGTFlowController C = GTACMakeCrashed(true);
	GTACToCrashDebrief(C);
	FGTFlowHostStatus Host;
	Host.bRunFinished = true;
	Host.Outcome = EGTRunOutcome::Crashed;
	C.Tick(5.0, FGTFlowInput(), Host);
	FGTFlowInput Tap;
	Tap.bBack = true;
	Tap.bBackHeld = true;
	C.Tick(1.0 / 60.0, Tap, Host);
	GT_CHECK(C.GetState() == EGTFlowState::Debrief);                   // a tap on Back does not leave the crash screen
	FGTFlowInput Held;
	Held.bBackHeld = true;
	FGTFlowEvents Last;
	double T = 0.0;
	while (C.GetState() == EGTFlowState::Debrief && T < 3.0) { Last = C.Tick(1.0 / 60.0, Held, Host); T += 1.0 / 60.0; }
	GT_CHECK(Last.bInstantRetry && C.GetState() == EGTFlowState::Fly);
	GT_CHECK(T > 0.9 && T < 1.2);
	// released before the second: no retry, and the release is EXIT (a tap of Back leaves for the Wall)
	FGTFlowController D = GTACMakeCrashed(true);
	GTACToCrashDebrief(D);
	D.Tick(5.0, FGTFlowInput(), Host);
	for (int K = 0; K < 40; ++K) { D.Tick(1.0 / 60.0, Held, Host); }
	const FGTFlowEvents Out = D.Tick(1.0 / 60.0, FGTFlowInput(), Host);
	GT_CHECK(Out.bEndSession && !Out.bInstantRetry && D.GetState() == EGTFlowState::Wall);
}

GT_TEST(arcade_camera_without_instant_retry_fly_again_is_still_the_brief_and_launch)
{
	FGTFlowController C = GTACMakeCrashed(false);
	GTACToCrashDebrief(C);
	FGTFlowHostStatus Host;
	Host.bRunFinished = true;
	Host.Outcome = EGTRunOutcome::Crashed;
	C.Tick(5.0, FGTFlowInput(), Host);
	FGTFlowInput Press;
	Press.bConfirm = true;
	const FGTFlowEvents E = C.Tick(1.0 / 60.0, Press, Host);
	GT_CHECK(E.bFlyAgain && !E.bInstantRetry && C.GetState() == EGTFlowState::Brief);
}

GT_TEST(arcade_camera_the_launch_clock_holds_while_the_ghost_intro_runs)
{
	FGTFlowController C = GTACMakeCrashed(false);
	FGTFlowHostStatus Host;
	Host.bMissionReady = true;
	FGTFlowInput Press;
	Press.bConfirm = true;
	for (int K = 0; K < 60 && C.GetState() != EGTFlowState::Launch; ++K) { C.Tick(1.0, (K % 2 == 0) ? Press : FGTFlowInput(), Host); }
	GT_CHECK(C.GetState() == EGTFlowState::Launch);
	Host.bLaunchIntro = true;
	for (int K = 0; K < 20; ++K) { C.Tick(1.0, FGTFlowInput(), Host); }   // 20 s of intro: still Launch, clock at 0
	GT_CHECK(C.GetState() == EGTFlowState::Launch && C.GetStateSeconds() == 0.0);
	Host.bLaunchIntro = false;
	FGTFlowEvents E;
	for (int K = 0; K < 10 && C.GetState() == EGTFlowState::Launch; ++K) { E = C.Tick(1.0, FGTFlowInput(), Host); }
	GT_CHECK(C.GetState() == EGTFlowState::Fly && E.bStartRun);       // then the pre-flight and the countdown run as ever
}
