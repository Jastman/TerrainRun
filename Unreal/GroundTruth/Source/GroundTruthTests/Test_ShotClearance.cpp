// WS5 (gt-flow): every cinematic shot of the booth loop keeps terrain clearance on EVERY mission in Config/missions.json (the real ones
// and the synthetic ones), at fine time steps. The ground is the mission's baked raster (the same one the flight uses).
#include <algorithm>
#include <cmath>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "Cameras/GTCinematicShots.h"
#include "GTTestHarness.h"
#include "Greybox/GTGreyboxMission.h"
#include "Greybox/GTRelayCompound.h"

namespace
{
	std::string GTSCRoot()
	{
		std::string Here = __FILE__;
		const size_t Slash = Here.find_last_of('/');
		return (Slash == std::string::npos ? std::string(".") : Here.substr(0, Slash)) + "/../..";
	}

	struct FSCStats
	{
		double MinAboveGround = 1.e30;     // camera height above the ground at its own position
		double MinAboveDense = 1.e30;      // camera height above the highest ground on a dense 5 m grid within 20 m
		long long Frames = 0;
		long long Raised = 0;
		double MaxStepM = 0.0;             // largest height change between two frames
		bool bFinite = true;
	};

	/** Independent check, a denser stencil than the implementation's: a 5 m grid within 20 m of the camera. */
	double GTSCDenseMax(const IGTGroundQuery& G, double E, double N)
	{
		double Max = -1.e30;
		for (int I = -4; I <= 4; ++I)
		{
			for (int J = -4; J <= 4; ++J)
			{
				double H = 0.0;
				if (G.GetGroundHeightM(E + 5.0 * I, N + 5.0 * J, H)) { Max = std::max(Max, H); }
			}
		}
		return Max;
	}

	void GTSCCheckPose(const IGTGroundQuery& G, const FGTChaseCameraPose& P, FSCStats& S, double PreviousZ, bool bCheckStep, double UnraisedZ)
	{
		++S.Frames;
		if (P.PositionM.ContainsNaN() || P.ForwardDir.ContainsNaN() || !P.ForwardDir.IsNormalized() || !std::isfinite(P.FovDegrees)) { S.bFinite = false; return; }
		double Ground = 0.0;
		if (G.GetGroundHeightM(P.PositionM.X, P.PositionM.Y, Ground)) { S.MinAboveGround = std::min(S.MinAboveGround, P.PositionM.Z - Ground); }
		const double Dense = GTSCDenseMax(G, P.PositionM.X, P.PositionM.Y);
		if (Dense > -1.e29) { S.MinAboveDense = std::min(S.MinAboveDense, P.PositionM.Z - Dense); }
		if (P.PositionM.Z > UnraisedZ + 1.0e-6) { ++S.Raised; }
		if (bCheckStep) { S.MaxStepM = std::max(S.MaxStepM, std::fabs(P.PositionM.Z - PreviousZ)); }
	}
}

GT_TEST(every_cinematic_shot_keeps_terrain_clearance_on_every_mission)
{
	const std::string Root = GTSCRoot();
	std::ifstream In(Root + "/Config/missions.json", std::ios::binary);
	GT_CHECK_MSG(static_cast<bool>(In), "Config/missions.json missing");
	if (!In) { return; }
	const std::string Text((std::istreambuf_iterator<char>(In)), std::istreambuf_iterator<char>());
	const FGTReadProjectFile Reader = [Root](const std::string& Rel, std::vector<uint8_t>& Out)
	{
		std::ifstream F(Root + "/" + Rel, std::ios::binary);
		if (!F) { return false; }
		Out.assign(std::istreambuf_iterator<char>(F), std::istreambuf_iterator<char>());
		return true;
	};
	std::vector<FGTMissionListing> Listing;
	std::string Error;
	GT_CHECK_MSG(GTListGreyboxMissions(Text, Listing, Error), "%s", Error.c_str());
	GT_CHECK(Listing.size() >= 5);
	int Missions = 0;
	for (const FGTMissionListing& L : Listing)
	{
		FGTGreyboxMission M;
		GT_CHECK_MSG(GTLoadGreyboxMission(Text, Reader, L.AircraftId, L.MissionId, M, Error), "%s: %s", L.MissionId.c_str(), Error.c_str());
		if (!M.Ground.IsValid()) { continue; }
		++Missions;
		FGTGridGroundQuery Ground(&M.Ground);
		// The geometry the director derives from the mission (AGTFlowDirector::BuildBrief and RebuildCompound).
		GTShots::FGTShotContext X;
		const FGTHeightGrid& G = M.Ground;
		const double MinE = G.OriginEastM, MaxE = G.OriginEastM + (G.Columns - 1) * G.CellSizeM, MinN = G.OriginNorthM, MaxN = G.OriginNorthM + (G.Rows - 1) * G.CellSizeM;
		double Z = 0.0;
		Ground.GetGroundHeightM(0.5 * (MinE + MaxE), 0.5 * (MinN + MaxN), Z);
		X.MapCenter = FGTVec3(0.5 * (MinE + MaxE), 0.5 * (MinN + MaxN), Z);
		X.MapExtentM = std::max(MaxE - MinE, MaxN - MinN);
		double RMinE = 1e18, RMaxE = -1e18, RMinN = 1e18, RMaxN = -1e18;
		for (const FGTRoutePoint& P : M.Spec.Route) { RMinE = std::min(RMinE, P.EastM); RMaxE = std::max(RMaxE, P.EastM); RMinN = std::min(RMinN, P.NorthM); RMaxN = std::max(RMaxN, P.NorthM); }
		const double RE = 0.5 * (RMinE + RMaxE), RN = 0.5 * (RMinN + RMaxN);
		double RG = 0.0;
		Ground.GetGroundHeightM(RE, RN, RG);
		X.RouteCenter = FGTVec3(RE, RN, RG);
		X.RouteExtentM = std::max(RMaxE - RMinE, RMaxN - RMinN) * 1.4 + 200.0;
		const FGTRoutePoint& A = M.Spec.Route[M.Spec.Route.size() - 2];
		const FGTRoutePoint& B = M.Spec.Route.back();
		const FGTRelayCompound Compound = GTBuildRelayCompound(M.RelayEastM, M.RelayNorthM, std::atan2(B.EastM - A.EastM, B.NorthM - A.NorthM), &Ground);
		X.CompoundCenter = FGTVec3(Compound.CenterEastM, Compound.CenterNorthM, Compound.CenterGroundM);
		X.MastTopM = Compound.MastTopM();
		double SG = X.MapCenter.Z;
		Ground.GetGroundHeightM(M.Spec.StartEastM, M.Spec.StartNorthM, SG);
		X.Start = FGTVec3(M.Spec.StartEastM, M.Spec.StartNorthM, SG);
		X.StartHeadingRadians = M.Spec.StartHeadingRadians;
		X.Ground = &Ground;

		struct FShot { const char* Name; FSCStats Stats; };
		std::vector<FShot> Shots;
		auto RunTimed = [&](const char* Name, double Duration, double Dt, auto&& Fn, auto&& Unraised, bool bCheckStep)
		{
			FShot S{Name, FSCStats()};
			double PrevZ = 0.0;
			for (double T = 0.0; T <= Duration + 1e-9; T += Dt)
			{
				const FGTChaseCameraPose P = Fn(T);
				GTSCCheckPose(Ground, P, S.Stats, PrevZ, bCheckStep && T > 0.0, Unraised(T));
				PrevZ = P.PositionM.Z;
			}
			Shots.push_back(S);
		};
		const auto NoUnraised = [](double) { return -1.0e30; };
		// Orbits run a full revolution of the booth's own rates (Wall 157 s, Choose 79 s, Recap 52 s) at 0.1 s steps.
		RunTimed("wall", 160.0, 0.1, [&](double T) { return GTShots::WallShot(X, T); }, NoUnraised, true);
		RunTimed("choose", 80.0, 0.1, [&](double T) { return GTShots::ChooseShot(X, T); }, NoUnraised, false);   // the globe view (16,500 km, 1.2% breathing): no terrain step to check, like Drop
		RunTimed("recap", 55.0, 0.1, [&](double T) { return GTShots::RecapShot(X, T); }, NoUnraised, true);
		// Brief for 12 s and the whole sway period (18 s), at 0.05 s steps.
		RunTimed("brief", 40.0, 0.05, [&](double T) { return GTShots::BriefShot(X, T); }, NoUnraised, true);
		// Scan from four sides, Drop, at 0.05 s steps (8 s each).
		for (int Side = 0; Side < 4; ++Side)
		{
			X.ScanStartAngleRadians = Side * GT::HalfPi;
			RunTimed("scan", 8.0, 0.05, [&](double T) { return GTShots::ScanShot(X, T / 8.0); }, NoUnraised, true);
		}
		RunTimed("drop", 8.0, 0.05, [&](double T) { return GTShots::DropShot(X, T / 8.0); }, NoUnraised, false);
		{
			FShot S{"debrief", FSCStats()};
			GTSCCheckPose(Ground, GTShots::DebriefShot(X), S.Stats, 0.0, false, -1.0e30);
			Shots.push_back(S);
		}
		double WorstGround = 1.e30, WorstDense = 1.e30, MaxStep = 0.0;
		long long Frames = 0;
		for (const FShot& S : Shots)
		{
			GT_CHECK_MSG(S.Stats.bFinite, "%s %s: a pose was not finite", L.MissionId.c_str(), S.Name);
			// The camera is at least the 25 m margin above the ground under it, and at least 15 m above the highest ground on a dense 5 m grid within 20 m.
			GT_CHECK_MSG(S.Stats.MinAboveGround >= 25.0 - 1e-6, "%s %s: the camera came within %.1f m of the ground", L.MissionId.c_str(), S.Name, S.Stats.MinAboveGround);
			GT_CHECK_MSG(S.Stats.MinAboveDense >= 15.0, "%s %s: the camera came within %.1f m of the highest ground within 20 m", L.MissionId.c_str(), S.Name, S.Stats.MinAboveDense);
			// No jump: the height changes smoothly (the look-ahead lifts the camera before a ridge, not at it).
			GT_CHECK_MSG(S.Stats.MaxStepM < 60.0, "%s %s: the camera height jumped %.1f m in one frame", L.MissionId.c_str(), S.Name, S.Stats.MaxStepM);
			WorstGround = std::min(WorstGround, S.Stats.MinAboveGround);
			WorstDense = std::min(WorstDense, S.Stats.MinAboveDense);
			MaxStep = std::max(MaxStep, S.Stats.MaxStepM);
			Frames += S.Stats.Frames;
		}
		// What the orbit chose for the Wall: radius used (it shrinks when the circle crosses high ground) and its height above the map centre.
		const FGTChaseCameraPose W0 = GTShots::WallShot(X, 0.0);
		const double WallRadius = std::hypot(W0.PositionM.X - X.MapCenter.X, W0.PositionM.Y - X.MapCenter.Y);
		GT_INFO("%-22s %5lld poses over 9 shots: lowest %.1f m above the ground under the camera (%.1f m over the highest ground within 20 m), biggest height step %.1f m per frame; Wall orbit radius %.0f m of %.0f m asked, %.0f m above the map centre",
			L.MissionId.c_str(), Frames, WorstGround, WorstDense, MaxStep, WallRadius, 0.35 * X.MapExtentM, W0.PositionM.Z - X.MapCenter.Z);
		GT_CHECK(WallRadius >= 0.30 * 0.35 * X.MapExtentM);
	}
	GT_CHECK_MSG(Missions >= 5, "only %d missions had rasters", Missions);
}

GT_TEST(an_orbit_beside_a_wall_shrinks_or_rises_and_never_goes_through_it)
{
	// A synthetic wall: a 300 m ridge for east > 150 m, flat 0 elsewhere. An orbit of radius 400 m about the origin crosses it.
	struct FWall final : IGTGroundQuery
	{
		bool GetGroundHeightM(double E, double, double& O) const override { O = E > 150.0 ? 300.0 : 0.0; return true; }
	} Wall;
	GTShots::FGTShotClearance C;
	double MinClear = 1e30, MinRadius = 1e30, MaxRadius = 0.0;
	for (double T = 0.0; T <= 160.0; T += 0.1)
	{
		const FGTChaseCameraPose P = GTShots::OrbitSafe(FGTVec3(0, 0, 0), 400.0, 100.0, 0.0, 0.0, 0.04, T, 60.0, &Wall, C);
		double Ground = 0.0;
		Wall.GetGroundHeightM(P.PositionM.X, P.PositionM.Y, Ground);
		MinClear = std::min(MinClear, P.PositionM.Z - Ground);
		const double R = std::hypot(P.PositionM.X, P.PositionM.Y);
		MinRadius = std::min(MinRadius, R);
		MaxRadius = std::max(MaxRadius, R);
	}
	GT_INFO("orbit beside a 300 m wall: radius %.0f m of 400 m asked, lowest clearance %.1f m", MinRadius, MinClear);
	GT_CHECK(MinClear >= 25.0 - 1e-6);
	GT_CHECK_NEAR(MinRadius, MaxRadius, 1e-6);         // a constant radius: it does not wobble
	GT_CHECK(MinRadius <= 400.0);
	// The same orbit with no wall is unchanged: radius 400 m, 100 m up.
	struct FFlat final : IGTGroundQuery { bool GetGroundHeightM(double, double, double& O) const override { O = 0.0; return true; } } Flat;
	const FGTChaseCameraPose Free = GTShots::OrbitSafe(FGTVec3(0, 0, 0), 400.0, 100.0, 0.0, 0.0, 0.04, 10.0, 60.0, &Flat, C);
	GT_CHECK_NEAR(std::hypot(Free.PositionM.X, Free.PositionM.Y), 400.0, 1e-6);
	GT_CHECK_NEAR(Free.PositionM.Z, 100.0, 1e-6);
	// Without a ground query the shot is the plain one.
	const FGTChaseCameraPose Plain = GTShots::OrbitSafe(FGTVec3(0, 0, 0), 400.0, 100.0, 0.0, 0.0, 0.04, 10.0, 60.0, nullptr, C);
	GT_CHECK_NEAR(Plain.PositionM.Z, 100.0, 1e-6);
	// A path that runs into a ridge is lifted before it arrives (look-ahead), not at it: the Brief-style sweep towards the wall.
	auto Sweep = [](double T) { FGTChaseCameraPose P; P.PositionM = FGTVec3(T * 50.0, 0.0, 40.0); P.ForwardDir = FGTVec3(1, 0, 0); return P; };
	const FGTChaseCameraPose Early = GTShots::Cleared(Sweep, 1.0, 3.0, &Wall, C, false, FGTVec3());   // at east 50 m, the wall (east 150 m, stencil 40 m) is 2.2 s ahead
	GT_CHECK(Early.PositionM.Z > 300.0);                                                              // already above the ridge crest plus the margin
	const FGTChaseCameraPose Late = GTShots::Cleared(Sweep, 1.0, 0.0, &Wall, C, false, FGTVec3());
	GT_CHECK_NEAR(Late.PositionM.Z, 40.0, 1e-9);                                                      // without look-ahead it would have waited
}

GT_TEST(a_blend_between_two_shots_across_a_ridge_is_lifted_over_it_and_starts_and_ends_on_its_poses)
{
	struct FWall final : IGTGroundQuery
	{
		bool GetGroundHeightM(double E, double, double& O) const override { O = (E > -100.0 && E < 100.0) ? 300.0 : 0.0; return true; }
	} Wall;
	GTShots::FGTShotClearance C;
	FGTChaseCameraPose A, B;
	A.PositionM = FGTVec3(-400.0, 0.0, 3.0);   // like the chase camera: 3 m up
	B.PositionM = FGTVec3(400.0, 0.0, 60.0);
	A.ForwardDir = B.ForwardDir = FGTVec3(1, 0, 0);
	const FGTChaseCameraPose Start = GTShots::BlendSafe(A, B, 0.0, &Wall, C);
	GT_CHECK_NEAR(Start.PositionM.Z, 3.0, 1e-9);                      // no pop on the first frame
	const FGTChaseCameraPose End = GTShots::BlendSafe(A, B, 1.0, &Wall, C);
	GT_CHECK_NEAR(End.PositionM.Z, 60.0, 1e-9);
	double MinOverRidge = 1e30;
	for (double T = 0.0; T <= 1.0; T += 0.01)
	{
		const FGTChaseCameraPose P = GTShots::BlendSafe(A, B, T, &Wall, C);
		double G = 0.0;
		Wall.GetGroundHeightM(P.PositionM.X, P.PositionM.Y, G);
		if (G > 100.0) { MinOverRidge = std::min(MinOverRidge, P.PositionM.Z - G); }
	}
	GT_CHECK_MSG(MinOverRidge > 0.0, "the blend passed through the ridge (%.1f m)", MinOverRidge);
	GT_INFO("blend across a 300 m ridge: lowest height over the ridge top %.1f m", MinOverRidge);
}
