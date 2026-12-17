// TERRAIN RUN ARCADE, Free Fly collision (Arcade/GTArcadeFreeFlyCollision.h): the swept check cannot be tunnelled at jet speed, a tower or a ridge is a crash, a street between towers
// is not, the grace period and the tolerance are fair, and a restart goes to the place's safe start, never to the crash.
#include <cmath>
#include <functional>

#include "Arcade/GTArcadeFreeFlyCollision.h"
#include "Arcade/GTArcadeFreeFlyMission.h"
#include "Arcade/GTArcadeLocations.h"
#include "Flight/GTAircraft.h"
#include "Flow/GTFlowController.h"
#include "GTTestHarness.h"

namespace
{
	using namespace GTArcade::FFCollision;

	class FFnHeights final : public IGTGroundQuery
	{
	public:
		explicit FFnHeights(std::function<double(double, double)> InFn) : Fn(std::move(InFn)) {}
		bool GetGroundHeightM(double E, double N, double& Out) const override { Out = Fn(E, N); return true; }
	private:
		std::function<double(double, double)> Fn;
	};

	// A ridge 20 m thick along the line east = 5000, 1500 m high, on flat ground at 700 m.
	double GTFFRidge(double E, double) { return std::fabs(E - 5000.0) <= 10.0 ? 1500.0 : 700.0; }

	// Towers 30 m square and 200 m tall at east 100..130 and 170..200 (a 40 m street between them), north -500..500; the ground is 0.
	double GTFFTowers(double E, double N)
	{
		if (N < -500.0 || N > 500.0) { return 0.0; }
		if ((E >= 100.0 && E <= 130.0) || (E >= 170.0 && E <= 200.0)) { return 200.0; }
		return 0.0;
	}
}

GT_TEST(arcade_freefly_copter_spawn_rejects_a_roof_and_a_blocked_departure_but_accepts_the_street)
{
	const FFnHeights Heights(GTFFTowers);
	const FHeightFieldObstacle World(&Heights);
	const FGTVec3 Street(150.0, 0.0, 35.0);
	GT_CHECK(CopterCorridorClear(World, Street, 0.0, 1.0, 300.0));
	GT_CHECK(!CopterCorridorClear(World, Street, 1.57079632679, 1.0, 300.0));
	GT_CHECK(!CopterCorridorClear(World, FGTVec3(115.0, 0.0, 35.0), 0.0, 1.0, 300.0));
	GT_CHECK(!CopterCorridorClear(World, FGTVec3(115.0, 0.0, 203.0), 0.0, 1.0, 300.0));
}

GT_TEST(arcade_freefly_collision_a_jet_at_3_km_s_cannot_tunnel_through_a_thin_ridge)
{
	const FFnHeights Heights(GTFFRidge);
	const FHeightFieldObstacle World(&Heights);
	const double Hull = GTGetAircraftSpec(EGTAircraftId::Nightjar).GetHullRadiusM();
	// Every frame length from 60 fps to 15 fps, every phase of the ridge inside the frame, 3 km/s at 900 m (the ridge's top is 1500 m).
	int Missed = 0, Tests = 0;
	for (double Fps : {60.0, 30.0, 15.0})
	{
		const double Len = 3000.0 / Fps;
		for (double X0 = 5000.0 - Len + 1.0; X0 < 5000.0 + 9.0; X0 += 3.7)
		{
			const FDecision D = Evaluate(World, FGTVec3(X0, 0.0, 900.0), FGTVec3(X0 + Len, 0.0, 900.0), Hull, 10.0, 3000.0, 1.0);
			++Tests;
			if (X0 < 5000.0 && X0 + Len > 5000.0 && !D.bCrash) { ++Missed; }
		}
	}
	GT_CHECK_MSG(Missed == 0 && Tests > 100, "missed %d of %d frames that spanned the ridge", Missed, Tests);
	// Above the ridge's top the same frames are clear.
	GT_CHECK(!Evaluate(World, FGTVec3(4900.0, 0.0, 1700.0), FGTVec3(5100.0, 0.0, 1700.0), Hull, 10.0, 3000.0, 1.0).bCrash);
	// The contact point is on the near face, not the far one, and it is a side contact.
	const FDecision Hit = Evaluate(World, FGTVec3(4950.0, 0.0, 900.0), FGTVec3(5050.0, 0.0, 900.0), Hull, 10.0, 3000.0, 1.0);
	GT_CHECK(Hit.bCrash && Hit.bWall);
	GT_CHECK_RANGE(Hit.Point.X, 4985.0, 4999.0);
}

GT_TEST(arcade_freefly_collision_a_quad_hits_a_tower_face_and_flies_the_street_between_towers)
{
	const FFnHeights Heights(GTFFTowers);
	const FHeightFieldObstacle World(&Heights);
	const double Hull = GTGetAircraftSpec(EGTAircraftId::Lantern).GetHullRadiusM();
	const double CrashSpeed = GTGetAircraftSpec(EGTAircraftId::Lantern).CrashMinSpeedMps;
	// 15 m/s at 100 m into the face of the first tower, frame by frame at 60 fps: a crash once the sphere reaches the face.
	bool bCrashed = false;
	double X = 0.0, CrashX = 0.0;
	for (int Frame = 0; Frame < 600 && !bCrashed; ++Frame)
	{
		const double Next = X + 15.0 / 60.0;
		const FDecision D = Evaluate(World, FGTVec3(X, 0.0, 100.0), FGTVec3(Next, 0.0, 100.0), Hull, 10.0 + Frame / 60.0, 15.0, CrashSpeed);
		if (D.bCrash) { bCrashed = true; CrashX = D.Point.X; GT_CHECK(D.bWall); }
		X = Next;
	}
	GT_CHECK(bCrashed);
	GT_CHECK_RANGE(CrashX, 85.0, 100.5);
	// Down the street (east 130..170, centre 150) at 100 m, 40 m between the faces: a quad with the hull of the LANTERN passes.
	bool bClear = true;
	for (double N = -400.0; N < 400.0; N += 0.25)
	{
		if (Evaluate(World, FGTVec3(150.0, N, 100.0), FGTVec3(150.0, N + 0.25, 100.0), Hull, 10.0, 15.0, CrashSpeed).bCrash) { bClear = false; }
	}
	GT_CHECK(bClear);
	// Over the roofs at 205 m the aircraft is clear; at 150 m (under the roof line) a crossing is a crash.
	GT_CHECK(!Evaluate(World, FGTVec3(90.0, 0.0, 210.0), FGTVec3(210.0, 0.0, 210.0), Hull, 10.0, 15.0, CrashSpeed).bCrash);
	GT_CHECK(Evaluate(World, FGTVec3(90.0, 0.0, 150.0), FGTVec3(210.0, 0.0, 150.0), Hull, 10.0, 15.0, CrashSpeed).bCrash);
}

GT_TEST(arcade_freefly_collision_terrain_below_is_a_crash_with_the_floor_sense_and_the_policy_is_fair)
{
	// Flat ground at 9.2 m; the aircraft's centre is at 10 m.
	const FFnHeights Flat([](double, double) { return 9.2; });
	const FHeightFieldObstacle World(&Flat);
	const FGTVec3 A(0.0, 0.0, 10.0), B(10.0, 0.0, 10.0);
	// With the tolerance a 2 m hull is swept as 0.5 m: the 0.8 m gap is clear; a 3 m hull (1.5 m swept) touches.
	GT_CHECK(!Evaluate(World, A, B, 2.0, 10.0, 30.0, 1.0).bCrash);
	GT_CHECK(Evaluate(World, A, B, 3.0, 10.0, 30.0, 1.0).bCrash);
	GT_CHECK_NEAR(EffectiveRadiusM(0.2), kMinRadiusM, 1.e-12);
	// A descent into the ground is a crash with a surface contact (not a wall).
	const FDecision Dive = Evaluate(World, FGTVec3(0.0, 0.0, 30.0), FGTVec3(40.0, 0.0, -10.0), 2.0, 10.0, 60.0, 1.0);
	GT_CHECK(Dive.bCrash && !Dive.bWall);
	// The grace period after the launch or a restart: nothing counts until it is over; a touch-down under the aircraft's own crash speed settles instead.
	GT_CHECK(!Evaluate(World, A, B, 3.0, kGraceSeconds - 0.01, 30.0, 1.0).bCrash);
	GT_CHECK(Evaluate(World, A, B, 3.0, kGraceSeconds + 0.01, 30.0, 1.0).bCrash);
	GT_CHECK(!Evaluate(World, A, B, 3.0, 10.0, 0.5, 1.0).bCrash);
}

GT_TEST(arcade_freefly_collision_restart_is_the_places_safe_start_never_the_crash_and_never_inside_the_ground)
{
	for (int I = 0; I < GTArcade::kLocationCount; ++I)
	{
		const GTArcade::FLocation& Place = GTArcade::Location(I);
		for (EGTAircraftId Id : {EGTAircraftId::Lantern, EGTAircraftId::Petrel, EGTAircraftId::Halcyon, EGTAircraftId::Nightjar})
		{
			const FGTAircraftSpec& Plane = GTGetAircraftSpec(Id);
			const FRestart R = SafeRestart(Place, Plane.IsFixedWing(), Plane.CruiseSpeedMps);
			const GTArcade::FLocation Start = GTArcade::PlaceFor(Place, GTArcade::StartClassOf(Plane.IsFixedWing(), Plane.CruiseSpeedMps));
			// The same point, heading and height the free flight's mission starts at (BuildFreeFlyMission), so a restart and a first launch are the same place.
			GTArcade::FLocation Probe = Place;
			FGTGreyboxMission M;
			GTArcade::BuildFreeFlyMission(Probe, Id, M);
			GT_CHECK_NEAR(R.LatDeg, Start.LatDeg, 1.e-12);
			GT_CHECK_NEAR(R.LonDeg, Start.LonDeg, 1.e-12);
			GT_CHECK_NEAR(R.HeadingDeg, Start.HeadingDeg, 1.e-12);
			GT_CHECK_NEAR(R.HeightM, M.Spec.StartAglM + Start.FloorM, 1.e-6);
			GT_CHECK_MSG(R.AboveGroundM >= GTArcade::kMinStartAglM, "%s %s: %.1f m above the ground", Place.Id, GTAircraftName(Id), R.AboveGroundM);
			if (Place.Kind == GTArcade::EPlaceKind::City && Plane.IsFixedWing() && Plane.CruiseSpeedMps >= GTArcade::kJetStartSpeedMps)
			{
				GT_CHECK_MSG(R.HeightM >= Place.TopM + GTArcade::kJetCityClearanceM - 1.e-6, "%s %s starts under the skyline", Place.Id, GTAircraftName(Id));
			}
			GT_CHECK(R.HeadingDeg >= 0.0 && R.HeadingDeg < 360.0);
		}
	}
}

namespace
{
	FGTFlowController GTFCFlying(bool* bOutOk)
	{
		FGTFlowController C;
		C.Config.bWallAnyButtonStarts = true;
		C.Config.bModeSelect = true;
		C.Config.IdleReturnSeconds = 300.0;
		C.SetFinishedAircraft({EGTAircraftId::Petrel, EGTAircraftId::Halcyon, EGTAircraftId::Lantern});
		C.Reset();
		FGTFlowInput Confirm; Confirm.bConfirm = true;
		FGTFlowInput Right; Right.MoveX = 1;
		C.Tick(1.0, FGTFlowInput(), FGTFlowHostStatus());
		C.Tick(1.0 / 60.0, Confirm, FGTFlowHostStatus());
		C.Tick(0.5, FGTFlowInput(), FGTFlowHostStatus());
		C.Tick(1.0 / 60.0, Right, FGTFlowHostStatus());
		C.Tick(1.0 / 60.0, Right, FGTFlowHostStatus());
		C.Tick(1.0 / 60.0, Confirm, FGTFlowHostStatus());
		C.Tick(0.5, FGTFlowInput(), FGTFlowHostStatus());
		C.Tick(1.0 / 60.0, Confirm, FGTFlowHostStatus());
		C.Tick(0.5, FGTFlowInput(), FGTFlowHostStatus());
		C.Tick(1.0 / 60.0, Confirm, FGTFlowHostStatus());
		FGTFlowHostStatus Ready; Ready.bMissionReady = true;
		C.Tick(C.Config.DropSeconds + 0.1, FGTFlowInput(), Ready);
		C.Tick(C.Config.LaunchPreflightSeconds + C.Config.LaunchCountSeconds + 0.1, FGTFlowInput(), Ready);
		if (bOutOk) { *bOutOk = C.GetState() == EGTFlowState::Fly && C.IsFreeFly(); }
		return C;
	}
}

GT_TEST(arcade_freefly_collision_a_crash_offers_restart_and_exit_and_scores_nothing)
{
	bool bOk = false;
	FGTFlowController C = GTFCFlying(&bOk);
	GT_CHECK(bOk);
	FGTFlowHostStatus Crashed; Crashed.bRunFinished = true; Crashed.Outcome = EGTRunOutcome::Crashed;
	FGTFlowSnapshot S;
	// The crash beat: nothing is offered yet; a confirm in it does nothing.
	FGTFlowInput Confirm; Confirm.bConfirm = true;
	FGTFlowEvents E = C.Tick(0.5, Confirm, Crashed);
	GT_CHECK(!E.bFreeFlyRestart && C.GetState() == EGTFlowState::Fly);
	C.FillSnapshot(S);
	GT_CHECK(!S.FreeFly.bCrashMenu);
	// After the beat the menu is up, and stays up (a flight that crashed is no longer ended by itself the way a stopped one is).
	C.Tick(C.Config.CrashBeatSeconds, FGTFlowInput(), Crashed);
	C.FillSnapshot(S);
	GT_CHECK(S.FreeFly.bCrashMenu && C.GetState() == EGTFlowState::Fly && C.IsFreeFly());
	// Inside its guard a press is ignored; after it, confirm is RESTART: the state stays Fly, the host is told, and the menu goes.
	E = C.Tick(0.1, Confirm, Crashed);
	GT_CHECK(!E.bFreeFlyRestart);
	C.Tick(C.Config.DebriefGuardSeconds, FGTFlowInput(), Crashed);
	E = C.Tick(0.05, Confirm, Crashed);
	GT_CHECK(E.bFreeFlyRestart && !E.bStateChanged && C.GetState() == EGTFlowState::Fly && !E.bBeginScan && !E.bSkipBoardRecord);
	C.FillSnapshot(S);
	GT_CHECK(!S.FreeFly.bCrashMenu);
	// The restarted run is running again (the host's status is not finished): no menu, nothing ends the flight.
	E = C.Tick(1.0, FGTFlowInput(), FGTFlowHostStatus());
	GT_CHECK(!E.bEndFreeFlight && C.GetState() == EGTFlowState::Fly);
	// Crash again, then EXIT (back): the mode cards, no longer a free flight, nothing recorded.
	C.Tick(C.Config.CrashBeatSeconds + C.Config.DebriefGuardSeconds + 0.1, FGTFlowInput(), Crashed);
	FGTFlowInput Back; Back.bBack = true;
	E = C.Tick(0.05, Back, Crashed);
	GT_CHECK(E.bEndFreeFlight && C.GetState() == EGTFlowState::Choose && !C.IsFreeFly() && !E.bFreeFlyRestart);
}
