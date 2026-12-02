#pragma once

#include "Flight/GTAircraft.h"
#include "Flight/GTQueries.h"

struct FGTAssistOutput
{
	bool bGroundKnown = false;
	/** Terrain height under the aircraft and height above it, metres. */
	double GroundM = 0.0;
	double AglM = 0.0;
	/** The altitude the assist is steering toward (absolute), and the vertical rate it commands (m/s, within the climb limit). */
	double TargetAltitudeM = 0.0;
	double VerticalMps = 0.0;
	/** The unclamped vertical demand hit the limit this tick: the assist could not do what the terrain asked. */
	bool bSaturated = false;
	/** The look-ahead plan, not the preferred height, set the target (terrain ahead is forcing a climb). */
	bool bClearanceBinding = false;
	double PreferredAglM = 0.0;
	/** Ground guard (EGTAssistMode::Guard): the guard is acting this tick; VerticalMps is then the climb it asks for (the run takes the larger of it
	 *  and the pilot's own demand). GuardAglM is the height it protects (the assist minimum). */
	bool bGuardActive = false;
	double GuardTargetAltitudeM = 0.0;
};

/**
 * Height assist, two modes (EGTAssistMode). HUG: the terrain-hug assist below. GUARD: a ground guard that leaves the height to the pilot and acts
 * only when the aircraft is under the assist minimum height above ground, or would pass under it inside the look-ahead at the climb it can
 * still fly (0.9 of the climb limit); it then asks for a climb back to the minimum plus a small margin and hands back. The guard never asks
 * for a descent, never touches throttle or heading, and its climb is within the climb limit, so no aircraft envelope can be broken.
 *
 * Terrain-hug assist: holds a height band above ground by moving the altitude target. It looks along the track and to each
 * side, plans a climb the aircraft can actually fly (a fraction of its climb limit) and returns a vertical rate. It never
 * touches throttle, heading or hover state, so it cannot break an envelope: a fixed wing is still unable to hover, strafe,
 * reverse, yaw instantly, climb beyond its limit or drop below minimum airspeed; a multirotor assist may hover.
 * Terrain beyond what the aircraft can climb to cannot be cleared by any plan, and shows up as bSaturated.
 */
class FGTTerrainAssist
{
public:
	/** Mode is Hug or Guard (Off: the run never calls Update). */
	void Reset(const FGTAircraftSpec& InSpec, double StartAglM, EGTAssistMode InMode = EGTAssistMode::Hug);
	EGTAssistMode GetMode() const { return Mode; }
	FGTAssistOutput Update(double DeltaSeconds, const FGTVec3& PositionM, const FGTVec3& VelocityMps, double ClimbStick,
		const IGTGroundQuery& Ground);

	double PreferredAglM = 0.0;
	/** Seconds of the run on which the assist was saturated; the tests require zero on the booth routes. */
	double SaturatedSeconds = 0.0;
	int SaturatedTicks = 0;
	/** Ground guard: seconds and separate engagements (a new engagement after it handed back) on this run. */
	double GuardSeconds = 0.0;
	int GuardEngagements = 0;

private:
	const FGTAircraftSpec* Spec = nullptr;
	EGTAssistMode Mode = EGTAssistMode::Hug;
	bool bGuardWasActive = false;
};
