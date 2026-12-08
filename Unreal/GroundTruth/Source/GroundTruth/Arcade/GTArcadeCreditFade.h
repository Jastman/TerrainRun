// TERRAIN RUN ARCADE: the quiet data credit in the flight screens (2026-12-08). Plain C++ (no engine types), tested in GroundTruthTests/Test_ArcadeCredit.cpp.
// The credit that Google Photorealistic 3D Tiles and Cesium World Terrain require stays on screen, but as quietly as it can: tiny, about a quarter opaque, in the bottom-right corner,
// no box. In a free flight it is up for the first seconds of the flight, then gone, and re-shown for a few seconds once a minute. A mission shows only the periodic re-show.
#pragma once

#include <algorithm>
#include <cmath>

namespace GTArcade
{
	inline constexpr double kCreditFirstSeconds = 8.0;     // up from the start of the flight (a free flight) ...
	inline constexpr double kCreditPeriodSeconds = 60.0;   // ... then once per period ...
	inline constexpr double kCreditShowSeconds = 3.0;      // ... for this long
	inline constexpr double kCreditEdgeSeconds = 0.5;      // fade in and out
	inline constexpr float kCreditOpacity = 0.28f;
	inline constexpr float kCreditPx = 13.0f;

	/** 0..1 how much of the quiet credit is up, Seconds into the flight. bFirstSeconds: the opening stretch counts (free flight); false: the periodic re-show only (missions). */
	inline double QuietCreditFade(double Seconds, bool bFirstSeconds)
	{
		if (Seconds < 0.0) { return bFirstSeconds ? 1.0 : 0.0; }
		const auto Window = [](double T, double Length) { return std::min(std::max(T / kCreditEdgeSeconds, 0.0), 1.0) * std::min(std::max((Length - T) / kCreditEdgeSeconds, 0.0), 1.0); };
		double Fade = 0.0;
		if (bFirstSeconds && Seconds < kCreditFirstSeconds) { Fade = std::min(std::max((kCreditFirstSeconds - Seconds) / kCreditEdgeSeconds, 0.0), 1.0); }
		if (Seconds >= kCreditPeriodSeconds) { Fade = std::max(Fade, Window(std::fmod(Seconds, kCreditPeriodSeconds), kCreditShowSeconds)); }
		return Fade;
	}
}
