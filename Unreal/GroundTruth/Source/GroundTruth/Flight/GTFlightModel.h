#pragma once

#include "Flight/GTMath.h"

/**
 * Newton/Euler flight model for fictional booth aircraft. Illustrative handling, not calibrated flight dynamics, and
 * none of it models or represents a real aircraft.
 *
 * Port of the old FFOBDroneFlight (Unreal/DroneProtectFOB, read only) to plain C++: metres instead of centimetres, GT
 * math types instead of FVector/FQuat, and no internal accumulator, because the run core (GTFlightRun) owns the 120 Hz
 * fixed step and calls Step() once per tick. That is what makes a run replayable at any frame rate. The wing branch is
 * the old tested one; the multirotor branch is the old Newton branch that the old racer never used (it integrated
 * velocity kinematically at frame dt), and is now the multirotor flight path.
 */
/** [Gemini GEM-FLIGHT] Structured flight demand passed from pilot/run to FGTFlightModel::Step. */
struct FGTFlightDemand
{
	FGTVec3 VelocityMps;
	/** Fixed wing: bounded aerodynamic rudder yaw demand in [-1, 1] (+1 = yaw right). */
	double RudderYaw = 0.0;
	/** Fixed wing, the player's pull (0..1, the climb stick pulled back): extra load factor for the wing while it is banked, see FAirframeParams::PullExtraLoadFactor. */
	double PullStick = 0.0;
	double MultirotorBoost = 0.0;
};

struct FGTFlightModel
{
	enum class EAirframe : uint8_t { Multirotor, FixedWing };

	/** Illustrative mass, inertia and controller limits. */
	struct FAirframeParams
	{
		double MassKg = 4.0;
		FGTVec3 InertiaKgM2 = FGTVec3(0.18, 0.18, 0.30);
		/** Peak thrust as a multiple of weight (multirotor lift, fixed-wing propulsion). */
		double MaxThrustToWeight = 2.4;
		double ThrustLagSeconds = 0.12;
		/** Parasitic drag area (Cd*A) and fixed-wing reference wing area, square metres. */
		double DragAreaM2 = 0.012;
		double WingAreaM2 = 0.65;
		/** Multirotor velocity-loop gain and acceleration limits (m/s^2). */
		double VelocityResponse = 1.5;
		double MaxLateralAccel = GT::Gravity * 0.85;
		double MultirotorBoostAccelScale = 1.0;
		double MaxClimbAccel = 5.0;
		double MaxDescentAccel = 3.0;
		/** Fixed-wing coordinated-turn bank limit (rad), heading-to-bank gain and climb-rate limit (m/s). */
		double MaxBankRadians = 0.6;
		double BankPerHeadingError = 1.2;
		double MaxClimbRate = 5.0;
		/** Fixed-wing assisted attitude rate limit, rad/s. */
		double MaxAngularRate = 1.5;
		/** Attitude loop (rad/s^2 per rad, per rad/s) and actuator torque limit (N*m). */
		double AttitudeStiffness = 25.0;
		double AttitudeDamping = 10.0;
		double MaxTorqueNm = 2.0;
		/** Fixed wing: the attitude loop also follows the rotation rate of its target, so a steady banked turn keeps its
		 *  trim angle of attack instead of lagging behind it and losing lift. */
		bool bFollowTargetRate = false;
		/** Fixed wing, additions over the old model (all off or at the old value by default, so PETREL is the old behaviour):
		 *  largest flight-path angle the climb command may ask for (the old model hard-coded 0.35 rad, about 20 deg, which caps
		 *  the climb rate at about 0.34 x airspeed whatever MaxClimbRate says); a hard cap on load factor (G) applied to the
		 *  lift the wing produces (0 = none); and a bank limit that shrinks at low speed to what the wing can lift, so a slow
		 *  aircraft cannot be commanded into a bank it cannot hold (it would sink and slip instead). */
		double MaxFlightPathRadians = 0.35;
		/** 2026-11-29: how far the nose may lead the ACTUAL flight path (rad) while it follows a commanded path. 0 = no limit (the old behaviour: the nose goes to the commanded path at
		 *  once and the velocity follows as lift allows, so a big pitch command swings the nose far ahead of the path: a stall in level flight, a sideslip in a bank). About the angle of
		 *  attack the wing can use (0.2 rad = 11 deg) makes the nose follow the path the way a real aircraft's does. */
		double MaxPathLeadRadians = 0.0;
		/** 2026-12-02: the same limit for a nose BELOW the path (a push-over), when it should differ; 0 = the same as MaxPathLeadRadians. A pull is the stall risk (the wing's positive angle of
		 *  attack); in a hard bank the lift vector is sideways and a push-over can only be made by the nose, so HALCYON lets it lead further down. */
		double MaxPathLeadDownRadians = 0.0;
		double MaxLoadFactor = 0.0;
		/** 2026-12-02 (Jake: "go left/right and pull back on the thumbstick for deeper left/right turns"). Fixed wing, 0 = off (PETREL, LANTERN unchanged). Bank rolls the
		 *  lift vector sideways, and pulling the stick back is more lift along it: a banked pull turns tighter (and climbs by the vertical part of the lift, as a real
		 *  wing does). A full pull in a full bank asks for PullExtraLoadFactor more G than the bank itself needs; the share is sin(bank), so a pull with the wings level is
		 *  still only the climb command. PullMaxLoadFactor (0 = MaxLoadFactor) lifts the load cap by the same share. The wing's own lift curve still limits what it can
		 *  deliver (about 9.8 G at HALCYON's cruise, rising with the square of the speed), and the extra induced drag bleeds speed in a sustained pulled turn. */
		double PullExtraLoadFactor = 0.0;
		double PullMaxLoadFactor = 0.0;
		bool bLiftLimitedBank = false;
		/** [Gemini GEM-FLIGHT] Fixed-wing cruise reference speed (m/s), boost peak-thrust scale, speedbrake drag multiplier, and bounded rudder yaw cap (rad/s). */
		double CruiseSpeedMps = 0.0;
		double BoostThrustScale = 1.0;
		double AirbrakeDragScale = 0.0;
		/** 2026-12-07 (Jake, HALCYON: "i can point the nose down/up further, but the movement/physics of the jet doesnt seem to match"). 0 = off, the old behaviour (PETREL): the speed brake
		 *  feathers in whenever the forward speed runs more than 3 m/s over the commanded speed, from whatever cause. Once the nose could go to -70 degrees (2026-12-02) that meant a dive never
		 *  gained speed: gravity pulled 0.94 of the weight along the path and the brake (2.2 x the parasitic drag) ate all of it, so the jet sat at 168 m/s in a 70 degree dive while the nose
		 *  and the sink rate said otherwise. Above 0 (m/s, HALCYON's MaxSpeedMps): in a dive the speed the brake works against rises from the commanded speed by the sine of the dive angle
		 *  times (this - the commanded speed), so a dive gains speed in proportion to how steep it is and a vertical dive is held at this top speed. Level flight and climbs keep the old
		 *  hold (a boost that ends is still pulled back to cruise within seconds), and a throttle held below cruise (LT) brakes to the commanded speed in a dive too, as before; the two blend
		 *  over the 8 percent of cruise speed under cruise. */
		double OverspeedBrakeMps = 0.0;
		double MaxRudderYawRateRps = 0.0;
		/** 2026-12-07 (ANTIPODE, Mach 10.1): above HyperSpeedMps (m/s, 0 = off) the air is treated as thin: drag fades by 1 / (1 + ((speed - HyperSpeedMps) / HyperFadeMps)^2), and a boost
		 *  that is above this speed has its peak thrust scaled by HyperThrustScale, so a held afterburner keeps accelerating for tens of seconds. Nothing changes at or below HyperSpeedMps. */
		double HyperSpeedMps = 0.0;
		double HyperFadeMps = 900.0;
		double HyperThrustScale = 1.0;
	};

	static constexpr double StepSeconds = 1.0 / 120.0;

	void Initialize(const FGTVec3& PositionM, const FGTVec3& VelocityMps, const FGTVec3& Up, EAirframe Airframe,
		const FAirframeParams& Params);
	/** One fixed 1/120 s step. Returns false if the state went non-finite (the caller must surface that). */
	bool Step(const FGTVec3& CommandVelocityMps, const FGTVec3& Up, bool bPowered = true, double RudderYaw = 0.0, double PullStick = 0.0,
		double MultirotorBoost = 0.0);
	bool Step(const FGTFlightDemand& Demand, const FGTVec3& Up, bool bPowered = true)
	{
		return Step(Demand.VelocityMps, Up, bPowered, Demand.RudderYaw, Demand.PullStick, Demand.MultirotorBoost);
	}
	/** Teleports to PositionM with the current attitude and no velocity (used by recovery logic). */
	void StopAt(const FGTVec3& PositionM);

	EAirframe GetAirframe() const { return Type; }
	const FAirframeParams& GetParams() const { return Params; }
	/** Illustrative level-flight stall speed; multirotors return zero. */
	double GetStallSpeedMps() const;
	/** Load factor (G) from the last step's lift, for fixed wings: the lift the wing produced over weight. */
	double GetLoadFactor() const { return LastLoadFactor; }
	double GetLastAngleOfAttack() const { return LastAngleOfAttack; }
	double GetLastControlAuthority() const { return LastControlAuthority; }
	double GetLastStall() const { return LastStall; }

	FGTVec3 PositionM;
	FGTVec3 VelocityMps;
	FGTVec3 AngularVelocity;
	FGTQuat Attitude = FGTQuat::Identity();
	double ThrustNewtons = 0.0;
	double SimulatedSeconds = 0.0;
	/** Optional multirotor nose direction (projected onto the local horizon). Zero = face the command. */
	FGTVec3 HeadingHint;

	FGTVec3 PreviousPositionM;
	FGTQuat PreviousAttitude = FGTQuat::Identity();

private:
	EAirframe Type = EAirframe::Multirotor;
	FAirframeParams Params;
	FGTQuat LastDesiredAttitude = FGTQuat::Identity();
	bool bHasDesiredAttitude = false;
	double LastLoadFactor = 1.0;
	double LastAngleOfAttack = 0.0;
	double LastControlAuthority = 1.0;
	double LastStall = 0.0;
};
