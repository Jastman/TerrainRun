#pragma once

// TERRAIN RUN ARCADE: the session unlock of the fifth aircraft, ANTIPODE. Plain C++ and header-only like GTArcadeFlow.h, no Unreal types, tested in
// GroundTruthTests/Test_ArcadeUnlocks.cpp.
//
// Jake, 2026-12-07: the fifth aircraft "needs to be unlocked in a play session". Nothing is saved: the cabinet has no accounts, so the next player starts from a locked jet again.
//
// THE RULE (every number is a constant below, so it can be tuned in one place):
//   A play SESSION runs from the Wall's Start press until the flow is back at the Wall (the result screen left, a walk-away, the idle return: anything).
//   An ACE RUN is a mission flown to its end (not crashed, not timed out, not locked by the radar) with every gate passed, the par time met or beaten and, where the mission has a
//   target scan, the scan fully acquired. ONE ACE RUN, on ANY mission, by EITHER player, unlocks ANTIPODE for the rest of that session. The end of the session locks it again.
//   Free Fly has no par, so a Free Fly flight is never an ACE RUN. The attract flight (nobody at the controls) never counts.
//
// The session has to outlive the run that earned the jet, or the prize could never be flown: while the jet is unlocked the result screen leads back to the mission list instead of the
// Wall (SessionContinuesAfterDebrief). A player who walks away is still returned to the Wall by the idle timers, and that ends the session.
//
// How the game uses it (Flow/GTFlowDirector.cpp; one FUnlockSession for the cabinet):
//   Wall, Start pressed (FGTFlowEvents::bNewSession, not the attract flight)  -> Begin()
//   a flight starts (bStartRun)                                               -> StartRun()
//   a flight's result is known (the Debrief is entered)                       -> RecordRun(Summary, Player, bCounts) once per player; true = this run unlocked the jet
//   the flow is back at the Wall (bEndSession)                                -> End()

#include <cstdint>
#include <string_view>

#include "Scoring/GTRunSummary.h"

namespace GTArcade
{
	/** The aircraft behind the lock: its registry name (Flight/GTAircraft.h FGTAircraftSpec::Name). */
	inline constexpr const char* kUnlockAircraftName = "ANTIPODE";

	/** Par met or beaten: the flight time may be at most the mission's par time times this. 1.0 = par itself (the point where the score's time bonus starts to grow). */
	inline constexpr double kAceParFraction = 1.0;
	/** Gates that may be missed. 0 = every gate. */
	inline constexpr int kAceMaxMissedGates = 0;
	/** A mission with a target scan needs the full scan (all four entries). False would let a partial or failed scan through. */
	inline constexpr bool kAceNeedsFullScan = true;
	/** ACE RUNS in one session that unlock the jet. */
	inline constexpr int kAceRunsToUnlock = 1;
	/** While the jet is unlocked the result screen leads to the mission list, not the Wall (see the top of the file). */
	inline constexpr bool kUnlockContinuesSession = true;
	/** Players at one cabinet (Versus): either one's ACE RUN unlocks the jet for the session. */
	inline constexpr int kUnlockMaxPlayers = 2;

	/** The few words the screens show. The result screen on the run that unlocked the jet; the locked row or slot (how to earn it, as short as it can be said). */
	inline constexpr const char* kUnlockedLine = "AIRCRAFT UNLOCKED";
	inline constexpr const char* kLockedHint = "ACE RUN UNLOCKS";
	inline constexpr const char* kLockedRowHint = "ACE RUN";   // the mission list's locked row has room for two words beside the padlock
	inline constexpr const char* kLockedCardLine = "One ACE RUN unlocks ANTIPODE.";   // the mission list's card for that row (kAceRunsToUnlock is 1), with kAceRuleLine under it
	/** The aircraft-select stats panel of the locked jet states the whole rule (Jake, 2026-12-07: unlock hint on hover). */
	inline constexpr const char* kLockedRuleText = "FINISH ANY MISSION WITH ALL GATES, UNDER PAR AND THE FULL SCAN";
	inline constexpr const char* kLockedRuleNote = "ONE ACE RUN UNLOCKS IT THIS SESSION";
	inline constexpr const char* kAceRuleLine = "ALL GATES  /  UNDER PAR  /  FULL SCAN";

	/** The thresholds of an ACE RUN; the defaults are the constants above (a difficulty level could pass its own). */
	struct FAceRules
	{
		double ParFraction = kAceParFraction;
		int MaxMissedGates = kAceMaxMissedGates;
		bool bNeedsFullScan = kAceNeedsFullScan;
	};

	/** What a run did against each part of the rule. A part that does not apply to the mission (no gates, no target scan) counts as met. */
	struct FAceReport
	{
		bool bFinished = false;        // flown to the end: not crashed, timed out, locked or faulted
		bool bGates = false;           // every gate (or the mission has none)
		bool bPar = false;             // par met or beaten (a mission without a par time can never be an ACE RUN)
		bool bScan = false;            // the full target scan (or the mission has none)
		bool bHasGates = false;
		bool bHasPar = false;
		bool bHasScan = false;

		bool IsAce() const { return bFinished && bGates && bPar && bScan; }
	};

	/** The first thing that kept a run from being an ACE RUN, in the order a player meets them. */
	enum class EAceMiss : uint8_t { None = 0, NotFinished, Gates, Par, Scan };

	inline FAceReport AceReport(const FGTRunSummary& Run, const FAceRules& Rules = FAceRules())
	{
		FAceReport R;
		R.bFinished = Run.Outcome == EGTRunOutcome::Complete;
		R.bHasGates = Run.GatesTotal > 0;
		R.bHasPar = Run.ParSeconds > 0.0;
		R.bHasScan = Run.bAcquisitionAttempted;
		// Passed is checked as well as Missed: a run that ended before the last gate has gates that are neither.
		R.bGates = !R.bHasGates || (Run.GatesMissed <= Rules.MaxMissedGates && Run.GatesPassed >= Run.GatesTotal - Rules.MaxMissedGates);
		R.bPar = R.bHasPar && Run.FlightSeconds > 0.0 && Run.FlightSeconds <= Run.ParSeconds * Rules.ParFraction;
		R.bScan = !R.bHasScan || !Rules.bNeedsFullScan || Run.bAcquisitionSuccess;
		return R;
	}

	inline EAceMiss AceMiss(const FGTRunSummary& Run, const FAceRules& Rules = FAceRules())
	{
		const FAceReport R = AceReport(Run, Rules);
		return !R.bFinished ? EAceMiss::NotFinished : !R.bGates ? EAceMiss::Gates : !R.bPar ? EAceMiss::Par : !R.bScan ? EAceMiss::Scan : EAceMiss::None;
	}

	inline bool IsAceRun(const FGTRunSummary& Run, const FAceRules& Rules = FAceRules()) { return AceReport(Run, Rules).IsAce(); }

	/** One play session's unlock state. Plain data; the game keeps one and nothing is written to disk. */
	struct FUnlockSession
	{
		bool bActive = false;            // between the Wall's Start and the return to the Wall
		bool bUnlocked = false;
		bool bJustUnlocked = false;      // the flight just recorded is the one that unlocked the jet (the result screen's moment); cleared when the next flight starts
		int32_t Runs = 0;                // flights recorded this session (a Versus round is two)
		int32_t AceRuns = 0;
		int32_t UnlockedByPlayer = -1;   // 0 or 1; -1 while locked
		uint32_t RecordedMask = 0;       // players already recorded for the flight in progress, so one result is never counted twice

		void Clear() { *this = FUnlockSession(); }

		/** The Wall's Start: a new session, the jet locked. */
		void Begin() { Clear(); bActive = true; }

		/** The flow is back at the Wall: the session is over and the jet is locked again. */
		void End() { Clear(); }

		/** A flight starts (also "Fly again" after a crash). */
		void StartRun() { bJustUnlocked = false; RecordedMask = 0; }

		/** A flight's result. bCounts is false for a flight nobody flew (the attract flight). Returns true only for the run that unlocks the jet: a later ACE RUN, the other player's
		 *  ACE RUN in the same Versus round, a second call for the same flight and anything outside a session all return false and change nothing they should not. */
		bool RecordRun(const FGTRunSummary& Run, int Player = 0, bool bCounts = true, const FAceRules& Rules = FAceRules())
		{
			if (!bActive || !bCounts || Player < 0 || Player >= kUnlockMaxPlayers) { return false; }
			const uint32_t Bit = 1u << static_cast<uint32_t>(Player);
			if ((RecordedMask & Bit) != 0) { return false; }
			RecordedMask |= Bit;
			++Runs;
			if (!IsAceRun(Run, Rules)) { return false; }
			++AceRuns;
			if (bUnlocked || AceRuns < kAceRunsToUnlock) { return false; }
			bUnlocked = true;
			bJustUnlocked = true;
			UnlockedByPlayer = Player;
			return true;
		}

		bool IsUnlocked() const { return bActive && bUnlocked; }
		bool JustUnlocked() const { return bActive && bJustUnlocked; }
		/** ACE RUNS still needed (0 once unlocked). */
		int32_t AceRunsToGo() const { return IsUnlocked() ? 0 : (kAceRunsToUnlock > AceRuns ? kAceRunsToUnlock - AceRuns : 0); }
	};

	/** True for the aircraft behind the lock (by registry name, exact). */
	inline bool IsUnlockAircraft(std::string_view AircraftName) { return AircraftName == std::string_view(kUnlockAircraftName); }

	/** Whether an aircraft may be chosen now: every aircraft except the locked one always, the locked one only in a session that has earned it. */
	inline bool IsAircraftAvailable(std::string_view AircraftName, const FUnlockSession& Session) { return !IsUnlockAircraft(AircraftName) || Session.IsUnlocked(); }

	/** After the result screen: back to the mission list (true, the session goes on) or to the Wall (false, the session ends). */
	inline bool SessionContinuesAfterDebrief(const FUnlockSession& Session) { return kUnlockContinuesSession && Session.IsUnlocked(); }
}
