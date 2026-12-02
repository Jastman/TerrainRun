#include "Scoring/GTScoring.h"

#include <algorithm>
#include <cmath>

#include "Flight/GTCorridor.h"
#include "Scoring/GTGates.h"

const char* GTOutcomeText(EGTRunOutcome Outcome)
{
	switch (Outcome)
	{
	case EGTRunOutcome::Complete: return "COMPLETE";
	case EGTRunOutcome::Locked: return "LOCKED";
	case EGTRunOutcome::TimedOut: return "TIMED OUT";
	case EGTRunOutcome::Faulted: return "FAULT";
	case EGTRunOutcome::Crashed: return "CRASHED";
	default: return "NONE";
	}
}

bool FGTRunSummary::operator==(const FGTRunSummary& O) const
{
	return AircraftId == O.AircraftId && MissionId == O.MissionId && Outcome == O.Outcome && FlightSeconds == O.FlightSeconds
		&& ExposureSeconds == O.ExposureSeconds && HiddenSeconds == O.HiddenSeconds && SeenSegments == O.SeenSegments
		&& LongestSeenSegmentSeconds == O.LongestSeenSegmentSeconds && PeakLockSeconds == O.PeakLockSeconds
		&& bHasClosestCall == O.bHasClosestCall && ClosestCallM == O.ClosestCallM && ClosestCallTimeSeconds == O.ClosestCallTimeSeconds
		&& Contacts == O.Contacts && DistanceFlownM == O.DistanceFlownM && ParSeconds == O.ParSeconds
		&& GatesTotal == O.GatesTotal && GatesPassed == O.GatesPassed && GatesMissed == O.GatesMissed && GateBestStreak == O.GateBestStreak
		&& GateBullseyes == O.GateBullseyes && LinePoints == O.LinePoints && GatePrecision == O.GatePrecision && CloseHiddenSeconds == O.CloseHiddenSeconds
		&& CloseHiddenBestStreakSeconds == O.CloseHiddenBestStreakSeconds && CloseHiddenPoints == O.CloseHiddenPoints
		&& bAcquisitionAttempted == O.bAcquisitionAttempted && bAcquisitionSuccess == O.bAcquisitionSuccess && AcquisitionPoints == O.AcquisitionPoints
		&& AcquisitionEntered == O.AcquisitionEntered && AcquisitionSeed == O.AcquisitionSeed && AcquisitionDevice == O.AcquisitionDevice
		&& AcquisitionMode == O.AcquisitionMode && AcquisitionSequence == O.AcquisitionSequence;
}

FGTRunScore GTScoreRun(const FGTRunSummary& Run)
{
	using namespace GTScoringConstants;
	FGTRunScore S;
	const bool bAcq = Run.bAcquisitionAttempted;
	// [Gemini GEM-FLIGHT] Gate CloseHidden MaxPoints on GTRadarRules() so disabled radar rules do not inject 3,000 unreachable phantom points into S/A/B/C/D grade thresholds.
	S.MaxPoints = (bAcq ? RelayPartialPoints + AcquisitionMaxPoints : CompletionPoints) + 2 * TimeBonusAtPar + (GTRadarRules() ? HiddenBonusMax : 0) + GTMaxLinePoints(Run.GatesTotal) + (GTRadarRules() ? GTCloseHiddenConstants::MaxPoints : 0);
	if (Run.Outcome == EGTRunOutcome::Crashed)
	{
		// A crash scores what was earned before it (the gates and the close-and-hidden line) and nothing for the relay, the clock or the hidden bonus.
		S.LinePoints = std::max(0, Run.LinePoints);
		S.CloseHiddenPoints = std::clamp(Run.CloseHiddenPoints, 0, GTCloseHiddenConstants::MaxPoints);
		S.ExposurePenaltyPoints = static_cast<int32_t>(std::lround(ExposurePenaltyPerSecond * Run.ExposureSeconds));
		S.Points = std::max(0, S.LinePoints + S.CloseHiddenPoints - S.ExposurePenaltyPoints);
		return S;
	}
	if (Run.Outcome != EGTRunOutcome::Complete) { return S; }
	S.CompletionPoints = bAcq ? RelayPartialPoints : CompletionPoints;
	S.AcquisitionPoints = bAcq ? std::clamp(Run.AcquisitionPoints, 0, AcquisitionMaxPoints) : 0;
	if (Run.ParSeconds > 0.0)
	{
		const double Ratio = Run.FlightSeconds / Run.ParSeconds;
		double Scale;
		if (Ratio <= TargetFraction) { Scale = 2.0; }
		else if (Ratio <= 1.0) { Scale = 1.0 + (1.0 - Ratio) / (1.0 - TargetFraction); }
		else { Scale = std::max(0.0, 1.0 - (Ratio - 1.0) / (SlowFraction - 1.0)); }
		S.TimeBonusPoints = static_cast<int32_t>(std::lround(TimeBonusAtPar * Scale));
	}
	S.HiddenBonusPoints = !GTRadarRules() ? 0 : static_cast<int32_t>(std::lround(HiddenBonusMax * std::max(0.0, 1.0 - Run.ExposureSeconds / HiddenBonusFullExposureSeconds)));
	S.ExposurePenaltyPoints = static_cast<int32_t>(std::lround(ExposurePenaltyPerSecond * Run.ExposureSeconds));
	S.LinePoints = std::max(0, Run.LinePoints);
	S.CloseHiddenPoints = std::clamp(Run.CloseHiddenPoints, 0, GTCloseHiddenConstants::MaxPoints);
	S.Points = std::max(0, S.CompletionPoints + S.AcquisitionPoints + S.LinePoints + S.CloseHiddenPoints + S.TimeBonusPoints + S.HiddenBonusPoints - S.ExposurePenaltyPoints);
	const double Fraction = static_cast<double>(S.Points) / std::max(1, S.MaxPoints);
	S.Grade = Fraction >= GradeFractions[0] ? EGTGrade::S : Fraction >= GradeFractions[1] ? EGTGrade::A : Fraction >= GradeFractions[2] ? EGTGrade::B
		: Fraction >= GradeFractions[3] ? EGTGrade::C : EGTGrade::D;
	if (bAcq && !Run.bAcquisitionSuccess && (S.Grade == EGTGrade::S || S.Grade == EGTGrade::A)) { S.Grade = EGTGrade::B; } // S and A need the data
	return S;
}

int GTCompareRuns(const FGTRunSummary& A, const FGTRunSummary& B)
{
	const bool bA = A.Outcome == EGTRunOutcome::Complete;
	const bool bB = B.Outcome == EGTRunOutcome::Complete;
	if (bA != bB) { return bA ? -1 : 1; }
	if (bA)
	{
		const int32_t PA = GTScoreRun(A).Points, PB = GTScoreRun(B).Points;
		if (PA != PB) { return PA > PB ? -1 : 1; }
	}
	if (A.ExposureSeconds != B.ExposureSeconds) { return A.ExposureSeconds < B.ExposureSeconds ? -1 : 1; }
	if (A.FlightSeconds != B.FlightSeconds) { return A.FlightSeconds < B.FlightSeconds ? -1 : 1; }
	return 0;
}

const char* GTGradeText(EGTGrade Grade)
{
	switch (Grade)
	{
	case EGTGrade::S: return "S";
	case EGTGrade::A: return "A";
	case EGTGrade::B: return "B";
	case EGTGrade::C: return "C";
	default: return "D";
	}
}
