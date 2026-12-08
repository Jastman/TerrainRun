#pragma once

// TERRAIN RUN ARCADE: the game side of the usage statistics (Arcade/GTArcadeStats.h holds the plain-C++ store and its tests). One call a frame from the flow director
// (Flow/GTFlowDirectorUnlocks.cpp, UpdateUnlocks); everything else lives in Arcade/GTArcadeStatsRuntime.cpp.
//
// WHAT IS COUNTED
//  - flight seconds: real seconds of a flight a visitor (or the unattended -GTFlowAutopilot) flies, from the run clock being active; the idle attract demo is not counted.
//  - km: the run's distance flown (FGTFlightRun::GetDistanceFlownM), summed per frame.
//  - 3D tiles: ACesium3DTileset's patched counter (GetTilesNewlyRenderedTotal): every tile that newly entered a tileset's rendered set, summed over all tilesets, while a flight is
//    counted. A tile that leaves the view and comes back counts again, so it is "tile appearances on screen", not distinct tiles.
//  - sessions at the Wall's Start press, flights/location/aircraft/mode/hour at the flight's start, gates/crash/ACE run/unlock at the result, top Mach every frame of a flight.
// FLUSH: when a flight's result arrives, when a session ends, every kStatsFlushSeconds while there is something new, and at exit; the write runs on a worker thread.

#include <string>

#include "CoreMinimal.h"
#include "Flow/GTFlowSnapshot.h"

namespace GTArcadeStatsRT
{
	struct FInput
	{
		double RealSeconds = 0.0;
		double Dt = 0.0;
		bool bCounts = false;           // a real session: not the idle attract demo
		bool bOnWall = false;
		bool bFlying = false;           // the flow is in Fly and the run clock is active
		bool bNewSession = false;       // the Wall's Start
		bool bStartRun = false;         // this frame begins a flight
		bool bResult = false;           // this frame is the flight's result screen entry
		bool bSessionEnded = false;
		double RunDistanceM = 0.0;
		double SpeedMps = 0.0;
		double AltitudeM = 0.0;
		std::string Location, Aircraft, Mode;   // read at bStartRun
		int GatesPassed = 0;                    // read at bResult
		bool bCrashed = false, bAce = false, bUnlockedJet = false;
	};

	/** Loads the stores once (first call) and handles -GTArcadeFunFactNow. Cheap on every later call. */
	void Begin();
	/** Every frame; fills the Wall's FUN FACTS card. */
	void Update(const FInput& In, FGTFunFactState& OutCard);
	/** Writes now (blocking): for the exit. */
	void FlushNow();
}
