#pragma once

// Simple chase camera for the Gate 1 greybox. Plain C++ and header-only (no Unreal types), working in the flight core's
// local ENU frame (X east, Y north, Z up, metres) so it is tested without the editor; the pawn converts the pose to
// Unreal through FGTGeoMapper. Cinematic cameras (orbit drop, scan pass) are later work and are not here.
//
// Behaviour: the camera sits behind the aircraft along a smoothed travel direction (the velocity heading, or the nose when
// the aircraft is nearly stationary), a little above it, looking ahead of it. The direction lags so a turn swings the
// camera round behind the aircraft instead of snapping; the camera does not copy the aircraft's roll (it follows a
// fraction of it); the field of view widens with speed; the camera never goes below the ground raster.

#include <cmath>

#include "Flight/GTAircraft.h"
#include "Flight/GTMath.h"

struct FGTChaseCameraSettings
{
	/** Metres behind the aircraft along the smoothed travel direction. */
	double DistanceM = 12.0;
	/** Metres above the aircraft. */
	double HeightM = 3.0;
	/** The camera looks at the point this far ahead of the aircraft, along the travel direction. */
	double LookAheadM = 14.0;
	/** Seconds for the camera's travel direction to follow the aircraft's (smaller is snappier). */
	double DirectionLagSeconds = 0.30;
	/** Seconds for the vertical offset to settle (damps altitude bobbing). */
	double HeightLagSeconds = 0.25;
	/** Fraction (0..1) of the (visual) roll that the camera's up vector follows. 2026-11-10 (Jake: "more turning and banking"): PETREL 0.6, so a turn
	 *  tips the horizon; the HUD is drawn on the screen and never rolls. */
	double RollFollow = 0.25;
	/** How much more the aircraft MODEL and the camera roll than the flight model banks (1 = as flown; PETREL 1.6: a 30 degree bank shows as 48). Presentation
	 *  only: the flight model and the track are untouched. Capped at MaxVisualBankDegrees so the aircraft never shows more than that. */
	double VisualRollScale = 1.0;
	double MaxVisualBankDegrees = 70.0;
	double BaseFovDegrees = 78.0;
	double SpeedExtraFovDegrees = 14.0;
	/** The speed response (2026-11-10): from FovMinSpeedMps (no extra) to FullFovSpeedMps (all of it) the field of view widens by SpeedExtraFovDegrees
	 *  and the camera drops back by up to DistanceSpeedExtraM; under the middle of the range it pushes in by up to the same amount. For a fixed wing the
	 *  range is the aircraft's trigger range (slow to boost), so the triggers show on screen at once. */
	double FovMinSpeedMps = 0.0;
	double FullFovSpeedMps = 40.0;
	double DistanceSpeedExtraM = 0.0;
	double FovLagSeconds = 0.4;
	/** Seconds for the camera's height to follow the aircraft's (0 = rigid). With a rigid height a climb was invisible from behind (the whole rig rose
	 *  with the aircraft); a short lag lets the view tilt up into a climb and down into a descent while the aircraft stays at the centre of the view.
	 *  The lag never leaves the camera more than MaxVerticalLagM from its rest height. */
	double VerticalLagSeconds = 0.0;
	double MaxVerticalLagM = 5.0;
	/** The camera stays at least this high above the ground raster (when the ground is known there). */
	double MinGroundClearanceM = 4.0;
	/** Below this ground speed the nose direction is used instead of the velocity direction. */
	double MinTrackSpeedMps = 3.0;
	/** Where the aircraft sits on the screen, vertically: this many degrees BELOW the centre of the view (0 = exactly at the centre; negative = above
	 *  it). The camera pitches so the aircraft keeps that place however high the camera sits above it. Before this was added the camera looked at the
	 *  point LookAheadM in front of the aircraft at the aircraft's own height, which left the aircraft 8 to 9 degrees below the centre, behind the
	 *  radar margin panel of the HUD (2026-11-09 pictures). The panel starts about 120 px under the centre of a 1080 p frame, so 0 clears it. */
	double AircraftBelowCentreDegrees = 0.0;
	/** Look around (2026-11-29, Jake: "left thumbstick should rotate camera"; [Gemini GEM-FLIGHT] moved to RS / IJKL): the camera swings round the aircraft by up to this many degrees sideways (150 goes
	 *  past the wing round to the nose) and up or down (50), follows the stick in LookLagSeconds and springs back behind the aircraft in LookReturnSeconds. */
	double MaxLookYawDegrees = 150.0;
	double MaxLookPitchDegrees = 50.0;
	double LookLagSeconds = 0.12;
	double LookReturnSeconds = 0.35;
	/** [Gemini GEM-FLIGHT] Exponential lag on camera roll-follow (seconds), extra G-load pullback distance (m), and lateral outside-of-bank swing fraction of Distance. */
	double RollLagSeconds = 0.12;
	double GExtraDistanceM = 0.0;
	double TurnSwingFraction = 0.0;
	/** [Gemini GEM-32] Multirotors track their nose heading rather than velocity direction so strafing/reversing does not swing the camera sideways/180 deg. */
	bool bTrackHeadingOnly = false;
};

/** Per-aircraft camera feel: the slow multirotor sits close, the jet sits far back and gets the biggest speed FOV. Greybox
 *  values, to be tuned at playtest. 2026-11-10 (Jake: "closer to the drone"): every aircraft about 30 to 40 percent closer; PETREL from 12 m behind and
 *  3.2 m above to 5.5 m and 1.4 m (the authored model, gt-assets, spans 2.39 m: about a quarter of the frame), LANTERN 7 to 4 m (1.4 m model), with the speed response over its trigger range (21 to 35 m/s) and a vertical lag so climbs and descents read. */
inline FGTChaseCameraSettings GTChaseCameraSettingsFor(EGTAircraftId Id)
{
	FGTChaseCameraSettings S;
	switch (Id)
	{
	case EGTAircraftId::Lantern:
		// [Gemini GEM-28/32] Snappy nose-tracked chase camera so tight NYC street corners track nose yaw without strafe/reverse camera spins.
		S.DistanceM = 4.0; S.HeightM = 1.2; S.LookAheadM = 6.0; S.DirectionLagSeconds = 0.14; S.BaseFovDegrees = 80.0; S.SpeedExtraFovDegrees = 9.0; S.FullFovSpeedMps = 50.0; S.MinGroundClearanceM = 1.5;
		S.VerticalLagSeconds = 0.15; S.MaxVerticalLagM = 1.5; S.bTrackHeadingOnly = true;
		break;
	case EGTAircraftId::Moth:
		S.DistanceM = 4.5; S.HeightM = 1.4; S.LookAheadM = 7.0; S.DirectionLagSeconds = 0.35; S.BaseFovDegrees = 80.0; S.SpeedExtraFovDegrees = 8.0; S.FullFovSpeedMps = 18.0; S.MinGroundClearanceM = 1.5;
		S.VerticalLagSeconds = 0.25; S.MaxVerticalLagM = 1.5; S.bTrackHeadingOnly = true;
		break;
	case EGTAircraftId::Wren:
		// TERRAIN RUN ARCADE (2026-12-07): the 0.30 m camera quad at true size, so the camera sits LANTERN's 2.9 airframe widths back scaled to it (1.15 m, was 4 m for a
		// 1.4 m hexacopter) and it fills about the same share of the frame; the height, look-ahead and vertical lag shrink in the same proportion. The ground clearance
		// does not shrink that far (0.8 m, not 0.43 m): the flight ground is a 2.5 m raster and the drawn terrain differs from it by decimetres.
		S.DistanceM = 1.15; S.HeightM = 0.34; S.LookAheadM = 2.6; S.DirectionLagSeconds = 0.14; S.BaseFovDegrees = 80.0; S.SpeedExtraFovDegrees = 9.0; S.FullFovSpeedMps = 50.0; S.MinGroundClearanceM = 0.8;
		S.VerticalLagSeconds = 0.15; S.MaxVerticalLagM = 0.4; S.bTrackHeadingOnly = true;
		break;
	case EGTAircraftId::Halcyon:
		// [Gemini GEM-FLIGHT] Fix -10 deg counter-roll (MaxVisualBankDegrees 70 -> 88, VisualRollScale 1.3 -> 1.05), closer Ace Combat framing, G pullback & turn swing.
		S.DistanceM = 16.0; S.HeightM = 3.4; S.LookAheadM = 50.0; S.DirectionLagSeconds = 0.22; S.BaseFovDegrees = 74.0; S.SpeedExtraFovDegrees = 16.0; S.FovMinSpeedMps = 120.0; S.FullFovSpeedMps = 240.0; S.MinGroundClearanceM = 6.0;
		S.DistanceSpeedExtraM = 2.8; S.VerticalLagSeconds = 0.35; S.MaxVerticalLagM = 12.0;
		S.RollFollow = 0.35; S.VisualRollScale = 1.05; S.MaxVisualBankDegrees = 88.0;
		S.AircraftBelowCentreDegrees = 5.5; S.GExtraDistanceM = 1.8; S.TurnSwingFraction = 0.14;
		break;
	case EGTAircraftId::Nightjar:
		// TERRAIN RUN ARCADE (2026-12-07): the 20.7 m unlock jet. HALCYON's framing scaled by the airframe (1.75 body lengths back), the speed FOV over its own range
		// (300 to 560 m/s). Not yet judged by eye in flight.
		// 2026-12-08 (Jake): the camera starts closer, 60% of the first framing (GTArcade::kHyperCameraDistanceScale): 36 m back and 7.6 m up became 21.6 m and 4.6 m.
		S.DistanceM = 21.6; S.HeightM = 4.6; S.LookAheadM = 110.0; S.DirectionLagSeconds = 0.22; S.BaseFovDegrees = 74.0; S.SpeedExtraFovDegrees = 16.0; S.FovMinSpeedMps = 300.0; S.FullFovSpeedMps = 560.0; S.MinGroundClearanceM = 10.0;
		S.DistanceSpeedExtraM = 3.6; S.VerticalLagSeconds = 0.35; S.MaxVerticalLagM = 16.0;
		S.RollFollow = 0.35; S.VisualRollScale = 1.0; S.MaxVisualBankDegrees = 88.0;
		S.AircraftBelowCentreDegrees = 5.5; S.GExtraDistanceM = 2.4; S.TurnSwingFraction = 0.14;
		break;
	case EGTAircraftId::Petrel:
	default:
		// 2026-12-01 (Jake, Kauai: "camera seems far from the aircraft, I like HALCYON's"): 5.5 m / 1.4 m / 12 m -> 3.6 m / 1.0 m / 8 m. HALCYON sits 1.75 body lengths back; PETREL was 3.7
		// (the model is only 1.47 m long), so it read small. Now 2.4 lengths; the aircraft is about 1.5x larger in frame. Speed pull-back 1.4 -> 1.0 m to match.
		S.DistanceM = 3.6; S.HeightM = 1.0; S.LookAheadM = 8.0; S.DirectionLagSeconds = 0.30; S.FovMinSpeedMps = 21.0; S.FullFovSpeedMps = 35.0; S.MinGroundClearanceM = 3.0;
		// [Gemini GEM-FLIGHT] Cap combined boost FOV (76 + 16 = 92 deg base+speed, <= 97 deg with boost look) to eliminate 107 deg fisheye; add Ace Combat framing & turn swing.
		S.BaseFovDegrees = 76.0; S.SpeedExtraFovDegrees = 16.0;
		S.DistanceSpeedExtraM = 1.0; S.VerticalLagSeconds = 0.4; S.MaxVerticalLagM = 3.5;
		S.RollFollow = 0.4; S.VisualRollScale = 1.6;
		S.AircraftBelowCentreDegrees = 4.5; S.GExtraDistanceM = 0.4; S.TurnSwingFraction = 0.14;
		break;
	}
	return S;
}

/** The attitude to DRAW: the flown attitude with its roll about the nose scaled by Settings.VisualRollScale (capped at MaxVisualBankDegrees). Presentation
 *  only. The roll angle is asin of the body side axis' height (positive = rolled right, as the flight model's bank). */
inline FGTQuat GTVisualAttitude(const FGTQuat& Attitude, const FGTChaseCameraSettings& Settings)
{
	if (!(Settings.VisualRollScale > 1.0 + 1.e-9) && !(Settings.VisualRollScale < 1.0 - 1.e-9)) { return Attitude; }
	const double Roll = std::asin(GT::Clamp(Attitude.GetSideVector().Z, -1.0, 1.0));
	const double Cap = Settings.MaxVisualBankDegrees * (GT::Pi / 180.0);
	const double Wanted = GT::Clamp(Roll * Settings.VisualRollScale, -Cap, Cap);
	return (Attitude * FGTQuat(FGTVec3(1.0, 0.0, 0.0), Wanted - Roll)).GetNormalized();
}

struct FGTChaseCameraPose
{
	FGTVec3 PositionM;
	/** Unit view direction. */
	FGTVec3 ForwardDir = FGTVec3(0.0, 1.0, 0.0);
	/** Unit up hint (not orthogonal to Forward; use a MakeFromXZ-style construction). */
	FGTVec3 UpDir = FGTVec3::Up();
	double FovDegrees = 78.0;
	/** True when PositionM / the directions are in the exact tangent frame at the mission anchor (East, North, Up metres from the anchor, Earth centre at (0, 0, -R)).
	 *  Set by the Choose globe view, whose far-side positions are thousands of km from the anchor, where the small-area lat/lon mapping is wrong. */
	bool bTangentFrame = false;
};

class FGTChaseCamera
{
public:
	FGTChaseCameraSettings Settings;

	/** Snap the camera behind the target (start of a run). Heading is the target's travel direction (any vector; only the
	 *  horizontal part is used). */
	void Reset(const FGTChaseCameraSettings& InSettings, const FGTVec3& TargetPositionM, const FGTVec3& TravelDirection)
	{
		Settings = InSettings;
		Direction = HorizontalUnit(TravelDirection, FGTVec3(0.0, 1.0, 0.0));
		HeightOffsetM = Settings.HeightM;
		Fov = Settings.BaseFovDegrees;
		SpeedFraction = -1.0;   // set from the first update's speed (no zoom at the start of a run)
		OrbitYaw = 0.0;
		OrbitPitch = 0.0;
		LastOrbitAmount = 0.0;
		FpvLookYaw = 0.0;
		FpvLookPitch = 0.0;
		FpvVelPitch = 0.0;
		SmoothedTargetUp = FGTVec3::Up();
		SmoothedGExtraM = 0.0;
		BaseZ = TargetPositionM.Z;
		bBaseZValid = true;
	}

	/**
	 * Advances the smoothing by DeltaSeconds and returns the pose. TargetUp is the aircraft's up axis (for the partial roll
	 * follow). GroundM is the ground height below the camera, valid when bGroundKnown. LoadFactorG drives subtle Ace Combat G-load pullback.
	 */
	FGTChaseCameraPose Update(double DeltaSeconds, const FGTVec3& TargetPositionM, const FGTVec3& TargetVelocityMps, const FGTVec3& TargetForward, const FGTVec3& TargetUp,
		bool bGroundKnown, double GroundM, double LookX = 0.0, double LookY = 0.0, double LoadFactorG = 1.0)
	{
		const double Dt = GT::Clamp(DeltaSeconds, 0.0, 0.25);
		const FGTVec3 NoseHorizontal = HorizontalUnit(TargetForward, Direction);
		const bool bTracking = !Settings.bTrackHeadingOnly && TargetVelocityMps.Size2D() >= Settings.MinTrackSpeedMps;
		const FGTVec3 Desired = bTracking ? HorizontalUnit(TargetVelocityMps, NoseHorizontal) : NoseHorizontal;
		// Exponential approach on the heading angle: rotate the direction a fraction K of the way to the desired one. (A blend of
		// the two vectors would never leave a perfect reversal; the signed angle turns through the side, as a camera should.)
		const double K = LagFactor(Dt, Settings.DirectionLagSeconds);
		const double Cross = Direction.X * Desired.Y - Direction.Y * Desired.X;
		const double Dot = Direction.X * Desired.X + Direction.Y * Desired.Y;
		const double Step = std::atan2(Cross, Dot) * K;
		const double C = std::cos(Step);
		const double S = std::sin(Step);
		Direction = HorizontalUnit(FGTVec3(Direction.X * C - Direction.Y * S, Direction.X * S + Direction.Y * C, 0.0), Desired);

		HeightOffsetM += (Settings.HeightM - HeightOffsetM) * LagFactor(Dt, Settings.HeightLagSeconds);
		if (!bBaseZValid) { BaseZ = TargetPositionM.Z; bBaseZValid = true; }
		BaseZ += (TargetPositionM.Z - BaseZ) * LagFactor(Dt, Settings.VerticalLagSeconds);
		BaseZ = GT::Clamp(BaseZ, TargetPositionM.Z - Settings.MaxVerticalLagM, TargetPositionM.Z + Settings.MaxVerticalLagM);

		// Speed response: one smoothed 0..1 fraction drives the field of view and the pull-back (FovLagSeconds).
		const double Speed = TargetVelocityMps.Size();
		const double Span = Settings.FullFovSpeedMps - Settings.FovMinSpeedMps;
		const double SpeedTarget = Span > 0.0 ? GT::Clamp((Speed - Settings.FovMinSpeedMps) / Span, 0.0, 1.0) : 0.0;
		if (SpeedFraction < 0.0) { SpeedFraction = SpeedTarget; }
		SpeedFraction += (SpeedTarget - SpeedFraction) * LagFactor(Dt, Settings.FovLagSeconds);

		// Look around (RS / IJKL): swing the camera round the aircraft and spring back on release.
		const double WantYaw = -GT::Clamp(LookX, -1.0, 1.0) * Settings.MaxLookYawDegrees * (GT::Pi / 180.0);
		const double WantPitch = -GT::Clamp(LookY, -1.0, 1.0) * Settings.MaxLookPitchDegrees * (GT::Pi / 180.0);
		OrbitYaw += (WantYaw - OrbitYaw) * LagFactor(Dt, std::fabs(WantYaw) < std::fabs(OrbitYaw) ? Settings.LookReturnSeconds : Settings.LookLagSeconds);
		OrbitPitch += (WantPitch - OrbitPitch) * LagFactor(Dt, std::fabs(WantPitch) < std::fabs(OrbitPitch) ? Settings.LookReturnSeconds : Settings.LookLagSeconds);
		const double OrbitAmount = GT::Clamp(std::max(std::fabs(OrbitYaw) / 0.5, std::fabs(OrbitPitch) / 0.4), 0.0, 1.0);
		LastOrbitAmount = OrbitAmount;

		// [Gemini GEM-FLIGHT] Smooth TargetUp roll (0.12 s lag) and compute Ace Combat G-load pullback + lateral outside-of-bank swing (blended out during orbit).
		const FGTVec3 TargetUpUnit = TargetUp.GetSafeNormal(1.e-8, FGTVec3::Up());
		SmoothedTargetUp = (SmoothedTargetUp + (TargetUpUnit - SmoothedTargetUp) * LagFactor(Dt, Settings.RollLagSeconds)).GetSafeNormal(1.e-8, FGTVec3::Up());
		const double TargetGExtra = GT::Clamp((LoadFactorG - 1.5) / 4.5, 0.0, 1.0) * Settings.GExtraDistanceM;
		SmoothedGExtraM += (TargetGExtra - SmoothedGExtraM) * LagFactor(Dt, 0.18);

		const double BaseDistance = std::max(0.5 * Settings.DistanceM, Settings.DistanceM + Settings.DistanceSpeedExtraM * (2.0 * SpeedFraction - 1.0));
		const double Distance = BaseDistance + SmoothedGExtraM * (1.0 - OrbitAmount);
		const FGTVec3 CameraRight = Direction.Cross(FGTVec3::Up()).GetSafeNormal(1.e-8, FGTVec3::East());
		const double SinBank = GT::Clamp(SmoothedTargetUp.Dot(CameraRight), -1.0, 1.0);
		const FGTVec3 TurnSwing = CameraRight * (-SinBank * Settings.TurnSwingFraction * Distance * (1.0 - OrbitAmount));

		FGTChaseCameraPose Pose;
		Pose.PositionM = FGTVec3(TargetPositionM.X, TargetPositionM.Y, BaseZ) - Direction * Distance + TurnSwing + FGTVec3::Up() * HeightOffsetM;
		if (OrbitAmount > 1.e-4)
		{
			const FGTVec3 Centre(TargetPositionM.X, TargetPositionM.Y, BaseZ);
			FGTVec3 Offset = Pose.PositionM - Centre;
			const double Cs = std::cos(OrbitYaw), Sn = std::sin(OrbitYaw);
			Offset = FGTVec3(Offset.X * Cs - Offset.Y * Sn, Offset.X * Sn + Offset.Y * Cs, Offset.Z);
			const double Len = Offset.Size();
			const double Hor = std::hypot(Offset.X, Offset.Y);
			if (Hor > 1.e-6 && Len > 1.e-6)
			{
				const double Elev = GT::Clamp(std::atan2(Offset.Z, Hor) + OrbitPitch, -1.2, 1.3);
				Offset = FGTVec3(Offset.X / Hor * Len * std::cos(Elev), Offset.Y / Hor * Len * std::cos(Elev), Len * std::sin(Elev));
			}
			Pose.PositionM = Centre + Offset;
		}
		if (bGroundKnown)
		{
			const double Floor = GroundM + Settings.MinGroundClearanceM;
			if (Pose.PositionM.Z < Floor) { Pose.PositionM.Z = Floor; }
		}
		AimPose(Pose, TargetPositionM, OrbitAmount);
		// [Gemini GEM-FLIGHT] Attenuate roll-follow while orbiting so free-looking sideways in a turn keeps the horizon level.
		const double EffRollFollow = Settings.RollFollow * (1.0 - OrbitAmount);
		const FGTVec3 BlendUp = FGTVec3::Up() * (1.0 - EffRollFollow) + SmoothedTargetUp * EffRollFollow;
		Pose.UpDir = BlendUp.GetSafeNormal(1.e-8, FGTVec3::Up());

		Fov = Settings.BaseFovDegrees + Settings.SpeedExtraFovDegrees * SpeedFraction;
		Pose.FovDegrees = Fov;
		LastDistanceM = Distance;
		return Pose;
	}

	/**
	 * [Gemini GEM-35] Computes the first-person cockpit/gimbal pose for Y / V camera switching.
	 * Fixed-wing tracks true 3D attitude (pitch & bank) with smooth cockpit free-look;
	 * multirotor stabilizes a level horizon gimbal locked to HeadingRadians with subtle climb pitch.
	 */
	FGTChaseCameraPose UpdateFirstPerson(double DeltaSeconds, const FGTVec3& TargetPositionM, const FGTVec3& TargetVelocityMps,
		const FGTVec3& TrueForward, const FGTVec3& TrueUp, double HeadingRadians, bool bFixedWing,
		bool bGroundKnown, double GroundM, double LookX = 0.0, double LookY = 0.0)
	{
		const double Dt = GT::Clamp(DeltaSeconds, 0.0, 0.25);
		const double MaxYawRad = (bFixedWing ? 85.0 : 75.0) * (GT::Pi / 180.0);
		const double MaxPitchRad = 45.0 * (GT::Pi / 180.0);
		const double WantFpvYaw = GT::Clamp(LookX, -1.0, 1.0) * MaxYawRad;
		const double WantFpvPitch = GT::Clamp(LookY, -1.0, 1.0) * MaxPitchRad;
		FpvLookYaw += (WantFpvYaw - FpvLookYaw) * LagFactor(Dt, std::fabs(WantFpvYaw) < std::fabs(FpvLookYaw) ? Settings.LookReturnSeconds : Settings.LookLagSeconds);
		FpvLookPitch += (WantFpvPitch - FpvLookPitch) * LagFactor(Dt, std::fabs(WantFpvPitch) < std::fabs(FpvLookPitch) ? Settings.LookReturnSeconds : Settings.LookLagSeconds);

		FGTVec3 BaseFwd;
		FGTVec3 BaseRight;
		FGTVec3 OrthoUp;
		FGTVec3 CamPos;
		double TotalPitch = FpvLookPitch;

		if (bFixedWing)
		{
			BaseFwd = TrueForward.GetSafeNormal(1.e-8, FGTVec3(0.0, 1.0, 0.0));
			const FGTVec3 RawUp = TrueUp.GetSafeNormal(1.e-8, FGTVec3::Up());
			BaseRight = BaseFwd.Cross(RawUp).GetSafeNormal(1.e-8, FGTVec3::East());
			OrthoUp = BaseRight.Cross(BaseFwd).GetSafeNormal(1.e-8, FGTVec3::Up());
			CamPos = TargetPositionM + BaseFwd * 0.25 + OrthoUp * 0.25;
		}
		else
		{
			BaseFwd = FGTVec3(std::sin(HeadingRadians), std::cos(HeadingRadians), 0.0).GetSafeNormal(1.e-8, FGTVec3(0.0, 1.0, 0.0));
			OrthoUp = FGTVec3::Up();
			BaseRight = BaseFwd.Cross(OrthoUp).GetSafeNormal(1.e-8, FGTVec3::East());
			const double VelPitchTarget = GT::Clamp(std::atan2(TargetVelocityMps.Z, std::max(12.0, TargetVelocityMps.Size2D())) * 0.35, -0.22, 0.22);
			FpvVelPitch += (VelPitchTarget - FpvVelPitch) * LagFactor(Dt, 0.20);
			TotalPitch = GT::Clamp(FpvVelPitch + FpvLookPitch, -1.1, 1.1);
			CamPos = TargetPositionM + BaseFwd * 0.20 + FGTVec3::Up() * 0.12;
		}

		if (bGroundKnown)
		{
			const double CamFloor = GroundM + 0.5;
			if (CamPos.Z < CamFloor) { CamPos.Z = CamFloor; }
		}

		const FGTVec3 YawedFwd = (BaseFwd * std::cos(FpvLookYaw) + BaseRight * std::sin(FpvLookYaw)).GetSafeNormal(1.e-8, BaseFwd);
		const FGTVec3 FinalFwd = (YawedFwd * std::cos(TotalPitch) + OrthoUp * std::sin(TotalPitch)).GetSafeNormal(1.e-8, YawedFwd);
		const FGTVec3 FinalUp = (OrthoUp * std::cos(TotalPitch) - YawedFwd * std::sin(TotalPitch)).GetSafeNormal(1.e-8, OrthoUp);

		const double Sf = SpeedFraction < 0.0 ? 0.0 : SpeedFraction;
		FGTChaseCameraPose OutPose;
		OutPose.PositionM = CamPos;
		OutPose.ForwardDir = FinalFwd;
		OutPose.UpDir = FinalUp;
		OutPose.FovDegrees = GT::Clamp(Settings.BaseFovDegrees + 6.0 + Settings.SpeedExtraFovDegrees * 0.75 * Sf, 70.0, 102.0);
		return OutPose;
	}

	/** [Gemini GEM-FLIGHT] Clamps an already-updated pose above terrain at its orbited XY and re-aims ForwardDir cleanly. */
	void ClampPoseToGround(FGTChaseCameraPose& Pose, const FGTVec3& TargetPositionM, double GroundM) const
	{
		const double Floor = GroundM + Settings.MinGroundClearanceM;
		if (Pose.PositionM.Z < Floor)
		{
			Pose.PositionM.Z = Floor;
			AimPose(Pose, TargetPositionM, LastOrbitAmount);
		}
	}

	const FGTVec3& GetDirection() const { return Direction; }
	/** The smoothed 0..1 speed fraction the camera uses, and the distance behind the aircraft it used last. */
	double GetSpeedFraction() const { return SpeedFraction < 0.0 ? 0.0 : SpeedFraction; }
	double GetLastDistanceM() const { return LastDistanceM; }
	/** [Gemini GEM-FLIGHT] 0..1 orbit deflection from the last Update (for orbited terrain-clearance queries). */
	double GetOrbitAmount() const { return LastOrbitAmount; }

private:
	void AimPose(FGTChaseCameraPose& Pose, const FGTVec3& TargetPositionM, double OrbitAmount) const
	{
		const FGTVec3 LookAt = TargetPositionM + Direction * (Settings.LookAheadM * (1.0 - OrbitAmount));   // looking around: look at the aircraft, not ahead of it
		Pose.ForwardDir = (LookAt - Pose.PositionM).GetSafeNormal(1.e-8, Direction);
		// Keep the aircraft at a fixed height on the screen: the heading stays on the look-ahead point, the pitch is the aircraft's own
		// elevation seen from the camera plus the requested offset below the centre (faded cleanly during free-look orbit).
		const FGTVec3 ToAircraft = TargetPositionM - Pose.PositionM;
		const double Horizontal = std::hypot(ToAircraft.X, ToAircraft.Y);
		if (Horizontal > 1.e-6)
		{
			const double Elevation = std::atan2(ToAircraft.Z, Horizontal);
			const double Pitch = GT::Clamp(Elevation + Settings.AircraftBelowCentreDegrees * (1.0 - OrbitAmount) * (GT::Pi / 180.0), -1.2, 1.2);
			const FGTVec3 Heading(Pose.ForwardDir.X, Pose.ForwardDir.Y, 0.0);
			const FGTVec3 H = Heading.GetSafeNormal(1.e-8, Direction);
			Pose.ForwardDir = H * std::cos(Pitch) + FGTVec3::Up() * std::sin(Pitch);
		}
	}

	/** Fraction of the remaining error removed in Dt with time constant Lag (0 lag snaps). */
	static double LagFactor(double Dt, double Lag) { return Lag > 1.e-6 ? 1.0 - std::exp(-Dt / Lag) : 1.0; }

	static FGTVec3 HorizontalUnit(const FGTVec3& V, const FGTVec3& Fallback)
	{
		const FGTVec3 H(V.X, V.Y, 0.0);
		return H.GetSafeNormal(1.e-6, Fallback);
	}

	FGTVec3 Direction = FGTVec3(0.0, 1.0, 0.0);
	FGTVec3 SmoothedTargetUp = FGTVec3::Up();
	double HeightOffsetM = 3.0;
	double Fov = 78.0;
	double SpeedFraction = -1.0;
	double BaseZ = 0.0;
	double OrbitYaw = 0.0;     // radians the camera has swung round the aircraft (counter-clockwise seen from above)
	double OrbitPitch = 0.0;   // radians added to the camera's elevation angle round the aircraft
	double LastOrbitAmount = 0.0;
	double FpvLookYaw = 0.0;
	double FpvLookPitch = 0.0;
	double FpvVelPitch = 0.0;
	double SmoothedGExtraM = 0.0;
	bool bBaseZValid = false;
	double LastDistanceM = 0.0;
};
