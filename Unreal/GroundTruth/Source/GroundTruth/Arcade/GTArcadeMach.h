#pragma once

// TERRAIN RUN ARCADE: the Mach number and ANTIPODE's Mach cap (Jake, 2026-12-07: "show Mach in every mode", "max Mach 10.1"). Plain C++, header-only, tested in GroundTruthTests/Test_ArcadeMach.cpp.
// The speed of sound follows the International Standard Atmosphere: 340.3 m/s at 0 m, falling linearly to 295.1 m/s at 11 km, constant above.

namespace GTArcade
{
	inline constexpr double kSoundSeaLevelMps = 340.3;
	inline constexpr double kSoundTropopauseMps = 295.1;
	inline constexpr double kTropopauseM = 11000.0;
	inline constexpr double kAntipodeTopMach = 10.1;

	inline double SpeedOfSoundMps(double AltitudeM)
	{
		const double A = AltitudeM < 0.0 ? 0.0 : (AltitudeM > kTropopauseM ? kTropopauseM : AltitudeM);
		return kSoundSeaLevelMps + (kSoundTropopauseMps - kSoundSeaLevelMps) * (A / kTropopauseM);
	}

	inline double MachNumber(double SpeedMps, double AltitudeM) { return SpeedMps / SpeedOfSoundMps(AltitudeM); }

	/** The speed (m/s) a jet of the given top Mach may not exceed at this altitude: about 2980 m/s for Mach 10.1 above 11 km, more in the thick air below. */
	inline double MachCapMps(double TopMach, double AltitudeM) { return TopMach * SpeedOfSoundMps(AltitudeM); }
}
