// PETREL's propeller sound mechanics (Audio/GTPropSound.h, 2026-12-14). Nothing here says how it sounds; Jake's ears are the judge (Tools/audio_audition renders the sweeps).
#include "GTTestHarness.h"
#include "Audio/GTPropSound.h"

#include <cmath>

using namespace GTTest;

GT_TEST(audio_prop_pitch_rises_smoothly_with_power_and_stays_a_small_prop)
{
	double Last = 0.0;
	for (int I = 0; I <= 100; ++I)
	{
		const double Hz = GTPropSound::BladePassHz(I / 100.0, 0.0, 0.0);
		GT_CHECK(Hz > Last);                       // monotonic in power
		if (I > 0) { GT_CHECK(Hz - Last < 2.0); }  // no step bigger than 2 Hz per 1% of power
		Last = Hz;
	}
	GT_CHECK(std::fabs(GTPropSound::BladePassHz(0.0, 0.0, 0.0) - 62.0) < 1e-9);
	GT_CHECK(std::fabs(GTPropSound::BladePassHz(1.0, 0.0, 0.0) - 190.0) < 1e-9);
	GT_CHECK(GTPropSound::BladePassHz(1.0, 1.0, 0.0) > GTPropSound::BladePassHz(1.0, 0.0, 0.0));
	GT_CHECK(GTPropSound::BladePassHz(1.0, 1.0, 0.0) < 205.0);   // boost adds a few percent, not a different engine
	GT_CHECK(GTPropSound::BladePassHz(-3.0, 0.0, 0.0) == GTPropSound::BladePassHz(0.0, 0.0, 0.0));   // out-of-range power is clamped
}

GT_TEST(audio_prop_shaft_spools_instead_of_stepping)
{
	// A full-stick slam from idle: after 20 ms the shaft has moved only a few percent, it passes half way within the spool time and reaches 95% inside about a second.
	double P = 0.0;
	double Half = -1.0, NinetyFive = -1.0, WorstHzPerStep = 0.0, PrevHz = GTPropSound::BladePassHz(0.0, 0.0, 0.0);
	for (int I = 1; I <= 300; ++I)
	{
		P = GTPropSound::SpoolStep(P, 1.0, 0.01);
		const double Hz = GTPropSound::BladePassHz(P, 0.0, 0.0);
		WorstHzPerStep = std::max(WorstHzPerStep, Hz - PrevHz);
		PrevHz = Hz;
		if (I == 2) { GT_CHECK(P < 0.08); }
		if (Half < 0.0 && P >= 0.5) { Half = I * 0.01; }
		if (NinetyFive < 0.0 && P >= 0.95) { NinetyFive = I * 0.01; }
	}
	GT_CHECK(Half > 0.1 && Half < 0.35);
	GT_CHECK(NinetyFive > 0.5 && NinetyFive < 1.2);
	GT_CHECK(WorstHzPerStep < 5.0);   // under 5 Hz per 10 ms: a glide, not a jump
	// Coming back down is slower than going up.
	double Q = 1.0; double DownHalf = -1.0;
	for (int I = 1; I <= 300 && DownHalf < 0.0; ++I) { Q = GTPropSound::SpoolStep(Q, 0.0, 0.01); if (Q <= 0.5) { DownHalf = I * 0.01; } }
	GT_CHECK(DownHalf > Half);
}

GT_TEST(audio_prop_drift_is_a_fraction_of_a_percent_and_never_warbles)
{
	double Lo = 1.0, Hi = -1.0, WorstStep = 0.0, Prev = GTPropSound::Drift(0.0);
	for (int I = 1; I <= 6000; ++I)   // 60 s at 10 ms
	{
		const double D = GTPropSound::Drift(I * 0.01);
		Lo = std::min(Lo, D); Hi = std::max(Hi, D);
		WorstStep = std::max(WorstStep, std::fabs(D - Prev));
		Prev = D;
	}
	GT_CHECK(Hi < 0.006 && Lo > -0.006);
	GT_CHECK(WorstStep < 0.0005);   // 0.05% per 10 ms: far under a vibrato
}

GT_TEST(audio_prop_nothing_reaches_the_ear_piercing_range)
{
	for (int I = 0; I <= 100; ++I)
	{
		const double Hz = GTPropSound::BladePassHz(I / 100.0, 1.0, 0.0055);
		for (int N = 1; N <= GTPropSound::kHarmonics; ++N)
		{
			const double Fade = GTPropSound::HarmonicFade(N, Hz);
			GT_CHECK(Fade >= 0.0 && Fade <= 1.0);
			if (N * Hz >= GTPropSound::kHarmonicLimitHz) { GT_CHECK(Fade == 0.0); }   // gone before 3.3 kHz
			if (N * Hz <= GTPropSound::kHarmonicLimitHz - 1100.0) { GT_CHECK(Fade == 1.0); }
		}
	}
	GT_CHECK(GTPropSound::NoiseCutoffHz(0.0) < GTPropSound::NoiseCutoffHz(1.0));
	GT_CHECK(GTPropSound::NoiseCutoffHz(1.0) < 2000.0);
}
