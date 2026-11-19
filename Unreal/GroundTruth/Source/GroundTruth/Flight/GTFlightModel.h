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
		double MaxLoadFactor = 0.0;
		bool bLiftLimitedBank = false;
	};

	static constexpr double StepSeconds = 1.0 / 120.0;

	void Initialize(const FGTVec3& PositionM, const FGTVec3& VelocityMps, const FGTVec3& Up, EAirframe Airframe,
		const FAirframeParams& Params);
	/** One fixed 1/120 s step. Returns false if the state went non-finite (the caller must surface that). */
	bool Step(const FGTVec3& CommandVelocityMps, const FGTVec3& Up, bool bPowered = true);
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
