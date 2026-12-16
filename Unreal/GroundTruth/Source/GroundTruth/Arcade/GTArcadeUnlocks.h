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
#include <string>
#include <string_view>
#include <vector>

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
	inline constexpr const char* kLockedRuleNote = "ONE ACE RUN UNLOCKS IT FOR THE DAY";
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

	// ------------------------------------------------------------------------------------------------ the CLASSIFIED treatment (Jake, 2026-12-15)
	// While ANTIPODE is locked, its panel (the mission list's locked row and the aircraft select's tile) hides what it is: the picture is a black silhouette under a CLASSIFIED stamp, the
	// name and the bio are redaction bars, and ONLY the stats (agility, speed) stay readable. Unlocked, everything shows normally.
	inline constexpr const char* kClassifiedStamp = "CLASSIFIED";
	/** The locked row's one-line requirement, short (the pin's label) and complete (the panel). The rule itself is the ACE RUN above. */
	inline constexpr const char* kLockedLineShort = "LOCKED: ACE RUN";
	inline constexpr const char* kLockedLineFull = "LOCKED: FINISH ANY MISSION WITH ALL GATES, UNDER PAR AND THE FULL SCAN";
	inline constexpr const char* kNewAircraftLine = "NEW AIRCRAFT UNLOCKED";

	struct FClassifiedView
	{
		bool bClassified = false;
		bool bHideImage = false;     // black silhouette and the stamp, never the picture
		bool bRedactName = false;
		bool bRedactBio = false;     // the class line and the handling sentence
		bool bShowStats = true;      // agility and speed bars: always readable
	};

	/** What to hide for an aircraft: only the unlock aircraft, only while the session has not earned it. */
	inline FClassifiedView ClassifiedView(std::string_view AircraftName, bool bUnlocked)
	{
		FClassifiedView V;
		if (IsUnlockAircraft(AircraftName) && !bUnlocked) { V.bClassified = V.bHideImage = V.bRedactName = V.bRedactBio = true; }
		return V;
	}

	/** A run of characters to cover with one black bar: Start and Length in characters (a word; spaces stay open between the bars). */
	struct FRedactRun { int Start = 0; int Length = 0; };

	inline std::vector<FRedactRun> RedactionRuns(const std::string& Text)
	{
		std::vector<FRedactRun> Runs;
		int Start = -1;
		for (int I = 0; I <= static_cast<int>(Text.size()); ++I)
		{
			const bool bSpace = I == static_cast<int>(Text.size()) || Text[static_cast<size_t>(I)] == ' ' || Text[static_cast<size_t>(I)] == '\n';
			if (!bSpace && Start < 0) { Start = I; }
			if (bSpace && Start >= 0) { Runs.push_back({Start, I - Start}); Start = -1; }
		}
		return Runs;
	}

	/** The text as it may be shown where a font has to print it: every non-space character is '#', so nothing of the real words is left. */
	inline std::string RedactedText(const std::string& Text)
	{
		std::string Out = Text;
		for (char& C : Out) { if (C != ' ' && C != '\n') { C = '#'; } }
		return Out;
	}

	// ------------------------------------------------------------------------------------------------ the unlock lasts for the day (Jake, 2026-12-15)
	// An ACE RUN also writes "ANTIPODE unlocked on <local date>" to Saved/GroundTruth/Arcade/unlocks.json (the date and the ids, nothing about a player). At start-up the file is read and the
	// jet stays open while the stored date is TODAY's local date; any other day (older, later because the clock went back, a missing, empty or corrupt file) it is locked. The game also
	// re-checks the date while idle on the Wall or the mission list, so a cabinet left on past midnight locks it again. The date is passed in: this code never reads a clock.
	inline constexpr const char* kUnlockFileName = "GroundTruth/Arcade/unlocks.json";   // under the project's Saved folder

	/** "YYYY-MM-DD" with a real-looking month and day. */
	inline bool IsDateString(const std::string& D)
	{
		if (D.size() != 10 || D[4] != '-' || D[7] != '-') { return false; }
		for (size_t I = 0; I < D.size(); ++I) { if (I != 4 && I != 7 && (D[I] < '0' || D[I] > '9')) { return false; } }
		const int Month = (D[5] - '0') * 10 + (D[6] - '0');
		const int Day = (D[8] - '0') * 10 + (D[9] - '0');
		return Month >= 1 && Month <= 12 && Day >= 1 && Day <= 31;
	}

	inline std::string DayUnlockJson(const std::string& Date, const std::vector<std::string>& Ids)
	{
		std::string Out = "{\n  \"date\": \"" + Date + "\",\n  \"unlocked\": [";
		for (size_t I = 0; I < Ids.size(); ++I) { Out += (I ? ", \"" : "\"") + Ids[I] + "\""; }
		return Out + "]\n}\n";
	}

	/** Reads what DayUnlockJson wrote. False for anything else (empty, cut off, not this file); Date and Ids are then empty. */
	inline bool ParseDayUnlock(const std::string& Text, std::string& Date, std::vector<std::string>& Ids)
	{
		Date.clear();
		Ids.clear();
		const size_t K = Text.find("\"date\"");
		const size_t Colon = K == std::string::npos ? K : Text.find(':', K + 6);
		const size_t Q1 = Colon == std::string::npos ? Colon : Text.find('"', Colon);
		const size_t Q2 = Q1 == std::string::npos ? Q1 : Text.find('"', Q1 + 1);
		if (Q2 == std::string::npos) { return false; }
		const std::string D = Text.substr(Q1 + 1, Q2 - Q1 - 1);
		const size_t U = Text.find("\"unlocked\"");
		const size_t B1 = U == std::string::npos ? U : Text.find('[', U);
		const size_t B2 = B1 == std::string::npos ? B1 : Text.find(']', B1);
		if (B2 == std::string::npos || !IsDateString(D)) { return false; }
		std::vector<std::string> Found;
		size_t P = B1 + 1;
		while (P < B2)
		{
			const size_t A = Text.find('"', P);
			if (A == std::string::npos || A > B2) { break; }
			const size_t Z = Text.find('"', A + 1);
			if (Z == std::string::npos || Z > B2) { return false; }
			Found.push_back(Text.substr(A + 1, Z - A - 1));
			P = Z + 1;
		}
		Date = D;
		Ids = Found;
		return true;
	}

	/** The jet's unlock for the day. Plain data; the game keeps one beside the session's. */
	struct FDayUnlock
	{
		std::string Date;          // the local date it was earned on
		bool bUnlocked = false;

		bool IsUnlocked() const { return bUnlocked; }

		/** Start-up: the file's text (empty when there is none) against today's local date. */
		void Load(const std::string& Text, const std::string& Today)
		{
			*this = FDayUnlock();
			std::string D;
			std::vector<std::string> Ids;
			if (!IsDateString(Today) || !ParseDayUnlock(Text, D, Ids) || D != Today) { return; }
			for (const std::string& Id : Ids) { if (IsUnlockAircraft(Id)) { Date = D; bUnlocked = true; return; } }
		}

		/** An ACE RUN earned the jet today. True when this changed anything (the file wants writing). */
		bool Grant(const std::string& Today)
		{
			if (!IsDateString(Today) || (bUnlocked && Date == Today)) { return false; }
			Date = Today;
			bUnlocked = true;
			return true;
		}

		/** The day may have changed (or the clock moved): anything but the stored day locks it. True when it just locked. */
		bool Refresh(const std::string& Today)
		{
			if (!bUnlocked || !IsDateString(Today) || Date == Today) { return false; }
			*this = FDayUnlock();
			return true;
		}

		std::string ToJson() const { return DayUnlockJson(Date, bUnlocked ? std::vector<std::string>{kUnlockAircraftName} : std::vector<std::string>{}); }
	};

	/** The Debrief's NEW AIRCRAFT UNLOCKED flourish: its phases in seconds from the moment the result screen opens. */
	inline constexpr double kFlourishWipeStart = 0.35;     // the CLASSIFIED band slides away and the redaction bars wipe off the name
	inline constexpr double kFlourishWipeSeconds = 0.9;
	inline constexpr double kFlourishHoldUntil = 4.5;      // the big banner stays; after this it settles into the small line
	inline constexpr double kFlourishSettleSeconds = 0.6;
	inline double FlourishUnit(double V) { return V < 0.0 ? 0.0 : (V > 1.0 ? 1.0 : V); }
	/** 0 = still CLASSIFIED, 1 = fully revealed. */
	inline double FlourishReveal(double Age) { return FlourishUnit((Age - kFlourishWipeStart) / kFlourishWipeSeconds); }
	/** 1 = the big banner, 0 = settled into the small line. */
	inline double FlourishBig(double Age) { return 1.0 - FlourishUnit((Age - kFlourishHoldUntil) / kFlourishSettleSeconds); }
}
