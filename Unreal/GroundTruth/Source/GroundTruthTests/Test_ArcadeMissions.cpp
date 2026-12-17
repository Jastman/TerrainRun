// TERRAIN RUN ARCADE, longer missions (ARCADE.md feature 8, 2026-12-07): the mid-run checkpoints and their countdown clock in the flight core (Flight/GTMission.h
// FGTCheckpoint, FGTFlightRun), the long missions' overlay file and its hook (Arcade/GTArcadeMissions.h, Greybox/GTGreyboxMission.h GTMissionsDocumentHook), and the
// four long missions themselves through the REAL loader, flown by the game's own scripted pilot. Plain C++.
#include <cmath>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "Arcade/GTArcadeGuest.h"
#include "Arcade/GTArcadeMissions.h"
#include "Arcade/GTArcadeNightjar.h"
#include "Arcade/GTArcadeVersus.h"
#include "Arcade/GTArcadePowerUps.h"
#include "Flight/GTFlightRun.h"
#include "Flight/GTRoutePilot.h"
#include "Flow/GTDebriefBuilder.h"
#include "GTTestHarness.h"
#include "Greybox/GTGreyboxMission.h"
#include "Scoring/GTScoring.h"

namespace
{
	std::string GTAMRoot()
	{
		std::string Here = __FILE__;
		const size_t Slash = Here.find_last_of("/\\");
		return (Slash == std::string::npos ? std::string(".") : Here.substr(0, Slash)) + "/../..";
	}

	bool GTAMReadBytes(const std::string& Path, std::vector<uint8_t>& Out)
	{
		std::ifstream In(Path, std::ios::binary);
		if (!In) { return false; }
		Out.assign(std::istreambuf_iterator<char>(In), std::istreambuf_iterator<char>());
		return true;
	}

	std::string GTAMText(const std::string& Relative)
	{
		std::vector<uint8_t> Bytes;
		GTAMReadBytes(GTAMRoot() + "/" + Relative, Bytes);
		return std::string(Bytes.begin(), Bytes.end());
	}

	FGTReadProjectFile GTAMReader()
	{
		const std::string Root = GTAMRoot();
		return [Root](const std::string& Relative, std::vector<uint8_t>& Out) { return GTAMReadBytes(Root + "/" + Relative, Out); };
	}

	/** Installs the long missions for one test and takes them out again, whatever the test does. */
	struct FGTAMOverlay
	{
		bool bOk = false;
		std::string Error;
		int Count = 0;
		FGTAMOverlay() { bOk = GTArcade::InstallMissionOverlay(GTAMText(GTArcade::kMissionOverlayFile), Error, &Count); }
		~FGTAMOverlay() { GTArcade::RemoveMissionOverlay(); }
	};

	struct FGTAMLong
	{
		const char* Aircraft;
		const char* Id;
		double MinLengthM, MaxLengthM;
	};
	const FGTAMLong GTAMMissions[] = {
		// 2026-12-15 (Jake: single-player missions feel too long, the average should be about 2 minutes): the overlay routes are the LAST ~105 s of the bakes (Scripts/world_gen_missions.py
		// target_s), so the start is closer to the finale. The old lengths were 3095 / 3315 / 7591 / 48757 m (4 to 5.5 minutes).
		{"LANTERN", "real_lantern_manhattan", 950.0, 1250.0},
		{"LANTERN", "real_lantern_zion", 850.0, 1150.0},
		{"PETREL", "vr_petrel_kauai_waimea", 2700.0, 3500.0},
		{"HALCYON", "real_halcyon_lauterbrunnen", 16000.0, 21000.0},
	};

	double GTAMRouteLength(const std::vector<FGTRoutePoint>& Route)
	{
		double Sum = 0.0;
		for (size_t I = 1; I < Route.size(); ++I) { Sum += std::hypot(Route[I].EastM - Route[I - 1].EastM, Route[I].NorthM - Route[I - 1].NorthM); }
		return Sum;
	}

	/** A straight run north in open air (no ground): PETREL covers a kilometre in about 36 s. */
	FGTMissionSpec GTAMStraight()
	{
		FGTMissionSpec M;
		M.MissionId = "arcade_checkpoints";
		M.Aircraft = EGTAircraftId::Petrel;
		M.StartAglM = 100.0;
		M.GoalEastM = 0.0;
		M.GoalNorthM = 3000.0;
		M.GoalRadiusM = 60.0;
		M.Route = {{0.0, 0.0}, {0.0, 3000.0}, {0.0, 6000.0}};
		M.RunLimitSeconds = 200.0;
		return M;
	}

	FGTRunSummary GTAMFly(const FGTMissionSpec& M, FGTFlightRun& Run)
	{
		Run.Start(M, nullptr, nullptr, 1, false);
		FGTRoutePilot Pilot(M.Route, FGTRoutePilotConfig());
		while (Run.IsRunning()) { Run.StepTick(Pilot.GetInput(Run)); }
		return Run.GetSummary();
	}
}

GT_TEST(arcade_checkpoints_pay_their_time_into_the_clock_and_the_run_completes)
{
	FGTMissionSpec M = GTAMStraight();
	M.ClockSeconds = 45.0;                                   // not enough for the 3 km (about 107 s) without the bonuses
	M.Checkpoints.resize(2);
	M.Checkpoints[0].NorthM = 1000.0; M.Checkpoints[0].RadiusM = 100.0; M.Checkpoints[0].BonusSeconds = 40.0;
	M.Checkpoints[1].NorthM = 2000.0; M.Checkpoints[1].RadiusM = 100.0; M.Checkpoints[1].BonusSeconds = 50.0;
	FGTFlightRun Run;
	Run.Start(M, nullptr, nullptr, 1, false);
	GT_CHECK(Run.HasClock());
	GT_CHECK(!Run.IsGoalArmed());
	GT_CHECK_EQ(Run.GetCheckpointCount(), 2);
	GT_CHECK_NEAR(Run.GetClockRemainingSeconds(), 45.0, 1e-9);
	GT_CHECK_NEAR(Run.GetLastCheckpointSeconds(), -1.0, 1e-9);
	FGTRoutePilot Pilot(M.Route, FGTRoutePilotConfig());
	double FirstAt = -1.0, SecondAt = -1.0;
	while (Run.IsRunning())
	{
		Run.StepTick(Pilot.GetInput(Run));
		if (FirstAt < 0.0 && Run.GetCheckpointsPassed() == 1)
		{
			FirstAt = Run.GetElapsedSeconds();
			GT_CHECK_NEAR(Run.GetClockLimitSeconds(), 85.0, 1e-9);
			GT_CHECK_NEAR(Run.GetLastCheckpointBonusSeconds(), 40.0, 1e-9);
			GT_CHECK_NEAR(Run.GetLastCheckpointSeconds(), FirstAt, 1e-9);
			GT_CHECK(!Run.IsGoalArmed());
		}
		if (SecondAt < 0.0 && Run.GetCheckpointsPassed() == 2) { SecondAt = Run.GetElapsedSeconds(); GT_CHECK(Run.IsGoalArmed()); GT_CHECK_NEAR(Run.GetClockLimitSeconds(), 135.0, 1e-9); }
	}
	GT_INFO("checkpoints at %.1f and %.1f s, finished %s at %.1f s", FirstAt, SecondAt, GTOutcomeText(Run.GetOutcome()), Run.GetElapsedSeconds());
	GT_CHECK(FirstAt > 25.0 && FirstAt < 45.0);
	GT_CHECK(SecondAt > FirstAt + 25.0 && SecondAt < 85.0);
	GT_CHECK(Run.GetOutcome() == EGTRunOutcome::Complete);
	GT_CHECK(Run.GetElapsedSeconds() > 45.0);                // it outlived the start clock: the bonuses were needed
}

GT_TEST(arcade_checkpoints_missed_mean_the_clock_runs_out_and_the_goal_never_counts)
{
	// Off the line: never passed. With a clock the run times out when the START clock is gone, long before the goal.
	FGTMissionSpec M = GTAMStraight();
	M.ClockSeconds = 45.0;
	M.Gates.resize(1);
	M.Gates[0].CentreM = FGTVec3(0.0, 500.0, 100.0);
	M.Gates[0].RadiusM = 60.0;
	M.Gates[0].Forward = FGTVec3(0.0, 1.0, 0.0);
	M.Checkpoints.resize(1);
	M.Checkpoints[0].EastM = 600.0; M.Checkpoints[0].NorthM = 1000.0; M.Checkpoints[0].RadiusM = 100.0; M.Checkpoints[0].BonusSeconds = 100.0;
	FGTFlightRun Run;
	FGTRunSummary S = GTAMFly(M, Run);
	GT_CHECK(S.Outcome == EGTRunOutcome::TimedOut);
	GT_CHECK_NEAR(S.FlightSeconds, 45.0, 0.02);
	GT_CHECK_EQ(Run.GetCheckpointsPassed(), 0);
	GT_CHECK_EQ(S.GatesPassed, 1);
	const int GatePoints = Run.GetGateTracker().LinePoints;
	GT_CHECK(GatePoints > 0);
	FGTDebriefData Debrief;
	GTBuildDebrief(S, Run.GetTrack(), {}, Debrief);
	GT_CHECK_EQ(Debrief.ScorePoints, GatePoints);
	GT_CHECK_EQ(Debrief.LinePoints, GatePoints);
	GT_CHECK(Debrief.ScoreGrade.empty() && Debrief.CompletionPoints == 0);
	// Without a clock the same miss still keeps the goal shut: the aircraft flies through the goal circle and the run only ends at its hard limit.
	M.ClockSeconds = 0.0;
	S = GTAMFly(M, Run);
	GT_CHECK(!Run.HasClock());
	GT_CHECK_NEAR(Run.GetClockRemainingSeconds(), 0.0, 1e-12);
	GT_CHECK(S.Outcome == EGTRunOutcome::TimedOut);
	GT_CHECK_NEAR(S.FlightSeconds, 200.0, 0.02);
	// Order: only the NEXT checkpoint is live. Listed far then near, the near one is flown through first and does not count; the far one does, and then the near one is behind.
	M.Checkpoints.resize(2);
	M.Checkpoints[0] = FGTCheckpoint(); M.Checkpoints[0].NorthM = 2000.0; M.Checkpoints[0].RadiusM = 100.0;
	M.Checkpoints[1] = FGTCheckpoint(); M.Checkpoints[1].NorthM = 1000.0; M.Checkpoints[1].RadiusM = 100.0;
	S = GTAMFly(M, Run);
	GT_CHECK_EQ(Run.GetCheckpointsPassed(), 1);
	GT_CHECK(S.Outcome == EGTRunOutcome::TimedOut);
}

GT_TEST(arcade_checkpoints_absent_leave_a_mission_exactly_as_it_was)
{
	const FGTMissionSpec M = GTAMStraight();
	FGTFlightRun A;
	const FGTRunSummary Plain = GTAMFly(M, A);
	GT_CHECK(Plain.Outcome == EGTRunOutcome::Complete);
	GT_CHECK(A.IsGoalArmed() && !A.HasClock());
	GT_CHECK_EQ(A.GetCheckpointCount(), 0);
	// The same flight with checkpoints on the line and a generous clock ends on the same tick at the same place: checkpoints never touch the flight itself.
	FGTMissionSpec C = M;
	C.ClockSeconds = 150.0;
	C.Checkpoints.resize(1);
	C.Checkpoints[0].NorthM = 1500.0; C.Checkpoints[0].RadiusM = 80.0; C.Checkpoints[0].BonusSeconds = 10.0;
	FGTFlightRun B;
	const FGTRunSummary With = GTAMFly(C, B);
	GT_CHECK(With.Outcome == EGTRunOutcome::Complete);
	GT_CHECK_EQ(A.GetTickIndex(), B.GetTickIndex());
	GT_CHECK_NEAR(A.GetPositionM().Y, B.GetPositionM().Y, 1e-12);
	GT_CHECK_NEAR(Plain.DistanceFlownM, With.DistanceFlownM, 1e-9);
}

GT_TEST(arcade_missions_overlay_replaces_the_booth_entries_in_place_and_only_those)
{
	const std::string BoothText = GTAMText("Config/missions.json");
	FGTJsonValue Booth, Overlay;
	std::string Error;
	GT_CHECK_MSG(GTParseJson(BoothText, Booth, Error), "%s", Error.c_str());
	GT_CHECK_MSG(GTParseJson(GTAMText(GTArcade::kMissionOverlayFile), Overlay, Error), "%s (run Scripts/world_gen_missions.py --arcade --write)", Error.c_str());
	GT_CHECK_EQ(GTArcade::MissionOverlayCount(Overlay), 4);
	// The booth document is not an overlay, and it is left alone when offered as one.
	FGTJsonValue Copy = Booth;
	GT_CHECK_EQ(GTArcade::ApplyMissionOverlay(Copy, Booth), -1);
	GT_CHECK_EQ(GTArcade::MissionOverlayCount(Booth), -1);
	std::vector<FGTMissionListing> Before, After;
	GT_CHECK(GTListGreyboxMissions(BoothText, Before, Error));
	{
		const FGTAMOverlay Long;
		GT_CHECK_MSG(Long.bOk, "%s", Long.Error.c_str());
		GT_CHECK_EQ(Long.Count, 4);
		GT_CHECK(GTListGreyboxMissions(BoothText, After, Error));
	}
	GT_CHECK_EQ(GTArcade::ApplyMissionOverlay(Copy, Overlay), 4);
	// Same missions, same order, same aircraft: the Choose list and the first-mission-of-an-aircraft rule do not move.
	GT_CHECK_EQ(Before.size(), After.size());
	for (size_t I = 0; I < Before.size() && I < After.size(); ++I)
	{
		GT_CHECK_MSG(Before[I].MissionId == After[I].MissionId && Before[I].AircraftId == After[I].AircraftId, "%s / %s", Before[I].MissionId.c_str(), After[I].MissionId.c_str());
	}
	// The hook is gone again: the booth's missions are what a reader gets.
	FGTGreyboxMission M;
	GT_CHECK_MSG(GTLoadGreyboxMission(BoothText, GTAMReader(), "PETREL", "vr_petrel_kauai_waimea", M, Error), "%s", Error.c_str());
	GT_CHECK(GTAMRouteLength(M.Spec.Route) < 1500.0);
	GT_CHECK(M.Spec.Checkpoints.empty() && M.Spec.ClockSeconds == 0.0);
}

GT_TEST(arcade_missions_neutral_launch_has_clearance_for_both_pilots)
{
	FGTAMOverlay Overlay;
	GT_CHECK_MSG(Overlay.bOk, "%s", Overlay.Error.c_str());
	const std::string Config = GTAMText("Config/missions.json");
	std::vector<FGTMissionListing> Missions;
	std::string Error;
	if (!GTListGreyboxMissions(Config, Missions, Error))
	{
		GT_CHECK_MSG(false, "%s", Error.c_str());
		return;
	}
	const auto Check = [&](const char* Aircraft, const char* Id)
	{
		FGTGreyboxMission M;
		std::string LoadError;
		if (!GTLoadGreyboxMission(Config, GTAMReader(), Aircraft, Id, M, LoadError))
		{
			GT_CHECK_MSG(false, "%s: %s", Id, LoadError.c_str());
			return;
		}
		GTArcade::ApplyGuestAircraft(Aircraft, M.MissionId, M.Spec.Aircraft, M.AircraftTuning, M.bHasAircraftTuning);
		GT_CHECK_MSG(std::string(GTAircraftName(M.Spec.Aircraft)) == Aircraft, "%s: expected %s at launch", Id, Aircraft);
		FGTGridGroundQuery Ground(&M.Ground);
		FGTMissionSpec Spec = M.Spec;
		Spec.bCrashOnImpact = true;
		Spec.bSkim = true;
		const FGTAircraftSpec* Override = M.GetSpecOverride();
		const auto& Plane = Override ? *Override : GTGetAircraftSpec(Spec.Aircraft);
		for (int Pilot = 0; Pilot < 2; ++Pilot)
		{
			if (Pilot == 1)
			{
				const FGTVec3 Offset = GTArcade::Versus::StartRight(Spec.StartHeadingRadians)
					* GTArcade::Versus::StartSpacingM(Plane.GetHullRadiusM());
				Spec.StartEastM += Offset.X;
				Spec.StartNorthM += Offset.Y;
			}
			FGTFlightRun Run;
			Run.SetCorridor(M.bHasCorridor ? &M.Corridor : nullptr);
			Run.Start(Spec, &Ground, nullptr, Pilot == 1 ? 7u : 1u, false, Override);   // Arcade ships with radar rules off.
			Run.SetRespawnOnCrash(Pilot == 1);
			FGTPilotInput Neutral;
			Neutral.bAbsoluteThrottle = Plane.IsFixedWing();
			const bool bLauterbrunnen = M.MissionId == "real_halcyon_lauterbrunnen" || M.MissionId == GTArcade::kNightjarMissionId;
			const double Seconds = bLauterbrunnen ? 15.0 : 5.0;   // Include the reported t=0:11 Lauterbrunnen impact.
			const int Ticks = static_cast<int>(std::ceil(Seconds / FGTFlightRun::StepSeconds));
			for (int Tick = 0; Tick < Ticks; ++Tick)
			{
				Run.StepTick(Neutral);
				double Agl = 0.0;
				const bool bClear = Run.GetAglM(Agl) && Agl > Plane.GetHullRadiusM() && Run.IsRunning()
					&& Run.GetCrashCount() == 0 && Run.GetContacts() == 0 && !Run.GetImpactWarning().bActive;
				if (!bClear)
				{
					GT_CHECK_MSG(bClear, "%s / %s pilot %d at %.2f s: AGL %.1f, %d contacts, warning %d",
						Id, Aircraft, Pilot + 1, Run.GetElapsedSeconds(), Agl, Run.GetContacts(), Run.GetImpactWarning().bActive);
					break;
				}
			}
			GT_CHECK_MSG(Run.GetElapsedSeconds() >= Seconds, "%s / %s pilot %d stopped early", Id, Aircraft, Pilot + 1);
		}
	};
	for (const FGTMissionListing& Entry : Missions)
	{
		if (!Entry.bSynthetic && Entry.Status != "candidate") { Check(Entry.AircraftId.c_str(), Entry.MissionId.c_str()); }
	}
	for (int I = 0; I < GTArcade::kGuestCount; ++I)
	{
		const auto& Guest = GTArcade::GuestFlight(I);
		Check(GTAircraftName(Guest.Aircraft), Guest.HostMissionId);
	}
}

GT_TEST(arcade_powerups_clear_the_baked_surfaces_on_arcade_routes)
{
	namespace PU = GTArcade::PowerUps;
	const std::string BoothText = GTAMText("Config/missions.json");
	const FGTAMOverlay Overlay;
	GT_CHECK_MSG(Overlay.bOk, "%s", Overlay.Error.c_str());
	for (const FGTAMLong& Entry : GTAMMissions)
	{
		FGTGreyboxMission Mission;
		std::string Error;
		GT_CHECK_MSG(GTLoadGreyboxMission(BoothText, GTAMReader(), Entry.Aircraft, Entry.Id, Mission, Error), "%s: %s", Entry.Id, Error.c_str());
		const auto Pickups = PU::Layout(Mission.Spec.Gates, Mission.Ground);
		GT_CHECK_MSG(!Pickups.empty(), "%s", Entry.Id);
		for (const PU::FPickup& Pickup : Pickups)
		{
			const FGTVec3& Centre = Pickup.CentreM;
			for (double E = -PU::kPickupRadiusM; E <= PU::kPickupRadiusM; E += 1.0)
			{
				for (double N = -PU::kPickupRadiusM; N <= PU::kPickupRadiusM; N += 1.0)
				{
					double SurfaceM;
					GT_CHECK_MSG(Mission.Ground.Sample(Centre.X + E, Centre.Y + N, SurfaceM)
						&& SurfaceM <= Centre.Z - PU::kPickupRadiusM - PU::kSurfaceMarginM + 1e-9, "%s", Entry.Id);
				}
			}
		}
	}
}

GT_TEST(arcade_missions_each_long_mission_loads_with_gates_checkpoints_and_a_clock)
{
	const std::string BoothText = GTAMText("Config/missions.json");
	for (const FGTAMLong& E : GTAMMissions)
	{
		std::string Error;
		FGTGreyboxMission Booth, Long;
		GT_CHECK_MSG(GTLoadGreyboxMission(BoothText, GTAMReader(), E.Aircraft, E.Id, Booth, Error), "%s: %s", E.Id, Error.c_str());
		{
			const FGTAMOverlay Overlay;
			GT_CHECK_MSG(Overlay.bOk, "%s", Overlay.Error.c_str());
			GT_CHECK_MSG(GTLoadGreyboxMission(BoothText, GTAMReader(), E.Aircraft, E.Id, Long, Error), "%s: %s", E.Id, Error.c_str());
		}
		const FGTMissionSpec& S = Long.Spec;
		const double Length = GTAMRouteLength(S.Route);
		double Bonus = 0.0;
		for (const FGTCheckpoint& C : S.Checkpoints) { Bonus += C.BonusSeconds; }
		GT_INFO("%s: %.0f m (booth %.0f), par %.1f s (booth %.1f), clock %.0f s + %.0f s in %d checkpoints = limit %.0f s, %d gates (booth %d)", E.Id, Length,
			GTAMRouteLength(Booth.Spec.Route), S.ParSeconds, Booth.Spec.ParSeconds, S.ClockSeconds, Bonus, static_cast<int>(S.Checkpoints.size()), S.RunLimitSeconds,
			static_cast<int>(S.Gates.size()), static_cast<int>(Booth.Spec.Gates.size()));
		GT_CHECK_MSG(Length >= E.MinLengthM && Length <= E.MaxLengthM, "%s: %.0f m", E.Id, Length);
		GT_CHECK(S.Aircraft == Booth.Spec.Aircraft && S.MissionId == Booth.Spec.MissionId);
		GT_CHECK(S.GoalRadiusM == Booth.Spec.GoalRadiusM);
		GT_CHECK(Long.bHasRelay && Booth.bHasRelay);
		GT_CHECK(Long.bHasCorridor == Booth.bHasCorridor);
		// The finale does not move: the long route ends on the goal, and the goal's ground is the booth goal's ground (the same place in another bake).
		GT_CHECK_NEAR(S.Route.back().EastM, S.GoalEastM, 0.2);
		GT_CHECK_NEAR(S.Route.back().NorthM, S.GoalNorthM, 0.2);
		double GroundLong = 0.0, GroundBooth = 0.0;
		GT_CHECK(Long.Ground.Sample(S.GoalEastM, S.GoalNorthM, GroundLong) && Booth.Ground.Sample(Booth.Spec.GoalEastM, Booth.Spec.GoalNorthM, GroundBooth));
		GT_CHECK_MSG(std::fabs(GroundLong - GroundBooth) < 3.0, "%s: goal ground %.2f against the booth's %.2f", E.Id, GroundLong, GroundBooth);
		// More gates than the booth, a clock, checkpoints in route order with a bonus each, and the hard limit is the clock plus every bonus.
		GT_CHECK(S.Gates.size() >= 8);
		GT_CHECK(S.ClockSeconds > 60.0);
		GT_CHECK(S.Checkpoints.size() >= 1);
		GT_CHECK_NEAR(S.RunLimitSeconds, S.ClockSeconds + Bonus, 0.5);
		GT_CHECK(S.RunLimitSeconds > 120.0 && S.RunLimitSeconds < 300.0);
		GT_CHECK(S.ParSeconds > 80.0 && S.ParSeconds < 150.0);   // no mission over about 2:30 at the slowest aircraft's pace
		for (size_t I = 0; I < S.Checkpoints.size(); ++I)
		{
			const FGTCheckpoint& C = S.Checkpoints[I];
			GT_CHECK(C.BonusSeconds > 30.0 && C.RadiusM >= 50.0);
			GT_CHECK(I == 0 || C.SM > S.Checkpoints[I - 1].SM + 0.1 * Length);
			GT_CHECK(C.SM > 0.1 * Length && C.SM < 0.93 * Length);
			GT_CHECK_MSG(C.GateIndex >= 0 && C.GateIndex < static_cast<int>(S.Gates.size()), "%s: checkpoint %d has no gate", E.Id, static_cast<int>(I) + 1);
			if (C.GateIndex >= 0 && C.GateIndex < static_cast<int>(S.Gates.size()))
			{
				const FGTGate& G = S.Gates[static_cast<size_t>(C.GateIndex)];
				GT_CHECK_MSG(std::hypot(G.CentreM.X - C.EastM, G.CentreM.Y - C.NorthM) < 0.5 * C.RadiusM, "%s: checkpoint %d is not at its gate", E.Id, static_cast<int>(I) + 1);
			}
			// Far from the goal, so the goal circle and a checkpoint never overlap.
			GT_CHECK(std::hypot(C.EastM - S.GoalEastM, C.NorthM - S.GoalNorthM) > C.RadiusM + S.GoalRadiusM);
		}
	}
}

// The game's own unattended pilot (GTFlowDirector: 20 m height hint, the gates, the radar floor as its ceiling), crashes on, radar rules off as in the packaged build: at
// cruise (-GTAutopilotSpeed=1.0) and at its default speed (gt.Flow.AutopilotSpeed 1.5: the Wall's idle flight and the unattended soak, which boosts wherever the route is
// not about to turn sharply and may go wide of a gate). It must finish every long mission, through every checkpoint, inside the clock: in about four to six minutes at
// cruise, a little under four at the default (the scripted copters keep their course pace in both cases).
GT_TEST(arcade_missions_the_flow_autopilot_at_cruise_and_at_its_default_speed_completes_each_long_mission)
{
	const std::string BoothText = GTAMText("Config/missions.json");
	for (const FGTAMLong& E : GTAMMissions)
	{
		std::string Error;
		FGTGreyboxMission M;
		{
			const FGTAMOverlay Overlay;
			GT_CHECK_MSG(Overlay.bOk, "%s", Overlay.Error.c_str());
			GT_CHECK_MSG(GTLoadGreyboxMission(BoothText, GTAMReader(), E.Aircraft, E.Id, M, Error), "%s: %s", E.Id, Error.c_str());
		}
		FGTGridGroundQuery Ground(&M.Ground);
		FGTGridFloorQuery Floor(&M.Floor);
		FGTMissionSpec Spec = M.Spec;
		Spec.bCrashOnImpact = true;
		for (const double Fraction : {1.0, 1.5})
		{
			FGTFlightRun Run;
			Run.SetCorridor(M.bHasCorridor ? &M.Corridor : nullptr);
			Run.Start(Spec, &Ground, nullptr, 1, false);
			FGTRoutePilotConfig C;
			C.PreferredAglM = 20.0;
			C.SpeedFraction = Fraction;
			C.bFlyGates = true;
			C.Ceiling = &Floor;
			GTArcade::TuneRoutePilotFor(Spec.Aircraft, C);
			FGTRoutePilot Pilot(Spec.Route, C);
			double LeastClock = 1.e9;
			while (Run.IsRunning())
			{
				Run.StepTick(Pilot.GetInput(Run));
				LeastClock = std::min(LeastClock, Run.GetClockRemainingSeconds());
			}
			const FGTRunSummary S = Run.GetSummary();
			const FGTRunScore Score = GTScoreRun(S);
			GT_INFO("%s autopilot at %.1f x cruise: %s in %.1f s (%.2f min), par %.1f s, gates %d of %d, checkpoints %d of %d, least clock %.1f s, %.0f m flown, score %d of %d", E.Id,
				Fraction, GTOutcomeText(S.Outcome), S.FlightSeconds, S.FlightSeconds / 60.0, S.ParSeconds, S.GatesPassed, S.GatesTotal, Run.GetCheckpointsPassed(),
				Run.GetCheckpointCount(), LeastClock, S.DistanceFlownM, static_cast<int>(Score.Points), static_cast<int>(Score.MaxPoints));
			if (S.Outcome == EGTRunOutcome::Crashed)
			{
				const FGTCrashInfo& Crash = Run.GetCrash();
				GT_INFO("  crashed at %.1f s (%.0f, %.0f) alt %.0f agl %.1f wall %d, next gate %d", Crash.TimeSeconds, Crash.EastM, Crash.NorthM, Crash.AltitudeM, Crash.AglM, Crash.bWall ? 1 : 0,
					Run.GetGateTracker().GetNextOpen());
			}
			GT_CHECK_MSG(S.Outcome == EGTRunOutcome::Complete, "%s at %.1f x: %s", E.Id, Fraction, GTOutcomeText(S.Outcome));
			GT_CHECK_EQ(Run.GetCheckpointsPassed(), Run.GetCheckpointCount());
			GT_CHECK_MSG(S.GatesPassed * 100 >= S.GatesTotal * (Fraction > 1.0 ? 75 : 85), "%s at %.1f x: %d of %d gates", E.Id, Fraction, S.GatesPassed, S.GatesTotal);
			if (Run.GetSpec().HasMultirotorBoost()) { GT_CHECK(S.FlightSeconds < S.ParSeconds); }
			GT_CHECK_MSG(S.FlightSeconds >= 55.0 && S.FlightSeconds <= 150.0, "%s at %.1f x: %.1f s", E.Id, Fraction, S.FlightSeconds);
			GT_CHECK_MSG(LeastClock > 15.0, "%s at %.1f x: the clock came down to %.1f s", E.Id, Fraction, LeastClock);
		}
	}
}

// The clock is laid out for a pilot at the mission's pace (Scripts/world_gen_missions.py ARCADE_MISSIONS pace_mps: LANTERN's par speed, the fixed wings' cruise). That pilot,
// and one a fifth slower, must reach every checkpoint with time in hand: the clock is there to keep a run moving, not to end a first-timer's flight. The scripted
// pilot's forward stick for a multirotor is its speed fraction squared (Flight/GTRoutePilot.cpp), hence the square root. Gates are not counted here: between gates the
// scripted pilot sinks toward its 20 m height hint, and over Manhattan (flown at about 110 m) a pilot slower than top speed has too far to climb back to each ring.
GT_TEST(arcade_missions_a_pilot_at_the_clocks_pace_and_one_a_fifth_slower_both_beat_the_clock)
{
	const double PaceMps[] = {10.0, 10.0, 28.0, 165.0};   // in the order of GTAMMissions
	const std::string BoothText = GTAMText("Config/missions.json");
	int Index = 0;
	for (const FGTAMLong& E : GTAMMissions)
	{
		const double Pace = PaceMps[Index++];
		std::string Error;
		FGTGreyboxMission M;
		{
			const FGTAMOverlay Overlay;
			GT_CHECK_MSG(Overlay.bOk, "%s", Overlay.Error.c_str());
			GT_CHECK_MSG(GTLoadGreyboxMission(BoothText, GTAMReader(), E.Aircraft, E.Id, M, Error), "%s: %s", E.Id, Error.c_str());
		}
		FGTGridGroundQuery Ground(&M.Ground);
		FGTGridFloorQuery Floor(&M.Floor);
		FGTMissionSpec Spec = M.Spec;
		Spec.bCrashOnImpact = true;
		for (const double Share : {1.0, 0.8})
		{
			FGTFlightRun Run;
			Run.SetCorridor(M.bHasCorridor ? &M.Corridor : nullptr);
			Run.Start(Spec, &Ground, nullptr, 1, false);
			const FGTAircraftSpec& Aircraft = Run.GetSpec();
			FGTRoutePilotConfig C;
			C.PreferredAglM = 20.0;
			C.SpeedFraction = Aircraft.IsFixedWing() ? Share * Pace / Aircraft.CruiseSpeedMps : std::sqrt(Share * Pace / Aircraft.MaxSpeedMps);
			C.bFlyGates = true;
			C.Ceiling = &Floor;
			FGTRoutePilot Pilot(Spec.Route, C);
			double LeastClock = 1.e9;
			while (Run.IsRunning())
			{
				Run.StepTick(Pilot.GetInput(Run));
				LeastClock = std::min(LeastClock, Run.GetClockRemainingSeconds());
			}
			const FGTRunSummary S = Run.GetSummary();
			GT_INFO("%s at %.0f m/s (%.0f%% of the clock's pace): %s in %.1f s (%.2f min), checkpoints %d of %d, least clock %.1f s", E.Id, Share * Pace, 100.0 * Share,
				GTOutcomeText(S.Outcome), S.FlightSeconds, S.FlightSeconds / 60.0, Run.GetCheckpointsPassed(), Run.GetCheckpointCount(), LeastClock);
			GT_CHECK_MSG(S.Outcome == EGTRunOutcome::Complete, "%s at %.0f%% of the pace: %s", E.Id, 100.0 * Share, GTOutcomeText(S.Outcome));
			GT_CHECK_EQ(Run.GetCheckpointsPassed(), Run.GetCheckpointCount());
			GT_CHECK_MSG(LeastClock > 10.0, "%s at %.0f%% of the pace: the clock came down to %.1f s", E.Id, 100.0 * Share, LeastClock);
		}
	}
}
