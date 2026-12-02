#pragma once

#include "CoreMinimal.h"

struct FGTFlowSnapshot;
class AGTGreyboxPawn;

/**
 * Wall loop capture (Docs/GroundTruth/WALL_LOOP.md section 6, 2026-11-30). -GTWallCapture records every frame of an autopilot visit as a numbered
 * image plus a per-frame sidecar, so the Wall loop and the trailer are cut from real runs of the game (never hand-keyframed flight).
 *
 * Deterministic: the engine runs a fixed time step (1/fps of game time per frame, however long the frame takes to render and save), so the frame
 * sequence plays back at exactly fps whatever the PC's speed. Tiles stream in real time, so a slow capture only ever looks better loaded.
 *
 * Needs -dumpmovie on the same command line: that is what makes the engine render the game viewport to its own target (not straight to the window),
 * which the per-frame read-back needs. This class switches the engine's own every-frame dump off at once and requests one named, UI-free frame per tick
 * itself while the flow is in a captured state. The Slate UI (HUD, menus, prompts) is never in the frames; the Wall UI draws over the finished video live.
 *
 * Switches (all optional):
 *   -GTWallCapture[=<dir>]        output folder (default Saved/GroundTruth/WallCapture/<stamp>)
 *   -GTWallCaptureFps=<n>         frames per second of game time (default 30)
 *   -GTWallCaptureStates=<a,b>    flow states to record (default Choose,Drop,Launch,Fly,Scan,Debrief,Recap)
 *   -GTWallCaptureFpv=<p>,<s>     in Fly, switch to the first-person (low forward) camera for the last <s> seconds of every <p> (default 12,4; 0 = chase only)
 *   -GTWallCaptureExt=<png|bmp|jpg> frame format (default png)
 *   -GTWallCaptureTag=<name>      clip name written into the sidecar (default the aircraft name)
 *
 * Output: frames/f_000000.<ext>, frames.csv (one row per frame: state, game time, camera, seen, lock, height, speed, distance to goal, gates),
 * events.jsonl (state changes, SEEN on and off, gate passed or missed, boost, crash) and capture.json (settings and totals, written at the end).
 */
class FGTWallCapture
{
public:
	static bool IsRequested();

	/** Turns on the fixed time step and creates the output folder. */
	void Begin();
	/** Once per director tick, after the snapshot is filled. Requests this frame's picture when the state is captured. */
	void Update(const FGTFlowSnapshot& Snapshot, AGTGreyboxPawn* Pawn, const FString& MissionId, const FString& AircraftName);
	/** Writes capture.json and flushes the sidecars. Safe to call twice. */
	void Finish(const TCHAR* Why);

	const FString& GetOutputDir() const { return OutputDir; }

private:
	void Event(const FString& Kind, const FString& DetailJson);
	void Flush();
	bool IsCapturedState(const char* StateName) const;

	FString OutputDir;
	FString Ext = TEXT("png");
	FString Tag;
	FString Mission;
	FString Aircraft;
	TArray<FString> States;
	double Fps = 30.0;
	double FpvPeriod = 12.0;
	double FpvSeconds = 4.0;
	double GameSeconds = 0.0;

	int32 Frames = 0;
	int32 SkippedBusy = 0;
	uint32 LastSerial = 0xffffffffu;
	FString LastState;
	bool bLastSeen = false;
	bool bLastBoost = false;
	bool bLastCrashed = false;
	bool bLastLoading = false;
	int32 LastGatesPassed = 0;
	int32 LastGatesMissed = 0;
	bool bForcedFpv = false;
	bool bFinished = false;
	bool bBegun = false;

	FString CsvBuffer;
	FString EventBuffer;
};
