// TERRAIN RUN ARCADE (Jake, 2026-12-07): the fifth aircraft is unlocked inside one play session by an ACE RUN (Arcade/GTArcadeUnlocks.h) and locked again when the session ends.
#include "Arcade/GTArcadeFlow.h"
#include "Arcade/GTArcadeUnlocks.h"
#include "Flow/GTFlowController.h"
#include "GTTestHarness.h"

#include <string>

namespace
{
	/** A flight that meets every part of the rule: finished, 9 of 9 gates, 2.2 s under par, the full target scan. */
	FGTRunSummary GTAUAce()
	{
		FGTRunSummary R;
		R.AircraftId = "PETREL";
		R.MissionId = "vr_petrel_kauai_waimea";
		R.Outcome = EGTRunOutcome::Complete;
		R.ParSeconds = 33.2;
		R.FlightSeconds = 31.0;
		R.GatesTotal = 9;
		R.GatesPassed = 9;
		R.GatesMissed = 0;
		R.bAcquisitionAttempted = true;
		R.bAcquisitionSuccess = true;
		R.AcquisitionEntered = 4;
		return R;
	}

	FGTRunSummary GTAUWith(EGTRunOutcome Outcome)
	{
		FGTRunSummary R = GTAUAce();
		R.Outcome = Outcome;
		return R;
	}

	FGTRunSummary GTAUMissedGate()
	{
		FGTRunSummary R = GTAUAce();
		R.GatesPassed = 8;
		R.GatesMissed = 1;
		return R;
	}

	FGTRunSummary GTAUOverPar()
	{
		FGTRunSummary R = GTAUAce();
		R.FlightSeconds = R.ParSeconds + 0.1;
		return R;
	}

	FGTRunSummary GTAUScanFailed()
	{
		FGTRunSummary R = GTAUAce();
		R.bAcquisitionSuccess = false;
		R.AcquisitionEntered = 3;
		return R;
	}

	/** A session with a flight under way, as the game has it when a result arrives. */
	GTArcade::FUnlockSession GTAUFlying()
	{
		GTArcade::FUnlockSession S;
		S.Begin();
		S.StartRun();
		return S;
	}

	FGTFlowController GTAUFlow(double IdleAttractSeconds = 0.0)
	{
		FGTFlowController C;
		C.Config.bWallAnyButtonStarts = true;
		C.Config.bModeSelect = true;
		C.Config.IdleReturnSeconds = GTArcade::kIdleReturnSeconds;
		C.Config.IdleAttractSeconds = IdleAttractSeconds;
		C.SetFinishedAircraft({EGTAircraftId::Petrel, EGTAircraftId::Halcyon});
		C.Reset();
		return C;
	}

	/** One flow tick with the hooks the game applies (the list at the top of GTArcadeUnlocks.h). */
	FGTFlowEvents GTAUTick(FGTFlowController& C, GTArcade::FUnlockSession& S, double Dt, const FGTFlowInput& In = FGTFlowInput())
	{
		const FGTFlowHostStatus Host;
		const FGTFlowEvents E = C.Tick(Dt, In, Host);
		if (E.bEndSession) { S.End(); }
		if (E.bNewSession && !C.IsAttractDemo()) { S.Begin(); }
		if (E.bStartRun) { S.StartRun(); }
		return E;
	}
}

GT_TEST(arcade_unlock_the_rule_is_one_ace_run_all_gates_par_and_the_full_scan)
{
	// The numbers Jake can veto, in one place.
	GT_CHECK(GTArcade::kAceParFraction == 1.0);
	GT_CHECK_EQ(GTArcade::kAceMaxMissedGates, 0);
	GT_CHECK(GTArcade::kAceNeedsFullScan);
	GT_CHECK_EQ(GTArcade::kAceRunsToUnlock, 1);
	GT_CHECK(GTArcade::kUnlockContinuesSession);
	GT_CHECK_EQ(GTArcade::kUnlockMaxPlayers, 2);
	GT_CHECK(std::string(GTArcade::kUnlockAircraftName) == "NIGHTJAR");
	GT_CHECK(std::string(GTArcade::kUnlockedLine) == "AIRCRAFT UNLOCKED");
	// The words stay short (the arcade screens carry little text), and none of them is empty.
	GT_CHECK(std::string(GTArcade::kUnlockedLine).size() <= 20);
	GT_CHECK(!std::string(GTArcade::kLockedHint).empty() && std::string(GTArcade::kLockedHint).size() <= 20);
	GT_CHECK(!std::string(GTArcade::kAceRuleLine).empty() && std::string(GTArcade::kAceRuleLine).size() <= 40);
	// The mission list's card for the locked row: one short sentence that names the aircraft and the run that earns it.
	GT_CHECK(std::string(GTArcade::kLockedCardLine).size() <= 32);
	GT_CHECK(std::string(GTArcade::kLockedCardLine).find(GTArcade::kUnlockAircraftName) != std::string::npos && std::string(GTArcade::kLockedCardLine).find(GTArcade::kLockedRowHint) != std::string::npos);
}

GT_TEST(arcade_unlock_a_finished_run_with_every_gate_under_par_and_the_full_scan_is_an_ace_run)
{
	const FGTRunSummary R = GTAUAce();
	const GTArcade::FAceReport Rep = GTArcade::AceReport(R);
	GT_CHECK(Rep.bFinished && Rep.bGates && Rep.bPar && Rep.bScan);
	GT_CHECK(Rep.bHasGates && Rep.bHasPar && Rep.bHasScan);
	GT_CHECK(Rep.IsAce());
	GT_CHECK(GTArcade::IsAceRun(R));
	GT_CHECK(GTArcade::AceMiss(R) == GTArcade::EAceMiss::None);
}

GT_TEST(arcade_unlock_a_crash_a_time_out_a_radar_lock_or_a_fault_is_never_an_ace_run)
{
	// Everything else about these flights is perfect: only the way they ended differs.
	for (const EGTRunOutcome Outcome : {EGTRunOutcome::Crashed, EGTRunOutcome::TimedOut, EGTRunOutcome::Locked, EGTRunOutcome::Faulted, EGTRunOutcome::None})
	{
		const FGTRunSummary R = GTAUWith(Outcome);
		GT_CHECK_MSG(!GTArcade::IsAceRun(R), "outcome %d", static_cast<int>(Outcome));
		GT_CHECK(GTArcade::AceMiss(R) == GTArcade::EAceMiss::NotFinished);
		GT_CHECK(!GTArcade::AceReport(R).bFinished);
	}
}

GT_TEST(arcade_unlock_one_missed_gate_is_not_an_ace_run)
{
	const FGTRunSummary Missed = GTAUMissedGate();
	GT_CHECK(!GTArcade::IsAceRun(Missed));
	GT_CHECK(GTArcade::AceMiss(Missed) == GTArcade::EAceMiss::Gates);
	// A gate that was neither passed nor counted as missed is still not passed.
	FGTRunSummary Short = GTAUAce();
	Short.GatesPassed = 8;
	Short.GatesMissed = 0;
	GT_CHECK(!GTArcade::IsAceRun(Short));
	// A mission without gates has none to miss.
	FGTRunSummary NoGates = GTAUAce();
	NoGates.GatesTotal = NoGates.GatesPassed = NoGates.GatesMissed = 0;
	GT_CHECK(GTArcade::IsAceRun(NoGates));
	GT_CHECK(!GTArcade::AceReport(NoGates).bHasGates);
}

GT_TEST(arcade_unlock_par_must_be_met_or_beaten)
{
	GT_CHECK(!GTArcade::IsAceRun(GTAUOverPar()));
	GT_CHECK(GTArcade::AceMiss(GTAUOverPar()) == GTArcade::EAceMiss::Par);
	FGTRunSummary AtPar = GTAUAce();
	AtPar.FlightSeconds = AtPar.ParSeconds;
	GT_CHECK(GTArcade::IsAceRun(AtPar));                              // par itself counts
	FGTRunSummary Slow = GTAUAce();
	Slow.FlightSeconds = Slow.ParSeconds * 2.0;
	GT_CHECK(!GTArcade::IsAceRun(Slow));
	// No par time (Free Fly, a mission without one): never an ACE RUN, whatever the clock says.
	FGTRunSummary NoPar = GTAUAce();
	NoPar.ParSeconds = 0.0;
	GT_CHECK(!GTArcade::IsAceRun(NoPar));
	GT_CHECK(!GTArcade::AceReport(NoPar).bHasPar);
	GT_CHECK(GTArcade::AceMiss(NoPar) == GTArcade::EAceMiss::Par);
	// A result without a flight time is not a flight.
	FGTRunSummary NoClock = GTAUAce();
	NoClock.FlightSeconds = 0.0;
	GT_CHECK(!GTArcade::IsAceRun(NoClock));
}

GT_TEST(arcade_unlock_a_mission_with_a_target_scan_needs_the_full_scan)
{
	GT_CHECK(!GTArcade::IsAceRun(GTAUScanFailed()));                  // three of four is not the scan
	GT_CHECK(GTArcade::AceMiss(GTAUScanFailed()) == GTArcade::EAceMiss::Scan);
	FGTRunSummary None = GTAUAce();
	None.bAcquisitionSuccess = false;
	None.AcquisitionEntered = 0;
	GT_CHECK(!GTArcade::IsAceRun(None));
	// A mission without a target scan (never attempted) is judged on the flight alone.
	FGTRunSummary NoScan = GTAUAce();
	NoScan.bAcquisitionAttempted = false;
	NoScan.bAcquisitionSuccess = false;
	NoScan.AcquisitionEntered = 0;
	GT_CHECK(GTArcade::IsAceRun(NoScan));
	GT_CHECK(!GTArcade::AceReport(NoScan).bHasScan);
}

GT_TEST(arcade_unlock_the_first_miss_is_reported_in_the_order_a_player_meets_them)
{
	FGTRunSummary R = GTAUAce();
	R.Outcome = EGTRunOutcome::Crashed;
	R.GatesPassed = 3;
	R.GatesMissed = 2;
	R.FlightSeconds = 99.0;
	R.bAcquisitionSuccess = false;
	GT_CHECK(GTArcade::AceMiss(R) == GTArcade::EAceMiss::NotFinished);
	R.Outcome = EGTRunOutcome::Complete;
	GT_CHECK(GTArcade::AceMiss(R) == GTArcade::EAceMiss::Gates);
	R.GatesPassed = 9;
	R.GatesMissed = 0;
	GT_CHECK(GTArcade::AceMiss(R) == GTArcade::EAceMiss::Par);
	R.FlightSeconds = 30.0;
	GT_CHECK(GTArcade::AceMiss(R) == GTArcade::EAceMiss::Scan);
	R.bAcquisitionSuccess = true;
	GT_CHECK(GTArcade::AceMiss(R) == GTArcade::EAceMiss::None);
}

GT_TEST(arcade_unlock_the_thresholds_can_be_loosened_for_a_difficulty_level)
{
	GTArcade::FAceRules Easy;
	Easy.ParFraction = 1.25;
	Easy.MaxMissedGates = 1;
	Easy.bNeedsFullScan = false;
	GT_CHECK(GTArcade::IsAceRun(GTAUMissedGate(), Easy));
	GT_CHECK(GTArcade::IsAceRun(GTAUOverPar(), Easy));
	GT_CHECK(GTArcade::IsAceRun(GTAUScanFailed(), Easy));
	FGTRunSummary TwoMissed = GTAUAce();
	TwoMissed.GatesPassed = 7;
	TwoMissed.GatesMissed = 2;
	GT_CHECK(!GTArcade::IsAceRun(TwoMissed, Easy));
	FGTRunSummary Slow = GTAUAce();
	Slow.FlightSeconds = Slow.ParSeconds * 1.26;
	GT_CHECK(!GTArcade::IsAceRun(Slow, Easy));
	GT_CHECK(!GTArcade::IsAceRun(GTAUWith(EGTRunOutcome::Crashed), Easy));   // no rule lets a crash through
	// The default rules are the constants.
	const GTArcade::FAceRules Default;
	GT_CHECK(Default.ParFraction == GTArcade::kAceParFraction && Default.MaxMissedGates == GTArcade::kAceMaxMissedGates && Default.bNeedsFullScan == GTArcade::kAceNeedsFullScan);
}

GT_TEST(arcade_unlock_one_ace_run_unlocks_the_jet_for_the_session)
{
	GTArcade::FUnlockSession S = GTAUFlying();
	GT_CHECK(!S.IsUnlocked());
	GT_CHECK(!GTArcade::IsAircraftAvailable("NIGHTJAR", S));
	GT_CHECK_EQ(S.AceRunsToGo(), 1);
	GT_CHECK(S.RecordRun(GTAUAce()));                                 // this run unlocked it
	GT_CHECK(S.IsUnlocked());
	GT_CHECK(S.JustUnlocked());
	GT_CHECK_EQ(S.UnlockedByPlayer, 0);
	GT_CHECK_EQ(S.Runs, 1);
	GT_CHECK_EQ(S.AceRuns, 1);
	GT_CHECK_EQ(S.AceRunsToGo(), 0);
	GT_CHECK(GTArcade::IsAircraftAvailable("NIGHTJAR", S));
}

GT_TEST(arcade_unlock_any_mission_counts_and_a_flight_that_is_not_an_ace_run_does_not)
{
	GTArcade::FUnlockSession S = GTAUFlying();
	int Flights = 0;
	for (const FGTRunSummary& R : {GTAUWith(EGTRunOutcome::Crashed), GTAUWith(EGTRunOutcome::TimedOut), GTAUMissedGate(), GTAUOverPar(), GTAUScanFailed()})
	{
		GT_CHECK(!S.RecordRun(R));
		GT_CHECK(!S.IsUnlocked());
		GT_CHECK(!S.JustUnlocked());
		++Flights;
		GT_CHECK_EQ(S.Runs, Flights);
		S.StartRun();                                                 // the next flight (also "Fly again" after the crash)
	}
	GT_CHECK_EQ(S.AceRuns, 0);
	// Then an ACE RUN on another mission, in another aircraft: it is the run that counts, not where it was flown.
	FGTRunSummary Other = GTAUAce();
	Other.AircraftId = "HALCYON";
	Other.MissionId = "real_halcyon_lauterbrunnen";
	Other.ParSeconds = 59.2;
	Other.FlightSeconds = 58.0;
	Other.GatesTotal = Other.GatesPassed = 14;
	GT_CHECK(S.RecordRun(Other));
	GT_CHECK(S.IsUnlocked());
	GT_CHECK_EQ(S.Runs, 6);
}

GT_TEST(arcade_unlock_a_second_ace_run_changes_nothing)
{
	GTArcade::FUnlockSession S = GTAUFlying();
	GT_CHECK(S.RecordRun(GTAUAce(), 0));
	S.StartRun();
	GT_CHECK(!S.JustUnlocked());                                      // the moment belongs to the flight that earned it
	GT_CHECK(S.IsUnlocked());
	GT_CHECK(!S.RecordRun(GTAUAce(), 1));                             // already unlocked: not "unlocked" again
	GT_CHECK(S.IsUnlocked());
	GT_CHECK(!S.JustUnlocked());
	GT_CHECK_EQ(S.UnlockedByPlayer, 0);                               // still the first
	GT_CHECK_EQ(S.AceRuns, 2);
	S.StartRun();
	GT_CHECK(!S.RecordRun(GTAUWith(EGTRunOutcome::Crashed)));         // and a bad flight afterwards does not take it away
	GT_CHECK(S.IsUnlocked());
}

GT_TEST(arcade_unlock_in_versus_either_players_ace_run_unlocks_it_for_both)
{
	// Player 2 flies the ACE RUN while player 1 crashes.
	GTArcade::FUnlockSession A = GTAUFlying();
	GT_CHECK(!A.RecordRun(GTAUWith(EGTRunOutcome::Crashed), 0));
	GT_CHECK(!A.IsUnlocked());
	GT_CHECK(A.RecordRun(GTAUAce(), 1));
	GT_CHECK(A.IsUnlocked());
	GT_CHECK_EQ(A.UnlockedByPlayer, 1);
	GT_CHECK_EQ(A.Runs, 2);
	// Player 1 flies it while player 2 misses a gate: the later result must not hide the moment on the shared result screen.
	GTArcade::FUnlockSession B = GTAUFlying();
	GT_CHECK(B.RecordRun(GTAUAce(), 0));
	GT_CHECK(!B.RecordRun(GTAUMissedGate(), 1));
	GT_CHECK(B.IsUnlocked());
	GT_CHECK(B.JustUnlocked());
	GT_CHECK_EQ(B.UnlockedByPlayer, 0);
	// Both fly one: it unlocks once, for the first result recorded.
	GTArcade::FUnlockSession C = GTAUFlying();
	GT_CHECK(C.RecordRun(GTAUAce(), 0));
	GT_CHECK(!C.RecordRun(GTAUAce(), 1));
	GT_CHECK(C.JustUnlocked());
	GT_CHECK_EQ(C.UnlockedByPlayer, 0);
	GT_CHECK_EQ(C.AceRuns, 2);
	// Neither does: still locked for both.
	GTArcade::FUnlockSession D = GTAUFlying();
	GT_CHECK(!D.RecordRun(GTAUOverPar(), 0));
	GT_CHECK(!D.RecordRun(GTAUWith(EGTRunOutcome::TimedOut), 1));
	GT_CHECK(!D.IsUnlocked());
	GT_CHECK_EQ(D.UnlockedByPlayer, -1);
}

GT_TEST(arcade_unlock_the_end_of_the_session_locks_it_again)
{
	GTArcade::FUnlockSession S = GTAUFlying();
	GT_CHECK(S.RecordRun(GTAUAce()));
	S.End();                                                          // back at the Wall
	GT_CHECK(!S.IsUnlocked());
	GT_CHECK(!S.JustUnlocked());
	GT_CHECK(!S.bActive);
	GT_CHECK_EQ(S.AceRuns, 0);
	GT_CHECK_EQ(S.Runs, 0);
	GT_CHECK_EQ(S.UnlockedByPlayer, -1);
	GT_CHECK(!GTArcade::IsAircraftAvailable("NIGHTJAR", S));
	S.Begin();                                                        // the next player starts from a locked jet
	GT_CHECK(S.bActive);
	GT_CHECK(!S.IsUnlocked());
	GT_CHECK_EQ(S.AceRunsToGo(), 1);
	// A new Start without the Wall's End in between (it cannot happen, but it must not carry the jet over either).
	S.StartRun();
	GT_CHECK(S.RecordRun(GTAUAce()));
	S.Begin();
	GT_CHECK(!S.IsUnlocked());
}

GT_TEST(arcade_unlock_nothing_counts_outside_a_session_or_without_a_player)
{
	GTArcade::FUnlockSession S;
	GT_CHECK(!S.RecordRun(GTAUAce()));                                // before any Start
	GT_CHECK(!S.IsUnlocked());
	GT_CHECK_EQ(S.Runs, 0);
	S.Begin();
	S.StartRun();
	GT_CHECK(!S.RecordRun(GTAUAce(), 0, false));                      // the attract flight: nobody flew it
	GT_CHECK(!S.IsUnlocked());
	GT_CHECK_EQ(S.Runs, 0);
	GT_CHECK(!S.RecordRun(GTAUAce(), -1));                            // no such player
	GT_CHECK(!S.RecordRun(GTAUAce(), GTArcade::kUnlockMaxPlayers));
	GT_CHECK(!S.IsUnlocked());
	GT_CHECK(S.RecordRun(GTAUAce(), 0));                              // the player's own flight still counts afterwards
	S.End();
	S.StartRun();
	GT_CHECK(!S.RecordRun(GTAUAce()));                                // after the session
	GT_CHECK(!S.IsUnlocked());
}

GT_TEST(arcade_unlock_one_flight_is_counted_once_however_often_its_result_arrives)
{
	GTArcade::FUnlockSession S = GTAUFlying();
	GT_CHECK(!S.RecordRun(GTAUMissedGate(), 0));
	GT_CHECK(!S.RecordRun(GTAUAce(), 0));                             // the same flight again, even with a better story: ignored
	GT_CHECK(!S.IsUnlocked());
	GT_CHECK_EQ(S.Runs, 1);
	GT_CHECK_EQ(S.AceRuns, 0);
	S.StartRun();                                                     // a new flight
	GT_CHECK(S.RecordRun(GTAUAce(), 0));
	GT_CHECK(!S.RecordRun(GTAUAce(), 0));
	GT_CHECK_EQ(S.Runs, 2);
	GT_CHECK_EQ(S.AceRuns, 1);
	GT_CHECK(S.JustUnlocked());                                       // the repeat did not clear the moment either
}

GT_TEST(arcade_unlock_only_the_jet_is_ever_locked)
{
	GTArcade::FUnlockSession Locked;
	Locked.Begin();
	for (const char* Name : {"LANTERN", "PETREL", "HALCYON", "MOTH", ""})
	{
		GT_CHECK_MSG(GTArcade::IsAircraftAvailable(Name, Locked), "%s", Name);
		GT_CHECK(!GTArcade::IsUnlockAircraft(Name));
	}
	GT_CHECK(GTArcade::IsUnlockAircraft(GTArcade::kUnlockAircraftName));
	GT_CHECK(!GTArcade::IsAircraftAvailable(GTArcade::kUnlockAircraftName, Locked));
	const GTArcade::FUnlockSession Idle;                              // on the Wall, no session at all
	GT_CHECK(!GTArcade::IsAircraftAvailable(GTArcade::kUnlockAircraftName, Idle));
	GT_CHECK(GTArcade::IsAircraftAvailable("PETREL", Idle));
}

GT_TEST(arcade_unlock_the_result_screen_leads_on_to_the_missions_only_while_the_jet_is_unlocked)
{
	// The session has to outlive the flight that earned the jet, or the prize could never be flown.
	GTArcade::FUnlockSession S = GTAUFlying();
	GT_CHECK(!GTArcade::SessionContinuesAfterDebrief(S));             // an ordinary result screen ends the session (the Wall), as before
	S.RecordRun(GTAUMissedGate());
	GT_CHECK(!GTArcade::SessionContinuesAfterDebrief(S));
	S.StartRun();
	S.RecordRun(GTAUAce());
	GT_CHECK(GTArcade::SessionContinuesAfterDebrief(S));
	S.StartRun();
	S.RecordRun(GTAUWith(EGTRunOutcome::Crashed));                    // flying the jet badly does not end the session either
	GT_CHECK(GTArcade::SessionContinuesAfterDebrief(S));
	S.End();
	GT_CHECK(!GTArcade::SessionContinuesAfterDebrief(S));
}

GT_TEST(arcade_unlock_the_session_is_the_flows_from_the_walls_start_to_the_return_to_the_wall)
{
	FGTFlowController C = GTAUFlow();
	GTArcade::FUnlockSession S;
	GTAUTick(C, S, 1.0);
	GT_CHECK(C.GetState() == EGTFlowState::Wall);
	GT_CHECK(!S.bActive);                                             // nobody has pressed Start
	FGTFlowInput Start;
	Start.bStartPress = true;
	const FGTFlowEvents Started = GTAUTick(C, S, 1.0 / 60.0, Start);
	GT_CHECK(Started.bNewSession);
	GT_CHECK(S.bActive);
	GT_CHECK(!S.IsUnlocked());
	S.StartRun();
	GT_CHECK(S.RecordRun(GTAUAce()));                                 // (the flight itself is the director's; its result arrives like this)
	GT_CHECK(S.IsUnlocked());
	// The player walks away from the menu: the idle return ends the session, and with it the unlock.
	bool bEnded = false;
	for (int I = 0; I < 320 && !bEnded; ++I) { bEnded = GTAUTick(C, S, 1.0).bEndSession; }
	GT_CHECK(bEnded);
	GT_CHECK(C.GetState() == EGTFlowState::Wall);
	GT_CHECK(!S.bActive);
	GT_CHECK(!S.IsUnlocked());
	// The next Start is a new session with a locked jet.
	GTAUTick(C, S, 1.0);
	GTAUTick(C, S, 1.0 / 60.0, Start);
	GT_CHECK(S.bActive);
	GT_CHECK(!S.IsUnlocked());
}

GT_TEST(arcade_unlock_the_attract_flight_is_not_a_session)
{
	FGTFlowController C = GTAUFlow(30.0);                             // the Wall plays a flight by itself after 30 s
	GTArcade::FUnlockSession S;
	bool bDemo = false;
	for (int I = 0; I < 40 && !bDemo; ++I)
	{
		GTAUTick(C, S, 1.0);
		bDemo = C.IsAttractDemo();
	}
	GT_CHECK(bDemo);
	GT_CHECK(!S.bActive);                                             // the flow calls it a new session; the unlock does not
	S.StartRun();
	GT_CHECK(!S.RecordRun(GTAUAce(), 0, !C.ShouldSkipBoardRecord())); // and its result could not count anyway
	GT_CHECK(!S.IsUnlocked());
	// A visitor interrupts it: now there is a player, so the session begins (locked).
	FGTFlowInput Press;
	Press.bStartPress = true;
	Press.bAnyButton = true;
	const FGTFlowEvents E = GTAUTick(C, S, 1.0 / 60.0, Press);
	GT_CHECK(E.bNewSession);
	GT_CHECK(!C.IsAttractDemo());
	GT_CHECK(S.bActive);
	GT_CHECK(!S.IsUnlocked());
}
