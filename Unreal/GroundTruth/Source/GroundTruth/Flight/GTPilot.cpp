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
		}
		else
		{
			Vertical = Climb * Spec->MaxClimbMps;
			if (Frame.bGroundKnown)
			{
				// Soft floor: a held descent flares into a landing instead of striking the ground.
				Vertical = std::max(Vertical, -(0.6 + 0.5 * std::max(0.0, Frame.AltitudeM - Frame.GroundAltitudeM)));
			}
			if (bGuard) { Vertical = std::max(Vertical, GuardVerticalMps); }
		}
		AltitudeTargetM = Frame.AltitudeM;
		OutHeadingHint = Nose;
		return (Nose * StickY + Side * StickX) * Spec->MaxSpeedMps + Frame.Up * Vertical;
	}

	// Wing: throttle sets an airspeed target. The turn stick commands a BANK (through a heading lead the model banks toward),
	// rate-limited by StickRollInSeconds. The old pilot integrated a heading target at the command turn rate, which let the
	// bank build only as fast as the target outran the track (seconds, for a fast aircraft). Bank is still limited by the
	// airframe's bank limit and the airframe's own roll response, so nothing here can turn the aircraft faster than it can fly.
	const double SetpointRate = (Spec->MaxSpeedMps - Spec->MinSpeedMps) * 0.5;
	if (Input.bAbsoluteThrottle)
	{
		// The player's triggers: the setpoint slews to the speed the trigger asks for (cruise when released), at the same rate a held nudge moves it.
		const double Target = Spec->ThrottleTargetSpeedMps(Forward);
		SpeedSetpointMps = GT::Clamp(SpeedSetpointMps + GT::Clamp(Target - SpeedSetpointMps, -SetpointRate * Dt, SetpointRate * Dt), Spec->MinSpeedMps, Spec->MaxSpeedMps);
	}
	else
	{
		SpeedSetpointMps = GT::Clamp(SpeedSetpointMps + Forward * SetpointRate * Dt, Spec->MinSpeedMps, Spec->MaxSpeedMps);
	}
	const double Track = HeadingOf(Frame, Frame.VelocityMps, HeadingRadians);
	const double TurnStick = GT::Clamp(Right + Yaw, -1.0, 1.0);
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
		double Desired;
		if (bHeld)
		{
			Desired = Climb * Spec->MaxClimbMps;
		}
		else
		{
			const double Window = Spec->MaxClimbMps * 2.0;
			AltitudeTargetM = GT::Clamp(AltitudeTargetM, Frame.AltitudeM - Window, Frame.AltitudeM + Window);
			Desired = GT::Clamp((AltitudeTargetM - Frame.AltitudeM) * 0.9, -Spec->MaxClimbMps, Spec->MaxClimbMps);
		}
		VerticalCommandMps += (Desired - VerticalCommandMps) * (1.0 - std::exp(-Dt / ClimbResponseSeconds));
		Vertical = GT::Clamp(VerticalCommandMps, -Spec->MaxClimbMps, Spec->MaxClimbMps);
		if (bHeld) { AltitudeTargetM = Frame.AltitudeM + Vertical * 0.5; }   // on release the hold eases the rate out instead of snapping level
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
