#pragma once

#include <vector>

#include "Flight/GTFlightRun.h"

struct FGTRoutePilotConfig
{
	/** Seconds ahead along the route the pilot aims, with a floor in metres. */
	double LookaheadSeconds = 3.0;
	double LookaheadMinM = 40.0;
	/** Fixed wing: the heading error is closed over about this many seconds. */
	double TurnTauSeconds = 1.5;
	/** Fraction of the aircraft's cruise speed (wing) or maximum speed (multirotor) to hold. */
	double SpeedFraction = 1.0;
	/** Optional horizontal pace cap (m/s) for a scripted multirotor, before slowing for turns. */
	double MultirotorPaceCapMps = 0.0;
	/** Seeded wander (a deterministic function of sim time, never of frame time): lateral offset amplitude in metres and
	 *  speed variation as a fraction. Zero for both gives the plain scripted line. */
	uint32_t Seed = 0;
	double LateralWanderM = 0.0;
	double SpeedWanderFraction = 0.0;
	/** Preferred above-ground height nudged by the climb stick while it differs from this; 0 leaves the assist default. With the ground guard
	 *  or no assist (EGTAssistMode Guard or Off) the pilot flies this height itself with the climb stick (0: holds its height). */
	double PreferredAglM = 0.0;
	/** Fly through the mission's gates (FGTFlightRun::GetGates): aim at the next open gate's centre when it is close ahead along the route, at
	 *  its height. Off by default (ghosts and the older tests fly the plain route). */
	bool bFlyGates = false;
	/** Seconds ahead (at the current speed) at which the pilot starts lining up for a gate. */
	double GateLeadSeconds = 4.0;
	/** Pilot models only (0 for the autopilot): each gate is aimed at a point off its centre by up to this many metres (a seeded, fixed error per
	 *  gate, across and up or down), the way a person judges a gate by eye. */
	double GateAimErrorM = 0.0;
	/** Guard or Off: seconds of travel ahead over which the pilot looks for the highest ground to hold its height above. */
	double HeightLookaheadSeconds = 2.0;
	/** Optional: the radar floor, for a pilot that knows the ceiling (the "perfect" autopilot). Its wanted height is then kept CeilingMarginM
	 *  under the lowest ceiling over the next CeilingLookaheadSeconds, never lower than the assist minimum plus a metre. Null: ignores it. */
	const IGTFloorQuery* Ceiling = nullptr;
	double CeilingMarginM = 6.0;
	double CeilingLookaheadSeconds = 5.0;
	/** Fixed wing above cruise (SpeedFraction > 1, the fast QA flow pilot): when the route turns more than SharpTurnDegrees within
	 *  SharpTurnLookSeconds ahead, hold cruise instead. 2026-11-28: at 1.5 x cruise the flow autopilot overshot HALCYON's Lauterbrunnen
	 *  hairpin (gate 3 -> 4, 131 deg) into the valley wall; at cruise it makes it. */
	double SharpTurnDegrees = 60.0;
	double SharpTurnLookSeconds = 6.0;
};

/**
 * Scripted pilot that follows a route polyline with plain stick input (turn stick, throttle stick, climb stick), so it
 * flies inside the aircraft's envelope exactly like a person would. It is the "scripted input following the terrain" of the
 * forgiving-success test and the driver of the deterministic ghost. All its decisions are functions of the run state and
 * the sim clock.
 */
class FGTRoutePilot final : public IGTInputSource
{
public:
	FGTRoutePilot(const std::vector<FGTRoutePoint>& InRoute, const FGTRoutePilotConfig& InConfig);
	FGTPilotInput GetInput(const FGTFlightRun& Run) override;
	/** Arc length along the route of the projection of the aircraft, metres. */
	double GetProgressM() const { return ProgressM; }
	/** The gate this pilot is lining up for, or -1. */
	int GetTargetGate() const { return TargetGate; }

private:
	/** Arc length of the route point nearest to (East, North), searched over the whole route (gates are located once). */
	double ArcOf(double East, double North) const;
	void Locate(double East, double North);
	void PointAt(double ArcM, double& OutEast, double& OutNorth, double& OutNormEast, double& OutNormNorth) const;
	double Wander(double TimeSeconds, int Channel) const;

	std::vector<FGTRoutePoint> Route;
	std::vector<double> Cumulative;
	FGTRoutePilotConfig Config;
	size_t Segment = 0;
	double ProgressM = 0.0;
	double Phases[4] = {};
	double Freqs[4] = {};
	double Amps[4] = {};
	std::vector<double> GateArcs;
	int TargetGate = -1;
};
