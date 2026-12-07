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

#include "Arcade/GTArcadeModes.h"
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
	double CrashBeatSeconds = 1.8;            // a crash stays in the Fly view this long (impact effect, CRASHED text) before the Debrief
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
	bool bOpenSettings = false;   // Tab, or the pad's Start alone: the director opens the settings menu (never the controller's business)
	int SelectIndex = -1;         // pointer: choose aircraft card N (Choose)
	int ChoosePin = -1;           // pointer: highlight location row N (Choose; the director consumes it, the controller never sees it)
	int ModeSelect = -1;          // pointer: highlight mode card N (ARCADE Choose cards stage; the controller reads it there)
	bool bBrowse = false;         // the visitor moved the Choose location list this frame (the director sets it): the timed start waits for them
	bool bHoldChoose = false;     // the highlighted row is a LOCKED one (every frame): no timed start while it is
	int InitialsCursor = -1;      // pointer: put the initials cursor on letter N (Debrief)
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
	bool bWorldReady = true;        // the world load gate (Flow/GTLoadGate.h) is open: terrain, buildings and the hologram are fully loaded. While false the Wall and the Drop hold (their clocks stay at 0) and the loading screen covers them. True by default so hosts without a gate behave as before.
	bool bMissionFailed = false;
	bool bRunFinished = false;      // the core's run ended
	EGTRunOutcome Outcome = EGTRunOutcome::None;
	double FlightSeconds = 0.0;     // for the replay length
	uint64_t AcquisitionSeed = 0;   // entropy for this run's sequence (the host draws it from time; tests pass fixed values); read when Acquire begins
};

/** What the controller asks the host to do this tick. All false when nothing changed. */
struct FGTFlowEvents
{
	bool bStateChanged = false;
	EGTFlowState From = EGTFlowState::Wall;
	EGTFlowState To = EGTFlowState::Wall;
	bool bNewSession = false;       // a visitor started: new session id and a fresh capability log
	bool bLoadMission = false;      // enter Drop: load the mission for SelectedAircraft
	bool bStartRun = false;         // enter Fly: start the core's run
	bool bAbortRun = false;         // Fly hit the hard cap: the host must end the run (timed out)
	bool bFlyAgain = false;         // Debrief after a crash, confirm: back to the Brief with the same mission; the host resets the run
	bool bBeginAcquire = false;     // enter Acquire: time dilation, rail camera, rings (v2); the sequence is in GetAcquisitionResult()
	bool bBeginScan = false;        // enter Scan
	std::array<FGTAcqCueEvent, GTAcqMaxCuesPerTick> AcqCues{}; // feedback cues this tick (Acquire only), in order: the host plays each as picture + sound + rumble
	int NumAcqCues = 0;
	bool bEndSession = false;       // back to the Wall after a flight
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
		IdleInputSeconds = 0.0;
		bAttractDemo = false;
		bSkipBoardRecord = false;
		bFlyAgainPending = false;
		AttractMissionIndex = 0;
		bModeStage = false;
		ModeIndex = 0;
		PlayMode = EGTPlayMode::SinglePlayer;
		ModeShakeAge = -1.0;
		ScreenIdleSeconds = 0.0;
		StageStartSeconds = 0.0;
	}

	EGTFlowState GetState() const { return State; }
	double GetStateSeconds() const { return StateSeconds; }
	uint32_t GetSerial() const { return Serial; }
	const std::vector<EGTAircraftId>& GetFinished() const { return Finished; }
	int GetSelectedIndex() const { return Selected; }
	/** ARCADE: the mode cards are up (a stage of Choose), the highlighted card, and the mode the visitor confirmed (Single Player until they confirm another). */
	bool IsModeStage() const { return bModeStage && State == EGTFlowState::Choose; }
	int GetModeIndex() const { return ModeIndex; }
	EGTPlayMode GetPlayMode() const { return PlayMode; }
	bool HasChosen() const { return bTouched; }
	EGTAircraftId GetSelectedAircraft() const { return Finished.empty() ? EGTAircraftId::Petrel : Finished[static_cast<size_t>(Selected)]; }
	// [Gemini GEM-UI] Remaining seconds before Debrief auto-advances to Recap (0 outside Debrief).
	double GetDebriefRemainingSeconds() const { return State == EGTFlowState::Debrief ? std::max(0.0, Config.DebriefSeconds - DebriefIdleSeconds) : 0.0; }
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
		const FGTAcqConfig& C = Config.Acquisition;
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
		case EGTFlowState::Fly: return Config.FlyHardCapSeconds;
		case EGTFlowState::Acquire: return GetAcquireNominalSeconds() + Config.AcquireHardCapMarginSeconds;
		case EGTFlowState::Scan: return Config.ScanSeconds;
		case EGTFlowState::Debrief: return Config.DebriefSeconds;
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
		Out.AutoPickSecondsRemaining = (State == EGTFlowState::Choose && !bModeStage && Config.bChooseAutoAdvance && !bTouched) ? std::max(0.0, Config.ChooseAutoPickSeconds - StateSeconds) : -1.0;
		Out.ChooseStartSecondsRemaining = -1.0;
		Out.ChooseStartTotalSeconds = Config.ChooseAutoPickSeconds;
		if (State == EGTFlowState::Choose && !bModeStage && Config.bChooseAutoAdvance && !(bTouched && bHeldChoose))
		{
			// The visible countdown to the timed start, in every case: untouched (auto-pick), touched, or browsing (each browse step restarts the idle window).
			const double End = !bTouched ? Config.ChooseAutoPickSeconds : std::max(Config.ChooseSeconds, bBrowsed ? LastBrowseSeconds + Config.ChooseBrowseIdleSeconds : 0.0);
			const double Begin = bBrowsed ? LastBrowseSeconds : 0.0;
			Out.ChooseStartSecondsRemaining = std::max(0.0, End - StateSeconds);
			Out.ChooseStartTotalSeconds = std::max(1.0e-3, End - Begin);
		}
		Out.Mission.bRadarFloorVisible = bFloorVisible;
		Out.Mission.Lens = Lens;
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
		if (bAcqAttempted) { Out.AcquisitionLabels = GTAcqSequenceLabels(Config.Acquisition, State == EGTFlowState::Acquire ? LiveAcqDevice : Acq.GetResult().Device, Acq.GetSequence()); }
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
					|| Input.MoveX != 0 || Input.MoveY != 0 || Input.ModeSelect >= 0 || Input.ChoosePin >= 0 || Input.bCycleLens || Input.bToggleFloor;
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
			if (Config.PostMissionReturnSeconds > 0.0 && (State == EGTFlowState::Debrief || State == EGTFlowState::Recap))
			{
				if (bAnyActivity) { PostMissionIdleElapsed = 0.0; }
				else { PostMissionIdleElapsed += Dt; }
				if (State == EGTFlowState::Recap && PostMissionIdleElapsed >= Config.PostMissionReturnSeconds)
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
			else if (StateSeconds >= Config.DropSeconds && Host.bMissionReady)
			{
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
			if (StateSeconds >= Config.LaunchPreflightSeconds + Config.LaunchCountSeconds)
			{
				Events.bStartRun = true;
				Move(EGTFlowState::Fly, Events);
			}
			break;
		case EGTFlowState::Fly:
			FlightLength = Host.FlightSeconds;
			if (!Host.bRunFinished) { FlyEndedSeconds = 0.0; }
			if (Host.bRunFinished)
			{
				FlyEndedSeconds += Dt;
				if (Host.Outcome == EGTRunOutcome::Complete && Config.bAcquisitionEnabled && !bAttractDemo)
				{
					Acq.Reset();
					AcqFeedback.Reset();
					Acq.Configure(Config.Acquisition);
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
		ModeShakeAge = -1.0;
		for (int I = 0; I < GTArcade::kModeCount; ++I) { ModeFocus[static_cast<size_t>(I)] = I == ModeIndex ? 1.0 : 0.0; }
		StageStartSeconds = StateSeconds;   // the guard clocks below count from here; the state clock and the serial run on (one visit to Choose, as scripts and the autopilot see it)
	}

	/** The cards were confirmed: on to the mission list (the Choose screen as the booth knows it), or straight to the Brief when only one aircraft is finished. */
	void LeaveModeStage(FGTFlowEvents& Events)
	{
		bModeStage = false;
		PlayMode = GTArcade::ModeInfo(ModeIndex).Mode;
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
		if (!GTArcade::ModeAvailable(ModeIndex)) { ModeShakeAge = 0.0; return; }   // COMING SOON: the card only shakes
		LeaveModeStage(Events);
	}

	void TickChoose(const FGTFlowInput& Input, FGTFlowEvents& Events)
	{
		if (bModeStage) { TickModeStage(Input, Events); return; }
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
		// [Gemini GEM-UI] Reset/extend the Debrief timeout whenever the player is actively entering initials or scrubbing replay.
		const bool bDebriefInputActive = Input.MoveX != 0 || Input.MoveY != 0 || Input.ReplayScrub != 0 || Input.ReplaySeek >= 0.0 || Input.InitialsCursor >= 0;
		if (bDebriefInputActive) { DebriefIdleSeconds = 0.0; }
		else { DebriefIdleSeconds += Dt; }
		if (Input.InitialsCursor >= 0 && Input.InitialsCursor <= 2) { Cursor = Input.InitialsCursor; }
		if (Input.MoveY != 0) { Initials[Cursor] = Step(Initials[Cursor], Input.MoveY); }
		if (Input.MoveX != 0) { Cursor = std::max(0, std::min(2, Cursor + Input.MoveX)); }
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
		if (Input.bConfirm && StateSeconds >= Config.DebriefGuardSeconds && Host.Outcome == EGTRunOutcome::Crashed && Config.bFlyAgainOnCrash && !Finished.empty())
		{
			// "Fly again": the same aircraft and mission, straight to the Brief (which skips Drop -> Launch since the mission is already loaded).
			Events.bFlyAgain = true;
			bFlyAgainPending = true;
			Move(EGTFlowState::Brief, Events);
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
	FGTAcqFeedback AcqFeedback;
	bool bAcqAttempted = false;
	EGTAcqDevice LiveAcqDevice = EGTAcqDevice::Pad;   // the device in use this frame (the glyphs while Acquire is live)
	bool bHavePrevAcq = false;
	FGTAcqSequence PrevAcqSequence = {0, 1, 2, 3};
	// [Gemini GEM-UI] Extended Debrief timeout, kiosk Recap idle timeout, and idle booth attract state.
	double DebriefIdleSeconds = 0.0;
	double RecapIdleElapsed = 0.0;
	double PostMissionIdleElapsed = 0.0;   // seconds the Debrief and Recap have gone untouched (Config.PostMissionReturnSeconds), see Tick
	double IdleInputSeconds = 0.0;   // idle autoplay clock, see Tick
	bool bAttractDemo = false;
	bool bSkipBoardRecord = false;
	// [Gemini GEM-R2] True while Brief was entered from Debrief crash-retry (mission already loaded; confirming skips Drop straight to Launch).
	bool bFlyAgainPending = false;
	int AttractMissionIndex = 0;
};
