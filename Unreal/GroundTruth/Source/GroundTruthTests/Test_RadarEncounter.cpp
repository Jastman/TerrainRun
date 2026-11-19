// Radar encounter numbers (2026-11-13, radar mechanic pass): floor shaping (Greybox/GTFloorShape.h) and how often careful, default-assisted and careless
// flights of the PETREL Waimea run are hidden or seen. Synthetic and illustrative radar. Plain C++.
#include <algorithm>
#include <cmath>
#include <deque>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "Flight/GTFlightRun.h"
#include "Flight/GTRoutePilot.h"
#include "GTTestHarness.h"
#include "GTTestSupport.h"
#include "Greybox/GTGreyboxMission.h"
#include "Radar/GTCoverageRaster.h"
#include "Scoring/GTScoring.h"

namespace
{
	std::string REReadRoot()
	{
		std::string Here = __FILE__;
		const size_t Slash = Here.find_last_of('/');
		return (Slash == std::string::npos ? std::string(".") : Here.substr(0, Slash)) + "/../..";
	}

	bool REReadBytes(const std::string& Path, std::vector<uint8_t>& Out)
	{
		std::ifstream In(Path, std::ios::binary);
		if (!In) { return false; }
		Out.assign(std::istreambuf_iterator<char>(In), std::istreambuf_iterator<char>());
		return true;
	}

	FGTReadProjectFile REReader()
	{
		const std::string Root = REReadRoot();
		return [Root](const std::string& Relative, std::vector<uint8_t>& Out) { return REReadBytes(Root + "/" + Relative, Out); };
	}

	std::string REMissions()
	{
		std::vector<uint8_t> B;
		REReadBytes(REReadRoot() + "/Config/missions.json", B);
		return std::string(B.begin(), B.end());
	}

	/** A visitor-like pilot: sees the world a little late, moves the stick through a lag and adds smooth noise (same idea as the skill tests' imperfect pilot). */
	class FNoisyPilot final : public IGTInputSource
	{
	public:
		FNoisyPilot(IGTInputSource& InIdeal, uint32_t Seed, double Reaction, double Lag, double TurnNoise, double ClimbNoise)
			: Ideal(InIdeal), ReactionTicks(static_cast<size_t>(std::lround(Reaction * 120.0))), LagSeconds(Lag), TurnN(TurnNoise), ClimbN(ClimbNoise)
		{
			FGTRandom R;
			R.Seed(Seed);
			for (int I = 0; I < 6; ++I) { Phase[I] = 2.0 * GT::Pi * R.Uniform(); Freq[I] = 0.15 + 0.6 * R.Uniform(); }
		}
		FGTPilotInput GetInput(const FGTFlightRun& Run) override
		{
			Delay.push_back(Ideal.GetInput(Run));
			const FGTPilotInput Seen = Delay.front();
			if (Delay.size() > ReactionTicks) { Delay.pop_front(); }
			const double T = Run.GetElapsedSeconds();
			const double A = std::min(1.0, (1.0 / 120.0) / std::max(1.e-6, LagSeconds));
			Out.Right += (Seen.Right - Out.Right) * A;
			Out.Forward += (Seen.Forward - Out.Forward) * A;
			Out.Climb += (Seen.Climb - Out.Climb) * A;
			Out.Yaw += (Seen.Yaw - Out.Yaw) * A;
			FGTPilotInput F = Out;
			F.Right = GT::Clamp(F.Right + TurnN * Noise(T, 0), -1.0, 1.0);
			F.Climb = GT::Clamp(F.Climb + ClimbN * Noise(T, 1), -1.0, 1.0);
			return F;
		}
	private:
		double Noise(double T, int Ch) const
		{
			const int A = Ch * 3;
			return (std::sin(2.0 * GT::Pi * Freq[A] * T + Phase[A]) + std::sin(2.0 * GT::Pi * Freq[A + 1] * T + Phase[A + 1]) + std::sin(2.0 * GT::Pi * Freq[A + 2] * T + Phase[A + 2])) / 3.0;
		}
		IGTInputSource& Ideal;
		std::deque<FGTPilotInput> Delay;
		size_t ReactionTicks;
		double LagSeconds, TurnN, ClimbN;
		FGTPilotInput Out;
		double Phase[6] = {};
		double Freq[6] = {};
	};

	enum class EVisitor { Careful, Assisted, Careless };

	struct FEncounter
	{
		double SeenFraction = 0.0;      // seen seconds / flight seconds (flight ends on lock)
		double HiddenFraction = 0.0;
		int Complete = 0, Locked = 0, Runs = 0;
		double MeanSeen = 0.0, MeanHidden = 0.0, MeanProgress = 0.0;
	};

	/** Flies Seeds runs of one visitor type over the mission as loaded (its floor already carries the missions.json shape). */
	FEncounter Fly(const FGTGreyboxMission& M, const FGTHeightGrid& Floor, EVisitor Who, int Seeds, bool bTrace = false)
	{
		FGTGridGroundQuery Ground(&M.Ground);
		FGTGridFloorQuery FloorQ(&Floor);
		FEncounter E;
		for (int Seed = 1; Seed <= Seeds; ++Seed)
		{
			FGTMissionSpec Spec = M.Spec;
			double PreferredAgl = 22.0;
			double Reaction = 0.3, Lag = 0.3, TurnNoise = 0.25, ClimbNoise = 0.3;
			switch (Who)
			{
			case EVisitor::Careful: Spec.AssistMode = EGTAssistMode::Off; PreferredAgl = 22.0; break;
			case EVisitor::Assisted: Spec.AssistMode = EGTAssistMode::Hug; PreferredAgl = 20.0; break;
			case EVisitor::Careless: Spec.AssistMode = EGTAssistMode::Off; PreferredAgl = 45.0; Reaction = 0.4; ClimbNoise = 0.45; break;
			}
			GTAdjustStartHeight(Spec, Ground, FloorQ, 5.0, 0.6, nullptr);
			FGTFlightRun Run;
			Run.SetCorridor(M.bHasCorridor ? &M.Corridor : nullptr);
			Run.Start(Spec, &Ground, &FloorQ, static_cast<uint32_t>(Seed), false);
			FGTRoutePilotConfig C;
			C.PreferredAglM = PreferredAgl;
			C.SpeedFraction = 1.0;
			C.Seed = static_cast<uint32_t>(Seed);
			C.LateralWanderM = 0.0;
			FGTRoutePilot Ideal(Spec.Route, C);
			FNoisyPilot Pilot(Ideal, static_cast<uint32_t>(Seed) * 7919u, Reaction, Lag, TurnNoise, ClimbNoise);
			int Tick = 0;
			while (Run.IsRunning())
			{
				Run.StepTick(Pilot.GetInput(Run));
				if (bTrace && Seed == 1 && (Tick++ % 240) == 0)
				{
					double Agl = 0.0, G = 0.0, Fl = 0.0;
					Run.GetAglM(Agl);
					Ground.GetGroundHeightM(Run.GetPositionM().X, Run.GetPositionM().Y, G);
					FloorQ.GetFloorHeightM(Run.GetPositionM().X, Run.GetPositionM().Y, Fl);
					GT_INFO("    t %.0f s: AGL %.1f, floor AGL %.1f, margin %+.1f (preferred %.1f)", Run.GetElapsedSeconds(), Agl, Fl - G, Agl - (Fl - G), Run.GetAssist().PreferredAglM);
				}
			}
			const FGTRunSummary S = Run.GetSummary();
			E.Runs++;
			if (S.Outcome == EGTRunOutcome::Complete) { E.Complete++; }
			if (S.Outcome == EGTRunOutcome::Locked) { E.Locked++; }
			E.MeanSeen += S.ExposureSeconds;
			E.MeanHidden += S.HiddenSeconds;
			E.SeenFraction += S.FlightSeconds > 0 ? S.ExposureSeconds / S.FlightSeconds : 0.0;
			E.HiddenFraction += S.FlightSeconds > 0 ? S.HiddenSeconds / S.FlightSeconds : 0.0;
		}
		const double N = std::max(1, E.Runs);
		E.SeenFraction /= N; E.HiddenFraction /= N; E.MeanSeen /= N; E.MeanHidden /= N;
		return E;
	}

	void Print(const char* Label, const char* Who, const FEncounter& E)
	{
		GT_INFO("%-28s %-9s seen %.0f%% hidden %.0f%% of flight (mean seen %.1f s, hidden %.1f s); %d of %d complete, %d locked",
			Label, Who, 100.0 * E.SeenFraction, 100.0 * E.HiddenFraction, E.MeanSeen, E.MeanHidden, E.Complete, E.Runs, E.Locked);
	}
}

GT_TEST(floor_shape_lowers_the_floor_and_opens_caps_without_ever_raising_it)
{
	FGTHeightGrid Ground, Floor;
	Ground.Columns = Floor.Columns = 21; Ground.Rows = Floor.Rows = 21; Ground.CellSizeM = Floor.CellSizeM = 10.0;
	Ground.Heights.assign(441, 100.0f);
	Floor.Heights.assign(441, 160.0f);                 // 60 m above flat ground
	const std::vector<FGTRoutePoint> Route = {{0.0, 100.0}, {200.0, 100.0}};
	FGTFloorShape Shape;
	Shape.BiasM = -10.0;
	Shape.MinAglM = 14.0;
	Shape.Caps.push_back({0.0, 100.0, 30.0, 20.0, 20.0});
	FGTHeightGrid Shaped = Floor;
	GTApplyFloorShape(Shaped, Ground, Route, Shape);
	double Mid = 0.0, FarOff = 0.0, Past = 0.0;
	GT_CHECK(Shaped.Sample(50.0, 100.0, Mid));
	GT_CHECK(Shaped.Sample(50.0, 190.0, FarOff));    // 90 m from the route: beyond half width + ramp, only the bias
	GT_CHECK(Shaped.Sample(180.0, 100.0, Past));     // beyond s1 and its ramp: only the bias
	GT_CHECK_NEAR(Mid - 100.0, 30.0, 0.01);
	GT_CHECK_NEAR(FarOff - 100.0, 50.0, 0.01);
	GT_CHECK_NEAR(Past - 100.0, 50.0, 0.01);
	for (float H : Shaped.Heights) { GT_CHECK(H <= 150.0f + 1e-3f && H >= 114.0f - 1e-3f); }   // never raised above the biased floor, never under ground + min AGL
	// The minimum AGL holds: a floor only 20 m up with a -10 m bias stops at 14 m above ground.
	FGTHeightGrid Low = Floor; Low.Heights.assign(441, 120.0f);
	Shape.Caps.clear(); Shape.BiasM = -10.0;
	GTApplyFloorShape(Low, Ground, Route, Shape);
	GT_CHECK_NEAR(Low.At(5, 5) - 100.0, 14.0, 0.01 + 0.0);
	// An inactive shape changes nothing.
	FGTHeightGrid Same = Floor;
	GTApplyFloorShape(Same, Ground, Route, FGTFloorShape());
	GT_CHECK(Same.Heights == Floor.Heights);
}

// The Waimea numbers (illustrative radar, floor shaped by missions.json floor.shape): a visitor flying a steady 22 m above ground is mostly hidden and
// finishes; an unassisted visitor cruising at 45 m is caught. The terrain-hug assist is reported, not required (it flies ~10 m above its preferred height in the canyon).
GT_TEST(waimea_encounter_numbers_careful_hidden_careless_caught)
{
	FGTGreyboxMission M;
	std::string Error;
	GT_CHECK_MSG(GTLoadGreyboxMission(REMissions(), REReader(), "PETREL", "vr_petrel_kauai_waimea", M, Error), "%s", Error.c_str());
	GT_CHECK_EQ(M.FloorShape.Caps.size(), 2);
	GT_CHECK_NEAR(M.FloorShape.BiasM, -10.0, 1e-9);
	GT_CHECK(M.GatesError.empty());
	{
		FGTGridGroundQuery G(&M.Ground);
		FGTGridFloorQuery Fq(&M.Floor);
		for (const FGTGate& Gate : M.Spec.Gates)
		{
			double Gr = 0.0, Fl = 0.0;
			GT_CHECK(Fq.GetFloorHeightM(Gate.CentreM.X, Gate.CentreM.Y, Fl));
			GT_CHECK(G.GetGroundHeightM(Gate.CentreM.X, Gate.CentreM.Y, Gr));
			GT_INFO("gate %s: centre %.1f m AGL, shaped floor %.1f m AGL", Gate.Id.c_str(), Gate.CentreM.Z - Gr, Fl - Gr);
			GT_CHECK(Fl >= Gate.CentreM.Z + 3.5);       // every gate can still be flown hidden
		}
	}
	const FEncounter Careful = Fly(M, M.Floor, EVisitor::Careful, 8);
	const FEncounter Assisted = Fly(M, M.Floor, EVisitor::Assisted, 8);
	const FEncounter Careless = Fly(M, M.Floor, EVisitor::Careless, 8);
	Print("Waimea (shaped, lock 5 s)", "careful", Careful);
	Print("Waimea (shaped, lock 5 s)", "hug 20 m", Assisted);
	Print("Waimea (shaped, lock 5 s)", "careless", Careless);
	GT_CHECK(Careful.Complete >= 7);
	GT_CHECK(Careful.SeenFraction < 0.12);
	GT_CHECK(Careful.MeanSeen > 0.5);              // and there is some tension: the careful line does get clipped
	GT_CHECK(Careless.Locked >= 7);
	GT_CHECK(Careless.SeenFraction > 0.4);
}

GT_TEST(coverage_smoothing_removes_single_cell_speckle_and_keeps_solid_areas)
{
	FGTCoverageRaster R;
	R.Columns = 9; R.Rows = 9; R.CellSizeM = 10.0;
	R.Level.assign(81, 0);
	for (int Row = 0; Row < 9; ++Row) { for (int Col = 5; Col < 9; ++Col) { R.Level[static_cast<size_t>(Row) * 9 + static_cast<size_t>(Col)] = 2; } }
	R.Level[4 * 9 + 1] = 1;   // a lone speckle in the clear area
	R.Level[4 * 9 + 7] = 0;   // a lone hole in the solid area
	GTSmoothCoverage(R);
	GT_CHECK_EQ(static_cast<int>(R.Level[4 * 9 + 1]), 0);
	GT_CHECK_EQ(static_cast<int>(R.Level[4 * 9 + 7]), 2);
	GT_CHECK_EQ(static_cast<int>(R.Level[0]), 0);
	GT_CHECK_EQ(static_cast<int>(R.Level[8]), 2);
	GT_CHECK_EQ(static_cast<int>(R.Level[4 * 9 + 6]), 2);
}

GT_TEST(coverage_raster_levels_follow_floor_height_above_ground_and_the_shaped_waimea_has_both_tiers)
{
	FGTHeightGrid Ground, Floor;
	Ground.OriginEastM = 0; Ground.OriginNorthM = 0; Ground.CellSizeM = 10; Ground.Columns = 11; Ground.Rows = 11;
	Ground.Heights.assign(121, 100.0f);
	Floor = Ground;
	for (int R = 0; R < 11; ++R) { for (int C = 0; C < 11; ++C) { Floor.Heights[static_cast<size_t>(R) * 11 + static_cast<size_t>(C)] = 100.0f + (C < 4 ? 15.0f : (C < 8 ? 45.0f : 80.0f)); } }
	FGTGridGroundQuery GQ(&Ground);
	FGTGridFloorQuery FQ(&Floor);
	const FGTCoverageRaster R = GTBuildCoverageRaster(FQ, GQ, 0.0, 100.0, 0.0, 100.0, nullptr, 10);
	GT_CHECK(R.IsValid());
	GT_CHECK_EQ(R.Columns, 10);
	GT_CHECK_EQ(static_cast<int>(R.Level[0]), 2);    // floor 15 m above ground
	GT_CHECK_EQ(static_cast<int>(R.Level[5]), 1);    // 45 m: between the 30 m and 60 m display tiers
	GT_CHECK_EQ(static_cast<int>(R.Level[9]), 0);    // 80 m: clear
	const std::vector<std::pair<double, double>> Line = {{0.0, 0.0}, {0.0, 100.0}};   // a route down the west edge: only the band near it is shaded
	const FGTCoverageRaster B = GTBuildCoverageRaster(FQ, GQ, 0.0, 100.0, 0.0, 100.0, &Line, 10);
	GT_CHECK_EQ(static_cast<int>(B.Level[0]), 2);
	GT_CHECK_EQ(static_cast<int>(B.Level[5]), 1);   // 55 m east of the route, inside the 160 m band
	GT_CHECK_EQ(static_cast<int>(B.Level[9]), 0);   // 80 m floor: clear
	FGTGreyboxMission M;
	std::string Error;
	GT_CHECK(GTLoadGreyboxMission(REMissions(), REReader(), "PETREL", "vr_petrel_kauai_waimea", M, Error));
	FGTGridGroundQuery WG(&M.Ground);
	FGTGridFloorQuery WF(&M.Floor);
	std::vector<std::pair<double, double>> WRoute;
	for (const FGTRoutePoint& Pt : M.Spec.Route) { WRoute.emplace_back(Pt.EastM, Pt.NorthM); }
	const double MaxE = M.Ground.OriginEastM + (M.Ground.Columns - 1) * M.Ground.CellSizeM, MaxN = M.Ground.OriginNorthM + (M.Ground.Rows - 1) * M.Ground.CellSizeM;
	const FGTCoverageRaster W = GTBuildCoverageRaster(WF, WG, M.Ground.OriginEastM, MaxE, M.Ground.OriginNorthM, MaxN, &WRoute);
	int Count[3] = {0, 0, 0};
	for (uint8_t L : W.Level) { ++Count[L]; }
	GT_INFO("Waimea coverage raster %dx%d: clear %d, seen above 45 m %d, seen above 25 m %d", W.Columns, W.Rows, Count[0], Count[1], Count[2]);
	{
		int Bin[8] = {0, 0, 0, 0, 0, 0, 0, 0};   // route floor AGL: <15, <20, <25, <30, <35, <40, <50, 50+
		int N = 0;
		for (size_t I = 0; I + 1 < M.Spec.Route.size(); ++I)
		{
			for (int K = 0; K < 4; ++K)
			{
				const double T = K / 4.0, E = M.Spec.Route[I].EastM + (M.Spec.Route[I + 1].EastM - M.Spec.Route[I].EastM) * T, Nn = M.Spec.Route[I].NorthM + (M.Spec.Route[I + 1].NorthM - M.Spec.Route[I].NorthM) * T;
				double F = 0, G = 0;
				if (!WF.GetFloorHeightM(E, Nn, F) || !WG.GetGroundHeightM(E, Nn, G)) { continue; }
				const double A = F - G;
				++Bin[A < 15 ? 0 : A < 20 ? 1 : A < 25 ? 2 : A < 30 ? 3 : A < 35 ? 4 : A < 40 ? 5 : A < 50 ? 6 : 7];
				++N;
			}
		}
		GT_INFO("Waimea route floor AGL histogram (%d samples): <15 %d, <20 %d, <25 %d, <30 %d, <35 %d, <40 %d, <50 %d, 50+ %d", N, Bin[0], Bin[1], Bin[2], Bin[3], Bin[4], Bin[5], Bin[6], Bin[7]);
	}
	GT_CHECK(W.IsValid());
	GT_CHECK(Count[1] > 0 && Count[2] > 0 && Count[0] > 0);
}
