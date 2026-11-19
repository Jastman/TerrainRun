#pragma once

// The booth loop as a pure state machine (WS5, gt-flow): Wall, Choose your aircraft, Drop, Brief, Fly, Scan, Debrief, Recap,
// then the Wall again. Plain C++, header-only, no Unreal types: the director (AGTFlowDirector) feeds it frame time, the visitor's
// button edges and what the flight core reports, and acts on the events it returns. Tested without the editor.
//
// Every state has a timeout, so an unattended booth always returns to the Wall:
//   Wall    waits for the confirm button it shows (A, Enter, Space or a click; never a stick, 2026-11-10); WallAutoAdvanceSeconds > 0 lets a soak test start by itself.
//   Choose  lists only FINISHED aircraft; with one finished it is skipped. Untouched for ChooseAutoPickSeconds (6 s), the default
//           aircraft (PETREL if finished) starts; touched, the highlighted one starts at ChooseSeconds (7 s).
//   Drop    cinematic, 8 s, no input; also waits (up to a cap) for the mission to be ready, and returns to the Wall if it fails.
//   Brief   12 s then launches by itself; A launches at once, Y toggles the radar floor, X cycles the lens.
//   Fly     until the core's run ends (reached the goal, locked, timed out, crashed) or the hard cap. Reaching the goal goes to the Scan; a
//           lock or a time-out goes straight to the Debrief (the relay was not reached); a crash stays CrashBeatSeconds (1.8 s) in the Fly
//           view (the impact effect), then goes to the Debrief.
//   Acquire the TARGET ACQUISITION SEQUENCE (Docs/GroundTruth/ACQUISITION.md; Flow/GTAcquisition.h): entered when the run Completes. The visitor enters the shown 4-input
//           sequence inside a REAL-time window (the host passes unscaled frame time, so slow motion never stretches it). Full success goes to the Scan; a wrong press or
//           a time-out goes to the Debrief (relay reached, data not acquired). The flight clock is stopped. bAcquisitionEnabled false skips it (Fly Complete goes to the Scan).
//   Scan    8 s low orbit of the relay compound. The flight clock is STOPPED for the whole state (bClockRunning false).
//   Debrief 20 s: initials entry (stick up and down set the letter, left and right move the cursor), replay controls, A moves on.
//           After a CRASH the confirm button is "Fly again": it goes straight back to the Brief of the same aircraft and mission (no Wall, no Choose,
//           no Drop), the host resets the run; left alone it times out to the Recap and the Wall as ever.
//   Recap   15 s, then the Wall; the confirm button it shows (A, Enter, Space or a click) after a short guard returns to the Wall early.
//
// Storyboard v8 timings are the defaults. "5 s Wall" is the attract loop length, not a wait before a press is accepted.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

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
	double ChooseSeconds = 7.0;
	double ChooseAutoPickSeconds = 6.0;
	double ChooseBrowseIdleSeconds = 8.0;     // once the visitor has browsed the location list, this long without a move before the highlighted aircraft starts
	double DropSeconds = 8.0;
	double DropMissionWaitCapSeconds = 20.0;  // after the 8 s, how long to wait for the mission to load before giving up
	double BriefSeconds = 12.0;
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
	double RecapSeconds = 15.0;
	double RecapGuardSeconds = 1.0;
};

/** One frame of visitor input. Direction and button fields are EDGES (true for the one frame they were pressed). */
struct FGTFlowInput
{
	bool bConfirm = false;        // A, Space, Enter
	bool bAnyButton = false;      // a button or key was pressed (activity only; advances nothing since 2026-11-10; never a stick)
	int MoveX = 0;                // -1 left, +1 right (edge)
	int MoveY = 0;                // +1 up, -1 down (edge)
	bool bToggleFloor = false;    // Y
	bool bCycleLens = false;      // X
	bool bReplayPlayPause = false;
	bool bReplayRate = false;     // cycles 1x, 2x, 4x
	int ReplayScrub = 0;          // held: -1 back, +1 forward
	bool bBack = false;           // B or Esc: the loop has no use for it today (quit is the input layer's)
	int SelectIndex = -1;         // pointer: choose aircraft card N (Choose)
	int ChoosePin = -1;           // pointer: highlight location row N (Choose; the director consumes it, the controller never sees it)
	bool bBrowse = false;         // the visitor moved the Choose location list this frame (the director sets it): the timed start waits for them
	bool bHoldChoose = false;     // the highlighted row is a LOCKED one (every frame): no timed start while it is
	int InitialsCursor = -1;      // pointer: put the initials cursor on letter N (Debrief)
	int ReplaySetRate = 0;        // pointer: set the replay rate to 1, 2 or 4
	double ReplaySeek = -1.0;     // pointer: jump the replay to this fraction (0..1) of the flight
	/** TARGET ACQUISITION: edges of the mapped inputs this frame, bit N = abstract input N (A,B,X,Y,LB,RB,LT,RT; sticks never). The input layer builds it
	 *  (pad buttons, FGTAcqTriggerEdge for the analog triggers, the keyboard keys of FGTAcqConfig::KeyLabels). Counts only in Acquire. */
	uint32_t AcqPressMask = 0;
	EGTAcqDevice AcqDevice = EGTAcqDevice::Pad; // last-used device, for the glyphs and the track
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
	}

	EGTFlowState GetState() const { return State; }
	double GetStateSeconds() const { return StateSeconds; }
	uint32_t GetSerial() const { return Serial; }
	const std::vector<EGTAircraftId>& GetFinished() const { return Finished; }
	int GetSelectedIndex() const { return Selected; }
	bool HasChosen() const { return bTouched; }
	EGTAircraftId GetSelectedAircraft() const { return Finished.empty() ? EGTAircraftId::Petrel : Finished[static_cast<size_t>(Selected)]; }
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
		case EGTFlowState::Choose: return Config.ChooseSeconds;
		case EGTFlowState::Drop: return Config.DropSeconds;
		case EGTFlowState::Brief: return Config.BriefSeconds;
		case EGTFlowState::Launch: return Config.LaunchPreflightSeconds + Config.LaunchCountSeconds;
		case EGTFlowState::Fly: return Config.FlyHardCapSeconds;
		case EGTFlowState::Acquire: return GetAcquireNominalSeconds() + Config.AcquireHardCapMarginSeconds;
		case EGTFlowState::Scan: return Config.ScanSeconds;
		case EGTFlowState::Debrief: return Config.DebriefSeconds;
		case EGTFlowState::Recap: return Config.RecapSeconds;
		}
		return 0.0;
	}

	/** Fills the parts of the snapshot that belong to the state machine. The host fills everything else. */
	void FillSnapshot(FGTFlowSnapshot& Out) const
	{
		Out.State = State;
		Out.StateSeconds = StateSeconds;
		Out.StateLimitSeconds = GetLimitSeconds();
		Out.StateSecondsRemaining = Out.StateLimitSeconds > 0.0 ? std::max(0.0, Out.StateLimitSeconds - StateSeconds) : 0.0;
		Out.StateSerial = Serial;
		Out.AttractSeconds = Config.WallLoopSeconds > 0.0 ? std::fmod(TotalWallSeconds, Config.WallLoopSeconds) : 0.0;
		Out.SelectedIndex = Selected;
		Out.AutoPickSecondsRemaining = (State == EGTFlowState::Choose && !bTouched) ? std::max(0.0, Config.ChooseAutoPickSeconds - StateSeconds) : -1.0;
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
	}

	FGTFlowEvents Tick(double DeltaSeconds, const FGTFlowInput& Input, const FGTFlowHostStatus& Host)
	{
		FGTFlowEvents Events;
		const double Dt = DeltaSeconds > 0.0 ? DeltaSeconds : 0.0;
		LiveAcqDevice = Input.AcqDevice;
		StateSeconds += Dt;
		if (State == EGTFlowState::Wall) { TotalWallSeconds += Dt; }
		// Only the button a screen SHOWS advances it (Jake, 2026-11-10): the Wall ("Press A to fly") and the Recap ("Next flight") move on with
		// confirm (A, Enter, Space, or a click on the screen), never with a stick, the mouse moving, or another button. Timers still apply.
		const bool bShownConfirm = Input.bConfirm;
		switch (State)
		{
		case EGTFlowState::Wall:
			// The world is still loading (app start): the Wall waits, its guard clock restarts when the loading screen lifts, so no button press can skip past it.
			if (!Host.bWorldReady) { StateSeconds = 0.0; break; }
			if ((bShownConfirm && StateSeconds >= Config.WallGuardSeconds) || (Config.WallAutoAdvanceSeconds > 0.0 && StateSeconds >= Config.WallAutoAdvanceSeconds))
			{
				Events.bNewSession = true;
				LeaveWallToChooseOrDrop(Events);
			}
			break;
		case EGTFlowState::Choose:
			TickChoose(Input, Events);
			break;
		case EGTFlowState::Drop:
			if (Host.bMissionFailed)
			{
				bMissionFailed = true;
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
				Move(EGTFlowState::Brief, Events);
			}
			else if (StateSeconds >= Config.DropSeconds + Config.DropMissionWaitCapSeconds)
			{
				bMissionFailed = true;
				Events.bError = true;
				Events.bEndSession = true;
				Move(EGTFlowState::Wall, Events);
			}
			break;
		case EGTFlowState::Brief:
			// (2026-11-13 r7: the Radar floor and Lens buttons are gone from the Brief; the T and X keys do nothing here.)
			if ((Input.bConfirm && StateSeconds >= Config.BriefGuardSeconds) || StateSeconds >= Config.BriefSeconds)
			{
				// Not straight into the flight (Jake, 2026-11-18): a takeoff beat and a 3-2-1 first (Launch), then Fly (MISSION START).
				Move(EGTFlowState::Launch, Events);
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
				if (Host.Outcome == EGTRunOutcome::Complete && Config.bAcquisitionEnabled)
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
				if (Acq.GetResult().bFullSuccess)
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
				BeginDebrief(Events); // safety net: the machine always finishes by itself
			}
			break;
		case EGTFlowState::Scan:
			if (StateSeconds >= Config.ScanSeconds) { BeginDebrief(Events); }
			break;
		case EGTFlowState::Debrief:
			TickDebrief(Dt, Input, Host, Events);
			break;
		case EGTFlowState::Recap:
			if ((bShownConfirm && StateSeconds >= Config.RecapGuardSeconds) || StateSeconds >= Config.RecapSeconds)
			{
				Events.bEndSession = true;
				Move(EGTFlowState::Wall, Events);
			}
			break;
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
		++Serial;
		if (To == EGTFlowState::Wall) { TotalWallSeconds = 0.0; }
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
			LastBrowseSeconds = 0.0;
			Selected = DefaultIndex();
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
		Initials[0] = Initials[1] = Initials[2] = 'A';
		Cursor = 0;
		if (Finished.size() <= 1)
		{
			// One finished aircraft (or none, which the host reports as an error): the Choose screen is skipped.
			Selected = DefaultIndex();
			Events.bLoadMission = !Finished.empty();
			if (Finished.empty()) { Events.bError = true; Events.bEndSession = true; StateSeconds = 0.0; return; }
			Move(EGTFlowState::Drop, Events);
		}
		else
		{
			Move(EGTFlowState::Choose, Events);
		}
	}

	void TickChoose(const FGTFlowInput& Input, FGTFlowEvents& Events)
	{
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
		bool bGo = false;
		if (Input.bConfirm && StateSeconds >= 0.3) { bGo = true; bTouched = true; }
		else if (!bTouched && StateSeconds >= Config.ChooseAutoPickSeconds) { Selected = DefaultIndex(); bGo = true; }
		else if (StateSeconds >= Config.ChooseSeconds && !Input.bHoldChoose && (!bBrowsed || StateSeconds - LastBrowseSeconds >= Config.ChooseBrowseIdleSeconds)) { bGo = true; }
		if (bGo)
		{
			Events.bLoadMission = true;
			Move(EGTFlowState::Drop, Events);
		}
	}

	void BeginDebrief(FGTFlowEvents& Events) { Move(EGTFlowState::Debrief, Events); }

	void TickDebrief(double Dt, const FGTFlowInput& Input, const FGTFlowHostStatus& Host, FGTFlowEvents& Events)
	{
		FlightLength = Host.FlightSeconds > 0.0 ? Host.FlightSeconds : FlightLength;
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
			// "Fly again": the same aircraft and mission, straight to the Brief (which launches by itself or on A, as ever).
			Events.bFlyAgain = true;
			Move(EGTFlowState::Brief, Events);
			return;
		}
		if ((Input.bConfirm && StateSeconds >= Config.DebriefGuardSeconds) || StateSeconds >= Config.DebriefSeconds)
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
};
