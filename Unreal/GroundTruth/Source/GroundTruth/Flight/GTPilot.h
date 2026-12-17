#pragma once

#include <limits>

#include "Flight/GTAircraft.h"

/** One tick of pilot input, every axis -1..1. Fixed wing: Forward sets the airspeed setpoint (never below the aircraft's
 *  minimum), Right and Yaw bank to turn, Climb moves the preferred height above ground. Multirotor: Forward and Right
 *  are forward and strafe, Yaw turns the nose, Climb is the climb rate (hover when everything is zero). */
struct FGTPilotInput
{
	double Forward = 0.0;
	double Right = 0.0;
	double Yaw = 0.0;
	double Climb = 0.0;
	/** Camera look (2026-11-29, Jake: "left thumbstick should rotate camera"): the left stick, -1..1, set only by the player's input mapper. The flight core never reads it; the pawn
	 *  passes it to the chase camera, which swings round the aircraft and springs back when it is released. */
	double LookX = 0.0;
	double LookY = 0.0;
	/** Fixed wing only (2026-11-10, the player's gamepad and keyboard path): Forward is an ABSOLUTE throttle, -1 full slow, 0 cruise, +1 full boost
	 *  (FGTAircraftSpec::ThrottleTargetSpeedMps), so a released trigger returns to cruise. False (the default, the scripted pilots and the older
	 *  tests): Forward nudges the airspeed setpoint up or down and it stays where it was left. */
	bool bAbsoluteThrottle = false;
	bool bMultirotorBoost = false;
};

/** Local frame and measurements at the aircraft (ENU, Z up, absolute heights). */
struct FGTFlightFrame
{
	FGTVec3 Up = FGTVec3::Up();
	FGTVec3 North = FGTVec3::North();
	FGTVec3 East = FGTVec3::East();
	FGTVec3 VelocityMps;
	double AltitudeM = 0.0;
	bool bGroundKnown = false;
	double GroundAltitudeM = 0.0;
};

/**
 * Converts stick input into the FGTFlightModel command: a velocity command for the multirotor, a flight-path command
 * (speed setpoint, heading target, vertical rate) for the wing. Port of the old FPilot (Update and UpdateRacer), trimmed.
 * Heading is radians clockwise from north.
 */
class FGTPilot
{
public:
	void Reset(const FGTAircraftSpec& InSpec, double HeadingRadians, double AltitudeM, double SpeedMps);

	/**
	 * Returns the world-space velocity command (m/s) and writes the multirotor nose direction to OutHeadingHint.
	 * AssistVerticalMps, when finite, is the vertical rate the terrain-hug assist wants (already within the climb limit);
	 * when it is NaN the pilot flies its own altitude hold (wing) or the climb stick (multirotor).
	 * GuardVerticalMps, when finite, is the ground guard's minimum vertical rate (EGTAssistMode::Guard, only while it acts): the pilot's own
	 * vertical demand is raised to at least it, and the wing's altitude hold is moved up with the aircraft so it does not pull back down after.
	 */
	FGTVec3 Update(double DeltaSeconds, const FGTPilotInput& Input, const FGTFlightFrame& Frame, double AssistVerticalMps,
		FGTVec3& OutHeadingHint, double GuardVerticalMps = std::numeric_limits<double>::quiet_NaN());

	/** Fixed wing: the heading lead (radians between the track and the heading target) that full stick commands at this speed:
	 *  the bank for the aircraft's command turn rate, capped at its bank limit, divided by the model's bank-per-heading-error. */
	double FullStickLeadRadians(double SpeedMps) const;
	/** Fixed wing: stick deflection (-1..1) that commands the given bank angle (radians, signed, positive = turn right). */
	double StickForBank(double BankRadians, double SpeedMps) const;

	static FGTVec3 HeadingDirection(const FGTFlightFrame& Frame, double HeadingRadians);
	static double HeadingOf(const FGTFlightFrame& Frame, const FGTVec3& Direction, double Fallback);

	double HeadingRadians = 0.0;
	double AltitudeTargetM = 0.0;
	double SpeedSetpointMps = 0.0;
	/** ARCADE terrain skim (Arcade/GTArcadeSkim.h): the top-speed gain, 1 .. 1.08. Scales the fixed wing's speed target above cruise and its setpoint limit, and the multirotor's top speed. */
	double SpeedScale = 1.0;
	/** Fixed wing: the smoothed vertical rate the climb stick commands (m/s), and its time constant. */
	double VerticalCommandMps = 0.0;
	// [Gemini GEM-FLIGHT] Faster fixed-wing pitch response time constant (0.45 -> 0.25 s) for Ace Combat responsiveness.
	static constexpr double ClimbResponseSeconds = 0.25;
	// [Gemini GEM-R2] Separate altitude-hold derivative lead (0.55 s) from stick smoothing (0.25 s) so releasing stick Y settles monotonically with zero porpoising.
	static constexpr double HoldLeadSeconds = 0.55;
	/** [Gemini GEM-FLIGHT] Bounded aerodynamic rudder yaw demand in [-1, 1] from the last fixed-wing update (0 for multirotors). */
	double GetRudderYaw() const { return RudderYaw; }
	/** [Gemini GEM-32] Current yaw heading (radians clockwise from North). */
	double GetHeadingRadians() const { return HeadingRadians; }
	FGTFlightDemand MakeDemand(const FGTVec3& CommandVelocityMps) const
	{
		FGTFlightDemand Out;
		Out.VelocityMps = CommandVelocityMps;
		Out.RudderYaw = RudderYaw;
		Out.PullStick = PullStick;
		return Out;
	}

private:
	const FGTAircraftSpec* Spec = nullptr;
	double RudderYaw = 0.0;
	/** The player's pull this tick (0..1), passed to the model with the demand (FAirframeParams::PullExtraLoadFactor). */
	double PullStick = 0.0;
	/** [Gemini GEM-FLIGHT] Multirotor neutral-climb altitude-hold latch (eliminates turning sink when |Input.Climb| < 0.02). */
	double AltHoldM = 0.0;
	bool bAltHoldLatched = false;
};
