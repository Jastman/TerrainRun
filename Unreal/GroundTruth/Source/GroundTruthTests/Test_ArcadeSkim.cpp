// TERRAIN RUN ARCADE (Jake, 2026-12-08): terrain skim. The curves (effect by distance, level up and down), what the level pays (gate points, a little top speed, a faster boost refill),
// and the rules (never in the launch grace period or Free Fly, off unless the mission asks).
#include <cmath>
#include <limits>

#include "Arcade/GTArcadeSkim.h"
#include "GTTestHarness.h"
#include "GTTestSupport.h"
#include "Scoring/GTGates.h"

namespace
{
	namespace SK = GTArcade::Skim;
	constexpr double kSKDt = 1.0 / 120.0;

	void SKTick(SK::FState& S, double Seconds, double Effect, bool bOn = true)
	{
		const int N = static_cast<int>(std::lround(Seconds / kSKDt));
		for (int I = 0; I < N; ++I) { S.Tick(kSKDt, Effect, bOn); }
	}

	/** A PETREL in open air a given height over flat ground for Seconds with the stick untouched (cruise); returns the run so the caller can read it. */
	struct FSKFlight
	{
		GTTest::FFlatGround Ground{0.0};
		FGTFlightRun Run;
		void Fly(double AglM, bool bSkim, bool bFreeFly, double Seconds, double* LevelAt = nullptr, double AtSeconds = 0.0)
		{
			FGTMissionSpec M = GTTest::OpenAirMission(EGTAircraftId::Petrel, AglM);
			M.bSkim = bSkim;
			M.bFreeFly = bFreeFly;
			Run.Start(M, &Ground, nullptr, 1);
			FGTPilotInput In;
			In.bAbsoluteThrottle = true;
			const int N = static_cast<int>(std::lround(Seconds / FGTFlightRun::StepSeconds));
			const int AtTick = static_cast<int>(std::lround(AtSeconds / FGTFlightRun::StepSeconds));
			for (int I = 0; I < N; ++I)
			{
				Run.StepTick(In);
				if (LevelAt && I == AtTick) { *LevelAt = Run.GetSkim().Level; }
			}
		}
	};
}

GT_TEST(arcade_skim_effect_is_full_under_20_m_and_fades_out_by_25_m)
{
	GT_CHECK_NEAR(SK::Effect(0.0), 1.0, 1e-12);
	GT_CHECK_NEAR(SK::Effect(8.0), 1.0, 1e-12);
	GT_CHECK_NEAR(SK::Effect(20.0), 1.0, 1e-12);
	GT_CHECK_NEAR(SK::Effect(22.5), 0.5, 1e-12);
	GT_CHECK_NEAR(SK::Effect(25.0), 0.0, 1e-12);
	GT_CHECK_NEAR(SK::Effect(60.0), 0.0, 1e-12);
	GT_CHECK_NEAR(SK::Effect(-3.0), 0.0, 1e-12);                                         // under the ground: a bad measurement never pays
	GT_CHECK_NEAR(SK::Effect(std::numeric_limits<double>::quiet_NaN()), 0.0, 1e-12);
	GT_CHECK_NEAR(SK::Effect(std::numeric_limits<double>::infinity()), 0.0, 1e-12);
	double Previous = 2.0;
	for (double D = 0.0; D <= 40.0; D += 0.25) { const double E = SK::Effect(D); GT_CHECK(E <= Previous + 1e-12); Previous = E; }   // never rises with distance
}

GT_TEST(arcade_skim_proximity_is_the_nearest_known_real_surface)
{
	const double Inf = std::numeric_limits<double>::infinity();
	GT_CHECK_NEAR(SK::ProximityM(true, 40.0, false, 0.0), 40.0, 1e-12);
	GT_CHECK_NEAR(SK::ProximityM(true, 40.0, true, 12.0), 12.0, 1e-12);                  // a wall closer than the ground
	GT_CHECK_NEAR(SK::ProximityM(true, 10.0, true, 90.0), 10.0, 1e-12);
	GT_CHECK_NEAR(SK::ProximityM(false, 0.0, true, 15.0), 15.0, 1e-12);
	GT_CHECK(SK::ProximityM(false, 0.0, false, 0.0) == Inf);                              // nothing known: no skim
	GT_CHECK_NEAR(SK::ProximityM(true, 30.0, true, -2.0), 30.0, 1e-12);                  // past a wall is not a measure
	GT_CHECK_NEAR(SK::Effect(SK::ProximityM(false, 0.0, false, 0.0)), 0.0, 1e-12);
}

GT_TEST(arcade_skim_level_builds_over_6_s_and_decays_over_2_s)
{
	SK::FState S;
	GT_CHECK(!S.IsActive());
	GT_CHECK_NEAR(S.Multiplier(), 1.0, 1e-12);
	SKTick(S, 3.0, 1.0);
	GT_CHECK_NEAR(S.Level, 0.5, 1e-9);
	GT_CHECK_NEAR(S.Multiplier(), 2.0, 1e-9);                                            // halfway up the x1 .. x3 range
	GT_CHECK_NEAR(S.SpeedScale(), 1.04, 1e-9);
	GT_CHECK_NEAR(S.RechargeScale(), 1.0 + 0.5 * SK::kRechargeBonus, 1e-9);
	SKTick(S, 3.0, 1.0);
	GT_CHECK_NEAR(S.Multiplier(), 3.0, 1e-9);
	GT_CHECK_NEAR(S.SpeedScale(), 1.08, 1e-9);                                           // up to +8%
	SKTick(S, 10.0, 1.0);
	GT_CHECK_NEAR(S.Multiplier(), 3.0, 1e-9);                                            // never beyond x3
	// Climbing away: gone after 2 s (linear), half gone after 1 s.
	SKTick(S, 1.0, 0.0);
	GT_CHECK_NEAR(S.Level, 0.5, 1e-9);
	SKTick(S, 1.0, 0.0);
	GT_CHECK_NEAR(S.Level, 0.0, 1e-9);
	GT_CHECK(!S.IsActive());
	SKTick(S, 5.0, 0.0);
	GT_CHECK_NEAR(S.Multiplier(), 1.0, 1e-12);
	GT_CHECK_NEAR(S.SpeedScale(), 1.0, 1e-12);
	// In the fade band the effect is partial: it holds the level at 75% effect, builds above it and drains below it.
	SK::FState B;
	SKTick(B, 3.0, 1.0);
	const double Hold = B.Level;
	SKTick(B, 2.0, 0.75);
	GT_CHECK_NEAR(B.Level, Hold, 1e-9);
	SKTick(B, 1.0, 0.5);
	GT_CHECK(B.Level < Hold);
	GT_INFO("skim: x%.2f after 3 s, x3.00 after 6 s; 2 s after climbing away it is gone; speed +%.0f%% at the top, recharge x%.2f", 2.0, 100.0 * SK::kMaxSpeedGain, 1.0 + SK::kRechargeBonus);
}

GT_TEST(arcade_skim_disabled_means_zero_at_once)
{
	SK::FState S;
	SKTick(S, 6.0, 1.0);
	GT_CHECK_NEAR(S.Level, 1.0, 1e-9);
	S.Tick(kSKDt, 1.0, false);                                                           // grace period, Free Fly, or the feature off
	GT_CHECK_NEAR(S.Level, 0.0, 1e-12);
	SK::FState T;
	SKTick(T, 10.0, 1.0, false);
	GT_CHECK(T.Level == 0.0 && !T.IsActive());
}

GT_TEST(arcade_skim_multiplies_the_gate_points_and_nothing_else)
{
	auto Fly = [](double Skim, FGTGateTracker& T)
	{
		FGTGate G;
		G.CentreM = FGTVec3(0.0, 100.0, 50.0);
		G.RadiusM = 18.0;
		G.Forward = FGTVec3(0.0, 1.0, 0.0);
		const std::vector<FGTGate> Gates = {G};
		T.Reset(Gates);
		T.SkimMultiplier = Skim;
		T.Tick(Gates, FGTVec3(0.0, 90.0, 50.0), FGTVec3(0.0, 110.0, 50.0), 5.0, false);
	};
	FGTGateTracker Plain, Skimmed;
	Fly(1.0, Plain);
	Fly(2.4, Skimmed);
	GT_CHECK(Plain.Passed == 1 && Skimmed.Passed == 1);
	GT_CHECK(Plain.LinePoints > 0);
	GT_CHECK_NEAR(static_cast<double>(Skimmed.LinePoints), 2.4 * Plain.LinePoints, 1.0);
	FGTGateEvent EP, ES;
	GT_CHECK(Plain.GetLastEvent(EP) && Skimmed.GetLastEvent(ES));
	GT_CHECK_NEAR(ES.Multiplier, EP.Multiplier, 1e-12);                                  // the streak multiplier is its own thing, unchanged
	GT_CHECK_EQ(ES.Points, Skimmed.LinePoints);                                          // the pop shows the points that were banked
}

GT_TEST(arcade_skim_boost_refills_faster_while_skimming)
{
	auto SecondsToRefill = [](double Scale)
	{
		FGTBoostMeter B;
		B.Reset(4.0, 8.0);
		B.Energy = 0.0;
		B.bLocked = true;
		B.RefillRateScale = Scale;
		double T = 0.0;
		while (B.bLocked && T < 60.0) { B.Step(kSKDt, 0.0); T += kSKDt; }
		return T;
	};
	const double Normal = SecondsToRefill(1.0);
	const double Fast = SecondsToRefill(1.0 + SK::kRechargeBonus);
	GT_INFO("boost bar empty to locked-out-over: %.2f s normally, %.2f s while skimming at the top", Normal, Fast);
	GT_CHECK_NEAR(Normal, 8.0, 0.1);
	GT_CHECK_NEAR(Fast, 8.0 / (1.0 + SK::kRechargeBonus), 0.1);
	GT_CHECK(Fast < Normal * 0.6);
}

GT_TEST(arcade_skim_in_a_run_waits_for_the_grace_period_and_is_off_in_free_fly_and_off_by_default)
{
	// Low (10 m over flat ground), skim on: nothing in the 3 s grace, the level builds after it and tops out.
	double AtGrace = -1.0, AtMid = -1.0;
	FSKFlight Low;
	Low.Fly(10.0, true, false, 2.9, &AtGrace, 2.8);
	GT_CHECK_NEAR(AtGrace, 0.0, 1e-12);                                                  // still in the grace period
	FSKFlight Mid;
	Mid.Fly(10.0, true, false, 6.0, &AtMid, 5.99);
	GT_CHECK_MSG(AtMid > 0.3 && AtMid < 0.7, "level 3 s after the grace period: %.3f", AtMid);
	FSKFlight Top;
	Top.Fly(10.0, true, false, 14.0);
	GT_CHECK_MSG(Top.Run.GetSkim().Level > 0.99, "level after 11 s skimming: %.3f", Top.Run.GetSkim().Level);
	GT_CHECK(Top.Run.IsRunning() && Top.Run.GetSkim().IsActive());
	GT_CHECK_NEAR(Top.Run.GetGateTracker().SkimMultiplier, 3.0, 0.02);
	// High (150 m): never. Free Fly: never. Not asked for (the booth, the ghosts, every older test): never.
	FSKFlight High;
	High.Fly(150.0, true, false, 14.0);
	GT_CHECK_NEAR(High.Run.GetSkim().Level, 0.0, 1e-12);
	FSKFlight Free;
	Free.Fly(10.0, true, true, 14.0);
	GT_CHECK_NEAR(Free.Run.GetSkim().Level, 0.0, 1e-12);
	FSKFlight Off;
	Off.Fly(10.0, false, false, 14.0);
	GT_CHECK_NEAR(Off.Run.GetSkim().Level, 0.0, 1e-12);
	GT_CHECK_NEAR(Off.Run.GetGateTracker().SkimMultiplier, 1.0, 1e-12);
	// The speed gain: a level fixed-wing at cruise flies faster while skimming than the same flight without it (clock and path are unchanged).
	GT_INFO("PETREL at cruise: %.2f m/s skimming at the top vs %.2f m/s not", Top.Run.GetSpeedMps(), Off.Run.GetSpeedMps());
	GT_CHECK_MSG(Top.Run.GetSpeedMps() > Off.Run.GetSpeedMps() * 1.03, "skim speed %.2f vs %.2f", Top.Run.GetSpeedMps(), Off.Run.GetSpeedMps());
	GT_CHECK_MSG(Top.Run.GetSpeedMps() < Off.Run.GetSpeedMps() * 1.10, "skim speed %.2f vs %.2f", Top.Run.GetSpeedMps(), Off.Run.GetSpeedMps());
	GT_CHECK_NEAR(Top.Run.GetElapsedSeconds(), Off.Run.GetElapsedSeconds(), 1e-9);   // never the clock
}
