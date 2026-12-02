// WS5 (gt-flow): tests for the plain-C++ parts of the Gate 1 greybox: the mission loader (and its small JSON reader), the chase
// camera and the flow state machine, plus an end-to-end run of the flight core on a mission loaded from Config/missions.json.
// Picked up by run_tests.sh (every GroundTruthTests/*.cpp is compiled). All of the code under test is header-only or in Radar/.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "Cameras/GTChaseCamera.h"
#include "Flight/GTFlightRun.h"
#include "Flight/GTRoutePilot.h"
#include "Flow/GTGreyboxFlow.h"
#include "GTTestHarness.h"
#include "Greybox/GTGreyboxMission.h"

namespace
{
	std::string GTGBProjectDir()
	{
		std::string Here = __FILE__;
		const size_t Slash = Here.find_last_of('/');
		return (Slash == std::string::npos ? std::string(".") : Here.substr(0, Slash)) + "/../..";
	}

	bool GTGBReadBytes(const std::string& Path, std::vector<uint8_t>& Out)
	{
		std::ifstream In(Path, std::ios::binary);
		if (!In) { return false; }
		Out.assign(std::istreambuf_iterator<char>(In), std::istreambuf_iterator<char>());
		return true;
	}

	bool GTGBReadText(const std::string& Path, std::string& Out)
	{
		std::vector<uint8_t> Bytes;
		if (!GTGBReadBytes(Path, Bytes)) { return false; }
		Out.assign(Bytes.begin(), Bytes.end());
		return true;
	}

	FGTReadProjectFile GTGBProjectReader()
	{
		const std::string Root = GTGBProjectDir();
		return [Root](const std::string& Relative, std::vector<uint8_t>& Out) { return GTGBReadBytes(Root + "/" + Relative, Out); };
	}

	/** One PETREL mission in the real missions.json shape, trimmed to what the loader reads (numbers copied from the generator's output). */
	const char* GTGBFixture()
	{
		return R"JSON({
 "schema": "groundtruth.missions/1",
 "missions": [
  {"mission_id": "synthetic_petrel", "aircraft_id": "PETREL", "name": "PETREL fixture", "synthetic": true,
   "label": "SYNTHETIC ILLUSTRATIVE fixture \u2014 not a real place",
   "origin": {"lat": -44.67, "lon": 167.93, "height_m": 0.0},
   "floor": {"dir": "Content/GroundTruthData/RadarFloor/synthetic/synthetic_petrel", "floor_raster": "synthetic_petrel_floor.fobhgt",
             "ground_raster": "synthetic_petrel_ground.fobhgt", "earth_radius_m": 6371000,
             "header_mesh_origin": {"lat": 45.0, "lon": 7.0, "height_m": 14.2},
             "anchor": {"lat": -44.67, "lon": 167.93, "height_m": 0.0, "placement": "rehosted"}},
   "radar": {"enu_m": [420.0, 720.1], "max_range_m": 2200},
   "start": {"enu_m": [-640.0, -288.0], "heading_deg": 96.3, "agl_m": 70.0},
   "goal": {"enu_m": [640.0, 270.0], "radius_m": 40.0},
   "route_enu_m": [[-640.0, -288.0], [-600.0, -292.4], [640.0, 270.0]],
   "par_seconds": 50.0, "run_limit_s": 150.0, "leaderboard_id": "gt-petrel-synthetic", "lock": {"seconds": 4.5, "decay_per_second": 1.0}},
  {"mission_id": "other", "aircraft_id": "LANTERN"}
 ]
})JSON";
	}
}

// ---------------------------------------------------------------------------------------------------------------------
// JSON reader
// ---------------------------------------------------------------------------------------------------------------------

GT_TEST(greybox_json_reads_the_subset_missions_json_uses_and_rejects_bad_input)
{
	FGTJsonValue V;
	std::string E;
	GT_CHECK(GTParseJson(R"({"a": [1, -2.5e2, true, false, null, "x\n\"\u00e9"], "b": {"c": 3}, "d": []})", V, E));
	GT_CHECK(V.IsObject());
	const FGTJsonValue* A = V.Find("a");
	GT_CHECK(A && A->IsArray() && A->Items.size() == 6);
	if (A && A->Items.size() == 6)
	{
		GT_CHECK_NEAR(A->Items[0].NumberValue, 1.0, 0.0);
		GT_CHECK_NEAR(A->Items[1].NumberValue, -250.0, 0.0);
		GT_CHECK(A->Items[2].BoolValue && !A->Items[3].BoolValue);
		GT_CHECK(A->Items[4].Type == FGTJsonValue::EType::Null);
		GT_CHECK(A->Items[5].StringValue == std::string("x\n\"\xC3\xA9"));
	}
	double N = 0.0;
	GT_CHECK(V.FindPath({"b", "c"}) && V.FindPath({"b", "c"})->IsNumber());
	GT_CHECK(V.Find("b")->GetNumber("c", N)); GT_CHECK_NEAR(N, 3.0, 0.0);
	GT_CHECK(!V.Find("b")->GetNumber("missing", N));
	GT_CHECK(V.FindPath({"b", "nope", "c"}) == nullptr);
	for (const char* Bad : {"", "{", "[1,]", "{\"a\":}", "{\"a\" 1}", "[1 2]", "tru", "nul", "01x", "{\"a\":1} extra", "\"abc", "[\"\\q\"]", "{1:2}", "inf", "-", "[1e999]"})
	{
		FGTJsonValue X;
		std::string Error;
		GT_CHECK_MSG(!GTParseJson(Bad, X, Error) && !Error.empty(), "accepted bad JSON: %s", Bad);
	}
	// Depth limit: 100 nested arrays are refused rather than overflowing the stack.
	GT_CHECK(!GTParseJson(std::string(100, '[') + std::string(100, ']'), V, E));
}

// ---------------------------------------------------------------------------------------------------------------------
// Mission loader
// ---------------------------------------------------------------------------------------------------------------------

GT_TEST(greybox_mission_loader_builds_the_spec_frames_and_rasters_from_missions_json)
{
	FGTGreyboxMission M;
	std::string Error;
	GT_CHECK_MSG(GTLoadGreyboxMission(GTGBFixture(), GTGBProjectReader(), "petrel", "", M, Error), "%s", Error.c_str());
	GT_CHECK(M.MissionId == "synthetic_petrel");
	GT_CHECK(M.Spec.Aircraft == EGTAircraftId::Petrel);
	GT_CHECK(M.bSynthetic);
	GT_CHECK(M.Label.find("SYNTHETIC ILLUSTRATIVE") == 0);
	GT_CHECK(M.LeaderboardId == "gt-petrel-synthetic");
	GT_CHECK_NEAR(M.Spec.StartEastM, -640.0, 0.0);
	GT_CHECK_NEAR(M.Spec.StartNorthM, -288.0, 0.0);
	GT_CHECK_NEAR(M.Spec.StartHeadingRadians, GT::DegToRad(96.3), 1e-12);
	GT_CHECK_NEAR(M.Spec.StartAglM, 70.0, 0.0);
	GT_CHECK_NEAR(M.Spec.GoalRadiusM, 40.0, 0.0);
	GT_CHECK_NEAR(M.Spec.ParSeconds, 50.0, 0.0);
	GT_CHECK_NEAR(M.Spec.RunLimitSeconds, 150.0, 0.0);
	GT_CHECK_NEAR(M.Spec.Lock.LockSeconds, 4.5, 0.0);        // optional per-mission lock tuning
	GT_CHECK_NEAR(M.Spec.Lock.DecayPerSecond, 1.0, 0.0);
	GT_CHECK_EQ(M.Spec.Route.size(), 3);
	GT_CHECK(M.bHasRadar);
	GT_CHECK_NEAR(M.RadarEastM, 420.0, 0.0);
	GT_CHECK_NEAR(M.RadarMaxRangeM, 2200.0, 0.0);
	// Rehosting: the rasters are at 45 N 7 E (data frame), the world anchor is the Milford placeholder; the height offset is
	// anchor minus header (0.0 - 14.2).
	GT_CHECK_NEAR(M.DataFrame.GetLatDeg(), 45.0, 0.0);
	GT_CHECK_NEAR(M.WorldFrame.GetLatDeg(), -44.67, 0.0);
	GT_CHECK_NEAR(M.WorldFrame.GetLonDeg(), 167.93, 0.0);
	GT_CHECK_NEAR(M.WorldHeightOffsetM, -14.2, 1e-12);
	GT_CHECK(M.bHasMapOrigin);
	GT_CHECK_NEAR(M.MapOriginLatDeg, -44.67, 0.0);
	GT_CHECK(M.Ground.IsValid() && M.Floor.IsValid());
	double G = 0.0, F = 0.0;
	GT_CHECK(M.Ground.Sample(M.Spec.StartEastM, M.Spec.StartNorthM, G));
	GT_CHECK(M.Floor.Sample(M.Spec.StartEastM, M.Spec.StartNorthM, F));
	GT_CHECK_NEAR(G, 12.67, 0.5);   // the generator's start ground_abs_m
	GT_CHECK(F >= G - 1e-3);

	// Selection by mission id, and the errors.
	FGTGreyboxMission X;
	GT_CHECK(GTLoadGreyboxMission(GTGBFixture(), GTGBProjectReader(), "LANTERN", "synthetic_petrel", X, Error) && X.Spec.Aircraft == EGTAircraftId::Petrel);
	GT_CHECK(!GTLoadGreyboxMission(GTGBFixture(), GTGBProjectReader(), "HALCYON", "", X, Error) && Error.find("HALCYON") != std::string::npos);
	GT_CHECK(!GTLoadGreyboxMission(GTGBFixture(), GTGBProjectReader(), "PETREL", "nope", X, Error) && Error.find("nope") != std::string::npos);
	GT_CHECK(!GTLoadGreyboxMission(GTGBFixture(), GTGBProjectReader(), "LANTERN", "", X, Error));   // the stub LANTERN has no floor section
	GT_CHECK(!GTLoadGreyboxMission("{\"schema\": \"other/9\", \"missions\": []}", GTGBProjectReader(), "PETREL", "", X, Error) && Error.find("schema") != std::string::npos);
	GT_CHECK(!GTLoadGreyboxMission("not json", GTGBProjectReader(), "PETREL", "", X, Error));
	const FGTReadProjectFile Missing = [](const std::string&, std::vector<uint8_t>&) { return false; };
	GT_CHECK(!GTLoadGreyboxMission(GTGBFixture(), Missing, "PETREL", "", X, Error) && Error.find("could not read") != std::string::npos);
	// A floor.dir that climbs out of the project, or is absolute, is refused before any file is read.
	std::string Evil = GTGBFixture();
	Evil.replace(Evil.find("Content/GroundTruthData"), 7, "../../..");
	bool bReadCalled = false;
	const FGTReadProjectFile Spy = [&bReadCalled](const std::string&, std::vector<uint8_t>&) { bReadCalled = true; return false; };
	GT_CHECK(!GTLoadGreyboxMission(Evil, Spy, "PETREL", "", X, Error) && !bReadCalled);
}

GT_TEST(greybox_loads_every_mission_in_config_missions_json_and_flies_it_with_the_scripted_pilot)
{
	std::string Text;
	if (!GTGBReadText(GTGBProjectDir() + "/Config/missions.json", Text))
	{
		GT_CHECK_MSG(false, "Config/missions.json is missing (run Scripts/world_gen_missions.py --write)");
		return;
	}
	struct FCase { const char* Aircraft; double PreferredAglM; double MaxSeconds; };
	for (const FCase& C : {FCase{"LANTERN", 15.0, 150.0}, FCase{"PETREL", 30.0, 150.0}, FCase{"HALCYON", 0.0, 150.0}})
	{
		FGTGreyboxMission M;
		std::string Error;
		const bool bLoaded = GTLoadGreyboxMission(Text, GTGBProjectReader(), C.Aircraft, "", M, Error);
		GT_CHECK_MSG(bLoaded, "%s: %s", C.Aircraft, Error.c_str());
		if (!bLoaded) { continue; }
		GT_CHECK(M.Label.find("ILLUSTRATIVE") != std::string::npos);   // synthetic and real missions both say so
		GT_CHECK(M.Spec.Aircraft == EGTAircraftId::Lantern || M.Spec.Aircraft == EGTAircraftId::Petrel || M.Spec.Aircraft == EGTAircraftId::Halcyon);
		FGTGridGroundQuery Ground(&M.Ground);
		FGTGridFloorQuery Floor(&M.Floor);
		FGTMissionSpec Spec = M.Spec;
		FGTFlightRun Run;
		Run.Start(Spec, &Ground, &Floor, 1, false);
		FGTRoutePilotConfig PilotConfig;
		PilotConfig.PreferredAglM = C.PreferredAglM;
		FGTRoutePilot Pilot(Spec.Route, PilotConfig);
		while (Run.IsRunning()) { Run.StepTick(Pilot.GetInput(Run)); }
		const FGTRunSummary S = Run.GetSummary();
		double RouteLengthM = 0.0;
		for (size_t I = 1; I < Spec.Route.size(); ++I) { RouteLengthM += std::hypot(Spec.Route[I].EastM - Spec.Route[I - 1].EastM, Spec.Route[I].NorthM - Spec.Route[I - 1].NorthM); }
		GT_INFO("%s on %s: %s in %.1f s (par %.0f s), exposed %.2f s, hidden %.1f s, contacts %d, flew %.0f m of a %.0f m route (start AGL %.0f m)", C.Aircraft, M.MissionId.c_str(),
			GTOutcomeText(S.Outcome), S.FlightSeconds, S.ParSeconds, S.ExposureSeconds, S.HiddenSeconds, S.Contacts, S.DistanceFlownM, RouteLengthM, Spec.StartAglM > 0.0 ? Spec.StartAglM : GTGetAircraftSpec(Spec.Aircraft).StartAglM);
		// What is asserted: the loaded data drives the core without a fault, no ground contact, and the radar margin was live (the
		// run spent time both exposed and hidden or at least exposed, so floor and ground were read on the right frame). Whether
		// the scripted follower COMPLETES each mission is reported above, not asserted: the missions' radar placement, start height
		// and exposure windows are WS2/WS4 tuning (the baked synthetic floors lock this centreline follower, see GREYBOX.md).
		GT_CHECK(S.Outcome != EGTRunOutcome::Faulted);
		GT_CHECK(S.Contacts == 0);
		GT_CHECK(S.HiddenSeconds + S.ExposureSeconds > 1.0);
	}
}

// ---------------------------------------------------------------------------------------------------------------------
// Chase camera
// ---------------------------------------------------------------------------------------------------------------------

GT_TEST(chase_camera_sits_behind_and_above_follows_turns_with_lag_and_widens_with_speed)
{
	FGTChaseCamera Camera;
	const FGTChaseCameraSettings S = GTChaseCameraSettingsFor(EGTAircraftId::Petrel);
	const FGTVec3 Position(0.0, 0.0, 100.0);
	Camera.Reset(S, Position, FGTVec3(1.0, 0.0, 0.0));
	const FGTVec3 East(1.0, 0.0, 0.0);
	FGTChaseCameraPose Pose = Camera.Update(1.0 / 60.0, Position, East * 25.0, East, FGTVec3::Up(), false, 0.0);
	GT_CHECK_NEAR(Pose.PositionM.X, -Camera.GetLastDistanceM(), 0.05);   // behind (west of) an aircraft flying east (the distance follows the speed since 2026-11-10)
	GT_CHECK_RANGE(Camera.GetLastDistanceM(), S.DistanceM - S.DistanceSpeedExtraM - 1e-9, S.DistanceM + S.DistanceSpeedExtraM + 1e-9);
	GT_CHECK_NEAR(Pose.PositionM.Y, 0.0, 0.05);
	GT_CHECK(Pose.PositionM.Z > Position.Z + S.HeightM * 0.9 && Pose.PositionM.Z < Position.Z + S.HeightM * 1.1);
	GT_CHECK(Pose.ForwardDir.X > 0.95);                     // looking east, slightly down at the aircraft
	GT_CHECK(Pose.ForwardDir.Z < 0.0);
	GT_CHECK(Pose.ForwardDir.IsNormalized() && Pose.UpDir.IsNormalized());
	const double FovAtStart = Pose.FovDegrees;
	for (int I = 0; I < 240; ++I) { Pose = Camera.Update(1.0 / 60.0, Position, East * 38.0, East, FGTVec3::Up(), false, 0.0); }
	GT_CHECK_MSG(Pose.FovDegrees > FovAtStart + 5.0 && Pose.FovDegrees <= S.BaseFovDegrees + S.SpeedExtraFovDegrees + 1e-9, "fov %.2f -> %.2f", FovAtStart, Pose.FovDegrees);

	// The aircraft turns to head north: the camera direction lags (not north after 0.1 s) and arrives (north after 3 s).
	const FGTVec3 North(0.0, 1.0, 0.0);
	for (int I = 0; I < 6; ++I) { Pose = Camera.Update(1.0 / 60.0, Position, North * 25.0, North, FGTVec3::Up(), false, 0.0); }
	GT_CHECK_RANGE(Camera.GetDirection().Y, 0.05, 0.6);
	for (int I = 0; I < 180; ++I) { Pose = Camera.Update(1.0 / 60.0, Position, North * 25.0, North, FGTVec3::Up(), false, 0.0); }
	GT_CHECK(Camera.GetDirection().Y > 0.999);
	GT_CHECK_NEAR(Pose.PositionM.Y, -Camera.GetLastDistanceM(), 0.1);

	// Ground clearance: a ridge above the camera's height lifts the camera clear of it.
	Pose = Camera.Update(1.0 / 60.0, Position, North * 25.0, North, FGTVec3::Up(), true, 110.0);
	GT_CHECK(Pose.PositionM.Z >= 110.0 + S.MinGroundClearanceM - 1e-9);

	// Stationary target (a hovering multirotor) uses the nose; a full reversal and zero deltas never produce NaN.
	FGTChaseCamera Hover;
	Hover.Reset(GTChaseCameraSettingsFor(EGTAircraftId::Lantern), Position, East);
	const FGTVec3 West(-1.0, 0.0, 0.0);
	for (int I = 0; I < 240; ++I) { Pose = Hover.Update(1.0 / 60.0, Position, FGTVec3(), West, FGTVec3::Up(), false, 0.0); }
	GT_CHECK(Hover.GetDirection().X < -0.999);
	GT_CHECK(!Pose.PositionM.ContainsNaN() && !Pose.ForwardDir.ContainsNaN() && !Pose.UpDir.ContainsNaN());
	Pose = Hover.Update(0.0, Position, East * 10.0, East, FGTVec3::Up(), false, 0.0);
	GT_CHECK(!Pose.PositionM.ContainsNaN());
	FGTChaseCamera Flip;
	Flip.Reset(S, Position, East);
	for (int I = 0; I < 5; ++I) { Pose = Flip.Update(0.5, Position, West * 20.0, West, FGTVec3::Up(), false, 0.0); GT_CHECK(!Pose.PositionM.ContainsNaN() && Flip.GetDirection().Size() > 0.99); }
	GT_CHECK(Flip.GetDirection().X < -0.9);
}

GT_TEST(chase_camera_keeps_the_aircraft_clear_of_the_bottom_hud_panels)
{
	// The radar margin panel starts about 120 px under the centre of a 1080 p frame. The aircraft must sit at the centre (within a degree) of the view
	// for every aircraft and at every speed, not 8 to 9 degrees below it as before.
	for (EGTAircraftId Id : {EGTAircraftId::Lantern, EGTAircraftId::Petrel, EGTAircraftId::Halcyon, EGTAircraftId::Moth})
	{
		const FGTChaseCameraSettings S = GTChaseCameraSettingsFor(Id);
		for (double Speed : {0.0, 12.0, 30.0})
		{
			FGTChaseCamera Camera;
			const FGTVec3 Position(0.0, 0.0, 100.0);
			const FGTVec3 East(1.0, 0.0, 0.0);
			Camera.Reset(S, Position, East);
			FGTChaseCameraPose Pose;
			for (int I = 0; I < 300; ++I) { Pose = Camera.Update(1.0 / 60.0, Position, East * Speed, East, FGTVec3::Up(), false, 0.0); }
			const FGTVec3 ToAircraft = (Position - Pose.PositionM).GetSafeNormal();
			const double AxisElevation = std::asin(Pose.ForwardDir.Z), AircraftElevation = std::asin(ToAircraft.Z);
			const double BelowCentreDeg = (AxisElevation - AircraftElevation) * 180.0 / GT::Pi;
			GT_CHECK_MSG(std::fabs(BelowCentreDeg - S.AircraftBelowCentreDegrees) < 0.2, "aircraft %d speed %.0f: %.2f deg below the centre", static_cast<int>(Id), Speed, BelowCentreDeg);
			GT_CHECK(Pose.ForwardDir.IsNormalized() && !Pose.ForwardDir.ContainsNaN() && Pose.ForwardDir.X > 0.9);
		}
	}
}

GT_TEST(chase_camera_is_deterministic_and_has_a_setting_for_every_aircraft)
{
	for (EGTAircraftId Id : {EGTAircraftId::Lantern, EGTAircraftId::Petrel, EGTAircraftId::Halcyon, EGTAircraftId::Moth})
	{
		const FGTChaseCameraSettings S = GTChaseCameraSettingsFor(Id);
		GT_CHECK(S.DistanceM > 1.0 && S.HeightM > 0.0 && S.LookAheadM > 0.0 && S.BaseFovDegrees > 40.0 && S.BaseFovDegrees + S.SpeedExtraFovDegrees < 120.0);
		FGTChaseCamera A, B;
		A.Reset(S, FGTVec3(), FGTVec3(0.0, 1.0, 0.0));
		B.Reset(S, FGTVec3(), FGTVec3(0.0, 1.0, 0.0));
		FGTChaseCameraPose PA, PB;
		for (int I = 0; I < 300; ++I)
		{
			const double T = I / 60.0;
			const FGTVec3 Position(std::sin(T) * 50.0, T * 20.0, 100.0 + std::sin(T * 0.7) * 10.0);
			const FGTVec3 Velocity(std::cos(T) * 50.0, 20.0, 5.0);
			PA = A.Update(1.0 / 60.0, Position, Velocity, Velocity, FGTVec3::Up(), true, 50.0);
			PB = B.Update(1.0 / 60.0, Position, Velocity, Velocity, FGTVec3::Up(), true, 50.0);
		}
		GT_CHECK(PA.PositionM.X == PB.PositionM.X && PA.PositionM.Y == PB.PositionM.Y && PA.PositionM.Z == PB.PositionM.Z && PA.FovDegrees == PB.FovDegrees);
	}
}

GT_TEST(lantern_chase_camera_tracks_nose_during_strafe_and_reverse)
{
	// [Gemini GEM-32] Multirotors (Lantern/Moth) track nose heading rather than velocity direction so strafing/reversing never spins the camera 90/180 deg.
	const FGTVec3 North(0.0, 1.0, 0.0);
	const FGTVec3 East(1.0, 0.0, 0.0);
	const FGTVec3 South(0.0, -1.0, 0.0);
	for (EGTAircraftId Id : {EGTAircraftId::Lantern, EGTAircraftId::Moth})
	{
		const FGTChaseCameraSettings S = GTChaseCameraSettingsFor(Id);
		GT_CHECK(S.bTrackHeadingOnly);
		FGTChaseCamera Cam;
		Cam.Reset(S, FGTVec3(0.0, 0.0, 40.0), North);
		FGTChaseCameraPose Pose;
		for (int I = 0; I < 120; ++I) { Pose = Cam.Update(1.0 / 60.0, FGTVec3(I * 0.2, 0.0, 40.0), East * 20.0, North, FGTVec3::Up(), false, 0.0); }
		GT_CHECK_MSG(Cam.GetDirection().Y > 0.999 && std::fabs(Cam.GetDirection().X) < 1e-4, "strafe spun camera dir (%.3f, %.3f)", Cam.GetDirection().X, Cam.GetDirection().Y);
		for (int I = 0; I < 120; ++I) { Pose = Cam.Update(1.0 / 60.0, FGTVec3(0.0, -I * 0.2, 40.0), South * 20.0, North, FGTVec3::Up(), false, 0.0); }
		GT_CHECK_MSG(Cam.GetDirection().Y > 0.999 && Pose.ForwardDir.Y > 0.85, "reverse spun camera dir (%.3f, %.3f)", Cam.GetDirection().X, Cam.GetDirection().Y);
	}
}

GT_TEST(first_person_camera_tracks_wing_attitude_and_level_multirotor_gimbal)
{
	const FGTVec3 North(0.0, 1.0, 0.0);
	const FGTVec3 East(1.0, 0.0, 0.0);
	const FGTVec3 Up(0.0, 0.0, 1.0);
	// 1. Fixed-wing: follows true pitch/roll attitude cleanly, supports free-look right/up and springs back to centre.
	FGTChaseCamera Wing;
	Wing.Reset(GTChaseCameraSettingsFor(EGTAircraftId::Halcyon), FGTVec3(0.0, 0.0, 200.0), North);
	const FGTVec3 PitchedFwd = FGTVec3(0.0, std::cos(0.3), std::sin(0.3));
	const FGTVec3 RolledUp = FGTVec3(0.4, -0.2, 0.9).GetSafeNormal();
	const FGTChaseCameraPose Straight = Wing.UpdateFirstPerson(1.0 / 60.0, FGTVec3(0.0, 0.0, 200.0), PitchedFwd * 180.0, PitchedFwd, RolledUp, 0.0, true, false, 0.0, 0.0, 0.0);
	GT_CHECK(Straight.ForwardDir.Dot(PitchedFwd) > 0.999 && Straight.UpDir.Dot(RolledUp) > 0.9);
	GT_CHECK(Straight.PositionM.Y > 0.10 && Straight.PositionM.Z > 200.20);
	FGTChaseCameraPose LookRight;
	for (int I = 0; I < 90; ++I)
	{
		LookRight = Wing.UpdateFirstPerson(1.0 / 60.0, FGTVec3(0.0, 0.0, 200.0), North * 180.0, North, Up, 0.0, true, false, 0.0, 1.0, 0.0);
	}
	GT_CHECK_MSG(LookRight.ForwardDir.X > 0.95 && std::fabs(LookRight.ForwardDir.Y) < 0.25, "fixed-wing FPV look right failed (%.3f, %.3f)", LookRight.ForwardDir.X, LookRight.ForwardDir.Y);
	FGTChaseCameraPose Returned;
	for (int I = 0; I < 240; ++I)
	{
		Returned = Wing.UpdateFirstPerson(1.0 / 60.0, FGTVec3(0.0, 0.0, 200.0), North * 180.0, North, Up, 0.0, true, false, 0.0, 0.0, 0.0);
	}
	GT_CHECK(Returned.ForwardDir.Y > 0.999 && std::fabs(Returned.ForwardDir.X) < 1e-3);

	// 2. Multirotor: level horizon gimbal ignores body tilt, tracks nose heading during strafe, and clamps above ground.
	FGTChaseCamera Quad;
	Quad.Reset(GTChaseCameraSettingsFor(EGTAircraftId::Lantern), FGTVec3(0.0, 0.0, 40.0), North);
	const FGTVec3 TiltedFwd = FGTVec3(0.0, 0.9, -0.43).GetSafeNormal();
	const FGTVec3 TiltedUp = FGTVec3(0.45, 0.35, 0.82).GetSafeNormal();
	const FGTChaseCameraPose Gimbal = Quad.UpdateFirstPerson(1.0 / 60.0, FGTVec3(0.0, 0.0, 40.0), East * 25.0, TiltedFwd, TiltedUp, 0.0, false, false, 0.0, 0.0, 0.0);
	GT_CHECK(Gimbal.UpDir.Z > 0.999 && std::fabs(Gimbal.UpDir.X) < 1e-5);
	GT_CHECK(Gimbal.ForwardDir.Y > 0.999 && std::fabs(Gimbal.ForwardDir.X) < 1e-4);
	const FGTChaseCameraPose Clamped = Quad.UpdateFirstPerson(1.0 / 60.0, FGTVec3(0.0, 0.0, 10.0), North * 10.0, North, Up, 0.0, false, true, 12.0, 0.0, 0.0);
	GT_CHECK_NEAR(Clamped.PositionM.Z, 12.5, 1e-6);
}

// ---------------------------------------------------------------------------------------------------------------------
// Flow
// ---------------------------------------------------------------------------------------------------------------------

GT_TEST(greybox_flow_ready_flying_ended_and_restart)
{
	FGTGreyboxFlow Flow;
	FGTGreyboxFlowConfig Config;
	Flow.Reset(Config);
	GT_CHECK(Flow.GetPhase() == EGTGreyboxPhase::Ready);
	// Ready waits for ever without a confirm.
	for (int I = 0; I < 1000; ++I) { GT_CHECK(Flow.Tick(0.1, false, false) == EGTGreyboxEvent::None); }
	GT_CHECK(Flow.GetPhase() == EGTGreyboxPhase::Ready);
	GT_CHECK(Flow.Tick(0.016, true, false) == EGTGreyboxEvent::StartRun);
	GT_CHECK(Flow.GetPhase() == EGTGreyboxPhase::Flying);
	// Confirm while flying does nothing; the run ending moves to Ended.
	GT_CHECK(Flow.Tick(0.016, true, false) == EGTGreyboxEvent::None && Flow.GetPhase() == EGTGreyboxPhase::Flying);
	GT_CHECK(Flow.Tick(0.016, false, true) == EGTGreyboxEvent::None && Flow.GetPhase() == EGTGreyboxPhase::Ended);
	// Lockout: a confirm right after the end is ignored; after the lockout it restarts.
	GT_CHECK(Flow.Tick(0.5, true, true) == EGTGreyboxEvent::None && Flow.GetPhase() == EGTGreyboxPhase::Ended);
	GT_CHECK(Flow.Tick(0.5, true, true) == EGTGreyboxEvent::None);
	GT_CHECK(Flow.Tick(0.6, true, true) == EGTGreyboxEvent::StartRun && Flow.GetPhase() == EGTGreyboxPhase::Flying);
	// A new mission resets to Ready.
	Flow.Reset();
	GT_CHECK(Flow.GetPhase() == EGTGreyboxPhase::Ready);
}

GT_TEST(greybox_flow_timeouts_return_an_unattended_build_to_flying)
{
	FGTGreyboxFlow Flow;
	FGTGreyboxFlowConfig Config;
	Config.ReadyTimeoutSeconds = 5.0;
	Config.EndedTimeoutSeconds = 20.0;
	Flow.Reset(Config);
	double T = 0.0;
	EGTGreyboxEvent E = EGTGreyboxEvent::None;
	while (E == EGTGreyboxEvent::None && T < 10.0) { E = Flow.Tick(0.1, false, false); T += 0.1; }
	GT_CHECK_NEAR(T, 5.0, 0.15);
	GT_CHECK(E == EGTGreyboxEvent::StartRun);
	Flow.Tick(0.1, false, true);
	GT_CHECK(Flow.GetPhase() == EGTGreyboxPhase::Ended);
	GT_CHECK_NEAR(Flow.GetEndedSecondsRemaining(), 20.0, 0.01);
	T = 0.0;
	E = EGTGreyboxEvent::None;
	while (E == EGTGreyboxEvent::None && T < 40.0) { E = Flow.Tick(0.1, false, true); T += 0.1; }
	GT_CHECK_NEAR(T, 20.0, 0.15);
	GT_CHECK(E == EGTGreyboxEvent::StartRun && Flow.GetPhase() == EGTGreyboxPhase::Flying);
	// Negative or zero deltas never advance time backwards.
	FGTGreyboxFlow Calm;
	Calm.Reset();
	GT_CHECK(Calm.Tick(-5.0, false, false) == EGTGreyboxEvent::None && Calm.GetPhaseSeconds() == 0.0);
}

// ---------------------------------------------------------------------------------------------------------------------
// Mission listing and real-mission pickup
// ---------------------------------------------------------------------------------------------------------------------

GT_TEST(greybox_mission_listing_prefers_a_real_mission_when_missions_json_gains_one)
{
	const char* Doc = R"JSON({"schema": "groundtruth.missions/1", "missions": [
	  {"mission_id": "synthetic_petrel", "aircraft_id": "PETREL", "name": "PETREL synthetic", "synthetic": true, "terrain_type": "fjord", "route_length_m": 1503.5, "par_seconds": 50, "relay": {"enu_m": [1, 2]}},
	  {"mission_id": "synthetic_lantern", "aircraft_id": "LANTERN", "synthetic": true},
	  {"mission_id": "real_petrel_milford", "aircraft_id": "PETREL", "name": "PETREL Milford Sound", "synthetic": false, "status": "ready", "terrain_type": "fjord coast", "route_length_m": 1250.0, "par_seconds": 48}]})JSON";
	std::vector<FGTMissionListing> L;
	std::string Error;
	GT_CHECK_MSG(GTListGreyboxMissions(Doc, L, Error), "%s", Error.c_str());
	GT_CHECK_EQ(L.size(), 3);
	GT_CHECK(L[0].bHasRelay && !L[2].bHasRelay && L[2].Status == "ready" && !L[2].bSynthetic && L[0].TerrainText == "fjord");
	GT_CHECK(GTChooseMissionIdForAircraft(L, "petrel", true) == "real_petrel_milford");      // the real mission wins
	GT_CHECK(GTChooseMissionIdForAircraft(L, "PETREL", false) == "synthetic_petrel");        // unless synthetic is asked for
	GT_CHECK(GTChooseMissionIdForAircraft(L, "LANTERN", true) == "synthetic_lantern");       // no real one: the synthetic
	GT_CHECK(GTChooseMissionIdForAircraft(L, "HALCYON", true).empty());
	GT_CHECK(!GTListGreyboxMissions("{\"schema\": \"x\"}", L, Error));
	// The real file: relay, terrain text and route length are read, and the list agrees with the loader.
	std::string Text;
	if (GTGBReadText(GTGBProjectDir() + "/Config/missions.json", Text))
	{
		GT_CHECK(GTListGreyboxMissions(Text, L, Error));
		GT_CHECK(L.size() >= 3);
		FGTGreyboxMission M;
		GT_CHECK_MSG(GTLoadGreyboxMission(Text, GTGBProjectReader(), "PETREL", "", M, Error), "%s", Error.c_str());
		GT_CHECK(M.MissionId == GTChooseMissionIdForAircraft(L, "PETREL", true));
		GT_CHECK(M.bHasRelay && M.RelayPrewarmDistanceM > 0.0 && M.RouteLengthM > 500.0 && !M.TerrainText.empty());
		GT_INFO("PETREL resolves to %s (synthetic %d), relay at (%.0f, %.0f), route %.0f m, %zu missions listed", M.MissionId.c_str(), M.bSynthetic ? 1 : 0, M.RelayEastM, M.RelayNorthM, M.RouteLengthM, L.size());
	}
}

GT_TEST(greybox_visitor_mission_name_never_shows_the_developer_label)
{
	GT_CHECK(GTVisitorMissionName("", "fjord head with open bends (Cesium World Terrain)") == "Fjord head");
	GT_CHECK(GTVisitorMissionName("", "tight desert canyon, walls about 100 m") == "Tight desert canyon");
	GT_CHECK(GTVisitorMissionName("", "fjord coast with open bends") == "Fjord coast");
	GT_CHECK(GTVisitorMissionName("Milford Sound head", "ignored (x)") == "Milford Sound head");   // an authored display_name is used as is
	GT_CHECK(GTVisitorMissionName("", "") == "Mission");
	std::string Text;
	std::ifstream In(GTGBProjectDir() + "/Config/missions.json", std::ios::binary);
	if (In)
	{
		Text.assign(std::istreambuf_iterator<char>(In), std::istreambuf_iterator<char>());
		FGTGreyboxMission M;
		std::string Error;
		GT_CHECK_MSG(GTLoadGreyboxMission(Text, GTGBProjectReader(), "PETREL", "", M, Error), "%s", Error.c_str());
		GT_INFO("%s: visitor name \"%s\" (developer label: \"%s\")", M.MissionId.c_str(), M.DisplayName.c_str(), M.Name.c_str());
		GT_CHECK(!M.DisplayName.empty() && M.DisplayName.find('(') == std::string::npos && M.DisplayName.find("PETREL") == std::string::npos && M.DisplayName.find("revision") == std::string::npos);
	}
}
