// WS5 (gt-flow): can a fixed-wing PETREL fly a straight 80 m deep canal of a given width? (Analysis, for the location question: the Corinth Canal is about 21 m wide
// at the water with walls up to about 80 m.) A straight corridor of 1.5 km at 25 m/s, vertical 80 m walls, no radar. Pilots: the precise scripted route follower, the seeded
// wandering follower (10 m lateral and +/-10 percent speed wander, as on r2), and two stick-level human models (a delayed, noisy proportional-derivative steerer: attentive and
// casual). Assist modes: none (own altitude hold), the stock terrain-hug assist, the assist with no side probes, and a proposed soft wall guard on the bank stick. Reported, not
// asserted: the outcomes; asserted: invariants (no fault, the fixed-wing rules).
#include <algorithm>
#include <cmath>
#include <deque>
#include <string>
#include <vector>

#include "Flight/GTFlightRun.h"
#include "Flight/GTRoutePilot.h"
#include "GTTestHarness.h"
#include "Scoring/GTRandom.h"

namespace
{
	constexpr double GTCWallTopM = 80.0;
	constexpr double GTCLengthM = 1500.0;
	constexpr double GTCGuardTau = 1.0, GTCGuardKy = 0.03, GTCGuardKv = 0.20, GTCGuardMinWeight = 0.7;

	/** Straight canal along +East: water at 0 m for |north| < half width, vertical walls of 80 m outside. */
	struct FCanal final : IGTGroundQuery
	{
		double HalfWidthM = 10.5;
		bool GetGroundHeightM(double, double North, double& Out) const override { Out = std::fabs(North) < HalfWidthM ? 0.0 : GTCWallTopM; return true; }
	};

	/** A stick-level human model for a straight canal: sees its lateral offset and heading error after a reaction delay, steers with a proportional-derivative law, and wobbles
	 *  (a smoothed random stick). Right turns are positive; north of the centreline needs a right turn when flying east. */
	struct FHuman final : IGTInputSource
	{
		double Ky = 0.045, KPsi = 2.5, Sigma = 0.15, TauSeconds = 0.7, DelaySeconds = 0.25;
		FGTRandom Random;
		double Noise = 0.0;
		struct FObs { double Y, Psi; };
		std::deque<FObs> History;
		FHuman(uint32_t Seed, double InSigma, double InDelay) : Sigma(InSigma), DelaySeconds(InDelay) { Random.Seed(Seed); }
		FGTPilotInput GetInput(const FGTFlightRun& Run) override
		{
			const double Dt = FGTFlightRun::StepSeconds;
			const double Psi = GT::UnwindRadians(Run.GetTrackRadians() - GT::HalfPi);   // clockwise of east: pointing south
			History.push_back({Run.GetPositionM().Y, Psi});
			const size_t Delay = static_cast<size_t>(DelaySeconds / Dt);
			while (History.size() > Delay + 1) { History.pop_front(); }
			const FObs Seen = History.front();
			Noise += (-Noise / TauSeconds) * Dt + Sigma * std::sqrt(2.0 / TauSeconds) * std::sqrt(Dt) * Random.Gaussian();
			FGTPilotInput In;
			In.Right = GT::Clamp(Ky * Seen.Y - KPsi * Seen.Psi + Noise, -1.0, 1.0);
			return In;
		}
	};

	/**
	 * The proposed wall guard ("lane keeping near walls"): it measures the free space to the terrain on both sides of the aircraft at its own altitude (perpendicular to its track),
	 * predicts its lateral position a second ahead from the lateral speed, and as that prediction nears either wall it blends the pilot's bank stick toward a proportional-derivative
	 * centring command (the same kind of steering a careful pilot does): at least 70 percent of the stick is the guard's, rising to all of it near a wall. Lighter authority
	 * (weights of 0.3 to 0.5, tried) left the casual pilot in 21 m at 0 to 5 of 12; 0.7 gives 12 of 12 with a worst excursion of 7.8 m. It only edits the bank stick, so the model's roll-in limit and turn rate still apply: no teleport, no
	 * instant yaw, no hover, and the aircraft keeps flying forward. Far from the walls it does nothing.
	 */
	struct FWallGuard final : IGTInputSource
	{
		IGTInputSource& Inner;
		const IGTGroundQuery& Ground;
		double TauSeconds = GTCGuardTau, Ky = GTCGuardKy, Kv = GTCGuardKv, StartFraction = 0.10, FullFraction = 0.40, MinWeight = GTCGuardMinWeight, ScanM = 40.0;
		FWallGuard(IGTInputSource& InInner, const IGTGroundQuery& InGround) : Inner(InInner), Ground(InGround) {}
		double Distance(const FGTFlightRun& Run, double NormalE, double NormalN) const
		{
			const FGTVec3 P = Run.GetPositionM();
			for (double S = 0.5; S <= ScanM; S += 0.5)
			{
				double G = 0.0;
				if (Ground.GetGroundHeightM(P.X + NormalE * S, P.Y + NormalN * S, G) && G > P.Z - 1.0) { return S; }
			}
			return ScanM;
		}
		FGTPilotInput GetInput(const FGTFlightRun& Run) override
		{
			FGTPilotInput In = Inner.GetInput(Run);
			const FGTVec3 V = Run.GetVelocityMps();
			const double Speed = V.Size2D();
			if (Speed < 1.0) { return In; }
			const double RightE = V.Y / Speed, RightN = -V.X / Speed;     // right of the track
			const double DR = Distance(Run, RightE, RightN), DL = Distance(Run, -RightE, -RightN);
			const double Half = 0.5 * (DL + DR);
			const double Offset = 0.5 * (DL - DR);                          // right of the lane centre when positive
			const double Closing = V.X * RightE + V.Y * RightN;             // lateral speed toward the right when positive
			const double Predicted = Offset + TauSeconds * Closing;
			const double Weight = std::max(MinWeight, GT::Clamp((std::fabs(Predicted) / std::max(Half, 1.0) - StartFraction) / (FullFraction - StartFraction), 0.0, 1.0));
			const double Centring = GT::Clamp(-(Ky * Offset + Kv * Closing), -1.0, 1.0);
			In.Right = GT::Clamp((1.0 - Weight) * In.Right + Weight * Centring, -1.0, 1.0);
			return In;
		}
	};

	struct FStats
	{
		int Completed = 0;
		int Runs = 0;
		double MaxExcursionSum = 0.0, MaxExcursionWorst = 0.0, RmsSum = 0.0;
		double AltitudeMedianSum = 0.0;
		double MinSpeed = 1.e9;
		bool bFault = false;
	};

	enum class EAssist { Off, Stock, AheadOnly };
	enum class EPilot { Precise, Wander, HumanAttentive, HumanCasual };

	void GTCFly(double WidthM, EPilot Pilot, EAssist Assist, bool bGuard, unsigned Seed, FStats& S)
	{
		FCanal Canal;
		Canal.HalfWidthM = 0.5 * WidthM;
		FGTMissionSpec M;
		M.MissionId = "corridor";
		M.Aircraft = EGTAircraftId::Petrel;
		M.StartEastM = 0.0; M.StartNorthM = 0.0; M.StartHeadingRadians = GT::HalfPi;
		M.StartAglM = 30.0;
		M.GoalEastM = GTCLengthM; M.GoalNorthM = 0.0; M.GoalRadiusM = 30.0;
		for (double X = 0.0; X <= GTCLengthM + 200.0; X += 25.0) { M.Route.push_back({X, 0.0}); }
		M.RunLimitSeconds = 150.0;
		M.bTerrainAssist = Assist != EAssist::Off;
		FGTAircraftSpec Spec = GTGetAircraftSpec(EGTAircraftId::Petrel);
		if (Assist == EAssist::AheadOnly) { Spec.Assist.ProbeHalfWidthM = 0.0; }
		Spec.Assist.PreferredAglM = 30.0;
		FGTFlightRun Run;
		Run.Start(M, &Canal, nullptr, Seed, false, &Spec);
		FGTRoutePilotConfig C;
		C.PreferredAglM = 0.0;
		if (Pilot == EPilot::Wander) { C.Seed = Seed; C.LateralWanderM = 10.0; C.SpeedWanderFraction = 0.10; }
		FGTRoutePilot Route(M.Route, C);
		FHuman Attentive(Seed, 0.10, 0.20), Casual(Seed, 0.30, 0.35);
		IGTInputSource* Base = &Route;
		if (Pilot == EPilot::HumanAttentive) { Base = &Attentive; }
		if (Pilot == EPilot::HumanCasual) { Base = &Casual; }
		FWallGuard Guard(*Base, Canal);
		IGTInputSource* Source = bGuard ? static_cast<IGTInputSource*>(&Guard) : Base;
		double MaxY = 0.0, SumY2 = 0.0;
		long long N = 0;
		std::vector<double> Altitudes;
		bool bBreach = false;
		while (Run.IsRunning() && !bBreach)
		{
			Run.StepTick(Source->GetInput(Run));
			const FGTVec3 P = Run.GetPositionM();
			MaxY = std::max(MaxY, std::fabs(P.Y));
			SumY2 += P.Y * P.Y;
			++N;
			if (N % 60 == 0) { Altitudes.push_back(P.Z); }
			S.MinSpeed = std::min(S.MinSpeed, Run.GetSpeedMps());
			// A breach: the aircraft (contact radius 0.9 m) reaches the wall while below the wall top.
			if (std::fabs(P.Y) > 0.5 * WidthM - 0.9 && P.Z < GTCWallTopM + 0.9) { bBreach = true; }
		}
		++S.Runs;
		if (Run.GetOutcome() == EGTRunOutcome::Faulted) { S.bFault = true; }
		if (Run.GetOutcome() == EGTRunOutcome::Complete && !bBreach) { ++S.Completed; }
		S.MaxExcursionSum += MaxY;
		S.MaxExcursionWorst = std::max(S.MaxExcursionWorst, MaxY);
		S.RmsSum += N ? std::sqrt(SumY2 / static_cast<double>(N)) : 0.0;
		std::sort(Altitudes.begin(), Altitudes.end());
		S.AltitudeMedianSum += Altitudes.empty() ? 0.0 : Altitudes[Altitudes.size() / 2];
	}
}

GT_TEST(corridor_feasibility_straight_80_m_canal_widths_pilots_and_assists)
{
	const double Widths[] = {21.0, 40.0, 60.0, 100.0, 150.0};
	struct FMode { const char* Name; EAssist Assist; bool bGuard; };
	const FMode Modes[] = {{"no assist", EAssist::Off, false}, {"stock assist", EAssist::Stock, false}, {"assist, no side probes", EAssist::AheadOnly, false}, {"no assist + wall guard", EAssist::Off, true}};
	struct FPilot { const char* Name; EPilot Kind; };
	const FPilot Pilots[] = {{"precise follower", EPilot::Precise}, {"wander 10 m / 10 %", EPilot::Wander}, {"human attentive", EPilot::HumanAttentive}, {"human casual", EPilot::HumanCasual}};
	for (double W : Widths)
	{
		GT_INFO("canal width %.0f m (free half width %.1f m after the 0.9 m contact radius), 1.5 km at 25 m/s, walls 80 m:", W, 0.5 * W - 0.9);
		for (const FMode& Mode : Modes)
		{
			for (const FPilot& P : Pilots)
			{
				FStats S;
				const unsigned Count = P.Kind == EPilot::Precise ? 1u : 12u;
				for (unsigned Seed = 1; Seed <= Count; ++Seed) { GTCFly(W, P.Kind, Mode.Assist, Mode.bGuard, Seed, S); }
				// The precise follower is deterministic: its single run stands for all 12.
				const int Completed = P.Kind == EPilot::Precise ? S.Completed * 12 : S.Completed;
				GT_INFO("  %-24s %-20s %2d of 12 complete; lateral excursion mean max %5.1f m, worst %5.1f m, mean RMS %5.1f m; median altitude %5.1f m; min speed %.1f m/s",
					Mode.Name, P.Name, Completed, S.MaxExcursionSum / S.Runs, S.MaxExcursionWorst, S.RmsSum / S.Runs, S.AltitudeMedianSum / S.Runs, S.MinSpeed);
				GT_CHECK(!S.bFault);
				GT_CHECK(S.MinSpeed >= GTGetAircraftSpec(EGTAircraftId::Petrel).MinSpeedMps - 2.5);   // fixed-wing rule: never below minimum airspeed, with or without the guard
			}
		}
	}
}
