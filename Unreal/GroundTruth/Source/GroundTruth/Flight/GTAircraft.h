#pragma once

#include "Flight/GTFlightModel.h"

/**
 * Aircraft as data. LANTERN, PETREL and HALCYON are the booth set; MOTH is the spare. Everything about every aircraft is
 * fictional and illustrative: none models or is calibrated to a real aircraft, and none carries a payload.
 * Constants come from the old FOBApp_DroneFlightModel.cpp (read only), with the HALCYON retune applied (docs/GroundTruth/
 * AIRCRAFT_CHOICE.md, "HALCYON retune") and the tuning notes in docs/GroundTruth/FLIGHT.md.
 */
// TERRAIN RUN ARCADE (2026-12-07): WREN is the Cesium camera quad (a small, easy multirotor), added after Moth so the older ids keep their values.
// ANTIPODE is the supersonic high-altitude jet behind the ARCADE session unlock (Arcade/GTArcadeUnlocks.h), added after Wren for the same reason.
enum class EGTAircraftId : uint8_t { Lantern, Petrel, Halcyon, Moth, Wren, Nightjar, Count };

/**
 * How the height assist works (2026-11-09, FLIGHT.md "Assist modes"). The setting is gt.Flight.Assist (or -GTAssist=) and the mission spec.
 *   Auto   the aircraft's own default (FGTAssistProfile::DefaultMode): PETREL Off since 2026-11-10 (the guard fought the hidden band; a terrain warning and
 *          crashes replace it); LANTERN and HALCYON Off since 2026-11-28 (Jake: terrain masking paused, "remove any assists").
 *   Guard  a GROUND GUARD: the pilot flies the height (the climb stick moves an altitude hold); the assist acts only when the aircraft is under
 *          the assist minimum height above ground, or would be inside the look-ahead at the climb it can still fly, then hands back. It only ever
 *          adds climb, within the aircraft's climb limit: no hover, no reverse, no instant yaw, no unrestricted climb.
 *   Hug    the full terrain hug: the assist holds a preferred height above ground and the climb stick moves that preferred height.
 *   Off    no height assist (ground contacts still bounce, never teleport).
 */
enum class EGTAssistMode : uint8_t { Auto, Guard, Hug, Off };
const char* GTAssistModeName(EGTAssistMode Mode);
/** Case-insensitive: "auto", "guard", "hug", "off" (also "0" = Off, "1" = Auto). False when unknown. */
bool GTAssistModeFromString(const char* Text, EGTAssistMode& OutMode);

/** Terrain-hug assist profile. Each aircraft has its own and none may break the aircraft's envelope: the assist only ever
 *  moves the altitude target, within the aircraft's climb limit, and never touches throttle, heading or hover state. */
struct FGTAssistProfile
{
	bool bEnabled = true;
	/** What EGTAssistMode::Auto means for this aircraft. */
	EGTAssistMode DefaultMode = EGTAssistMode::Hug;
	/** Ground guard: altitude error to vertical speed gain (1/s), and the margin above the guard height it climbs toward (it hands back half way). */
	double GuardGain = 1.2;
	double GuardReleaseMarginM = 2.0;
	/** Ground guard: a descent counts as this many seconds of its sink rate lower, so the guard starts early enough to stop it at the minimum. */
	double GuardBrakeSeconds = 0.6;
	/** Above-ground band (m). The assist never plans below MinAglM; the player's up/down input moves PreferredAglM within it. */
	double MinAglM = 20.0;
	double PreferredAglM = 40.0;
	double MaxAglM = 120.0;
	/** How far ahead along the track the terrain is sampled, seconds (with a floor in metres). */
	double LookaheadSeconds = 5.0;
	double LookaheadMinM = 60.0;
	/** Fraction of the climb limit the assist plans with (leaves headroom so it never has to saturate). */
	double ClimbPlanFraction = 0.6;
	/** Altitude error to vertical speed gain, 1/s. */
	double VerticalGain = 0.5;
	/** Extra terrain probes to each side of the track, metres (valley walls, ridge shoulders). */
	double ProbeHalfWidthM = 30.0;
	/** How fast full up/down input moves the preferred above-ground height, m/s. */
	double PreferredAglRateMps = 8.0;
};

struct FGTAircraftSpec
{
	EGTAircraftId Id = EGTAircraftId::Petrel;
	const char* Name = "";
	const char* ClassText = "";
	const char* Description = "";
	FGTFlightModel::EAirframe Kind = FGTFlightModel::EAirframe::FixedWing;
	FGTFlightModel::FAirframeParams Params;
	/** Multirotor: maximum horizontal speed (MinSpeed and Cruise are zero). Fixed wing: setpoint range and cruise. */
	double MinSpeedMps = 0.0;
	double CruiseSpeedMps = 0.0;
	double MaxSpeedMps = 0.0;
	/** Fixed wing, the player's trigger range (2026-11-10, FLIGHT.md "Speed range"): no trigger flies CruiseSpeedMps; the right trigger held fully
	 *  flies BoostSpeedMps, the left trigger held fully SlowSpeedMps; release returns to cruise. Both lie inside [MinSpeedMps, MaxSpeedMps], and the
	 *  slow end stays well above the stall (a fixed wing never hovers). For a multirotor, BoostSpeedMps is the boosted horizontal speed. */
	double SlowSpeedMps = 0.0;
	double BoostSpeedMps = 0.0;
	/** Boost energy (Flight/GTBoost.h): seconds of full boost from a full bar, and seconds to refill it from empty. When the bar empties
	 *  the boost locks until it is full again. BoostSeconds 0 = unlimited (the old behaviour). */
	double BoostSeconds = 0.0;
	double BoostRefillSeconds = 0.0;
	/** [Gemini GEM-FLIGHT] Fixed-wing boost peak thrust multiplier (1.25 PETREL, 1.35 HALCYON), speedbrake parasitic drag scale (2.2), and bounded rudder yaw rate (rad/s; 0 for multirotors). */
	double BoostThrustScale = 1.0;
	/** Jets with a Mach cap (ANTIPODE, 2026-12-07; 0 = none): the flight run holds the speed under TopMach x the speed of sound at the aircraft's altitude (Arcade/GTArcadeMach.h). */
	double TopMach = 0.0;
	double AirbrakeDragScale = 0.0;
	double MaxRudderYawRateRps = 0.0;
	double MaxClimbMps = 0.0;
	/** 2026-11-29 (Jake: "petrel feels like i cant pitch down enough"): PETREL's stick now commands up to MaxClimbMps (32), far more than the 6 m/s it flew on. The scripted route
	 *  pilot's saturation, the terrain assists and the ceiling-close score term were all tuned on the old figure and keep it through this field. 0 = MaxClimbMps. */
	double LegacyClimbMps = 0.0;
	double AssistClimbMps() const { return LegacyClimbMps > 0.0 ? LegacyClimbMps : MaxClimbMps; }
	/** 2026-12-02 (Jake, HALCYON: "limited in how much you can pitch it up and down"). A FIXED vertical rate is a flight-path angle that shrinks as the speed grows: 80 m/s
	 *  was 29 degrees at HALCYON's 165 m/s cruise and 19 degrees at 240 m/s boost. When StickPathSine is above 0, full pitch stick asks for that sine of the flight path
	 *  (0.94 = about 70 degrees) at ANY speed, i.e. StickPathSine x airspeed m/s, never less than MaxClimbMps and never more than the model's MaxClimbRate. 0 = off (the old
	 *  fixed rate: LANTERN, PETREL). The scripted route pilot uses the same figure, so its stick still means the same vertical rate. */
	double StickPathSine = 0.0;
	double StickVerticalLimitMps(double SpeedMps) const
	{
		if (!(StickPathSine > 0.0) || Kind != FGTFlightModel::EAirframe::FixedWing) { return MaxClimbMps; }
		const double Wanted = StickPathSine * (SpeedMps > MinSpeedMps ? SpeedMps : MinSpeedMps);
		const double Cap = Params.MaxClimbRate > MaxClimbMps ? Params.MaxClimbRate : MaxClimbMps;
		const double Limit = Wanted > MaxClimbMps ? Wanted : MaxClimbMps;
		return Limit < Cap ? Limit : Cap;
	}
	/** Command turn rate at full lateral stick (wing) or yaw rate (multirotor), degrees per second. */
	double TurnRateDegPerSec = 90.0;
	/** Fixed wing: seconds for the stick to roll the commanded bank from level to full (the airframe's own roll response adds
	 *  to this). The stick commands bank, not a heading rate, so a full turn is available as fast as the airframe can roll. */
	double StickRollInSeconds = 0.5;
	/** Fixed wing: scale the commanded vertical rate by the cosine of the bank (floored at 0.25) so a hard-banked aircraft is not
	 *  told to change its flight path vertically faster than its lift can bend it; otherwise the nose points away from the
	 *  velocity and the aircraft slips (about 30 deg of sideslip when diving at 80 deg bank). A real jet rolls level to pull. */
	bool bScaleVerticalByBank = false;
	/** Fixed wing, unassisted: the most the commanded vertical rate may change per second (m/s^2). Bounds the pull when the climb
	 *  stick is snapped or released, and the altitude hold brakes to a stop instead of overshooting. 0 keeps the old response
	 *  (first-order lag only, which demanded the full load-factor limit on every stick step). */
	double MaxVerticalAccelMps2 = 0.0;
	/** 2026-11-29: also bound that change by the lift the wing has left at the current speed (about 0.7 x (speed / stall speed)^2 - 1 g, never below 3 m/s^2): a wing can only bend the
	 *  flight path as fast as its lift allows, and below cruise speed the full MaxVerticalAccelMps2 swung the nose up faster than the path followed (angle of attack 44 deg, a stall). */
	bool bLiftLimitedVerticalAccel = false;
	/** Contact radius: below this height above ground counts as a ground strike. */
	double ContactClearanceM = 1.0;
	/** The crash hull (2026-11-10, FLIGHT.md "Crashes"): a small sphere around the aircraft. With FGTMissionSpec::bCrashOnImpact the run ends in a CRASH only
	 *  when this sphere intersects the ground raster or a corridor wall; zero uses ContactClearanceM. Small on purpose, so a near miss is a near miss. */
	double HullRadiusM = 0.0;
	/** Crash only when the speed at impact is at least this (m/s). Zero for a fixed wing (it never hovers: any impact is a crash); a multirotor that
	 *  touches the ground gently still settles instead (the old behaviour). */
	double CrashMinSpeedMps = 0.0;
	/** Seconds before a predicted impact (along the velocity vector) at which the terrain-proximity warning starts (FGTFlightRun::GetImpactWarning). */
	double ImpactWarnSeconds = 1.5;
	double GetHullRadiusM() const { return HullRadiusM > 0.0 ? HullRadiusM : ContactClearanceM; }
	double StartAglM = 2.0;
	FGTAssistProfile Assist;

	bool IsFixedWing() const { return Kind == FGTFlightModel::EAirframe::FixedWing; }
	bool HasMultirotorBoost() const { return !IsFixedWing() && BoostSpeedMps > MaxSpeedMps; }
	/** [Gemini GEM-FLIGHT] Returns Params synced with the top-level fixed-wing cruise, boost thrust, airbrake drag and rudder yaw fields. */
	FGTFlightModel::FAirframeParams EffectiveParams() const
	{
		FGTFlightModel::FAirframeParams Out = Params;
		if (IsFixedWing())
		{
			if (CruiseSpeedMps > 0.0) { Out.CruiseSpeedMps = CruiseSpeedMps; }
			Out.BoostThrustScale = BoostThrustScale;
			Out.AirbrakeDragScale = AirbrakeDragScale;
			Out.MaxRudderYawRateRps = MaxRudderYawRateRps;
		}
		return Out;
	}
	/** The speed a fixed wing's throttle value (-1 full slow .. 0 cruise .. +1 full boost) asks for; the cruise speed when the range is not set. */
	double ThrottleTargetSpeedMps(double Throttle) const
	{
		const double T = Throttle < -1.0 ? -1.0 : (Throttle > 1.0 ? 1.0 : Throttle);
		const double Boost = BoostSpeedMps > 0.0 ? BoostSpeedMps : CruiseSpeedMps;
		const double Slow = SlowSpeedMps > 0.0 ? SlowSpeedMps : CruiseSpeedMps;
		return T >= 0.0 ? CruiseSpeedMps + T * (Boost - CruiseSpeedMps) : CruiseSpeedMps + T * (CruiseSpeedMps - Slow);
	}
	/** 0..1 across the player's speed range (fixed wing: SlowSpeedMps .. BoostSpeedMps, cruise is about 0.5; multirotor: 0 .. MaxSpeedMps). For the
	 *  camera's speed response and the engine sound (pitch and volume): one clean value. */
	double SpeedFraction(double SpeedMps) const
	{
		double Lo = 0.0, Hi = MaxSpeedMps;
		if (IsFixedWing())
		{
			Lo = SlowSpeedMps > 0.0 ? SlowSpeedMps : MinSpeedMps;
			Hi = BoostSpeedMps > 0.0 ? BoostSpeedMps : MaxSpeedMps;
		}
		if (!(Hi > Lo)) { return 0.0; }
		const double F = (SpeedMps - Lo) / (Hi - Lo);
		return F < 0.0 ? 0.0 : (F > 1.0 ? 1.0 : F);
	}
	/** Level-turn radius at cruise from the lesser of the command rate and the bank limit, metres (the old lobby estimate;
	 *  not a performance claim). Zero for multirotors. */
	double EstimatedTurnRadiusM() const;
	/** Estimated sustained level-turn rate at cruise, degrees per second. */
	double EstimatedTurnRateDegPerSec() const;
};

const FGTAircraftSpec& GTGetAircraftSpec(EGTAircraftId Id);
/** HALCYON as it was before the retune (Jake: sluggish). Kept only so tests can show the before and after numbers. */
FGTAircraftSpec GTMakeHalcyonLegacySpec();
/** PROPOSAL, not the default: LANTERN with a livelier velocity loop (0.9 g lateral limit instead of 0.7 g, stiffer attitude loop).
 *  About 20 percent faster to speed and to stop; see FLIGHT.md. Switch by data once playtest 1 says the base feels slow. */
FGTAircraftSpec GTMakeLanternResponsiveSpec();
const char* GTAircraftName(EGTAircraftId Id);
/** Case-insensitive; false when unknown. */
bool GTAircraftFromString(const char* Text, EGTAircraftId& OutId);
