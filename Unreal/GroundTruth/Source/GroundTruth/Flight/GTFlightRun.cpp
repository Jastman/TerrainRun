#include "Flight/GTFlightRun.h"
#include "Arcade/GTArcadeCeiling.h"
#include "Arcade/GTArcadeMach.h"

#include <limits>

namespace
{
	const double NaNValue = std::numeric_limits<double>::quiet_NaN();
}

FGTFlightFrame FGTFlightRun::MakeFrame() const
{
	FGTFlightFrame Frame;
	Frame.VelocityMps = Model.VelocityMps;
	Frame.AltitudeM = Model.PositionM.Z;
	double G = 0.0;
	if (Ground && Ground->GetGroundHeightM(Model.PositionM.X, Model.PositionM.Y, G))
	{
		Frame.bGroundKnown = true;
		Frame.GroundAltitudeM = G;
	}
	return Frame;
}

void FGTFlightRun::Start(const FGTMissionSpec& InMission, const IGTGroundQuery* InGround, const IGTFloorQuery* InFloor, uint32_t Seed, bool bGhost,
	const FGTAircraftSpec* SpecOverride)
{
	Mission = InMission;
	Spec = SpecOverride ? SpecOverride : &GTGetAircraftSpec(Mission.Aircraft);
	Ground = InGround;
	Floor = InFloor;
	TickIndex = 0;
	Accumulator = 0.0;
	Contacts = 0;
	DistanceFlownM = 0.0;
	CheckpointsPassed = 0;
	ClockLimitSeconds = Mission.ClockSeconds;
	LastCheckpointSeconds = -1.0;
	LastCheckpointBonusSeconds = 0.0;
	LastVerticalCommandMps = std::numeric_limits<double>::quiet_NaN();
	bContactThisTick = false;
	bWallContactThisTick = false;
	bCrashThisTick = false;
	ImpactWarning = FGTImpactWarning();
	Crash = FGTCrashInfo();
	bDowned = false;
	CrashCount = 0;
	WarningTicks = 0;
	Boost.Reset(Mission.BoostSecondsOverride > 0.0 ? Mission.BoostSecondsOverride : Spec->BoostSeconds,
		Mission.BoostRefillSecondsOverride > 0.0 ? Mission.BoostRefillSecondsOverride : Spec->BoostRefillSeconds);
	CorridorStats = FGTCorridorStats();
	Skim.Reset();
	PowerUps.Reset(Mission.PowerUps);
	Cues.Reset();
	if (Corridor && Corridor->IsValid()) { Cues.Config = Corridor->Assist; Cues.MinSpeedForCuesMps = Spec->IsFixedWing() ? Spec->MinSpeedMps : 6.0; }
	Outcome = EGTRunOutcome::None;
	AssistOut = FGTAssistOutput();

	double GroundM = 0.0;
	const bool bGroundKnown = Ground && Ground->GetGroundHeightM(Mission.StartEastM, Mission.StartNorthM, GroundM);
	const double StartAgl = Mission.StartAglM > 0.0 ? Mission.StartAglM : Spec->StartAglM;
	const double StartAlt = (bGroundKnown ? GroundM : 0.0) + StartAgl;
	const double Heading = Mission.StartHeadingRadians;
	const FGTVec3 Dir(std::sin(Heading), std::cos(Heading), 0.0);
	double StartSpeed = Mission.StartSpeedMps;
	if (Spec->IsFixedWing() && StartSpeed <= 0.0) { StartSpeed = Spec->CruiseSpeedMps; }
	if (!Spec->IsFixedWing()) { StartSpeed = 0.0; }

	Model = FGTFlightModel();
	Model.HeadingHint = Spec->IsFixedWing() ? FGTVec3() : Dir;
	Model.Initialize(FGTVec3(Mission.StartEastM, Mission.StartNorthM, StartAlt), Dir * StartSpeed, FGTVec3::Up(), Spec->Kind, Spec->EffectiveParams());
	Pilot.Reset(*Spec, Heading, StartAlt, StartSpeed);
	AssistMode = GTResolveAssistMode(Mission, *Spec);
	Assist.Reset(*Spec, StartAgl, AssistMode);
	GateTracker.Reset(Mission.Gates);
	CloseHidden.Reset();
	Exposure.Reset(Mission.Lock);
	Recorder.Reset(GTAircraftName(Mission.Aircraft), Mission.MissionId, Seed, Mission.TrackSampleIntervalTicks, bGhost);
	Radar = GTSampleRadar(Floor, Model.PositionM.X, Model.PositionM.Y, Model.PositionM.Z);
	Phase = EPhase::Running;
	Recorder.OnTick(0, MakeSample(false));
}

FGTTrackSample FGTFlightRun::MakeSample(bool bContact) const
{
	FGTTrackSample S;
	S.TimeSeconds = GetElapsedSeconds();
	S.EastM = Model.PositionM.X;
	S.NorthM = Model.PositionM.Y;
	S.AltitudeM = Model.PositionM.Z;
	S.MarginM = Radar.MarginM;
	if (Radar.bSeen) { S.Flags |= GTTrackFlags::Seen; }
	if (Radar.bFloorKnown) { S.Flags |= GTTrackFlags::FloorKnown; }
	if (Exposure.bLocked) { S.Flags |= GTTrackFlags::Locked; }
	if (bContact || bCrashThisTick) { S.Flags |= GTTrackFlags::Contact; }
	if (Corridor && Corridor->IsValid())
	{
		const FGTWallCueState& W = Cues.GetState();
		if (W.Worst >= EGTWallCue::Warning) { S.Flags |= GTTrackWallFlags::Warning; }
		if (W.Worst >= EGTWallCue::Alert) { S.Flags |= GTTrackWallFlags::Alert; }
		if (W.Worst == EGTWallCue::NearMiss) { S.Flags |= GTTrackWallFlags::NearMiss; }
		if (bWallContactThisTick) { S.Flags |= GTTrackWallFlags::WallContact; }
	}
	return S;
}

void FGTFlightRun::Advance(double FrameSeconds, const FGTPilotInput& HeldInput)
{
	struct FHeld final : IGTInputSource
	{
		FGTPilotInput Input;
		FGTPilotInput GetInput(const FGTFlightRun&) override { return Input; }
	} Held;
	Held.Input = HeldInput;
	Advance(FrameSeconds, Held);
}

void FGTFlightRun::Advance(double FrameSeconds, IGTInputSource& Source)
{
	if (Phase != EPhase::Running) { return; }
	if (!GT::IsFinite(FrameSeconds) || FrameSeconds < 0.0) { return; }
	Accumulator += FrameSeconds;
	int Ticks = 0;
	while (Phase == EPhase::Running && Accumulator + 1.e-10 >= StepSeconds && Ticks < MaxTicksPerAdvance)
	{
		StepTick(Source.GetInput(*this));
		Accumulator -= StepSeconds;
		++Ticks;
	}
	if (Accumulator < 0.0) { Accumulator = 0.0; }
}

void FGTFlightRun::StepTick(const FGTPilotInput& Input)
{
	if (Phase != EPhase::Running) { return; }
	if (bDowned) { ++TickIndex; return; }   // the clock runs, the aircraft waits for its respawn
	const FGTVec3 Up = FGTVec3::Up();
	const FGTVec3 PreviousPosition = Model.PositionM;

	// 1. Height assist: steers the vertical command only. Hug: the assist owns the vertical rate. Guard: the pilot owns it and the guard
	// only raises it while the aircraft is under the assist minimum (or would be, inside the look-ahead).
	double AssistVertical = NaNValue;
	double GuardVertical = NaNValue;
	AssistOut = FGTAssistOutput();
	if (AssistMode != EGTAssistMode::Off && Ground)
	{
		AssistOut = Assist.Update(StepSeconds, Model.PositionM, Model.VelocityMps, Input.Climb, *Ground);
		if (AssistOut.bGroundKnown)
		{
			if (AssistMode == EGTAssistMode::Hug) { AssistVertical = AssistOut.VerticalMps; }
			else if (AssistOut.bGuardActive) { GuardVertical = AssistOut.VerticalMps; }
		}
	}

	// 1b. Light pull-up (off by default): while a TERRAIN impact is predicted within the last 0.6 s of the warning, ask for a climb (the same path
	// as the ground guard: within the climb limit, never touching throttle or heading). A wall gets no pull-up.
	if (Mission.bLightPullUp && Mission.bCrashOnImpact && ImpactWarning.bActive && !ImpactWarning.bWall && ImpactWarning.TimeToImpactSeconds < 0.4 * Spec->ImpactWarnSeconds + 0.3)
	{
		const double Pull = 0.7 * Spec->AssistClimbMps();
		if (!GT::IsFinite(GuardVertical) || GuardVertical < Pull) { GuardVertical = Pull; }
	}

	// 1c. ARCADE terrain skim (Arcade/GTArcadeSkim.h): the closest of the height above the real ground and the nearest corridor wall; never in the launch grace period or Free Fly.
	if (Mission.bSkim)
	{
		double Agl = 0.0;
		const bool bAgl = GetAglM(Agl);
		bool bWall = false;
		double WallM = 0.0;
		if (Corridor && Corridor->IsValid())
		{
			const FGTWallCueState& W = Cues.GetState();
			if (W.bValid) { bWall = true; WallM = std::min(W.LeftClearanceM, W.RightClearanceM); }
		}
		const bool bSkimOn = !Mission.bFreeFly && GetElapsedSeconds() >= GTArcade::Skim::kGraceSeconds;
		Skim.Tick(StepSeconds, GTArcade::Skim::Effect(GTArcade::Skim::ProximityM(bAgl, Agl, bWall, WallM)), bSkimOn);
	}
	GateTracker.SkimMultiplier = Skim.Multiplier();
	GateTracker.RadiusScale = PowerUps.WideScale();
	GateTracker.BonusMultiplier = PowerUps.Multiplier();   // ARCADE power-up DOUBLE (1 when none)
	Pilot.SpeedScale = Skim.SpeedScale();
	Boost.RefillRateScale = Skim.RechargeScale();

	// 2. Pilot input to flight command, then one fixed physics step.
	FGTVec3 HeadingHint;
	const FGTFlightFrame Frame = MakeFrame();
	FGTPilotInput Gated = Input;
	double MultirotorBoost = 0.0;
	if (Spec->IsFixedWing() && Input.bAbsoluteThrottle) { Gated.Forward = Boost.Step(StepSeconds, Input.Forward); }
	else if (Spec->HasMultirotorBoost())
	{
		// Boost modifies horizontal stick travel, never commands movement by itself.
		const bool bMoving = GT::Square(Input.Forward) + GT::Square(Input.Right) > GT::Square(0.02);
		MultirotorBoost = Boost.Step(StepSeconds, Input.bMultirotorBoost && bMoving ? 1.0 : 0.0);
		Pilot.SpeedScale *= GT::Lerp(1.0, Spec->BoostSpeedMps / Spec->MaxSpeedMps, MultirotorBoost);
	}
	else { Boost.Intensity = 0.0; }
	const FGTVec3 Command = Pilot.Update(StepSeconds, Gated, Frame, AssistVertical, HeadingHint, GuardVertical);
	FGTVec3 ScaledCommand = Command;
	if (Spec->bScaleVerticalByBank)
	{
		// Roll angle about the nose: the body side axis tips out of the horizon by the bank.
		const double Bank = std::asin(GT::Clamp(Model.Attitude.GetSideVector().Z, -1.0, 1.0));
		// Only the climb is cut by bank (2026-11-28, Jake: "dont let me pitch the halcyon down enough" in the Lauterbrunnen turns): a banked
		// jet drops its nose easily, so the dive keeps the full stick.
		if (ScaledCommand.Z > 0.0) { ScaledCommand.Z *= std::max(0.25, std::cos(Bank)); }
		// Energy management: no climb is asked for while the aircraft is slow; the allowance returns by half way to cruise.
		if (ScaledCommand.Z > 0.0)
		{
			const double Margin = (Model.VelocityMps.Size() - Spec->MinSpeedMps) / std::max(1.0, 0.5 * (Spec->CruiseSpeedMps - Spec->MinSpeedMps));
			ScaledCommand.Z *= GT::Clamp(Margin, 0.0, 1.0);
		}
	}
	if (Spec->MaxVerticalAccelMps2 > 0.0 && Spec->IsFixedWing())
	{
		// 2026-11-28: the bank scaling above cut the vertical command as fast as the jet rolls (80 m/s to 20 m/s in a quarter second),
		// a full load-factor push on every hard roll while climbing. The final command changes no faster than the climb stick may.
		if (GT::IsFinite(LastVerticalCommandMps))
		{
			double AccelUp = Spec->MaxVerticalAccelMps2, AccelDown = Spec->MaxVerticalAccelMps2;
			if (Spec->bLiftLimitedVerticalAccel)
			{
				// 2026-11-29: the wing bends the flight path only as fast as its lift allows. Its load factor is about (speed / stall speed)^2; a pull-up may use 70 percent of that
				// minus what the bank already needs (1 / cos bank). A dive-to-climb reversal at 20 m/s used to swing the nose up 90 degrees in 1.3 s with the path lagging: an angle
				// of attack of 44 degrees, a stall; and a pull-out in a banked turn slipped sideways. A push-over is gravity plus a little negative lift, so it is bounded far less.
				const double StallSpeed = std::max(1.0, Model.GetStallSpeedMps());
				const double Ratio = Model.VelocityMps.Size() / StallSpeed;
				const double BankRadians = std::asin(GT::Clamp(Model.Attitude.GetSideVector().Z, -1.0, 1.0));
				const double BankLoad = 1.0 / std::max(0.5, std::cos(BankRadians));
				AccelUp = GT::Clamp((0.7 * Ratio * Ratio - BankLoad) * GT::Gravity, 3.0, AccelUp);
				AccelDown = GT::Clamp((1.0 + 0.35 * Ratio * Ratio) * GT::Gravity, 12.0, AccelDown);
			}
			const double MaxStep = (ScaledCommand.Z > LastVerticalCommandMps ? AccelUp : AccelDown) * StepSeconds;
			ScaledCommand.Z = LastVerticalCommandMps + GT::Clamp(ScaledCommand.Z - LastVerticalCommandMps, -MaxStep, MaxStep);
		}
		LastVerticalCommandMps = ScaledCommand.Z;
	}
	Model.HeadingHint = HeadingHint;
	// [Gemini GEM-FLIGHT] Pass structured flight demand carrying bounded rudder yaw alongside velocity command.
	FGTFlightDemand Demand = Pilot.MakeDemand(ScaledCommand);
	Demand.MultirotorBoost = MultirotorBoost;
	const bool bOk = Model.Step(Demand, Up, true);
	if (Spec->TopMach > 0.0)
	{
		const double Cap = GTArcade::MachCapMps(Spec->TopMach, Model.PositionM.Z) * GTArcade::CeilingSpeedScale(Model.PositionM.Z);
		const double V = Model.VelocityMps.Size();
		if (V > Cap) { Model.VelocityMps = Model.VelocityMps * (Cap / V); }
		// ANTIPODE's ceiling (Arcade/GTArcadeCeiling.h): thrust and lift thin out above 120,000 ft, a climb bleeds off, and 275,000 ft is a hard cap.
		const double NewVertical = GTArcade::CeilingVerticalSpeed(Model.PositionM.Z, Model.VelocityMps.Z, StepSeconds);
		if (NewVertical != Model.VelocityMps.Z) { Model.VelocityMps.Z = NewVertical; }
		const double CapM = GTArcade::FeetToMetres(GTArcade::kHardCapFt);
		if (Model.PositionM.Z > CapM) { Model.PositionM.Z = CapM; }
	}
	++TickIndex;
	if (!bOk) { Finish(EGTRunOutcome::Faulted); return; }
	DistanceFlownM += (Model.PositionM - PreviousPosition).Size();

	// 3. Crash (Mission.bCrashOnImpact): the hull hits the ground raster or a corridor wall and the run ends there. A multirotor that touches down
	// gently (under Spec.CrashMinSpeedMps) settles instead, as before.
	bContactThisTick = false;
	bWallContactThisTick = false;
	if (Mission.bCrashOnImpact && Model.VelocityMps.Size() >= Spec->CrashMinSpeedMps)
	{
		const double Hull = Spec->GetHullRadiusM();
		if (HullHitsTerrain(Model.PositionM, Hull)) { HandleCrash(false, 0); return; }
		if (Corridor && Corridor->IsValid())
		{
			const FGTCorridor::FQuery Q = Corridor->Query(Model.PositionM.X, Model.PositionM.Y);
			const FGTWallContact Hit = GTDetectWallContact(Q, Model.PositionM.Z, Hull);
			if (Hit.bContact) { HandleCrash(true, Hit.Side); return; }
		}
	}

	// 3a. Ground contact: arcade recovery, never a teleport along the route.
	double GroundM = 0.0;
	if (Ground && Ground->GetGroundHeightM(Model.PositionM.X, Model.PositionM.Y, GroundM)
		&& Model.PositionM.Z - GroundM < Spec->ContactClearanceM)
	{
		HandleContact(GroundM);
	}

	// 3b. Corridor wall contact: a bounce, never a teleport (see HandleWallContact).
	bWallContactThisTick = false;
	FGTWallContact WallContact;
	if (Corridor && Corridor->IsValid())
	{
		const FGTCorridor::FQuery Q = Corridor->Query(Model.PositionM.X, Model.PositionM.Y);
		WallContact = GTDetectWallContact(Q, Model.PositionM.Z, Spec->ContactClearanceM);
		if (WallContact.bContact) { HandleWallContact(WallContact); bWallContactThisTick = true; bContactThisTick = true; }
	}

	if (TickIndex % 6 == 0) { UpdateImpactWarning(); }

	// 4. Radar margin, exposure and lock timer at the post-step position.
	Radar = GTSampleRadar(Floor, Model.PositionM.X, Model.PositionM.Y, Model.PositionM.Z);
	const bool bNewLock = Exposure.Tick(StepSeconds, Radar);
	UpdateCorridorCues(bWallContactThisTick, WallContact.Side);
	// 4b. Gates (optional; the segment test so a fast aircraft cannot skip one) and close and hidden.
	GateTracker.Tick(Mission.Gates, PreviousPosition, Model.PositionM, GetElapsedSeconds(), Radar.bSeen);
	if (!Mission.PowerUps.empty())
	{
		// ARCADE power-ups (Arcade/GTArcadePowerUps.h): only the boost bar and the score, never the flight model.
		PowerUps.Tick(Mission.PowerUps, PreviousPosition, Model.PositionM, StepSeconds, GetElapsedSeconds());
		if (PowerUps.TakeBoostRefill()) { Boost.Energy = 1.0; Boost.bLocked = false; }
		GateTracker.AddBonusPoints(PowerUps.TakeCashPoints());
	}
	{
		double NearestWall = std::numeric_limits<double>::infinity();
		if (Corridor && Corridor->IsValid())
		{
			const FGTWallCueState& W = Cues.GetState();
			if (W.bValid) { NearestWall = std::min(W.LeftSeconds, W.RightSeconds); }
		}
		const bool bHidden = Radar.bFloorKnown && !Radar.bSeen;
		const bool bLockBuilding = Radar.bSeen || Exposure.LockTimerSeconds > 0.0;
		const double CeilingClose = GTCloseHiddenConstants::CloseSeconds * Spec->AssistClimbMps();
		CloseHidden.Tick(StepSeconds, NearestWall, Radar.bFloorKnown, Radar.HiddenMarginM, CeilingClose, bHidden, bLockBuilding, bContactThisTick);
	}
	Recorder.OnTick(TickIndex, MakeSample(bContactThisTick));
	if (bNewLock) { Finish(EGTRunOutcome::Locked); return; }

	// 5. Goal (segment test so a fast aircraft cannot skip the radius between ticks) and clock.
	{
		const double Dx = Model.PositionM.X - PreviousPosition.X;
		const double Dy = Model.PositionM.Y - PreviousPosition.Y;
		const double Len2 = Dx * Dx + Dy * Dy;
		double T = 0.0;
		if (Len2 > 1.e-12)
		{
			T = GT::Clamp(((Mission.GoalEastM - PreviousPosition.X) * Dx + (Mission.GoalNorthM - PreviousPosition.Y) * Dy) / Len2, 0.0, 1.0);
		}
		const double Cx = PreviousPosition.X + Dx * T - Mission.GoalEastM;
		const double Cy = PreviousPosition.Y + Dy * T - Mission.GoalNorthM;
		// ARCADE checkpoints (FGTMissionSpec::Checkpoints): the next one, with the same segment test; it pays its time bonus into the countdown clock. The goal counts only
		// after the last one (IsGoalArmed: always true without checkpoints, so the booth's missions are unchanged).
		if (CheckpointsPassed < GetCheckpointCount())
		{
			const FGTCheckpoint& Next = Mission.Checkpoints[static_cast<size_t>(CheckpointsPassed)];
			const double Tc = Len2 > 1.e-12 ? GT::Clamp(((Next.EastM - PreviousPosition.X) * Dx + (Next.NorthM - PreviousPosition.Y) * Dy) / Len2, 0.0, 1.0) : 0.0;
			const double Px = PreviousPosition.X + Dx * Tc - Next.EastM;
			const double Py = PreviousPosition.Y + Dy * Tc - Next.NorthM;
			if (Next.RadiusM > 0.0 && Px * Px + Py * Py <= Next.RadiusM * Next.RadiusM)
			{
				++CheckpointsPassed;
				if (Mission.ClockSeconds > 0.0) { ClockLimitSeconds += std::max(0.0, Next.BonusSeconds); }
				LastCheckpointSeconds = GetElapsedSeconds();
				LastCheckpointBonusSeconds = Next.BonusSeconds;
			}
		}
		if (IsGoalArmed() && Mission.GoalRadiusM > 0.0 && Cx * Cx + Cy * Cy <= Mission.GoalRadiusM * Mission.GoalRadiusM) { Finish(EGTRunOutcome::Complete); return; }
	}
	if (Mission.ClockSeconds > 0.0 && GetElapsedSeconds() >= ClockLimitSeconds) { Finish(EGTRunOutcome::TimedOut); return; }
	if (Mission.RunLimitSeconds > 0.0 && GetElapsedSeconds() >= Mission.RunLimitSeconds) { Finish(EGTRunOutcome::TimedOut); }
}

bool FGTFlightRun::HullHitsTerrain(const FGTVec3& P, double R) const
{
	if (!Ground) { return false; }
	double G = 0.0;
	// The sphere's lowest point is R under its centre; at a lateral offset of 0.7 R it is 0.714 R under it. A cliff face or a ridge beside the aircraft
	// is caught by the four side probes, not only the point under the centre.
	if (Ground->GetGroundHeightM(P.X, P.Y, G) && G > P.Z - R) { return true; }
	const double D = 0.7 * R;
	const double Low = P.Z - 0.714 * R;
	const double Offsets[4][2] = {{D, 0.0}, {-D, 0.0}, {0.0, D}, {0.0, -D}};
	for (const auto& O : Offsets)
	{
		if (Ground->GetGroundHeightM(P.X + O[0], P.Y + O[1], G) && G > Low) { return true; }
	}
	return false;
}

void FGTFlightRun::UpdateImpactWarning()
{
	ImpactWarning = FGTImpactWarning();
	const double Speed = Model.VelocityMps.Size();
	if (!Ground || Speed < 1.0) { return; }
	const double Hull = Spec->GetHullRadiusM();
	const double Warn = std::max(0.1, Spec->ImpactWarnSeconds);
	// [Gemini GEM-FLIGHT] Finer 0.05 s march step (prevents skipping narrow canyon ridges at jet speeds) and always covers Spec->ImpactWarnSeconds.
	const double Horizon = std::max(Warn, std::min(3.0, 2.0 * Warn));
	constexpr double Step = 0.05;
	for (double T = Step; T <= Horizon + 1.e-9; T += Step)
	{
		const FGTVec3 P = Model.PositionM + Model.VelocityMps * T;
		bool bWall = false;
		bool bHit = HullHitsTerrain(P, Hull);
		if (!bHit && Corridor && Corridor->IsValid())
		{
			const FGTCorridor::FQuery Q = Corridor->Query(P.X, P.Y);
			bHit = bWall = GTDetectWallContact(Q, P.Z, Hull).bContact;
		}
		if (!bHit) { continue; }
		ImpactWarning.TimeToImpactSeconds = T;
		ImpactWarning.bWall = bWall;
		ImpactWarning.bActive = T <= Warn;
		ImpactWarning.Intensity = ImpactWarning.bActive ? GT::Clamp(1.0 - T / Warn, 0.0, 1.0) : 0.0;
		ImpactWarning.ImpactEastM = P.X; ImpactWarning.ImpactNorthM = P.Y; ImpactWarning.ImpactAltitudeM = P.Z;
		break;
	}
	if (ImpactWarning.bActive) { WarningTicks += 6; }
}

void FGTFlightRun::HandleCrash(bool bWall, int WallSide)
{
	++Contacts;
	bContactThisTick = true;
	bCrashThisTick = true;
	bWallContactThisTick = bWall;
	Crash.bCrashed = true;
	Crash.bWall = bWall;
	Crash.EastM = Model.PositionM.X; Crash.NorthM = Model.PositionM.Y; Crash.AltitudeM = Model.PositionM.Z;
	double G = 0.0;
	Crash.AglM = Ground && Ground->GetGroundHeightM(Model.PositionM.X, Model.PositionM.Y, G) ? Model.PositionM.Z - G : 0.0;
	Crash.SpeedMps = Model.VelocityMps.Size();
	Crash.TimeSeconds = GetElapsedSeconds();
	ImpactWarning = FGTImpactWarning();
	if (bWall) { UpdateCorridorCues(true, WallSide); }
	Radar = GTSampleRadar(Floor, Model.PositionM.X, Model.PositionM.Y, Model.PositionM.Z);
	++CrashCount;
	if (bRespawnOnCrash) { bDowned = true; Model.VelocityMps = FGTVec3(); return; }   // Versus lives: frozen where it hit until Respawn()
	Finish(EGTRunOutcome::Crashed);
}

void FGTFlightRun::Respawn(const FGTVec3& Pos, const FGTVec3& Forward, double SpeedMps)
{
	if (Phase != EPhase::Running || !Spec) { return; }
	FGTVec3 Dir(Forward.X, Forward.Y, 0.0);
	Dir = Dir.GetSafeNormal(1.e-9, FGTVec3(0.0, 1.0, 0.0));
	const double Heading = std::atan2(Dir.X, Dir.Y);
	const double Speed = Spec->IsFixedWing() ? std::max(SpeedMps, Spec->MinSpeedMps) : 0.0;
	Model = FGTFlightModel();
	Model.HeadingHint = Spec->IsFixedWing() ? FGTVec3() : Dir;
	Model.Initialize(Pos, Dir * Speed, FGTVec3::Up(), Spec->Kind, Spec->EffectiveParams());
	double GroundM = 0.0;
	const double Agl = Ground && Ground->GetGroundHeightM(Pos.X, Pos.Y, GroundM) ? Pos.Z - GroundM : Spec->StartAglM;
	Pilot.Reset(*Spec, Heading, Pos.Z, Speed);
	Assist.Reset(*Spec, Agl, AssistMode);
	AssistOut = FGTAssistOutput();
	Crash = FGTCrashInfo();
	ImpactWarning = FGTImpactWarning();
	WarningTicks = 0;
	bContactThisTick = false;
	bWallContactThisTick = false;
	bCrashThisTick = false;
	LastVerticalCommandMps = std::numeric_limits<double>::quiet_NaN();
	bDowned = false;
}

void FGTFlightRun::ExternalCrash(const FGTVec3& At, bool bWall)
{
	if (Phase != EPhase::Running) { return; }
	Model.PositionM = At;
	HandleCrash(bWall, 0);
}

void FGTFlightRun::HandleContact(double GroundM)
{
	++Contacts;
	bContactThisTick = true;
	const FGTVec3 Up = FGTVec3::Up();
	const double Lift = std::max(Spec->Assist.MinAglM * 0.5, Spec->ContactClearanceM * 3.0);
	FGTVec3 Position = Model.PositionM;
	Position.Z = GroundM + (Spec->IsFixedWing() ? Lift : Spec->ContactClearanceM * 1.5);
	if (!Spec->IsFixedWing())
	{
		// A multirotor settles: it keeps a fraction of its horizontal drift and stops descending.
		Model.PositionM = Position;
		Model.VelocityMps = FGTVec3(Model.VelocityMps.X * 0.2, Model.VelocityMps.Y * 0.2, std::max(0.0, Model.VelocityMps.Z));
		return;
	}
	// Fixed wing: reflect off the surface and fly away at flying speed, wings level (port of the old RecoverRacerWing).
	// Surface normal from the ground gradient.
	const double H = 5.0;
	double Gx0 = GroundM, Gx1 = GroundM, Gy0 = GroundM, Gy1 = GroundM;
	Ground->GetGroundHeightM(Position.X - H, Position.Y, Gx0);
	Ground->GetGroundHeightM(Position.X + H, Position.Y, Gx1);
	Ground->GetGroundHeightM(Position.X, Position.Y - H, Gy0);
	Ground->GetGroundHeightM(Position.X, Position.Y + H, Gy1);
	const FGTVec3 Normal = FGTVec3((Gx0 - Gx1) / (2.0 * H), (Gy0 - Gy1) / (2.0 * H), 1.0).GetSafeNormal();
	const double Speed = GT::Clamp(Model.VelocityMps.Size(), Spec->CruiseSpeedMps, Spec->MaxSpeedMps);
	const double MinAway = Speed * 0.2;
	const double MaxVertical = std::min(Spec->MaxClimbMps, Speed * 0.25);
	const double NormalUp = Normal.Dot(Up);
	FGTVec3 Escape = Model.VelocityMps.GetSafeNormal(1.e-8, Model.Attitude.GetForwardVector());
	Escape -= Normal * std::min(0.0, 2.0 * Escape.Dot(Normal));
	double Vertical = GT::Clamp(Escape.Dot(Up) * Speed, -MaxVertical, MaxVertical);
	if (NormalUp > -0.5) { Vertical = std::max(0.0, Vertical); }
	const FGTVec3 Outward = Normal - Up * NormalUp;
	const double OutwardSize = Outward.Size();
	if (std::sqrt(Speed * Speed - Vertical * Vertical) * OutwardSize + Vertical * NormalUp < MinAway)
	{
		Vertical = NormalUp >= 0.0 ? MaxVertical : -MaxVertical;
	}
	const double HorizontalSpeed = std::sqrt(Speed * Speed - Vertical * Vertical);
	FGTVec3 Heading = (Escape - Up * Escape.Dot(Up)).GetSafeNormal(1.e-8, FGTVec3::North());
	if (OutwardSize > 1.e-4)
	{
		const FGTVec3 Out = Outward / OutwardSize;
		const double MinOut = GT::Clamp((MinAway - Vertical * NormalUp) / (HorizontalSpeed * OutwardSize), -1.0, 1.0);
		const double CurrentOut = Heading.Dot(Out);
		if (CurrentOut < MinOut)
		{
			const FGTVec3 Along = (Heading - Out * CurrentOut).GetSafeNormal(1.e-8, Up.Cross(Out));
			Heading = Out * MinOut + Along * std::sqrt(1.0 - MinOut * MinOut);
		}
	}
	const FGTVec3 Velocity = Heading * HorizontalSpeed + Up * Vertical;
	Model.Initialize(Position, Velocity, Up, Spec->Kind, Spec->EffectiveParams());
	const FGTFlightFrame Frame = MakeFrame();
	Pilot.Reset(*Spec, FGTPilot::HeadingOf(Frame, Heading, Pilot.HeadingRadians), Position.Z, Speed);
	Pilot.AltitudeTargetM += Vertical * 2.0;
}

void FGTFlightRun::UpdateCorridorCues(bool bWallContact, int ContactSide)
{
	if (!Corridor || !Corridor->IsValid()) { return; }
	const FGTCorridor::FQuery Q = Corridor->Query(Model.PositionM.X, Model.PositionM.Y);
	const FGTWallCueState& State = Cues.Update(StepSeconds, Q, Model.PositionM.Z, Model.VelocityMps.X, Model.VelocityMps.Y, bWallContact, ContactSide);
	const bool bHidden = Radar.bFloorKnown && !Radar.bSeen;
	const bool bLockBuilding = Radar.bSeen || Exposure.LockTimerSeconds > 0.0;
	CorridorStats.Tick(StepSeconds, State, bHidden, bLockBuilding, bWallContact);
	if (bWallContact) { Recorder.ForceRecord(MakeSample(true)); }   // the track samples at 10 Hz: a one-tick contact must not be missed
}

/**
 * Wall contact response (docs 15.4): the horizontal velocity component into the wall comes back at Restitution (30 percent) and the horizontal
 * speed loses SpeedLoss (15 percent), never below a fixed wing's minimum speed; the aircraft is pushed out of the wall by the penetration plus
 * 0.25 m (a physical push-out of well under 2 m, not a teleport along the route) and keeps its height and its forward progress. A fixed wing is
 * re-initialised wings level at the new heading (the same arcade recovery as the ground bounce: it keeps flying, never hovers, never reverses);
 * a multirotor keeps the rest of its drift and may strafe away.
 */
void FGTFlightRun::HandleWallContact(const FGTWallContact& Contact)
{
	++Contacts;
	const FGTCorridorAssistConfig& Cfg = Corridor->Assist;
	FGTVec3 Position = Model.PositionM;
	const double Push = std::max(0.0, Contact.PenetrationM) + 0.25;
	Position.X += Contact.NormalE * Push;
	Position.Y += Contact.NormalN * Push;
	FGTVec3 Velocity = Model.VelocityMps;
	const double Vn = Velocity.X * Contact.NormalE + Velocity.Y * Contact.NormalN;   // negative: moving into the wall
	if (Vn < 0.0)
	{
		Velocity.X -= (1.0 + Cfg.Restitution) * Vn * Contact.NormalE;
		Velocity.Y -= (1.0 + Cfg.Restitution) * Vn * Contact.NormalN;
	}
	double Horizontal = std::hypot(Velocity.X, Velocity.Y);
	const double Wanted = Horizontal * (1.0 - Cfg.SpeedLoss);
	if (Spec->IsFixedWing())
	{
		const double MinFlying = Spec->MinSpeedMps * 1.05;   // a fixed wing never drops below its minimum airspeed
		const double Target = std::max(Wanted, MinFlying);
		if (Horizontal > 1.e-6) { Velocity.X *= Target / Horizontal; Velocity.Y *= Target / Horizontal; }
		else { Velocity.X = Contact.NormalE * Target; Velocity.Y = Contact.NormalN * Target; }
		const double SavedTarget = Pilot.AltitudeTargetM;
		Model.Initialize(Position, Velocity, FGTVec3::Up(), Spec->Kind, Spec->EffectiveParams());
		const FGTFlightFrame Frame = MakeFrame();
		const FGTVec3 Heading = FGTVec3(Velocity.X, Velocity.Y, 0.0).GetSafeNormal(1.e-8, FGTVec3::North());
		Pilot.Reset(*Spec, FGTPilot::HeadingOf(Frame, Heading, Pilot.HeadingRadians), Position.Z, Target);
		Pilot.AltitudeTargetM = SavedTarget;
	}
	else
	{
		if (Horizontal > 1.e-6) { Velocity.X *= Wanted / Horizontal; Velocity.Y *= Wanted / Horizontal; }
		Model.PositionM = Position;
		Model.VelocityMps = Velocity;
	}
}

void FGTFlightRun::Finish(EGTRunOutcome InOutcome)
{
	Outcome = InOutcome;
	Phase = EPhase::Finished;
	Recorder.ForceRecord(MakeSample(bContactThisTick));
	FGTTrack& T = Recorder.GetTrack();
	T.Summary = GetSummary();
}

FGTRunSummary FGTFlightRun::GetSummary() const
{
	FGTRunSummary S;
	S.AircraftId = GTAircraftName(Mission.Aircraft);
	S.MissionId = Mission.MissionId;
	S.Outcome = Outcome;
	S.FlightSeconds = GetElapsedSeconds();
	S.ExposureSeconds = Exposure.ExposureSeconds;
	S.HiddenSeconds = Exposure.HiddenSeconds;
	S.SeenSegments = Exposure.SeenSegments;
	S.LongestSeenSegmentSeconds = Exposure.LongestSegmentSeconds;
	S.PeakLockSeconds = Exposure.PeakLockTimerSeconds;
	S.bHasClosestCall = Exposure.bHasClosestCall;
	S.ClosestCallM = Exposure.ClosestCallM;
	S.ClosestCallTimeSeconds = Exposure.ClosestCallTimeSeconds;
	S.Contacts = Contacts;
	S.DistanceFlownM = DistanceFlownM;
	S.ParSeconds = Mission.ParSeconds;
	S.GatesTotal = GateTracker.GetTotal();
	S.GatesPassed = GateTracker.Passed;
	S.GatesMissed = GateTracker.Missed;
	S.GateBestStreak = GateTracker.BestStreak;
	S.GateBullseyes = GateTracker.Bullseyes;
	S.LinePoints = GateTracker.LinePoints;
	S.GatePrecision = GateTracker.GetMeanPrecision();
	S.CloseHiddenSeconds = CloseHidden.CloseHiddenSeconds;
	S.CloseHiddenBestStreakSeconds = CloseHidden.BestStreakSeconds;
	S.CloseHiddenPoints = CloseHidden.Points;
	return S;
}

FGTVec3 FGTFlightRun::GetRenderPosition() const
{
	const double A = GT::Clamp(GetRenderAlpha(), 0.0, 1.0);
	return Model.PreviousPositionM + (Model.PositionM - Model.PreviousPositionM) * A;
}

FGTQuat FGTFlightRun::GetRenderAttitude() const
{
	return FGTQuat::Slerp(Model.PreviousAttitude, Model.Attitude, GT::Clamp(GetRenderAlpha(), 0.0, 1.0));
}

double FGTFlightRun::GetTrackRadians() const
{
	const FGTFlightFrame Frame = MakeFrame();
	return FGTPilot::HeadingOf(Frame, Model.VelocityMps, Pilot.HeadingRadians);
}

bool FGTFlightRun::GetAglM(double& OutAglM) const
{
	double G = 0.0;
	if (!Ground || !Ground->GetGroundHeightM(Model.PositionM.X, Model.PositionM.Y, G)) { return false; }
	OutAglM = Model.PositionM.Z - G;
	return true;
}

double FGTFlightRun::GetDistanceToGoalM() const
{
	return std::sqrt(GT::Square(Mission.GoalEastM - Model.PositionM.X) + GT::Square(Mission.GoalNorthM - Model.PositionM.Y));
}
