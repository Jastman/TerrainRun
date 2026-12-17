#include "Flight/GTFlightModel.h"

namespace GTFlightModelPrivate
{
	constexpr double Density = 1.225;
	// Illustrative lift curve: CL = CL0 + CLAlpha * alpha, with a soft stall past StallAlpha.
	constexpr double LiftAtZeroAlpha = 0.30;
	constexpr double LiftSlope = 4.2;
	constexpr double StallAlpha = 0.28;
	constexpr double MaxLiftCoefficient = 1.2;

	FGTVec3 Horizontal(const FGTVec3& Vector, const FGTVec3& Up)
	{
		return Vector - Up * Vector.Dot(Up);
	}

	/**
	 * Unit vector on the local horizon. Tries each candidate in order, then world axes, so it never returns a
	 * direction parallel to Up.
	 */
	FGTVec3 HorizonDirection(const FGTVec3& Up, const FGTVec3& Preferred, const FGTVec3& Fallback = FGTVec3())
	{
		const FGTVec3 Candidates[4] = {Preferred, Fallback, FGTVec3(1.0, 0.0, 0.0), FGTVec3(0.0, 1.0, 0.0)};
		for (const FGTVec3& Candidate : Candidates)
		{
			const FGTVec3 Projected = Horizontal(Candidate, Up);
			if (Projected.SizeSquared() > 1.e-6 * std::max(1.0, Candidate.SizeSquared()))
			{
				return Projected.GetSafeNormal();
			}
		}
		return FGTVec3(1.0, 0.0, 0.0);
	}

	/** Rotation vector (axis * angle, radians) of a quaternion, taking the short way round. */
	FGTVec3 RotationVector(FGTQuat Rotation)
	{
		Rotation.Normalize();
		if (Rotation.W < 0.0) { Rotation = Rotation * -1.0; }
		const FGTVec3 Axis(Rotation.X, Rotation.Y, Rotation.Z);
		const double SinHalfAngle = Axis.Size();
		return SinHalfAngle > 1.e-8 ? Axis * (2.0 * std::atan2(SinHalfAngle, Rotation.W) / SinHalfAngle) : Axis * 2.0;
	}

	FGTVec3 ComponentMul(const FGTVec3& A, const FGTVec3& B) { return FGTVec3(A.X * B.X, A.Y * B.Y, A.Z * B.Z); }
	FGTVec3 ComponentDiv(const FGTVec3& A, const FGTVec3& B) { return FGTVec3(A.X / B.X, A.Y / B.Y, A.Z / B.Z); }
}

double FGTFlightModel::GetStallSpeedMps() const
{
	return Type == EAirframe::FixedWing
		? std::sqrt(2.0 * Params.MassKg * GT::Gravity /
			(GTFlightModelPrivate::Density * Params.WingAreaM2 * GTFlightModelPrivate::MaxLiftCoefficient))
		: 0.0;
}

void FGTFlightModel::Initialize(const FGTVec3& Location, const FGTVec3& Velocity, const FGTVec3& Up, EAirframe Airframe,
	const FAirframeParams& InParams)
{
	Type = Airframe;
	Params = InParams;
	PositionM = PreviousPositionM = Location;
	VelocityMps = Velocity;
	const FGTVec3 Forward = GTFlightModelPrivate::HorizonDirection(Up, Velocity, HeadingHint);
	Attitude = PreviousAttitude = FGTQuat::MakeFromXZ(Forward, Up);
	AngularVelocity = FGTVec3();
	bHasDesiredAttitude = false;
	// Start trimmed: multirotor thrust equals weight; fixed-wing thrust matches cruise drag at the initial speed.
	ThrustNewtons = Type == EAirframe::Multirotor ? Params.MassKg * GT::Gravity
		: std::min(0.5 * GTFlightModelPrivate::Density * Velocity.SizeSquared() * Params.DragAreaM2 * 1.3 + 0.1 * Params.MassKg,
			Params.MassKg * GT::Gravity * Params.MaxThrustToWeight);
	SimulatedSeconds = 0.0;
	LastLoadFactor = 1.0;
	LastAngleOfAttack = 0.0;
	LastControlAuthority = 1.0;
	LastStall = 0.0;
}

bool FGTFlightModel::Step(const FGTVec3& Command, const FGTVec3& Up, bool bPowered, double RudderYaw, double PullStick, double MultirotorBoost)
{
	using namespace GTFlightModelPrivate;
	if (Command.ContainsNaN() || Up.ContainsNaN() || !Up.IsNormalized() || HeadingHint.ContainsNaN() ||
		!GT::IsFinite(RudderYaw) || !GT::IsFinite(PullStick) || !GT::IsFinite(MultirotorBoost)) { return false; }
	PreviousPositionM = PositionM;
	PreviousAttitude = Attitude;

	const bool bWing = Type == EAirframe::FixedWing;
	const double Mass = Params.MassKg;
	const FGTVec3 Forward = Attitude.GetForwardVector();
	const FGTVec3 BodyUp = Attitude.GetUpVector();
	const double Speed = VelocityMps.Size();
	FGTVec3 Force = -Up * Mass * GT::Gravity;
	FGTQuat DesiredAttitude;
	double DesiredThrust;
	double ControlAuthority = 1.0;
	double RudderDeltaYaw = 0.0;

	if (bWing)
	{
		// Aerodynamics use the full relative wind, so sideslip cannot hide velocity from drag.
		const FGTVec3 AirDirection = VelocityMps.GetSafeNormal(1.e-8, Forward);
		const FGTVec3 BodySide = Attitude.GetSideVector();
		const double DynamicPressureArea = 0.5 * Density * Speed * Speed * Params.WingAreaM2;
		const double ForwardSpeed = std::max(0.0, VelocityMps.Dot(Forward));
		const double WingPressureArea = 0.5 * Density * ForwardSpeed * ForwardSpeed * Params.WingAreaM2;
		const double StallSpeed = GetStallSpeedMps();
		const double RecoverySpeed = StallSpeed * 1.3;
		const double TargetSpeed = std::max(Horizontal(Command, Up).Size(), RecoverySpeed);
		ControlAuthority = GT::Clamp(GT::Square(ForwardSpeed / RecoverySpeed), 0.0, 1.0);
		const double AlongNose = std::max(0.01, AirDirection.Dot(Forward));
		const double AngleOfAttack = std::atan2(-AirDirection.Dot(BodyUp), AlongNose);
		const double Sideslip = std::atan2(AirDirection.Dot(BodySide), AlongNose);
		const double LiftCoefficient = GT::Clamp(LiftAtZeroAlpha + LiftSlope * AngleOfAttack, -0.8, 1.2);
		const double Stall = GT::Clamp((std::fabs(AngleOfAttack) - StallAlpha) / 0.3, 0.0, 1.0);
		const double Flying = GT::Clamp((ForwardSpeed - StallSpeed) / (RecoverySpeed - StallSpeed), 0.0, 1.0) * (1.0 - Stall);
		// A pulled stick while banked (PullExtraLoadFactor): the share of the pull that bends the path sideways is sin(bank); 0 for every aircraft that leaves the field at 0.
		const double PullShare = (Params.PullExtraLoadFactor > 0.0 && PullStick > 0.0)
			? GT::Clamp(PullStick, 0.0, 1.0) * std::fabs(BodySide.Dot(Up)) * Flying : 0.0;
		double Lift = WingPressureArea * LiftCoefficient * (1.0 - 0.8 * Stall);
		if (Params.MaxLoadFactor > 0.0)
		{
			Lift = std::min(Lift, (Params.MaxLoadFactor + PullShare * std::max(0.0, Params.PullMaxLoadFactor - Params.MaxLoadFactor)) * Mass * GT::Gravity);
		}
		const double ParasiticCoefficient = Params.DragAreaM2 / std::max(0.01, Params.WingAreaM2);
		const double HyperExcess = Params.HyperSpeedMps > 0.0 ? std::max(0.0, Speed - Params.HyperSpeedMps) / std::max(1.0, Params.HyperFadeMps) : 0.0;
		const double DragFade = 1.0 / (1.0 + HyperExcess * HyperExcess);   // 1 at and below HyperSpeedMps
		const double BaseDrag = DragFade * DynamicPressureArea * (ParasiticCoefficient + 0.065 * LiftCoefficient * LiftCoefficient
			+ Stall + 0.5 * Sideslip * Sideslip);
		// [Gemini GEM-FLIGHT] Real speedbrake drag on LT/brake (smoothly feathered over 1.5..3.0 m/s excess speed; excluded from trim thrust so engines never fight the brake).
		// 2026-12-07: with OverspeedBrakeMps, gravity may buy speed. The brake still holds the commanded speed in level flight and in a climb (so a boost that ends is still pulled back to
		// cruise within seconds, as the boost tests require), but in a dive the speed it works against rises with the sine of the dive angle, up to OverspeedBrakeMps (the top speed) in a vertical
		// dive. A throttle held below cruise (LT) asks for the brake itself, so it keeps the old hold (blended over the 8 percent of cruise speed under cruise, so a light touch on LT does not
		// flip the behaviour).
		double BrakeFromSpeed = TargetSpeed;
		if (Params.OverspeedBrakeMps > 0.0 && Params.CruiseSpeedMps > 0.0)
		{
			const double DiveSine = GT::Clamp(-VelocityMps.Dot(Up) / std::max(1.0, Speed), 0.0, 1.0);
			const double BrakeDemanded = GT::Clamp((Params.CruiseSpeedMps - TargetSpeed) / (0.08 * Params.CruiseSpeedMps), 0.0, 1.0);
			BrakeFromSpeed = TargetSpeed + (1.0 - BrakeDemanded) * DiveSine * std::max(0.0, Params.OverspeedBrakeMps - TargetSpeed);
		}
		const double AirbrakeBlend = Params.AirbrakeDragScale > 0.0
			? GT::Clamp((ForwardSpeed - BrakeFromSpeed - 1.5) / 1.5, 0.0, 1.0)
			: 0.0;
		const double AirbrakeDrag = DragFade * AirbrakeBlend * Params.AirbrakeDragScale * DynamicPressureArea * ParasiticCoefficient;
		const double Drag = BaseDrag + AirbrakeDrag;
		const FGTVec3 LiftDirection = (BodyUp - AirDirection * BodyUp.Dot(AirDirection)).GetSafeNormal(1.e-8, Up);
		const FGTVec3 SideDirection = (BodySide - AirDirection * BodySide.Dot(AirDirection)).GetSafeNormal();
		Force += LiftDirection * Lift - AirDirection * Drag - SideDirection * (DynamicPressureArea * 0.6 * Sideslip);
		LastLoadFactor = Lift / (Mass * GT::Gravity);
		LastAngleOfAttack = AngleOfAttack;
		LastStall = Stall;

		// Coordinated flight: the nose follows the actual track and bank curves the flight path toward the
		// commanded track, instead of yawing the nose 90 degrees into a sideslip stall.
		const FGTVec3 Track = HorizonDirection(Up, VelocityMps, Forward);
		const FGTVec3 CommandTrack = HorizonDirection(Up, Command, Track);
		const double HeadingError = std::atan2(Track.Cross(CommandTrack).Dot(Up), Track.Dot(CommandTrack));
		double BankLimit = Params.MaxBankRadians;
		if (Params.bLiftLimitedBank)
		{
			// The bank the wing can hold: 1 / cos(bank) <= usable lift over weight (90 percent of the lift-coefficient limit).
			const double UsableLift = WingPressureArea * MaxLiftCoefficient * 0.9;
			const double CosHold = Mass * GT::Gravity / std::max(1.0, UsableLift);
			BankLimit = std::min(BankLimit, CosHold >= 1.0 ? 0.0 : std::acos(CosHold));
		}
		const double Bank = std::min(std::fabs(HeadingError) * Params.BankPerHeadingError, BankLimit) * Flying;
		const FGTVec3 TurnSide = HorizonDirection(Up, CommandTrack - Track * CommandTrack.Dot(Track), Up.Cross(Track));
		const double Climb = GT::Clamp(Command.Dot(Up) + (Command - VelocityMps).Dot(Up) * 0.5,
			-Params.MaxClimbRate, Params.MaxClimbRate);
		// Unload and lower the nose when slow, rather than trying to hold altitude in a deep stall.
		const double RecoveryPath = GT::Clamp(std::atan2(VelocityMps.Dot(Up),
			std::max(1.0, Horizontal(VelocityMps, Up).Size())), -0.65, -0.1);
		double CommandedPath = std::asin(GT::Clamp(Climb / std::max(15.0, ForwardSpeed), -Params.MaxFlightPathRadians, Params.MaxFlightPathRadians));
		if (Params.MaxPathLeadRadians > 0.0 && Speed > 1.0)
		{
			// The nose may lead the actual flight path by only the angle of attack the wing can use; the path then follows by lift (see MaxPathLeadRadians).
			const double CurrentPath = std::asin(GT::Clamp(VelocityMps.Dot(Up) / Speed, -1.0, 1.0));
			// The longer lead down applies only as the wing banks (share sin^2 of the bank): wings level, a nose far below the path is a large negative angle of attack (a stall); in a hard
			// bank the lift vector is sideways and the vertical lead loads the wing little.
			const double BankSin = BodySide.Dot(Up);
			const double LeadDown = Params.MaxPathLeadDownRadians > 0.0
				? Params.MaxPathLeadRadians + (Params.MaxPathLeadDownRadians - Params.MaxPathLeadRadians) * BankSin * BankSin
				: Params.MaxPathLeadRadians;
			CommandedPath = GT::Clamp(CommandedPath, CurrentPath - LeadDown, CurrentPath + Params.MaxPathLeadRadians);
		}
		const double FlightPath = GT::Lerp(RecoveryPath, CommandedPath, Flying);
		const FGTVec3 PathDirection = Track * std::cos(FlightPath) + Up * std::sin(FlightPath);
		const FGTVec3 BankedUp = Up * std::cos(Bank) + TurnSide * std::sin(Bank);
		const FGTVec3 WingUp = (BankedUp - PathDirection * BankedUp.Dot(PathDirection)).GetSafeNormal(1.e-8, Up);
		// Trim angle of attack for the lift a banked, climbing turn needs (load factor 1/cos(bank)).
		const double RequiredLift = Mass * GT::Gravity * (std::cos(FlightPath) / std::cos(Bank) + PullShare * Params.PullExtraLoadFactor);
		const double TrimAlpha = GT::Clamp((RequiredLift / std::max(20.0 * Params.WingAreaM2 / 0.65,
			WingPressureArea) - LiftAtZeroAlpha) / LiftSlope, -0.1, 0.22) * Flying;
		// [Gemini GEM-FLIGHT] Bounded aerodynamic rudder yaw: +-MaxRudderYawRateRps scaled by airspeed effectiveness and bank projection (no zero-speed/instant yaw).
		const double RudderCmd = GT::Clamp(RudderYaw, -1.0, 1.0);
		double RudderNoseYaw = 0.0;
		if (bPowered && Params.MaxRudderYawRateRps > 0.0 && std::fabs(RudderCmd) > 1.e-6 && Flying > 0.0)
		{
			const double RefSpeed = Params.CruiseSpeedMps > 0.0 ? Params.CruiseSpeedMps : std::max(1.0, RecoverySpeed);
			const double AirspeedEff = GT::Clamp(ForwardSpeed / RefSpeed, 0.3, 1.0) * Flying;
			const double RudderBankScale = std::max(0.15, std::cos(Bank));
			RudderDeltaYaw = RudderCmd * Params.MaxRudderYawRateRps * AirspeedEff * RudderBankScale * StepSeconds;
			RudderNoseYaw = RudderCmd * 0.05 * AirspeedEff * RudderBankScale;
		}
		FGTVec3 Nose = PathDirection * std::cos(TrimAlpha) + WingUp * std::sin(TrimAlpha);
		if (std::fabs(RudderNoseYaw) > 1.e-6)
		{
			Nose = FGTQuat(Up, -RudderNoseYaw).RotateVector(Nose);
		}
		DesiredAttitude = FGTQuat::MakeFromXZ(Nose, WingUp);
		// [Gemini GEM-FLIGHT] Punchy boost thrust: raise velocity P-gain (0.8 -> 2.0) and scale peak thrust by BoostThrustScale when boosting above cruise.
		const bool bBoostThrust = Params.CruiseSpeedMps > 0.0 && TargetSpeed > Params.CruiseSpeedMps + 2.0 && TargetSpeed > ForwardSpeed;
		const double SpeedGain = bBoostThrust ? 2.0 : 0.8;
		const double PeakThrust = Mass * GT::Gravity * Params.MaxThrustToWeight * (bBoostThrust ? std::max(1.0, Params.BoostThrustScale) * ((Params.HyperSpeedMps > 0.0 && ForwardSpeed > Params.HyperSpeedMps) ? std::max(1.0, Params.HyperThrustScale) : 1.0) : 1.0);
		DesiredThrust = GT::Clamp(BaseDrag + Mass * GT::Gravity * std::sin(FlightPath) + (TargetSpeed - ForwardSpeed) * Mass * SpeedGain,
			0.0, PeakThrust);
		DesiredThrust = GT::Lerp(Mass * GT::Gravity * Params.MaxThrustToWeight, DesiredThrust, Flying);
	}
	else
	{
		const FGTVec3 Drag = -VelocityMps * (0.5 * Density * Params.DragAreaM2 * Speed);
		Force += Drag;
		const FGTVec3 Acceleration = (Command - VelocityMps) * Params.VelocityResponse;
		const double Vertical = GT::Clamp(Acceleration.Dot(Up), -Params.MaxDescentAccel, Params.MaxClimbAccel);
		const double LateralLimit = Params.MaxLateralAccel * GT::Lerp(1.0, Params.MultirotorBoostAccelScale, GT::Clamp(MultirotorBoost, 0.0, 1.0));
		const FGTVec3 Lateral = Horizontal(Acceleration, Up).GetClampedToMaxSize(LateralLimit);
		const FGTVec3 RequiredForce = (Lateral + Up * (GT::Gravity + Vertical)) * Mass - Drag;
		const FGTVec3 DesiredUp = RequiredForce.GetSafeNormal(1.e-8, Up);
		const FGTVec3 CurrentHeading = HorizonDirection(Up, Forward, Attitude.GetSideVector().Cross(Up));
		const FGTVec3 Heading = HorizonDirection(Up, HeadingHint.IsNearlyZero() ? Horizontal(Command, Up) : HeadingHint, CurrentHeading);
		DesiredAttitude = FGTQuat::MakeFromZX(DesiredUp, Heading);
		DesiredThrust = GT::Clamp(RequiredForce.Dot(BodyUp), 0.0, Mass * GT::Gravity * Params.MaxThrustToWeight);
		LastLoadFactor = 1.0;
	}
	LastControlAuthority = ControlAuthority;

	if (!bPowered) { DesiredThrust = 0.0; }
	ThrustNewtons += (DesiredThrust - ThrustNewtons) * (1.0 - std::exp(-StepSeconds / Params.ThrustLagSeconds));
	Force += (bWing ? Forward : BodyUp) * ThrustNewtons;
	VelocityMps += Force * (StepSeconds / Mass);
	// [Gemini GEM-FLIGHT] Apply bounded aerodynamic rudder rotation to horizontal velocity heading (CW around Up for +RudderYaw).
	if (std::fabs(RudderDeltaYaw) > 1.e-9)
	{
		const FGTQuat RudderRot(Up, -RudderDeltaYaw);
		const double Vz = VelocityMps.Dot(Up);
		const FGTVec3 HorizVel = Horizontal(VelocityMps, Up);
		VelocityMps = RudderRot.RotateVector(HorizVel) + Up * Vz;
	}
	PositionM += VelocityMps * StepSeconds;

	// Torque acts in body space; gyroscopic coupling preserves angular momentum.
	const FGTVec3 RotationError = RotationVector(Attitude.Inverse() * DesiredAttitude);
	// Damping alone makes the attitude trail a turning target (lag = damping * rate / stiffness), which in a banked turn
	// cancels the trim angle of attack. Following the target's own rotation rate removes that steady lag.
	FGTVec3 TargetRate;
	if (bWing && Params.bFollowTargetRate)
	{
		if (bHasDesiredAttitude)
		{
			const FGTVec3 DesiredFrameRate = RotationVector(LastDesiredAttitude.Inverse() * DesiredAttitude) / StepSeconds;
			TargetRate = Attitude.UnrotateVector(LastDesiredAttitude.RotateVector(DesiredFrameRate)).GetClampedToMaxSize(Params.MaxAngularRate);
		}
		LastDesiredAttitude = DesiredAttitude;
		bHasDesiredAttitude = true;
	}
	const FGTVec3 Inertia = Params.InertiaKgM2;
	const FGTVec3 DesiredAngularAcceleration = bPowered
		? RotationError * (Params.AttitudeStiffness * ControlAuthority) - (AngularVelocity - TargetRate) * Params.AttitudeDamping
		: -AngularVelocity * 0.3;
	const FGTVec3 Torque = ComponentMul(Inertia, DesiredAngularAcceleration).GetClampedToMaxSize(Params.MaxTorqueNm);
	const FGTVec3 Gyroscopic = AngularVelocity.Cross(ComponentMul(Inertia, AngularVelocity));
	AngularVelocity += ComponentDiv(Torque - Gyroscopic, Inertia) * StepSeconds;
	if (bWing) { AngularVelocity = AngularVelocity.GetClampedToMaxSize(Params.MaxAngularRate); }
	const double AngularSpeed = AngularVelocity.Size();
	if (AngularSpeed > 1.e-8)
	{
		Attitude = (Attitude * FGTQuat(AngularVelocity / AngularSpeed, AngularSpeed * StepSeconds)).GetNormalized();
	}
	SimulatedSeconds += StepSeconds;
	return !PositionM.ContainsNaN() && !VelocityMps.ContainsNaN() && !AngularVelocity.ContainsNaN()
		&& Attitude.IsNormalized() && GT::IsFinite(ThrustNewtons);
}

void FGTFlightModel::StopAt(const FGTVec3& Location)
{
	PositionM = PreviousPositionM = Location;
	VelocityMps = AngularVelocity = FGTVec3();
	PreviousAttitude = Attitude;
	bHasDesiredAttitude = false;
}
