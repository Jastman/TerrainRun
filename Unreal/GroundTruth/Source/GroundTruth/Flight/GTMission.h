#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "Arcade/GTArcadePowerUps.h"
#include "Flight/GTAircraft.h"
#include "Radar/GTRadar.h"
#include "Scoring/GTGates.h"

struct FGTRoutePoint
{
	double EastM = 0.0;
	double NorthM = 0.0;
};

/**
 * TERRAIN RUN ARCADE, longer missions (ARCADE.md feature 8): a mid-run checkpoint. A circle on the plan view, passed with the goal's own segment test, in route order
 * (only the next one is live). Passing it adds BonusSeconds to the run's countdown clock (FGTMissionSpec::ClockSeconds), and the goal counts only after the last one,
 * so a long course cannot be cut short. The booth's missions have none and fly exactly as before.
 */
struct FGTCheckpoint
{
	double EastM = 0.0;
	double NorthM = 0.0;
	double RadiusM = 100.0;
	/** Seconds this checkpoint adds to the countdown clock (the time bonus). */
	double BonusSeconds = 0.0;
	/** Arc length along the route, metres, and the gate that stands at the checkpoint (-1: none): for the HUD and the map, never for the pass test. */
	double SM = 0.0;
	int GateIndex = -1;
	std::string Name;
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
	/** TERRAIN RUN ARCADE, Free Fly (Arcade/GTArcadeFreeFlyMission.h): a flight with no goal, no par and no clock at a preset place. The flag rides with the mission into the run
	 *  (FGTFlightRun::GetMission()), so the flight, the HUD and the scoring can tell a free flight from a mission. Today it only turns crashes off (the ground bounces). */
	bool bFreeFly = false;
	/** TERRAIN RUN ARCADE, terrain skim (Arcade/GTArcadeSkim.h): flying low builds a gate-points multiplier, a small speed gain and a faster boost refill. Off by default (the booth, the tests,
	 *  the ghosts); the pawn turns it on for an arcade player's mission, never in Free Fly. */
	bool bSkim = false;
	/** TERRAIN RUN ARCADE, longer missions (ARCADE.md feature 8): mid-run checkpoints in route order (see FGTCheckpoint). Empty: none, and the goal is live from the start. */
	std::vector<FGTCheckpoint> Checkpoints;
	/** TERRAIN RUN ARCADE power-ups (Arcade/GTArcadePowerUps.h): pickups along the line. Empty (the booth, the tests, Free Fly): none. */
	std::vector<GTArcade::PowerUps::FPickup> PowerUps;
	/** The countdown clock at the start, seconds; each checkpoint passed adds its BonusSeconds, and the run times out when the clock runs down. 0 (the booth): no countdown,
	 *  only RunLimitSeconds. RunLimitSeconds stays the hard limit and should be the clock plus every bonus (the flow's own Fly cap follows it). */
	double ClockSeconds = 0.0;
};

/** The assist mode a run of this mission uses: Off when bTerrainAssist is false, the aircraft's default for Auto, else the mission's. */
inline EGTAssistMode GTResolveAssistMode(const FGTMissionSpec& Mission, const FGTAircraftSpec& Spec)
{
	if (!Mission.bTerrainAssist || !Spec.Assist.bEnabled) { return EGTAssistMode::Off; }
	if (Mission.AssistMode != EGTAssistMode::Auto) { return Mission.AssistMode; }
	return Spec.Assist.DefaultMode == EGTAssistMode::Auto ? EGTAssistMode::Hug : Spec.Assist.DefaultMode;
}
