// Radar margin, exposure accumulator, lock timer and closest call. The floor is synthetic and illustrative.
#include "GTTestHarness.h"
#include "GTTestSupport.h"

using namespace GTTest;

namespace
{
	/** A ridge floor: 100 m everywhere except a 40 m dip (a window) for east in [500, 600]. */
	struct FRidgeFloor final : IGTFloorQuery
	{
		bool GetFloorHeightM(double E, double, double& Out) const override { if (E < 0.0 || E > 1000.0) { return false; } Out = (E >= 500.0 && E <= 600.0) ? 40.0 : 100.0; return true; }
	};
}

GT_TEST(radar_margin_sign_known_masked_and_exposed_points)
{
	FRidgeFloor Floor;
	// Known masked point: below the floor.
	const FGTRadarSample Masked = GTSampleRadar(&Floor, 100.0, 0.0, 70.0);
	GT_CHECK(Masked.bFloorKnown);
	GT_CHECK_NEAR(Masked.MarginM, -30.0, 1e-9);        // aircraft minus floor: negative = below the floor = hidden
	GT_CHECK_NEAR(Masked.HiddenMarginM, 30.0, 1e-9);   // storyboard gauge sign: +30 m hidden
	GT_CHECK(!Masked.bSeen);
	// Known exposed point: above the floor.
	const FGTRadarSample Exposed = GTSampleRadar(&Floor, 550.0, 0.0, 70.0);
	GT_CHECK_NEAR(Exposed.MarginM, 30.0, 1e-9);
	GT_CHECK_NEAR(Exposed.HiddenMarginM, -30.0, 1e-9);
	GT_CHECK(Exposed.bSeen);
	// Exactly on the floor counts as hidden (the radar needs line of sight over the floor).
	GT_CHECK(!GTSampleRadar(&Floor, 100.0, 0.0, 100.0).bSeen);
	// No data: off the raster, or no floor at all. Never seen, flagged unknown.
	const FGTRadarSample Off = GTSampleRadar(&Floor, 5000.0, 0.0, 1000.0);
	GT_CHECK(!Off.bFloorKnown && !Off.bSeen);
	GT_CHECK(!GTSampleRadar(nullptr, 0.0, 0.0, 1000.0).bFloorKnown);
}

GT_TEST(radar_grid_floor_bilinear_and_bounds)
{
	FGTHeightGrid G;
	G.OriginEastM = 0; G.OriginNorthM = 0; G.CellSizeM = 10.0; G.Columns = 3; G.Rows = 3;
	G.Heights = {0, 10, 20,  0, 10, 20,  0, 10, 20};   // rises 1 m per metre eastwards
	FGTGridFloorQuery Floor(&G);
	double H = 0.0;
	GT_CHECK(Floor.GetFloorHeightM(5.0, 5.0, H));
	GT_CHECK_NEAR(H, 5.0, 1e-9);
	GT_CHECK(Floor.GetFloorHeightM(20.0, 20.0, H));   // the far corner is inside
	GT_CHECK_NEAR(H, 20.0, 1e-9);
	GT_CHECK(!Floor.GetFloorHeightM(-0.1, 5.0, H));
	GT_CHECK(!Floor.GetFloorHeightM(5.0, 20.1, H));
}

GT_TEST(lock_timer_three_seconds_of_exposure_ends_the_run)
{
	FFlatGround Ground(0.0);
	FFlatFloor Floor(0.0);   // the aircraft is far above it: seen from the first tick
	FGTMissionSpec M = OpenAirMission(EGTAircraftId::Petrel, 100.0);
	FGTFlightRun Run;
	Run.Start(M, &Ground, &Floor);
	FGTPilotInput In;
	int Ticks = 0;
	while (Run.IsRunning() && Ticks < 120 * 10) { Run.StepTick(In); ++Ticks; }
	GT_INFO("seen from t=0: run ended after %d ticks = %.3f s, outcome %s, exposure %.3f s", Ticks, Ticks / 120.0, GTOutcomeText(Run.GetOutcome()), Run.GetExposure().ExposureSeconds);
	GT_CHECK(Run.GetOutcome() == EGTRunOutcome::Locked);
	GT_CHECK_NEAR(Ticks / 120.0, 3.0, 0.02);
	GT_CHECK(Run.GetExposure().bLocked);
	GT_CHECK(Run.GetTrack().Summary.Outcome == EGTRunOutcome::Locked);
}

GT_TEST(lock_timer_just_under_three_seconds_does_not_lock)
{
	FGTExposureTracker T;
	T.Reset();
	FGTRadarSample Seen; Seen.bFloorKnown = true; Seen.bSeen = true; Seen.MarginM = 5.0; Seen.HiddenMarginM = -5.0;
	for (int K = 0; K < 359; ++K) { GT_CHECK(!T.Tick(1.0 / 120.0, Seen)); }
	GT_CHECK(!T.bLocked);
	GT_CHECK_RANGE(T.GetLockFraction(), 0.99, 1.0);
	GT_CHECK(T.Tick(1.0 / 120.0, Seen));   // the 360th tick locks
	GT_CHECK(T.bLocked);
}

GT_TEST(exposure_decays_when_hidden_and_re_accumulates)
{
	FGTExposureTracker T;
	T.Reset();   // 3.0 s lock, decay 0.5 s per s
	FGTRadarSample Seen; Seen.bFloorKnown = true; Seen.bSeen = true; Seen.MarginM = 5.0;
	FGTRadarSample Hidden; Hidden.bFloorKnown = true; Hidden.bSeen = false; Hidden.HiddenMarginM = 12.0; Hidden.MarginM = -12.0;
	const double Dt = 1.0 / 120.0;
	for (int K = 0; K < 240; ++K) { T.Tick(Dt, Seen); }      // 2.0 s seen
	GT_CHECK_NEAR(T.LockTimerSeconds, 2.0, 1e-6);
	for (int K = 0; K < 240; ++K) { T.Tick(Dt, Hidden); }    // 2.0 s hidden: timer falls 1.0
	GT_CHECK_NEAR(T.LockTimerSeconds, 1.0, 1e-6);
	GT_CHECK_NEAR(T.ExposureSeconds, 2.0, 1e-6);             // total exposure never decays
	GT_CHECK_NEAR(T.HiddenSeconds, 2.0, 1e-6);
	GT_CHECK(!T.bLocked);
	for (int K = 0; K < 1200; ++K) { T.Tick(Dt, Hidden); }   // long hide: floors at zero, never negative
	GT_CHECK_NEAR(T.LockTimerSeconds, 0.0, 1e-9);
	GT_CHECK_NEAR(T.PeakLockTimerSeconds, 2.0, 1e-6);
	GT_CHECK_EQ(T.SeenSegments, 1);
	// Seen 2 s, hidden 1 s (timer 2.0 -> 1.5), seen again: the lock arrives 1.5 s into the second exposure, so brief hides
	// slow the lock but repeated exposure still ends the run.
	for (int K = 0; K < 240; ++K) { T.Tick(Dt, Seen); }
	for (int K = 0; K < 120; ++K) { T.Tick(Dt, Hidden); }
	GT_CHECK_NEAR(T.LockTimerSeconds, 1.5, 1e-6);
	int TicksToLock = 0;
	while (!T.bLocked && TicksToLock < 1200) { T.Tick(Dt, Seen); ++TicksToLock; }
	GT_INFO("second exposure locked after %.3f s (expected 1.5 s)", TicksToLock * Dt);
	GT_CHECK_NEAR(TicksToLock * Dt, 1.5, 0.02);
	GT_CHECK_EQ(T.SeenSegments, 3);
}

GT_TEST(closest_call_is_the_smallest_hidden_margin)
{
	FGTExposureTracker T;
	T.Reset();
	const double Margins[] = {40.0, 25.0, 6.5, 18.0, 30.0};
	for (double Hidden : Margins)
	{
		FGTRadarSample S; S.bFloorKnown = true; S.bSeen = false; S.HiddenMarginM = Hidden; S.MarginM = -Hidden;
		T.Tick(0.1, S);
	}
	GT_CHECK(T.HasClosestCall());
	GT_CHECK_NEAR(T.ClosestCallM, 6.5, 1e-12);
	GT_CHECK_NEAR(T.ClosestCallTimeSeconds, 0.3, 1e-9);
	// Seen ticks never count as a closest call, and a run with no hidden tick has none.
	FGTExposureTracker U;
	U.Reset();
	FGTRadarSample Seen; Seen.bFloorKnown = true; Seen.bSeen = true; Seen.MarginM = 3.0; Seen.HiddenMarginM = -3.0;
	U.Tick(0.1, Seen);
	GT_CHECK(!U.HasClosestCall());
}

GT_TEST(no_floor_data_is_neither_seen_nor_hidden)
{
	FGTExposureTracker T;
	T.Reset();
	FGTRadarSample None;   // bFloorKnown false
	for (int K = 0; K < 1000; ++K) { T.Tick(0.01, None); }
	GT_CHECK_NEAR(T.NoDataSeconds, 10.0, 1e-6);
	GT_CHECK_NEAR(T.ExposureSeconds, 0.0, 1e-12);
	GT_CHECK(!T.bLocked && !T.HasClosestCall());
}

GT_TEST(exposure_through_a_floor_window_is_recorded_in_the_run)
{
	// Fly straight east at a constant 70 m across a ridge floor that is 100 m high except for a 100 m window where it dips
	// to 40 m: 30 m below the floor outside the window and 30 m above it inside. At 25 m/s the window lasts 4 s, longer than
	// the 3 s lock, so the run must end Locked with exactly 3 s of exposure in one segment.
	FFlatGround Ground(0.0);
	FRidgeFloor Floor;
	FGTMissionSpec M = OpenAirMission(EGTAircraftId::Petrel, 70.0);
	M.StartHeadingRadians = GT::HalfPi;   // east
	M.StartEastM = 450.0;
	FGTFlightRun Run;
	Run.Start(M, &Ground, &Floor);
	FGTPilotInput In;
	while (Run.IsRunning() && Run.GetElapsedSeconds() < 30.0) { Run.StepTick(In); }
	const FGTRunSummary S = Run.GetSummary();
	GT_INFO("outcome %s after %.2f s; exposure %.2f s in %d segment(s); closest call %.1f m below the floor",
		GTOutcomeText(S.Outcome), S.FlightSeconds, S.ExposureSeconds, S.SeenSegments, S.ClosestCallM);
	// The window is 100 m = 4.0 s at 25 m/s, so the 3.0 s lock fires inside it.
	GT_CHECK(S.Outcome == EGTRunOutcome::Locked);
	GT_CHECK_NEAR(S.ExposureSeconds, 3.0, 0.03);
	GT_CHECK_EQ(S.SeenSegments, 1);
	GT_CHECK(S.bHasClosestCall);
}
