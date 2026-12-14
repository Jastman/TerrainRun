#pragma once

// TERRAIN RUN ARCADE: ANTIPODE's flight ceiling and the near-space look (Jake, 2026-12-11: "cruises about 120,000 ft, can push to about 150,000 ft, hard mission cap 275,000 ft, like the
// MSFS version"). Plain C++, header-only, tested in GroundTruthTests/Test_ArcadeCeiling.cpp. Altitudes are metres above the ellipsoid (Position.Z); the HUD shows feet.
//   up to 120,000 ft   full authority (cruise)
//   to 150,000 ft      thrust and lift thin out: the climb authority falls to 0.2
//   above ~165,000 ft  no authority: a climb in progress bleeds off under gravity and drag-free coasting (a zoom climb can carry the jet further, as a ballistic arc)
//   275,000 ft         the hard cap: the jet may not go higher
// Picture: the sky darkens to black with stars, the horizon keeps a thin glow, haze and clouds fall away (NearSpace below).

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

namespace GTArcade
{
	inline constexpr double kFeetPerMetre = 3.280839895;
	inline constexpr double kCruiseCeilingFt = 120000.0;
	inline constexpr double kServiceCeilingFt = 150000.0;
	inline constexpr double kPoweredLimitFt = 165000.0;
	inline constexpr double kHardCapFt = 275000.0;
	inline double MetresToFeet(double M) { return M * kFeetPerMetre; }
	inline double FeetToMetres(double Ft) { return Ft / kFeetPerMetre; }

	inline double CeilingSmooth(double A, double B, double X)
	{
		const double T = std::min(std::max((X - A) / (B - A), 0.0), 1.0);
		return T * T * (3.0 - 2.0 * T);
	}

	/** 1 up to the cruise ceiling, 0.2 at the service ceiling, 0 from the powered limit up: how much of its thrust and lift the jet has. */
	inline double CeilingAuthority(double AltitudeM)
	{
		const double Ft = MetresToFeet(AltitudeM);
		if (Ft <= kCruiseCeilingFt) { return 1.0; }
		if (Ft <= kServiceCeilingFt) { return 1.0 - 0.8 * CeilingSmooth(kCruiseCeilingFt, kServiceCeilingFt, Ft); }
		return 0.2 * (1.0 - CeilingSmooth(kServiceCeilingFt, kPoweredLimitFt, Ft));
	}

	/** The new vertical speed (m/s, up positive) after one step: while the authority is under 1 a climb bleeds off at up to 25 m/s^2; nothing pushes the jet through the hard cap. */
	inline double CeilingVerticalSpeed(double AltitudeM, double VerticalMps, double Dt)
	{
		double V = VerticalMps;
		if (V > 0.0) { V = std::max(0.0, V - (1.0 - CeilingAuthority(AltitudeM)) * 25.0 * Dt); }
		if (MetresToFeet(AltitudeM) >= kHardCapFt && V > 0.0) { V = 0.0; }
		return V;
	}

	/** A factor (0.55..1) on the Mach cap: the engines only have thin air to work with near the ceiling. */
	inline double CeilingSpeedScale(double AltitudeM) { return 0.55 + 0.45 * CeilingAuthority(AltitudeM); }

	/** "120,000 FT" */
	inline std::string FeetText(double AltitudeM)
	{
		const long long Ft = std::llround(std::max(0.0, MetresToFeet(AltitudeM)));
		std::string Digits = std::to_string(Ft), Out;
		for (size_t I = 0; I < Digits.size(); ++I)
		{
			if (I > 0 && (Digits.size() - I) % 3 == 0) { Out += ','; }
			Out += Digits[I];
		}
		return Out + " FT";
	}

	/** The near-space look, each 0..1, from the altitude. The sky is black with stars by about 100,000 ft; the clouds are gone by 55,000 ft (the top of the troposphere is 11 km); haze and fog are
	 *  thin by 80,000 ft; the horizon glow stays as a thin band. */
	struct FNearSpace
	{
		double Atmosphere = 1.0;     // scattering strength: 1 at the ground, about 0.03 in space
		double Stars = 0.0;
		double Clouds = 1.0;         // 0 hides them
		double Haze = 1.0;           // scale of fog / aerial perspective
		double HorizonGlow = 0.0;    // thin glow band at the limb, strongest where the sky has gone dark
	};
	inline FNearSpace NearSpaceAt(double AltitudeM)
	{
		const double Ft = MetresToFeet(AltitudeM);
		FNearSpace N;
		N.Atmosphere = 0.03 + 0.97 * std::exp(-std::max(0.0, AltitudeM - 9000.0) / 5500.0) * (1.0 - CeilingSmooth(60000.0, 150000.0, Ft));
		N.Stars = CeilingSmooth(70000.0, 130000.0, Ft);
		N.Clouds = 1.0 - CeilingSmooth(35000.0, 55000.0, Ft);
		N.Haze = 1.0 - CeilingSmooth(20000.0, 90000.0, Ft) * 0.95;
		N.HorizonGlow = CeilingSmooth(60000.0, 120000.0, Ft);
		return N;
	}
}
