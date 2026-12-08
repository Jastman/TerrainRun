#include "Flight/GTPilot.h"

FGTVec3 FGTPilot::HeadingDirection(const FGTFlightFrame& Frame, double Heading)
{
	return Frame.North * std::cos(Heading) + Frame.East * std::sin(Heading);
}

double FGTPilot::HeadingOf(const FGTFlightFrame& Frame, const FGTVec3& Direction, double Fallback)
{
	const double N = Direction.Dot(Frame.North);
	const double E = Direction.Dot(Frame.East);
	return N * N + E * E > 1.e-6 ? std::atan2(E, N) : Fallback;
}

void FGTPilot::Reset(const FGTAircraftSpec& InSpec, double Heading, double AltitudeM, double SpeedMps)
{
	Spec = &InSpec;
	HeadingRadians = Heading;
	AltitudeTargetM = AltitudeM;
	VerticalCommandMps = 0.0;
	SpeedSetpointMps = InSpec.IsFixedWing() ? GT::Clamp(SpeedMps, InSpec.MinSpeedMps, InSpec.MaxSpeedMps) : 0.0;
	RudderYaw = 0.0;
	AltHoldM = AltitudeM;
	bAltHoldLatched = false;
}

double FGTPilot::FullStickLeadRadians(double SpeedMps) const
{
	const double Speed = std::max(SpeedMps, Spec->MinSpeedMps);
	const double Demand = std::min(Spec->Params.MaxBankRadians, std::atan(GT::DegToRad(Spec->TurnRateDegPerSec) * Speed / GT::Gravity));
	return std::min(1.2, Demand / std::max(0.1, Spec->Params.BankPerHeadingError));
}

double FGTPilot::StickForBank(double BankRadians, double SpeedMps) const
{
	const double FullLead = FullStickLeadRadians(SpeedMps);
	return FullLead > 1.e-6 ? GT::Clamp((BankRadians / std::max(0.1, Spec->Params.BankPerHeadingError)) / FullLead, -1.0, 1.0) : 0.0;
}

FGTVec3 FGTPilot::Update(double DeltaSeconds, const FGTPilotInput& Input, const FGTFlightFrame& Frame, double AssistVerticalMps,
	FGTVec3& OutHeadingHint, double GuardVerticalMps)
{
	const bool bGuard = GT::IsFinite(GuardVerticalMps);
	const double Dt = GT::Clamp(DeltaSeconds, 0.0, 0.1);
	const bool bWing = Spec->IsFixedWing();
	const bool bAssisted = GT::IsFinite(AssistVerticalMps);
	const double TurnRate = GT::DegToRad(Spec->TurnRateDegPerSec);
	const double Forward = GT::Clamp(Input.Forward, -1.0, 1.0);
	const double Right = GT::Clamp(Input.Right, -1.0, 1.0);
	const double Yaw = GT::Clamp(Input.Yaw, -1.0, 1.0);
	const double Climb = GT::Clamp(Input.Climb, -1.0, 1.0);

	if (!bWing)
	{
		RudderYaw = 0.0;
		HeadingRadians = GT::UnwindRadians(HeadingRadians + Yaw * TurnRate * Dt);
		const FGTVec3 Nose = HeadingDirection(Frame, HeadingRadians);
		const FGTVec3 Side = HeadingDirection(Frame, HeadingRadians + GT::HalfPi);
		double StickX = Right, StickY = Forward;
		const double StickSize = std::sqrt(StickX * StickX + StickY * StickY);
		if (StickSize > 1.0) { StickX /= StickSize; StickY /= StickSize; }
		double Vertical;
		if (bAssisted)
		{
			Vertical = AssistVerticalMps;
			bAltHoldLatched = false;
		}
		else
		{
			// [Gemini GEM-FLIGHT] Multirotor altitude-hold latch when climb input is neutral (eliminates 0.22 m/s turning sink).
			if (std::fabs(Climb) < 0.02)
			{
				if (!bAltHoldLatched)
				{
					AltHoldM = Frame.AltitudeM;
					bAltHoldLatched = true;
				}
				Vertical = GT::Clamp((AltHoldM - Frame.AltitudeM) * 1.2, -1.5, 1.5);
			}
			else
			{
				bAltHoldLatched = false;
				Vertical = Climb * Spec->MaxClimbMps;
			}
			if (Frame.bGroundKnown)
			{
				// Soft floor: a held descent flares into a landing instead of striking the ground.
				Vertical = std::max(Vertical, -(0.6 + 0.5 * std::max(0.0, Frame.AltitudeM - Frame.GroundAltitudeM)));
			}
			if (bGuard && GuardVerticalMps > Vertical)
			{
				Vertical = GuardVerticalMps;
				AltHoldM = std::max(AltHoldM, Frame.AltitudeM);
			}
		}
		AltitudeTargetM = bAltHoldLatched ? AltHoldM : Frame.AltitudeM;
		OutHeadingHint = Nose;
		return (Nose * StickY + Side * StickX) * (Spec->MaxSpeedMps * SpeedScale) + Frame.Up * Vertical;
	}

	bAltHoldLatched = false;
	// The player's pull (stick back) adds lift while banked, for aircraft that set PullExtraLoadFactor (HALCYON). Only on the player's path (absolute throttle): the scripted
	// pilots and the autopilot keep their calibrated flying.
	PullStick = (Spec->Params.PullExtraLoadFactor > 0.0 && Input.bAbsoluteThrottle && !bAssisted) ? std::max(0.0, Climb) : 0.0;
	// Wing: throttle sets an airspeed target. The turn stick commands a BANK (through a heading lead the model banks toward),
	// rate-limited by StickRollInSeconds. The old pilot integrated a heading target at the command turn rate, which let the
	// bank build only as fast as the target outran the track (seconds, for a fast aircraft). Bank is still limited by the
	// airframe's bank limit and the airframe's own roll response, so nothing here can turn the aircraft faster than it can fly.
	const double SetpointRate = (Spec->MaxSpeedMps - Spec->MinSpeedMps) * 0.5;
	if (Input.bAbsoluteThrottle)
	{
		// [Gemini GEM-FLIGHT] Slew setpoint 2.5x faster while boosting (Forward > 0.01) so RT responds immediately inside the 4 s boost bar.
		const double Target = Spec->ThrottleTargetSpeedMps(Forward) * (Forward >= 0.0 ? SpeedScale : 1.0);
		const double SlewRate = (Forward > 0.01) ? (SetpointRate * 2.5) : SetpointRate;
		SpeedSetpointMps = GT::Clamp(SpeedSetpointMps + GT::Clamp(Target - SpeedSetpointMps, -SlewRate * Dt, SlewRate * Dt), Spec->MinSpeedMps, Spec->MaxSpeedMps * SpeedScale);
	}
	else
	{
		SpeedSetpointMps = GT::Clamp(SpeedSetpointMps + Forward * SetpointRate * Dt, Spec->MinSpeedMps, Spec->MaxSpeedMps);
	}
	const double Track = HeadingOf(Frame, Frame.VelocityMps, HeadingRadians);
	// [Gemini GEM-FLIGHT] Fixed-wing bank comes solely from Right; Yaw drives bounded aerodynamic rudder without disturbing bank.
	const double TurnStick = Right;
	RudderYaw = Yaw;
	const double FullLead = FullStickLeadRadians(Frame.VelocityMps.Size());
	const double CurrentLead = GT::UnwindRadians(HeadingRadians - Track);
	const double MaxChange = FullLead / std::max(0.05, Spec->StickRollInSeconds) * Dt;
	const double Lead = CurrentLead + GT::Clamp(TurnStick * FullLead - CurrentLead, -MaxChange, MaxChange);
	HeadingRadians = GT::UnwindRadians(Track + Lead);

	double Vertical;
	if (bAssisted)
	{
		Vertical = AssistVerticalMps;
		AltitudeTargetM = Frame.AltitudeM;
	}
	else
	{
		// The climb stick is a climb RATE while it is held (2026-11-10: the old ramped altitude target reached only about two thirds of the climb
		// limit after 3 s, which read as "the stick does nothing"); released, the altitude hold keeps the height where the aircraft settles. The
		// rate never exceeds the aircraft's climb limit, and the flight model still bounds the flight-path angle.
		// The rate is smoothed (ClimbResponseSeconds) so a snapped stick does not jerk the flight path into a sideslip.
		const bool bHeld = std::fabs(Climb) > 0.02;
		const double Accel = Spec->MaxVerticalAccelMps2;
		// On a steep path a pitch rate bends the climb rate by only cos(path) of it, so the hold may not count on its full push there (a 70 degree climb released at the full braking rate
		// overshot its level-off by 120 m and came back); aircraft with StickPathSine count half of the push plus half of that share (0.5 to 1).
		const double SpeedNow = std::max(1.0, Frame.VelocityMps.Size());
		const double PathCosine = Spec->StickPathSine > 0.0 ? 0.5 + 0.5 * std::sqrt(std::max(0.0, 1.0 - GT::Square(Frame.VelocityMps.Z / SpeedNow))) : 1.0;
		const double HoldAccel = Accel * 0.5 * PathCosine;   // levelling off is a gentle push, not the full pull the stick may ask for
		// Full stick: a fixed vertical rate (MaxClimbMps) or, with StickPathSine (HALCYON), a fixed flight-path angle at any speed (GTAircraft.h).
		const double StickLimit = Spec->StickVerticalLimitMps(Frame.VelocityMps.Size());
		double Desired;
		if (bHeld)
		{
			Desired = Climb * StickLimit;
		}
		else
		{
			// The window caps how far from the aircraft the hold target may sit. It must hold the whole stopping distance of a steep climb (it was 2 x 80 m/s = 160 m flat: a 70 degree
			// climb released at 143 m/s needs about 400 m to level off, the clamp made the hold think it was already past it and push the nose down at -5 G into a negative stall).
			const double Window = StickLimit * 2.0 + (Spec->StickPathSine > 0.0 && Accel > 0.0 ? Frame.VelocityMps.Z * Frame.VelocityMps.Z / (2.0 * HoldAccel) + std::fabs(Frame.VelocityMps.Z) * HoldLeadSeconds : 0.0);
			AltitudeTargetM = GT::Clamp(AltitudeTargetM, Frame.AltitudeM - Window, Frame.AltitudeM + Window);
			double Error = AltitudeTargetM - Frame.AltitudeM;
			double Rate = Error * 0.9;
			if (Accel > 0.0)
			{
				// [Gemini GEM-R2] Brake profile uses HoldLeadSeconds (0.55 s) rather than ClimbResponseSeconds (0.25 s) to match aerodynamic + attitude settling lag without overshoot/porpoising.
				Error -= Frame.VelocityMps.Z * HoldLeadSeconds;
				Rate = std::copysign(std::min(0.9 * std::fabs(Error), std::sqrt(2.0 * HoldAccel * std::fabs(Error))), Error);
			}
			Desired = GT::Clamp(Rate, -StickLimit, StickLimit);
		}
		const double Previous = VerticalCommandMps;
		VerticalCommandMps += (Desired - VerticalCommandMps) * (1.0 - std::exp(-Dt / ClimbResponseSeconds));
		if (Accel > 0.0)
		{
			// 2026-11-28: the lag alone let a snapped stick (or a release) demand the whole load-factor limit; bound the change.
			VerticalCommandMps = Previous + GT::Clamp(VerticalCommandMps - Previous, -Accel * Dt, Accel * Dt);
		}
		Vertical = GT::Clamp(VerticalCommandMps, -StickLimit, StickLimit);
		if (bHeld)
		{
			// [Gemini GEM-R2] Match release stopping target to HoldLeadSeconds so the aircraft settles dead-level without bouncing back.
			const double Vz = Frame.VelocityMps.Z;
			AltitudeTargetM = Frame.AltitudeM + (Accel > 0.0 ? Vz * std::fabs(Vz) / (2.0 * HoldAccel) + Vz * HoldLeadSeconds : Vertical * 0.5);
		}
		if (bGuard && GuardVerticalMps > Vertical)
		{
			// The ground guard lifts the aircraft: the hold follows it up, so it holds the new height when the guard hands back.
			Vertical = GuardVerticalMps;
			AltitudeTargetM = std::max(AltitudeTargetM, Frame.AltitudeM);
		}
	}
	OutHeadingHint = FGTVec3();
	return HeadingDirection(Frame, HeadingRadians) * SpeedSetpointMps + Frame.Up * Vertical;
}
