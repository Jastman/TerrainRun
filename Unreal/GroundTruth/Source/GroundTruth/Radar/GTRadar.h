#pragma once

#include <cstdint>

#include "Flight/GTMath.h"
#include "Flight/GTQueries.h"

/**
 * Synthetic radar margin, exposure and lock timer. The radar floor is illustrative and synthetic; nothing here models a
 * real radar. The floor raster is absolute elevation (same datum as the aircraft's absolute height), baked offline from
 * the terrain by the radar-floor generator (WS2), and the same value feeds the HUD, the lock timer and the debrief.
 *
 * SIGN CONVENTIONS (two, on purpose; both are exposed so UI and data code never have to flip a sign):
 *  - MarginM  = aircraft absolute height minus floor height (the WS3 brief). Positive means above the floor: SEEN.
 *  - HiddenMarginM = floor minus aircraft (= -MarginM). Positive means below the floor: HIDDEN. This is the sign the
 *    storyboard gauge shows ("+31 m hidden") and the sign of a structure's exposure_m (floor minus roof height).
 */
struct FGTRadarSample
{
	bool bFloorKnown = false;
	double FloorM = 0.0;
	double AltitudeM = 0.0;
	double MarginM = 0.0;
	double HiddenMarginM = 0.0;
	/** True only where the floor is known and the aircraft is above it. Where there is no floor data nothing is seen. */
	bool bSeen = false;
};

/** Margin of an aircraft at (East, North, AltitudeM) against the floor. A null floor or a point off the raster is "no data". */
FGTRadarSample GTSampleRadar(const IGTFloorQuery* Floor, double EastM, double NorthM, double AltitudeM);

struct FGTLockConfig
{
	/** Seconds on the lock timer that end the run. */
	double LockSeconds = 3.0;
	/** Seconds the timer falls per second while hidden (0 = never falls; 1 = as fast as it rises). */
	double DecayPerSecond = 0.5;
};

/**
 * Exposure accumulator and lock timer. Tick it at a fixed rate. While seen the timer rises one second per second and the
 * run's total exposure grows; while hidden the timer falls at DecayPerSecond. Reaching LockSeconds latches bLocked.
 * The closest call is the smallest HiddenMarginM seen while hidden (the nearest the aircraft came to being seen).
 */
class FGTExposureTracker
{
public:
	void Reset(const FGTLockConfig& InConfig = FGTLockConfig());
	/** Returns true on the tick the lock is first reached. */
	bool Tick(double DeltaSeconds, const FGTRadarSample& Sample);

	double GetLockFraction() const { return Config.LockSeconds > 0.0 ? LockTimerSeconds / Config.LockSeconds : 0.0; }
	bool HasClosestCall() const { return bHasClosestCall; }

	FGTLockConfig Config;
	bool bSeenNow = false;
	bool bLocked = false;
	double LockTimerSeconds = 0.0;
	double PeakLockTimerSeconds = 0.0;
	/** Total seconds seen over the run (never decays; this is what the leaderboard shows). */
	double ExposureSeconds = 0.0;
	double HiddenSeconds = 0.0;
	/** Seconds with no floor data (counted as neither seen nor hidden). */
	double NoDataSeconds = 0.0;
	int SeenSegments = 0;
	double CurrentSegmentSeconds = 0.0;
	double LongestSegmentSeconds = 0.0;
	bool bHasClosestCall = false;
	double ClosestCallM = 0.0;
	double ClosestCallTimeSeconds = 0.0;
	double ElapsedSeconds = 0.0;
};
