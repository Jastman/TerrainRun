#pragma once

#include <array>
#include <cstdint>
#include <string>

enum class EGTRunOutcome : uint8_t
{
	/** Still flying (or never started). */
	None = 0,
	/** Reached the goal. */
	Complete = 1,
	/** The lock timer reached its limit: the radar had a lock. */
	Locked = 2,
	/** The run clock ran out before the goal. */
	TimedOut = 3,
	/** The simulation went non-finite or was fed invalid input. Never expected; surfaced so it cannot pass silently. */
	Faulted = 4,
	/** The aircraft's hull hit the ground or a corridor wall (2026-11-10, FLIGHT.md "Crashes"). The run ends there: the track's last sample is the point
	 *  of impact (the Contact flag, and the WallContact flag for a wall). Scores a partial result (gates passed and close-and-hidden points), no relay award. */
	Crashed = 5
};

const char* GTOutcomeText(EGTRunOutcome Outcome);

/** Everything the debrief, leaderboard and track header need about one run. */
struct FGTRunSummary
{
	std::string AircraftId;
	std::string MissionId;
	EGTRunOutcome Outcome = EGTRunOutcome::None;
	double FlightSeconds = 0.0;
	/** Total seconds seen by the radar (never decays). */
	double ExposureSeconds = 0.0;
	double HiddenSeconds = 0.0;
	int32_t SeenSegments = 0;
	double LongestSeenSegmentSeconds = 0.0;
	double PeakLockSeconds = 0.0;
	/** Smallest height below the floor while hidden, metres; only meaningful when bHasClosestCall. */
	bool bHasClosestCall = false;
	double ClosestCallM = 0.0;
	double ClosestCallTimeSeconds = 0.0;
	int32_t Contacts = 0;
	double DistanceFlownM = 0.0;
	double ParSeconds = 0.0;
	/** Gates (Scoring/GTGates.h): count on the mission, passed, missed, the best streak, the line points earned in flight (they depend on the
	 *  order, so they are recorded, not recomputed) and the mean precision of the passes (0..1). All zero for a mission without gates. */
	int32_t GatesTotal = 0;
	int32_t GatesPassed = 0;
	int32_t GatesMissed = 0;
	int32_t GateBestStreak = 0;
	int32_t GateBullseyes = 0;
	int32_t LinePoints = 0;
	double GatePrecision = 0.0;
	/** Close and hidden (Scoring/GTCloseHidden.h): seconds close to a wall or under the ceiling while hidden, the best streak and the points. */
	double CloseHiddenSeconds = 0.0;
	double CloseHiddenBestStreakSeconds = 0.0;
	int32_t CloseHiddenPoints = 0;
	/** TARGET ACQUISITION SEQUENCE (Docs/GroundTruth/ACQUISITION.md; Flow/GTAcquisition.h). Not attempted (the default, and every run that did not reach the
	 *  relay) leaves all of this zero and the relay pays in full. Attempted: the relay pays the partial award and these decide the rest. The seed, device,
	 *  mode and sequence let the ghost replay, Debrief, Recap and tests reproduce the entry exactly. Device 0 = pad, 1 = keyboard; mode 0 = random, 1 = fixed. */
	bool bAcquisitionAttempted = false;
	bool bAcquisitionSuccess = false;
	int32_t AcquisitionPoints = 0;
	int32_t AcquisitionEntered = 0;
	uint64_t AcquisitionSeed = 0;
	uint8_t AcquisitionDevice = 0;
	uint8_t AcquisitionMode = 0;
	std::array<uint8_t, 4> AcquisitionSequence = {0, 1, 2, 3};

	bool operator==(const FGTRunSummary& O) const;
};
