// TERRAIN RUN ARCADE (Jake, 2026-12-07): ANTIPODE, the fifth aircraft, a supersonic high-altitude jet that a play session unlocks (Arcade/GTArcadeUnlocks.h).
// Its flight model (Flight/GTAircraft.cpp MakeNightjar), its own mission (Config/missions.json real_nightjar_lauterbrunnen) flown by the scripted pilot, the places that
// show it locked, and the flow's seam that lets a session go on after the run that earned it. Test_Wren.cpp checks every aircraft id against the plain registries.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "Arcade/GTArcadeFreeFly.h"
#include "Arcade/GTArcadeNightjar.h"
#include "Arcade/GTArcadeUnlocks.h"
#include "Cameras/GTChaseCamera.h"
#include "Flight/GTFlightRun.h"
#include "Flight/GTRoutePilot.h"
#include "Flow/GTFlowController.h"
#include "GTTestHarness.h"
#include "GTTestSupport.h"
#include "Greybox/GTGreyboxMission.h"
#include "UI/GTUILogic.h"

namespace
{
	constexpr double GTNJSpeedOfSoundMps = 340.29;   // the HUD's Mach figure (UI/GTUIScreensFlight.cpp)

	std::string GTNJRoot()
	{
		std::string Here = __FILE__;
		const size_t Slash = Here.find_last_of('/');
		return (Slash == std::string::npos ? std::string(".") : Here.substr(0, Slash)) + "/../..";   // Unreal/GroundTruth
	}

	bool GTNJReadBytes(const std::string& Path, std::vector<uint8_t>& Out)
	{
		std::ifstream In(Path, std::ios::binary);
		if (!In) { return false; }
		Out.assign(std::istreambuf_iterator<char>(In), std::istreambuf_iterator<char>());
		return true;
	}

	bool GTNJLoadMission(FGTGreyboxMission& M)
	{
		std::vector<uint8_t> Bytes;
		if (!GTNJReadBytes(GTNJRoot() + "/Config/missions.json", Bytes)) { return false; }
		const std::string Root = GTNJRoot();
		const FGTReadProjectFile Reader = [Root](const std::string& Relative, std::vector<uint8_t>& Out) { return GTNJReadBytes(Root + "/" + Relative, Out); };
		std::string Error;
		const bool bOk = GTLoadGreyboxMission(std::string(Bytes.begin(), Bytes.end()), Reader, "ANTIPODE", GTArcade::kNightjarMissionId, M, Error);
		if (!bOk) { std::printf("  ANTIPODE mission load: %s\n", Error.c_str()); }
		return bOk;
	}

	struct FGTNJOpenAir
	{
		GTTest::FFlatGround Ground{0.0};
		FGTFlightRun Run;
		explicit FGTNJOpenAir(double Agl = 6000.0) { Run.Start(GTTest::OpenAirMission(EGTAircraftId::Nightjar, Agl), &Ground, nullptr); }
		void Fly(const FGTPilotInput& In, double Seconds) { for (int K = 0; K < static_cast<int>(Seconds * 120.0); ++K) { Run.StepTick(In); } }
	};

	struct FGTNJFlight
	{
		FGTRunSummary Summary;
		double MinAglM = 1.0e9;
		double PeakG = 0.0;
		double MaxSpeedMps = 0.0;
	};

	/** The mission flown by the scripted route pilot the way the arcade flies it: radar rules off (no floor for the run), the pilot tuned by TuneRoutePilotFor. */
	FGTNJFlight GTNJFlyMission(const FGTGreyboxMission& M, double SpeedFraction, bool bTuned)
	{
		FGTGridGroundQuery Ground(&M.Ground);
		FGTGridFloorQuery Floor(&M.Floor);
		FGTFlightRun Run;
		Run.SetCorridor(M.bHasCorridor ? &M.Corridor : nullptr);
		Run.Start(M.Spec, &Ground, nullptr, 1);
		FGTRoutePilotConfig Config;                 // the director's own settings for an unattended flight ...
		Config.PreferredAglM = 20.0;
		Config.SpeedFraction = SpeedFraction;
		Config.bFlyGates = true;
		Config.Ceiling = &Floor;
		if (bTuned) { GTArcade::TuneRoutePilotFor(M.Spec.Aircraft, Config); }   // ... and what ANTIPODE makes of them
		FGTRoutePilot Pilot(M.Spec.Route, Config);
		FGTNJFlight F;
		while (Run.IsRunning())
		{
			Run.StepTick(Pilot.GetInput(Run));
			double Agl = 0.0;
			if (Run.GetAglM(Agl)) { F.MinAglM = std::min(F.MinAglM, Agl); }
			F.PeakG = std::max(F.PeakG, Run.GetLoadFactor());
			F.MaxSpeedMps = std::max(F.MaxSpeedMps, Run.GetSpeedMps());
		}
		F.Summary = Run.GetSummary();
		return F;
	}

	FGTFlowController GTNJFlow()
	{
		FGTFlowController C;
		C.Config.bWallAnyButtonStarts = true;
		C.Config.bModeSelect = true;
		C.Config.bSkipRecap = true;
		C.Config.bAcquisitionEnabled = false;
		C.Config.IdleAttractSeconds = 0.0;
		C.SetFinishedAircraft({EGTAircraftId::Petrel, EGTAircraftId::Halcyon, EGTAircraftId::Nightjar});
		C.Reset();
		return C;
	}

	FGTFlowInput GTNJPress() { FGTFlowInput I; I.bConfirm = true; I.bAnyButton = true; I.bStartPress = true; return I; }

	/** Ticks the flow until it reaches a state (or gives up); a press every half second moves it through the screens, the host reports a finished flight on Fly. */
	bool GTNJRunTo(FGTFlowController& C, EGTFlowState Want, EGTRunOutcome Outcome = EGTRunOutcome::Complete, FGTFlowEvents* Seen = nullptr)
	{
		FGTFlowHostStatus Host;
		Host.bWorldReady = true;
		Host.bMissionReady = true;
		for (int K = 0; K < 60 * 600; ++K)
		{
			if (C.GetState() == Want) { return true; }
			const EGTFlowState St = C.GetState();
			const bool bRunOver = (St == EGTFlowState::Fly && C.GetStateSeconds() > 2.0) || St == EGTFlowState::Acquire || St == EGTFlowState::Scan || St == EGTFlowState::Debrief || St == EGTFlowState::Recap;
			Host.bRunFinished = bRunOver;
			Host.Outcome = bRunOver ? Outcome : EGTRunOutcome::None;
			Host.FlightSeconds = 30.0;
			const FGTFlowEvents E = C.Tick(1.0 / 60.0, (K % 30) == 0 ? GTNJPress() : FGTFlowInput(), Host);
			if (Seen && (E.bStateChanged || E.bEndSession || E.bContinueSession || E.bNewSession)) { *Seen = E; }
		}
		return C.GetState() == Want;
	}
}

GT_TEST(nightjar_is_a_supersonic_fixed_wing_faster_than_every_other_aircraft_with_turns_measured_in_kilometres)
{
	const FGTAircraftSpec& S = GTGetAircraftSpec(EGTAircraftId::Nightjar);
	GT_CHECK(S.Id == EGTAircraftId::Nightjar && std::string(S.Name) == "ANTIPODE");
	GT_CHECK(std::string(S.Name) == GTArcade::kUnlockAircraftName);           // the name the lock knows it by
	GT_CHECK(S.IsFixedWing());
	// Supersonic at cruise, well past it on the boost; the stall is far below the slowest speed the throttle gives.
	GT_CHECK(S.CruiseSpeedMps / GTNJSpeedOfSoundMps > 1.0);
	GT_CHECK(S.BoostSpeedMps / GTNJSpeedOfSoundMps > 1.5);
	GT_CHECK(S.MinSpeedMps < S.SlowSpeedMps && S.SlowSpeedMps < S.CruiseSpeedMps && S.CruiseSpeedMps < S.BoostSpeedMps && S.BoostSpeedMps <= S.MaxSpeedMps);
	for (int I = 0; I < static_cast<int>(EGTAircraftId::Count); ++I)
	{
		const EGTAircraftId Id = static_cast<EGTAircraftId>(I);
		if (Id == EGTAircraftId::Nightjar) { continue; }
		GT_CHECK_MSG(GTGetAircraftSpec(Id).MaxSpeedMps < S.CruiseSpeedMps, "%s is as fast as ANTIPODE's cruise", GTGetAircraftSpec(Id).Name);
	}
	// A long turn: kilometres, where HALCYON's is a few hundred metres. The mission's tightest arc (3.4 km) is wider than the turn it has at cruise.
	GT_CHECK_RANGE(S.EstimatedTurnRadiusM(), 1500.0, 3300.0);
	GT_CHECK(S.EstimatedTurnRadiusM() > 4.0 * GTGetAircraftSpec(EGTAircraftId::Halcyon).EstimatedTurnRadiusM());
	// No hover and no strafe: the fixed-wing rules (FLIGHT.md). The assist is off, as HALCYON's.
	GT_CHECK(S.Assist.DefaultMode == EGTAssistMode::Off);
	GT_CHECK(S.Params.OverspeedBrakeMps == S.MaxSpeedMps && S.Params.CruiseSpeedMps == S.CruiseSpeedMps);
	// The screens: the jet's icon, never "EASY", and a chase camera that sits behind a 20 m airframe (2026-12-08: 60% of the first framing, 21.6 m).
	GT_CHECK(GTUI::AircraftGlyphOf("ANTIPODE") == GTUI::EAircraftGlyph::FixedWingJet);
	GT_CHECK(std::string(GTUI::DifficultyOf("ANTIPODE")) == "HARD");
	const FGTChaseCameraSettings Cam = GTChaseCameraSettingsFor(EGTAircraftId::Nightjar);
	GT_CHECK(Cam.DistanceM > 20.73 && Cam.DistanceM > 1.2 * GTChaseCameraSettingsFor(EGTAircraftId::Halcyon).DistanceM && !Cam.bTrackHeadingOnly);
	GT_CHECK(Cam.FullFovSpeedMps > S.CruiseSpeedMps && Cam.FovMinSpeedMps < S.CruiseSpeedMps);
}

GT_TEST(nightjar_in_open_air_holds_its_cruise_turns_wide_boosts_past_mach_one_and_a_half_and_never_hovers)
{
	const FGTAircraftSpec& S = GTGetAircraftSpec(EGTAircraftId::Nightjar);
	FGTPilotInput Hands;
	Hands.bAbsoluteThrottle = true;
	{
		// Hands off: it flies on at cruise, level.
		FGTNJOpenAir A;
		A.Fly(Hands, 10.0);
		GT_CHECK_RANGE(A.Run.GetSpeedMps(), 0.97 * S.CruiseSpeedMps, 1.03 * S.CruiseSpeedMps);
		GT_CHECK(std::fabs(A.Run.GetAltitudeM() - 6000.0) < 60.0);
		GT_CHECK(A.Run.GetModel().GetStallSpeedMps() < 0.8 * S.MinSpeedMps);
	}
	{
		// A full turn at cruise: a circle of 1.8 to 3 km radius at no more than the airframe's load cap, the speed held within a tenth.
		FGTNJOpenAir A;
		A.Fly(Hands, 6.0);
		FGTPilotInput Turn = Hands;
		Turn.Right = 1.0;
		A.Fly(Turn, 4.0);
		double Turned = 0.0, Previous = GTTest::TrackOf(A.Run.GetVelocityMps()), SpeedSum = 0.0, PeakG = 0.0, MinSpeed = 1.0e9;
		int N = 0;
		for (; N < 120 * 120 && Turned < 2.0 * GT::Pi; ++N)
		{
			A.Run.StepTick(Turn);
			const double Now = GTTest::TrackOf(A.Run.GetVelocityMps());
			Turned += std::fabs(GT::UnwindRadians(Now - Previous));
			Previous = Now;
			SpeedSum += A.Run.GetSpeedMps();
			PeakG = std::max(PeakG, A.Run.GetLoadFactor());
			MinSpeed = std::min(MinSpeed, A.Run.GetSpeedMps());
		}
		GT_CHECK(Turned >= 2.0 * GT::Pi);
		const double Seconds = N / 120.0;
		const double Radius = (SpeedSum / std::max(1, N)) * Seconds / (2.0 * GT::Pi);
		GT_CHECK_RANGE(Radius, 1800.0, 3000.0);
		GT_CHECK(PeakG <= S.Params.MaxLoadFactor + 0.3);
		GT_CHECK(MinSpeed > 0.9 * S.CruiseSpeedMps);
		GT_CHECK(A.Run.IsRunning());
	}
	{
		// The boost: past Mach 1.5 inside its bar.
		FGTNJOpenAir A;
		A.Fly(Hands, 6.0);
		FGTPilotInput Boost = Hands;
		Boost.Forward = 1.0;
		A.Fly(Boost, S.BoostSeconds);
		GT_CHECK(A.Run.GetSpeedMps() / GTNJSpeedOfSoundMps > 1.5);
		GT_CHECK(A.Run.GetSpeedMps() <= S.MaxSpeedMps + 5.0);
	}
	{
		// The stick's own range is a 30 degree flight path, up or down: steep enough for the pass, not a loop at Mach 1.
		for (const double Stick : {1.0, -1.0})
		{
			FGTNJOpenAir A(9000.0);
			A.Fly(Hands, 6.0);
			FGTPilotInput Pull = Hands;
			Pull.Climb = Stick;
			double Steepest = 0.0;
			for (int K = 0; K < 120 * 8; ++K)
			{
				A.Run.StepTick(Pull);
				const FGTVec3 V = A.Run.GetVelocityMps();
				Steepest = std::max(Steepest, std::fabs(GT::RadToDeg(std::asin(GT::Clamp(V.Z / std::max(1.0, V.Size()), -1.0, 1.0)))));
			}
			GT_CHECK_RANGE(Steepest, 20.0, 34.0);
			GT_CHECK(A.Run.IsRunning());
		}
	}
	{
		// Throttle held back and the stick held up: it slows to its slow speed and keeps flying, far above the stall. It never hovers.
		FGTNJOpenAir A;
		A.Fly(Hands, 6.0);
		FGTPilotInput Slow = Hands;
		Slow.Forward = -1.0;
		A.Fly(Slow, 12.0);
		GT_CHECK_RANGE(A.Run.GetSpeedMps(), S.MinSpeedMps - 5.0, S.CruiseSpeedMps);
		GT_CHECK(A.Run.GetSpeedMps() > 1.5 * A.Run.GetModel().GetStallSpeedMps());
		GT_CHECK(A.Run.IsRunning());
	}
}

GT_TEST(nightjar_route_pilot_tune_changes_height_and_cruise_only_for_nightjar)
{
	GTTest::FFlatGround Ground{0.0};
	struct FFloor final : IGTFloorQuery
	{
		bool GetFloorHeightM(double, double, double& OutHeightM) const override { OutHeightM = 100.0; return true; }
	} Floor;
	for (int I = 0; I < static_cast<int>(EGTAircraftId::Count); ++I)
	{
		const EGTAircraftId Id = static_cast<EGTAircraftId>(I);
		FGTRoutePilotConfig Config;
		Config.PreferredAglM = 20.0;
		Config.SpeedFraction = 1.5;
		Config.bFlyGates = true;
		Config.Ceiling = &Floor;
		GTArcade::TuneRoutePilotFor(Id, Config);
		if (Id == EGTAircraftId::Nightjar)
		{
			GT_CHECK(Config.PreferredAglM == 0.0 && Config.Ceiling == nullptr && Config.SpeedFraction == 1.0 && Config.bFlyGates);
		}
		else
		{
			GT_CHECK(Config.PreferredAglM == 20.0 && Config.Ceiling == &Floor && Config.SpeedFraction == 1.5 && Config.bFlyGates);
		}
	}
	// A slower setting than cruise is kept (a capture run may ask for it).
	FGTRoutePilotConfig Slow;
	Slow.SpeedFraction = 0.85;
	GTArcade::TuneRoutePilotFor(EGTAircraftId::Nightjar, Slow);
	GT_CHECK(Slow.SpeedFraction == 0.85);
}

GT_TEST(nightjar_mission_is_a_long_high_run_with_wide_arcs_and_gates_at_flight_height)
{
	FGTGreyboxMission M;
	GT_CHECK(GTNJLoadMission(M));
	if (M.Spec.Route.size() < 2) { return; }
	const FGTAircraftSpec& S = GTGetAircraftSpec(EGTAircraftId::Nightjar);
	GT_CHECK(M.Spec.Aircraft == EGTAircraftId::Nightjar && M.MissionId == GTArcade::kNightjarMissionId && !M.bSynthetic);
	GT_CHECK(M.MissionId.find("lauterbrunnen") != std::string::npos);        // the look subsystem's alpine profile is picked by this word
	// Long and fast: more than 50 km, a par between two and two and a half minutes, and a run limit that leaves a slow flight room to finish.
	double Length = 0.0, Tightest = 1.0e12;
	const std::vector<FGTRoutePoint>& R = M.Spec.Route;
	for (size_t K = 0; K + 1 < R.size(); ++K) { Length += std::hypot(R[K + 1].EastM - R[K].EastM, R[K + 1].NorthM - R[K].NorthM); }
	GT_CHECK_RANGE(Length, 50000.0, 60000.0);
	GT_CHECK_RANGE(M.Spec.ParSeconds, 120.0, 150.0);
	GT_CHECK(M.Spec.ParSeconds > Length / S.CruiseSpeedMps);                   // a flight at cruise beats it
	GT_CHECK(M.Spec.RunLimitSeconds >= 2.0 * M.Spec.ParSeconds);
	// No corner tighter than the aircraft turns at cruise, with margin: every arc at least 1.15 times the spec's estimated turn radius (2.8 km: the estimate caps the bank at
	// 80 degrees; the open-air test above measures the real circle at 1.8 to 3 km). Three route points, 500 m apart, give an arc's radius.
	const size_t Span = 10;
	for (size_t K = Span; K + Span < R.size(); ++K)
	{
		const double Ax = R[K - Span].EastM, Ay = R[K - Span].NorthM, Bx = R[K].EastM, By = R[K].NorthM, Cx = R[K + Span].EastM, Cy = R[K + Span].NorthM;
		const double A = std::hypot(Bx - Cx, By - Cy), B = std::hypot(Ax - Cx, Ay - Cy), C = std::hypot(Ax - Bx, Ay - By);
		const double Area2 = std::fabs((Bx - Ax) * (Cy - Ay) - (By - Ay) * (Cx - Ax));
		if (Area2 > 1.0) { Tightest = std::min(Tightest, A * B * C / (2.0 * Area2)); }
	}
	GT_CHECK_MSG(Tightest >= 1.15 * S.EstimatedTurnRadiusM(),"tightest arc %.0f m against a turn radius of %.0f m", Tightest, S.EstimatedTurnRadiusM());
	// High altitude: the start and every gate are thousands of metres up and hundreds of metres clear of the ground under them.
	FGTGridGroundQuery Ground(&M.Ground);
	GT_CHECK(M.Spec.StartAglM >= 300.0);
	GT_CHECK(M.Spec.Gates.size() >= 12);
	for (const FGTGate& G : M.Spec.Gates)
	{
		double GroundM = 0.0;
		GT_CHECK(Ground.GetGroundHeightM(G.CentreM.X, G.CentreM.Y, GroundM));
		GT_CHECK_MSG(G.CentreM.Z >= 2900.0 && G.CentreM.Z - G.RadiusM - GroundM >= 100.0, "gate at %.0f m, radius %.0f m, ground %.0f m", G.CentreM.Z, G.RadiusM, GroundM);
		GT_CHECK(G.RadiusM >= 150.0);                                          // a ring a 400 m/s aircraft can thread
	}
	GT_CHECK(M.Spec.GoalRadiusM >= 400.0);
}

GT_TEST(nightjar_mission_flown_by_its_tuned_route_pilot_is_an_ace_run_and_the_booth_pilot_settings_are_not)
{
	FGTGreyboxMission M;
	GT_CHECK(GTNJLoadMission(M));
	if (M.Spec.Route.size() < 2) { return; }
	const int Gates = static_cast<int>(M.Spec.Gates.size());
	// As the arcade's unattended flight flies it (the director's settings through TuneRoutePilotFor): to the end, every gate, under par, never near the ground.
	const FGTNJFlight F = GTNJFlyMission(M, 1.5, true);
	GT_CHECK_MSG(F.Summary.Outcome == EGTRunOutcome::Complete, "outcome %s after %.1f s", GTOutcomeText(F.Summary.Outcome), F.Summary.FlightSeconds);
	GT_CHECK_EQ(F.Summary.GatesPassed, Gates);
	GT_CHECK_EQ(F.Summary.GatesMissed, 0);
	GT_CHECK_EQ(F.Summary.Contacts, 0);
	GT_CHECK_MSG(F.Summary.FlightSeconds < F.Summary.ParSeconds && F.Summary.FlightSeconds > 0.85 * F.Summary.ParSeconds, "%.1f s against a par of %.1f s", F.Summary.FlightSeconds, F.Summary.ParSeconds);
	GT_CHECK_MSG(F.MinAglM > 200.0, "lowest %.0f m above the ground", F.MinAglM);
	GT_CHECK(F.PeakG <= GTGetAircraftSpec(EGTAircraftId::Nightjar).Params.MaxLoadFactor + 0.3);
	GT_CHECK(F.MaxSpeedMps / GTNJSpeedOfSoundMps > 1.1);
	// The same flight judged by the unlock's rule: the jet's own mission can be an ACE RUN too (there is no target scan in a plain run, so that part does not apply).
	GT_CHECK(GTArcade::IsAceRun(F.Summary));
	// A slower pilot (0.85 x cruise) still gets through every gate, over par: the route does not depend on flying it flat out.
	const FGTNJFlight Slow = GTNJFlyMission(M, 0.85, true);
	GT_CHECK(Slow.Summary.Outcome == EGTRunOutcome::Complete);
	GT_CHECK_EQ(Slow.Summary.GatesPassed, Gates);
	GT_CHECK(Slow.Summary.FlightSeconds > Slow.Summary.ParSeconds);
	GT_CHECK(!GTArcade::IsAceRun(Slow.Summary));
	// Why the tune exists: the booth pilot's own settings (a 20 m hug under the radar ceiling at 1.5 x cruise) do not fly this aircraft through its mission.
	const FGTNJFlight Booth = GTNJFlyMission(M, 1.5, false);
	GT_CHECK(Booth.Summary.Outcome != EGTRunOutcome::Complete || Booth.Summary.GatesPassed < Gates || Booth.Summary.Contacts > 0);
}

GT_TEST(nightjar_starts_locked_on_the_aircraft_select_with_a_short_word_on_how_it_is_earned)
{
	const int Index = GTArcade::RosterIndexOf(EGTAircraftId::Nightjar);
	GT_CHECK(Index >= 0);
	if (Index < 0) { return; }
	GT_CHECK_EQ(Index, GTArcade::RosterCount() - 1);                           // the locked aircraft is the last tile, and the fastest
	const GTArcade::FRosterEntry& E = GTArcade::RosterEntry(Index);
	GT_CHECK(E.bLockedAtStart);
	GT_CHECK(std::string(E.LockedHint) == GTArcade::kLockedHint);              // one wording for the locked tile ...
	GT_CHECK(std::string(GTArcade::kLockedHint).rfind(GTArcade::kLockedRowHint, 0) == 0 && std::string(GTArcade::kLockedRowHint).size() <= 8);   // ... and its first two words on the mission list's row
	GT_CHECK(std::string(E.ArtKey) == "antipode");
	GT_CHECK_NEAR(GTArcade::RosterSpeedBar(GTGetAircraftSpec(EGTAircraftId::Nightjar).MaxSpeedMps), 1.0, 1.0e-6);   // the Speed bar is full for it
	for (int I = 0; I < GTArcade::RosterCount(); ++I) { GT_CHECK(GTArcade::RosterEntry(I).bLockedAtStart == (I == Index)); }   // and nothing else is locked
	// The flow: locked after a reset, open when the host unlocks it, locked again by the next reset (a new cabinet day, a test).
	FGTFlowController C = GTNJFlow();
	GT_CHECK(C.GetFreeFly().IsLocked(Index));
	C.SetRosterLocked(EGTAircraftId::Nightjar, false);
	GT_CHECK(!C.GetFreeFly().IsLocked(Index));
	C.SetRosterLocked(EGTAircraftId::Nightjar, true);
	GT_CHECK(C.GetFreeFly().IsLocked(Index));
	C.SetRosterLocked(EGTAircraftId::Nightjar, false);
	C.Reset();
	GT_CHECK(C.GetFreeFly().IsLocked(Index));
	// The lock's own rule agrees with the table.
	GTArcade::FUnlockSession Session;
	GT_CHECK(!GTArcade::IsAircraftAvailable(GTAircraftName(EGTAircraftId::Nightjar), Session));
	GT_CHECK(GTArcade::IsAircraftAvailable(GTAircraftName(EGTAircraftId::Halcyon), Session));
}

GT_TEST(nightjar_unlock_keeps_the_session_open_after_the_result_screen_only_while_the_host_says_so)
{
	// Without the flag (every session that has not earned the jet): the arcade's result screen ends the session at the Wall, as before.
	{
		FGTFlowController C = GTNJFlow();
		FGTFlowEvents Last;
		GT_CHECK(GTNJRunTo(C, EGTFlowState::Debrief));
		GT_CHECK(GTNJRunTo(C, EGTFlowState::Wall, EGTRunOutcome::Complete, &Last));
		GT_CHECK(Last.bEndSession && !Last.bContinueSession && Last.From == EGTFlowState::Debrief);
	}
	// With it: the press that leaves the result screen leads to Choose (the mode cards), the session is neither ended nor started again, and the next flight can begin.
	{
		FGTFlowController C = GTNJFlow();
		FGTFlowEvents Last;
		GT_CHECK(GTNJRunTo(C, EGTFlowState::Debrief));
		C.Config.bDebriefContinuesSession = true;
		GT_CHECK(GTNJRunTo(C, EGTFlowState::Choose, EGTRunOutcome::Complete, &Last));
		GT_CHECK(Last.bContinueSession && !Last.bEndSession && !Last.bNewSession && Last.From == EGTFlowState::Debrief && Last.To == EGTFlowState::Choose);
		GT_CHECK(C.IsModeStage());
		GT_CHECK(GTNJRunTo(C, EGTFlowState::Fly));
		// The second result screen: the host has dropped the flag (the autopilot's check does, after the jet has flown), so this one ends the session.
		C.Config.bDebriefContinuesSession = false;
		GT_CHECK(GTNJRunTo(C, EGTFlowState::Debrief));
		GT_CHECK(GTNJRunTo(C, EGTFlowState::Wall, EGTRunOutcome::Complete, &Last));
		GT_CHECK(Last.bEndSession && !Last.bContinueSession);
	}
	// Nobody at the cabinet: the result screen's own time-out still returns to the Wall and ends the session, flag or no flag.
	{
		FGTFlowController C = GTNJFlow();
		GT_CHECK(GTNJRunTo(C, EGTFlowState::Debrief, EGTRunOutcome::Crashed));
		C.Config.bDebriefContinuesSession = true;
		FGTFlowHostStatus Host;
		Host.bWorldReady = true;
		Host.bMissionReady = true;
		Host.bRunFinished = true;
		Host.Outcome = EGTRunOutcome::Crashed;                                   // nothing to sign
		FGTFlowEvents End;
		for (int K = 0; K < 60 * 400 && C.GetState() == EGTFlowState::Debrief; ++K) { End = C.Tick(1.0 / 60.0, FGTFlowInput(), Host); }
		GT_CHECK(C.GetState() == EGTFlowState::Wall && End.bEndSession && !End.bContinueSession);
	}
}

GT_TEST(nightjar_is_left_out_of_the_attract_flight_while_the_host_names_it_locked)
{
	const auto Attract = [](EGTAircraftId Skip, int Flights)
	{
		FGTFlowController C;
		C.Config.IdleAttractSeconds = 5.0;
		C.Config.AttractSkipAircraft = Skip;
		C.SetFinishedAircraft({EGTAircraftId::Petrel, EGTAircraftId::Halcyon, EGTAircraftId::Nightjar});
		C.Reset();
		FGTFlowHostStatus Host;
		Host.bWorldReady = true;
		Host.bMissionReady = true;
		std::vector<EGTAircraftId> Flown;
		for (int K = 0; K < 60 * 4000 && static_cast<int>(Flown.size()) < Flights; ++K)
		{
			const EGTFlowState St = C.GetState();
			Host.bRunFinished = (St == EGTFlowState::Fly && C.GetStateSeconds() > 2.0) || St == EGTFlowState::Acquire || St == EGTFlowState::Scan || St == EGTFlowState::Debrief || St == EGTFlowState::Recap;
			Host.Outcome = Host.bRunFinished ? EGTRunOutcome::Complete : EGTRunOutcome::None;
			const FGTFlowEvents E = C.Tick(1.0 / 60.0, FGTFlowInput(), Host);
			if (E.bNewSession && C.IsAttractDemo()) { Flown.push_back(C.GetSelectedAircraft()); }
		}
		return Flown;
	};
	// Locked: six unattended flights rotate through the other aircraft and never show the jet.
	const std::vector<EGTAircraftId> Locked = Attract(EGTAircraftId::Nightjar, 6);
	GT_CHECK_EQ(static_cast<int>(Locked.size()), 6);
	for (const EGTAircraftId Id : Locked) { GT_CHECK(Id != EGTAircraftId::Nightjar); }
	GT_CHECK(std::count(Locked.begin(), Locked.end(), EGTAircraftId::Petrel) >= 2 && std::count(Locked.begin(), Locked.end(), EGTAircraftId::Halcyon) >= 2);
	// No aircraft named (the default): the rotation is the booth's, every finished aircraft in turn.
	const std::vector<EGTAircraftId> Open = Attract(EGTAircraftId::Count, 3);
	GT_CHECK_EQ(static_cast<int>(Open.size()), 3);
	if (Open.size() == 3) { GT_CHECK(Open[0] == EGTAircraftId::Petrel && Open[1] == EGTAircraftId::Halcyon && Open[2] == EGTAircraftId::Nightjar); }
}

GT_TEST(nightjar_flight_is_not_cut_at_the_booths_fly_cap_because_the_cap_follows_the_missions_own_clock)
{
	FGTGreyboxMission M;
	GT_CHECK(GTNJLoadMission(M));
	if (M.Spec.Route.size() < 2) { return; }
	const double Booth = FGTFlowConfig().FlyHardCapSeconds;
	// The rule: the booth's missions (a 150 s clock) and a flight without a clock (Free Fly) keep the flow's own cap; ANTIPODE's longer clock moves the cap above it.
	GT_CHECK_NEAR(GTArcade::FlyHardCapFor(Booth, 150.0), Booth, 1e-9);
	GT_CHECK_NEAR(GTArcade::FlyHardCapFor(Booth, 0.0), Booth, 1e-9);
	const double Cap = GTArcade::FlyHardCapFor(Booth, M.Spec.RunLimitSeconds);
	GT_CHECK(M.Spec.RunLimitSeconds > Booth && Cap > M.Spec.RunLimitSeconds);
	// The mission's clock has room for the slowest flight the aircraft can make of the route (its minimum speed all the way), and the booth's cap would not.
	double Length = 0.0;
	const std::vector<FGTRoutePoint>& R = M.Spec.Route;
	for (size_t K = 0; K + 1 < R.size(); ++K) { Length += std::hypot(R[K + 1].EastM - R[K].EastM, R[K + 1].NorthM - R[K].NorthM); }
	const double SlowestSeconds = Length / GTGetAircraftSpec(EGTAircraftId::Nightjar).MinSpeedMps;
	GT_CHECK_MSG(SlowestSeconds > Booth && SlowestSeconds < M.Spec.RunLimitSeconds, "slowest flight %.0f s, the booth's cap %.0f s, the mission's clock %.0f s", SlowestSeconds, Booth, M.Spec.RunLimitSeconds);
	// In the flow: a flight still in the air after 200 s is cut by the booth's cap (an aborted run on the result screen) and left flying under the mission's.
	for (const bool bFollowsMission : {false, true})
	{
		FGTFlowController C = GTNJFlow();
		if (bFollowsMission) { C.Config.FlyHardCapSeconds = Cap; }
		// To the Fly state by hand: the shared helper ends the flight two seconds in.
		FGTFlowHostStatus Host;
		Host.bWorldReady = true;
		Host.bMissionReady = true;
		for (int K = 0; K < 60 * 120 && C.GetState() != EGTFlowState::Fly; ++K) { C.Tick(1.0 / 60.0, (K % 30) == 0 ? GTNJPress() : FGTFlowInput(), Host); }
		GT_CHECK(C.GetState() == EGTFlowState::Fly);
		bool bAborted = false;
		for (int K = 0; K < 60 * 200 && C.GetState() == EGTFlowState::Fly; ++K)
		{
			Host.FlightSeconds = K / 60.0;
			bAborted = C.Tick(1.0 / 60.0, FGTFlowInput(), Host).bAbortRun || bAborted;
		}
		GT_CHECK((C.GetState() == EGTFlowState::Fly) == bFollowsMission);
		GT_CHECK(bAborted == !bFollowsMission);
	}
}
