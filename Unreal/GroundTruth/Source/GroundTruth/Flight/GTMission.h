#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "Flight/GTAircraft.h"
#include "Radar/GTRadar.h"
#include "Scoring/GTGates.h"

struct FGTRoutePoint
{
	double EastM = 0.0;
	double NorthM = 0.0;
};

/**
 * One mission, as data keyed by aircraft id (LANTERN, PETREL or HALCYON each get their own; MOTH is the spare). The editor
 * fills this from Config/missions.json (WS4); tests fill it from synthetic valleys. Heights are absolute elevation.
 */
struct FGTMissionSpec
{
	std::string MissionId = "mission";
	EGTAircraftId Aircraft = EGTAircraftId::Petrel;

	double StartEastM = 0.0;
	double StartNorthM = 0.0;
	/** Start height above ground; 0 uses the aircraft's StartAglM. */
	double StartAglM = 0.0;
	/** Radians clockwise from north. */
	double StartHeadingRadians = 0.0;
	/** Start speed; 0 uses the aircraft's cruise speed (fixed wing) or hover (multirotor). */
	double StartSpeedMps = 0.0;

	double GoalEastM = 0.0;
	double GoalNorthM = 0.0;
	/** Zero or negative disables the goal (open-air tests). */
	double GoalRadiusM = 40.0;
	/** Route used by scripted pilots and ghosts (and by the UI for the mini-map); the player does not have to follow it. */
	std::vector<FGTRoutePoint> Route;

	double ParSeconds = 47.0;
	/** The run ends (timed out) at this time; the booth cap is 150 s (the old FRunClock::BoothLimitSeconds). */
	double RunLimitSeconds = 150.0;
	FGTLockConfig Lock;
	/** The height assist is on by default (the plan's forgiving-success aid); false forces EGTAssistMode::Off whatever AssistMode says. */
	bool bTerrainAssist = true;
	/** Which height assist (GTAircraft.h): Auto = the aircraft's default (Off for all three since 2026-11-28; Guard and Hug by setting). */
	EGTAssistMode AssistMode = EGTAssistMode::Auto;
	/** Crashes (2026-11-10, FLIGHT.md "Crashes"): the aircraft's hull (FGTAircraftSpec::GetHullRadiusM) hitting the ground raster or a corridor wall ends the run
	 *  with EGTRunOutcome::Crashed. False (the default, the older tests and tools): the old arcade bounce, never a teleport. The game sets it from gt.Flight.Crash (on). */
	bool bCrashOnImpact = false;
	/** A LIGHT pull-up while a terrain impact is predicted inside the last second of the warning (never for a wall; off by default; gt.Flight.PullUp). */
	bool bLightPullUp = false;
	/** Boost energy overrides (gt.Flight.BoostSeconds / gt.Flight.BoostRefillSeconds). <= 0 = use the aircraft's FGTAircraftSpec values. */
	double BoostSecondsOverride = 0.0;
	double BoostRefillSecondsOverride = 0.0;
	/** Optional gates on the best line (Scoring/GTGates.h), in route order, centres in this mission's frame. Empty: no gates, no line term. */
	std::vector<FGTGate> Gates;
	/** Track sample interval in fixed ticks (12 ticks = 10 Hz). */
	uint32_t TrackSampleIntervalTicks = 12;
};

/** The assist mode a run of this mission uses: Off when bTerrainAssist is false, the aircraft's default for Auto, else the mission's. */
inline EGTAssistMode GTResolveAssistMode(const FGTMissionSpec& Mission, const FGTAircraftSpec& Spec)
{
	if (!Mission.bTerrainAssist || !Spec.Assist.bEnabled) { return EGTAssistMode::Off; }
	if (Mission.AssistMode != EGTAssistMode::Auto) { return Mission.AssistMode; }
	return Spec.Assist.DefaultMode == EGTAssistMode::Auto ? EGTAssistMode::Hug : Spec.Assist.DefaultMode;
}
