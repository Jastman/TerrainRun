// WS5 (gt-flow): the booth loop state machine (Flow/GTFlowController.h). Plain C++, header-only.
#include <cmath>
#include <vector>

#include "Flow/GTFlowController.h"
#include "GTTestHarness.h"

namespace
{
	const std::vector<EGTAircraftId> GTFAll = {EGTAircraftId::Lantern, EGTAircraftId::Petrel, EGTAircraftId::Halcyon};

	FGTFlowController GTFMake(const std::vector<EGTAircraftId>& Finished)
	{
		FGTFlowController C;
		C.Config.bChooseAutoAdvance = true;  // the tests exercise the autoplay timers; the booth default waits for the visitor (see choose_waits_for_visitor)
		C.Config.bRecapAutoAdvance = true;   // the tests exercise the autoplay loop; the booth default waits for staff (see recap_waits_for_staff)
		C.SetFinishedAircraft(Finished);
		C.SetScanStructureCount(4);
		C.SetPickedStructure(3);
		C.Reset();
		return C;
	}

	/** Run the controller for Seconds in 1/60 steps with a fixed host status and no input; returns the events with a state change. */
	std::vector<FGTFlowEvents> GTFRun(FGTFlowController& C, double Seconds, const FGTFlowHostStatus& Host, const FGTFlowInput& Input = FGTFlowInput())
	{
		std::vector<FGTFlowEvents> Changes;
		const int Steps = static_cast<int>(Seconds * 60.0 + 0.5);
		for (int I = 0; I < Steps; ++I)
		{
			const FGTFlowEvents E = C.Tick(1.0 / 60.0, Input, Host);
			if (E.bStateChanged) { Changes.push_back(E); }
		}
		return Changes;
	}

	FGTFlowInput GTFPress() { FGTFlowInput I; I.bConfirm = true; I.bAnyButton = true; return I; }

	FGTFlowEvents GTFTick(FGTFlowController& C, const FGTFlowInput& Input, const FGTFlowHostStatus& Host = FGTFlowHostStatus(), double Dt = 1.0 / 60.0)
	{
		return C.Tick(Dt, Input, Host);
	}
}

GT_TEST(flow_wall_waits_for_a_button_and_chooses_among_finished_aircraft)
{
	FGTFlowController C = GTFMake(GTFAll);
	FGTFlowHostStatus Host;
	GT_CHECK(C.GetState() == EGTFlowState::Wall);
	GT_CHECK(GTFRun(C, 60.0, Host).empty());                      // the Wall never times out on its own
	GT_CHECK(C.GetState() == EGTFlowState::Wall);
	FGTFlowSnapshot Snap;
	C.FillSnapshot(Snap);
	GT_CHECK_RANGE(Snap.AttractSeconds, 0.0, 5.0);                 // the attract loop wraps every 5 s
	const FGTFlowEvents E = GTFTick(C, GTFPress(), Host);
	GT_CHECK(E.bStateChanged && E.bNewSession && E.To == EGTFlowState::Choose);
	GT_CHECK(C.GetSelectedAircraft() == EGTAircraftId::Petrel);   // the default is PETREL
}

GT_TEST(flow_choose_autopicks_petrel_at_6s_and_confirms_a_touched_choice_at_7s)
{
	FGTFlowHostStatus Host;
	{
		FGTFlowController C = GTFMake(GTFAll);
		GTFTick(C, GTFPress(), Host, 1.0);                            // Wall to Choose (after the guard)
		GT_CHECK(C.GetState() == EGTFlowState::Choose);
		FGTFlowSnapshot S;
		C.FillSnapshot(S);
		GT_CHECK_NEAR(S.AutoPickSecondsRemaining, 6.0, 0.01);
		std::vector<FGTFlowEvents> Changes = GTFRun(C, 5.9, Host);
		GT_CHECK(Changes.empty());
		Changes = GTFRun(C, 0.2, Host);
		GT_CHECK_EQ(Changes.size(), 1);
		// [Gemini GEM-R2] Choose -> Brief precedes Drop (no mission load until Brief confirms/times out).
		GT_CHECK(Changes.size() == 1 && Changes[0].To == EGTFlowState::Brief && !Changes[0].bLoadMission);
		GT_CHECK(C.GetSelectedAircraft() == EGTAircraftId::Petrel);
	}
	{
		FGTFlowController C = GTFMake(GTFAll);
		GTFTick(C, GTFPress(), Host, 1.0);
		FGTFlowInput Right;
		Right.MoveX = 1;
		GTFTick(C, Right, Host);                                       // PETREL -> HALCYON
		GT_CHECK(C.GetSelectedAircraft() == EGTAircraftId::Halcyon);
		FGTFlowSnapshot S;
		C.FillSnapshot(S);
		GT_CHECK(S.AutoPickSecondsRemaining < 0.0);                    // someone chose: no auto-pick countdown
		GT_CHECK(GTFRun(C, 6.5, Host).empty());                        // 6 s passes, the touched choice waits for 7 s
		const auto Changes = GTFRun(C, 0.6, Host);
		GT_CHECK(Changes.size() == 1 && Changes[0].To == EGTFlowState::Brief && C.GetSelectedAircraft() == EGTAircraftId::Halcyon);
	}
	{
		FGTFlowController C = GTFMake(GTFAll);
		GTFTick(C, GTFPress(), Host, 1.0);
		FGTFlowInput Left;
		Left.MoveX = -1;
		GTFTick(C, Left, Host);                                        // PETREL -> LANTERN
		GTFTick(C, Left, Host);                                        // LANTERN -> HALCYON (wraps)
		GT_CHECK(C.GetSelectedAircraft() == EGTAircraftId::Halcyon);
		GTFTick(C, GTFPress(), Host, 0.5);                             // A confirms at once (after a short guard)
		GT_CHECK(C.GetState() == EGTFlowState::Brief);
	}
}

GT_TEST(choose_waits_for_visitor)
{
	// The booth default: the Choose screen never advances by itself and shows no countdown; only A / a click starts. Autoplay is the exception.
	FGTFlowController C = GTFMake(GTFAll);
	C.Config.bChooseAutoAdvance = false;
	const FGTFlowHostStatus Host;
	GTFTick(C, GTFPress(), Host, 1.0);
	GT_CHECK(C.GetState() == EGTFlowState::Choose);
	GTFRun(C, 300.0, Host);
	GT_CHECK(C.GetState() == EGTFlowState::Choose);
	FGTFlowSnapshot S;
	C.FillSnapshot(S);
	GT_CHECK(S.AutoPickSecondsRemaining < 0.0);
	GT_CHECK(S.ChooseStartSecondsRemaining < 0.0);
	GT_CHECK(S.StateLimitSeconds == 0.0);
	const FGTFlowEvents E = GTFTick(C, GTFPress(), Host);
	GT_CHECK(E.bStateChanged && E.To == EGTFlowState::Brief);
}

GT_TEST(flow_choose_is_skipped_with_one_finished_aircraft)
{
	FGTFlowController C = GTFMake({EGTAircraftId::Petrel});
	FGTFlowHostStatus Host;
	const FGTFlowEvents E = GTFTick(C, GTFPress(), Host, 1.0);
	GT_CHECK(E.bStateChanged && E.To == EGTFlowState::Brief && !E.bLoadMission && E.bNewSession);
	// With LANTERN the only finished aircraft, it is the one that flies.
	FGTFlowController L = GTFMake({EGTAircraftId::Lantern});
	GTFTick(L, GTFPress(), Host, 1.0);
	GT_CHECK(L.GetState() == EGTFlowState::Brief && L.GetSelectedAircraft() == EGTAircraftId::Lantern);
	// No finished aircraft: an error back at the Wall, never a dead end.
	FGTFlowController None = GTFMake({});
	const FGTFlowEvents N = GTFTick(None, GTFPress(), Host, 1.0);
	GT_CHECK(N.bError && None.GetState() == EGTFlowState::Wall);
}

GT_TEST(flow_full_loop_with_the_storyboard_timings_and_a_stopped_clock_during_the_scan)
{
	FGTFlowController C = GTFMake({EGTAircraftId::Petrel});
	C.Config.Acquisition.Mode = EGTAcqMode::Fixed;
	C.Config.Acquisition.FixedSequence = {2, 0, 3, 1};
	FGTFlowHostStatus Host;
	Host.bMissionReady = true;
	GTFTick(C, GTFPress(), Host, 1.0);                               // Wall -> Brief (GEM-R2)
	GT_CHECK(C.GetState() == EGTFlowState::Brief);
	// Brief: no floor or lens buttons (r7); 25 s then it begins loading (Drop).
	GTFRun(C, 1.0, Host);
	FGTFlowInput Y; Y.bToggleFloor = true;
	FGTFlowInput X; X.bCycleLens = true;
	GTFTick(C, Y, Host);
	GTFTick(C, X, Host);
	FGTFlowSnapshot S;
	C.FillSnapshot(S);
	GT_CHECK(S.Mission.bRadarFloorVisible && S.Mission.Lens == EGTLens::Exposure);   // r7: the Brief has no floor or lens buttons, Y and X do nothing
	GTFTick(C, X, Host); GTFTick(C, X, Host);
	C.FillSnapshot(S);
	GT_CHECK(S.Mission.bRadarFloorVisible && S.Mission.Lens == EGTLens::Exposure);
	auto Changes = GTFRun(C, 24.1, Host);
	GT_CHECK(Changes.size() == 1 && Changes[0].To == EGTFlowState::Drop && Changes[0].bLoadMission);
	GT_CHECK(GTFRun(C, 7.7, Host).empty());
	Changes = GTFRun(C, 0.4, Host);
	GT_CHECK(Changes.size() == 1 && Changes[0].To == EGTFlowState::Launch && !Changes[0].bStartRun);   // Drop (8 s) leads into Launch
	Changes = GTFRun(C, 5.3, Host);
	GT_CHECK(Changes.size() == 1 && Changes[0].To == EGTFlowState::Fly && Changes[0].bStartRun);
	// Fly lasts until the run ends. Reaching the goal goes to the TARGET ACQUISITION SEQUENCE, and a full success then to the Scan.
	GT_CHECK(GTFRun(C, 47.0, Host).empty() && C.IsClockRunning());
	Host.bRunFinished = true;
	Host.Outcome = EGTRunOutcome::Complete;
	Host.FlightSeconds = 47.0;
	Changes = GTFRun(C, 0.05, Host);
	GT_CHECK(Changes.size() == 1 && Changes[0].To == EGTFlowState::Acquire && Changes[0].bBeginAcquire && !Changes[0].bBeginScan);
	C.FillSnapshot(S);
	GT_CHECK(!S.Live.bClockRunning && S.bAcquisitionAttempted && S.Acquisition.State == EGTAcqState::Armed);   // the clock stops for the sequence
	GT_CHECK(GTFRun(C, 2.0, Host).empty());                           // enter 0.5 s, then the 1.5 s preview
	GT_CHECK(C.GetAcquisitionResult().Sequence == FGTAcqSequence({2, 0, 3, 1}));
	for (const int Input : {2, 0, 3, 1})
	{
		FGTFlowInput P;
		P.AcqPressMask = 1u << Input;
		GTFTick(C, P, Host);
	}
	GT_CHECK(C.AcquisitionFullSuccess() && C.GetState() == EGTFlowState::Acquire);   // the result is held for 1.6 s
	GT_CHECK(GTFRun(C, 1.55, Host).empty());
	Changes = GTFRun(C, 0.1, Host);
	GT_CHECK(Changes.size() == 1 && Changes[0].To == EGTFlowState::Scan && Changes[0].bBeginScan);
	C.FillSnapshot(S);
	GT_CHECK(!S.Live.bClockRunning);                                  // the clock stops during the scan
	GTFRun(C, 4.0, Host);
	C.FillSnapshot(S);
	GT_CHECK_NEAR(S.Scan.Progress, 0.5, 0.02);
	GT_CHECK(S.Scan.bPicked && S.Scan.PickedIndex == 3 && S.Scan.StructuresRead == 2 && S.Scan.Stage == "Arc");
	Changes = GTFRun(C, 4.1, Host);
	GT_CHECK(Changes.size() == 1 && Changes[0].To == EGTFlowState::Debrief);  // Scan is 8 s
	C.FillSnapshot(S);
	GT_CHECK(S.Scan.StructuresRead == 4);
	// Debrief: initials. Stick up on the first letter, right, down on the second, ... then A after the guard.
	FGTFlowInput Up; Up.MoveY = 1;
	FGTFlowInput Right; Right.MoveX = 1;
	FGTFlowInput Down; Down.MoveY = -1;
	GTFTick(C, Up, Host); GTFTick(C, Right, Host); GTFTick(C, Down, Host);
	C.FillSnapshot(S);
	GT_CHECK(std::string(S.Debrief.Initials) == "BZA" && S.Debrief.InitialsCursor == 1);
	GT_CHECK(GTFRun(C, 0.5, Host).empty());
	GTFTick(C, GTFPress(), Host, 0.1);                                // inside the 1.5 s guard: ignored
	GT_CHECK(C.GetState() == EGTFlowState::Debrief);
	GTFRun(C, 1.2, Host);
	const FGTFlowEvents Go = GTFTick(C, GTFPress(), Host);
	GT_CHECK(Go.bStateChanged && Go.To == EGTFlowState::Recap);
	// Recap: 15 s then the Wall; the session ends.
	GT_CHECK(GTFRun(C, 14.9, Host).empty());
	Changes = GTFRun(C, 0.2, Host);
	GT_CHECK(Changes.size() == 1 && Changes[0].To == EGTFlowState::Wall && Changes[0].bEndSession);
}

GT_TEST(flow_every_state_times_out_so_an_unattended_booth_returns_to_the_wall)
{
	// A visitor starts and then does nothing at all; the run ends by lock; the loop must come back to the Wall by itself.
	FGTFlowController C = GTFMake(GTFAll);
	FGTFlowHostStatus Host;
	Host.bMissionReady = true;
	GTFTick(C, GTFPress(), Host, 1.0);
	double Total = 0.0;
	bool bSawFly = false;
	std::vector<EGTFlowState> Visited;
	while (Total < 300.0 && !(C.GetState() == EGTFlowState::Wall && Total > 1.0))
	{
		if (C.GetState() == EGTFlowState::Fly)
		{
			bSawFly = true;
			if (C.GetStateSeconds() > 20.0) { Host.bRunFinished = true; Host.Outcome = EGTRunOutcome::Locked; Host.FlightSeconds = 20.0; }
		}
		else { Host.bRunFinished = false; }
		const FGTFlowEvents E = C.Tick(1.0 / 30.0, FGTFlowInput(), Host);
		if (E.bStateChanged) { Visited.push_back(E.To); }
		Total += 1.0 / 30.0;
	}
	GT_CHECK(bSawFly && C.GetState() == EGTFlowState::Wall);
	GT_INFO("unattended loop returned to the Wall after %.1f s through %zu states", Total, Visited.size());
	// Locked skips the Scan: after Choose (auto-pick): Drop, Brief, Launch, Fly, Debrief, Recap, Wall.
	GT_CHECK(Visited.size() == 7 && Visited[2] == EGTFlowState::Launch && Visited[3] == EGTFlowState::Fly && Visited[4] == EGTFlowState::Debrief && Visited[5] == EGTFlowState::Recap && Visited[6] == EGTFlowState::Wall);
	// A run that never reports an end hits the hard cap, asks the host to abort, and still returns.
	FGTFlowController D = GTFMake({EGTAircraftId::Petrel});
	Host = FGTFlowHostStatus();
	Host.bMissionReady = true;
	GTFTick(D, GTFPress(), Host, 1.0);
	bool bAborted = false;
	double T = 0.0;
	while (T < 400.0 && !(D.GetState() == EGTFlowState::Wall && T > 1.0))
	{
		const FGTFlowEvents E = D.Tick(0.1, FGTFlowInput(), Host);
		bAborted = bAborted || E.bAbortRun;
		T += 0.1;
	}
	GT_CHECK(bAborted && D.GetState() == EGTFlowState::Wall);
	GT_INFO("a run that never ended: aborted by the hard cap, Wall again after %.1f s", T);
	// A mission that fails to load returns to the Wall with an error rather than waiting for ever.
	FGTFlowController F = GTFMake({EGTAircraftId::Petrel});
	Host = FGTFlowHostStatus();
	GTFTick(F, GTFPress(), Host, 1.0);                                 // Wall -> Brief
	GTFTick(F, GTFPress(), Host, 0.8);                                 // Brief -> Drop (starts load)
	Host.bMissionFailed = true;
	const FGTFlowEvents Err = GTFTick(F, FGTFlowInput(), Host);
	GT_CHECK(Err.bError && Err.bEndSession && F.GetState() == EGTFlowState::Wall && F.DidMissionFail());
	// ... and one that never reports ready gives up after the cap.
	FGTFlowController G = GTFMake({EGTAircraftId::Petrel});
	Host = FGTFlowHostStatus();
	GTFTick(G, GTFPress(), Host, 1.0);                                 // Wall -> Brief
	GTFTick(G, GTFPress(), Host, 0.8);                                 // Brief -> Drop (starts load)
	FGTFlowEvents Last;
	for (int I = 0; I < 400; ++I) { const FGTFlowEvents E = G.Tick(0.1, FGTFlowInput(), Host); if (E.bStateChanged) { Last = E; } }
	GT_CHECK(Last.bError && G.GetState() == EGTFlowState::Wall);
}

GT_TEST(flow_recap_returns_early_for_the_next_visitor_and_the_debrief_replay_loops)
{
	FGTFlowController C = GTFMake({EGTAircraftId::Petrel});
	FGTFlowHostStatus Host;
	Host.bMissionReady = true;
	Host.bRunFinished = true;
	Host.Outcome = EGTRunOutcome::Locked;
	Host.FlightSeconds = 10.0;
	GTFTick(C, GTFPress(), Host, 1.0);
	for (int I = 0; I < 60 * 45 && C.GetState() != EGTFlowState::Debrief; ++I) { C.Tick(1.0 / 60.0, FGTFlowInput(), Host); }   // Brief (25 s), Drop (8 s), Launch (5.2 s), Fly (ends at once)
	GT_CHECK(C.GetState() == EGTFlowState::Debrief);
	// Replay: plays at 1x, doubles on the rate button, pauses, and wraps at the flight length.
	FGTFlowSnapshot S;
	GTFRun(C, 2.0, Host);
	C.FillSnapshot(S);
	GT_CHECK_NEAR(S.Debrief.ReplayTimeSeconds, 2.0, 0.05);
	FGTFlowInput Rate; Rate.bReplayRate = true;
	GTFTick(C, Rate, Host);
	GTFRun(C, 3.0, Host);
	C.FillSnapshot(S);
	GT_CHECK(S.Debrief.ReplayRate == 2 && S.Debrief.ReplayTimeSeconds > 7.5 && S.Debrief.ReplayTimeSeconds < 8.5);
	GTFRun(C, 2.0, Host);                                             // past 10 s: wraps
	C.FillSnapshot(S);
	GT_CHECK(S.Debrief.ReplayTimeSeconds < 4.0);
	FGTFlowInput Pause; Pause.bReplayPlayPause = true;
	GTFTick(C, Pause, Host);
	const double Frozen = S.Debrief.ReplayTimeSeconds;
	GTFRun(C, 1.0, Host);
	C.FillSnapshot(S);
	GT_CHECK_NEAR(S.Debrief.ReplayTimeSeconds, Frozen, 0.05);
	// Debrief to Recap by timeout (20 s), then any button returns to the Wall at once after the 1 s guard.
	GTFRun(C, 20.0 - C.GetStateSeconds() + 0.1, Host);
	GT_CHECK(C.GetState() == EGTFlowState::Recap);
	// The booth default: the Recap never times out, staff press Next flight (only the master autoplay sets bRecapAutoAdvance).
	C.Config.bRecapAutoAdvance = false;
	GTFRun(C, 300.0, Host);
	GT_CHECK(C.GetState() == EGTFlowState::Recap);
	const FGTFlowEvents E = GTFTick(C, GTFPress(), Host);
	GT_CHECK(E.bStateChanged && E.To == EGTFlowState::Wall && E.bEndSession);
	// State serial increments on every change.
	GT_CHECK(C.GetSerial() > 5);
}

// ---------------------------------------------------------------------------------------------------------------------
// The whole loop in miniature: the director's logic with the real core, mission and builders, minus Unreal.
// ---------------------------------------------------------------------------------------------------------------------
#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <iterator>

#include "Flight/GTFlightRun.h"
#include "Flight/GTRoutePilot.h"
#include "Flow/GTCapabilityLog.h"
#include "Flow/GTDebriefBuilder.h"
#include "Greybox/GTGreyboxMission.h"
#include "Greybox/GTRelayCompound.h"

namespace
{
/** The director's logic with the real core and mission data, minus Unreal. Returns the final summary and the states visited. */
void GTHeadlessSession(const char* MissionId, const char* Label, const FGTAircraftSpec* SpecOverride, double PreferredAglM, double StartAglOverrideM, EGTRunOutcome& OutOutcome, std::vector<EGTFlowState>& OutVisited, FGTFlowSnapshot& OutSnap)
{
	std::string Here = __FILE__;
	const size_t Slash = Here.find_last_of('/');
	const std::string Root = (Slash == std::string::npos ? std::string(".") : Here.substr(0, Slash)) + "/../..";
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
	FGTGreyboxMission M;
	std::string Error;
	GT_CHECK_MSG(GTLoadGreyboxMission(Text, Reader, "PETREL", MissionId, M, Error), "%s", Error.c_str());
	// With no id, PETREL resolves to the first visible real (non-synthetic) mission in missions.json (since 2026-11-09 real_petrel_snake; the Milford
	// revisions are hidden and are loaded here by their exact id). The tests below that do not pass an id therefore fly the Snake River.
	GT_CHECK_MSG(!M.bSynthetic && (MissionId[0] == 0 ? M.MissionId == "real_petrel_snake" : M.MissionId == MissionId), "PETREL did not resolve to the expected real mission: %s", M.MissionId.c_str());
	FGTGridGroundQuery Ground(&M.Ground);
	FGTGridFloorQuery Floor(&M.Floor);
	const FGTRelayCompound Compound = GTBuildRelayCompound(M.RelayEastM, M.RelayNorthM, 0.0, &Ground);
	const std::vector<FGTStructureInfo> Structures = GTClassifyRelayCompound(Compound, &Floor);

	FGTFlowController Flow;
	Flow.SetFinishedAircraft({EGTAircraftId::Petrel});
	Flow.SetScanStructureCount(static_cast<int>(Structures.size()));
	Flow.SetPickedStructure(Compound.MastIndex);
	Flow.Reset();
	FGTCapabilityLog Log;
	FGTFlowSnapshot& Snap = OutSnap;
	FGTFlightRun Run;
	FGTFlowHostStatus Host;
	std::vector<EGTFlowState>& Visited = OutVisited;
	bool bLaunched = false;
	FGTMissionSpec Spec = M.Spec;
	if (StartAglOverrideM > 0.0) { Spec.StartAglM = StartAglOverrideM; }
	bool bLowered = false;
	GTAdjustStartHeight(Spec, Ground, Floor, 5.0, 0.6, &bLowered);   // what the pawn does before each run
	FGTRoutePilotConfig PilotConfig;
	PilotConfig.PreferredAglM = PreferredAglM;
	FGTRoutePilot Pilot(Spec.Route, PilotConfig);
	const double Dt = 1.0 / 60.0;
	FGTFlowInput Press;
	Press.bConfirm = true;
	Press.bAnyButton = true;
	int LastActive = -1;
	for (int Frame = 0; Frame < 60 * 400; ++Frame)
	{
		const FGTFlowInput Input = Frame == 30 ? Press : FGTFlowInput();
		Host.bMissionReady = bLaunched || Flow.GetState() == EGTFlowState::Drop;
		Host.bRunFinished = Flow.GetState() == EGTFlowState::Fly && Run.IsFinished();
		Host.Outcome = Run.GetOutcome();
		Host.FlightSeconds = Run.GetElapsedSeconds();
		Host.AcquisitionSeed = 0x5EEDull;
		FGTFlowInput Frame_Input = Input;
		if (Flow.GetState() == EGTFlowState::Acquire)   // the visitor enters the shown sequence: the input now prompted, once
		{
			FGTFlowSnapshot AcqSnap;
			Flow.FillSnapshot(AcqSnap);
			if (AcqSnap.Acquisition.State == EGTAcqState::Entering && AcqSnap.Acquisition.Active >= 0 && AcqSnap.Acquisition.Active != LastActive)
			{
				LastActive = AcqSnap.Acquisition.Active;
				Frame_Input.AcqPressMask = 1u << AcqSnap.Acquisition.Sequence[static_cast<size_t>(AcqSnap.Acquisition.Active)];
			}
		}
		else { LastActive = -1; }
		const FGTFlowEvents E = Flow.Tick(Dt, Frame_Input, Host);
		if (E.bNewSession) { Log.BeginSession(99, M.MissionId, "PETREL", M.bSynthetic); }
		if (E.bStartRun) { Run.Start(Spec, &Ground, &Floor, 1, false, SpecOverride); bLaunched = true; }
		if (E.bStateChanged) { Visited.push_back(E.To); }
		if (Flow.GetState() == EGTFlowState::Fly && Run.IsRunning()) { Run.StepTick(Pilot.GetInput(Run)); Run.StepTick(Pilot.GetInput(Run)); }   // 120 Hz against a 60 Hz frame
		if (Flow.GetState() == EGTFlowState::Debrief && !Snap.Debrief.bValid)
		{
			FGTRunSummary Summary = Run.GetSummary();
			GTApplyAcquisition(Summary, Flow.GetAcquisitionResult(), Flow.AcquisitionAttempted());
			GTBuildDebrief(Summary, Run.GetTrack(), Structures, Snap.Debrief);
		}
		Log.Advance(Dt);
		Log.RecordTiles(120);
		if (E.bEndSession) { break; }
	}
	Flow.FillSnapshot(Snap);
	GT_CHECK(Snap.State == EGTFlowState::Wall);
	GT_CHECK(Visited.size() >= 5 && Visited.front() == EGTFlowState::Brief && Visited.back() == EGTFlowState::Wall);
	GT_CHECK(Snap.Debrief.bValid && Snap.Debrief.Track.size() > 10);
	OutOutcome = Snap.Debrief.Outcome;
	const bool bScan = std::find(Visited.begin(), Visited.end(), EGTFlowState::Scan) != Visited.end();
	// Invariant of the loop: the Scan happens exactly when the goal was reached.
	GT_CHECK_MSG(bScan == (OutOutcome == EGTRunOutcome::Complete), "%s: scan %d but outcome %s", Label, bScan ? 1 : 0, GTOutcomeText(OutOutcome));
	GT_INFO("%s [%s]: start height %.1f m above ground%s; session through %zu states (%s); outcome %s, flight %.1f s (par %.0f s), exposed %.2f s in %zu seen segments, closest call %.1f m, facilities %d hidden %d seen",
		Label, M.MissionId.c_str(), Spec.StartAglM > 0.0 ? Spec.StartAglM : 40.0, bLowered ? " (lowered by the start rule)" : "", Visited.size(), bScan ? "with the Scan" : "no Scan", GTOutcomeText(OutOutcome), Snap.Debrief.FlightSeconds, Spec.ParSeconds,
		Snap.Debrief.ExposureSeconds, Snap.Debrief.SeenSegments.size(), Snap.Debrief.ClosestCallM, Snap.Debrief.FacilitiesHidden, Snap.Debrief.FacilitiesSeen);
	// Visitors only see capabilities that rendered: tiles yes (recorded), vector, splats and Cesium styling no.
	const auto Entries = Log.Entries();
	GT_CHECK(Entries[0].bRendered && !Entries[1].bRendered && !Entries[2].bRendered && !Entries[3].bRendered);
}
}

GT_TEST(real_petrel_milford_flows_end_to_end_with_the_stock_assist_and_reports_the_outcome)
{
	// Stock PETREL assist (minimum 20 m above ground, preferred 45 m), the follower holds 40 m. The outcome is REPORTED, not asserted:
	// it is mission design (see GREYBOX.md); the invariants of the loop are asserted.
	EGTRunOutcome Outcome = EGTRunOutcome::None;
	std::vector<EGTFlowState> Visited;
	FGTFlowSnapshot Snap;
	GTHeadlessSession("real_petrel_milford_r2", "stock assist", nullptr, 40.0, 0.0, Outcome, Visited, Snap);   // pinned by id: with no id PETREL flies the Snake River now
}

GT_TEST(real_petrel_milford_first_pass_by_id_flows_end_to_end_and_reports_the_outcome)
{
	// The superseded first mission is kept in missions.json; it still loads by id and flows.
	EGTRunOutcome Outcome = EGTRunOutcome::None;
	std::vector<EGTFlowState> Visited;
	FGTFlowSnapshot Snap;
	GTHeadlessSession("real_petrel_milford", "stock assist", nullptr, 40.0, 0.0, Outcome, Visited, Snap);
}

GT_TEST(real_petrel_milford_flows_end_to_end_with_a_low_assist_and_completes_through_the_scan)
{
	// With an assist minimum and preferred height of 8 m (a data change in the aircraft profile) the follower completes the real
	// mission real_petrel_milford_r2 (47.4 s, 1.44 s exposed per the coordinator's run). Asserted: the Scan state is reached, which only happens on
	// completion, so a data change that breaks completion must be looked at.
	FGTAircraftSpec Low = GTGetAircraftSpec(EGTAircraftId::Petrel);
	Low.Assist.MinAglM = 8.0;
	Low.Assist.PreferredAglM = 8.0;
	EGTRunOutcome Outcome = EGTRunOutcome::None;
	std::vector<EGTFlowState> Visited;
	FGTFlowSnapshot Snap;
	GTHeadlessSession("real_petrel_milford_r2", "low assist (8 m)", &Low, 8.0, 8.0, Outcome, Visited, Snap);
	GT_CHECK_MSG(Outcome == EGTRunOutcome::Complete, "low-assist PETREL did not complete: %s", GTOutcomeText(Outcome));
	GT_CHECK(std::find(Visited.begin(), Visited.end(), EGTFlowState::Scan) != Visited.end());
	GT_CHECK(Snap.Debrief.ExposureSeconds < 6.0 && Snap.Debrief.Contacts == 0);
}

GT_TEST(flow_state_serial_increments_by_one_on_every_state_change)
{
	FGTFlowController C = GTFMake({EGTAircraftId::Petrel});
	FGTFlowHostStatus Host;
	Host.bMissionReady = true;
	GTFTick(C, GTFPress(), Host, 1.0);
	uint32_t Last = C.GetSerial();
	int Changes = 0;
	for (int I = 0; I < 60 * 400 && Changes < 6; ++I)
	{
		Host.bRunFinished = C.GetState() == EGTFlowState::Fly && C.GetStateSeconds() > 5.0;
		Host.Outcome = EGTRunOutcome::Complete;
		Host.FlightSeconds = 5.0;
		const FGTFlowEvents E = C.Tick(1.0 / 60.0, FGTFlowInput(), Host);
		FGTFlowSnapshot S;
		C.FillSnapshot(S);
		GT_CHECK(S.StateSerial == C.GetSerial());
		if (E.bStateChanged) { GT_CHECK_EQ(C.GetSerial(), Last + 1); Last = C.GetSerial(); ++Changes; }
		else { GT_CHECK_EQ(C.GetSerial(), Last); }
	}
	GT_CHECK(Changes >= 6);
}

GT_TEST(start_height_is_lowered_when_the_mission_would_start_exposed)
{
	struct FG final : IGTGroundQuery { bool GetGroundHeightM(double, double, double& O) const override { O = 100.0; return true; } } Ground;
	struct FF final : IGTFloorQuery { double Agl = 59.0; bool GetFloorHeightM(double, double, double& O) const override { O = 100.0 + Agl; return true; } } Floor;
	FGTMissionSpec Spec;
	Spec.Aircraft = EGTAircraftId::Petrel;
	Spec.StartAglM = 70.0;
	bool bChanged = false;
	double Used = GTAdjustStartHeight(Spec, Ground, Floor, 5.0, 0.6, &bChanged);
	GT_CHECK(bChanged && Used < 59.0 && Used >= 20.0 && Spec.StartAglM == Used);   // 0.6 * 59 = 35.4, above PETREL's 20 m minimum
	GT_INFO("start height 70 m above a floor 59 m above ground became %.1f m", Used);
	// Already hidden: unchanged. Floor lower than the minimum assist height: left alone (nothing can hide it).
	FGTMissionSpec Hidden;
	Hidden.Aircraft = EGTAircraftId::Petrel;
	Hidden.StartAglM = 30.0;
	Used = GTAdjustStartHeight(Hidden, Ground, Floor, 5.0, 0.6, &bChanged);
	GT_CHECK(!bChanged && Used == 30.0);
	Floor.Agl = 10.0;
	FGTMissionSpec Low;
	Low.Aircraft = EGTAircraftId::Petrel;
	Low.StartAglM = 70.0;
	Used = GTAdjustStartHeight(Low, Ground, Floor, 5.0, 0.6, &bChanged);
	GT_CHECK(Used >= 20.0 - 1e-9);                                                  // never below the aircraft's own minimum
}


// ---------------------------------------------------------------------------------------------------------------------
// Playability of the resolved real PETREL mission with the STOCK assist (minimum 20 m above ground).
// ---------------------------------------------------------------------------------------------------------------------

namespace
{
	/** Wraps the route follower and, after DiveArcM of route, pushes the climb stick down until the assist's preferred height is Target. */
	struct FGTLateDivePilot final : IGTInputSource
	{
		FGTRoutePilot Inner;
		double DiveArcM, TargetM;
		FGTLateDivePilot(const std::vector<FGTRoutePoint>& Route, const FGTRoutePilotConfig& C, double Arc, double Target) : Inner(Route, C), DiveArcM(Arc), TargetM(Target) {}
		FGTPilotInput GetInput(const FGTFlightRun& Run) override
		{
			FGTPilotInput In = Inner.GetInput(Run);
			if (Inner.GetProgressM() > DiveArcM && Run.GetAssist().PreferredAglM > TargetM + 0.2) { In.Climb = -1.0; }
			return In;
		}
	};
}

GT_TEST(real_petrel_playability_sweep_with_the_stock_assist_reports_each_line_and_the_lock_margin)
{
	std::string Here = __FILE__;
	const size_t Slash = Here.find_last_of('/');
	const std::string Root = (Slash == std::string::npos ? std::string(".") : Here.substr(0, Slash)) + "/../..";
	std::ifstream In(Root + "/Config/missions.json", std::ios::binary);
	if (!In) { GT_CHECK_MSG(false, "Config/missions.json missing"); return; }
	const std::string Text((std::istreambuf_iterator<char>(In)), std::istreambuf_iterator<char>());
	const FGTReadProjectFile Reader = [Root](const std::string& Rel, std::vector<uint8_t>& Out)
	{
		std::ifstream F(Root + "/" + Rel, std::ios::binary);
		if (!F) { return false; }
		Out.assign(std::istreambuf_iterator<char>(F), std::istreambuf_iterator<char>());
		return true;
	};
	FGTGreyboxMission M;
	std::string Error;
	GT_CHECK_MSG(GTLoadGreyboxMission(Text, Reader, "PETREL", "", M, Error), "%s", Error.c_str());
	if (M.MissionId.empty()) { return; }
	FGTGridGroundQuery Ground(&M.Ground);
	FGTGridFloorQuery Floor(&M.Floor);
	GT_INFO("%s: route %.0f m, par %.0f s, lock %.1f s decay %.2f per s, start %.0f m above ground (stock assist: minimum 20 m)", M.MissionId.c_str(), M.RouteLengthM, M.Spec.ParSeconds, M.Spec.Lock.LockSeconds, M.Spec.Lock.DecayPerSecond, M.Spec.StartAglM);
	struct FRow { const char* Label; double Speed, Pref, DiveArc, LockSeconds; };
	const FRow Rows[] = {
		{"follow at the start height", 1.0, 0.0, -1.0, 0.0}, {"follow at the start height", 1.2, 0.0, -1.0, 0.0},
		{"hug 20 m early", 1.0, 20.0, -1.0, 0.0}, {"hug 22 m early", 1.0, 22.0, -1.0, 0.0}, {"hug 25 m early", 1.0, 25.0, -1.0, 0.0}, {"hug 28 m early", 1.0, 28.0, -1.0, 0.0}, {"hug 30 m early", 1.0, 30.0, -1.0, 0.0},
		{"hug 20 m early", 1.2, 20.0, -1.0, 0.0}, {"hug 25 m early", 1.2, 25.0, -1.0, 0.0}, {"hug 25 m early", 1.5, 25.0, -1.0, 0.0}, {"hug 20 m early", 1.5, 20.0, -1.0, 0.0},
		{"dive to 24 m after arc 190", 1.0, 24.0, 190.0, 0.0}, {"dive to 24 m after arc 250", 1.0, 24.0, 250.0, 0.0},
		{"hug 20 m early, lock 4.5 s", 1.0, 20.0, -1.0, 4.5}, {"hug 25 m early, lock 4.5 s", 1.0, 25.0, -1.0, 4.5}, {"hug 28 m early, lock 4.5 s", 1.0, 28.0, -1.0, 4.5},
		{"dive to 24 m after arc 190, lock 4.5 s", 1.0, 24.0, 190.0, 4.5}, {"hug 25 m early, lock 6.0 s", 1.0, 25.0, -1.0, 6.0},
	};
	int CleanWinners = 0;
	for (const FRow& Row : Rows)
	{
		FGTMissionSpec Spec = M.Spec;
		if (Row.LockSeconds > 0.0) { Spec.Lock.LockSeconds = Row.LockSeconds; }
		FGTFlightRun Run;
		Run.Start(Spec, &Ground, &Floor, 1, false);
		FGTRoutePilotConfig C;
		C.SpeedFraction = Row.Speed;
		C.PreferredAglM = Row.DiveArc >= 0.0 ? 0.0 : Row.Pref;
		FGTLateDivePilot Pilot(Spec.Route, C, Row.DiveArc >= 0.0 ? Row.DiveArc : 1.e9, Row.Pref);
		double PeakLock = 0.0, MinAgl = 1.e9;
		while (Run.IsRunning())
		{
			Run.StepTick(Pilot.GetInput(Run));
			PeakLock = std::max(PeakLock, Run.GetExposure().LockTimerSeconds);
			double A = 0.0;
			if (Run.GetAglM(A)) { MinAgl = std::min(MinAgl, A); }
		}
		const FGTRunSummary S = Run.GetSummary();
		GT_INFO("%-40s %.1fx: %-9s %5.1f s, exposed %.2f s, peak lock %.2f of %.1f s, closest call %.1f m, lowest %.1f m above ground, contacts %d", Row.Label, Row.Speed, GTOutcomeText(S.Outcome),
			S.FlightSeconds, S.ExposureSeconds, PeakLock, Spec.Lock.LockSeconds, S.ClosestCallM, MinAgl, S.Contacts);
		GT_CHECK(S.Outcome != EGTRunOutcome::Faulted);
		GT_CHECK(S.Contacts == 0);
		if (Row.LockSeconds == 0.0 && Row.Speed == 1.0 && Row.DiveArc < 0.0 && Row.Pref >= 20.0 && Row.Pref <= 28.0 && S.Outcome == EGTRunOutcome::Complete) { ++CleanWinners; }
	}
	// Playability gate: with the mission's own lock config, a sensible pilot (hug 20 to 28 m at cruise) should win. Enforced when
	// GT_PLAYABILITY_GATE=1 is set (the data is tuned by gt-radar and gt-world); otherwise reported.
	const char* Gate = std::getenv("GT_PLAYABILITY_GATE");
	GT_INFO("clean-line winners with the mission's own lock config: %d of 5 (hug 20, 22, 25, 28 m at cruise; the sweep above also lists 30 m)", CleanWinners);
	if (Gate && Gate[0] == '1') { GT_CHECK_MSG(CleanWinners >= 3, "the mission is not winnable by a sensible pilot with its own lock config (%d of 5 winning lines)", CleanWinners); }
}

// ---------------------------------------------------------------------------------------------------------------------
// Autopilot and screenshot planner (unattended runs)
// ---------------------------------------------------------------------------------------------------------------------
#include "Flow/GTFlowAutopilot.h"
#include "Flow/GTFlowShotPlanner.h"

GT_TEST(autopilot_walks_the_whole_loop_and_the_shot_planner_names_one_picture_per_state)
{
	for (int Finished = 1; Finished <= 3; Finished += 2)   // one finished aircraft (Choose skipped) and three (Choose shown)
	{
		std::vector<EGTAircraftId> List = {EGTAircraftId::Petrel};
		if (Finished == 3) { List = GTFAll; }
		FGTFlowController Flow = GTFMake(List);
		FGTFlowAutopilot Pilot;
		FGTFlowShotPlanner Planner;
		FGTFlowHostStatus Host;
		Host.bMissionReady = true;
		std::vector<std::string> Shots;
		std::vector<EGTFlowState> Visited;
		double Real = 0.0;
		bool bDone = false;
		const double Dt = 1.0 / 30.0;
		for (int I = 0; I < 30 * 300 && !bDone; ++I)
		{
			FGTFlowSnapshot S;
			Flow.FillSnapshot(S);
			Host.bRunFinished = Flow.GetState() == EGTFlowState::Fly && Flow.GetStateSeconds() > 12.0;   // the scripted pilot reaches the goal after 12 s
			Host.Outcome = EGTRunOutcome::Complete;
			Host.FlightSeconds = 12.0;
			const FGTFlowInput In = Pilot.Next(Flow.GetState(), Flow.GetStateSeconds(), Flow.GetSerial(), &S.Acquisition);
			const FGTFlowEvents E = Flow.Tick(Dt, In, Host);
			Flow.FillSnapshot(S);
			const double Progress = Flow.GetState() == EGTFlowState::Fly ? Flow.GetStateSeconds() / 12.0 : 0.0;
			for (const FGTShotOrder& O : Planner.Update(Dt, S.State, S.StateSerial, S.StateSeconds, Progress, S.Mission.Lens)) { Shots.push_back(O.Name); }
			if (E.bStateChanged) { Visited.push_back(E.To); }
			if (E.bEndSession) { bDone = true; }
			Real += Dt;
		}
		GT_CHECK_MSG(bDone, "the autopilot did not finish the loop (%d finished aircraft)", Finished);
		std::string Joined;
		for (const std::string& N : Shots) { Joined += N + " "; }
		GT_INFO("%d finished aircraft: loop done in %.1f s through %zu states; pictures: %s", Finished, Real, Visited.size(), Joined.c_str());
		auto Has = [&](const char* Name) { return std::find(Shots.begin(), Shots.end(), Name) != Shots.end(); };
		GT_CHECK(Has("wall") && Has("drop") && Has("brief") && !Has("brief_lens") && Has("fly") && Has("fly_mid") && Has("scan") && Has("scan_end") && Has("debrief") && Has("recap"));
		GT_CHECK(Has("choose") == (Finished == 3));
		GT_CHECK_EQ(std::count(Shots.begin(), Shots.end(), std::string("fly_mid")), 1);
	}
	// The planner drops a picture whose state has already ended.
	FGTFlowShotPlanner P;
	P.Update(0.0, EGTFlowState::Wall, 1, 0.0, 0.0, EGTLens::Exposure);
	const auto Due = P.Update(0.5, EGTFlowState::Choose, 2, 0.0, 0.0, EGTLens::Exposure);
	GT_CHECK(Due.empty() && P.GetDropped() == 0);
	const auto Later = P.Update(2.0, EGTFlowState::Choose, 2, 2.0, 0.0, EGTLens::Exposure);
	GT_CHECK(Later.size() == 1 && Later[0].Name == "choose" && P.GetDropped() == 1);   // the Wall picture was due while Choose was showing: dropped
}

GT_TEST(flow_debrief_input_extends_timeout_crashed_x_reaches_recap_and_back_nav_works)
{
	// [Gemini GEM-UI-2] Back navigation (Choose -> Wall, Brief -> Choose), Debrief idle timer reset on input,
	// crashed Debrief X -> Recap (QR access) vs A -> Fly again, and kiosk Recap auto-return.
	FGTFlowController C = GTFMake(GTFAll);
	C.Config.bRecapAutoAdvance = false;
	C.Config.bKiosk = true;
	C.Config.RecapIdleSeconds = 75.0;
	FGTFlowHostStatus Host;
	Host.bMissionReady = true;
	FGTFlowInput Back; Back.bBack = true;

	// Choose -> Wall on Back.
	GTFTick(C, GTFPress(), Host, 1.0);
	GT_CHECK(C.GetState() == EGTFlowState::Choose);
	GTFTick(C, Back, Host, 0.5);
	GT_CHECK(C.GetState() == EGTFlowState::Wall);

	// [Gemini GEM-R2] Wall -> Choose -> Brief (zero loading!) -> Choose on Back, preserving selected aircraft.
	GTFTick(C, GTFPress(), Host, 1.0);
	const FGTFlowEvents ToBrief = GTFTick(C, GTFPress(), Host, 0.5);
	GT_CHECK(C.GetState() == EGTFlowState::Brief && !ToBrief.bLoadMission);
	GTFTick(C, Back, Host, 0.8);
	GT_CHECK(C.GetState() == EGTFlowState::Choose);

	// Advance to crashed Debrief: Choose -> Brief -> Drop (bLoadMission) -> Launch -> Fly.
	GTFTick(C, GTFPress(), Host, 0.5);                                   // Choose -> Brief
	const FGTFlowEvents ToDrop = GTFTick(C, GTFPress(), Host, 0.8);      // Brief -> Drop
	GT_CHECK(C.GetState() == EGTFlowState::Drop && ToDrop.bLoadMission);
	GTFRun(C, 8.2, Host);                                                // Drop -> Launch
	GTFRun(C, 5.5, Host);                                                // Launch -> Fly
	GT_CHECK(C.GetState() == EGTFlowState::Fly);
	Host.bRunFinished = true; Host.Outcome = EGTRunOutcome::Crashed; Host.FlightSeconds = 15.0;
	GTFRun(C, 2.0, Host);                                                // 1.8 s crash beat -> Debrief
	GT_CHECK(C.GetState() == EGTFlowState::Debrief);

	// 15 s idle, then move initials -> resets the 20 s idle timer so another 15 s still stays in Debrief.
	GTFRun(C, 15.0, Host);
	GT_CHECK(C.GetState() == EGTFlowState::Debrief);
	FGTFlowInput Up; Up.MoveY = 1;
	GTFTick(C, Up, Host);
	GTFRun(C, 15.0, Host);
	GT_CHECK(C.GetState() == EGTFlowState::Debrief);
	GT_CHECK(C.GetDebriefRemainingSeconds() > 4.0);

	// Press X (bCycleLens) on crashed Debrief -> Recap (QR access!).
	FGTFlowInput XBtn; XBtn.bCycleLens = true;
	const FGTFlowEvents ToRecap = GTFTick(C, XBtn, Host);
	GT_CHECK(ToRecap.bStateChanged && ToRecap.To == EGTFlowState::Recap && !ToRecap.bFlyAgain);

	// Kiosk Recap auto-returns to Wall after RecapIdleSeconds (75 s).
	GTFRun(C, 74.0, Host);
	GT_CHECK(C.GetState() == EGTFlowState::Recap);
	GTFRun(C, 2.0, Host);
	GT_CHECK(C.GetState() == EGTFlowState::Wall);
}

GT_TEST(idle_autoplay_runs_5_minutes_on_the_wall_only_and_any_press_in_the_demo_goes_to_mission_select)
{
	// Jake, 2026-12-02: autoplay after 5 minutes unattended on the Wall; no other screen starts it; any button during the demo returns to the mission select.
	FGTFlowHostStatus Host;
	Host.bWorldReady = true;
	FGTFlowController W = GTFMake(GTFAll);
	W.Config.IdleAttractSeconds = 300.0;
	GTFRun(W, 299.0, Host);
	GT_CHECK(W.GetState() == EGTFlowState::Wall);
	FGTFlowInput Touch; Touch.MoveX = 1;
	GTFTick(W, Touch, Host);                                        // a touch restarts the clock
	GTFRun(W, 299.0, Host);
	GT_CHECK(W.GetState() == EGTFlowState::Wall);                  // 299 s since the touch, not 598 s from the start
	GTFRun(W, 2.0, Host);
	GT_CHECK(W.GetState() == EGTFlowState::Drop && W.IsAttractDemo());
	const FGTFlowEvents Out = GTFTick(W, GTFPress(), Host);        // any button in the demo
	GT_CHECK(Out.bStateChanged && Out.To == EGTFlowState::Choose && Out.bSkipBoardRecord && !W.IsAttractDemo());
	// A visitor who sits on the mission select (or anywhere but the Wall) never triggers it.
	FGTFlowController C = GTFMake(GTFAll);
	C.Config.bChooseAutoAdvance = false;
	C.Config.IdleAttractSeconds = 300.0;
	GTFRun(C, 2.0, Host);
	GT_CHECK(GTFTick(C, GTFPress(), Host).To == EGTFlowState::Choose);
	GTFRun(C, 900.0, Host);
	GT_CHECK(C.GetState() == EGTFlowState::Choose && !C.IsAttractDemo());
	// Off (0): never starts.
	FGTFlowController Off = GTFMake(GTFAll);
	GTFRun(Off, 900.0, Host);
	GT_CHECK(Off.GetState() == EGTFlowState::Wall && !Off.IsAttractDemo());
}

GT_TEST(post_mission_walk_away_returns_the_recap_to_the_wall_after_120s_untouched_and_counts_down_the_last_30s)
{
	// Jake, 2026-12-02: the Debrief and the Recap ("What you just saw") left untouched for 2 minutes go back to the Wall; a minimal countdown shows in the last 30 s.
	FGTFlowController C = GTFMake(GTFAll);
	C.Config.bRecapAutoAdvance = false;
	C.Config.bKiosk = true;                       // the kiosk's older 75 s Recap timer gives way to the 120 s rule
	C.Config.PostMissionReturnSeconds = 120.0;
	C.Config.IdleAttractSeconds = 100.0;          // shorter than the walk-away: Debrief and Recap are the walk-away's, so no attract flight starts first
	FGTFlowHostStatus Host;
	Host.bMissionReady = true;
	GTFTick(C, GTFPress(), Host, 1.0);            // Wall -> Choose
	GTFTick(C, GTFPress(), Host, 0.5);            // Choose -> Brief
	GTFTick(C, GTFPress(), Host, 0.8);            // Brief -> Drop
	GTFRun(C, 8.2, Host);                         // Drop -> Launch
	GTFRun(C, 5.5, Host);                         // Launch -> Fly
	GT_CHECK(C.GetState() == EGTFlowState::Fly);
	Host.bRunFinished = true; Host.Outcome = EGTRunOutcome::Crashed; Host.FlightSeconds = 15.0;
	GTFRun(C, 2.0, Host);                         // the 1.8 s crash beat, then the Debrief: the clock starts here
	GT_CHECK(C.GetState() == EGTFlowState::Debrief);
	FGTFlowSnapshot Snap;
	C.FillSnapshot(Snap);
	GT_CHECK(Snap.PostMissionReturnSecondsRemaining < 0.0);                // 120 s left: nothing on screen yet
	GTFRun(C, 25.0, Host);
	GT_CHECK(C.GetState() == EGTFlowState::Recap);                          // the Debrief's own 20 s timeout; the clock carries on
	GTFRun(C, 70.0, Host);                                                  // about 95 s untouched: past the kiosk's 75 s and not yet at the idle autoplay's 100 s
	GT_CHECK(C.GetState() == EGTFlowState::Recap);
	C.FillSnapshot(Snap);
	GT_CHECK(Snap.PostMissionReturnSecondsRemaining > 20.0 && Snap.PostMissionReturnSecondsRemaining < 30.0);   // inside the last 30 s: the countdown shows
	GT_CHECK_NEAR(Snap.PostMissionWarnSeconds, 30.0, 1.0e-9);
	FGTFlowInput Touch; Touch.MoveX = 1;
	GTFTick(C, Touch, Host);                                                // a touch restarts the whole clock and hides the countdown again
	C.FillSnapshot(Snap);
	GT_CHECK(Snap.PostMissionReturnSecondsRemaining < 0.0);
	GTFRun(C, 119.0, Host);
	GT_CHECK(C.GetState() == EGTFlowState::Recap);                          // 119 s since the touch: still the visitor's screen
	C.FillSnapshot(Snap);
	GT_CHECK(Snap.PostMissionReturnSecondsRemaining > 0.0 && Snap.PostMissionReturnSecondsRemaining < 1.5);
	const std::vector<FGTFlowEvents> Back = GTFRun(C, 2.0, Host);
	GT_CHECK(Back.size() == 1 && Back[0].To == EGTFlowState::Wall && Back[0].bEndSession);   // back to the Wall, the session closed as A on the Recap does
	GT_CHECK(C.GetState() == EGTFlowState::Wall && !C.IsAttractDemo());
	GTFRun(C, 90.0, Host);
	GT_CHECK(C.GetState() == EGTFlowState::Wall);                           // the Wall waits a fresh idle period before any attract flight
	GTFRun(C, 15.0, Host);
	GT_CHECK(C.GetState() == EGTFlowState::Drop && C.IsAttractDemo());      // then the normal idle autoplay takes over
	// Off by default (the other tests and the autopilot soak): the Recap waits for staff as ever, and the snapshot shows no countdown.
	FGTFlowController Off = GTFMake(GTFAll);
	Off.Config.bRecapAutoAdvance = false;
	GT_CHECK(Off.GetPostMissionRemainingSeconds() < 0.0);
}
