#pragma once

#include <cstdint>

#include "Flight/GTMath.h"

/** Small deterministic generator (xorshift64*), copied from the old FFlightRandom so ghosts and tests are reproducible
 *  without engine random streams. Identical on every platform for Seed/Next/Uniform; Gaussian uses libm. */
struct FGTRandom
{
	uint64_t State = 0x9E3779B97F4A7C15ull;

	void Seed(uint32_t InSeed)
	{
		State = 0x9E3779B97F4A7C15ull ^ (static_cast<uint64_t>(InSeed) * 0xD1B54A32D192ED03ull);
		if (State == 0) { State = 1; }
		for (int Warm = 0; Warm < 4; ++Warm) { Next(); }
	}
	uint64_t Next()
	{
		State ^= State >> 12;
		State ^= State << 25;
		State ^= State >> 27;
		return State * 0x2545F4914F6CDD1Dull;
	}
	/** [0, 1) */
	double Uniform() { return static_cast<double>(Next() >> 11) * (1.0 / 9007199254740992.0); }
	/** Standard normal. */
	double Gaussian()
	{
		const double U1 = std::max(Uniform(), 1.e-12);
		const double U2 = Uniform();
		return std::sqrt(-2.0 * std::log(U1)) * std::cos(2.0 * GT::Pi * U2);
	}
};
