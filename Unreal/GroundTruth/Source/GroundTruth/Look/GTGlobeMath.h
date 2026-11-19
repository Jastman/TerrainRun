#pragma once

// GTGlobeMath: the globe picker's view geometry, plain C++ (no Unreal). A globe view is "the camera looks at the Earth's centre from a point
// above (CenterLat, CenterLon)", north up. The same numbers give (1) the camera pose in a mission's local East/North/Up frame (so the real
// Cesium globe fills the frame) and (2) the 0..1 screen position of a pin at any latitude/longitude (so the UI draws pins on the real globe).
// Spherical Earth (6,371 km): about 2 px of error at the limb at 1080 p, fine for pins. See Docs/GroundTruth/GLOBE_PICKER.md.

#include <cmath>

namespace GTGlobe
{
	constexpr double kEarthRadiusM = 6371008.8;
	constexpr double kDeg = 3.14159265358979323846 / 180.0;

	struct V3 { double X = 0.0, Y = 0.0, Z = 0.0; };
	inline double Dot(const V3& A, const V3& B) { return A.X * B.X + A.Y * B.Y + A.Z * B.Z; }

	/** Unit vector from the Earth's centre toward (lat, lon), Earth-fixed (X to lon 0, Z to the north pole). */
	inline V3 Unit(double LatDeg, double LonDeg)
	{
		const double La = LatDeg * kDeg, Lo = LonDeg * kDeg;
		return {std::cos(La) * std::cos(Lo), std::cos(La) * std::sin(Lo), std::sin(La)};
	}
	inline V3 East(double LonDeg) { const double Lo = LonDeg * kDeg; return {-std::sin(Lo), std::cos(Lo), 0.0}; }
	inline V3 North(double LatDeg, double LonDeg)
	{
		const double La = LatDeg * kDeg, Lo = LonDeg * kDeg;
		return {-std::sin(La) * std::cos(Lo), -std::sin(La) * std::sin(Lo), std::cos(La)};
	}

	/** The globe camera: looks at the Earth's centre from DistanceM above the centre (not above the surface), horizontal field of view. */
	struct FView
	{
		double CenterLatDeg = 0.0, CenterLonDeg = 0.0;
		double DistanceM = kEarthRadiusM + 16500000.0;
		double FovDegrees = 55.0;
		double Aspect = 16.0 / 9.0;   // width / height of the picture
	};

	struct FScreenPin
	{
		double X = 0.5, Y = 0.5;   // 0..1, origin top left
		double Facing = 0.0;       // > 0: on the near side of the globe (cosine of the angle to the horizon, 0 at the limb)
		bool bOnScreen = false;    // near side AND inside the picture
	};

	inline FScreenPin Project(const FView& V, double LatDeg, double LonDeg)
	{
		FScreenPin Out;
		const V3 D = Unit(V.CenterLatDeg, V.CenterLonDeg);
		const V3 U = Unit(LatDeg, LonDeg);
		const double Cos = Dot(U, D);
		const double Horizon = kEarthRadiusM / V.DistanceM;   // cos of the angle where the surface turns away from the camera
		Out.Facing = Cos - Horizon;
		const double Z = V.DistanceM - kEarthRadiusM * Cos;   // distance along the view axis
		const double Xc = kEarthRadiusM * Dot(U, East(V.CenterLonDeg)) / Z;
		const double Yc = kEarthRadiusM * Dot(U, North(V.CenterLatDeg, V.CenterLonDeg)) / Z;
		const double T = std::tan(0.5 * V.FovDegrees * kDeg);
		Out.X = 0.5 + 0.5 * Xc / T;
		Out.Y = 0.5 - 0.5 * Yc * V.Aspect / T;
		Out.bOnScreen = Out.Facing > 0.0 && Out.X > 0.0 && Out.X < 1.0 && Out.Y > 0.0 && Out.Y < 1.0;
		return Out;
	}

	/** The view direction (unit vector from the Earth's centre toward the camera) in the local East/North/Up frame of a mission anchored at (AnchorLat, AnchorLon). */
	inline V3 DirectionInAnchorEnu(const V3& EarthFixedDir, double AnchorLatDeg, double AnchorLonDeg)
	{
		return {Dot(EarthFixedDir, East(AnchorLonDeg)), Dot(EarthFixedDir, North(AnchorLatDeg, AnchorLonDeg)), Dot(EarthFixedDir, Unit(AnchorLatDeg, AnchorLonDeg))};
	}

	/** Shortest signed longitude difference B - A in degrees (-180..180). */
	inline double LonDelta(double ADeg, double BDeg)
	{
		double D = std::fmod(BDeg - ADeg, 360.0);
		if (D > 180.0) { D -= 360.0; }
		if (D < -180.0) { D += 360.0; }
		return D;
	}
}
