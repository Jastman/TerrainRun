#pragma once

#include <cstdint>

#include "Flight/GTRoutePilot.h"
#include "Scoring/GTTrack.h"

/**
 * Deterministic ghost: a computer-flown run of the same mission by the same aircraft through the same fixed-step core,
 * steered by the route pilot with a seeded wander. The result is a function of (mission, terrain, seed) only; it does not
 * depend on any frame rate, because the wander is a function of sim time and the core steps at a fixed 120 Hz. The ghost is
 * a good-but-not-perfect reference line for the visitor, not a scoring opponent, and is labelled illustrative.
 *
 * Bit-identical results are guaranteed on one platform and build; across platforms they can differ in the last bits because
 * the physics uses libm (sin, cos, exp, atan2). Ship the recorded track (not the seed) if a cross-platform ghost matters.
 */
struct FGTGhostSettings
{
	uint32_t Seed = 1;
	double LateralWanderM = 12.0;
	double SpeedWanderFraction = 0.04;
	double SpeedFraction = 0.97;
};

/** Runs the ghost to its end with exact fixed ticks and returns its track (bGhost set). */
FGTTrack GTGenerateGhost(const FGTMissionSpec& Mission, const IGTGroundQuery* Ground, const IGTFloorQuery* Floor, const FGTGhostSettings& Settings);

/** The same ghost, but driven through the real-time Advance path with the given frame durations (cycled), to prove that
 *  frame rate does not change the result. Returns the track. */
FGTTrack GTGenerateGhostRealtime(const FGTMissionSpec& Mission, const IGTGroundQuery* Ground, const IGTFloorQuery* Floor,
	const FGTGhostSettings& Settings, const double* FrameSeconds, int NumFrameSeconds);
