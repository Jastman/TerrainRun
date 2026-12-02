#pragma once

// "Close and hidden" for every mission (2026-11-09, SKILL_CONTENT.md 6.7 item 4, FLIGHT.md "Scoring"). Plain C++, header-only.
//
// Seconds spent close to cover while the radar margin says HIDDEN: within GTCloseHiddenConstants::CloseSeconds (1.6 s) of travel from a blocking
// corridor wall (only where the mission has corridor data), or close under the radar ceiling: a hidden margin of at most CloseSeconds times
// the aircraft's climb limit (PETREL 1.6 s x 6 m/s = 9.6 m: the ceiling is "1.6 s away" at full climb). Paid per second with the same streak
// multiplier and cap as the corridor term (GTCloseHiddenConstants); the streak resets on any lock build-up and on a contact, and a gap of more
// than GapSeconds ends it. This pays the valley-run choice: fly just under the ceiling, or tuck against a wall, without being seen.
// The corridor-only figures in FGTCorridorStats stay as they were (HUD wall cues); this tracker is what the score uses.

#include <algorithm>
#include <cmath>

#include "Flight/GTCorridor.h"

struct FGTCloseHiddenTracker
{
	double CloseHiddenSeconds = 0.0;
	double WallSeconds = 0.0;      // the part of CloseHiddenSeconds that came from a wall
	double CeilingSeconds = 0.0;   // ... and from the ceiling (a tick near both counts once, in both of these)
	double StreakSeconds = 0.0;
	double BestStreakSeconds = 0.0;
	int Points = 0;
	double PointsExact = 0.0;
	double GapTimer = 0.0;
	bool bCloseNow = false;

	void Reset() { *this = FGTCloseHiddenTracker(); }

	/** The multiplier the current streak pays (1 at the start; the HUD shows it while bCloseNow). */
	double GetMultiplier() const
	{
		return std::min(GTCloseHiddenConstants::MaxMultiplier,
			1.0 + GTCloseHiddenConstants::MultiplierPerStep * std::floor(StreakSeconds / GTCloseHiddenConstants::StreakStepSeconds));
	}

	/**
	 * One fixed tick. NearestWallSeconds: seconds of travel to the nearest blocking wall (infinity without a corridor). HiddenMarginM: floor minus
	 * aircraft (positive = hidden), meaningful when bFloorKnown. CeilingCloseM: how far under the ceiling still counts as close.
	 */
	void Tick(double Dt, double NearestWallSeconds, bool bFloorKnown, double HiddenMarginM, double CeilingCloseM, bool bHidden, bool bLockBuilding, bool bContact)
	{
		const bool bWall = NearestWallSeconds <= GTCloseHiddenConstants::CloseSeconds;
		const bool bCeiling = bFloorKnown && HiddenMarginM >= 0.0 && HiddenMarginM <= CeilingCloseM;
		bCloseNow = false;
		if (bContact || bLockBuilding) { StreakSeconds = 0.0; GapTimer = 0.0; return; }
		if (bHidden && (bWall || bCeiling))
		{
			bCloseNow = true;
			GapTimer = 0.0;
			CloseHiddenSeconds += Dt;
			if (bWall) { WallSeconds += Dt; }
			if (bCeiling) { CeilingSeconds += Dt; }
			StreakSeconds += Dt;
			BestStreakSeconds = std::max(BestStreakSeconds, StreakSeconds);
			const double Multiplier = std::min(GTCloseHiddenConstants::MaxMultiplier,
				1.0 + GTCloseHiddenConstants::MultiplierPerStep * std::floor(StreakSeconds / GTCloseHiddenConstants::StreakStepSeconds));
			PointsExact = std::min(static_cast<double>(GTCloseHiddenConstants::MaxPoints), PointsExact + GTCloseHiddenConstants::PointsPerSecond * Multiplier * Dt);
			Points = static_cast<int>(PointsExact);
		}
		else
		{
			GapTimer += Dt;
			if (GapTimer > GTCloseHiddenConstants::GapSeconds) { StreakSeconds = 0.0; }
		}
	}
};
