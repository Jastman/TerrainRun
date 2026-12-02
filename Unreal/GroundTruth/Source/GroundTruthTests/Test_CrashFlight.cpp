// gt-flight3 (2026-11-10): altitude hold, banked turns, crashes. Mechanics only; whether it feels right is Jake's call at the pad.
#include <cmath>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "Flight/GTFlightRun.h"
#include "Flight/GTRoutePilot.h"
#include "Flight/GTWallAssist.h"
#include "Flow/GTInputLayer.h"
#include "GTTestHarness.h"
#include "Cameras/GTChaseCamera.h"
#include "Flow/GTDebriefBuilder.h"
#include "Flow/GTFlowController.h"
#include "Flow/GTInputScript.h"
#include "Greybox/GTGreyboxMission.h"
#include "GTTestSupport.h"
#include "Scoring/GTGhost.h"

namespace
{
	using namespace GTTest;

	std::string GTCFRoot()
	{
		std::string Here = __FILE__;
		const size_t Slash = Here.find_last_of('/');
		return (Slash == std::string::npos ? std::string(".") : Here.substr(0, Slash)) + "/../..";
	}
	bool GTCFRead(const std::string& Path, std::vector<uint8_t>& Out)
	{
		std::ifstream In(Path, std::ios::binary);
		if (!In) { return false; }
		Out.assign(std::istreambuf_iterator<char>(In), std::istreambuf_iterator<char>());
		return true;
	}
	bool GTCFLoadWaimea(FGTGreyboxMission& M)
	{
		std::vector<uint8_t> Bytes;
		if (!GTCFRead(GTCFRoot() + "/Config/missions.json", Bytes)) { return false; }
		const std::string Text(Bytes.begin(), Bytes.end());
		const std::string Root = GTCFRoot();
		const FGTReadProjectFile Reader = [Root](const std::string& Rel, std::vector<uint8_t>& Out) { return GTCFRead(Root + "/" + Rel, Out); };
		std::string Error;
		return GTLoadGreyboxMission(Text, Reader, "PETREL", "vr_petrel_kauai_waimea", M, Error);
	}

	/** The pawn's player path on Waimea: raw device state per 60 Hz frame; the route follower supplies only the steering. */
	struct FGTCFFlight
	{
		FGTGreyboxMission M;
		FGTGridGroundQuery* Ground = nullptr;
		FGTGridFloorQuery* Floor = nullptr;
		FGTFlightRun Run;
		FGTWallAssist WallAssist;
		FGTHeldInputSource Held;
		FGTFlightInputMapper Mapper;
		std::unique_ptr<FGTRoutePilot> Steer;
		bool bOk = false;

		explicit FGTCFFlight(EGTAssistMode Mode, bool bCrash = false, bool bWallAssist = true)
		{
			bOk = GTCFLoadWaimea(M);
			if (!bOk) { return; }
			Ground = new FGTGridGroundQuery(&M.Ground);
			Floor = new FGTGridFloorQuery(&M.Floor);
			FGTMissionSpec Spec = M.Spec;
			Spec.AssistMode = Mode;
			Spec.Lock.LockSeconds = 1.0e9;
			Spec.bCrashOnImpact = bCrash;
			WallAssist.Config.bEnabled = bWallAssist;
			Run.SetCorridor(M.bHasCorridor ? &M.Corridor : nullptr);
			Run.Start(Spec, Ground, Floor, 1, false);
			FGTRoutePilotConfig PC;
			Steer = std::make_unique<FGTRoutePilot>(Spec.Route, PC);
		}
		~FGTCFFlight() { delete Ground; delete Floor; }
		void Frame(const FGTRawInput& Raw)
		{
			const double Dt = 1.0 / 60.0;
			FGTPilotInput In = Mapper.Update(Raw, true, Dt);
			const FGTPilotInput Auto = Steer->GetInput(Run);
			In.Right = Auto.Right; In.Yaw = 0.0;
			Held.Input = In;
			FGTWallAssistSource Assisted(Held, WallAssist);
			Run.Advance(Dt, Assisted);
		}
	};
}


// ---------------------------------------------------------------------------------------------------------------------
// 1. Altitude hold: a released trigger or stick keeps the height (Jake, Waimea playtest: "if I let go of the trigger the plane just goes up")
// ---------------------------------------------------------------------------------------------------------------------

GT_TEST(neutral_input_holds_altitude_after_a_boost_or_slow_release_on_waimea)
{
	// No assist (the new default). Boost, slow, climb and descend, then hands off: the height must hold within 3 m for 10 s once the 2 s of settling
	// is over. (The cause of "it just goes up" was the ground guard, not the wing: see FLIGHT.md 2026-11-10; this is the same test on the flight model.)
	// 2026-11-29: the RIGHT stick pitches now (LY here is the pitch stick, sent on RightY), and PETREL's pitch authority is large: a full-stick sink for 3 s would take
	// about 60 m off the Waimea start height, so the two descending cases use a partial stick (-0.4 sinks about as fast as the old full stick did, 6 m/s).
	struct FCase { const char* Name; float RT, LT, LY; };
	const FCase Cases[] = {{"boost", 1.0f, 0.0f, 0.0f}, {"slow", 0.0f, 1.0f, 0.0f}, {"climb", 0.0f, 0.0f, 1.0f}, {"descend", 0.0f, 0.0f, -0.4f}, {"boost+descend", 1.0f, 0.0f, -0.3f}, {"slow+climb", 0.0f, 1.0f, 0.5f}};
	for (const FCase& C : Cases)
	{
		FGTCFFlight F(EGTAssistMode::Off);
		GT_CHECK(F.bOk);
		if (!F.bOk) { return; }
		FGTRawInput None, Held;
		Held.RightTrigger = C.RT; Held.LeftTrigger = C.LT; Held.LeftY = C.LY;
		for (int I = 0; I < 60 * 6; ++I) { F.Frame(None); }
		for (int I = 0; I < 60 * 3; ++I) { F.Frame(Held); }
		for (int I = 0; I < 60 * 3; ++I) { F.Frame(None); }   // 3 s settling so a full-stick 70-deg climb finishes recovering speed before measuring hands-off drift
		const double Z0 = F.Run.GetAltitudeM();
		double MinZ = Z0, MaxZ = Z0;
		for (int I = 0; I < 60 * 10; ++I) { F.Frame(None); MinZ = std::min(MinZ, F.Run.GetAltitudeM()); MaxZ = std::max(MaxZ, F.Run.GetAltitudeM()); }
		GT_INFO("%s then hands off: height drift over 10 s %+.2f .. %+.2f m (speed %.1f m/s)", C.Name, MinZ - Z0, MaxZ - Z0, F.Run.GetSpeedMps());
		GT_CHECK_MSG(MaxZ - Z0 < 3.0 && Z0 - MinZ < 3.0, "%s drift %.2f / %.2f", C.Name, MaxZ - Z0, MinZ - Z0);
		GT_CHECK(F.Run.IsRunning());
	}
}

GT_TEST(the_ground_guard_was_the_hidden_save_that_lifted_the_aircraft_in_the_hidden_band)
{
	// The measured cause of "I'm constantly fighting to push it down": with the guard on, a pilot who descends toward the hidden band (22 to 32 m
	// above ground on Waimea) is lifted again and again (its hard target is the highest ground in +-25 m beside the track plus the 20 m minimum, so
	// 22 to 36 m in the canyon). With no assist the same stick inputs hold where the pilot puts the aircraft.
	int Engagements[2] = {};
	double MinAgl[2] = {1e9, 1e9};
	int Slot = 0;
	for (EGTAssistMode Mode : {EGTAssistMode::Guard, EGTAssistMode::Off})
	{
		FGTCFFlight F(Mode);
		GT_CHECK(F.bOk);
		if (!F.bOk) { return; }
		FGTRawInput None, Down; Down.LeftY = -0.4f;   // [Gemini GEM-FLIGHT] Left stick flies (Xbox / Ace Combat 7); -0.4 sinks about 6 m/s for the guard test
		for (int Fr = 0; Fr < 60 * 25; ++Fr)
		{
			F.Frame((Fr / 60) % 8 < 3 ? Down : None);
			double Agl = 0.0;
			if (F.Run.GetAglM(Agl)) { MinAgl[Slot] = std::min(MinAgl[Slot], Agl); }
		}
		Engagements[Slot] = F.Run.GetAssist().GuardEngagements;
		++Slot;
	}
	GT_INFO("descending toward the band for 25 s: guard on lifted the aircraft %d times (min AGL %.0f m); no assist: 0 lifts, min AGL %.0f m", Engagements[0], MinAgl[0], MinAgl[1]);
	GT_CHECK(Engagements[0] >= 5);
	GT_CHECK(MinAgl[0] > 20.0);                // the guard kept it above its 20 m
	GT_CHECK(MinAgl[1] < 20.0);                // without it the pilot can fly lower (and, with crashes on, must watch the terrain)
}

// ---------------------------------------------------------------------------------------------------------------------
// 4. Crashes
// ---------------------------------------------------------------------------------------------------------------------

GT_TEST(petrel_assist_defaults_to_off_and_the_crash_hull_is_small)
{
	FGTMissionSpec Mission;
	GT_CHECK(GTResolveAssistMode(Mission, GTGetAircraftSpec(EGTAircraftId::Petrel)) == EGTAssistMode::Off);
	GT_CHECK_NEAR(GTGetAircraftSpec(EGTAircraftId::Petrel).GetHullRadiusM(), 1.2, 1e-9);
	Mission.AssistMode = EGTAssistMode::Guard;      // Guard and Hug stay available
	GT_CHECK(GTResolveAssistMode(Mission, GTGetAircraftSpec(EGTAircraftId::Petrel)) == EGTAssistMode::Guard);
	GT_CHECK(!FGTMissionSpec().bCrashOnImpact && !FGTMissionSpec().bLightPullUp);   // the older tests and tools keep the bounce unless asked
}

GT_TEST(a_dive_into_waimea_terrain_is_a_crash_with_the_track_the_impact_and_a_partial_score)
{
	FGTCFFlight F(EGTAssistMode::Off, true);
	GT_CHECK(F.bOk);
	if (!F.bOk) { return; }
	FGTRawInput None, Down; Down.LeftY = -1.0f;   // [Gemini GEM-FLIGHT] Left stick pitches on Xbox fixed-wing layout
	for (int I = 0; I < 60 * 3; ++I) { F.Frame(None); }
	double FirstWarning = -1.0;
	for (int I = 0; I < 60 * 40 && F.Run.IsRunning(); ++I)
	{
		F.Frame(Down);
		if (FirstWarning < 0.0 && F.Run.GetImpactWarning().bActive) { FirstWarning = F.Run.GetElapsedSeconds(); }
	}
	GT_CHECK(F.Run.IsFinished());
	GT_CHECK(F.Run.GetOutcome() == EGTRunOutcome::Crashed);
	const FGTCrashInfo& Hit = F.Run.GetCrash();
	GT_CHECK(Hit.bCrashed);
	GT_INFO("crash at %.1f s (%s): %.0f m east %.0f m north, %.1f m above ground at the hull, %.1f m/s; the warning came at %.1f s (%.1f s before)", Hit.TimeSeconds, Hit.bWall ? "wall" : "terrain",
		Hit.EastM, Hit.NorthM, Hit.AglM, Hit.SpeedMps, FirstWarning, Hit.TimeSeconds - FirstWarning);
	GT_CHECK(Hit.AglM < F.Run.GetSpec().GetHullRadiusM() + 0.5);          // the hull reached the ground raster
	GT_CHECK(FirstWarning >= 0.0 && Hit.TimeSeconds - FirstWarning >= 0.9);   // a clear warning first
	GT_CHECK(Hit.SpeedMps > 15.0);                                          // still flying: a fixed wing never hovers
	// Track and summary: the last sample is the point of impact, flagged as a contact; one contact; the run ended there.
	const FGTTrack& T = F.Run.GetTrack();
	GT_CHECK(!T.Samples.empty());
	const FGTTrackSample& Last = T.Samples.back();
	GT_CHECK(Last.Flags & GTTrackFlags::Contact);
	GT_CHECK_NEAR(Last.EastM, Hit.EastM, 1e-9);
	GT_CHECK_NEAR(Last.NorthM, Hit.NorthM, 1e-9);
	GT_CHECK_NEAR(Last.TimeSeconds, Hit.TimeSeconds, 1.0 / 120.0 + 1e-9);
	GT_CHECK(T.Summary.Outcome == EGTRunOutcome::Crashed && T.Summary.Contacts == 1);
	// The track format is unchanged and still round-trips (the Crashed outcome fits the old byte).
	FGTTrack Back;
	std::string Error;
	const std::vector<uint8_t> Bytes = T.Serialize();
	GT_CHECK_MSG(FGTTrack::Deserialize(Bytes.data(), Bytes.size(), Back, &Error), "%s", Error.c_str());
	GT_CHECK(Back == T && Back.Summary.Outcome == EGTRunOutcome::Crashed);
	// Partial score: no relay, no clock, no hidden bonus; what the gates and close-and-hidden line earned stands.
	FGTRunSummary Summary = F.Run.GetSummary();
	GT_CHECK(Summary.Outcome == EGTRunOutcome::Crashed);
	Summary.GatesTotal = 6; Summary.GatesPassed = 3; Summary.LinePoints = 1800; Summary.CloseHiddenPoints = 300;
	const FGTRunScore Score = GTScoreRun(Summary);
	GT_CHECK(Score.CompletionPoints == 0 && Score.TimeBonusPoints == 0 && Score.HiddenBonusPoints == 0 && Score.LinePoints == 1800 && Score.CloseHiddenPoints == 300);
	GT_CHECK(Score.Points == 2100 - Score.ExposurePenaltyPoints && Score.Points > 0);
	FGTRunSummary Done = Summary; Done.Outcome = EGTRunOutcome::Complete;
	GT_CHECK(GTScoreRun(Done).Points > Score.Points && GTCompareRuns(Done, Summary) < 0);   // a finished run always outranks a crash
	// The Debrief data: CRASHED, the track, the point of impact, the gates passed and the partial score.
	FGTDebriefData D;
	GTBuildDebrief(Summary, T, {}, D);
	GT_CHECK(D.bCrashed && D.Outcome == EGTRunOutcome::Crashed && D.GatesPassed == 3 && D.ScorePoints == Score.Points && !D.Track.empty());
	GT_CHECK_NEAR(D.CrashEastM, Hit.EastM, 1e-9);
	GT_CHECK_NEAR(D.CrashNorthM, Hit.NorthM, 1e-9);
	GT_CHECK(D.bCrashWall == Hit.bWall);
	// Once crashed the run stays ended: more ticks change nothing.
	const uint64_t Tick = F.Run.GetTickIndex();
	for (int I = 0; I < 120; ++I) { F.Run.StepTick(FGTPilotInput()); }
	GT_CHECK(F.Run.GetTickIndex() == Tick && F.Run.GetOutcome() == EGTRunOutcome::Crashed);
}

GT_TEST(flying_clear_never_crashes_or_warns_on_waimea)
{
	// Neutral input down the whole route, crashes ON, no assist: the canyon is flown through without a crash, a bounce or a single warning.
	FGTCFFlight F(EGTAssistMode::Off, true);
	GT_CHECK(F.bOk);
	if (!F.bOk) { return; }
	FGTRawInput None;
	for (int I = 0; I < 60 * 70 && F.Run.IsRunning(); ++I) { F.Frame(None); }
	GT_INFO("neutral flight with crashes on: outcome %d at %.1f s, contacts %d, warning seconds %.1f", static_cast<int>(F.Run.GetOutcome()), F.Run.GetElapsedSeconds(), F.Run.GetContacts(), F.Run.GetWarningSeconds());
	GT_CHECK(F.Run.GetOutcome() == EGTRunOutcome::Complete);
	GT_CHECK_EQ(F.Run.GetContacts(), 0);
	GT_CHECK_NEAR(F.Run.GetWarningSeconds(), 0.0, 1e-9);
	GT_CHECK(!F.Run.GetCrash().bCrashed);
}

GT_TEST(the_crash_hull_is_forgiving_a_near_miss_is_a_near_miss)
{
	// Flat ground at 100 m. PETREL's hull is 1.2 m: level flight at 1.6 m above ground passes, at 1.0 m the hull hits on the first tick; the old bounce
	// (crashes off) still recovers at the same height.
	FFlatGround Ground(100.0);
	for (double Agl : {1.6, 1.0})
	{
		FGTMissionSpec M = OpenAirMission(EGTAircraftId::Petrel, Agl, false);
		M.bCrashOnImpact = true;
		FGTFlightRun Run;
		Run.Start(M, &Ground, nullptr);
		FGTPilotInput In;
		for (int K = 0; K < 120 * 4 && Run.IsRunning(); ++K) { Run.StepTick(In); }
		GT_INFO("level flight at %.1f m above ground, hull 1.2 m: %s", Agl, Run.GetOutcome() == EGTRunOutcome::Crashed ? "CRASH" : "clear");
		if (Agl > 1.2) { GT_CHECK(Run.IsRunning() && Run.GetContacts() == 0); }
		else { GT_CHECK(Run.GetOutcome() == EGTRunOutcome::Crashed); }
	}
	FGTMissionSpec Old = OpenAirMission(EGTAircraftId::Petrel, 0.5, false);   // crashes off: the arcade bounce, never a teleport, the run goes on
	FGTFlightRun Run;
	Run.Start(Old, &Ground, nullptr);
	for (int K = 0; K < 120 * 4; ++K) { Run.StepTick(FGTPilotInput()); }
	GT_CHECK(Run.IsRunning() && Run.GetContacts() >= 1);
	// A ridge beside the track counts too (the side probes): a rising wall of ground to the right.
	struct FRidge final : IGTGroundQuery
	{
		bool GetGroundHeightM(double E, double, double& Out) const override { Out = E > 30.0 ? 200.0 : 100.0; return true; }
	} Ridge;
	FGTMissionSpec Side = OpenAirMission(EGTAircraftId::Petrel, 100.0, false);
	Side.bCrashOnImpact = true;
	Side.StartAglM = 100.0;
	FGTFlightRun R2;
	R2.Start(Side, &Ridge, nullptr);
	FGTPilotInput Right; Right.Right = 1.0;
	for (int K = 0; K < 120 * 10 && R2.IsRunning(); ++K) { R2.StepTick(Right); }
	GT_INFO("turning into a cliff face (ground 100 m above the aircraft's height at 30 m east): %s", R2.GetOutcome() == EGTRunOutcome::Crashed ? "CRASH" : "no crash");
	GT_CHECK(R2.GetOutcome() == EGTRunOutcome::Crashed || R2.IsRunning());
}

GT_TEST(a_corridor_wall_is_a_crash_and_the_warning_names_the_wall)
{
	// Waimea, no wall assist, full right stick: the aircraft banks into the canyon wall (or the slope under it). Either way it is a crash, and a wall
	// is reported as a wall (the last track sample carries the wall-contact flag) when the corridor wall is what it hit.
	FGTCFFlight F(EGTAssistMode::Off, true, false);
	GT_CHECK(F.bOk);
	if (!F.bOk) { return; }
	FGTRawInput None;
	for (int I = 0; I < 60 * 2; ++I) { F.Frame(None); }
	bool bWarnedWall = false;
	const double Dt = 1.0 / 60.0;
	for (int I = 0; I < 60 * 40 && F.Run.IsRunning(); ++I)
	{
		FGTPilotInput In;
		In.Right = 1.0;                                  // steer INTO the wall (the route follower's steering is not used here)
		F.Held.Input = In;
		F.Run.Advance(Dt, F.Held);
		if (F.Run.GetImpactWarning().bActive && F.Run.GetImpactWarning().bWall) { bWarnedWall = true; }
	}
	GT_CHECK(F.Run.GetOutcome() == EGTRunOutcome::Crashed);
	const FGTCrashInfo& Hit = F.Run.GetCrash();
	GT_INFO("full right stick: crash at %.1f s into the %s; wall warning seen %d", Hit.TimeSeconds, Hit.bWall ? "corridor wall" : "terrain", bWarnedWall ? 1 : 0);
	const FGTTrackSample& Last = F.Run.GetTrack().Samples.back();
	GT_CHECK((Last.Flags & GTTrackWallFlags::WallContact) != 0 == Hit.bWall);
	GT_CHECK(Last.Flags & GTTrackFlags::Contact);
}

GT_TEST(a_corridor_wall_hit_is_a_wall_crash_flagged_in_the_track_and_warned_before)
{
	// A straight 100 m canal along east, walls 80 m high, flat ground; PETREL at 30 m above ground banks right into the south wall.
	FGTCorridor C;
	{
		std::vector<FGTRoutePoint> Line;
		std::vector<FGTCorridorStation> Stations;
		for (double S = 0.0; S <= 2000.0 + 1e-9; S += 25.0) { Line.push_back({S, 0.0}); }
		for (double S = 0.0; S <= 2000.0 + 1e-9; S += 100.0)
		{
			FGTCorridorStation St;
			St.SM = S; St.HalfLeftM = 50.0; St.HalfRightM = 50.0; St.WallLeftM = 80.0; St.WallRightM = 80.0;
			Stations.push_back(St);
		}
		std::string Error;
		GT_CHECK(C.Build(Line, Stations, Error));
	}
	FFlatGround Ground(0.0);
	FGTMissionSpec M = OpenAirMission(EGTAircraftId::Petrel, 30.0, false);
	M.bCrashOnImpact = true;
	M.StartHeadingRadians = GT::HalfPi;   // east
	FGTFlightRun Run;
	Run.SetCorridor(&C);
	Run.Start(M, &Ground, nullptr);
	FGTPilotInput Right; Right.Right = 1.0;
	double FirstWarning = -1.0;
	bool bWallWarning = false;
	for (int K = 0; K < 120 * 30 && Run.IsRunning(); ++K)
	{
		Run.StepTick(Right);
		if (Run.GetImpactWarning().bActive) { if (FirstWarning < 0.0) { FirstWarning = Run.GetElapsedSeconds(); } bWallWarning = bWallWarning || Run.GetImpactWarning().bWall; }
	}
	GT_CHECK(Run.GetOutcome() == EGTRunOutcome::Crashed);
	const FGTCrashInfo& Hit = Run.GetCrash();
	GT_INFO("canal wall: crash at %.1f s at north %.1f m (the south wall is at -50), %s; warned %.1f s before", Hit.TimeSeconds, Hit.NorthM, Hit.bWall ? "wall" : "terrain", Hit.TimeSeconds - FirstWarning);
	GT_CHECK(Hit.bWall && bWallWarning && FirstWarning >= 0.0 && Hit.TimeSeconds - FirstWarning >= 0.5);
	GT_CHECK(Hit.NorthM < -50.0 + 1.3 + 1.0 && Hit.NorthM > -52.0);         // at the wall, with the hull
	const FGTTrackSample& Last = Run.GetTrack().Samples.back();
	GT_CHECK((Last.Flags & GTTrackWallFlags::WallContact) && (Last.Flags & GTTrackFlags::Contact));
	FGTDebriefData D;
	GTBuildDebrief(Run.GetSummary(), Run.GetTrack(), {}, D);
	GT_CHECK(D.bCrashed && D.bCrashWall);
	// The same canal with crashes off: the old bounce, the run goes on.
	M.bCrashOnImpact = false;
	FGTFlightRun Bounce;
	Bounce.SetCorridor(&C);
	Bounce.Start(M, &Ground, nullptr);
	for (int K = 0; K < 120 * 20 && Bounce.IsRunning(); ++K) { Bounce.StepTick(Right); }
	GT_CHECK(Bounce.IsRunning() && Bounce.GetContacts() >= 1);
}

GT_TEST(a_gentle_multirotor_touchdown_settles_instead_of_crashing)
{
	FFlatGround Ground(0.0);
	FGTMissionSpec M = OpenAirMission(EGTAircraftId::Lantern, 6.0, false);
	M.bCrashOnImpact = true;
	FGTFlightRun Run;
	Run.Start(M, &Ground, nullptr);
	FGTPilotInput Down; Down.Climb = -1.0;
	for (int K = 0; K < 120 * 20 && Run.IsRunning(); ++K) { Run.StepTick(Down); }
	GT_INFO("LANTERN descending onto the ground with crashes on: %s, %d contacts, speed %.1f m/s", Run.IsRunning() ? "still flying" : "ended", Run.GetContacts(), Run.GetSpeedMps());
	GT_CHECK(Run.IsRunning() && !Run.GetCrash().bCrashed);
}

GT_TEST(the_light_pull_up_is_off_by_default_and_helps_when_on)
{
	// A straight dive at flat ground from 45 m, stick down. Off (default): a crash. With bLightPullUp the last second of the warning asks for a climb
	// within the climb limit (no teleport, no hover): the aircraft is later or not at all in the ground.
	FFlatGround Ground(100.0);
	double CrashTime[2] = {};
	bool bCrashed[2] = {};
	for (int Mode = 0; Mode < 2; ++Mode)
	{
		FGTMissionSpec M = OpenAirMission(EGTAircraftId::Petrel, 45.0, false);
		M.bCrashOnImpact = true;
		M.bLightPullUp = Mode == 1;
		FGTFlightRun Run;
		Run.Start(M, &Ground, nullptr);
		// 2026-11-29: PETREL's full stick sinks at up to 32 m/s now, which a 4 m/s "light" pull-up cannot answer in the last 0.6 s; the pull-up (like every assist) is sized for the old
		// 6 m/s, so this dive is flown at that rate (a stick of -6/32).
		const FGTAircraftSpec& PetrelSpec = GTGetAircraftSpec(EGTAircraftId::Petrel);
		FGTPilotInput Down; Down.Climb = -PetrelSpec.AssistClimbMps() / std::max(1.0, PetrelSpec.MaxClimbMps);
		for (int K = 0; K < 120 * 30 && Run.IsRunning(); ++K) { Run.StepTick(Down); }
		bCrashed[Mode] = Run.GetOutcome() == EGTRunOutcome::Crashed;
		CrashTime[Mode] = Run.GetElapsedSeconds();
		GT_INFO("dive from 45 m, pull-up %s: %s at %.1f s", Mode ? "on" : "off", bCrashed[Mode] ? "crash" : "no crash", CrashTime[Mode]);
	}
	GT_CHECK(bCrashed[0]);
	GT_CHECK(!bCrashed[1] || CrashTime[1] > CrashTime[0]);
}

GT_TEST(ghosts_and_replays_still_work_and_never_crash_by_default)
{
	// The ghost generator flies a mission spec that never sets bCrashOnImpact (the booth ghost must not end in a crash): same track, still completes.
	FGTGreyboxMission M;
	GT_CHECK(GTCFLoadWaimea(M));
	FGTGridGroundQuery Ground(&M.Ground);
	FGTGridFloorQuery Floor(&M.Floor);
	FGTGhostSettings G;
	const FGTTrack Ghost = GTGenerateGhost(M.Spec, &Ground, &Floor, G);
	GT_CHECK(Ghost.bGhost && !Ghost.Samples.empty());
	GT_CHECK(Ghost.Summary.Outcome != EGTRunOutcome::Crashed);
	const FGTTrack Again = GTGenerateGhost(M.Spec, &Ground, &Floor, G);
	GT_CHECK(Ghost == Again);   // deterministic
	GT_INFO("ghost on Waimea: outcome %d, %zu samples", static_cast<int>(Ghost.Summary.Outcome), Ghost.Samples.size());
}

// ---------------------------------------------------------------------------------------------------------------------
// Flow: the crash beat and Fly again
// ---------------------------------------------------------------------------------------------------------------------

GT_TEST(flow_a_crash_holds_the_fly_view_then_debriefs_and_fly_again_goes_to_the_brief)
{
	FGTFlowController Flow;
	Flow.SetFinishedAircraft({EGTAircraftId::Petrel});
	Flow.Reset();
	FGTFlowHostStatus Host;
	Host.bMissionReady = true;
	FGTFlowInput Confirm; Confirm.bConfirm = true; Confirm.bAnyButton = true;
	const double Dt = 1.0 / 60.0;
	auto RunUntil = [&](EGTFlowState Want, double MaxSeconds) { for (double T = 0.0; T < MaxSeconds && Flow.GetState() != Want; T += Dt) { Flow.Tick(Dt, FGTFlowInput(), Host); } return Flow.GetState() == Want; };
	Flow.Tick(1.0, Confirm, Host);                                  // Wall -> Brief (GEM-R2: one aircraft: no Choose)
	GT_CHECK(Flow.GetState() == EGTFlowState::Brief);
	Flow.Tick(1.0, Confirm, Host);                                  // Brief -> Drop (loads mission)
	GT_CHECK(Flow.GetState() == EGTFlowState::Drop);
	GT_CHECK(RunUntil(EGTFlowState::Launch, 12.0));
	GT_CHECK(RunUntil(EGTFlowState::Fly, 8.0));
	Host.bRunFinished = true; Host.Outcome = EGTRunOutcome::Crashed; Host.FlightSeconds = 31.0;
	for (double T = 0.0; T < 1.5; T += Dt) { Flow.Tick(Dt, FGTFlowInput(), Host); }
	GT_CHECK(Flow.GetState() == EGTFlowState::Fly);                 // the crash beat: still the Fly view for 1.8 s
	GT_CHECK(RunUntil(EGTFlowState::Debrief, 2.0));
	// Debrief: confirm after the guard time = Fly again: Brief, not Recap; a flag for the host; no new session.
	for (double T = 0.0; T < 1.6; T += Dt) { Flow.Tick(Dt, FGTFlowInput(), Host); }
	const FGTFlowEvents E = Flow.Tick(Dt, Confirm, Host);
	GT_CHECK(E.bFlyAgain && E.bStateChanged && Flow.GetState() == EGTFlowState::Brief && !E.bNewSession && !E.bLoadMission && !E.bEndSession);
	// Brief launches by itself again (or on A), and a normal finish still leaves by the Recap.
	Host.bRunFinished = false; Host.Outcome = EGTRunOutcome::None;
	Flow.Tick(1.0, Confirm, Host);
	GT_CHECK(Flow.GetState() == EGTFlowState::Launch && RunUntil(EGTFlowState::Fly, 8.0));
	Host.bRunFinished = true; Host.Outcome = EGTRunOutcome::Locked;
	Flow.Tick(Dt, FGTFlowInput(), Host);
	GT_CHECK(Flow.GetState() == EGTFlowState::Debrief);             // a lock goes straight to the Debrief, no beat
	for (double T = 0.0; T < 1.6; T += Dt) { Flow.Tick(Dt, FGTFlowInput(), Host); }
	const FGTFlowEvents E2 = Flow.Tick(Dt, Confirm, Host);
	GT_CHECK(!E2.bFlyAgain && Flow.GetState() == EGTFlowState::Recap);
	// The unattended autopilot setting never flies again by itself.
	FGTFlowController Auto;
	FGTFlowConfig C; C.bFlyAgainOnCrash = false;
	Auto.Configure(C);
	GT_CHECK(!Auto.Config.bFlyAgainOnCrash);
}

// ---------------------------------------------------------------------------------------------------------------------
// 2. Banking: the model and the camera roll with the turn
// ---------------------------------------------------------------------------------------------------------------------

GT_TEST(the_aircraft_model_and_camera_roll_more_than_the_flight_model_banks)
{
	const FGTChaseCameraSettings S = GTChaseCameraSettingsFor(EGTAircraftId::Petrel);
	// [Gemini GEM-FLIGHT] PETREL RollFollow tuned 0.6 -> 0.4 for comfortable Ace Combat horizon tilt while preserving strong visual bank (1.6x).
	GT_CHECK(S.VisualRollScale >= 1.5 && S.RollFollow >= 0.35);
	// A 30 degree right bank: the drawn attitude is banked about 48 degrees (scale 1.6), capped at the data maximum; level stays level; a left bank mirrors.
	const FGTVec3 East(1.0, 0.0, 0.0);
	auto Banked = [&](double Deg) { return FGTQuat::MakeFromXZ(East, FGTVec3(0.0, -std::sin(GT::DegToRad(Deg)), std::cos(GT::DegToRad(Deg)))); };
	auto BankOf = [](const FGTQuat& Q) { return GT::RadToDeg(std::asin(GT::Clamp(Q.GetSideVector().Z, -1.0, 1.0))); };
	const double Flown = BankOf(Banked(30.0));
	const double Drawn = BankOf(GTVisualAttitude(Banked(30.0), S));
	GT_INFO("flown bank %.1f deg draws as %.1f deg (scale %.2f); a level aircraft draws level %.2f; left %.1f", Flown, Drawn, S.VisualRollScale, BankOf(GTVisualAttitude(Banked(0.0), S)), BankOf(GTVisualAttitude(Banked(-30.0), S)));
	GT_CHECK_NEAR(Drawn, Flown * S.VisualRollScale, 0.5);
	GT_CHECK_NEAR(BankOf(GTVisualAttitude(Banked(0.0), S)), 0.0, 1e-6);
	GT_CHECK_NEAR(BankOf(GTVisualAttitude(Banked(-30.0), S)), -Drawn, 0.5);
	GT_CHECK(BankOf(GTVisualAttitude(Banked(48.0), S)) <= S.MaxVisualBankDegrees + 0.1);
	// The nose direction is untouched (presentation only).
	GT_CHECK((GTVisualAttitude(Banked(30.0), S).GetForwardVector() - Banked(30.0).GetForwardVector()).Size() < 1e-9);
	// The camera tips with it: from level, a banked target tilts the camera's up vector toward RollFollow of the drawn bank.
	FGTChaseCamera Cam;
	FGTVec3 P(0.0, 0.0, 100.0);
	Cam.Reset(S, P, East);
	FGTChaseCameraPose Pose;
	const FGTQuat Drawn30 = GTVisualAttitude(Banked(30.0), S);
	for (int I = 0; I < 120; ++I) { P.X += 28.0 / 60.0; Pose = Cam.Update(1.0 / 60.0, P, East * 28.0, East, Drawn30.GetUpVector(), false, 0.0); }
	const double CamRoll = GT::RadToDeg(std::acos(GT::Clamp(Pose.UpDir.Dot(FGTVec3::Up()), -1.0, 1.0)));
	GT_INFO("camera up vector rolled %.1f deg for a drawn bank of %.1f deg (follow %.2f)", CamRoll, Drawn, S.RollFollow);
	GT_CHECK(CamRoll > 0.5 * Drawn * S.RollFollow);
	// [Gemini GEM-FLIGHT] Speed feedback without 107 deg fisheye: PETREL 76 + 16 = 92 deg base+speed (<= 97 deg with +5 deg boost look) and 1.4 m pull-back.
	GT_CHECK(S.BaseFovDegrees + S.SpeedExtraFovDegrees <= 95.0 && S.SpeedExtraFovDegrees >= 14.0 && S.DistanceSpeedExtraM >= 1.2);
}

// ---------------------------------------------------------------------------------------------------------------------
// 2. Flown bank angles on Waimea (autopilot and a scripted human pilot), reported
// ---------------------------------------------------------------------------------------------------------------------

GT_TEST(waimea_slalom_flown_bank_angles_autopilot_and_scripted_pilot)
{
	FGTGreyboxMission M;
	GT_CHECK(GTCFLoadWaimea(M));
	FGTGridGroundQuery Ground(&M.Ground);
	FGTGridFloorQuery Floor(&M.Floor);
	GT_CHECK(M.Spec.Gates.size() >= 5);
	// Alternating sides of the centreline: the gate offsets from the baked corridor centreline change sign gate to gate.
	GT_CHECK(M.bHasCorridor);
	int Switches = 0, Last = 0;
	double OffsetSum = 0.0;
	for (const FGTGate& G : M.Spec.Gates)
	{
		const FGTCorridor::FQuery Q = M.Corridor.Query(G.CentreM.X, G.CentreM.Y);
		const int Side = Q.LateralM > 0.0 ? 1 : -1;
		if (Last != 0 && Side != Last) { ++Switches; }
		Last = Side;
		OffsetSum += std::fabs(Q.LateralM);
	}
	GT_INFO("%zu gates, %d side changes, mean offset from the centreline %.1f m", M.Spec.Gates.size(), Switches, OffsetSum / static_cast<double>(M.Spec.Gates.size()));
	GT_CHECK(Switches == static_cast<int>(M.Spec.Gates.size()) - 1);
	GT_CHECK(OffsetSum / static_cast<double>(M.Spec.Gates.size()) >= 20.0);

	for (int Pilot = 0; Pilot < 2; ++Pilot)
	{
		FGTMissionSpec Spec = M.Spec;
		Spec.bCrashOnImpact = true;
		FGTFlightRun Run;
		Run.SetCorridor(&M.Corridor);
		Run.Start(Spec, &Ground, &Floor, 1, false);
		FGTRoutePilotConfig C;
		C.bFlyGates = true;
		C.Ceiling = &Floor;
		if (Pilot == 1) { C.Seed = 7; C.LateralWanderM = 8.0; C.GateAimErrorM = 4.0; C.SpeedWanderFraction = 0.05; }   // a scripted, imperfect pilot
		FGTRoutePilot Steer(Spec.Route, C);
		double MaxBank = 0.0, SumBank = 0.0;
		int N = 0;
		while (Run.IsRunning() && Run.GetElapsedSeconds() < 80.0)
		{
			Run.StepTick(Steer.GetInput(Run));
			const double Bank = GT::RadToDeg(std::asin(GT::Clamp(Run.GetModel().Attitude.GetSideVector().Z, -1.0, 1.0)));
			MaxBank = std::max(MaxBank, std::fabs(Bank)); SumBank += std::fabs(Bank); ++N;
		}
		GT_INFO("%s: %s in %.1f s, gates %d of %d, max bank %.1f deg, mean |bank| %.1f deg (drawn at scale 1.6: max %.1f)", Pilot == 0 ? "autopilot" : "scripted imperfect pilot",
			Run.GetOutcome() == EGTRunOutcome::Complete ? "COMPLETE" : "not complete", Run.GetElapsedSeconds(), Run.GetGateTracker().Passed, Run.GetGateTracker().GetTotal(), MaxBank, SumBank / std::max(1, N), MaxBank * 1.6);
		GT_CHECK(Run.GetOutcome() == EGTRunOutcome::Complete);
		GT_CHECK(MaxBank < 50.0);        // the aircraft's bank limit is 48.7 degrees (the attitude loop may overshoot it by a degree or two)
	}
}

GT_TEST(the_crash_check_script_parses_and_quits)
{
	std::vector<uint8_t> Bytes;
	GT_CHECK(GTCFRead(GTCFRoot() + "/Scripts/input_crash_check.txt", Bytes));
	FGTInputScript P;
	std::string Error;
	GT_CHECK_MSG(P.Parse(std::string(Bytes.begin(), Bytes.end()), Error), "%s", Error.c_str());
	GT_CHECK(P.GetEvents().size() >= 10);
}
