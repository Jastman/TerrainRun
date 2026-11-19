// WS5 (gt-flow): the corridor model (Flight/GTCorridor.h), the wall-proximity cues, the "close and hidden" score term, the wall contact response in
// the run core, and the soft wall assist (Flight/GTWallAssist.h), against synthetic corridors. Plain C++.
#include <algorithm>
#include <cmath>
#include <deque>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "Flight/GTFlightRun.h"
#include "Flight/GTRoutePilot.h"
#include "Flight/GTWallAssist.h"
#include "GTTestHarness.h"
#include "Greybox/GTGreyboxMission.h"
#include "Scoring/GTRandom.h"

namespace
{
	/** A straight corridor along east, W wide (symmetric), walls WallM high, ground 0, length LengthM. */
	FGTCorridor GTWCStraight(double WidthM, double LengthM = 2000.0, double WallM = 80.0, double LeftWidthM = -1.0)
	{
		FGTCorridor C;
		std::vector<FGTRoutePoint> Line;
		std::vector<FGTCorridorStation> Stations;
		for (double S = 0.0; S <= LengthM + 1e-9; S += 50.0) { Line.push_back({S, 0.0}); }
		for (double S = 0.0; S <= LengthM + 1e-9; S += 100.0)
		{
			FGTCorridorStation St;
			St.SM = S; St.GroundM = 0.0;
			St.HalfRightM = 0.5 * WidthM; St.HalfLeftM = LeftWidthM > 0.0 ? 0.5 * LeftWidthM : 0.5 * WidthM;
			St.WallLeftM = WallM; St.WallRightM = WallM; St.RadiusM = 0.0;
			Stations.push_back(St);
		}
		std::string Error;
		const bool bOk = C.Build(Line, Stations, Error);
		if (!bOk) { std::printf("corridor build failed: %s\n", Error.c_str()); }
		return C;
	}

	/** The corridor as ground for the flight core: 0 inside, WallM outside (the run's ground-contact check must stay quiet). */
	struct FFlat final : IGTGroundQuery
	{
		bool GetGroundHeightM(double, double, double& O) const override { O = 0.0; return true; }
	};

	FGTMissionSpec GTWCMission(EGTAircraftId Aircraft, double LengthM, double StartAgl, double GoalRadius = 30.0)
	{
		FGTMissionSpec M;
		M.MissionId = "wall_corridor";
		M.Aircraft = Aircraft;
		M.StartHeadingRadians = GT::HalfPi;
		M.StartAglM = StartAgl;
		M.GoalEastM = LengthM; M.GoalRadiusM = GoalRadius;
		for (double X = 0.0; X <= LengthM + 200.0; X += 25.0) { M.Route.push_back({X, 0.0}); }
		M.RunLimitSeconds = 400.0;
		M.bTerrainAssist = false;
		return M;
	}
}

GT_TEST(corridor_block_loader_tolerates_absence_and_rejects_bad_blocks)
{
	const FGTEnuFrame Frame(45.0, 7.0, 0.0);
	auto Load = [&](const char* MissionJson, FGTCorridor& C, std::string& Error)
	{
		FGTJsonValue Doc;
		std::string E;
		GT_CHECK_MSG(GTParseJson(MissionJson, Doc, E), "%s", E.c_str());
		return GTLoadCorridorBlock(Doc, Frame, C, Error);
	};
	FGTCorridor C;
	std::string Error;
	GT_CHECK(Load(R"({"mission_id": "no corridor"})", C, Error) == EGTCorridorLoad::Absent && !C.IsValid() && Error.empty());
	const char* Good = R"({"corridor": {"centreline_enu_m": [[0, 0], [100, 0], [200, 50]], "agl_ref_m": 40,
		"stations": [{"s_m": 0, "ground_m": 3.0, "half_left_m": 74, "half_right_m": 81, "wall_left_m": 210, "wall_right_m": 195, "radius_m": 410},
		             {"s_m": 100, "ground_m": 3.1, "half_left_m": 60, "half_right_m": 60, "wall_left_m": 200, "wall_right_m": 200}],
		"assist": {"warn_s": 2.4, "alert_s": 1.2, "near_miss_s": 0.5, "restitution": 0.3, "speed_loss": 0.15}}})";
	GT_CHECK_MSG(Load(Good, C, Error) == EGTCorridorLoad::Loaded, "%s", Error.c_str());
	GT_CHECK(C.IsValid() && C.GetStations().size() == 2 && C.GetCentreline().size() == 3 && C.AglRefM == 40.0);
	GT_CHECK_NEAR(C.GetLengthM(), 100.0 + std::hypot(100.0, 50.0), 1e-9);
	GT_CHECK_NEAR(C.StationAt(50.0).HalfRightM, 70.5, 1e-9);                          // interpolated
	GT_CHECK_NEAR(C.StationAt(500.0).HalfLeftM, 60.0, 1e-9);                          // clamped to the last station
	// A lon/lat centreline is converted with the data frame: 100 m east of the origin is about 0.00127 degrees of longitude at 45 N.
	FGTCorridor L;
	const char* LonLat = R"({"corridor": {"frame": "lonlat", "centreline": [[7.0, 45.0], [7.001268, 45.0]],
		"stations": [{"s_m": 0, "half_left_m": 20, "half_right_m": 20}, {"s_m": 100, "half_left_m": 20, "half_right_m": 20}]}})";
	GT_CHECK_MSG(Load(LonLat, L, Error) == EGTCorridorLoad::Loaded, "%s", Error.c_str());
	GT_CHECK_NEAR(L.GetCentreline()[1].EastM, 100.0, 0.5);
	// Bad blocks: Invalid with a reason, and the corridor is not touched.
	const char* Bad[] = {
		R"({"corridor": 5})", R"({"corridor": {"stations": []}})", R"({"corridor": {"centreline_enu_m": [[0, 0]], "stations": [{"s_m": 0, "half_left_m": 5, "half_right_m": 5}, {"s_m": 10, "half_left_m": 5, "half_right_m": 5}]}})",
		R"({"corridor": {"centreline_enu_m": [[0, 0], [100, 0]], "stations": [{"s_m": 0, "half_left_m": 5, "half_right_m": 5}]}})",
		R"({"corridor": {"centreline_enu_m": [[0, 0], [100, 0]], "stations": [{"s_m": 0, "half_left_m": -5, "half_right_m": 5}, {"s_m": 10, "half_left_m": 5, "half_right_m": 5}]}})",
		R"({"corridor": {"centreline_enu_m": [[0, 0], [100, 0]], "stations": [{"s_m": 10, "half_left_m": 5, "half_right_m": 5}, {"s_m": 10, "half_left_m": 5, "half_right_m": 5}]}})",
		R"({"corridor": {"centreline_enu_m": [[0, 0], [100, 0]], "stations": [{"s_m": 0, "half_left_m": 5}, {"s_m": 10, "half_left_m": 5, "half_right_m": 5}]}})",
		R"({"corridor": {"centreline_enu_m": [[0, 0], [100, 0]], "stations": [{"s_m": 0, "half_left_m": 5, "half_right_m": 5}, {"s_m": 10, "half_left_m": 5, "half_right_m": 5}], "assist": {"warn_s": 1.0, "alert_s": 2.0}}})"};
	for (const char* B : Bad)
	{
		FGTCorridor X;
		GT_CHECK_MSG(Load(B, X, Error) == EGTCorridorLoad::Invalid && !Error.empty() && !X.IsValid(), "accepted a bad corridor block: %s", B);
	}
	// Existing missions (no corridor block) load exactly as before.
	std::string Text;
	std::string Here = __FILE__;
	const size_t Slash = Here.find_last_of('/');
	const std::string Root = (Slash == std::string::npos ? std::string(".") : Here.substr(0, Slash)) + "/../..";
	std::ifstream In(Root + "/Config/missions.json", std::ios::binary);
	if (In)
	{
		Text.assign(std::istreambuf_iterator<char>(In), std::istreambuf_iterator<char>());
		const FGTReadProjectFile Reader = [Root](const std::string& Rel, std::vector<uint8_t>& Out)
		{
			std::ifstream F(Root + "/" + Rel, std::ios::binary);
			if (!F) { return false; }
			Out.assign(std::istreambuf_iterator<char>(F), std::istreambuf_iterator<char>());
			return true;
		};
		FGTGreyboxMission M;
		GT_CHECK_MSG(GTLoadGreyboxMission(Text, Reader, "PETREL", "", M, Error), "%s", Error.c_str());
		GT_INFO("%s: corridor block %s (%s)", M.MissionId.c_str(), M.bHasCorridor ? "loaded" : "absent", M.CorridorError.empty() ? "no error" : M.CorridorError.c_str());
		GT_CHECK(M.CorridorError.empty());
	}
}

GT_TEST(corridor_query_signs_clearances_wall_height_and_time_to_wall)
{
	// Straight east: north of the centreline is LEFT, south is RIGHT.
	const FGTCorridor C = GTWCStraight(40.0, 1000.0, 80.0, 60.0);     // 30 m to the left wall, 20 m to the right
	FGTCorridor::FQuery Q = C.Query(500.0, 5.0);                       // 5 m north: left of the track
	GT_CHECK(Q.bValid && std::fabs(Q.SM - 500.0) < 1e-9);
	GT_CHECK_NEAR(Q.LateralM, -5.0, 1e-9);                             // positive is right; this is left
	GT_CHECK_NEAR(Q.LeftClearanceM, 25.0, 1e-9); GT_CHECK_NEAR(Q.RightClearanceM, 25.0, 1e-9);
	GT_CHECK_NEAR(Q.LaneOffsetM(), -5.0 + 5.0, 1e-9);                  // the lane centre is 5 m left of the centreline: 5 north is on it
	Q = C.Query(500.0, -12.0);
	GT_CHECK_NEAR(Q.LateralM, 12.0, 1e-9); GT_CHECK_NEAR(Q.RightClearanceM, 8.0, 1e-9); GT_CHECK_NEAR(Q.LeftClearanceM, 42.0, 1e-9);
	// Wall height: an aircraft above the wall is not blocked by it.
	GT_CHECK(FGTCorridor::RightBlocks(Q, 79.0) && !FGTCorridor::RightBlocks(Q, 81.0) && FGTCorridor::LeftBlocks(Q, 10.0));
	// Time to wall from the lateral velocity: 8 m from the right wall closing at 4 m/s is 2 s; not closing is infinite; above the wall is infinite.
	GT_CHECK_NEAR(FGTCorridor::TimeToWallSeconds(Q, 20.0, 25.0, -4.0), 2.0, 1e-9);        // moving south = toward the right wall
	GT_CHECK(std::isinf(FGTCorridor::TimeToWallSeconds(Q, 20.0, 25.0, 0.0)));
	GT_CHECK(std::isinf(FGTCorridor::TimeToWallSeconds(Q, 100.0, 25.0, -4.0)));
	GT_CHECK_NEAR(FGTCorridor::TimeToWallSeconds(Q, 20.0, 25.0, 3.0), 42.0 / 3.0, 1e-9);  // moving north: toward the left wall
	// Curved centreline (a quarter circle of radius 100 about (0, 100), starting at the origin heading east, turning left): inside of the bend is LEFT.
	std::vector<FGTRoutePoint> Arc;
	std::vector<FGTCorridorStation> Stations;
	for (int I = 0; I <= 90; ++I) { const double A = GT::DegToRad(I); Arc.push_back({100.0 * std::sin(A), 100.0 - 100.0 * std::cos(A)}); }
	for (double S = 0.0; S <= 160.0; S += 40.0) { FGTCorridorStation St; St.SM = S; St.HalfLeftM = 20.0; St.HalfRightM = 20.0; St.WallLeftM = 80.0; St.WallRightM = 80.0; Stations.push_back(St); }
	FGTCorridor Bend;
	std::string Error;
	GT_CHECK_MSG(Bend.Build(Arc, Stations, Error), "%s", Error.c_str());
	const double A45 = GT::DegToRad(45.0);
	const FGTCorridor::FQuery Inner = Bend.Query(90.0 * std::sin(A45), 100.0 - 90.0 * std::cos(A45));   // 90 m from the bend centre: 10 m inside
	GT_CHECK_NEAR(Inner.LateralM, -10.0, 0.2);                                                           // inside of a left turn is left of the track
	GT_CHECK_NEAR(Inner.LeftClearanceM, 10.0, 0.2); GT_CHECK_NEAR(Inner.RightClearanceM, 30.0, 0.2);
	GT_CHECK_NEAR(Inner.SM, 100.0 * A45, 1.0);
	// Past the end of the centreline the projection clamps (no NaN, no wrap).
	const FGTCorridor::FQuery Past = C.Query(5000.0, 0.0);
	GT_CHECK(Past.bValid && Past.SM <= 1000.0 + 1e-9 && std::isfinite(Past.LateralM));
	// Contact detection: within the contact radius of a blocking wall, with the normal pointing back into the corridor.
	FGTCorridor::FQuery Near = C.Query(500.0, -19.5);                                                    // 0.5 m from the right wall
	const FGTWallContact Hit = GTDetectWallContact(Near, 20.0, 0.9);
	GT_CHECK(Hit.bContact && Hit.Side == 1 && Hit.NormalN > 0.99 && std::fabs(Hit.NormalE) < 1e-9 && std::fabs(Hit.PenetrationM - 0.4) < 1e-9);   // right wall is south: back into the corridor is north
	GT_CHECK(!GTDetectWallContact(Near, 100.0, 0.9).bContact);                                           // above the wall
	GT_CHECK(!GTDetectWallContact(C.Query(500.0, -17.0), 20.0, 0.9).bContact);
}

GT_TEST(wall_cues_levels_hysteresis_near_miss_and_contact)
{
	const FGTCorridor C = GTWCStraight(300.0);   // wide: 150 m to each wall, so the wall under test is the only near one
	FGTWallCueTracker T;
	const double Speed = 25.0;
	auto Step = [&](double LateralFromCentre, bool bContact = false)
	{
		const FGTCorridor::FQuery Q = C.Query(500.0, -LateralFromCentre);     // positive input: toward the RIGHT wall (south)
		return T.Update(1.0 / 120.0, Q, 20.0, Speed, 0.0, bContact, bContact ? 1 : 0);
	};
	// Thresholds at 25 m/s: warning at 60 m of clearance, alert at 30 m, near miss at 12.5 m. Right clearance = 150 - lateral.
	T.Reset();
	GT_CHECK(Step(80.0).Right == EGTWallCue::None);            // 70 m: 2.8 s
	for (int I = 0; I < 5; ++I) { Step(95.0); }                // 55 m: 2.2 s
	GT_CHECK(T.GetState().Right == EGTWallCue::Warning);
	for (int I = 0; I < 5; ++I) { Step(125.0); }               // 25 m: 1.0 s
	GT_CHECK(T.GetState().Right == EGTWallCue::Alert);
	for (int I = 0; I < 5; ++I) { Step(140.0); }               // 10 m: 0.4 s
	GT_CHECK(T.GetState().Right == EGTWallCue::NearMiss && T.GetState().Worst == EGTWallCue::NearMiss && T.GetState().Left == EGTWallCue::None);
	GT_CHECK_NEAR(T.GetState().RightSeconds, 10.0 / 25.0, 1e-9);
	GT_CHECK(std::fabs(T.GetState().RightClearanceM - 10.0) < 1e-9 && T.GetState().WidthM == 300.0);
	// Above the wall nothing blocks: no cue, infinite clearance.
	{
		FGTWallCueTracker Above;
		Above.Update(0.01, C.Query(500.0, -140.0), 100.0, Speed, 0.0, false);
		GT_CHECK(Above.GetState().Worst == EGTWallCue::None && std::isinf(Above.GetState().RightClearanceM) && std::isinf(Above.GetState().RightSeconds));
	}
	// Hysteresis: hover around the warning threshold (60 m +/- 4 m, every tick random) for 20 s. A level that flickers would change dozens of times.
	T.Reset();
	FGTRandom R;
	R.Seed(3);
	int Changes = 0;
	EGTWallCue Last = EGTWallCue::None;
	for (int I = 0; I < 120 * 20; ++I)
	{
		const double Clear = 60.0 + (R.Uniform() * 2.0 - 1.0) * 4.0;
		const EGTWallCue L = Step(150.0 - Clear).Right;
		if (L != Last) { ++Changes; Last = L; }
	}
	GT_INFO("20 s of +/-4 m noise around the warning distance: %d level changes", Changes);
	GT_CHECK(Changes <= 2);
	// Near miss: reach the near-miss level and get back to 1.5 s (37.5 m) without touching: counted once. A contact is counted separately and is not a near miss.
	T.Reset();
	for (int I = 0; I < 30; ++I) { Step(80.0); }
	for (int I = 0; I < 10; ++I) { Step(141.0); }                // 9 m: near miss level
	for (int I = 0; I < 30; ++I) { Step(80.0); }                 // back out to 70 m
	GT_CHECK_EQ(T.GetState().NearMisses, 1);
	GT_CHECK_EQ(T.GetState().WallContacts, 0);
	for (int I = 0; I < 10; ++I) { Step(141.0); }
	Step(149.5, true);                                           // touches the wall
	for (int I = 0; I < 40; ++I) { Step(80.0); }
	GT_CHECK_EQ(T.GetState().NearMisses, 1);                     // unchanged: the second approach ended in a contact
	GT_CHECK_EQ(T.GetState().WallContacts, 1);
	// A slow aircraft's clearance in seconds uses the minimum cue speed (a hovering multirotor 5 m from a wall is 0.83 s, alert).
	FGTWallCueTracker Slow;
	Slow.Update(0.01, C.Query(500.0, -145.0), 20.0, 0.0, 0.0, false);
	GT_CHECK_NEAR(Slow.GetState().RightSeconds, 5.0 / 6.0, 1e-9);
	GT_CHECK(Slow.GetState().Right == EGTWallCue::Alert);
}

GT_TEST(close_and_hidden_score_term_streaks_resets_and_caps)
{
	auto CloseState = [](double Seconds) { FGTWallCueState S; S.bValid = true; S.LeftSeconds = Seconds; S.RightSeconds = 99.0; S.Worst = EGTWallCue::Alert; return S; };
	const double Dt = 1.0 / 120.0;
	// 10 s close (1.0 s of travel from the wall) and hidden: 2 s each at x1.0, x1.5, x2.0, x2.5, x3.0 of 100 points per second = 2000 points.
	FGTCorridorStats S;
	for (int I = 0; I < 1200; ++I) { S.Tick(Dt, CloseState(1.0), true, false, false); }
	GT_INFO("10 s close and hidden: %.1f s counted, %d points, best streak %.1f s", S.CloseHiddenSeconds, S.ClosePoints, S.BestStreakSeconds);
	GT_CHECK_NEAR(S.CloseHiddenSeconds, 10.0, 0.02);
	GT_CHECK_RANGE(S.ClosePoints, 1990, 2010);
	GT_CHECK_NEAR(S.BestStreakSeconds, 10.0, 0.02);
	// Far from the wall (2.0 s of travel) or seen: no points. 1.6 s is the edge.
	FGTCorridorStats Far;
	for (int I = 0; I < 600; ++I) { Far.Tick(Dt, CloseState(2.0), true, false, false); Far.Tick(Dt, CloseState(0.5), false, false, false); }
	GT_CHECK(Far.ClosePoints == 0 && Far.CloseHiddenSeconds == 0.0);
	// A lock build-up resets the streak (the seconds already earned stay): 5 s, one tick of lock building, 5 s: two streaks of 5 s, not one of 10 s.
	FGTCorridorStats Lock;
	for (int I = 0; I < 600; ++I) { Lock.Tick(Dt, CloseState(1.0), true, false, false); }
	Lock.Tick(Dt, CloseState(1.0), true, true, false);
	for (int I = 0; I < 600; ++I) { Lock.Tick(Dt, CloseState(1.0), true, false, false); }
	GT_CHECK_NEAR(Lock.BestStreakSeconds, 5.0, 0.02);
	GT_CHECK(Lock.ClosePoints < S.ClosePoints * 0.8);
	// A wall contact removes the streak, never the run (no negative points). A gap of more than 0.5 s away also ends it.
	FGTCorridorStats Hit;
	for (int I = 0; I < 480; ++I) { Hit.Tick(Dt, CloseState(1.0), true, false, false); }
	const int Before = Hit.ClosePoints;
	Hit.Tick(Dt, CloseState(0.1), true, false, true);
	GT_CHECK(Hit.StreakSeconds == 0.0 && Hit.ClosePoints >= Before);
	FGTCorridorStats Gap;
	for (int I = 0; I < 480; ++I) { Gap.Tick(Dt, CloseState(1.0), true, false, false); }
	for (int I = 0; I < 90; ++I) { Gap.Tick(Dt, CloseState(5.0), true, false, false); }       // 0.75 s away
	GT_CHECK(Gap.StreakSeconds == 0.0);
	// Capped at 3000 points however long it goes.
	FGTCorridorStats Cap;
	for (int I = 0; I < 120 * 120; ++I) { Cap.Tick(Dt, CloseState(1.0), true, false, false); }
	GT_CHECK_EQ(Cap.ClosePoints, 3000);
}

GT_TEST(wall_contact_bounces_without_a_teleport_and_keeps_the_fixed_wing_rules)
{
	const FGTCorridor C = GTWCStraight(40.0, 1500.0);
	FFlat Ground;
	FGTMissionSpec M = GTWCMission(EGTAircraftId::Petrel, 1400.0, 30.0);
	FGTFlightRun Run;
	Run.SetCorridor(&C);
	Run.Start(M, &Ground, nullptr, 1, false);
	// Heading east-south-east (20 degrees to the right of the corridor): no stick, so it drifts into the right (south) wall.
	{
		FGTMissionSpec Turned = M;
		Turned.StartHeadingRadians = GT::HalfPi + GT::DegToRad(20.0);
		Run.Start(Turned, &Ground, nullptr, 1, false);
	}
	FGTPilotInput None;
	FGTVec3 Prev = Run.GetPositionM();
	double MaxJump = 0.0, MinSpeed = 1e9;
	int FirstContactTick = -1;
	double VBefore = 0.0, LateralBefore = 0.0, LateralAfter = 0.0, SpeedAfter = 0.0, AltBefore = 0.0, AltAfter = 0.0;
	for (int Tick = 0; Tick < 120 * 20 && Run.IsRunning(); ++Tick)
	{
		const double SpeedPre = Run.GetSpeedMps(), LateralPre = Run.GetVelocityMps().Y, AltPre = Run.GetAltitudeM();
		Run.StepTick(None);
		const FGTVec3 P = Run.GetPositionM();
		MaxJump = std::max(MaxJump, (P - Prev).Size());
		Prev = P;
		MinSpeed = std::min(MinSpeed, Run.GetSpeedMps());
		if (FirstContactTick < 0 && Run.GetContacts() > 0)
		{
			FirstContactTick = Tick;
			VBefore = SpeedPre; LateralBefore = LateralPre; AltBefore = AltPre;
			LateralAfter = Run.GetVelocityMps().Y;
			SpeedAfter = Run.GetSpeedMps();
			AltAfter = Run.GetAltitudeM();
		}
	}
	GT_CHECK_MSG(FirstContactTick >= 0, "the aircraft never reached the wall");
	GT_INFO("first wall contact at tick %d: lateral speed %.2f m/s into the wall became %+.2f m/s, speed %.2f to %.2f m/s, altitude %.2f to %.2f m; largest position step %.2f m per tick (speed x dt = %.2f m); minimum speed %.1f m/s",
		FirstContactTick, LateralBefore, LateralAfter, VBefore, SpeedAfter, AltBefore, AltAfter, MaxJump, 25.0 / 120.0, MinSpeed);
	GT_CHECK(LateralBefore < -4.0 && LateralAfter > 0.0);                     // heading into the wall, then away from it
	GT_CHECK_RANGE(LateralAfter, 0.3 * 0.8 * (-LateralBefore), 0.3 * 1.2 * (-LateralBefore) + 0.5);   // about 30 percent comes back (then the speed loss)
	GT_CHECK(SpeedAfter >= GTGetAircraftSpec(EGTAircraftId::Petrel).MinSpeedMps && SpeedAfter <= VBefore);   // minimum airspeed held, never faster
	GT_CHECK(MaxJump < 25.0 / 120.0 + 1.3);                                   // no teleport: the push out of the wall is the 0.25 m margin plus the penetration
	GT_CHECK(std::fabs(AltAfter - AltBefore) < 1.0);                          // height kept
	GT_CHECK(MinSpeed >= GTGetAircraftSpec(EGTAircraftId::Petrel).MinSpeedMps - 0.5);
	const FGTWallCueState& Cues = Run.GetWallCues();
	GT_CHECK(Run.GetCorridorStats().WallContacts >= 1 && Cues.WallContacts == Run.GetCorridorStats().WallContacts && Run.GetContacts() >= Run.GetCorridorStats().WallContacts);
	// The track says so: warning, alert and contact flags appear, and every sample before the first warning has none.
	int Warn = 0, Alert = 0, Contact = 0;
	for (const FGTTrackSample& S : Run.GetTrack().Samples)
	{
		if (S.Flags & GTTrackWallFlags::Warning) { ++Warn; }
		if (S.Flags & GTTrackWallFlags::Alert) { ++Alert; }
		if (S.Flags & GTTrackWallFlags::WallContact) { ++Contact; }
	}
	GT_INFO("track samples: %zu, with a warning flag %d, an alert flag %d, a wall contact flag %d", Run.GetTrack().Samples.size(), Warn, Alert, Contact);
	GT_CHECK(Warn > 0 && Alert > 0 && Contact > 0);
	// The same flight with no corridor goes through the "wall" (nothing there): no contact.
	FGTFlightRun Free;
	FGTMissionSpec Turned = M;
	Turned.StartHeadingRadians = GT::HalfPi + GT::DegToRad(20.0);
	Free.Start(Turned, &Ground, nullptr, 1, false);
	for (int Tick = 0; Tick < 120 * 20 && Free.IsRunning(); ++Tick) { Free.StepTick(None); }
	GT_CHECK_EQ(Free.GetContacts(), 0);

	// A multirotor: strafing into the wall at 6 m/s, it keeps its drift along the corridor, the lateral speed reverses at 30 percent with the 15 percent loss.
	FGTFlightRun Hex;
	FGTMissionSpec LM = GTWCMission(EGTAircraftId::Lantern, 600.0, 10.0);
	const FGTCorridor Narrow = GTWCStraight(30.0, 700.0);
	Hex.SetCorridor(&Narrow);
	Hex.Start(LM, &Ground, nullptr, 1, false);
	FGTPilotInput Strafe;
	Strafe.Right = 1.0;                         // strafe right relative to the nose (east): to the south, toward the right wall
	int HexContactTick = -1;
	double LateralPre = 0.0, LateralPost = 0.0;
	for (int Tick = 0; Tick < 120 * 20 && Hex.IsRunning() && HexContactTick < 0; ++Tick)
	{
		LateralPre = Hex.GetVelocityMps().Y;
		Hex.StepTick(Strafe);
		if (Hex.GetContacts() > 0) { HexContactTick = Tick; LateralPost = Hex.GetVelocityMps().Y; }
	}
	GT_CHECK_MSG(HexContactTick >= 0, "the multirotor never reached the wall");
	GT_INFO("multirotor wall contact: lateral speed %.2f became %+.2f m/s", LateralPre, LateralPost);
	GT_CHECK(LateralPre < -3.0 && LateralPost > 0.0 && LateralPost < 0.3 * (-LateralPre) + 0.3);
}
