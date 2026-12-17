// WS5 (gt-flow): the soft wall assist (Flight/GTWallAssist.h) on synthetic corridors, with the run core's wall contact response in the loop.
// PETREL (fixed wing) in straight canals of 21, 40, 100, 150 and 240 m, and LANTERN (multirotor) in slots of 10, 20 and 30 m. The pilots are the
// precise scripted follower, the wandering follower, and stick-level human MODELS (mine, not measured people: a delayed, noisy PD steerer).
#include <algorithm>
#include <cmath>
#include <deque>
#include <string>
#include <vector>

#include "Flight/GTFlightRun.h"
#include "Flight/GTRoutePilot.h"
#include "Flight/GTWallAssist.h"
#include "GTTestHarness.h"
#include "Scoring/GTRandom.h"

namespace
{
	FGTCorridor GTWAStraight(double WidthM, double LengthM, double WallM = 80.0)
	{
		FGTCorridor C;
		std::vector<FGTRoutePoint> Line;
		std::vector<FGTCorridorStation> Stations;
		for (double S = 0.0; S <= LengthM + 1e-9; S += 25.0) { Line.push_back({S, 0.0}); }
		for (double S = 0.0; S <= LengthM + 1e-9; S += 100.0)
		{
			FGTCorridorStation St;
			St.SM = S; St.HalfLeftM = 0.5 * WidthM; St.HalfRightM = 0.5 * WidthM; St.WallLeftM = WallM; St.WallRightM = WallM;
			Stations.push_back(St);
		}
		std::string Error;
		C.Build(Line, Stations, Error);
		return C;
	}

	struct FFlat final : IGTGroundQuery
	{
		bool GetGroundHeightM(double, double, double& O) const override { O = 0.0; return true; }
	};

	/** A stick-level human model: sees its lateral offset (north) and track error after a reaction delay, steers with a PD law, and wobbles. Fixed wing: bank; multirotor: strafe. */
	struct FHuman final : IGTInputSource
	{
		bool bMulti;
		double Ky, Kd, Sigma, DelaySeconds, TauSeconds = 0.7, Forward;
		FGTRandom Random;
		double Noise = 0.0;
		struct FObs { double Y, Vy, Psi; };
		std::deque<FObs> History;
		FHuman(bool bInMulti, uint32_t Seed, double InSigma, double InDelay) : bMulti(bInMulti), Sigma(InSigma), DelaySeconds(InDelay)
		{
			Random.Seed(Seed);
			Ky = bMulti ? 0.08 : 0.045; Kd = bMulti ? 0.12 : 2.5; Forward = bMulti ? 0.7 : 0.0;
		}
		FGTPilotInput GetInput(const FGTFlightRun& Run) override
		{
			const double Dt = FGTFlightRun::StepSeconds;
			const double Psi = GT::UnwindRadians(Run.GetTrackRadians() - GT::HalfPi);
			History.push_back({Run.GetPositionM().Y, Run.GetVelocityMps().Y, Psi});
			const size_t Delay = static_cast<size_t>(DelaySeconds / Dt);
			while (History.size() > Delay + 1) { History.pop_front(); }
			const FObs Seen = History.front();
			Noise += (-Noise / TauSeconds) * Dt + Sigma * std::sqrt(2.0 / TauSeconds) * std::sqrt(Dt) * Random.Gaussian();
			FGTPilotInput In;
			In.Forward = Forward;
			In.Right = GT::Clamp(bMulti ? Ky * Seen.Y + Kd * Seen.Vy + Noise : Ky * Seen.Y - Kd * Seen.Psi + Noise, -1.0, 1.0);
			return In;
		}
	};

	enum class EPilot { Precise, Wander, Attentive, Casual };

	struct FResult
	{
		int Runs = 0, CleanCompletions = 0, Completions = 0;
		double ContactsSum = 0.0, WallContactsSum = 0.0, MaxLateralSum = 0.0, MaxLateralWorst = 0.0, MinAgl = 1e9, SecondsSum = 0.0, NearMissSum = 0.0, MinSpeed = 1e9, MaxWeight = 0.0, MeanWeightSum = 0.0, SpeedSum = 0.0;
		bool bFault = false;
	};

	void GTWAFly(EGTAircraftId Aircraft, double WidthM, EPilot Pilot, bool bAssist, unsigned Seed, FResult& R)
	{
		const bool bMulti = Aircraft == EGTAircraftId::Lantern;
		const double Length = bMulti ? 500.0 : 1500.0;
		const FGTCorridor C = GTWAStraight(WidthM, Length + 200.0);
		FFlat Ground;
		FGTMissionSpec M;
		M.MissionId = "wall_assist";
		M.Aircraft = Aircraft;
		M.StartHeadingRadians = GT::HalfPi;
		M.StartAglM = bMulti ? 10.0 : 30.0;
		M.GoalEastM = Length; M.GoalRadiusM = bMulti ? 10.0 : 30.0;
		for (double X = 0.0; X <= Length + 200.0; X += 10.0) { M.Route.push_back({X, 0.0}); }
		M.RunLimitSeconds = 300.0;
		M.bTerrainAssist = true;      // the stock height hold (flat ground): a hands-off multirotor otherwise sinks while it strafes
		M.AssistMode = EGTAssistMode::Hug;   // since 2026-11-28 every aircraft defaults to Off; these tests are about the hold, set explicitly
		FGTFlightRun Run;
		Run.SetCorridor(&C);
		FGTAircraftSpec Tuning = GTGetAircraftSpec(Aircraft);
		// Keep the narrow-slot assist comparison at its original physical stick scale.
		if (bMulti) { Tuning.MaxSpeedMps = 14.0; }
		Run.Start(M, &Ground, nullptr, Seed, false, bMulti ? &Tuning : nullptr);
		FGTRoutePilotConfig PC;
		if (Pilot == EPilot::Wander) { PC.Seed = Seed; PC.LateralWanderM = bMulti ? 4.0 : 10.0; PC.SpeedWanderFraction = 0.10; }
		FGTRoutePilot Route(M.Route, PC);
		FHuman Attentive(bMulti, Seed, bMulti ? 0.08 : 0.10, 0.20), Casual(bMulti, Seed, bMulti ? 0.25 : 0.30, 0.35);
		IGTInputSource* Base = &Route;
		if (Pilot == EPilot::Attentive) { Base = &Attentive; }
		if (Pilot == EPilot::Casual) { Base = &Casual; }
		FGTWallAssist Assist;
		Assist.Config.bEnabled = bAssist;
		FGTWallAssistSource Source(*Base, Assist);
		double MaxY = 0.0, WeightSum = 0.0, SpeedSum = 0.0;
		long long N = 0;
		while (Run.IsRunning())
		{
			Run.StepTick(Source.GetInput(Run));
			MaxY = std::max(MaxY, std::fabs(Run.GetPositionM().Y));
			R.MinSpeed = std::min(R.MinSpeed, Run.GetSpeedMps());
			R.MinAgl = std::min(R.MinAgl, Run.GetPositionM().Z);
			R.MaxWeight = std::max(R.MaxWeight, Assist.GetWeight());
			WeightSum += Assist.GetWeight();
			SpeedSum += Run.GetSpeedMps();
			++N;
		}
		++R.Runs;
		if (Run.GetOutcome() == EGTRunOutcome::Faulted) { R.bFault = true; }
		const bool bComplete = Run.GetOutcome() == EGTRunOutcome::Complete;
		if (bComplete) { ++R.Completions; if (Run.GetContacts() == 0) { ++R.CleanCompletions; } }
		R.ContactsSum += Run.GetContacts();
		R.WallContactsSum += Run.GetCorridorStats().WallContacts;
		R.NearMissSum += Run.GetCorridorStats().NearMisses;
		R.MaxLateralSum += MaxY;
		R.MaxLateralWorst = std::max(R.MaxLateralWorst, MaxY);
		R.SecondsSum += Run.GetElapsedSeconds();
		R.MeanWeightSum += N ? WeightSum / static_cast<double>(N) : 0.0;
		R.SpeedSum += N ? SpeedSum / static_cast<double>(N) : 0.0;
	}
}

GT_TEST(wall_assist_fixed_wing_canals_with_and_without_the_assist)
{
	const double Widths[] = {21.0, 40.0, 100.0, 150.0, 240.0};
	struct FPilot { const char* Name; EPilot Kind; };
	const FPilot Pilots[] = {{"precise", EPilot::Precise}, {"wander 10 m", EPilot::Wander}, {"human attentive", EPilot::Attentive}, {"human casual", EPilot::Casual}};
	int Table21[2][4] = {};
	for (double W : Widths)
	{
		GT_INFO("PETREL, canal %.0f m wide, 1.5 km at 25 m/s (12 seeds; clean = completed with no wall contact):", W);
		for (int Assist = 0; Assist < 2; ++Assist)
		{
			for (int P = 0; P < 4; ++P)
			{
				FResult R;
				const unsigned Count = Pilots[P].Kind == EPilot::Precise ? 1u : 12u;
				for (unsigned Seed = 1; Seed <= Count; ++Seed) { GTWAFly(EGTAircraftId::Petrel, W, Pilots[P].Kind, Assist != 0, Seed, R); }
				const int Scale = Pilots[P].Kind == EPilot::Precise ? 12 : 1;
				GT_INFO("  assist %-3s %-16s %2d of 12 clean, %2d complete; wall contacts per run %.2f, near misses per run %.2f; max lateral mean %.1f m worst %.1f m; mean authority %.2f (max %.2f); min speed %.1f m/s",
					Assist ? "on" : "off", Pilots[P].Name, R.CleanCompletions * Scale, R.Completions * Scale, R.ContactsSum / R.Runs, R.NearMissSum / R.Runs, R.MaxLateralSum / R.Runs, R.MaxLateralWorst, R.MeanWeightSum / R.Runs, R.MaxWeight, R.MinSpeed);
				GT_CHECK(!R.bFault);
				GT_CHECK(R.MinSpeed >= GTGetAircraftSpec(EGTAircraftId::Petrel).MinSpeedMps - 1.5);     // minimum airspeed held, with or without the assist
				if (W == 21.0) { Table21[Assist][P] = R.CleanCompletions * Scale; }
				if (W >= 150.0 && Assist) { GT_CHECK_MSG(R.MeanWeightSum / R.Runs < 0.15, "the assist owns too much of the stick in a %.0f m canal (%.2f)", W, R.MeanWeightSum / R.Runs); }   // off or very light in a wide corridor
			}
		}
	}
	// The prototype's claim: in a 21 m canal the assist turns a casual pilot from hitting the wall into getting through (clean), and costs the precise pilot nothing.
	GT_CHECK(Table21[1][2] == 12 && Table21[1][3] >= 10 && Table21[1][0] == 12);
	GT_CHECK(Table21[0][3] < Table21[1][3]);
}

GT_TEST(wall_assist_multirotor_slots_soft_deflection_and_speed_limiter)
{
	const double Widths[] = {10.0, 20.0, 30.0};
	int CasualClean[3][2] = {};      // [width][assist off, on]
	double PreciseSeconds[3] = {};   // assist on
	struct FPilot { const char* Name; EPilot Kind; };
	const FPilot Pilots[] = {{"precise", EPilot::Precise}, {"wander 4 m", EPilot::Wander}, {"human attentive", EPilot::Attentive}, {"human casual", EPilot::Casual}};
	for (int WI = 0; WI < 3; ++WI)
	{
		const double W = Widths[WI];
		GT_INFO("LANTERN, slot %.0f m wide, 500 m, forward stick 70 percent (12 seeds):", W);
		for (int Assist = 0; Assist < 2; ++Assist)
		{
			for (int P = 0; P < 4; ++P)
			{
				FResult R;
				const unsigned Count = Pilots[P].Kind == EPilot::Precise ? 1u : 12u;
				for (unsigned Seed = 1; Seed <= Count; ++Seed) { GTWAFly(EGTAircraftId::Lantern, W, Pilots[P].Kind, Assist != 0, Seed, R); }
				const int Scale = Pilots[P].Kind == EPilot::Precise ? 12 : 1;
				GT_INFO("  assist %-3s %-16s %2d of 12 clean, %2d complete; contacts per run %.2f (wall %.2f), near misses per run %.2f; max lateral mean %.1f m worst %.1f m; mean speed %.1f m/s, mean time %.0f s, min height %.1f m",
					Assist ? "on" : "off", Pilots[P].Name, R.CleanCompletions * Scale, R.Completions * Scale, R.ContactsSum / R.Runs, R.WallContactsSum / R.Runs, R.NearMissSum / R.Runs, R.MaxLateralSum / R.Runs, R.MaxLateralWorst, R.SpeedSum / R.Runs, R.SecondsSum / R.Runs, R.MinAgl);
				GT_CHECK(!R.bFault);
				GT_CHECK(R.MinAgl > 5.0);      // the height hold keeps the aircraft off the ground while it strafes
				if (Pilots[P].Kind == EPilot::Casual) { CasualClean[WI][Assist] = R.CleanCompletions; }
				if (Assist && Pilots[P].Kind != EPilot::Casual) { GT_CHECK_MSG(R.CleanCompletions * Scale == 12, "%s must be clean in a %.0f m slot with the assist", Pilots[P].Name, W); }
				if (Assist && Pilots[P].Kind == EPilot::Precise) { PreciseSeconds[WI] = R.SecondsSum / R.Runs; }
			}
		}
	}
	// The assist rescues the noisy pilot in the tightest slot and never makes any slot worse; the cost is time (the limiter holds the speed a slot's width supports).
	GT_CHECK(CasualClean[0][1] >= 8 && CasualClean[0][1] > CasualClean[0][0]);
	GT_CHECK(CasualClean[1][1] == 12 && CasualClean[2][1] == 12);
	GT_INFO("precise pilot, assist on: %.0f s in the 10 m slot, %.0f s in 20 m, %.0f s in 30 m (500 m; %.0f s with no assist)", PreciseSeconds[0], PreciseSeconds[1], PreciseSeconds[2], 36.0);
	GT_CHECK(PreciseSeconds[0] > PreciseSeconds[1] && PreciseSeconds[1] > PreciseSeconds[2]);
}
