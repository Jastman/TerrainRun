#include "Flight/GTAircraft.h"

#include <cctype>
#include <cstring>
#include <string>

namespace
{
	using EAirframe = FGTFlightModel::EAirframe;
	using FParams = FGTFlightModel::FAirframeParams;

	FGTAircraftSpec MakeMoth()
	{
		FGTAircraftSpec S;
		S.Id = EGTAircraftId::Moth;
		S.Name = "MOTH";
		S.ClassText = "HANDHELD QUAD  /  0.9 KG";
		S.Description = "Palm-launched quad. Agile and twitchy; hovers and strafes.";
		S.Kind = EAirframe::Multirotor;
		FParams& P = S.Params;
		P.MassKg = 0.9;
		P.InertiaKgM2 = FGTVec3(0.004, 0.004, 0.007);
		P.MaxThrustToWeight = 3.2;
		P.ThrustLagSeconds = 0.05;
		P.DragAreaM2 = 0.006;
		P.VelocityResponse = 2.6;
		P.MaxLateralAccel = GT::Gravity * 1.2;
		P.MaxClimbAccel = 8.0;
		P.MaxDescentAccel = 5.0;
		P.AttitudeStiffness = 70.0;
		P.AttitudeDamping = 16.0;
		P.MaxTorqueNm = 0.35;
		S.MaxSpeedMps = 18.0;
		S.MaxClimbMps = 6.0;
		S.TurnRateDegPerSec = 160.0;
		S.ContactClearanceM = 0.18;
		S.CrashMinSpeedMps = 4.0;
		S.StartAglM = 2.0;
		S.Assist = FGTAssistProfile();
		S.Assist.MinAglM = 2.0;
		S.Assist.PreferredAglM = 6.0;
		S.Assist.MaxAglM = 40.0;
		S.Assist.LookaheadSeconds = 1.5;
		S.Assist.LookaheadMinM = 6.0;
		S.Assist.ProbeHalfWidthM = 2.0;
		S.Assist.PreferredAglRateMps = 4.0;
		return S;
	}

	/** TERRAIN RUN ARCADE (2026-12-07, Jake: "a cute small DJI-Spark-like quadcopter with Cesium branding"): the fourth aircraft, the easy one. A 0.3 m, 0.3 kg
	 *  camera quad: quicker on the sticks than LANTERN (5 m/s climb, 120 deg/s yaw, 1 g of tilt) but with a critically damped attitude loop so it never
	 *  twitches like MOTH, a hull half the size of its own airframe and a bump under 6 m/s only bounces. A multirotor: it may hover, strafe and reverse
	 *  (FLIGHT.md); no height assist, like the others. Fictional and illustrative, like every aircraft here. */
	FGTAircraftSpec MakeWren()
	{
		FGTAircraftSpec S;
		S.Id = EGTAircraftId::Wren;
		S.Name = "WREN";
		S.ClassText = "CAMERA QUAD  /  0.3 KG";
		S.Description = "Palm-sized camera quad. Light, quick and forgiving; hovers and strafes.";
		S.Kind = EAirframe::Multirotor;
		FParams& P = S.Params;
		P.MassKg = 0.3;
		P.InertiaKgM2 = FGTVec3(0.0009, 0.0009, 0.0016);
		P.MaxThrustToWeight = 3.0;
		P.ThrustLagSeconds = 0.05;
		P.DragAreaM2 = 0.004;
		P.VelocityResponse = 2.4;
		P.MaxLateralAccel = GT::Gravity * 1.0;
		P.MaxClimbAccel = 7.0;
		P.MaxDescentAccel = 4.5;
		P.AttitudeStiffness = 60.0;
		P.AttitudeDamping = 15.0;
		P.MaxTorqueNm = 0.09;
		S.MaxSpeedMps = 24.0;
		S.BoostSpeedMps = 35.0;
		S.BoostSeconds = 4.0;
		S.BoostRefillSeconds = 5.5;
		P.MultirotorBoostAccelScale = 1.4;
		S.MaxClimbMps = 5.0;
		S.TurnRateDegPerSec = 120.0;
		S.ContactClearanceM = 0.12;     // the model is 6 cm tall: it touches down when its middle is this far above the ground
		S.HullRadiusM = 0.15;           // the crash hull: the airframe is 0.30 m over the propeller tips
		S.CrashMinSpeedMps = 6.0;       // forgiving: a slower bump bounces (LANTERN 5)
		S.StartAglM = 2.0;
		S.Assist = FGTAssistProfile();
		S.Assist.MinAglM = 2.0;
		S.Assist.PreferredAglM = 6.0;
		S.Assist.MaxAglM = 40.0;
		S.Assist.LookaheadSeconds = 1.5;
		S.Assist.LookaheadMinM = 6.0;
		S.Assist.ProbeHalfWidthM = 2.0;
		S.Assist.PreferredAglRateMps = 4.0;
		S.Assist.DefaultMode = EGTAssistMode::Off;
		return S;
	}

	FGTAircraftSpec MakeLantern()
	{
		FGTAircraftSpec S;
		S.Id = EGTAircraftId::Lantern;
		S.Name = "LANTERN";
		S.ClassText = "SURVEY HEXACOPTER  /  6 KG";
		S.Description = "Stable camera hex. Heavier, smoother and forgiving; hovers and strafes.";
		S.Kind = EAirframe::Multirotor;
		FParams& P = S.Params;
		P.MassKg = 6.0;
		P.InertiaKgM2 = FGTVec3(0.25, 0.25, 0.42);
		P.MaxThrustToWeight = 2.2;
		P.ThrustLagSeconds = 0.12;
		P.DragAreaM2 = 0.03;
		// [Gemini GEM-FLIGHT] Adopt responsive LANTERN tune (0.9 G lateral, VelocityResponse 2.0, stiffer attitude loop) for crisp NYC Glass Canyon handling.
		P.VelocityResponse = 2.0;
		P.MaxLateralAccel = GT::Gravity * 0.9;
		P.MaxClimbAccel = 4.5;
		P.MaxDescentAccel = 3.0;
		P.AttitudeStiffness = 35.0;
		P.AttitudeDamping = 12.0;
		P.MaxTorqueNm = 8.0;
		S.MaxSpeedMps = 22.0;
		S.BoostSpeedMps = 32.0;
		S.BoostSeconds = 4.0;
		S.BoostRefillSeconds = 5.5;
		P.MultirotorBoostAccelScale = 1.4;
		S.MaxClimbMps = 4.0;
		S.TurnRateDegPerSec = 80.0;
		S.ContactClearanceM = 0.55;
		S.CrashMinSpeedMps = 5.0;   // a multirotor touching down gently settles; a hit at 5 m/s or more is a crash
		S.StartAglM = 3.0;
		S.Assist = FGTAssistProfile();
		S.Assist.MinAglM = 3.0;
		S.Assist.PreferredAglM = 9.0;
		S.Assist.MaxAglM = 45.0;
		S.Assist.LookaheadSeconds = 2.0;
		S.Assist.LookaheadMinM = 10.0;
		S.Assist.ProbeHalfWidthM = 4.0;
		S.Assist.PreferredAglRateMps = 3.0;
		S.Assist.VerticalGain = 0.9;
		// 2026-11-28 (Jake): terrain masking paused, "remove any assists" (LANTERN too). The climb stick is a direct climb rate; only the
		// multirotor's landing flare (GTPilot.cpp) remains, so a held descent onto the ground sets down instead of striking it.
		S.Assist.DefaultMode = EGTAssistMode::Off;
		return S;
	}

	FGTAircraftSpec MakePetrel()
	{
		FGTAircraftSpec S;
		S.Id = EGTAircraftId::Petrel;
		S.Name = "PETREL";
		S.ClassText = "SURVEY FIXED WING  /  7 KG";
		S.Description = "Pusher-prop survey wing. Bank to turn, manage energy, no hovering.";
		S.Kind = EAirframe::FixedWing;
		FParams& P = S.Params;
		// FAirframeParams::Defaults(FixedWing) of the old model, then the PETREL overrides.
		P.MassKg = 7.0;
		P.InertiaKgM2 = FGTVec3(0.65, 0.85, 1.2);
		P.MaxThrustToWeight = 0.65;
		P.DragAreaM2 = 0.045 * 0.65;
		// [Gemini GEM-R2] Crisp ridge-carver attitude loop & roll authority (stiffer overdamped pitch/roll, higher torque & angular rate cap, 55 deg bank) eliminating sluggish turns & pitch lag.
		P.AttitudeStiffness = 65.0;
		P.AttitudeDamping = 18.0;
		P.MaxTorqueNm = 14.0;
		P.MaxAngularRate = 3.2;
		P.MaxBankRadians = 0.96;         // 55 deg (was 0.85 / 48.7 deg)
		P.BankPerHeadingError = 1.5;
		// 2026-11-29 (Jake: "petrel feels like i cant pitch down enough, need more control of aircraft, really no limits in how much i can pitch up and down, within realistic
		// flight physics"): the stick used to command at most 6 m/s of climb or sink (about 12 degrees of flight path at 28 m/s, and the model clamped the path to 20 degrees).
		// Now full stick asks for 32 m/s, a flight path of about 70 degrees either way (MaxFlightPathRadians is a sine limit), smoothed like HALCYON's (MaxVerticalAccelMps2). What
		// still bounds it is the physics: a 5 g lift cap, drag and thrust (7 kg, thrust to weight 0.65: a steep climb bleeds speed, the energy rule below fades the climb
		// command as the speed falls toward the 17 m/s minimum, and a stall drops the nose), and no hover. A dive is limited only by drag.
		P.MaxClimbRate = 32.0;
		// The old survey preset left this off and the old racer turned it on: without it the attitude trails a steady turn
		// and the wing turns 2 to 3 times wider than its estimate. The booth mission wants the racer behaviour.
		P.bFollowTargetRate = true;
		P.MaxFlightPathRadians = 0.94;   // a sine limit: about 70 degrees of flight path (was 0.35, about 20)
		P.MaxLoadFactor = 5.0;           // the wing can lift about 5.5 g at cruise; the airframe is limited to 5
		P.MaxPathLeadRadians = 0.2;      // the nose follows the flight path within about the angle of attack the wing can use (11 deg), not the stick's commanded path at once
		S.MinSpeedMps = 17.0;
		// 28 m/s since 2026-11-09 (was 25): 1.5 km in about 53 s. The bank limit (0.85 rad, 48.7 deg) still holds the tightest held bends: a 74 m
		// bend needs atan(28^2 / (9.81 * 74)) = 47.2 deg; full stick turns on a 70 m radius at 1.51 G (FLIGHT.md 2026-11-09).
		S.CruiseSpeedMps = 28.0;
		S.MaxSpeedMps = 38.0;
		// The trigger range (2026-11-10): 0.75 x to 1.25 x cruise, 21 to 35 m/s. The slow end is 4 m/s over the 17 m/s minimum and far over the model's
		// level stall (about 12 m/s), so a held left trigger never stalls or hovers; the boost end leaves 3 m/s under the setpoint ceiling.
		S.SlowSpeedMps = 21.0;
		S.BoostSpeedMps = 35.0;
		S.BoostSeconds = 4.0;          // boost energy (2026-11-28): 4 s of full boost; [Gemini GEM-FLIGHT] faster 5.5 s refill
		S.BoostRefillSeconds = 5.5;
		S.BoostThrustScale = 1.25;
		S.AirbrakeDragScale = 2.2;
		S.MaxRudderYawRateRps = 0.175;
		P.CruiseSpeedMps = S.CruiseSpeedMps;
		P.BoostThrustScale = S.BoostThrustScale;
		P.AirbrakeDragScale = S.AirbrakeDragScale;
		P.MaxRudderYawRateRps = S.MaxRudderYawRateRps;
		S.MaxClimbMps = 32.0;
		S.LegacyClimbMps = 6.0;                // the autopilot, the terrain assists and the ceiling-close score term keep the old 6 m/s (GTAircraft.h)
		S.bScaleVerticalByBank = true;         // a banked pull is cut by the bank (the climb only; a dive keeps the full stick) and the climb fades as the speed falls toward the minimum
		// [Gemini GEM-R2] 24 m/s^2 vertical accel matches wing lift authority so HoldAccel (12 m/s^2) never overshoots; crisp 0.24 s roll-in & 42 deg/s turn authority.
		S.MaxVerticalAccelMps2 = 24.0;
		S.bLiftLimitedVerticalAccel = true;    // ... at cruise speed; slower, the wing has less lift to bend the path with, so the pull is bounded by it (no deep stall on a dive-to-climb reversal)
		S.TurnRateDegPerSec = 42.0;
		S.StickRollInSeconds = 0.24;
		S.ContactClearanceM = 0.9;
		S.HullRadiusM = 1.2;   // data (2026-11-10): the crash hull; the authored model spans about 2.4 m, the hull is deliberately smaller
		S.StartAglM = 70.0;
		S.Assist = FGTAssistProfile();
		S.Assist.MinAglM = 20.0;
		S.Assist.PreferredAglM = 45.0;
		S.Assist.MaxAglM = 140.0;
		S.Assist.LookaheadSeconds = 6.0;
		S.Assist.LookaheadMinM = 90.0;
		S.Assist.ClimbPlanFraction = 0.55;
		S.Assist.ProbeHalfWidthM = 25.0;
		S.Assist.PreferredAglRateMps = 6.0;
		// 2026-11-10 (Jake's Waimea playtest): no hidden save. The default is no height assist; the ground guard and the terrain hug stay available
		// (gt.Flight.Assist Guard or Hug) and a terrain-proximity warning replaces the save (FGTFlightRun::GetImpactWarning).
		S.Assist.DefaultMode = EGTAssistMode::Off;
		return S;
	}

	FGTAircraftSpec MakeHalcyonLegacy()
	{
		FGTAircraftSpec S;
		S.Id = EGTAircraftId::Halcyon;
		S.Name = "HALCYON";
		S.ClassText = "JET UNCREWED AIRCRAFT  /  2,500 KG";
		S.Description = "Pre-retune jet: fast, heavy, slow to spool.";
		S.Kind = EAirframe::FixedWing;
		FParams& P = S.Params;
		P.MassKg = 2500.0;
		P.InertiaKgM2 = FGTVec3(6000.0, 15000.0, 20000.0);
		P.MaxThrustToWeight = 0.6;
		P.ThrustLagSeconds = 1.5;
		P.DragAreaM2 = 0.45;
		P.WingAreaM2 = 9.0;
		P.MaxBankRadians = 1.05;
		P.BankPerHeadingError = 1.5;
		P.MaxClimbRate = 40.0;
		P.AttitudeStiffness = 8.0;
		P.AttitudeDamping = 6.0;
		P.MaxTorqueNm = 90000.0;
		S.MinSpeedMps = 90.0;
		S.CruiseSpeedMps = 160.0;
		S.MaxSpeedMps = 215.0;
		S.SlowSpeedMps = 120.0;    // 0.75 x and 1.25 x cruise (2026-11-10), inside 90 .. 215
		S.BoostSpeedMps = 200.0;
		S.BoostSeconds = 4.0;          // boost energy (2026-11-28), as PETREL
		S.BoostRefillSeconds = 8.0;
		S.MaxClimbMps = 40.0;
		S.TurnRateDegPerSec = 8.0;
		S.ContactClearanceM = 4.0;
		S.StartAglM = 350.0;
		S.Assist = FGTAssistProfile();
		S.Assist.MinAglM = 60.0;
		S.Assist.PreferredAglM = 150.0;
		S.Assist.MaxAglM = 500.0;
		S.Assist.LookaheadSeconds = 8.0;
		S.Assist.LookaheadMinM = 600.0;
		S.Assist.ProbeHalfWidthM = 120.0;
		S.Assist.PreferredAglRateMps = 25.0;
		return S;
	}

	/** HALCYON after the retune. Values are the candidate targets of AIRCRAFT_CHOICE.md as adjusted by the tests; see
	 *  FLIGHT.md for what held and what was changed. */
	FGTAircraftSpec MakeHalcyon()
	{
		FGTAircraftSpec S = MakeHalcyonLegacy();
		S.Description = "Fast, agile jet. Banks hard to turn and never hovers.";
		FParams& P = S.Params;
		P.MaxThrustToWeight = 1.0;
		P.ThrustLagSeconds = 0.5;
		P.WingAreaM2 = 12.0;
		// [Gemini GEM-R2] 84 deg bank + 8.5 G load limit + 0.16 s roll-in + 30 deg/s turn command so HALCYON stays snappy even at 200-240 m/s boost (turn radius ~696 m at 240 m/s vs ~993 m).
		P.MaxBankRadians = 1.466;     // 84 deg (was 1.396 / 80 deg)
		// 2026-12-02 (Jake: "limited in how much you can pitch it up and down"): the model's climb command now reaches a 70 degree flight path at any speed (240 = 0.94 x the 255 m/s
		// maximum); S.MaxClimbMps stays 80 (the autopilot, the hold window and the close-and-hidden term keep it), the stick's own range is StickPathSine below.
		P.MaxClimbRate = 240.0;
		// The candidate attitude loop (30 and 12, rate cap 3.5 to 4.4) rolled to 70 deg in 0.79 s; the 0.5 s target needs a
		// stiffer loop and more control torque (see FLIGHT.md, "HALCYON retune").
		P.AttitudeStiffness = 100.0;
		P.AttitudeDamping = 22.0;
		P.MaxTorqueNm = 250000.0;
		P.MaxAngularRate = 4.0;       // rad/s (about 230 deg/s)
		P.bFollowTargetRate = true;
		// [Gemini GEM-FLIGHT] Ace Combat envelope: 165 m/s cruise (keeps turn radius < 500 m while meeting Lauterbrunnen 59.2 s par), 240 m/s boost, 255 m/s max,
		// ±46 deg flight path (0.72 sine limit), 55 m/s^2 pitch authority, 2.5 s GPWS warning, 5.5 s boost refill, punchy boost thrust, speedbrake drag, bounded rudder yaw.
		// 2026-12-02: 0.94 (about 70 degrees, as PETREL) instead of 0.72 (46): at 165 m/s the 80 m/s climb limit gave only 29 degrees whichever angle was allowed, so the stick
		// topped out at 29 degrees up or down (and 19 at boost). Full stick is now the angle limit at any speed.
		P.MaxFlightPathRadians = 0.94;
		// 2026-12-02 (Jake: "go left/right and pull back on the thumbstick for deeper left/right turns"): a banked pull adds lift along the banked lift vector, up to 6 G more than
		// the bank itself needs and a load cap of 10.5 G (uncrewed airframe) at full pull in a full bank; the wing's lift curve decides what is delivered. See FAirframeParams.
		P.PullExtraLoadFactor = 6.0;
		P.PullMaxLoadFactor = 10.5;
		// The nose may lead the actual flight path by about the angle of attack the wing can use (0.2 rad), as PETREL's: without it a pull in a hard bank swung the nose far ahead of
		// the path (angle of attack 0.38 against stall onset 0.28, speed bleeding from 165 to 119 m/s).
		// A push-over may lead further (halcyon_5c: a dive in an 81 degree bank; Jake 2026-11-28 "dont let me pitch the halcyon down enough"): the lift vector is sideways there.
		P.MaxPathLeadDownRadians = 0.6;
		P.MaxPathLeadRadians = 0.2;
		P.MaxLoadFactor = 8.5;
		P.bLiftLimitedBank = true;
		S.CruiseSpeedMps = 165.0;
		S.BoostSpeedMps = 240.0;
		S.MaxSpeedMps = 255.0;
		S.BoostRefillSeconds = 5.5;
		S.BoostThrustScale = 1.35;
		S.AirbrakeDragScale = 2.2;
		S.MaxRudderYawRateRps = 0.175;
		S.ImpactWarnSeconds = 2.5;
		P.CruiseSpeedMps = S.CruiseSpeedMps;
		P.BoostThrustScale = S.BoostThrustScale;
		P.AirbrakeDragScale = S.AirbrakeDragScale;
		// 2026-12-07 (Jake): a dive gains speed (the brake no longer holds the commanded speed on the way down); it only governs above the top speed. FLIGHT.md.
		P.OverspeedBrakeMps = S.MaxSpeedMps;
		P.MaxRudderYawRateRps = S.MaxRudderYawRateRps;
		S.MaxClimbMps = 80.0;
		S.TurnRateDegPerSec = 30.0;
		S.StickRollInSeconds = 0.16;
		S.bScaleVerticalByBank = true;
		// 2026-11-28 (Jake): the terrain-masking mechanic is paused, "remove any assists". No Hug band (it capped the height at
		// 500 m AGL, held a 60 m floor and porpoised over the lookahead); the climb stick flies the aircraft and the ground kills.
		S.Assist.DefaultMode = EGTAssistMode::Off;
		// 2026-12-02: 75 (was 55): a full pull asks for about 7.6 G of path bend (the wing's 8.5 G cap and its lift curve still bound it), a pitch rate of about 26 deg/s at cruise
		// instead of 19. The stick's full range is the flight-path angle limit at any speed (StickPathSine).
		S.MaxVerticalAccelMps2 = 75.0;
		S.StickPathSine = 0.94;
		return S;
	}

	/** ANTIPODE (TERRAIN RUN ARCADE, 2026-12-07): the fifth aircraft, a supersonic high-altitude jet, locked until an ACE RUN in the play session
	 *  (Arcade/GTArcadeUnlocks.h). HALCYON's control laws (banks to turn, never hovers, no strafe) scaled for 400 m/s: Mach 1.18 at cruise, 1.65 on the boost,
	 *  1.76 at the limit. What the numbers give in the open-air flight lab (2026-12-07, the real flight core): a level turn at cruise of about 2.3 km radius at
	 *  the 7.5 G cap (HALCYON: 0.33 km), so a turn is planned kilometres ahead; 45 degrees of bank in 0.34 s; the stick's path range is 30 degrees up or down
	 *  (200 m/s of climb at cruise); the boost goes 400 -> about 550 m/s over its 8 s bar. Its mission (real_nightjar_lauterbrunnen) has no corner tighter
	 *  than 3.4 km. Tuned in the lab and by the route pilot only: not yet flown by a person. */
	FGTAircraftSpec MakeNightjar()
	{
		FGTAircraftSpec S = MakeHalcyon();
		S.Id = EGTAircraftId::Nightjar;
		S.Name = "ANTIPODE";
		S.ClassText = "SUPERSONIC JET  /  14,000 KG";
		S.Description = "Supersonic high-altitude jet. Wide, fast turns; never hovers.";
		FParams& P = S.Params;
		P.MassKg = 14000.0;
		P.InertiaKgM2 = FGTVec3(48000.0, 240000.0, 280000.0);
		P.MaxThrustToWeight = 1.1;
		P.ThrustLagSeconds = 0.8;
		P.DragAreaM2 = 0.60;
		P.WingAreaM2 = 18.0;
		P.MaxBankRadians = GT::DegToRad(82.0);
		P.MaxClimbRate = 320.0;
		P.MaxFlightPathRadians = 0.55;     // sine limit: about 33 degrees; the stick's own range is StickPathSine below (30 degrees)
		P.AttitudeStiffness = 60.0;
		P.AttitudeDamping = 17.0;
		P.MaxTorqueNm = 2400000.0;
		P.MaxAngularRate = 2.6;
		P.PullExtraLoadFactor = 1.5;
		P.PullMaxLoadFactor = 9.0;
		P.MaxLoadFactor = 7.5;
		S.MinSpeedMps = 240.0;
		S.SlowSpeedMps = 300.0;
		S.CruiseSpeedMps = 400.0;
		// 2026-12-07 (Jake): top speed Mach 10.1 (GTArcade::MachCapMps holds it by altitude, 2980 m/s above 11 km, 3437 at sea level). A held full trigger asks for the top speed; the thin-air
		// drag fade and the afterburner's extra thrust (Params.Hyper*) take it there in about 30 to 40 s; the bar is 50 s. Cruise and the mission are unchanged below 600 m/s.
		S.BoostSpeedMps = 3440.0;
		S.MaxSpeedMps = 3440.0;
		S.TopMach = 10.1;
		S.BoostSeconds = 50.0;
		S.BoostRefillSeconds = 20.0;
		S.BoostThrustScale = 2.6;
		P.HyperSpeedMps = 600.0;
		P.HyperFadeMps = 900.0;
		P.HyperThrustScale = 5.0;
		S.MaxClimbMps = 160.0;
		S.TurnRateDegPerSec = 14.0;
		S.StickRollInSeconds = 0.35;
		S.MaxVerticalAccelMps2 = 45.0;
		S.StickPathSine = 0.5;
		S.ContactClearanceM = 3.0;
		S.HullRadiusM = 4.0;
		S.ImpactWarnSeconds = 3.0;
		S.StartAglM = 500.0;
		P.CruiseSpeedMps = S.CruiseSpeedMps;
		P.BoostThrustScale = S.BoostThrustScale;
		P.AirbrakeDragScale = S.AirbrakeDragScale;
		P.MaxRudderYawRateRps = S.MaxRudderYawRateRps;
		P.OverspeedBrakeMps = S.MaxSpeedMps;
		return S;
	}

	const FGTAircraftSpec* Specs()
	{
		static const FGTAircraftSpec Table[static_cast<int>(EGTAircraftId::Count)] = {MakeLantern(), MakePetrel(), MakeHalcyon(), MakeMoth(), MakeWren(), MakeNightjar()};
		return Table;
	}
}

double FGTAircraftSpec::EstimatedTurnRadiusM() const
{
	if (!IsFixedWing() || CruiseSpeedMps <= 0.0) { return 0.0; }
	const double BankRate = GT::Gravity * std::tan(GT::Clamp(Params.MaxBankRadians, 0.05, 1.4)) / CruiseSpeedMps;
	const double Rate = std::min(GT::DegToRad(std::max(TurnRateDegPerSec, 1.0)), BankRate);
	return CruiseSpeedMps / Rate;
}

double FGTAircraftSpec::EstimatedTurnRateDegPerSec() const
{
	const double Radius = EstimatedTurnRadiusM();
	return Radius > 0.0 ? GT::RadToDeg(CruiseSpeedMps / Radius) : 0.0;
}

const FGTAircraftSpec& GTGetAircraftSpec(EGTAircraftId Id)
{
	const int Index = static_cast<int>(Id);
	return Specs()[Index < 0 || Index >= static_cast<int>(EGTAircraftId::Count) ? 1 : Index];
}

FGTAircraftSpec GTMakeHalcyonLegacySpec() { return MakeHalcyonLegacy(); }

FGTAircraftSpec GTMakeLanternResponsiveSpec()
{
	FGTAircraftSpec S = MakeLantern();
	S.Description = "Stable camera hex, livelier tune (proposal).";
	S.Params.VelocityResponse = 2.0;
	S.Params.MaxLateralAccel = GT::Gravity * 0.9;
	S.Params.AttitudeStiffness = 35.0;
	S.Params.AttitudeDamping = 12.0;
	S.Params.MaxTorqueNm = 8.0;
	return S;
}

const char* GTAircraftName(EGTAircraftId Id) { return GTGetAircraftSpec(Id).Name; }

const char* GTAssistModeName(EGTAssistMode Mode)
{
	switch (Mode)
	{
	case EGTAssistMode::Auto: return "Auto";
	case EGTAssistMode::Guard: return "Guard";
	case EGTAssistMode::Hug: return "Hug";
	case EGTAssistMode::Off: return "Off";
	}
	return "Auto";
}

bool GTAssistModeFromString(const char* Text, EGTAssistMode& OutMode)
{
	if (!Text) { return false; }
	std::string Lower;
	for (const char* C = Text; *C; ++C) { if (!std::isspace(static_cast<unsigned char>(*C))) { Lower.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(*C)))); } }
	if (Lower == "auto" || Lower == "default" || Lower == "1" || Lower.empty()) { OutMode = EGTAssistMode::Auto; return true; }
	if (Lower == "guard") { OutMode = EGTAssistMode::Guard; return true; }
	if (Lower == "hug") { OutMode = EGTAssistMode::Hug; return true; }
	if (Lower == "off" || Lower == "0" || Lower == "none") { OutMode = EGTAssistMode::Off; return true; }
	return false;
}

bool GTAircraftFromString(const char* Text, EGTAircraftId& OutId)
{
	if (!Text) { return false; }
	for (int I = 0; I < static_cast<int>(EGTAircraftId::Count); ++I)
	{
		const char* Name = Specs()[I].Name;
		size_t N = std::strlen(Name);
		if (std::strlen(Text) != N) { continue; }
		bool bMatch = true;
		for (size_t K = 0; K < N; ++K)
		{
			if (std::toupper(static_cast<unsigned char>(Text[K])) != std::toupper(static_cast<unsigned char>(Name[K]))) { bMatch = false; break; }
		}
		if (bMatch) { OutId = Specs()[I].Id; return true; }
	}
	return false;
}
