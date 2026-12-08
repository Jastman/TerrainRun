#pragma once

// Cinematic camera shots for the booth loop (WS5, gt-flow): Wall attract orbit, the Drop descent, the Brief oblique view, the 05C
// Scan orbit of the relay compound, the Debrief top-down map. Pure functions of time over the mission geometry, in the flight core's
// local ENU frame (X east, Y north, Z up, metres), plain C++ and header-only so they are tested without the editor; the director
// converts the pose to Unreal through FGTGeoMapper. No collision: these are cameras, not aircraft.

#include <algorithm>
#include <cmath>

#include "Cameras/GTChaseCamera.h"
#include "Flight/GTMath.h"
#include "Flight/GTQueries.h"
#include "Look/GTGlobeMath.h"

namespace GTShots
{
	inline double Smooth(double T) { T = GT::Clamp(T, 0.0, 1.0); return T * T * (3.0 - 2.0 * T); }

	inline FGTChaseCameraPose LookAt(const FGTVec3& From, const FGTVec3& At, double FovDegrees, const FGTVec3& UpHint = FGTVec3::Up())
	{
		FGTChaseCameraPose P;
		P.PositionM = From;
		P.ForwardDir = (At - From).GetSafeNormal(1.e-8, FGTVec3(0.0, 1.0, 0.0));
		P.UpDir = UpHint;
		P.FovDegrees = FovDegrees;
		return P;
	}

	/** Slow orbit: Wall attract, Choose, Recap. AngleRadians is the start angle (0 = east of the centre). */
	inline FGTChaseCameraPose Orbit(const FGTVec3& Center, double RadiusM, double HeightAboveM, double LookHeightM, double StartAngleRadians, double RadiansPerSecond, double TimeSeconds, double FovDegrees = 60.0)
	{
		const double A = StartAngleRadians + RadiansPerSecond * TimeSeconds;
		return LookAt(Center + FGTVec3(std::cos(A) * RadiusM, std::sin(A) * RadiusM, HeightAboveM), Center + FGTVec3(0.0, 0.0, LookHeightM), FovDegrees);
	}

	/** Stage names and the altitude readout for the Drop (storyboard: Orbit, Region, Arrival). */
	inline const char* DropStage(double AltitudeM) { return AltitudeM > 200000.0 ? "Orbit" : (AltitudeM > 5000.0 ? "Region" : "Arrival"); }

	/** The azimuth, clockwise from NORTH, that points up the screen during the Drop (2026-12-08, Jake: the Earth must come down NORTH UP and EAST RIGHT, he saw New York with east at the
	 *  bottom). It is 0 (north up, the Choose globe's orientation, so there is no roll at the hand-over) through the whole zoom from space and the region (T01 < 0.6, still above about 9 km),
	 *  then turns by the SHORTEST way to the launch heading over the last stretch, so the arrival looks ahead the way the aircraft flies (heading up at the very end, what the camera
	 *  needs there: it looks along the heading). */
	inline double DropUpAzimuthRadians(double HeadingRadians, double T01)
	{
		const double Pi = 3.14159265358979323846;
		double H = std::fmod(HeadingRadians, 2.0 * Pi);
		if (H > Pi) { H -= 2.0 * Pi; }
		if (H < -Pi) { H += 2.0 * Pi; }
		return H * Smooth((T01 - 0.6) / 0.4);
	}

	/**
	 * The Drop: from far above (StartAltitudeM, looking straight down) to a low approach behind the start, looking along its heading.
	 * T01 is 0..1 over the 8 s. Altitude falls exponentially, so every third of the shot feels like a different scale.
	 * Target is the start point (ground height as Z); HeadingRadians is clockwise from north.
	 */
	inline FGTChaseCameraPose Drop(const FGTVec3& Target, double HeadingRadians, double StartAltitudeM, double ArrivalAltitudeM, double ArrivalBackoffM, double T01)
	{
		const double T = Smooth(T01);
		const double Alt = std::exp(GT::Lerp(std::log(std::max(StartAltitudeM, 1.0)), std::log(std::max(ArrivalAltitudeM, 1.0)), T));
		const double Back = ArrivalBackoffM * Smooth((T01 - 0.55) / 0.45);
		const FGTVec3 Heading(std::sin(HeadingRadians), std::cos(HeadingRadians), 0.0);
		const FGTVec3 From = Target - Heading * Back + FGTVec3(0.0, 0.0, Alt);
		// Look down at first, then lift the gaze to the horizon ahead.
		const double Gaze = Smooth((T01 - 0.35) / 0.65);
		const FGTVec3 At = Target + Heading * (ArrivalBackoffM * 0.5 + 400.0 * Gaze) + FGTVec3(0.0, 0.0, 0.0);
		const double UpAz = DropUpAzimuthRadians(HeadingRadians, T01);
		const FGTVec3 UpOnScreen(std::sin(UpAz), std::cos(UpAz), 0.0);   // north up from space, turning to the heading only in the last stretch
		FGTChaseCameraPose P = LookAt(From, At, GT::Lerp(55.0, 75.0, Smooth(T01)), UpOnScreen);
		if (Gaze < 0.02) { P.ForwardDir = FGTVec3(0.0, 0.0, -1.0); P.UpDir = UpOnScreen; }
		return P;
	}

	/** Brief: an oblique view of the whole mission area from the south-west, with a slow sway. */
	inline FGTChaseCameraPose Brief(const FGTVec3& Center, double ExtentM, double TimeSeconds)
	{
		const double Sway = 0.12 * std::sin(TimeSeconds * 0.35);
		const double A = GT::DegToRad(225.0) + Sway;   // from the south-west
		const double R = 0.75 * ExtentM;
		return LookAt(Center + FGTVec3(std::cos(A) * R, std::sin(A) * R, 0.55 * ExtentM), Center, 58.0);
	}

	/** Debrief: straight down on the mission area, north up, wide enough for the whole extent. */
	inline FGTChaseCameraPose TopDown(const FGTVec3& Center, double ExtentM, double FovDegrees = 50.0)
	{
		const double H = 0.5 * ExtentM / std::tan(GT::DegToRad(0.5 * FovDegrees)) * 1.05;
		FGTChaseCameraPose P;
		P.PositionM = Center + FGTVec3(0.0, 0.0, H);
		P.ForwardDir = FGTVec3(0.0, 0.0, -1.0);
		P.UpDir = FGTVec3(0.0, 1.0, 0.0);
		P.FovDegrees = FovDegrees;
		return P;
	}

	/** Radius of the scan orbit: Approach 122 m, Arc 64 m, Close 30 m (the storyboard's three readouts), smoothly joined. */
	inline double ScanRadiusM(double T01)
	{
		if (T01 < 0.25) { return GT::Lerp(122.0, 64.0, Smooth(T01 / 0.25)); }
		if (T01 < 0.7) { return 64.0; }
		return GT::Lerp(64.0, 30.0, Smooth((T01 - 0.7) / 0.3));
	}

	/** 05C: a slow arc around the compound while a ring sweeps it, closing in; looks at the mast. Heights stay above the ground
	 *  at the compound plus a clearance. */
	inline FGTChaseCameraPose Scan(const FGTVec3& CompoundCenter, double MastTopM, double StartAngleRadians, double T01, double RadiusScale = 1.0, double HeightAddM = 0.0)
	{
		// RadiusScale and HeightAddM widen and raise the arc for a tall target (a castle on a hill) so the camera clears it; the default is the booth arc.
		const double R = ScanRadiusM(T01) * RadiusScale;
		const double A = StartAngleRadians + GT::DegToRad(200.0) * Smooth(T01);
		const double H = GT::Lerp(26.0, 10.0, Smooth(T01)) + 4.0 + HeightAddM;
		const FGTVec3 From = CompoundCenter + FGTVec3(std::cos(A) * R, std::sin(A) * R, H);
		const FGTVec3 At = CompoundCenter + FGTVec3(0.0, 0.0, 0.5 * MastTopM);
		return LookAt(From, At, GT::Lerp(60.0, 50.0, Smooth(T01)));
	}

	/** Smooth blend between two poses (position and direction vectors, FOV): used between shots. */
	inline FGTChaseCameraPose Blend(const FGTChaseCameraPose& A, const FGTChaseCameraPose& B, double T01)
	{
		const double T = Smooth(T01);
		FGTChaseCameraPose P;
		P.PositionM = A.PositionM * (1.0 - T) + B.PositionM * T;
		P.ForwardDir = (A.ForwardDir * (1.0 - T) + B.ForwardDir * T).GetSafeNormal(1.e-6, B.ForwardDir);
		P.UpDir = (A.UpDir * (1.0 - T) + B.UpDir * T).GetSafeNormal(1.e-6, B.UpDir);
		P.FovDegrees = GT::Lerp(A.FovDegrees, B.FovDegrees, T);
		return P;
	}

	// -----------------------------------------------------------------------------------------------------------------
	// Terrain clearance. Every cinematic camera stays at least MarginM above the highest ground in a stencil around it (a camera that
	// sits at the rendered terrain's mercy is a camera inside a ridge: the baked raster and the rendered terrain differ by about
	// 1.7 m RMS and up to 8.6 m at steep edges, so the margin is 25 m), looks ahead along its own path and rises BEFORE a ridge, and
	// an orbit shrinks its radius or rises when the circle crosses high ground. The ground comes from the mission's baked raster
	// (IGTGroundQuery), never from Google geometry.
	// -----------------------------------------------------------------------------------------------------------------

	struct FGTShotClearance
	{
		double MarginM = 25.0;           // above the highest ground in the stencil
		double StencilRadiusM = 40.0;    // horizontal extent that must also clear (a wall just beside the camera)
		double LookAheadSeconds = 3.0;   // in shot time: the camera rises this early before a ridge on its path
		int WindowSamples = 16;
		double MaxOrbitRaiseFraction = 0.5;   // an orbit rises at most this fraction of its radius before it shrinks instead
	};

	/** Highest known ground within the stencil radius of (East, North): the point itself and five rings of 16 points. False if none is known. */
	inline bool GroundMaxAround(const IGTGroundQuery& Ground, double East, double North, double RadiusM, double& OutMax)
	{
		bool bAny = false;
		double Max = -1.e30;
		double H = 0.0;
		if (Ground.GetGroundHeightM(East, North, H)) { Max = H; bAny = true; }
		for (int Ring = 1; Ring <= 5; ++Ring)
		{
			const double R = RadiusM * Ring / 5.0;
			for (int K = 0; K < 16; ++K)
			{
				const double A = GT::Pi * 2.0 * K / 16.0 + 0.3 * Ring;
				if (Ground.GetGroundHeightM(East + R * std::cos(A), North + R * std::sin(A), H)) { Max = std::max(Max, H); bAny = true; }
			}
		}
		OutMax = Max;
		return bAny;
	}

	/** Metres the camera must rise to clear the terrain at its current position (0 when clear or when the ground is unknown). */
	inline double RiseNeeded(const IGTGroundQuery& Ground, const FGTVec3& Position, const FGTShotClearance& C)
	{
		double Max = 0.0;
		if (!GroundMaxAround(Ground, Position.X, Position.Y, C.StencilRadiusM, Max)) { return 0.0; }
		return std::max(0.0, Max + C.MarginM - Position.Z);
	}

	/**
	 * Evaluates a shot at parameter T and lifts it so that it clears the terrain now AND along the next LookAhead of the shot: the rise
	 * is the largest rise needed at any sample of [T, T + LookAhead] (a sliding maximum of a continuous function, so it is continuous).
	 * Shot(T) returns the unraised pose. When bHasAim, the camera keeps looking at Aim after it rises. Without a ground query the
	 * shot is returned as is.
	 */
	template <class ShotFn>
	inline FGTChaseCameraPose Cleared(ShotFn&& Shot, double T, double LookAheadParam, const IGTGroundQuery* Ground, const FGTShotClearance& C, bool bHasAim, const FGTVec3& Aim)
	{
		FGTChaseCameraPose Pose = Shot(T);
		if (!Ground) { return Pose; }
		double Rise = 0.0;
		for (int K = 0; K <= C.WindowSamples; ++K)
		{
			const FGTChaseCameraPose Ahead = Shot(T + LookAheadParam * K / C.WindowSamples);
			Rise = std::max(Rise, RiseNeeded(*Ground, Ahead.PositionM, C));
		}
		if (Rise > 0.0)
		{
			Pose.PositionM.Z += Rise;
			if (bHasAim) { Pose.ForwardDir = (Aim - Pose.PositionM).GetSafeNormal(1.e-8, Pose.ForwardDir); }
		}
		return Pose;
	}

	/**
	 * Orbit that never goes through a ridge: the camera height is constant, raised to clear the highest ground (plus stencil and margin)
	 * on the WHOLE circle; if that needs more than MaxOrbitRaiseFraction of the radius, the radius shrinks (85 percent steps, down to
	 * 35 percent) until it does, and when nothing fits the cheapest circle is used with the full rise.
	 */
	inline FGTChaseCameraPose OrbitSafe(const FGTVec3& Center, double RadiusM, double HeightAboveM, double LookHeightM, double StartAngleRadians, double RadiansPerSecond, double TimeSeconds,
		double FovDegrees, const IGTGroundQuery* Ground, const FGTShotClearance& C)
	{
		double Radius = RadiusM;
		double Z = Center.Z + HeightAboveM;
		if (Ground)
		{
			const double BaseZ = Z;
			double BestRaise = 1.e30, BestRadius = RadiusM, BestZ = Z;
			bool bChosen = false;
			double R = RadiusM;
			for (int Step = 0; Step < 8; ++Step, R *= 0.85)
			{
				double Need = -1.e30;
				bool bAny = false;
				for (int K = 0; K < 120; ++K)
				{
					const double A = GT::Pi * 2.0 * K / 120.0;
					double Max = 0.0;
					if (GroundMaxAround(*Ground, Center.X + R * std::cos(A), Center.Y + R * std::sin(A), C.StencilRadiusM, Max)) { Need = std::max(Need, Max + C.MarginM); bAny = true; }
				}
				const double Raise = bAny ? std::max(0.0, Need - BaseZ) : 0.0;
				if (Raise < BestRaise) { BestRaise = Raise; BestRadius = R; BestZ = std::max(BaseZ, Need); }
				if (Raise <= C.MaxOrbitRaiseFraction * R) { Radius = R; Z = std::max(BaseZ, Need); bChosen = true; break; }
			}
			if (!bChosen) { Radius = BestRadius; Z = BestZ; }
		}
		auto Shot = [&](double T)
		{
			const double A = StartAngleRadians + RadiansPerSecond * T;
			return LookAt(FGTVec3(Center.X + std::cos(A) * Radius, Center.Y + std::sin(A) * Radius, Z), Center + FGTVec3(0.0, 0.0, LookHeightM), FovDegrees);
		};
		// A final guard on the path itself (the circle search above is the plan; this makes the guarantee unconditional).
		return Cleared(Shot, TimeSeconds, 0.0, Ground, C, true, Center + FGTVec3(0.0, 0.0, LookHeightM));
	}

	/** Brief oblique view with terrain clearance and look-ahead. */
	inline FGTChaseCameraPose BriefSafe(const FGTVec3& Center, double ExtentM, double TimeSeconds, const IGTGroundQuery* Ground, const FGTShotClearance& C)
	{
		return Cleared([&](double T) { return Brief(Center, ExtentM, T); }, TimeSeconds, C.LookAheadSeconds, Ground, C, true, Center);
	}

	/** Scan arc with terrain clearance and look-ahead (T01 is 0..1 over ScanSeconds). */
	inline FGTChaseCameraPose ScanSafe(const FGTVec3& CompoundCenter, double MastTopM, double StartAngleRadians, double T01, double ScanSeconds, const IGTGroundQuery* Ground, const FGTShotClearance& C, double RadiusScale = 1.0, double HeightAddM = 0.0)
	{
		const FGTVec3 Aim = CompoundCenter + FGTVec3(0.0, 0.0, 0.5 * MastTopM);
		return Cleared([&](double T) { return Scan(CompoundCenter, MastTopM, StartAngleRadians, std::min(T, 1.0), RadiusScale, HeightAddM); }, T01, C.LookAheadSeconds / std::max(ScanSeconds, 1.0), Ground, C, true, Aim);
	}

	/**
	 * TARGET ACQUISITION over-the-shoulder shot (Jake, 2026-11-13): the camera sits behind the aircraft along its flight heading, a little to the
	 * right and just above it, and looks AT THE TARGET, which is dead centre where the UI draws its ring and lock-on brackets. Relay reached means the
	 * aircraft is nearly over the target, so the camera backs off in proportion to the height above it (3 x, 40 to 220 m) to keep both the target and the
	 * aircraft in frame instead of looking straight down. Over StateSeconds it creeps 20 percent closer and tightens the lens (a slow lock-on). Only a
	 * pose: the aircraft is frozen on its rails during the sequence. Terrain clearance keeps the camera above ridges and still aims at the target.
	 */
	inline FGTChaseCameraPose AcquireShot(const FGTVec3& AircraftPos, const FGTVec3& Target, const FGTVec3& HeadingDir, double StateSeconds, const IGTGroundQuery* Ground, const FGTShotClearance& C, double MinEyeAboveTargetM = 0.0,
		double BackOverrideM = 0.0)
	{
		const FGTVec3 Dir = FGTVec3(HeadingDir.X, HeadingDir.Y, 0.0).GetSafeNormal(1.e-6, FGTVec3(0.0, 1.0, 0.0));
		const FGTVec3 Right = Dir.Cross(FGTVec3::Up()).GetSafeNormal(1.e-8, FGTVec3(1.0, 0.0, 0.0));
		const double Creep = Smooth(GT::Clamp(StateSeconds / 8.0, 0.0, 1.0));
		const double Height = std::max(AircraftPos.Z - Target.Z, 0.0);
		// BackOverrideM (a scan layout's acquire_back_m, 2026-11-29): a target far above the aircraft (a skyscraper) wants the eye well back so the whole target is in frame; 0 = the height rule.
		const double Back = (BackOverrideM > 0.0 ? BackOverrideM : GT::Clamp(3.0 * Height, 40.0, 220.0)) * GT::Lerp(1.0, 0.8, Creep);
		FGTVec3 Eye = AircraftPos - Dir * Back + Right * 8.0 + FGTVec3(0.0, 0.0, 6.0);
		// A captured scene on the rim: the aircraft arrives low, so the plain shot looks UP at the scene's base (2026-11-19). Lift the eye to this far above the aim point, so it looks down on it.
		if (MinEyeAboveTargetM > 0.0) { Eye.Z = std::max(Eye.Z, Target.Z + MinEyeAboveTargetM); }
		return Cleared([&](double) { return LookAt(Eye, Target, GT::Lerp(62.0, 54.0, Creep)); }, 0.0, 0.0, Ground, C, true, Target);
	}

	/** Drop with terrain clearance and look-ahead (T01 over DropSeconds). */
	inline FGTChaseCameraPose DropSafe(const FGTVec3& Target, double HeadingRadians, double StartAltitudeM, double ArrivalAltitudeM, double ArrivalBackoffM, double T01, double DropSeconds,
		const IGTGroundQuery* Ground, const FGTShotClearance& C)
	{
		return Cleared([&](double T) { return Drop(Target, HeadingRadians, StartAltitudeM, ArrivalAltitudeM, ArrivalBackoffM, std::min(T, 1.0)); }, T01, C.LookAheadSeconds / std::max(DropSeconds, 1.0), Ground, C, false, FGTVec3());
	}

	/** Top-down map view: raised, if needed, above the highest ground in the whole extent. */
	inline FGTChaseCameraPose TopDownSafe(const FGTVec3& Center, double ExtentM, const IGTGroundQuery* Ground, const FGTShotClearance& C, double FovDegrees = 50.0)
	{
		FGTChaseCameraPose P = TopDown(Center, ExtentM, FovDegrees);
		if (Ground)
		{
			double Max = -1.e30;
			bool bAny = false;
			for (int I = 0; I <= 24; ++I)
			{
				for (int J = 0; J <= 24; ++J)
				{
					double H = 0.0;
					if (Ground->GetGroundHeightM(Center.X + ExtentM * (I / 24.0 - 0.5), Center.Y + ExtentM * (J / 24.0 - 0.5), H)) { Max = std::max(Max, H); bAny = true; }
				}
			}
			if (bAny && P.PositionM.Z < Max + C.MarginM) { P.PositionM.Z = Max + C.MarginM; }
		}
		return P;
	}

	/**
	 * Blend between two shots (or from the chase camera) that cannot cut through terrain in between: the blended pose is lifted to clear
	 * the ground with a margin that grows with the blend (none at the start, which may be the low chase camera, the full margin at the
	 * end), so the first frame does not pop.
	 */
	inline FGTChaseCameraPose BlendSafe(const FGTChaseCameraPose& A, const FGTChaseCameraPose& B, double T01, const IGTGroundQuery* Ground, const FGTShotClearance& C)
	{
		const FGTChaseCameraPose P = Blend(A, B, T01);
		if (!Ground) { return P; }
		FGTShotClearance Scaled = C;
		Scaled.MarginM = C.MarginM * Smooth(T01);
		FGTChaseCameraPose Out = P;
		Out.PositionM.Z += RiseNeeded(*Ground, P.PositionM, Scaled);
		return Out;
	}

	/** Geometry of a mission that the booth shots need (all in the flight core's ENU frame). */
	struct FGTShotContext
	{
		FGTVec3 MapCenter;
		double MapExtentM = 1000.0;
		FGTVec3 RouteCenter;
		double RouteExtentM = 1000.0;
		FGTVec3 CompoundCenter;
		double MastTopM = 26.0;
		/** Where the Scan orbits and where the Acquire locks on, when that is not CompoundCenter: the pick of a layout over a splat target. Used only while bScanCenter. */
		FGTVec3 ScanCenter;
		bool bScanCenter = false;
		FGTVec3 Start;
		double StartHeadingRadians = 0.0;
		double ScanStartAngleRadians = 0.0;
		/** The Scan arc's widening and extra height for the target on this mission (a layout's ScanRadiusScale and ScanHeightAddM); 1 and 0 are the booth arc. */
		double ScanRadiusScale = 1.0;
		double ScanHeightAddM = 0.0;
		/** The Acquire shot's minimum eye height above its aim point; a layout without its own value makes it equal to ScanHeightAddM, the earlier behaviour. */
		double AcquireEyeAddM = 0.0;
		/** Optional Acquire knobs of a scan layout (0 = the booth defaults): how far behind the aircraft the eye sits, and the terrain-clearance stencil radius and margin of the Acquire eye
		 *  (a city street: the walls beside the eye need not lift it over the roofs). */
		double AcquireBackM = 0.0;
		double AcquireStencilM = 0.0;
		double AcquireMarginM = 0.0;
		/** Optional Recap orbit of a scan layout (RecapRadiusM > 0): it circles ScanCenter (the pick) at this radius, camera height above it and look height above it, instead of the 70 m orbit
		 *  around the relay (which, beside a skyscraper, climbs far over its roof and looks straight down). */
		double RecapRadiusM = 0.0;
		double RecapHeightM = 0.0;
		double RecapLookM = 0.0;
		const IGTGroundQuery* Ground = nullptr;
		FGTShotClearance Clearance;
		double DropSeconds = 8.0;
		double ScanSeconds = 8.0;
		/** Globe view: the camera direction (unit vector from the Earth's centre) in the loaded mission's East/North/Up frame. Default straight above the anchor. */
		FGTVec3 GlobeDirEnu = FGTVec3(0.0, 0.0, 1.0);
	};

	// The booth shots, with the parameters the director uses. TimeSeconds is the shot clock; T01 the progress through a timed state.
	inline FGTChaseCameraPose WallShot(const FGTShotContext& X, double TimeSeconds)
	{
		return OrbitSafe(X.MapCenter, 0.35 * X.MapExtentM, 0.12 * X.MapExtentM + 60.0, 0.0, 0.6, 0.04, TimeSeconds, 60.0, X.Ground, X.Clearance);
	}
	/** Globe view (Docs/GroundTruth/GLOBE_PICKER.md): the globe seen from kGlobeAltitudeM straight above the mission anchor, north up, with a slow
	 *  breathing in altitude so the picture is alive. The Drop starts from the same height and field of view, so Choose to Drop has no cut. */
	constexpr double kGlobeAltitudeM = 16500000.0;
	constexpr double kGlobeFovDegrees = 55.0;
	inline FGTChaseCameraPose GlobeView(const FGTVec3& Center, double TimeSeconds)
	{
		FGTChaseCameraPose P;
		P.PositionM = FGTVec3(Center.X, Center.Y, kGlobeAltitudeM * (1.0 + 0.012 * std::sin(TimeSeconds * 0.35)));
		P.ForwardDir = FGTVec3(0.0, 0.0, -1.0);
		P.UpDir = FGTVec3(0.0, 1.0, 0.0);
		P.FovDegrees = kGlobeFovDegrees;
		return P;
	}
	/** The Choose view: GlobeView, but looking from direction X.GlobeDirEnu so the picked pin sits at the centre (the Earth's centre is at (0, 0, -R) in the mission frame). */
	inline double GlobeDistanceM(double /*TimeSeconds*/) { return GTGlobe::kEarthRadiusM + kGlobeAltitudeM; }   // constant orbit radius: the view only turns around the Earth, never changes height (Jake 2026-11-18)
	inline FGTChaseCameraPose ChooseShot(const FGTShotContext& X, double TimeSeconds)
	{
		FGTChaseCameraPose P;
		const FGTVec3 D = X.GlobeDirEnu;
		const double Dist = GlobeDistanceM(TimeSeconds);
		P.PositionM = FGTVec3(D.X * Dist, D.Y * Dist, D.Z * Dist - GTGlobe::kEarthRadiusM);
		P.ForwardDir = FGTVec3(-D.X, -D.Y, -D.Z);
		const double NorthDotD = D.Y;   // north (0,1,0) minus its component along D
		FGTVec3 Up(-NorthDotD * D.X, 1.0 - NorthDotD * D.Y, -NorthDotD * D.Z);
		const double Len = std::sqrt(Up.X * Up.X + Up.Y * Up.Y + Up.Z * Up.Z);
		P.UpDir = Len > 1e-9 ? FGTVec3(Up.X / Len, Up.Y / Len, Up.Z / Len) : FGTVec3(0.0, 1.0, 0.0);
		P.FovDegrees = kGlobeFovDegrees;
		P.bTangentFrame = true;
		return P;
	}
	inline FGTChaseCameraPose DropShot(const FGTShotContext& X, double T01)
	{
		const double Arrival = GT::Clamp(0.25 * X.MapExtentM, 60.0, 600.0);
		return DropSafe(X.Start, X.StartHeadingRadians, kGlobeAltitudeM, Arrival, 0.5 * Arrival, T01, X.DropSeconds, X.Ground, X.Clearance);
	}
	inline FGTChaseCameraPose BriefShot(const FGTShotContext& X, double TimeSeconds) { return BriefSafe(X.MapCenter, X.MapExtentM, TimeSeconds, X.Ground, X.Clearance); }
	inline FGTChaseCameraPose ScanShot(const FGTShotContext& X, double T01) { return ScanSafe(X.bScanCenter ? X.ScanCenter : X.CompoundCenter, X.MastTopM, X.ScanStartAngleRadians, T01, X.ScanSeconds, X.Ground, X.Clearance, X.ScanRadiusScale, X.ScanHeightAddM); }
	inline FGTChaseCameraPose DebriefShot(const FGTShotContext& X) { return TopDownSafe(X.RouteCenter, X.RouteExtentM, X.Ground, X.Clearance); }
	inline FGTChaseCameraPose RecapShot(const FGTShotContext& X, double TimeSeconds)
	{
		// A scan layout may ask for its own Recap orbit around the pick (a skyscraper beside the relay); without it the booth orbit around the relay, as before.
		if (X.RecapRadiusM > 0.0 && X.bScanCenter) { return OrbitSafe(X.ScanCenter, X.RecapRadiusM, X.RecapHeightM, X.RecapLookM, 0.8, 0.12, TimeSeconds, 60.0, X.Ground, X.Clearance); }
		return OrbitSafe(X.CompoundCenter, 70.0, 30.0, 8.0, 0.8, 0.12, TimeSeconds, 60.0, X.Ground, X.Clearance);
	}
}
