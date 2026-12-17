#pragma once

// The booth loop as a pure state machine (WS5, gt-flow): Wall, Choose your aircraft, Drop, Brief, Fly, Scan, Debrief, Recap,
// then the Wall again. Plain C++, header-only, no Unreal types: the director (AGTFlowDirector) feeds it frame time, the visitor's
// button edges and what the flight core reports, and acts on the events it returns. Tested without the editor.
//
// Every state has a timeout, so an unattended booth always returns to the Wall:
//   Wall    waits for the confirm button it shows (A, Enter, Space or a click; never a stick, 2026-11-10); WallAutoAdvanceSeconds > 0 lets a soak test start by itself.
//   Choose  lists only FINISHED aircraft; with one finished it is skipped. Waits for the visitor (A or a click; no timer, 2026-11-30, Jake).
//           Only the master booth autoplay (bChooseAutoAdvance) keeps the old timers: untouched for ChooseAutoPickSeconds (6 s), the default
//           aircraft (PETREL if finished) starts; touched, the highlighted one starts at ChooseSeconds (7 s).
//   Drop    cinematic, 8 s, no input; also waits (up to a cap) for the mission to be ready, and returns to the Wall if it fails.
//   Brief   12 s then launches by itself; A launches at once, Y toggles the radar floor, X cycles the lens.
//   Fly     until the core's run ends (reached the goal, locked, timed out, crashed) or the hard cap. Reaching the goal goes to the Scan; a
//           lock or a time-out goes straight to the Debrief (the relay was not reached); a crash stays CrashBeatSeconds (1.8 s) in the Fly
//           view (the impact effect), then goes to the Debrief.
//   Acquire the TARGET ACQUISITION SEQUENCE (Docs/GroundTruth/ACQUISITION.md; Flow/GTAcquisition.h): entered when the run Completes. The visitor enters the shown 4-input
//           sequence inside a REAL-time window (the host passes unscaled frame time, so slow motion never stretches it). Each press fills the active slot (right or
//           wrong) and moves on; 4 of 4 goes to the Scan, fewer (partial credit) or a time-out goes to the Debrief. The flight clock is stopped. bAcquisitionEnabled false skips it (Fly Complete goes to the Scan).
//   Scan    8 s low orbit of the relay compound. The flight clock is STOPPED for the whole state (bClockRunning false).
//   Debrief 20 s: initials entry (stick up and down set the letter, left and right move the cursor), replay controls, A moves on.
//           After a CRASH the confirm button is "Fly again": it goes straight back to the Brief of the same aircraft and mission (no Wall, no Choose,
//           no Drop), the host resets the run; left alone it times out to the Recap and the Wall as ever.
//   (Post-mission, 2026-12-02, Jake: Debrief and Recap left untouched for PostMissionReturnSeconds (120 s, set by the director) return to the Wall; see FGTFlowConfig.)
//   Recap   waits for staff (2026-11-28, Jake): no timeout of its own. Only the master booth autoplay (WallAutoAdvanceSeconds > 0, soak and unattended runs) sets bRecapAutoAdvance, then 15 s, then the Wall; the confirm button it shows (A, Enter, Space or a click) after a short guard returns to the Wall early.
//
// Storyboard v8 timings are the defaults. "5 s Wall" is the attract loop length, not a wait before a press is accepted.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

#include "Arcade/GTArcadeDifficulty.h"
#include "Arcade/GTArcadeFreeFly.h"
#include "Arcade/GTArcadeModes.h"
#include "Arcade/GTArcadeScores.h"
#include "Flight/GTAircraft.h"
#include "Flow/GTAcqFeedback.h"
#include "Flow/GTAcquisition.h"
#include "Flow/GTFlowSnapshot.h"
#include "Scoring/GTRunSummary.h"

struct FGTFlowConfig
{
	double WallLoopSeconds = 5.0;
	double WallGuardSeconds = 0.4;
	double WallAutoAdvanceSeconds = 0.0;      // 0 = wait for a button
	/** ARCADE (Jake, 2026-12-07: the Wall shows PRESS START but any button starts the game): when true the Wall also leaves on FGTFlowInput::bStartPress, and the idle attract demo is interrupted by it. False = the
	 *  booth rule (only the confirm button the Wall shows: A, Enter, Space or a click). */
	bool bWallAnyButtonStarts = false;
	/** ARCADE (Jake, 2026-12-07: "if any part of game is left running, it reverts back to the wall after 5 minutes"): 0 = off (the booth). Above 0: on the screens that wait for a person (Choose, both
	 *  stages, and the Brief), this many seconds without any input ends the session and returns to the Wall. Any button, direction, click or pointer move starts the count again. */
	double IdleReturnSeconds = 0.0;
	/** ARCADE (Jake, 2026-12-07: "after the Wall, choose mode ... Single Player / Versus Battle / Free Fly, big buttons"): when true, Choose opens on the three mode cards (a stage of the Choose
	 *  state, Arcade/GTArcadeModes.h) before the mission list; left and right move, confirm picks, Back goes one stage back (cards -> Wall, list -> cards, Brief -> list, or -> cards when only one
	 *  aircraft is finished and there is no list). A mode that is not available yet only shakes. False = the booth loop, unchanged. */
	bool bModeSelect = false;
	/** The unattended runs (autopilot, master autoplay) have nobody to press the cards: after ModeAutoPassSeconds the cards pass on as Single Player. */
	bool bModeAutoPass = false;
	double ModeAutoPassSeconds = 0.5;
	/** ARCADE: Versus Battle stays COMING SOON in the mode table (Arcade/GTArcadeModes.h) until the 2-player flight exists. True opens its path anyway (-GTArcadeVersusPreview, the
	 *  unit tests): cards -> mission list -> Brief -> flight, with 2 players in the snapshot's session and both on the mission's aircraft. The flight itself is still one aircraft. */
	bool bVersusPreview = false;
	/** ARCADE Free Fly (Arcade/GTArcadeFreeFly.h): the hard limit of one free flight; it then returns to the Wall (0 = no limit). The everyday rule is IdleReturnSeconds above: a
	 *  flight nobody is flying returns to the Wall. Back ends a flight at once and returns to the aircraft select. */
	double FreeFlySeconds = GTArcade::kFreeFlyMaxSeconds;
	bool bChooseAutoAdvance = false;          // false: the Choose screen waits for the visitor (A / click). The director sets it from the master autoplay setting only.
	double ChooseSeconds = 7.0;
	double ChooseAutoPickSeconds = 6.0;
	double ChooseBrowseIdleSeconds = 8.0;     // once the visitor has browsed the location list, this long without a move before the highlighted aircraft starts
	double DropSeconds = 8.0;
	double DropMissionWaitCapSeconds = 20.0;  // after the 8 s, how long to wait for the mission to load before giving up
	// [Gemini GEM-R2] Generous 25 s Brief auto-continue window so visitors can read the 4 illustrated cards & scoring breakdown before loading begins.
	double BriefSeconds = 25.0;
	double BriefGuardSeconds = 0.6;
	double LaunchPreflightSeconds = 2.2;      // the takeoff beat after the Brief: pre-flight checks, the aircraft spools up, the camera eases in behind it
	double LaunchCountSeconds = 3.0;          // then 3, 2, 1 (one second each); Fly (MISSION START) follows
	double FlyNominalSeconds = 47.0;
	double FlyHardCapSeconds = 160.0;         // safety net above the core's own run limit (150 s)
	bool bFlyAgainOnCrash = true;             // Debrief after a crash: confirm = fly again (the unattended autopilot sets this false so a soak test cannot loop)
	bool bInstantRetry = false;               // ARCADE (2026-12-08): Fly again goes straight back to Fly at the start (no Brief, no Launch, no countdown, no reload); the crash screen's button 2 held RetryHoldSeconds does the same
	double RetryHoldSeconds = 1.0;
	double CrashBeatSeconds = 1.8;           // a crash stays in the Fly view this long (impact effect, CRASHED text) before the Debrief
	double ScanSeconds = 8.0;
	bool bAcquisitionEnabled = true;          // false: Fly Complete goes straight to the Scan, as before the acquisition existed
	FGTAcqConfig Acquisition;                 // timings, pool, mode, scoring and labels (data)
	double AcquireHardCapMarginSeconds = 3.0; // safety above the machine's own phases (enter + show + window + result)
	double DebriefSeconds = 20.0;
	double DebriefGuardSeconds = 1.5;
	double RecapSeconds = 15.0;               // only used when bRecapAutoAdvance
	bool bRecapAutoAdvance = false;           // false at the booth: staff press Next flight. The director sets it from the master autoplay setting.
	double RecapGuardSeconds = 1.0;
	// [Gemini GEM-UI] Kiosk unattended Recap safety timeout (active when bKiosk or RecapAutoReturnSeconds > 0; 0 in dev so staff wait & unit tests stay unchanged).
	double RecapIdleSeconds = 75.0;
	double RecapAutoReturnSeconds = 0.0;
	bool bKiosk = false;
	// Idle autoplay: seconds on the Wall without visitor input before an unattended attract flight starts.
	// 0 in the unit tests; the director sets 300 s by default (-GTIdleAttract=<s> or gt.Flow.IdleAttractSeconds override it; 0 = off).
	double IdleAttractSeconds = 0.0;
	// Post-mission walk-away (2026-12-02, Jake): the Debrief and the Recap ("What you just saw") left untouched this long send the booth back to the Wall, as if A had been
	// pressed on the Recap. The clock starts when the Debrief opens, restarts on any visitor input (button, key, stick or d-pad edge, click) and carries from Debrief to Recap.
	// In the last PostMissionWarnSeconds the snapshot carries a countdown for the screens' minimal timer and bar. 0 = off (the unit tests); the director sets 120 s
	// (-GTPostMissionReturn=<s>, 0 disables). When on, it replaces the kiosk's older 75 s Recap timer (RecapIdleSeconds) so there is one rule and one visible countdown.
	double PostMissionReturnSeconds = 0.0;
	double PostMissionWarnSeconds = 30.0;
	/** ARCADE (ARCADE.md feature 11: no QR, no upload; Arcade/GTArcadeScores.h): when true the Recap is never entered and the Debrief is the last screen. Its confirm (after the guard),
	 *  Back on a run with nothing to sign (not completed), or the walk-away ends the session and returns to the Wall; Fly again after a crash stays, and X on a crashed Debrief (the
	 *  booth's "Flight video & QR") does nothing. With PostMissionReturnSeconds above 0 that walk-away is the Debrief's only timer: it ends the session on the Debrief itself,
	 *  DebriefSeconds is not used and no "Continuing in" count shows. At 0 (the unattended autopilot, the unit tests) the Debrief still times out after DebriefSeconds without input.
	 *  False = the booth loop (Debrief -> Recap -> Wall), unchanged. */
	bool bSkipRecap = false;
	/** ARCADE: the cabinet's initials entry. Only a ranked (completed) run takes initials; confirm accepts the letter and steps to the next, and finishes the Debrief on the third;
	 *  Back steps one letter back; a held up or down (FGTFlowInput::InitialsHoldY) keeps the letter turning. False = the booth: every Debrief takes initials and confirm finishes at
	 *  once (the unattended autopilot presses confirm once, so the director leaves this false for it). */
	bool bArcadeInitials = false;
	/** ARCADE unlock (Arcade/GTArcadeUnlocks.h), both set by the host. While the session holds the unlocked aircraft, a result screen left by the player's own press leads back
	 *  to Choose with the session open, so the prize can be flown (a time-out or the walk-away still ends the session at the Wall). And the aircraft the unattended attract
	 *  flight leaves out while it is locked (Count = none). */
	bool bDebriefContinuesSession = false;
	EGTAircraftId AttractSkipAircraft = EGTAircraftId::Count;
};

/** One frame of visitor input. Direction and button fields are EDGES (true for the one frame they were pressed). */
struct FGTFlowInput
{
	bool bConfirm = false;        // A, Space, Enter
	bool bAnyButton = false;      // a button or key was pressed (activity only; advances nothing since 2026-11-10; never a stick)
	bool bStartPress = false;     // ARCADE: a start-eligible button was pressed (GTIsStartButtonDown: any button or key but a direction, Esc, Tab or Back); starts the Wall only when FGTFlowConfig::bWallAnyButtonStarts
	int MoveX = 0;                // -1 left, +1 right (edge)
	int MoveY = 0;                // +1 up, -1 down (edge)
	bool bToggleFloor = false;    // Y
	bool bToggleCamera = false;   // Y or V (1st/3rd person view during Fly/Launch)
	bool bCycleLens = false;      // X
	bool bReplayPlayPause = false;
	bool bReplayRate = false;     // cycles 1x, 2x, 4x
	int ReplayScrub = 0;          // held: -1 back, +1 forward
	bool bBack = false;           // B or Esc: the loop has no use for it today (quit is the input layer's)
	bool bBackHeld = false;       // ARCADE: the Back button (pad B, or the cabinet's button 2) is DOWN this frame (not an edge): the crash screen's hold-to-retry
	bool bOpenSettings = false;   // Tab, or the pad's Start alone: the director opens the settings menu (never the controller's business)
	int SelectIndex = -1;         // pointer: choose aircraft card N (Choose)
	int ChoosePin = -1;           // pointer: highlight location row N (Choose; the director consumes it, the controller never sees it)
	int ModeSelect = -1;          // pointer: highlight mode card N (ARCADE Choose cards stage; the controller reads it there)
	double GlobeSpinX = 0.0;      // ARCADE Free Fly globe: the trackball's (mouse's) travel this frame in design pixels, right positive (the director sets it; not an edge, never merged)
	double GlobeSpinY = 0.0;      //   and down positive
	bool bBrowse = false;         // the visitor moved the Choose location list this frame (the director sets it): the timed start waits for them
	bool bHoldChoose = false;     // the highlighted row is a LOCKED one (every frame): no timed start while it is
	int InitialsCursor = -1;      // pointer: put the initials cursor on letter N (Debrief)
	int InitialsHoldY = 0;        // ARCADE: up (+1) or down (-1) is HELD this frame (not an edge; the input mapper fills it). The Debrief repeats the letter step while it stays held (FGTFlowConfig::bArcadeInitials)
	int ReplaySetRate = 0;        // pointer: set the replay rate to 1, 2 or 4
	double ReplaySeek = -1.0;     // pointer: jump the replay to this fraction (0..1) of the flight
	/** TARGET ACQUISITION: edges of the mapped inputs this frame, bit N = abstract input N (A,B,X,Y,LB,RB,LT,RT; sticks never). The input layer builds it
	 *  (pad buttons, FGTAcqTriggerEdge for the analog triggers, the keyboard keys of FGTAcqConfig::KeyLabels). Counts only in Acquire. */
	uint32_t AcqPressMask = 0;
	EGTAcqDevice AcqDevice = EGTAcqDevice::Pad; // last-used device, for the glyphs and the track
	// [Gemini GEM-UI] Host sets true when any stick deflection, trigger pull, or viewport click interrupts an idle attract demo.
	bool bAttractInterrupt = false;
};

/** What the host (director) tells the controller each tick. */
struct FGTFlowHostStatus
{
	bool bMissionReady = false;     // the mission for the chosen aircraft is loaded (Drop waits for this)
	bool bLaunchIntro = false;      // ARCADE: the ghost intro (the camera on the ghost aircraft, SCORE TO BEAT) is running: the Launch clock holds at 0 until it ends
	bool bWorldReady = true;       // the world load gate (Flow/GTLoadGate.h) is open: terrain, buildings and the hologram are fully loaded. While false the Wall and the Drop hold (their clocks stay at 0) and the loading screen covers them. True by default so hosts without a gate behave as before.
	bool bDropStreamingComplete = false;  // the mission gate confirmed readiness and its cover has cleared; never set on a fallback release
	bool bMissionFailed = false;
	bool bRunFinished = false;      // the core's run ended
	EGTRunOutcome Outcome = EGTRunOutcome::None;
	double FlightSeconds = 0.0;     // for the replay length
	uint64_t AcquisitionSeed = 0;   // entropy for this run's sequence (the host draws it from time; tests pass fixed values); read when Acquire begins
	/** ARCADE Free Fly: where the globe on screen is centred now, so the Free Fly globe starts its turn from there instead of jumping. False = unknown (the tests): it starts on the highlighted place. */
	bool bGlobeViewKnown = false;
	double GlobeViewLatDeg = 0.0;
	double GlobeViewLonDeg = 0.0;
	/** ARCADE Free Fly: somebody is at the controls this frame (a stick or trigger deflected, a button or key held; the host reads the devices). A free flight nobody is flying
	 *  returns to the Wall after FGTFlowConfig::IdleReturnSeconds. */
	bool bPilotActive = false;
};

/** What the controller asks the host to do this tick. All false when nothing changed. */
struct FGTFlowEvents
{
	bool bStateChanged = false;
	EGTFlowState From = EGTFlowState::Wall;
	EGTFlowState To = EGTFlowState::Wall;
	bool bNewSession = false;       // a visitor started: new session id and a fresh capability log
	bool bLoadMission = false;      // enter Drop: load the mission for SelectedAircraft
	bool bSkippedDrop = false;      // enter Launch early, blending from the end of the dive
	bool bStartRun = false;         // enter Fly: start the core's run
	bool bAbortRun = false;         // Fly hit the hard cap: the host must end the run (timed out)
	bool bEndFreeFlight = false;    // ARCADE Free Fly: the flight ended (Back, its time limit, or the run stopped): the host stops the aircraft and records nothing (no score, no board row)
	bool bFlyAgain = false;         // Debrief after a crash, confirm: back to the Brief with the same mission; the host resets the run
	bool bFreeFlyRestart = false;   // ARCADE Free Fly: crashed and the player chose RESTART: the host puts the aircraft back at the place's safe start (the state stays Fly)
	bool bInstantRetry = false;     // with bFlyAgain, ARCADE: the state is already Fly; the host resets the run and starts it in the same tick (no Brief, no Launch)
	bool bBeginAcquire = false;     // enter Acquire: time dilation, rail camera, rings (v2); the sequence is in GetAcquisitionResult()
	bool bBeginScan = false;        // enter Scan
	std::array<FGTAcqCueEvent, GTAcqMaxCuesPerTick> AcqCues{}; // feedback cues this tick (Acquire only), in order: the host plays each as picture + sound + rumble
	int NumAcqCues = 0;
	bool bEndSession = false;       // back to the Wall after a flight
	bool bContinueSession = false;  // ARCADE unlock: the result screen was left for the cards and the session stays open (never together with bEndSession)
	bool bError = false;            // returned to the Wall because the mission failed to load
	// [Gemini GEM-UI] True on attract demo runs / interrupts so the director never writes attract runs to leaderboard.tsv or flights.tsv.
	bool bSkipBoardRecord = false;
};

class FGTFlowController
{
public:
	FGTFlowConfig Config;

	void Configure(const FGTFlowConfig& InConfig) { Config = InConfig; }

	/** Finished aircraft in display order (for example LANTERN, PETREL, HALCYON). Only these are offered. */
	void SetFinishedAircraft(const std::vector<EGTAircraftId>& InFinished)
	{
		Finished = InFinished;
		Selected = DefaultIndex();
	}
	void SetScanStructureCount(int Count) { ScanTotal = Count < 0 ? 0 : Count; }
	void SetPickedStructure(int Index) { PickedIndex = Index; }

	void Reset()
	{
		State = EGTFlowState::Wall;
		StateSeconds = 0.0;
		TotalWallSeconds = 0.0;
		Serial = 1;
		Selected = DefaultIndex();
		bTouched = false;
		bFloorVisible = true;
		Lens = EGTLens::Exposure;
		ReplayTime = 0.0;
		ReplayRate = 1;
		bReplayPlaying = true;
		FlightLength = 0.0;
		Cursor = 0;
		Initials[0] = Initials[1] = Initials[2] = 'A';
		bMissionFailed = false;
		FlyEndedSeconds = 0.0;
		Acq.Reset();
		AcqFeedback.Reset();
		bAcqAttempted = false;
		bHavePrevAcq = false;
		DebriefIdleSeconds = 0.0;
		RecapIdleElapsed = 0.0;
		PostMissionIdleElapsed = 0.0;
		InitialsHold.Reset();
		IdleInputSeconds = 0.0;
		bAttractDemo = false;
		bHasSeenDrop = false;
		bSkipBoardRecord = false;
		bFlyAgainPending = false;
		AttractMissionIndex = 0;
		bModeStage = false;
		ModeIndex = 0;
		PlayMode = EGTPlayMode::SinglePlayer;
		ModeShakeAge = -1.0;
		ScreenIdleSeconds = 0.0;
		StageStartSeconds = 0.0;
		FreeFly.ResetLocks();
		FreeFly.ResetSession();
		FreeFlightIdleSeconds = 0.0;
		bHostGlobeView = false;
	}

	EGTFlowState GetState() const { return State; }
	bool CanSkipDrop(const FGTFlowHostStatus& Host) const
	{
		return Config.bModeSelect && State == EGTFlowState::Drop && !bAttractDemo && bHasSeenDrop
			&& Host.bWorldReady && Host.bDropStreamingComplete && Host.bMissionReady && !Host.bMissionFailed;
	}
	double GetStateSeconds() const { return StateSeconds; }
	uint32_t GetSerial() const { return Serial; }
	const std::vector<EGTAircraftId>& GetFinished() const { return Finished; }
	int GetSelectedIndex() const { return Selected; }
	/** ARCADE: the mode cards are up (a stage of Choose), the highlighted card, and the mode the visitor confirmed (Single Player until they confirm another). */
	bool IsModeStage() const { return bModeStage && State == EGTFlowState::Choose; }
	int GetModeIndex() const { return ModeIndex; }
	EGTPlayMode GetPlayMode() const { return PlayMode; }
	/** ARCADE: the card can be entered: its mode is built (the mode table), or it is Versus Battle under FGTFlowConfig::bVersusPreview. */
	bool IsModeAvailable(int Index) const
	{
		return GTArcade::ModeAvailable(Index) || (Config.bVersusPreview && Index >= 0 && Index < GTArcade::kModeCount && GTArcade::ModeInfo(Index).Mode == EGTPlayMode::VersusBattle);
	}
	/** ARCADE: the players of this session: 2 in Versus Battle (both on the mission's aircraft), else 1. The flight itself is one aircraft until the 2-player flight lands. */
	int GetNumPlayers() const { return PlayMode == EGTPlayMode::VersusBattle ? 2 : 1; }
	/** ARCADE Free Fly (Arcade/GTArcadeFreeFly.h): the session is a free flight (from the confirmed FREE FLY card until the cards or the Wall come back), its two stages of Choose, and
	 *  the stage's state: the highlighted place and aircraft stay the chosen ones through Drop, Launch and Fly. */
	bool IsFreeFly() const { return PlayMode == EGTPlayMode::FreeFly; }
	bool IsFreeFlyGlobe() const { return State == EGTFlowState::Choose && FreeFly.IsGlobe(); }
	bool IsAircraftSelect() const { return State == EGTFlowState::Choose && FreeFly.IsAircraft(); }
	const GTArcade::FFreeFlyStage& GetFreeFly() const { return FreeFly; }
	/** ARCADE: locks or unlocks an aircraft of the Free Fly roster (the fast jet's unlock). The controller never locks a row again by itself; Reset() puts the table's locks back. */
	void SetRosterLocked(EGTAircraftId Id, bool bLocked) { FreeFly.SetLocked(GTArcade::RosterIndexOf(Id), bLocked); }
	bool HasChosen() const { return bTouched; }
	EGTAircraftId GetSelectedAircraft() const
	{
		if (PlayMode == EGTPlayMode::FreeFly) { return FreeFly.Aircraft(); }   // ARCADE Free Fly: the roster's aircraft, not a mission's
		return Finished.empty() ? EGTAircraftId::Petrel : Finished[static_cast<size_t>(Selected)];
	}
	// [Gemini GEM-UI] Remaining seconds before Debrief auto-advances to Recap (0 outside Debrief).
	// ARCADE: always 0 without a Recap (nothing follows the Debrief, so no "Continuing in" count; the walk-away shows its own countdown).
	double GetDebriefRemainingSeconds() const { return (State == EGTFlowState::Debrief && !Config.bSkipRecap) ? std::max(0.0, Config.DebriefSeconds - DebriefIdleSeconds) : 0.0; }
	/** ARCADE: true while the Debrief takes initials (always at the booth; with bArcadeInitials only on a ranked, that is completed, run). */
	bool DebriefTakesInitials(EGTRunOutcome Outcome) const { return GTArcade::ShowsInitials(Outcome == EGTRunOutcome::Complete, Config.bArcadeInitials); }
	/** The three initials as they stand NOW (the snapshot's copy is a frame old on the frame the Debrief ends, which is when the row is saved). */
	std::string GetInitials() const { return std::string(Initials, 3); }
	/** Seconds until the post-mission walk-away returns the booth to the Wall (Debrief and Recap only, never in an attract demo); negative when the rule does not apply. */
	double GetPostMissionRemainingSeconds() const
	{
		const bool bPostMission = State == EGTFlowState::Debrief || State == EGTFlowState::Recap;
		if (!bPostMission || bAttractDemo || Config.PostMissionReturnSeconds <= 0.0) { return -1.0; }
		return std::max(0.0, Config.PostMissionReturnSeconds - PostMissionIdleElapsed);
	}
	bool IsAttractDemo() const { return bAttractDemo; }
	bool ShouldSkipBoardRecord() const { return bSkipBoardRecord; }
	/** The aircraft that starts by itself after the auto-pick time: PETREL if finished, else the first finished. */
	int DefaultIndex() const
	{
		for (size_t I = 0; I < Finished.size(); ++I) { if (Finished[I] == EGTAircraftId::Petrel) { return static_cast<int>(I); } }
		return 0;
	}
	bool IsClockRunning() const { return State == EGTFlowState::Fly; }

	/** True once a run reached the relay and the sequence was armed (stays true through Scan, Debrief and Recap; cleared when the next flight starts). */
	bool AcquisitionAttempted() const { return bAcqAttempted; }
	/** The finished (or live) acquisition: the host copies it to the run summary with GTApplyAcquisition once IsFinished. */
	const FGTAcqResult& GetAcquisitionResult() const { return Acq.GetResult(); }
	bool AcquisitionFullSuccess() const { return bAcqAttempted && Acq.GetResult().bFullSuccess; }
	/** The abstract sequence is also the "previous" for the next run's draw, so two flights in a row never share one. */
	const FGTAcqSequence& GetAcquisitionSequence() const { return Acq.GetSequence(); }
	/** Real-time length of the whole Acquire state if nobody presses anything: enter + show + window + result hold. */
	double GetAcquireNominalSeconds() const
	{
		const FGTAcqConfig& C = bAcqAttempted ? AcqRun : Config.Acquisition;
		return C.EnterSeconds + C.ShowSeconds + C.WindowSeconds + C.ResultSeconds;
	}

	double GetLimitSeconds() const
	{
		switch (State)
		{
		case EGTFlowState::Wall: return Config.WallAutoAdvanceSeconds;
		case EGTFlowState::Choose: return Config.bChooseAutoAdvance ? Config.ChooseSeconds : 0.0;
		case EGTFlowState::Drop: return Config.DropSeconds;
		case EGTFlowState::Brief: return Config.BriefSeconds;
		case EGTFlowState::Launch: return Config.LaunchPreflightSeconds + Config.LaunchCountSeconds;
		case EGTFlowState::Fly: return PlayMode == EGTPlayMode::FreeFly ? Config.FreeFlySeconds : Config.FlyHardCapSeconds;   // ARCADE Free Fly: its own limit (0 = none)
		case EGTFlowState::Acquire: return GetAcquireNominalSeconds() + Config.AcquireHardCapMarginSeconds;
		case EGTFlowState::Scan: return Config.ScanSeconds;
		case EGTFlowState::Debrief: return (Config.bSkipRecap && Config.PostMissionReturnSeconds > 0.0) ? Config.PostMissionReturnSeconds : Config.DebriefSeconds;   // ARCADE: the walk-away is the Debrief's timer
		case EGTFlowState::Recap:
			if (Config.bRecapAutoAdvance) { return Config.RecapSeconds; }
			if (Config.PostMissionReturnSeconds > 0.0) { return Config.PostMissionReturnSeconds; }
			return Config.RecapAutoReturnSeconds > 0.0 ? Config.RecapAutoReturnSeconds : (Config.bKiosk ? Config.RecapIdleSeconds : 0.0);
		}
		return 0.0;
	}

	/** Fills the parts of the snapshot that belong to the state machine. The host fills everything else. */
	void FillSnapshot(FGTFlowSnapshot& Out) const
	{
		Out.State = State;
		Out.StateSeconds = StateSeconds;
		Out.StateLimitSeconds = GetLimitSeconds();
		if (State == EGTFlowState::Debrief)
		{
			Out.StateSecondsRemaining = GetDebriefRemainingSeconds();
		}
		else if (State == EGTFlowState::Recap && !Config.bRecapAutoAdvance && Config.PostMissionReturnSeconds > 0.0)
		{
			Out.StateSecondsRemaining = GetPostMissionRemainingSeconds();
		}
		else if (State == EGTFlowState::Recap && !Config.bRecapAutoAdvance && Out.StateLimitSeconds > 0.0)
		{
			Out.StateSecondsRemaining = std::max(0.0, Out.StateLimitSeconds - RecapIdleElapsed);
		}
		else
		{
			Out.StateSecondsRemaining = Out.StateLimitSeconds > 0.0 ? std::max(0.0, Out.StateLimitSeconds - StateSeconds) : 0.0;
		}
		Out.StateSerial = Serial;
		// The post-mission countdown shows only inside the last PostMissionWarnSeconds; before that the screens stay clean.
		const double PostMissionLeft = GetPostMissionRemainingSeconds();
		Out.PostMissionWarnSeconds = Config.PostMissionWarnSeconds;
		Out.PostMissionReturnSecondsRemaining = (PostMissionLeft >= 0.0 && PostMissionLeft <= Config.PostMissionWarnSeconds) ? PostMissionLeft : -1.0;
		Out.bAttractDemo = bAttractDemo;
		Out.AttractSeconds = Config.WallLoopSeconds > 0.0 ? std::fmod(TotalWallSeconds, Config.WallLoopSeconds) : 0.0;
		Out.SelectedIndex = Selected;
		Out.Mode.bActive = bModeStage && State == EGTFlowState::Choose;
		Out.Mode.Index = ModeIndex;
		for (int I = 0; I < GTArcade::kModeCount; ++I) { Out.Mode.Focus[I] = static_cast<float>(ModeFocus[static_cast<size_t>(I)]); }
		Out.Mode.ShakeAgeSeconds = ModeShakeAge;
		FillArcadeSnapshot(Out);
		const bool bListStage = State == EGTFlowState::Choose && !bModeStage && !FreeFly.IsActive();   // the mission list is up (not the mode cards, not a Free Fly stage): only it has timed starts
		Out.AutoPickSecondsRemaining = (bListStage && Config.bChooseAutoAdvance && !bTouched) ? std::max(0.0, Config.ChooseAutoPickSeconds - StateSeconds) : -1.0;
		Out.ChooseStartSecondsRemaining = -1.0;
		Out.ChooseStartTotalSeconds = Config.ChooseAutoPickSeconds;
		if (bListStage && Config.bChooseAutoAdvance && !(bTouched && bHeldChoose))
		{
			// The visible countdown to the timed start, in every case: untouched (auto-pick), touched, or browsing (each browse step restarts the idle window).
			const double End = !bTouched ? Config.ChooseAutoPickSeconds : std::max(Config.ChooseSeconds, bBrowsed ? LastBrowseSeconds + Config.ChooseBrowseIdleSeconds : 0.0);
			const double Begin = bBrowsed ? LastBrowseSeconds : 0.0;
			Out.ChooseStartSecondsRemaining = std::max(0.0, End - StateSeconds);
			Out.ChooseStartTotalSeconds = std::max(1.0e-3, End - Begin);
		}
		Out.Mission.bRadarFloorVisible = bFloorVisible;
		Out.Mission.Lens = Lens;
		Out.Mission.bShowDifficulty = Config.bModeSelect;
		Out.Mission.DifficultyLevel = static_cast<int>(GTArcade::SessionDifficulty(0));
		Out.Mission.AutoLaunchSecondsRemaining = State == EGTFlowState::Brief ? std::max(0.0, Config.BriefSeconds - StateSeconds) : 0.0;
		Out.Live.bClockRunning = State == EGTFlowState::Fly;
		if (State == EGTFlowState::Launch)
		{
			FGTLaunchState& L = Out.Launch;
			const double Pre = std::max(1.0e-6, Config.LaunchPreflightSeconds);
			const double CountLen = std::max(1.0e-6, Config.LaunchCountSeconds);
			const double Digit = CountLen / 3.0;
			L.PreflightSeconds = Config.LaunchPreflightSeconds;
			L.CountSeconds = Config.LaunchCountSeconds;
			L.Readiness = Clamp01(StateSeconds / Pre);
			if (StateSeconds < Config.LaunchPreflightSeconds) { L.Phase = 0; L.Count = 0; L.CountPhase = 0.0; }
			else
			{
				const double C = StateSeconds - Config.LaunchPreflightSeconds;
				L.Phase = 1;
				L.Count = std::max(1, 3 - static_cast<int>(std::floor(C / Digit)));
				L.CountPhase = Clamp01(std::fmod(C, Digit) / Digit);
			}
		}
		Out.bAcquisitionAttempted = bAcqAttempted;
		Out.Acquisition = Acq.Snapshot();
		Out.AcquisitionResult = Acq.GetResult();
		Out.AcqLastCue = AcqFeedback.GetLastCue();
		Out.AcqLastCueIndex = AcqFeedback.GetLastIndex();
		Out.AcqCueAge = AcqFeedback.GetCueAge();
		Out.AcquisitionBonusPoints = Config.Acquisition.AcquisitionBonus;
		Out.AcquisitionTimingPerInput = Config.Acquisition.TimingBonusPerInput;
		Out.AcquisitionTimingWindowSeconds = Config.Acquisition.TimingWindowSeconds;
		// One glyph family at a time (Jake, 2026-11-18: a pad player saw the keyboard key "U"). While the sequence is live the glyphs follow the device in
		// use NOW; the Debrief shows the device it was entered with.
		if (bAcqAttempted) { Out.AcquisitionLabels = GTAcqSequenceLabels(AcqRun, State == EGTFlowState::Acquire ? LiveAcqDevice : Acq.GetResult().Device, Acq.GetSequence()); }
		const double Progress = State == EGTFlowState::Scan ? Clamp01(StateSeconds / Config.ScanSeconds) : (State == EGTFlowState::Debrief || State == EGTFlowState::Recap ? 1.0 : 0.0);
		Out.Scan.Progress = Progress;
		Out.Scan.StructuresTotal = ScanTotal;
		Out.Scan.StructuresRead = ScanTotal > 0 ? std::min(ScanTotal, static_cast<int>(std::floor(Progress * ScanTotal + 1.0e-9))) : 0;
		Out.Scan.bPicked = Progress >= 0.5 && PickedIndex >= 0;
		Out.Scan.PickedIndex = Out.Scan.bPicked ? PickedIndex : -1;
		Out.Scan.Stage = Progress < 0.25 ? "Approach" : (Progress < 0.7 ? "Arc" : "Close");
		Out.Debrief.ReplayTimeSeconds = ReplayTime;
		Out.Debrief.ReplayRate = ReplayRate;
		Out.Debrief.bReplayPlaying = bReplayPlaying;
		Out.Debrief.Initials[0] = Initials[0];
		Out.Debrief.Initials[1] = Initials[1];
		Out.Debrief.Initials[2] = Initials[2];
		Out.Debrief.Initials[3] = 0;
		Out.Debrief.InitialsCursor = Cursor;
		Out.Debrief.RemainingSeconds = GetDebriefRemainingSeconds();
	}

	FGTFlowEvents Tick(double DeltaSeconds, const FGTFlowInput& Input, const FGTFlowHostStatus& Host)
	{
		FGTFlowEvents Events;
		const double Dt = DeltaSeconds > 0.0 ? DeltaSeconds : 0.0;
		LiveAcqDevice = Input.AcqDevice;
		StateSeconds += Dt;
		if (State == EGTFlowState::Wall) { TotalWallSeconds += Dt; }
		// ARCADE mode cards: each card's focus eases toward 1 (the selected one) or 0, and a locked card's shake ages out after half a second.
		if (bModeStage)
		{
			const double Ease = 1.0 - std::exp(-14.0 * Dt);
			for (int I = 0; I < GTArcade::kModeCount; ++I) { ModeFocus[static_cast<size_t>(I)] += ((I == ModeIndex ? 1.0 : 0.0) - ModeFocus[static_cast<size_t>(I)]) * Ease; }
		}
		if (ModeShakeAge >= 0.0) { ModeShakeAge += Dt; if (ModeShakeAge > 0.5) { ModeShakeAge = -1.0; } }
		// ARCADE Free Fly: the stages' own clocks (the tiles' easing, a locked tile's shake, the globe's glide to the highlighted place), and where the host's globe is centred now.
		FreeFly.Advance(Dt);
		bHostGlobeView = Host.bGlobeViewKnown;
		HostGlobeLatDeg = Host.GlobeViewLatDeg;
		HostGlobeLonDeg = Host.GlobeViewLonDeg;
		// [Gemini GEM-UI] During an idle booth attract demo, ANY button/stick/click immediately interrupts cleanly to Choose (and flags bSkipBoardRecord).
		if (bAttractDemo)
		{
			const bool bVisitorInterrupt = Input.bAttractInterrupt || Input.bConfirm || Input.bAnyButton || Input.bBack || (Config.bWallAnyButtonStarts && Input.bStartPress)
				|| Input.bCycleLens || Input.bToggleFloor || Input.MoveX != 0 || Input.MoveY != 0
				|| Input.ReplayScrub != 0 || Input.ReplaySeek >= 0.0 || Input.SelectIndex >= 0 || Input.InitialsCursor >= 0;
			if (bVisitorInterrupt)
			{
				if (State == EGTFlowState::Fly) { Events.bAbortRun = true; }
				bAttractDemo = false;
				Events.bSkipBoardRecord = true;
				bSkipBoardRecord = false;
				Events.bNewSession = true;
				LeaveWallToChooseOrDrop(Events);
				return Events;
			}
		}
		// Idle autoplay clock: seconds on the Wall with no visitor input (Jake, 2026-12-02: 5 minutes unattended from the Wall). Every other screen holds it at 0, so it
		// starts fresh each time the booth returns to the Wall (for example after the post-mission walk-away below). Nothing is shown on screen for it.
		if (!bAttractDemo)
		{
			const bool bAnyActivity = Input.bAttractInterrupt || Input.bConfirm || Input.bAnyButton || Input.bBack || Input.bStartPress
				|| Input.bCycleLens || Input.bToggleFloor || Input.MoveX != 0 || Input.MoveY != 0
				|| Input.ReplayScrub != 0 || Input.ReplaySeek >= 0.0 || Input.SelectIndex >= 0 || Input.InitialsCursor >= 0;
			if (bAnyActivity || State != EGTFlowState::Wall) { IdleInputSeconds = 0.0; }   // the autoplay clock runs on the Wall only
			else { IdleInputSeconds += Dt; }
			// ARCADE: a screen that waits for a person returns to the Wall when nobody touches it. (SelectIndex is not activity here: on the mission list the director sets it every frame.)
			if (Config.IdleReturnSeconds > 0.0 && (State == EGTFlowState::Choose || State == EGTFlowState::Brief))
			{
				const bool bScreenActivity = Input.bAttractInterrupt || Input.bConfirm || Input.bAnyButton || Input.bBack || Input.bStartPress || Input.bBrowse
					|| Input.MoveX != 0 || Input.MoveY != 0 || Input.ModeSelect >= 0 || Input.ChoosePin >= 0 || Input.bCycleLens || Input.bToggleFloor
					|| Input.GlobeSpinX != 0.0 || Input.GlobeSpinY != 0.0 || (FreeFly.IsAircraft() && Input.SelectIndex >= 0);   // Free Fly: the trackball, and the pointer on a roster tile
				if (bScreenActivity) { ScreenIdleSeconds = 0.0; }
				else { ScreenIdleSeconds += Dt; }
				if (ScreenIdleSeconds >= Config.IdleReturnSeconds)
				{
					ScreenIdleSeconds = 0.0;
					bFlyAgainPending = false;
					Events.bEndSession = true;
					Move(EGTFlowState::Wall, Events);
					return Events;
				}
			}
			else { ScreenIdleSeconds = 0.0; }
			// Post-mission walk-away: the Debrief and the Recap share one untouched-clock; at the limit on the Recap the visitor has gone, so the booth ends the session
			// exactly as A on the Recap does and goes back to the Wall. The idle autoplay clock restarts so the Wall waits a full idle period before any attract flight.
			// ARCADE (bSkipRecap): there is no Recap, so the limit ends the session on the Debrief itself.
			if (Config.PostMissionReturnSeconds > 0.0 && (State == EGTFlowState::Debrief || State == EGTFlowState::Recap))
			{
				if (bAnyActivity) { PostMissionIdleElapsed = 0.0; }
				else { PostMissionIdleElapsed += Dt; }
				if ((State == EGTFlowState::Recap || Config.bSkipRecap) && PostMissionIdleElapsed >= Config.PostMissionReturnSeconds)
				{
					bFlyAgainPending = false;
					IdleInputSeconds = 0.0;
					Events.bEndSession = true;
					Move(EGTFlowState::Wall, Events);
					return Events;
				}
			}
		}
		// Only the button a screen SHOWS advances it (Jake, 2026-11-10): the Wall ("Press A to fly") and the Recap ("Next flight") move on with
		// confirm (A, Enter, Space, or a click on the screen), never with a stick, the mouse moving, or another button. Timers still apply.
		const bool bShownConfirm = Input.bConfirm;
		switch (State)
		{
		case EGTFlowState::Wall:
			// The world is still loading (app start): the Wall waits, its guard clock restarts when the loading screen lifts, so no button press can skip past it.
			if (!Host.bWorldReady) { StateSeconds = 0.0; IdleInputSeconds = 0.0; break; }
			if (((bShownConfirm || (Config.bWallAnyButtonStarts && Input.bStartPress)) && StateSeconds >= Config.WallGuardSeconds) || (Config.WallAutoAdvanceSeconds > 0.0 && StateSeconds >= Config.WallAutoAdvanceSeconds))
			{
				bAttractDemo = false;
				bSkipBoardRecord = false;
				Events.bNewSession = true;
				LeaveWallToChooseOrDrop(Events);
			}
			else if (Config.IdleAttractSeconds > 0.0 && Config.WallAutoAdvanceSeconds <= 0.0 && IdleInputSeconds >= Config.IdleAttractSeconds && !Finished.empty())
			{
				// [Gemini GEM-UI] Idle booth attract mode: rotate through finished missions without recording to the leaderboard.
				bAttractDemo = true;
				bSkipBoardRecord = true;
				bMissionFailed = false;
				Initials[0] = Initials[1] = Initials[2] = 'A';
				Cursor = 0;
				Selected = AttractMissionIndex % static_cast<int>(Finished.size());
				AttractMissionIndex = (AttractMissionIndex + 1) % static_cast<int>(Finished.size());
				// ARCADE unlock: the unattended flight never shows an aircraft that is still locked (Config.AttractSkipAircraft; the next card flies instead).
				if (Finished.size() > 1 && Finished[static_cast<size_t>(Selected)] == Config.AttractSkipAircraft)
				{
					Selected = AttractMissionIndex % static_cast<int>(Finished.size());
					AttractMissionIndex = (AttractMissionIndex + 1) % static_cast<int>(Finished.size());
				}
				Events.bNewSession = true;
				Events.bLoadMission = true;
				Events.bSkipBoardRecord = true;
				Move(EGTFlowState::Drop, Events);
			}
			break;
		case EGTFlowState::Choose:
			TickChoose(Input, Events);
			break;
		case EGTFlowState::Drop:
			if (Host.bMissionFailed)
			{
				bMissionFailed = true;
				bAttractDemo = false;
				Events.bError = true;
				Events.bEndSession = true;
				Move(EGTFlowState::Wall, Events);
			}
			else if (!Host.bWorldReady)
			{
				// The mission's terrain and buildings are still streaming: the loading screen covers the Drop, whose clock starts only once it lifts
				// (the 8 s dive therefore always plays on fully loaded tiles). The director's own load timeout ends the wait, so no cap applies here.
				StateSeconds = 0.0;
			}
			else if (Host.bMissionReady && (StateSeconds >= Config.DropSeconds || (bShownConfirm && CanSkipDrop(Host))))
			{
				Events.bSkippedDrop = StateSeconds < Config.DropSeconds;
				if (!bAttractDemo && !Events.bSkippedDrop) { bHasSeenDrop = true; }
				// [Gemini GEM-R2] New flow order: Choose -> Brief -> Drop (load) -> Launch -> Fly.
				Move(EGTFlowState::Launch, Events);
			}
			else if (StateSeconds >= Config.DropSeconds + Config.DropMissionWaitCapSeconds)
			{
				bMissionFailed = true;
				bAttractDemo = false;
				Events.bError = true;
				Events.bEndSession = true;
				Move(EGTFlowState::Wall, Events);
			}
			break;
		case EGTFlowState::Brief:
			// [Gemini GEM-R2] Back (PadB/Esc/Backspace) returns cleanly from Brief to Choose (or Wall when <= 1 aircraft) BEFORE any mission loading!
			if (!bAttractDemo && Input.bBack)
			{
				bFlyAgainPending = false;
				if (Finished.size() <= 1 && !Config.bModeSelect)
				{
					Events.bEndSession = true;
					Move(EGTFlowState::Wall, Events);
				}
				else
				{
					Move(EGTFlowState::Choose, Events);   // ARCADE: with the mode cards, one finished aircraft goes back to the cards (no list to show)
				}
				break;
			}
			// (2026-11-13 r7: the Radar floor and Lens buttons are gone from the Brief; the T and X keys do nothing here.)
			// ARCADE: the stick, left and right, picks Easy / Normal / Hard (Arcade/GTArcadeDifficulty.h). The booth loop (bModeSelect off) never changes it.
			if (Config.bModeSelect && !bAttractDemo && Input.MoveX != 0) { GTArcade::SessionDifficulty(0) = GTArcade::Step(GTArcade::SessionDifficulty(0), Input.MoveX); }
			if ((Input.bConfirm && StateSeconds >= Config.BriefGuardSeconds) || StateSeconds >= (bAttractDemo ? std::min(Config.BriefSeconds, 3.5) : Config.BriefSeconds))
			{
				// [Gemini GEM-R2] Crash retry skips Drop (mission already loaded) straight to Launch; normal runs trigger mission load and Drop now.
				if (bFlyAgainPending)
				{
					bFlyAgainPending = false;
					Move(EGTFlowState::Launch, Events);
				}
				else
				{
					Events.bLoadMission = true;
					Move(EGTFlowState::Drop, Events);
				}
			}
			break;
		case EGTFlowState::Launch:
			if (Host.bLaunchIntro) { StateSeconds = 0.0; break; }   // ARCADE ghost intro: the pre-flight and the countdown start when the camera is back behind the player
			if (StateSeconds >= Config.LaunchPreflightSeconds + Config.LaunchCountSeconds)
			{
				Events.bStartRun = true;
				Move(EGTFlowState::Fly, Events);
			}
			break;
		case EGTFlowState::Fly:
			if (PlayMode == EGTPlayMode::FreeFly) { TickFreeFlight(Dt, Input, Host, Events); break; }   // ARCADE Free Fly: no goal, no score, no Debrief
			FlightLength = Host.FlightSeconds;
			if (!Host.bRunFinished) { FlyEndedSeconds = 0.0; }
			if (Host.bRunFinished)
			{
				FlyEndedSeconds += Dt;
				if (Host.Outcome == EGTRunOutcome::Complete && Config.bAcquisitionEnabled && !bAttractDemo)
				{
					Acq.Reset();
					AcqFeedback.Reset();
					AcqRun = Config.Acquisition;
					// ARCADE: the scan uses the level window (its glyphs follow GTUI::CabinetFace in the UI) (Arcade/GTArcadeDifficulty.h).
					if (Config.bModeSelect) { GTArcade::ApplyScanConfig(AcqRun, Config.Acquisition.WindowSeconds, GTArcade::SessionDifficulty(0)); }
					Acq.Configure(AcqRun);
					Acq.Arm(Host.AcquisitionSeed, Input.AcqDevice, bHavePrevAcq ? &PrevAcqSequence : nullptr);
					bAcqAttempted = true;
					PrevAcqSequence = Acq.GetSequence();
					bHavePrevAcq = true;
					Events.bBeginAcquire = true;
					Move(EGTFlowState::Acquire, Events);
				}
				else if (Host.Outcome == EGTRunOutcome::Complete)
				{
					Events.bBeginScan = true;
					Move(EGTFlowState::Scan, Events);
				}
				else if (Host.Outcome == EGTRunOutcome::Crashed && FlyEndedSeconds < Config.CrashBeatSeconds)
				{
					// the crash beat: the impact effect plays in the Fly view before the Debrief
				}
				else
				{
					BeginDebrief(Events);
				}
			}
			else if (StateSeconds >= Config.FlyHardCapSeconds)
			{
				Events.bAbortRun = true;
				BeginDebrief(Events);
			}
			break;
		case EGTFlowState::Acquire:
			// REAL time: the host feeds unscaled frame time, so time dilation can never stretch the window. Tick first, then the presses (the machine's call order).
			Acq.Tick(Dt);
			for (int Bit = 0; Bit < GTAcqMaxPool; ++Bit)
			{
				if ((Input.AcqPressMask >> Bit) & 1u) { Acq.Press(static_cast<EGTAcqInput>(Bit)); }
			}
			AcqFeedback.Advance(Dt);
			Events.NumAcqCues = AcqFeedback.Observe(Acq.Snapshot(), Acq.GetResult(), Events.AcqCues.data(), static_cast<int>(Events.AcqCues.size()));
			if (Acq.IsDone())
			{
				// [Gemini GEM-UI] Partial Acquire (>= 1 correct digit) still enters Scan so visitors see the 3D Gaussian Splat / Glass Canyon finale.
				if (Acq.GetResult().bFullSuccess || Acq.GetResult().Entered >= 1)
				{
					Events.bBeginScan = true;
					Move(EGTFlowState::Scan, Events);
				}
				else
				{
					BeginDebrief(Events);
				}
			}
			else if (StateSeconds >= GetLimitSeconds())
			{
				if (Acq.GetResult().Entered >= 1)
				{
					Events.bBeginScan = true;
					Move(EGTFlowState::Scan, Events);
				}
				else
				{
					BeginDebrief(Events); // safety net: the machine always finishes by itself
				}
			}
			break;
		case EGTFlowState::Scan:
			if (StateSeconds >= Config.ScanSeconds) { BeginDebrief(Events); }
			break;
		case EGTFlowState::Debrief:
			TickDebrief(Dt, Input, Host, Events);
			break;
		case EGTFlowState::Recap:
		{
			// [Gemini GEM-UI] Reset kiosk Recap idle timer on any visitor/staff button press; auto-return after RecapIdleSeconds (75 s) so booth never stalls.
			const bool bAnyRecapActivity = Input.bAnyButton || Input.bConfirm || Input.bBack || Input.bCycleLens || Input.bToggleFloor || Input.MoveX != 0 || Input.MoveY != 0;
			if (bAnyRecapActivity) { RecapIdleElapsed = 0.0; }
			else { RecapIdleElapsed += Dt; }
			// The post-mission walk-away (PostMissionReturnSeconds, handled above) replaces the kiosk's older Recap timer when it is on.
			const double EffectiveRecapIdle = Config.PostMissionReturnSeconds > 0.0 ? 0.0
				: (Config.RecapAutoReturnSeconds > 0.0 ? Config.RecapAutoReturnSeconds : (Config.bKiosk ? Config.RecapIdleSeconds : 0.0));
			const bool bRecapIdleExpired = EffectiveRecapIdle > 0.0 && RecapIdleElapsed >= EffectiveRecapIdle;
			if ((bShownConfirm && StateSeconds >= Config.RecapGuardSeconds) || (Config.bRecapAutoAdvance && StateSeconds >= Config.RecapSeconds) || bRecapIdleExpired)
			{
				Events.bEndSession = true;
				Move(EGTFlowState::Wall, Events);
			}
			break;
		}
		}
		return Events;
	}

	bool DidMissionFail() const { return bMissionFailed; }
	void ClearFailure() { bMissionFailed = false; }

private:
	static double Clamp01(double V) { return V < 0.0 ? 0.0 : (V > 1.0 ? 1.0 : V); }

	void Move(EGTFlowState To, FGTFlowEvents& Events)
	{
		Events.bStateChanged = true;
		Events.From = State;
		Events.To = To;
		State = To;
		StateSeconds = 0.0;
		if (To != EGTFlowState::Choose) { bModeStage = false; }
		if (To != EGTFlowState::Choose) { FreeFly.Leave(); }   // ARCADE Free Fly: its globe and aircraft select are stages of Choose; the chosen place and aircraft stay
		if (To == EGTFlowState::Wall) { FreeFly.ResetSession(); }
		FreeFlightIdleSeconds = 0.0;
		bFreeFlyCrashMenu = false;
		StageStartSeconds = 0.0;
		DebriefIdleSeconds = 0.0;
		RecapIdleElapsed = 0.0;
		if (To != EGTFlowState::Recap) { PostMissionIdleElapsed = 0.0; }   // the Debrief starts the post-mission clock; the Recap carries it on
		++Serial;
		if (To == EGTFlowState::Wall) { TotalWallSeconds = 0.0; bAttractDemo = false; bFlyAgainPending = false; ModeIndex = 0; PlayMode = EGTPlayMode::SinglePlayer; }
		if (To == EGTFlowState::Fly) { Acq.Reset(); AcqFeedback.Reset(); bAcqAttempted = false; }
		if (To == EGTFlowState::Debrief)
		{
			ReplayTime = 0.0;
			ReplayRate = 1;
			bReplayPlaying = true;
			Cursor = 0;
			InitialsHold.Reset();   // a stick still held from the flight turns no letter until it is let go
		}
		if (To == EGTFlowState::Choose)
		{
			bTouched = false;
			bBrowsed = false;
			bHeldChoose = false;
			bFlyAgainPending = false;
			LastBrowseSeconds = 0.0;
			// [Gemini GEM-R2] Preserve the visitor's mission highlight when backing out from Brief -> Choose.
			if (Events.From != EGTFlowState::Brief) { Selected = DefaultIndex(); }
			// ARCADE: Choose opens on the mode cards, except when backing out of the Brief into a mission list (one finished aircraft has no list: back goes to the cards).
			if (Config.bModeSelect && (Events.From != EGTFlowState::Brief || Finished.size() <= 1)) { EnterModeStage(); }
		}
		if (To == EGTFlowState::Brief)
		{
			bFloorVisible = true;
			Lens = EGTLens::Exposure;
		}
	}

	void LeaveWallToChooseOrDrop(FGTFlowEvents& Events)
	{
		bMissionFailed = false;
		bFlyAgainPending = false;
		Initials[0] = Initials[1] = Initials[2] = 'A';
		Cursor = 0;
		if (Finished.empty()) { Selected = DefaultIndex(); Events.bError = true; Events.bEndSession = true; StateSeconds = 0.0; return; }   // none finished: the host reports the error
		if (Finished.size() <= 1 && !Config.bModeSelect)
		{
			// One finished aircraft: the Choose screen is skipped -> straight to Brief before loading. (ARCADE: the mode cards still show first, then the Brief.)
			Selected = DefaultIndex();
			Move(EGTFlowState::Brief, Events);
		}
		else
		{
			Move(EGTFlowState::Choose, Events);
		}
	}

	/** ARCADE: the Choose state's first stage, the three mode cards. Everything about the stage lives here and in TickModeStage. */
	void EnterModeStage()
	{
		bModeStage = true;
		PlayMode = EGTPlayMode::SinglePlayer;   // no mode is confirmed while the cards are up (the highlight stays on the card the visitor came back from)
		FreeFly.Leave();
		ModeShakeAge = -1.0;
		for (int I = 0; I < GTArcade::kModeCount; ++I) { ModeFocus[static_cast<size_t>(I)] = I == ModeIndex ? 1.0 : 0.0; }
		StageStartSeconds = StateSeconds;   // the guard clocks below count from here; the state clock and the serial run on (one visit to Choose, as scripts and the autopilot see it)
	}

	/** The cards were confirmed: on to the mission list (the Choose screen as the booth knows it), or straight to the Brief when only one aircraft is finished. */
	void LeaveModeStage(FGTFlowEvents& Events)
	{
		bModeStage = false;
		PlayMode = GTArcade::ModeInfo(ModeIndex).Mode;
		if (PlayMode == EGTPlayMode::FreeFly)
		{
			// Free Fly has no mission list and no Brief: the globe with the preset places comes next, then the aircraft select (TickFreeFlyStage).
			FreeFly.EnterGlobe(bHostGlobeView, HostGlobeLatDeg, HostGlobeLonDeg);
			StageStartSeconds = StateSeconds;
			return;
		}
		if (Finished.size() <= 1)
		{
			Selected = DefaultIndex();
			Move(EGTFlowState::Brief, Events);
			return;
		}
		bTouched = false;
		bBrowsed = false;
		bHeldChoose = false;
		LastBrowseSeconds = 0.0;
		StageStartSeconds = StateSeconds;
	}

	void TickModeStage(const FGTFlowInput& Input, FGTFlowEvents& Events)
	{
		if (Input.bBack)
		{
			Events.bEndSession = true;
			Move(EGTFlowState::Wall, Events);
			return;
		}
		if (Input.ModeSelect >= 0 && Input.ModeSelect < GTArcade::kModeCount) { ModeIndex = Input.ModeSelect; }
		if (Input.MoveX != 0) { ModeIndex = GTArcade::StepMode(ModeIndex, Input.MoveX); }
		const double StageSeconds = StateSeconds - StageStartSeconds;
		bool bGo = Input.bConfirm && StageSeconds >= 0.3;
		if (Config.bModeAutoPass && StageSeconds >= Config.ModeAutoPassSeconds) { ModeIndex = 0; bGo = true; }
		if (!bGo) { return; }
		if (!IsModeAvailable(ModeIndex)) { ModeShakeAge = 0.0; return; }   // COMING SOON: the card only shakes
		LeaveModeStage(Events);
	}

	/** ARCADE Free Fly: the two stages of Choose after the FREE FLY card (Arcade/GTArcadeFreeFly.h holds their state and rules).
	 *  The globe: the trackball turns it and the highlight follows the nearest place; the stick, the d-pad, the arrow keys or the pointer move through the list; ANY button picks the
	 *  highlighted place (a frame that carries a direction never confirms: on a keyboard the direction keys are buttons too); Back returns to the mode cards.
	 *  The aircraft select: left and right (or the pointer) move the cursor, confirm flies the highlighted aircraft (a locked one only shakes), Back returns to the globe. */
	void TickFreeFlyStage(const FGTFlowInput& Input, FGTFlowEvents& Events)
	{
		const bool bGuardOver = StateSeconds - StageStartSeconds >= GTArcade::kStageGuardSeconds;
		if (FreeFly.IsGlobe())
		{
			if (Input.bBack) { EnterModeStage(); return; }
			const int Step = Input.MoveY != 0 ? -Input.MoveY : Input.MoveX;   // down or right: the next place
			FreeFly.GlobeInput(Step, Input.ChoosePin, Input.GlobeSpinX, Input.GlobeSpinY);
			const bool bAnyButton = Input.bConfirm || (Input.bStartPress && Input.MoveX == 0 && Input.MoveY == 0);
			if (bAnyButton && bGuardOver)
			{
				FreeFly.EnterAircraft();
				StageStartSeconds = StateSeconds;
			}
			return;
		}
		if (Input.bBack)
		{
			FreeFly.EnterGlobe(false, 0.0, 0.0);   // the globe is still on the chosen place
			StageStartSeconds = StateSeconds;
			return;
		}
		FreeFly.AircraftInput(Input.MoveX, Input.SelectIndex);
		if (Input.bConfirm && bGuardOver && FreeFly.ConfirmAircraft())
		{
			Events.bLoadMission = true;   // the host loads the free flight at the chosen place for the chosen aircraft (GetFreeFly, GetSelectedAircraft)
			Move(EGTFlowState::Drop, Events);
		}
	}

	/** ARCADE Free Fly: the flight. No goal, no clock on screen, no Debrief and nothing recorded. Back ends it and returns to the aircraft select (the same place, the same aircraft
	 *  highlighted). A flight nobody is flying (no control touched for IdleReturnSeconds), the flight's hard limit (FreeFlySeconds), or a run that ended by itself (not expected: a
	 *  free flight has nothing that ends it) are how a cabinet left flying comes back: the first two to the Wall, the last to the aircraft select. */
	void TickFreeFlight(double Dt, const FGTFlowInput& Input, const FGTFlowHostStatus& Host, FGTFlowEvents& Events)
	{
		FlightLength = Host.FlightSeconds;
		const bool bPilot = Host.bPilotActive || Input.bConfirm || Input.bAnyButton || Input.bStartPress || Input.MoveX != 0 || Input.MoveY != 0 || Input.bToggleCamera || Input.bCycleLens || Input.bToggleFloor;
		if (bPilot) { FreeFlightIdleSeconds = 0.0; } else { FreeFlightIdleSeconds += Dt; }
		if (Host.bRunFinished) { FlyEndedSeconds += Dt; } else { FlyEndedSeconds = 0.0; }
		// ARCADE Free Fly crash (the aircraft met the real terrain or a building): after the crash beat the flight offers two things, RESTART (button 1: the host puts the aircraft back at the
		// place's safe start) and EXIT (Back: the mode cards). Nothing is scored. A cabinet left alone here returns to the Wall by the idle rule below like any free flight.
		const bool bCrashEnd = Host.bRunFinished && Host.Outcome == EGTRunOutcome::Crashed;
		bFreeFlyCrashMenu = bCrashEnd && FlyEndedSeconds >= Config.CrashBeatSeconds;
		if (bFreeFlyCrashMenu && FlyEndedSeconds >= Config.CrashBeatSeconds + Config.DebriefGuardSeconds)
		{
			if (Input.bConfirm)
			{
				Events.bFreeFlyRestart = true;
				bFreeFlyCrashMenu = false;
				FlyEndedSeconds = 0.0;
				FreeFlightIdleSeconds = 0.0;
				return;
			}
			if (Input.bBack)
			{
				Events.bEndFreeFlight = true;
				bFreeFlyCrashMenu = false;
				Move(EGTFlowState::Choose, Events);   // the mode cards (EnterModeStage): the session is no longer a free flight
				return;
			}
		}
		if (Input.bBack || (Host.bRunFinished && !bCrashEnd && FlyEndedSeconds >= Config.CrashBeatSeconds))
		{
			Events.bEndFreeFlight = true;
			Move(EGTFlowState::Choose, Events);   // Choose opens on the mode cards (EnterModeStage) ...
			bModeStage = false;                   // ... but a free flight returns to its aircraft select, still a Free Fly session
			PlayMode = EGTPlayMode::FreeFly;
			FreeFly.EnterAircraft();
			return;
		}
		const bool bLeftAlone = Config.IdleReturnSeconds > 0.0 && FreeFlightIdleSeconds >= Config.IdleReturnSeconds;
		const bool bTimeUp = Config.FreeFlySeconds > 0.0 && StateSeconds >= Config.FreeFlySeconds;
		if (bLeftAlone || bTimeUp)
		{
			IdleInputSeconds = 0.0;
			Events.bEndFreeFlight = true;
			Events.bEndSession = true;
			Move(EGTFlowState::Wall, Events);
		}
	}

	/** Seconds until a free flight returns to the Wall by itself (the sooner of the two rules in TickFreeFlight); negative outside a free flight or when neither rule is on. */
	double GetFreeFlightReturnSeconds() const
	{
		if (State != EGTFlowState::Fly || PlayMode != EGTPlayMode::FreeFly) { return -1.0; }
		double Left = -1.0;
		if (Config.IdleReturnSeconds > 0.0) { Left = std::max(0.0, Config.IdleReturnSeconds - FreeFlightIdleSeconds); }
		if (Config.FreeFlySeconds > 0.0) { const double Cap = std::max(0.0, Config.FreeFlySeconds - StateSeconds); Left = Left < 0.0 ? Cap : std::min(Left, Cap); }
		return Left;
	}

	/** ARCADE: the session (mode, players) and the Free Fly stages, for the screens (FillSnapshot calls it). */
	void FillArcadeSnapshot(FGTFlowSnapshot& Out) const
	{
		static_assert(kGTMaxRosterTiles == GTArcade::kMaxRoster, "the snapshot's roster arrays and the roster table must agree");
		for (int I = 0; I < GTArcade::kModeCount; ++I) { Out.Mode.bAvailable[I] = IsModeAvailable(I); }
		FGTArcadeSession& S = Out.Session;
		S.PlayMode = PlayMode;
		S.NumPlayers = GetNumPlayers();
		S.bVersus = PlayMode == EGTPlayMode::VersusBattle;
		S.bFreeFly = PlayMode == EGTPlayMode::FreeFly;
		for (int P = 0; P < 2; ++P)
		{
			S.Players[P].bActive = P < S.NumPlayers;
			S.Players[P].Aircraft = GetSelectedAircraft();   // Versus Battle: both players fly the mission's aircraft
		}
		FGTFreeFlyState& F = Out.FreeFly;
		F.bGlobeActive = IsFreeFlyGlobe();
		F.bAircraftActive = IsAircraftSelect();
		F.StageSeconds = FreeFly.IsActive() ? StateSeconds - StageStartSeconds : 0.0;
		F.LocationIndex = FreeFly.LocationIndex;
		F.LocationCount = GTArcade::kLocationCount;
		F.bBallSpinning = FreeFly.bBallSpinning;
		F.RosterIndex = FreeFly.RosterIndex;
		F.RosterCount = GTArcade::RosterCount();
		for (int I = 0; I < kGTMaxRosterTiles; ++I)
		{
			F.RosterFocus[I] = static_cast<float>(FreeFly.Focus[static_cast<size_t>(I)]);
			F.bRosterLocked[I] = FreeFly.IsLocked(I);
		}
		F.LockedShakeAgeSeconds = FreeFly.ShakeAge;
		F.bCrashMenu = bFreeFlyCrashMenu && State == EGTFlowState::Fly;
		const double ReturnLeft = GetFreeFlightReturnSeconds();
		F.ReturnSecondsRemaining = (ReturnLeft >= 0.0 && ReturnLeft <= GTArcade::kFreeFlyWarnSeconds) ? ReturnLeft : -1.0;
	}

	void TickChoose(const FGTFlowInput& Input, FGTFlowEvents& Events)
	{
		if (bModeStage) { TickModeStage(Input, Events); return; }
		if (FreeFly.IsActive()) { TickFreeFlyStage(Input, Events); return; }   // ARCADE Free Fly: the globe, then the aircraft select
		// [Gemini GEM-UI] Back (PadB/Esc) steps cleanly from Choose back to Wall (ARCADE: back to the mode cards first).
		if (Input.bBack && Config.bModeSelect) { EnterModeStage(); return; }
		if (Input.bBack)
		{
			Events.bEndSession = true;
			Move(EGTFlowState::Wall, Events);
			return;
		}
		const int Count = static_cast<int>(Finished.size());
		if (Count > 1 && Input.SelectIndex >= 0 && Input.SelectIndex < Count && Input.SelectIndex != Selected)
		{
			Selected = Input.SelectIndex;
			bTouched = true;
		}
		if (Count > 1 && Input.MoveX != 0)
		{
			Selected = (Selected + (Input.MoveX > 0 ? 1 : Count - 1)) % Count;
			bTouched = true;
		}
		if (Input.bBrowse) { bTouched = true; bBrowsed = true; LastBrowseSeconds = StateSeconds; }
		bHeldChoose = Input.bHoldChoose;
		bool bGo = false;
		if (Input.bConfirm && StateSeconds - StageStartSeconds >= 0.3) { bGo = true; bTouched = true; }
		else if (!Config.bChooseAutoAdvance) { /* the visitor decides: no timer */ }
		else if (!bTouched && StateSeconds >= Config.ChooseAutoPickSeconds) { Selected = DefaultIndex(); bGo = true; }
		else if (StateSeconds >= Config.ChooseSeconds && !Input.bHoldChoose && (!bBrowsed || StateSeconds - LastBrowseSeconds >= Config.ChooseBrowseIdleSeconds)) { bGo = true; }
		if (bGo)
		{
			// [Gemini GEM-R2] Enter Pre-Mission Brief BEFORE loading the mission so visitors can read or back out at zero cost.
			Move(EGTFlowState::Brief, Events);
		}
	}

	void BeginDebrief(FGTFlowEvents& Events) { Move(EGTFlowState::Debrief, Events); }

	void TickDebrief(double Dt, const FGTFlowInput& Input, const FGTFlowHostStatus& Host, FGTFlowEvents& Events)
	{
		// [Gemini GEM-UI] Attract demo briefly shows the Debrief track map then returns cleanly to Wall without recording to leaderboard.
		if (bAttractDemo)
		{
			if (StateSeconds >= 5.0)
			{
				Events.bEndSession = true;
				Events.bSkipBoardRecord = true;
				bAttractDemo = false;
				Move(EGTFlowState::Wall, Events);
			}
			return;
		}
		FlightLength = Host.FlightSeconds > 0.0 ? Host.FlightSeconds : FlightLength;
		// ARCADE initials (bArcadeInitials): only a ranked run takes them, and a held up or down keeps the letter turning after the input layer's own first step. A hold is a person at
		// the cabinet, so it restarts the walk-away; the repeat stops by itself (GTArcade::kInitialsRepeatMaxSeconds), so a stuck stick cannot hold the screen.
		const bool bInitialsLive = DebriefTakesInitials(Host.Outcome);
		const int HoldStep = (Config.bArcadeInitials && bInitialsLive) ? InitialsHold.Update(Input.InitialsHoldY, Dt) : 0;
		if (HoldStep != 0) { PostMissionIdleElapsed = 0.0; }
		// [Gemini GEM-UI] Reset/extend the Debrief timeout whenever the player is actively entering initials or scrubbing replay.
		const bool bDebriefInputActive = Input.MoveX != 0 || Input.MoveY != 0 || HoldStep != 0 || Input.ReplayScrub != 0 || Input.ReplaySeek >= 0.0 || Input.InitialsCursor >= 0;
		if (bDebriefInputActive) { DebriefIdleSeconds = 0.0; }
		else { DebriefIdleSeconds += Dt; }
		if (bInitialsLive)
		{
			const int LetterStep = Input.MoveY != 0 ? Input.MoveY : HoldStep;
			if (Input.InitialsCursor >= 0 && Input.InitialsCursor <= 2) { Cursor = Input.InitialsCursor; }
			if (LetterStep != 0) { Initials[Cursor] = Step(Initials[Cursor], LetterStep); }
			if (Input.MoveX != 0) { Cursor = std::max(0, std::min(2, Cursor + Input.MoveX)); }
		}
		if (Input.bReplayPlayPause) { bReplayPlaying = !bReplayPlaying; }
		if (Input.bReplayRate) { ReplayRate = ReplayRate == 1 ? 2 : (ReplayRate == 2 ? 4 : 1); }
		if (Input.ReplaySetRate == 1 || Input.ReplaySetRate == 2 || Input.ReplaySetRate == 4) { ReplayRate = Input.ReplaySetRate; }
		if (Input.ReplaySeek >= 0.0 && Input.ReplaySeek <= 1.0 && FlightLength > 0.0) { ReplayTime = Input.ReplaySeek * FlightLength; }
		if (Input.ReplayScrub != 0) { ReplayTime += Input.ReplayScrub * Dt * 4.0; }
		else if (bReplayPlaying) { ReplayTime += Dt * ReplayRate; }
		if (FlightLength > 0.0)
		{
			if (ReplayTime > FlightLength) { ReplayTime = 0.0; }
			if (ReplayTime < 0.0) { ReplayTime = 0.0; }
		}
		// ARCADE: button 2 (Back) held for RetryHoldSeconds on the crash screen is a retry too; counted from the end of the guard, on the crash screen only.
		const bool bCrashRetry = Host.Outcome == EGTRunOutcome::Crashed && Config.bFlyAgainOnCrash && !Finished.empty();
		const double BackHeldBefore = RetryHoldElapsed;
		if (bCrashRetry && Config.bInstantRetry && StateSeconds >= Config.DebriefGuardSeconds && Input.bBackHeld) { RetryHoldElapsed += Dt; } else { RetryHoldElapsed = 0.0; }
		if (bCrashRetry && Config.bInstantRetry && BackHeldBefore > 0.0 && !Input.bBackHeld && BackHeldBefore < Config.RetryHoldSeconds)
		{
			// ARCADE (2026-12-11): on the crash screen a TAP of Back (released before the retry hold completes) is EXIT, back to the Wall; holding it is the retry.
			RetryHoldElapsed = 0.0;
			IdleInputSeconds = 0.0;
			Events.bEndSession = true;
			Move(EGTFlowState::Wall, Events);
			return;
		}
		if (bCrashRetry && Config.bInstantRetry && ((Input.bConfirm && StateSeconds >= Config.DebriefGuardSeconds) || RetryHoldElapsed >= Config.RetryHoldSeconds))
		{
			// "Fly again", instantly: the mission is loaded and the world is warm, so the run starts again at once; the host resets the run, the ghost and the clock.
			RetryHoldElapsed = 0.0;
			Events.bFlyAgain = true;
			Events.bInstantRetry = true;
			Events.bStartRun = true;
			Move(EGTFlowState::Fly, Events);
			return;
		}
		if (Input.bConfirm && StateSeconds >= Config.DebriefGuardSeconds && Host.Outcome == EGTRunOutcome::Crashed && Config.bFlyAgainOnCrash && !Finished.empty())
		{
			// "Fly again": the same aircraft and mission, straight to the Brief (which skips Drop -> Launch since the mission is already loaded).
			Events.bFlyAgain = true;
			bFlyAgainPending = true;
			Move(EGTFlowState::Brief, Events);
			return;
		}
		// ARCADE: no Recap after the Debrief (and so no X to it, and no QR): the Debrief ends the session itself.
		if (Config.bSkipRecap)
		{
			TickDebriefEnd(Input, Host, Events);
			return;
		}
		// [Gemini GEM-UI] Crashed Debrief: X (bCycleLens / "Flight video & QR") goes to Recap so crashed visitors can still scan their flight QR code.
		if (Input.bCycleLens && StateSeconds >= Config.DebriefGuardSeconds && Host.Outcome == EGTRunOutcome::Crashed)
		{
			Move(EGTFlowState::Recap, Events);
			return;
		}
		if ((Input.bConfirm && StateSeconds >= Config.DebriefGuardSeconds) || DebriefIdleSeconds >= Config.DebriefSeconds)
		{
			Move(EGTFlowState::Recap, Events);
		}
	}

	/** ARCADE (bSkipRecap): how the Debrief ends when no Recap follows it. Fly again after a crash was handled before this. The walk-away (PostMissionReturnSeconds, in Tick) is the
	 *  timer when it is on; without it (the unattended autopilot, the unit tests) the Debrief's own DebriefSeconds without input ends it, so no run can sit on the Debrief for ever. */
	void TickDebriefEnd(const FGTFlowInput& Input, const FGTFlowHostStatus& Host, FGTFlowEvents& Events)
	{
		const bool bGuardOver = StateSeconds >= Config.DebriefGuardSeconds;
		const bool bSigning = Config.bArcadeInitials && DebriefTakesInitials(Host.Outcome);
		if (bSigning && bGuardOver)
		{
			// The cabinet's entry: the button accepts the letter and steps to the next (on the third it finishes, below); Back steps one letter back and never leaves.
			if (Input.bConfirm && Cursor < 2) { ++Cursor; DebriefIdleSeconds = 0.0; return; }
			if (Input.bBack && Cursor > 0) { --Cursor; DebriefIdleSeconds = 0.0; return; }
		}
		const bool bConfirmed = Input.bConfirm && bGuardOver;
		const bool bBackIsRetry = Config.bInstantRetry && Host.Outcome == EGTRunOutcome::Crashed && Config.bFlyAgainOnCrash && !Finished.empty();   // ARCADE: on the crash screen Back is the hold-to-retry (TickDebrief), not a way out
		const bool bLeft = Input.bBack && bGuardOver && !bBackIsRetry && !DebriefTakesInitials(Host.Outcome);   // nothing to sign (a crash, a lock, a time-out): Back leaves for the Wall
		const bool bTimedOut = Config.PostMissionReturnSeconds <= 0.0 && DebriefIdleSeconds >= Config.DebriefSeconds;
		if (bConfirmed || bLeft || bTimedOut)
		{
			IdleInputSeconds = 0.0;
			// ARCADE unlock (Config.bDebriefContinuesSession): the session has earned the locked aircraft, so the player's press leads back to the cards with the session
			// open. Only a press does it: the Debrief's time-out here and the walk-away (in Tick) still end the session at the Wall.
			if (Config.bDebriefContinuesSession && !bTimedOut && !Finished.empty())
			{
				bMissionFailed = false;
				Initials[0] = Initials[1] = Initials[2] = 'A';
				Events.bContinueSession = true;
				Move(EGTFlowState::Choose, Events);
				return;
			}
			Events.bEndSession = true;
			Move(EGTFlowState::Wall, Events);
		}
	}

	/** Up (+1) moves A toward B: the letter list wraps. */
	static char Step(char C, int Direction)
	{
		int V = (C >= 'A' && C <= 'Z' ? C - 'A' : 0) + (Direction > 0 ? 1 : 25);
		return static_cast<char>('A' + V % 26);
	}

	EGTFlowState State = EGTFlowState::Wall;
	double StateSeconds = 0.0;
	double TotalWallSeconds = 0.0;
	uint32_t Serial = 1;
	std::vector<EGTAircraftId> Finished;
	int Selected = 0;
	bool bTouched = false;
	bool bBrowsed = false;
	bool bHeldChoose = false;     // the highlighted row is LOCKED (last Choose tick): no timed start, so no countdown
	bool bModeStage = false;      // ARCADE: Choose is showing the mode cards (EnterModeStage / LeaveModeStage)
	double StageStartSeconds = 0.0;   // ARCADE: StateSeconds when the current stage of Choose began (0 for the booth), for the 0.3 s confirm guards
	double ScreenIdleSeconds = 0.0;   // ARCADE: seconds on Choose or the Brief with no input (FGTFlowConfig::IdleReturnSeconds)
	int ModeIndex = 0;            // the highlighted card
	EGTPlayMode PlayMode = EGTPlayMode::SinglePlayer;
	std::array<double, GTArcade::kModeCount> ModeFocus = {1.0, 0.0, 0.0};
	double ModeShakeAge = -1.0;   // seconds since a press on a locked card; -1 = not shaking
	GTArcade::FFreeFlyStage FreeFly;       // ARCADE Free Fly: the globe and aircraft-select stages of Choose, the chosen place and aircraft, the roster's locks
	bool bFreeFlyCrashMenu = false;        // ARCADE Free Fly: the crashed flight's RESTART or EXIT choice is up (TickFreeFlight)
	double FreeFlightIdleSeconds = 0.0;    // ARCADE Free Fly: seconds of the flight with nobody at the controls (TickFreeFlight)
	bool bHostGlobeView = false;           // ARCADE Free Fly: where the host's globe is centred (last tick), so the globe stage starts its turn from there
	double HostGlobeLatDeg = 0.0, HostGlobeLonDeg = 0.0;
	double LastBrowseSeconds = 0.0;
	bool bFloorVisible = true;
	EGTLens Lens = EGTLens::Exposure;
	int ScanTotal = 0;
	int PickedIndex = -1;
	double ReplayTime = 0.0;
	int ReplayRate = 1;
	bool bReplayPlaying = true;
	double FlightLength = 0.0;
	int Cursor = 0;
	char Initials[3] = {'A', 'A', 'A'};
	bool bMissionFailed = false;
	double FlyEndedSeconds = 0.0;
	FGTAcquisition Acq;
	FGTAcqConfig AcqRun;   // the config of the scan in play: Config.Acquisition, or its arcade version
	FGTAcqFeedback AcqFeedback;
	bool bAcqAttempted = false;
	EGTAcqDevice LiveAcqDevice = EGTAcqDevice::Pad;   // the device in use this frame (the glyphs while Acquire is live)
	bool bHavePrevAcq = false;
	FGTAcqSequence PrevAcqSequence = {0, 1, 2, 3};
	// [Gemini GEM-UI] Extended Debrief timeout, kiosk Recap idle timeout, and idle booth attract state.
	double DebriefIdleSeconds = 0.0;
	double RecapIdleElapsed = 0.0;
	double PostMissionIdleElapsed = 0.0;   // seconds the Debrief and Recap have gone untouched (Config.PostMissionReturnSeconds), see Tick
	GTArcade::FHoldRepeat InitialsHold;    // ARCADE: the repeat of a held up or down on the Debrief's initials (Config.bArcadeInitials)
	double IdleInputSeconds = 0.0;   // idle autoplay clock, see Tick
	bool bAttractDemo = false;
	bool bHasSeenDrop = false;     // once per running game, shared across modes and Wall visits
	bool bSkipBoardRecord = false;
	// [Gemini GEM-R2] True while Brief was entered from Debrief crash-retry (mission already loaded; confirming skips Drop straight to Launch).
	bool bFlyAgainPending = false;
	double RetryHoldElapsed = 0.0;
	int AttractMissionIndex = 0;
};
