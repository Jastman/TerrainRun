// Boost energy (2026-11-28, Jake: "I could just boost my whole way through"): the meter drains while boosting, locks when empty until it has fully
// refilled, and only the player's absolute throttle on a fixed wing is gated. Mechanics only: how it feels is Jake's call at the pad.
#include "Flight/GTBoost.h"
#include "GTTestHarness.h"
#include "GTTestSupport.h"

using namespace GTTest;

namespace
{
	constexpr double Dt = FGTFlightRun::StepSeconds;

	// Seconds to fly DistanceM straight and level with the throttle held at Throttle (absolute). Spec override lets a test fly an unlimited boost.
	double GTBoostTimeToCover(EGTAircraftId Id, double DistanceM, double Throttle, const FGTAircraftSpec* Override = nullptr, double* OutBoostSeconds = nullptr)
	{
		FFlatGround Ground(0.0);
		FGTFlightRun Run;
		Run.Start(OpenAirMission(Id, Id == EGTAircraftId::Halcyon ? 3000.0 : 500.0), &Ground, nullptr, 0, false, Override);
		FGTPilotInput In;
		In.bAbsoluteThrottle = true;
		In.Forward = Throttle;
		double Boosted = 0.0;
		for (int K = 0; K < 120 * 600; ++K)
		{
			Run.StepTick(In);
			if (Run.GetBoost().bActive) { Boosted += Dt; }
			if (Run.GetDistanceFlownM() >= DistanceM) { break; }
		}
		if (OutBoostSeconds) { *OutBoostSeconds = Boosted; }
		return Run.GetElapsedSeconds();
	}
}

GT_TEST(boost_meter_drains_in_boost_seconds_then_locks)
{
	FGTBoostMeter M;
	M.Reset(4.0, 8.0);
	double T = 0.0;
	while (!M.bLocked && T < 10.0)
	{
		const double Out = M.Step(Dt, 1.0);
		if (!M.bLocked) { GT_CHECK_NEAR(Out, 1.0, 1e-9); }   // the last tick spends the remainder
		T += Dt;
	}
	GT_INFO("full boost lasted %.3f s from a full bar", T);
	GT_CHECK_NEAR(T, 4.0, 2.0 * Dt);
	GT_CHECK_NEAR(M.Energy, 0.0, 1e-12);
	// Half throttle drains half as fast.
	M.Reset(4.0, 8.0);
	for (int K = 0; K < 240; ++K) { M.Step(Dt, 0.5); }
	GT_CHECK_NEAR(M.Energy, 0.75, 1e-6);
	GT_CHECK(M.IsActive());
}

GT_TEST(boost_meter_gives_no_boost_while_locked_and_unlocks_only_when_full)
{
	FGTBoostMeter M;
	M.Reset(4.0, 8.0);
	while (!M.bLocked) { M.Step(Dt, 1.0); }
	// Trigger still held: no boost, the bar refills (after the delay) and stays locked until it is FULL.
	double T = 0.0;
	while (M.bLocked && T < 20.0)
	{
		GT_CHECK_NEAR(M.Step(Dt, 1.0), 0.0, 1e-12);
		GT_CHECK(!M.IsActive());
		if (M.bLocked) { GT_CHECK(M.Energy < 1.0); }
		T += Dt;
	}
	GT_INFO("locked for %.3f s (delay %.1f + refill %.1f)", T, M.RefillDelaySeconds, M.RefillSeconds);
	GT_CHECK_NEAR(T, M.RefillDelaySeconds + 8.0, 2.0 * Dt);
	GT_CHECK_NEAR(M.Energy, 1.0, 1e-9);
	GT_CHECK_NEAR(M.Step(Dt, 1.0), 1.0, 1e-9);   // boosts again
	// Slow and cruise pass straight through, locked or not.
	M.Reset(4.0, 8.0);
	while (!M.bLocked) { M.Step(Dt, 1.0); }
	GT_CHECK_NEAR(M.Step(Dt, -0.6), -0.6, 1e-12);
	GT_CHECK_NEAR(M.Step(Dt, 0.0), 0.0, 1e-12);
}

GT_TEST(boost_meter_refills_partially_without_lock_and_waits_for_the_delay)
{
	FGTBoostMeter M;
	M.Reset(4.0, 8.0);
	for (int K = 0; K < 240; ++K) { M.Step(Dt, 1.0); }   // 2 s: half spent, not locked
	GT_CHECK_NEAR(M.Energy, 0.5, 1e-6);
	GT_CHECK(!M.bLocked);
	for (int K = 0; K < 30; ++K) { M.Step(Dt, 0.0); }     // inside the 0.5 s delay: no refill
	GT_CHECK_NEAR(M.Energy, 0.5, 1e-6);
	for (int K = 0; K < 30 + 240; ++K) { M.Step(Dt, 0.0); }   // past the delay, 2 s of refill = 0.25
	GT_CHECK_NEAR(M.Energy, 0.75, 0.01);
	GT_CHECK_NEAR(M.Step(Dt, 1.0), 1.0, 1e-9);   // a partly full, unlocked bar boosts
	// BoostSeconds 0 = unlimited (the old behaviour).
	FGTBoostMeter U;
	U.Reset(0.0, 0.0);
	for (int K = 0; K < 120 * 60; ++K) { GT_CHECK_NEAR(U.Step(Dt, 1.0), 1.0, 1e-12); }
}

GT_TEST(boost_run_locks_the_player_throttle_but_never_scripted_pilots)
{
	const FGTAircraftSpec& S = GTGetAircraftSpec(EGTAircraftId::Petrel);
	GT_CHECK_NEAR(S.BoostSeconds, 4.0, 1e-9);
	GT_CHECK_NEAR(S.BoostRefillSeconds, 5.5, 1e-9);
	GT_CHECK_NEAR(GTGetAircraftSpec(EGTAircraftId::Halcyon).BoostSeconds, 4.0, 1e-9);
	GT_CHECK_NEAR(GTGetAircraftSpec(EGTAircraftId::Halcyon).BoostRefillSeconds, 5.5, 1e-9);
	FFlatGround Ground(0.0);
	FGTFlightRun Run;
	Run.Start(OpenAirMission(EGTAircraftId::Petrel, 500.0), &Ground, nullptr);
	GT_CHECK(Run.GetBoost().bEnabled);
	FGTPilotInput In;
	In.bAbsoluteThrottle = true;
	In.Forward = 1.0;
	double PeakBoosting = 0.0;
	for (int K = 0; K < 120 * 4; ++K) { Run.StepTick(In); PeakBoosting = std::max(PeakBoosting, Run.GetSpeedMps()); }
	GT_CHECK(Run.GetBoost().Energy < 0.02);
	for (int K = 0; K < 12; ++K) { Run.StepTick(In); }
	GT_CHECK(Run.GetBoost().bLocked);
	GT_CHECK(!Run.GetBoost().bActive);
	// Held trigger while locked (4.5 s < 0.5 s delay + 5.5 s refill): the setpoint returns to cruise and stays locked.
	for (int K = 0; K < 120 * 4 + 60; ++K) { Run.StepTick(In); }
	GT_INFO("PETREL: %.1f m/s after 4 s boost, %.1f m/s 4.5 s into the lockout (cruise %.0f)", PeakBoosting, Run.GetSpeedMps(), S.CruiseSpeedMps);
	GT_CHECK(PeakBoosting > S.CruiseSpeedMps + 3.0);
	GT_CHECK_RANGE(Run.GetSpeedMps(), S.CruiseSpeedMps - 1.0, S.CruiseSpeedMps + 1.0);
	GT_CHECK(Run.GetBoost().bLocked);
	// After the remaining 1.6 s (total > 0.5 + 5.5 s), it unlocks and boosts again.
	for (int K = 0; K < 120 * 2; ++K) { Run.StepTick(In); }
	GT_CHECK(!Run.GetBoost().bLocked);
	// Scripted nudges (no absolute throttle) are never gated.
	FGTFlightRun Script;
	Script.Start(OpenAirMission(EGTAircraftId::Petrel, 500.0), &Ground, nullptr);
	FGTPilotInput Nudge;
	Nudge.Forward = 1.0;
	for (int K = 0; K < 120 * 10; ++K) { Script.StepTick(Nudge); }
	GT_CHECK(!Script.GetBoost().bActive);
	GT_CHECK_NEAR(Script.GetBoost().Energy, 1.0, 1e-12);
	GT_CHECK(Script.GetSpeedMps() > S.CruiseSpeedMps + 3.0);
}

GT_TEST(boost_whole_run_spam_no_longer_beats_a_no_boost_run_by_much)
{
	// Straight-line time over a run-length distance: cruise only (no boost), the trigger held all the way (limited), and the old unlimited boost.
	struct FCase { EGTAircraftId Id; const char* Name; double DistanceM; };
	const FCase Cases[] = { { EGTAircraftId::Petrel, "PETREL", 3000.0 }, { EGTAircraftId::Halcyon, "HALCYON", 18000.0 } };
	for (const FCase& C : Cases)
	{
		FGTAircraftSpec Unlimited = GTGetAircraftSpec(C.Id);
		Unlimited.BoostSeconds = 0.0;
		double BoostedLimited = 0.0;
		const double Cruise = GTBoostTimeToCover(C.Id, C.DistanceM, 0.0);
		const double Limited = GTBoostTimeToCover(C.Id, C.DistanceM, 1.0, nullptr, &BoostedLimited);
		const double Free = GTBoostTimeToCover(C.Id, C.DistanceM, 1.0, &Unlimited);
		const double GainLimited = 100.0 * (Cruise - Limited) / Cruise;
		const double GainFree = 100.0 * (Cruise - Free) / Cruise;
		GT_INFO("%s %.0f km straight: cruise %.1f s, boost held (limited) %.1f s (-%.1f%%, boosting %.1f s), old unlimited boost %.1f s (-%.1f%%)",
			C.Name, C.DistanceM / 1000.0, Cruise, Limited, GainLimited, BoostedLimited, Free, GainFree);
		GT_CHECK(Limited < Cruise);           // boost still helps
		GT_CHECK(GainLimited < 0.5 * GainFree);   // but at most half what spamming used to buy
		GT_CHECK(GainLimited < 10.0);
	}
}

GT_TEST(boost_multirotor_increases_horizontal_pace_and_locks_without_consuming_at_hover)
{
	FFlatGround Ground(0.0);
	for (const EGTAircraftId Id : {EGTAircraftId::Lantern, EGTAircraftId::Wren})
	{
		FGTFlightRun Run;
		Run.Start(OpenAirMission(Id, 500.0), &Ground, nullptr);
		const FGTAircraftSpec& S = Run.GetSpec();
		GT_CHECK(Run.GetBoost().bEnabled);
		FGTPilotInput In;
		In.bMultirotorBoost = true;
		for (int K = 0; K < 120; ++K) { Run.StepTick(In); }
		GT_CHECK(!Run.GetBoost().bActive && Run.GetBoost().Energy == 1.0 && Run.GetSpeedMps() < 0.05);

		In.bMultirotorBoost = false;
		In.Right = 1.0;
		for (int K = 0; K < 120 * 8; ++K) { Run.StepTick(In); }
		const double Cruise = Run.GetVelocityMps().Size2D();
		GT_CHECK_RANGE(Cruise, 21.0, 25.0);
		In.bMultirotorBoost = true;
		double Peak = Cruise;
		for (int K = 0; K < 120 * 4 + 2; ++K)
		{
			Run.StepTick(In);
			Peak = std::max(Peak, Run.GetVelocityMps().Size2D());
		}
		GT_INFO("%s: %.1f m/s normal, %.1f m/s boosted", S.Name, Cruise, Peak);
		GT_CHECK(Peak > Cruise + 7.0 && Peak < S.BoostSpeedMps * 1.1);
		GT_CHECK(Run.GetBoost().bLocked && !Run.GetBoost().bActive);
		for (int K = 0; K < 120 * 4; ++K) { Run.StepTick(In); }
		GT_CHECK(Run.GetBoost().bLocked && !Run.GetBoost().bActive);
		GT_CHECK_NEAR(Run.GetVelocityMps().Size2D(), Cruise, 1.0);
		for (int K = 0; K < 120 * 2 + 3; ++K) { Run.StepTick(In); }
		GT_CHECK(!Run.GetBoost().bLocked && Run.GetBoost().bActive);
	}
}
