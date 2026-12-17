#pragma once

#include "Scoring/GTRunSummary.h"

enum class EGTGrade : uint8_t { S, A, B, C, D };

struct FGTInFlightScore
{
	int32_t LinePoints;
	int32_t CloseHiddenPoints;
	int32_t ExposurePenaltyPoints;

	int32_t NetPoints() const { return LinePoints + CloseHiddenPoints - ExposurePenaltyPoints; }
};

/**
 * Run scoring, DRAFT and tunable (2026-11-09: the valley-run lines of SKILL_CONTENT.md 6.7). Lines, in debrief order:
 *   Completion (reached the relay), Line (gates: pass, precision and streak, recorded in flight), Close and hidden (seconds close to a wall
 *   or under the ceiling while hidden), Time against par, Hidden bonus (never or briefly seen) and the Exposure penalty (per second seen).
 * Ranking per aircraft (GTCompareRuns): a completed run beats an unfinished one, then MORE POINTS win, then less exposure, then less time.
 * The grade compares the points with the most this mission can pay (it depends on its gate count) using GTScoringConstants::GradeFractions.
 * Acquisition (ACQUISITION.md): when attempted, the relay pays RelayPartialPoints and the acquisition adds its points; S and A grades need a FULL success.
 * Everything is a deterministic function of the run summary. Trimmed from the old scoring (time bonus against par, grade bands).
 */
struct FGTRunScore
{
	int32_t Points = 0;
	EGTGrade Grade = EGTGrade::D;
	int32_t CompletionPoints = 0;
	int32_t TimeBonusPoints = 0;
	int32_t HiddenBonusPoints = 0;
	int32_t ExposurePenaltyPoints = 0;
	int32_t LinePoints = 0;
	int32_t CloseHiddenPoints = 0;
	/** Acquisition bonus and timing bonuses (zero when it was not attempted or failed; a failed run scores progress here instead). */
	int32_t AcquisitionPoints = 0;
	/** The most this mission can pay (completion, twice the par bonus, the hidden bonus, every gate a bullseye in one streak, the close cap). */
	int32_t MaxPoints = 0;
};

namespace GTScoringConstants
{
	constexpr int CompletionPoints = 10000;
	/** When the acquisition sequence was attempted the relay alone is a PARTIAL (ACQUISITION.md): this award, plus the acquisition points. */
	constexpr int RelayPartialPoints = 6000;
	/** Most the acquisition can pay: 4,000 bonus plus 4 x 250 timing (the machine's defaults); a perfect run is 6,000 + 5,000 = 11,000. */
	constexpr int AcquisitionMaxPoints = 5000;
	/** Time bonus: zero at SlowFraction of par, TimeBonusAtPar at par, doubling by TargetFraction of par (as the old scoring). */
	constexpr int TimeBonusAtPar = 5000;
	constexpr double TargetFraction = 0.7;
	constexpr double SlowFraction = 1.3;
	/** Up to this many points for a run that was never seen; falls linearly to zero at HiddenBonusFullExposureSeconds. */
	constexpr int HiddenBonusMax = 5000;
	constexpr double HiddenBonusFullExposureSeconds = 3.0;
	constexpr int ExposurePenaltyPerSecond = 1000;
	/** Grade bands as fractions of FGTRunScore::MaxPoints: S, A, B, C (below the last: D). */
	constexpr double GradeFractions[4] = {0.80, 0.65, 0.50, 0.35};
}

/** 2026-11-19 freeze: false = the radar rules are off (nobody is seen, locked or scored on exposure): no hidden bonus, and every radar element of the UI
 *  (margin gauge, coverage bands, radar copy, SEEN/CLOSE rows) is hidden. Set once by the greybox pawn from gt.Flow.RadarRules; default on (tests). */
inline bool& GTRadarRules() { static bool bOn = true; return bOn; }

FGTInFlightScore GTScoreInFlight(int32_t LinePoints, int32_t CloseHiddenPoints, double ExposureSeconds);
FGTRunScore GTScoreRun(const FGTRunSummary& Run);
/** Negative when A ranks above B, positive when B ranks above A, zero when they tie. Per aircraft: never compare runs of
 *  different aircraft (the booth keeps one leaderboard per aircraft). */
int GTCompareRuns(const FGTRunSummary& A, const FGTRunSummary& B);
const char* GTGradeText(EGTGrade Grade);
