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
		S.DistanceM = 4.0; S.HeightM = 1.2; S.LookAheadM = 6.0; S.DirectionLagSeconds = 0.45; S.BaseFovDegrees = 80.0; S.SpeedExtraFovDegrees = 6.0; S.FullFovSpeedMps = 14.0; S.MinGroundClearanceM = 1.5;
		S.VerticalLagSeconds = 0.25; S.MaxVerticalLagM = 1.5;
		break;
	case EGTAircraftId::Moth:
		S.DistanceM = 4.5; S.HeightM = 1.4; S.LookAheadM = 7.0; S.DirectionLagSeconds = 0.35; S.BaseFovDegrees = 80.0; S.SpeedExtraFovDegrees = 8.0; S.FullFovSpeedMps = 18.0; S.MinGroundClearanceM = 1.5;
		S.VerticalLagSeconds = 0.25; S.MaxVerticalLagM = 1.5;
		break;
	case EGTAircraftId::Halcyon:
		S.DistanceM = 24.0; S.HeightM = 5.5; S.LookAheadM = 50.0; S.DirectionLagSeconds = 0.22; S.BaseFovDegrees = 74.0; S.SpeedExtraFovDegrees = 16.0; S.FovMinSpeedMps = 120.0; S.FullFovSpeedMps = 200.0; S.MinGroundClearanceM = 6.0;
		S.DistanceSpeedExtraM = 4.0; S.VerticalLagSeconds = 0.35; S.MaxVerticalLagM = 12.0;
		S.RollFollow = 0.5; S.VisualRollScale = 1.3;
		break;
	case EGTAircraftId::Petrel:
	default:
		S.DistanceM = 5.5; S.HeightM = 1.4; S.LookAheadM = 12.0; S.DirectionLagSeconds = 0.30; S.FovMinSpeedMps = 21.0; S.FullFovSpeedMps = 35.0; S.MinGroundClearanceM = 3.0;
		// 2026-11-10 (Jake: stronger speed feel on RT and LT): FOV 72 at the slow speed, 86 at cruise, 100 at boost (was 76, 84, 92); the camera drops back
		// 2.4 m at boost and pushes in 2.4 m at slow (was 1.2); the screen-space speed streaks (UI/GTUIFlightFx.cpp) come in above cruise.
		S.BaseFovDegrees = 72.0; S.SpeedExtraFovDegrees = 28.0;
		S.DistanceSpeedExtraM = 2.4; S.VerticalLagSeconds = 0.4; S.MaxVerticalLagM = 3.5;
		S.RollFollow = 0.6; S.VisualRollScale = 1.6;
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
		BaseZ = TargetPositionM.Z;
		bBaseZValid = true;
	}

	/**
	 * Advances the smoothing by DeltaSeconds and returns the pose. TargetUp is the aircraft's up axis (for the partial roll
	 * follow). GroundM is the ground height below the camera, valid when bGroundKnown.
	 */
	FGTChaseCameraPose Update(double DeltaSeconds, const FGTVec3& TargetPositionM, const FGTVec3& TargetVelocityMps, const FGTVec3& TargetForward, const FGTVec3& TargetUp,
		bool bGroundKnown, double GroundM)
	{
		const double Dt = GT::Clamp(DeltaSeconds, 0.0, 0.25);
		const FGTVec3 NoseHorizontal = HorizontalUnit(TargetForward, Direction);
		const bool bTracking = TargetVelocityMps.Size2D() >= Settings.MinTrackSpeedMps;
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
		const double Distance = std::max(0.5 * Settings.DistanceM, Settings.DistanceM + Settings.DistanceSpeedExtraM * (2.0 * SpeedFraction - 1.0));

		FGTChaseCameraPose Pose;
		Pose.PositionM = FGTVec3(TargetPositionM.X, TargetPositionM.Y, BaseZ) - Direction * Distance + FGTVec3::Up() * HeightOffsetM;
		if (bGroundKnown)
		{
			const double Floor = GroundM + Settings.MinGroundClearanceM;
			if (Pose.PositionM.Z < Floor) { Pose.PositionM.Z = Floor; }
		}
		const FGTVec3 LookAt = TargetPositionM + Direction * Settings.LookAheadM;
		Pose.ForwardDir = (LookAt - Pose.PositionM).GetSafeNormal(1.e-8, Direction);
		{
			// Keep the aircraft at a fixed height on the screen: the heading stays on the look-ahead point, the pitch is the aircraft's own
			// elevation seen from the camera plus the requested offset below the centre.
			const FGTVec3 ToAircraft = TargetPositionM - Pose.PositionM;
			const double Horizontal = std::hypot(ToAircraft.X, ToAircraft.Y);
			if (Horizontal > 1.e-6)
			{
				const double Elevation = std::atan2(ToAircraft.Z, Horizontal);
				const double Pitch = GT::Clamp(Elevation + Settings.AircraftBelowCentreDegrees * (GT::Pi / 180.0), -1.2, 1.2);
				const FGTVec3 Heading(Pose.ForwardDir.X, Pose.ForwardDir.Y, 0.0);
				const FGTVec3 H = Heading.GetSafeNormal(1.e-8, Direction);
				Pose.ForwardDir = H * std::cos(Pitch) + FGTVec3::Up() * std::sin(Pitch);
			}
		}
		const FGTVec3 BlendUp = FGTVec3::Up() * (1.0 - Settings.RollFollow) + TargetUp * Settings.RollFollow;
		Pose.UpDir = BlendUp.GetSafeNormal(1.e-8, FGTVec3::Up());

		Fov = Settings.BaseFovDegrees + Settings.SpeedExtraFovDegrees * SpeedFraction;
		Pose.FovDegrees = Fov;
		LastDistanceM = Distance;
		return Pose;
	}

	const FGTVec3& GetDirection() const { return Direction; }
	/** The smoothed 0..1 speed fraction the camera uses, and the distance behind the aircraft it used last. */
	double GetSpeedFraction() const { return SpeedFraction < 0.0 ? 0.0 : SpeedFraction; }
	double GetLastDistanceM() const { return LastDistanceM; }

private:
	/** Fraction of the remaining error removed in Dt with time constant Lag (0 lag snaps). */
	static double LagFactor(double Dt, double Lag) { return Lag > 1.e-6 ? 1.0 - std::exp(-Dt / Lag) : 1.0; }

	static FGTVec3 HorizontalUnit(const FGTVec3& V, const FGTVec3& Fallback)
	{
		const FGTVec3 H(V.X, V.Y, 0.0);
		return H.GetSafeNormal(1.e-6, Fallback);
	}

	FGTVec3 Direction = FGTVec3(0.0, 1.0, 0.0);
	double HeightOffsetM = 3.0;
	double Fov = 78.0;
	double SpeedFraction = -1.0;
	double BaseZ = 0.0;
	bool bBaseZValid = false;
	double LastDistanceM = 0.0;
};
