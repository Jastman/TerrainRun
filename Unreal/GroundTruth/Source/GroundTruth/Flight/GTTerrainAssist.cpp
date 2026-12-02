#include "Flight/GTTerrainAssist.h"

void FGTTerrainAssist::Reset(const FGTAircraftSpec& InSpec, double StartAglM, EGTAssistMode InMode)
{
	Spec = &InSpec;
	Mode = InMode == EGTAssistMode::Guard ? EGTAssistMode::Guard : EGTAssistMode::Hug;
	GuardSeconds = 0.0;
	GuardEngagements = 0;
	bGuardWasActive = false;
	const FGTAssistProfile& P = Spec->Assist;
	PreferredAglM = GT::Clamp(StartAglM > 0.0 ? StartAglM : P.PreferredAglM, P.MinAglM, P.MaxAglM);
	SaturatedSeconds = 0.0;
	SaturatedTicks = 0;
}

FGTAssistOutput FGTTerrainAssist::Update(double Dt, const FGTVec3& Position, const FGTVec3& Velocity, double ClimbStick,
	const IGTGroundQuery& Ground)
{
	const FGTAssistProfile& P = Spec->Assist;
	FGTAssistOutput Out;
	Out.PreferredAglM = PreferredAglM;
	PreferredAglM = GT::Clamp(PreferredAglM + GT::Clamp(ClimbStick, -1.0, 1.0) * P.PreferredAglRateMps * Dt, P.MinAglM, P.MaxAglM);
	Out.PreferredAglM = PreferredAglM;
	Out.TargetAltitudeM = Position.Z;

	double GroundHere = 0.0;
	if (!P.bEnabled || !Ground.GetGroundHeightM(Position.X, Position.Y, GroundHere))
	{
		return Out;  // no data, no steering: the pilot's own hold applies and the caller sees bGroundKnown == false
	}
	Out.bGroundKnown = true;
	Out.GroundM = GroundHere;
	Out.AglM = Position.Z - GroundHere;

	const double Speed = Velocity.Size2D();
	double TrackX = 0.0, TrackY = 1.0;
	if (Speed > 0.5) { TrackX = Velocity.X / Speed; TrackY = Velocity.Y / Speed; }
	const double SideX = TrackY, SideY = -TrackX;
	const double Look = std::max(P.LookaheadMinM, Speed * P.LookaheadSeconds);
	const double ClimbLimit = Spec->AssistClimbMps() * 0.95;
	// Planned climb gradient (rise per metre travelled). At hover speeds cap it so the plan stays finite.
	const double SpeedForGrade = std::max(Speed, Spec->IsFixedWing() ? Spec->MinSpeedMps : 1.0);
	const double GradePlan = std::min(P.ClimbPlanFraction * Spec->AssistClimbMps() / SpeedForGrade, 1.5);
	const double GradeHard = std::min(0.9 * Spec->AssistClimbMps() / SpeedForGrade, 2.0);

	constexpr int Steps = 16;
	if (Mode == EGTAssistMode::Guard)
	{
		// Ground guard: only the hard clearance plan (the assist minimum, at the climb the aircraft can still fly).
		double Hard = GroundHere + P.MinAglM;
		for (int Probe = 0; Probe < 3; ++Probe)
		{
			const double Lateral = (Probe - 1) * P.ProbeHalfWidthM;
			for (int Step = 1; Step <= Steps; ++Step)
			{
				const double D = Look * Step / Steps;
				double G;
				if (!Ground.GetGroundHeightM(Position.X + TrackX * D + SideX * Lateral, Position.Y + TrackY * D + SideY * Lateral, G)) { continue; }
				Hard = std::max(Hard, G + P.MinAglM - GradeHard * D);
			}
		}
		// Engage under the guard height (counting the height a descent at the current sink rate needs to be stopped); once engaged, climb toward
		// the margin above it and hand back half way there (hysteresis, so the hold that takes over is above the guard height).
		const double BrakeM = std::max(0.0, -Velocity.Z) * P.GuardBrakeSeconds;
		// While engaged it stays on as long as the pilot still pushes down (no chatter at the minimum with the stick held down).
		const bool bActive = bGuardWasActive ? (Position.Z < Hard + 0.5 * P.GuardReleaseMarginM || (ClimbStick < -0.1 && Position.Z < Hard + P.GuardReleaseMarginM))
			: Position.Z - BrakeM < Hard;
		Out.GuardTargetAltitudeM = Hard;
		Out.TargetAltitudeM = bActive ? Hard + P.GuardReleaseMarginM : Position.Z;
		Out.bClearanceBinding = Hard > GroundHere + P.MinAglM + 1.0;
		if (bActive)
		{
			if (!bGuardWasActive) { ++GuardEngagements; }
			GuardSeconds += Dt;
			const double Demand = (Hard + P.GuardReleaseMarginM - Position.Z) * P.GuardGain;
			Out.VerticalMps = GT::Clamp(Demand, 0.0, ClimbLimit);
			Out.bSaturated = Demand > ClimbLimit && Position.Z < Hard;
			if (Out.bSaturated) { ++SaturatedTicks; SaturatedSeconds += Dt; }
		}
		Out.bGuardActive = bActive;
		bGuardWasActive = bActive;
		return Out;
	}
	double PlanTarget = GroundHere + PreferredAglM;
	double HardTarget = GroundHere + P.MinAglM;
	for (int Probe = 0; Probe < 3; ++Probe)
	{
		const double Lateral = (Probe - 1) * P.ProbeHalfWidthM;
		for (int Step = 0; Step <= Steps; ++Step)
		{
			const double D = Look * Step / Steps;
			double G;
			if (!Ground.GetGroundHeightM(Position.X + TrackX * D + SideX * Lateral, Position.Y + TrackY * D + SideY * Lateral, G)) { continue; }
			PlanTarget = std::max(PlanTarget, G + PreferredAglM - GradePlan * D);
			HardTarget = std::max(HardTarget, G + P.MinAglM - GradeHard * D);
		}
	}
	double Target = std::max(PlanTarget, HardTarget);
	Out.bClearanceBinding = Target > GroundHere + PreferredAglM + 1.0;
	// Do not float above the band unless clearance demands it.
	Target = std::max(std::min(Target, GroundHere + P.MaxAglM), HardTarget);
	Out.TargetAltitudeM = Target;

	double DescentLimit = ClimbLimit;
	if (!Spec->IsFixedWing()) { DescentLimit = std::min(ClimbLimit, 0.6 + 0.5 * std::max(0.0, Out.AglM)); }
	const double Demand = (Target - Position.Z) * P.VerticalGain;
	Out.VerticalMps = GT::Clamp(Demand, -DescentLimit, ClimbLimit);
	Out.bSaturated = Demand > ClimbLimit;  // only climbs count: a descent demand beyond the limit is not a safety problem
	if (Out.bSaturated) { ++SaturatedTicks; SaturatedSeconds += Dt; }
	return Out;
}
