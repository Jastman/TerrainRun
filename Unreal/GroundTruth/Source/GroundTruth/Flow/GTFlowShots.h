#pragma once

#include "CoreMinimal.h"

#include "Flow/GTFlowShotPlanner.h"

struct FGTFlowSnapshot;

/**
 * Screenshot writer for unattended flow runs (WS5). Takes the orders of FGTFlowShotPlanner, requests the pictures one at a time with
 * FScreenshotRequest (the method the UI gallery uses, UI included), numbers them NN_<name>.png in Saved/GroundTruth/FlowShots/<stamp>/
 * and keeps a manifest.json with the state, time, mission and aircraft of each. Not a UObject; the flow director owns one.
 */
class FGTFlowShots
{
public:
	/** Creates the output folder. */
	void Begin();
	/** Called every frame with the REAL frame time. FlyProgress is 0..1 for the Fly state. */
	void Update(double RealDt, const FGTFlowSnapshot& Snapshot, double FlyProgress, const FString& MissionId, const FString& AircraftId);
	/** Queues one named picture now (the scripted gamepad pilot's "shot" lines, -GTInputScript; 2026-11-10). */
	void RequestNamed(const FString& Name, const FGTFlowSnapshot& Snapshot);
	/** Records a state change for the manifest's state log. */
	void LogState(const TCHAR* StateName, uint32 Serial, double ElapsedSeconds);
	/** True when nothing is waiting: no planned picture and no request in flight. */
	bool IsIdle() const;
	/** Writes the final manifest. */
	void Finish(bool bCompleted, const FString& Note);
	const FString& GetOutputDir() const { return OutputDir; }

private:
	struct FEntry
	{
		FString File;
		FString Name;
		FString State;
		uint32 Serial = 0;
		double StateSeconds = 0.0;
		double FlightClock = 0.0;
		FString Utc;
	};
	struct FStateLog { FString State; uint32 Serial = 0; double Elapsed = 0.0; };

	void WriteManifest(bool bCompleted, const FString& Note) const;

	FGTFlowShotPlanner Planner;
	TArray<TPair<FGTShotOrder, FEntry>> Queue;   // requested in order, one at a time
	TArray<FEntry> Written;
	TArray<FStateLog> States;
	FString OutputDir;
	FString Stamp;
	FString Mission;
	FString Aircraft;
	FString SessionCode;
	int32 Counter = 0;
	bool bInFlight = false;
	double SinceLastRequest = 0.0;
	static constexpr double MinGapSeconds = 0.5;
};
