// PETREL's propeller sound, the engine-free numbers (2026-12-14): the blade-pass pitch, the spool time of the shaft, the slow speed drift, the harmonic band-limit and the air-noise cutoff.
// Audio/GTFlightSynth.cpp uses these; Test_AudioProp.cpp pins the mechanics (smooth, monotonic, nothing above ~4 kHz). How it sounds is for ears to judge: see Tools/audio_audition.
#pragma once

#include <algorithm>
#include <cmath>

namespace GTPropSound
{
	constexpr double kTwoPi = 6.283185307179586;
	constexpr double kHarmonicLimitHz = 3300.0;   // a harmonic is full strength below this minus 1,100 Hz and gone at this frequency
	constexpr int kHarmonics = 10;

	/** Blade-pass frequency of the two-blade pusher: 62 Hz at idle to 190 Hz at full power (shaft 1,860 to 5,700 rpm), up to 6% more under boost, with the slow drift. */
	inline double BladePassHz(double Spooled, double Boost, double Drift)
	{
		return (62.0 + 128.0 * std::clamp(Spooled, 0.0, 1.0)) * (1.0 + 0.06 * std::clamp(Boost, 0.0, 1.0)) * (1.0 + Drift);
	}
	/** The shaft cannot change speed as fast as the stick: about 0.3 s to spin up, 0.5 s to spin down (the time constant of a first-order follow). */
	inline double SpoolSeconds(bool bSpinningUp) { return bSpinningUp ? 0.30 : 0.50; }
	/** One control step of the spool: Spooled moves toward Target over DtSeconds. */
	inline double SpoolStep(double Spooled, double Target, double DtSeconds)
	{
		const double Tau = SpoolSeconds(Target > Spooled);
		return Spooled + (std::clamp(Target, 0.0, 1.0) - Spooled) * (1.0 - std::exp(-DtSeconds / Tau));
	}
	/** The shaft speed wobbles by a fraction of a percent (two slow sines), so the tone is alive but never warbles. */
	inline double Drift(double ClockSeconds) { return 0.0035 * std::sin(kTwoPi * 0.63 * ClockSeconds) + 0.0022 * std::sin(kTwoPi * 1.71 * ClockSeconds + 1.3); }
	/** Strength of harmonic N (1-based) of a tone at BaseHz: 1 well under the limit, 0 at it, so no harmonic reaches the ear-piercing range and none aliases. */
	inline double HarmonicFade(int N, double BaseHz) { return std::clamp((kHarmonicLimitHz - N * BaseHz) / 1100.0, 0.0, 1.0); }
	/** Cutoff of the air-noise band: it opens up with the shaft speed. */
	inline double NoiseCutoffHz(double Spooled) { return 650.0 + 1150.0 * std::clamp(Spooled, 0.0, 1.0); }
}
