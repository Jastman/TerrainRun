// World load gate (Flow/GTLoadGate.h) and its hold in the loop (Flow/GTFlowController.h): the Wall and the Drop wait for fully loaded tiles; the Brief
// leads into a Launch beat (takeoff + 3-2-1) before Fly. Plain C++.
#include <vector>

#include "Flow/GTFlowController.h"
#include "Flow/GTLoadGate.h"
#include "GTTestHarness.h"

namespace
{
	FGTLoadSample LGS(int Tilesets, double Progress, bool bSupport = true)
	{
		FGTLoadSample S;
		S.TilesetCount = Tilesets;
		S.MinProgress = Progress;
		S.bSupportReady = bSupport;
		return S;
	}

	/** Ticks the gate in 1/60 s steps until it reports ready or Seconds pass; returns the time it took (or a negative number when it never became ready). */
	double LGRun(FGTLoadGate& G, double Seconds, const FGTLoadSample& S)
	{
		const int Steps = static_cast<int>(Seconds * 60.0);
		for (int I = 0; I < Steps; ++I) { if (G.Tick(1.0 / 60.0, S)) { return G.ElapsedSeconds(); } }
		return -1.0;
	}
}

GT_TEST(loadgate_never_opens_before_the_minimum_time_and_needs_a_stable_full_load)
{
	FGTLoadGate G;
	G.Begin(EGTLoadReason::Mission);
	const double T = LGRun(G, 10.0, LGS(3, 100.0));
	GT_CHECK(T >= G.Config.MinSeconds - 1.0e-9);                       // a fast load does not flash the screen
	GT_CHECK(T >= G.Config.StableSeconds - 1.0e-9);
	GT_CHECK(G.IsReady() && !G.TimedOut() && G.Progress() == 1.0);
	GT_CHECK(G.GetStage() == EGTLoadStage::Ready);
}

GT_TEST(loadgate_a_dip_in_progress_restarts_the_stable_window)
{
	FGTLoadGate G;
	G.Begin(EGTLoadReason::Mission);
	GT_CHECK(LGRun(G, 1.2, LGS(2, 100.0)) < 0.0);                    // fully loaded for 1.2 s, but the 1.5 s minimum has not passed
	GT_CHECK(!G.IsReady());
	G.Tick(1.0 / 60.0, LGS(2, 60.0));                                // Cesium asked for more tiles: the window restarts
	const double Before = G.ElapsedSeconds();
	const double T = LGRun(G, 5.0, LGS(2, 100.0));
	GT_CHECK(T >= Before + G.Config.StableSeconds - 1.0e-9);
}

GT_TEST(loadgate_waits_while_tiles_are_incomplete_and_times_out_with_a_flag)
{
	FGTLoadGate G;
	G.Config.TimeoutSeconds = 5.0;
	G.Begin(EGTLoadReason::Launch);
	const double T = LGRun(G, 10.0, LGS(2, 80.0));
	GT_CHECK(T >= 5.0 - 1.0e-9 && T < 5.0 + G.Config.FinishMinSeconds + G.Config.FinishExtraSeconds + 0.1);   // the cap, then the finishing sweep
	GT_CHECK(G.IsReady() && G.TimedOut() && G.Progress() == 1.0);   // continues, but says it gave up
	GT_CHECK(!G.IsStreamingComplete());
}

GT_TEST(loadgate_timeouts_are_per_reason_and_an_explicit_value_wins)
{
	FGTLoadGate A;
	A.Begin(EGTLoadReason::Launch);
	FGTLoadGate B;
	B.Begin(EGTLoadReason::Mission);
	GT_CHECK(A.TimeoutSecondsInUse() == A.Config.LaunchTimeoutSeconds);
	GT_CHECK(B.TimeoutSecondsInUse() == B.Config.MissionTimeoutSeconds);
	GT_CHECK(B.TimeoutSecondsInUse() < 75.0);                         // the old flat cap of 75 s was the complaint
	FGTLoadGate C;
	C.Config.TimeoutSeconds = 7.0;
	C.Begin(EGTLoadReason::Mission);
	GT_CHECK(C.TimeoutSecondsInUse() == 7.0);
}

GT_TEST(loadgate_bar_glides_at_any_frame_rate_even_when_the_raw_number_jumps)
{
	for (double Dt : { 1.0 / 60.0, 1.0 / 15.0, 0.25 })
	{
		FGTLoadGate G;
		G.Begin(EGTLoadReason::Mission);
		double Last = 0.0;
		double Worst = 0.0;
		bool bReady = false;
		for (int I = 0; I < 4000 && !bReady; ++I)
		{
			const double T = I * Dt;
			const double Raw = T < 2.0 ? 0.0 : (T < 2.5 ? 100.0 : (T < 4.0 ? 20.0 : (T < 9.0 ? 100.0 : 100.0)));   // a step up, a dip, then done
			bReady = G.Tick(Dt, LGS(2, Raw));
			const double Step = G.Progress() - Last;
			GT_CHECK(Step >= -1.0e-12);
			if (!bReady) { Worst = std::max(Worst, Step / Dt); }
			Last = G.Progress();
		}
		GT_CHECK(bReady && G.Progress() == 1.0);
		GT_CHECK(Worst <= G.Config.MaxSpeed * 1.25 + 1.0e-6);          // never faster than the speed limit, however big the frame
	}
}

GT_TEST(loadgate_bar_creeps_a_little_while_the_raw_number_is_stuck_but_never_lies)
{
	// 2026-11-30 (Jake: "make sure loading bar is accurate"): the creep used to carry a stuck 12 % load to 80 % on the bar. It now creeps at most
	// CreepLead ahead of the real progress, so the first seconds still move but a stuck load shows as stuck.
	FGTLoadGate G;
	G.Config.StallStartSeconds = 1.0e9;   // the stall release (own test below) would end this on purpose
	G.Begin(EGTLoadReason::Launch);
	double At2 = 0.0;
	double At25 = 0.0;
	for (int I = 0; I < 60 * 25; ++I)
	{
		G.Tick(1.0 / 60.0, LGS(2, 12.0));                               // Cesium sits at 12 percent
		if (I == 60 * 2) { At2 = G.Progress(); }
		if (I == 60 * 25 - 1) { At25 = G.Progress(); }
	}
	const double Real = 12.0 / G.Config.ReadyProgress * 0.95;
	GT_CHECK(At2 > Real);                                               // moving early, a little ahead of the raw number
	GT_CHECK(At25 <= Real + G.Config.CreepLead + 1.0e-6 && !G.IsReady());   // but never more than CreepLead ahead
}

GT_TEST(loadgate_ignores_the_stale_progress_of_the_previous_views)
{
	// Measured 2026-11-30 (Halcyon Drop): the first frame after Begin still reports the previous scene's 90.8 %, then 24.8 % once the new views count.
	// The bar used to latch that first frame and sit at ~85 % for the whole 30 s load.
	FGTLoadGate G;
	G.Begin(EGTLoadReason::Mission);
	for (int I = 0; I < 3; ++I) { G.Tick(1.0 / 60.0, LGS(1, 90.8)); }
	for (int I = 0; I < 60 * 3; ++I) { G.Tick(1.0 / 60.0, LGS(1, 24.8)); }
	GT_CHECK(G.Progress() <= 24.8 / G.Config.ReadyProgress * 0.95 + G.Config.CreepLead + 1.0e-6);
	GT_CHECK(G.BestProgress() < 25.0);
	// A longer stale stretch (a slow first frame) moves the bar by at most a sliver, and the bar then follows the real number.
	FGTLoadGate H;
	H.Begin(EGTLoadReason::Mission);
	H.Tick(1.0, LGS(1, 99.0));                                          // one long frame (the mission load itself)
	for (int I = 0; I < 30; ++I) { H.Tick(1.0 / 60.0, LGS(1, 99.0)); }   // half a second more of the old number
	for (int I = 0; I < 60 * 4; ++I) { H.Tick(1.0 / 60.0, LGS(1, 30.0)); }
	GT_CHECK(H.Progress() < 0.55);
}

GT_TEST(loadgate_stage_never_goes_backwards_when_progress_dips)
{
	FGTLoadGate G;
	G.Begin(EGTLoadReason::Mission);
	int Last = 0;
	for (int I = 0; I < 60 * 8; ++I)
	{
		const double Raw = (I / 20) % 2 == 0 ? 100.0 : 30.0;             // flips between full and a dip every third of a second
		G.Tick(1.0 / 60.0, LGS(2, Raw, (I % 90) > 10));
		GT_CHECK(static_cast<int>(G.GetStage()) >= Last);
		Last = static_cast<int>(G.GetStage());
	}
}

GT_TEST(loadgate_finishing_sweep_ends_exactly_at_one_and_only_then_is_ready)
{
	FGTLoadGate G;
	G.Begin(EGTLoadReason::Mission);
	bool bSawSweep = false;
	double Last = 0.0;
	for (int I = 0; I < 60 * 20; ++I)
	{
		const bool bReady = G.Tick(1.0 / 60.0, LGS(2, 100.0));
		GT_CHECK(G.Progress() >= Last - 1.0e-12);
		if (G.GetStage() == EGTLoadStage::Settling && !bReady) { bSawSweep = true; GT_CHECK(!G.IsReady()); }
		Last = G.Progress();
		if (bReady) { GT_CHECK(G.Progress() == 1.0 && G.IsReady()); break; }
	}
	GT_CHECK(bSawSweep && G.IsReady());
}

GT_TEST(loadgate_support_items_hold_the_gate_and_cap_the_bar)
{
	FGTLoadGate G;
	G.Begin(EGTLoadReason::Mission);
	LGRun(G, 6.0, LGS(2, 100.0, false));                              // tiles done, mission or hologram not
	GT_CHECK(!G.IsReady());
	GT_CHECK(G.Progress() <= 0.81);
	GT_CHECK(G.GetStage() == EGTLoadStage::Streaming || G.GetStage() == EGTLoadStage::Preparing);
	const double T = LGRun(G, 5.0, LGS(2, 100.0, true));
	GT_CHECK(T > 0.0 && G.IsReady());
}

GT_TEST(loadgate_shown_progress_is_monotonic_eased_and_below_one_until_ready)
{
	FGTLoadGate G;
	G.Begin(EGTLoadReason::Mission);
	double Last = 0.0;
	bool bReady = false;
	for (int I = 0; I < 60 * 20 && !bReady; ++I)
	{
		const double Raw = I < 60 * 4 ? 100.0 * I / (60.0 * 4.0) : (I < 60 * 6 ? 40.0 : 100.0);   // ramps up, dips back to 40, then finishes
		bReady = G.Tick(1.0 / 60.0, LGS(2, Raw));
		GT_CHECK(G.Progress() >= Last - 1.0e-12);                     // never goes backwards, even when Cesium's number dips
		if (!bReady) { GT_CHECK(G.Progress() < 1.0); }
		Last = G.Progress();
	}
	GT_CHECK(bReady && G.Progress() == 1.0);
}

GT_TEST(loadgate_with_no_tilesets_is_ready_once_the_support_items_are)
{
	FGTLoadGate G;
	G.Begin(EGTLoadReason::Launch);
	GT_CHECK(LGRun(G, 5.0, LGS(0, 0.0, true)) > 0.0);                // a flat test map: nothing to stream
	FGTLoadGate H;
	H.Begin(EGTLoadReason::Launch);
	GT_CHECK(LGRun(H, 5.0, LGS(0, 0.0, false)) < 0.0);               // still waiting on the mission
}

GT_TEST(flow_wall_and_drop_hold_while_the_world_loads_and_the_drop_clock_starts_after)
{
	FGTFlowController C;
	C.SetFinishedAircraft({EGTAircraftId::Petrel});
	C.Reset();
	FGTFlowHostStatus Host;
	Host.bWorldReady = false;
	FGTFlowInput Press;
	Press.bConfirm = true;
	for (int I = 0; I < 120; ++I) { GT_CHECK(!C.Tick(1.0 / 60.0, Press, Host).bStateChanged); }   // the Wall ignores A while loading
	GT_CHECK(C.GetState() == EGTFlowState::Wall);
	Host.bWorldReady = true;
	for (int I = 0; I < 12; ++I) { C.Tick(1.0 / 60.0, Press, Host); }                              // the guard restarted: 0.4 s not yet passed
	GT_CHECK(C.GetState() == EGTFlowState::Wall);
	bool bGo = false;
	for (int I = 0; I < 60 && !bGo; ++I) { bGo = C.Tick(1.0 / 60.0, Press, Host).To == EGTFlowState::Brief; }
	GT_CHECK(bGo && C.GetState() == EGTFlowState::Brief);
	// [Gemini GEM-R2] Confirm on Brief enters Drop (starts mission load).
	bool bLoad = false;
	for (int I = 0; I < 60 && !bLoad; ++I) { bLoad = C.Tick(1.0 / 60.0, Press, Host).bLoadMission; }
	GT_CHECK(bLoad && C.GetState() == EGTFlowState::Drop);

	// The next mission: the Drop's 8 s only start counting once the world is ready, however long loading takes.
	Host.bWorldReady = false;
	Host.bMissionReady = true;
	for (int I = 0; I < 60 * 40; ++I) { GT_CHECK(!C.Tick(1.0 / 60.0, FGTFlowInput(), Host).bStateChanged); }   // 40 s loading: no failure cap
	Host.bWorldReady = true;
	int Steps = 0;
	while (C.GetState() == EGTFlowState::Drop && Steps < 60 * 12) { C.Tick(1.0 / 60.0, FGTFlowInput(), Host); ++Steps; }
	GT_CHECK_RANGE(Steps / 60.0, 7.9, 8.2);
	GT_CHECK(C.GetState() == EGTFlowState::Launch);
}

GT_TEST(flow_a_failed_mission_still_leaves_the_drop_while_the_world_is_not_ready)
{
	FGTFlowController C;
	C.SetFinishedAircraft({EGTAircraftId::Petrel});
	C.Reset();
	FGTFlowHostStatus Host;
	C.Tick(1.0, [] { FGTFlowInput I; I.bConfirm = true; return I; }(), Host);          // Wall -> Brief
	C.Tick(1.0, [] { FGTFlowInput I; I.bConfirm = true; return I; }(), Host);          // Brief -> Drop
	GT_CHECK(C.GetState() == EGTFlowState::Drop);
	Host.bWorldReady = false;
	Host.bMissionFailed = true;
	const FGTFlowEvents E = C.Tick(1.0 / 60.0, FGTFlowInput(), Host);
	GT_CHECK(E.bError && E.bEndSession && C.GetState() == EGTFlowState::Wall);
}

GT_TEST(flow_brief_leads_into_a_takeoff_beat_and_a_321_countdown_before_fly)
{
	FGTFlowController C;
	C.SetFinishedAircraft({EGTAircraftId::Petrel});
	C.Reset();
	FGTFlowHostStatus Host;
	Host.bMissionReady = true;
	FGTFlowInput Press;
	Press.bConfirm = true;
	C.Tick(1.0, Press, Host);                                           // Wall -> Brief (GEM-R2)
	GT_CHECK(C.GetState() == EGTFlowState::Brief);
	for (int I = 0; I < 60; ++I) { C.Tick(1.0 / 60.0, FGTFlowInput(), Host); }
	const FGTFlowEvents ToDrop = C.Tick(1.0 / 60.0, Press, Host);       // confirm on the Brief -> Drop
	GT_CHECK(ToDrop.bStateChanged && ToDrop.To == EGTFlowState::Drop && ToDrop.bLoadMission && !ToDrop.bStartRun);
	FGTFlowEvents Go;
	for (int I = 0; I < 60 * 10 && C.GetState() == EGTFlowState::Drop; ++I) { Go = C.Tick(1.0 / 60.0, FGTFlowInput(), Host); }
	GT_CHECK(Go.bStateChanged && Go.To == EGTFlowState::Launch && !Go.bStartRun);   // Drop -> Launch (flight has NOT started)

	FGTFlowSnapshot S;
	C.FillSnapshot(S);
	GT_CHECK(S.State == EGTFlowState::Launch && S.Launch.Phase == 0 && S.Launch.Count == 0);
	GT_CHECK_RANGE(S.StateLimitSeconds, 5.19, 5.21);
	// Mash A during the beat: nothing skips it.
	for (int I = 0; I < 60; ++I) { GT_CHECK(!C.Tick(1.0 / 60.0, Press, Host).bStateChanged); }

	std::vector<int> Digits;
	FGTFlowEvents E;
	int Guard = 0;
	while (C.GetState() == EGTFlowState::Launch && Guard++ < 60 * 10)
	{
		E = C.Tick(1.0 / 60.0, FGTFlowInput(), Host);
		C.FillSnapshot(S);
		if (S.State == EGTFlowState::Launch && S.Launch.Phase == 1 && (Digits.empty() || Digits.back() != S.Launch.Count)) { Digits.push_back(S.Launch.Count); }
	}
	GT_CHECK(Digits.size() == 3 && Digits[0] == 3 && Digits[1] == 2 && Digits[2] == 1);
	GT_CHECK(E.bStateChanged && E.To == EGTFlowState::Fly && E.bStartRun);   // MISSION START: the run starts here
	GT_CHECK_RANGE((Guard + 61) / 60.0, 5.0, 5.4);   // 1 s of the beat was spent mashing A before the loop
}

GT_TEST(loadgate_opens_at_the_soft_target_without_the_slow_tail)
{
	FGTLoadGate G;
	G.Begin(EGTLoadReason::Mission);
	const double T = LGRun(G, 10.0, LGS(1, 96.0));   // 2026-11-30: the soft target is 95 (was 85, tested at 93)
	GT_CHECK(T > 0.0 && G.IsReady() && !G.TimedOut() && !G.Stalled());
	G.End();
	GT_CHECK(G.IsStreamingComplete());   // the dive skip can use this result after the loading cover is gone
	G.Begin(EGTLoadReason::Mission);
	GT_CHECK(!G.IsStreamingComplete());  // a new mission cannot reuse the previous gate's readiness
}

GT_TEST(loadgate_releases_when_progress_stops_rising_but_not_while_it_climbs)
{
	FGTLoadGate Flat;
	Flat.Begin(EGTLoadReason::Mission);
	const double T = LGRun(Flat, 29.0, LGS(1, 40.0));
	GT_CHECK(T > Flat.Config.StallStartSeconds && T < Flat.Config.StallStartSeconds + 2.0 * Flat.Config.StallWindowSeconds + 2.0);
	GT_CHECK(Flat.IsReady() && Flat.Stalled() && !Flat.TimedOut());
	GT_CHECK(!Flat.IsStreamingComplete());

	FGTLoadGate Climb;   // 1 point per second keeps it going until the cap
	Climb.Begin(EGTLoadReason::Mission);
	double Ready = -1.0;
	for (int I = 0; I < 60 * 40 && Ready < 0.0; ++I)
	{
		if (Climb.Tick(1.0 / 60.0, LGS(1, 10.0 + Climb.ElapsedSeconds()))) { Ready = Climb.ElapsedSeconds(); }
	}
	GT_CHECK(Climb.IsReady() && !Climb.Stalled() && Climb.TimedOut());
}
