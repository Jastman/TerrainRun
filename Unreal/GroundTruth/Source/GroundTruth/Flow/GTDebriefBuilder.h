#pragma once

// Builds the Debrief data from the core's run summary and recorded track (WS5). Plain C++, header-only. The track is painted
// cyan where hidden and red where seen by the UI, from the bSeen flag of each point.

#include <algorithm>
#include <string>
#include <vector>

#include "Flight/GTCorridor.h"
#include "Flow/GTFlowSnapshot.h"
#include "Scoring/GTRunSummary.h"
#include "Scoring/GTScoring.h"
#include "Scoring/GTTrack.h"

inline void GTBuildDebrief(const FGTRunSummary& Summary, const FGTTrack& Track, const std::vector<FGTStructureInfo>& Structures, FGTDebriefData& Out, size_t MaxPoints = 400)
{
	// Keep what the state machine owns (initials, replay) and rebuild the rest.
	FGTDebriefData Fresh;
	std::copy(Out.Initials, Out.Initials + 4, Fresh.Initials);
	Fresh.InitialsCursor = Out.InitialsCursor;
	Fresh.ReplayTimeSeconds = Out.ReplayTimeSeconds;
	Fresh.ReplayRate = Out.ReplayRate;
	Fresh.bReplayPlaying = Out.bReplayPlaying;
	Out = Fresh;
	Out.bValid = true;
	Out.Outcome = Summary.Outcome;
	Out.FlightSeconds = Summary.FlightSeconds;
	Out.ParSeconds = Summary.ParSeconds;
	Out.ExposureSeconds = Summary.ExposureSeconds;
	Out.HiddenSeconds = Summary.HiddenSeconds;
	Out.bHasClosestCall = Summary.bHasClosestCall;
	Out.ClosestCallM = Summary.ClosestCallM;
	Out.ClosestCallTimeSeconds = Summary.ClosestCallTimeSeconds;
	Out.SeenSegmentCount = Summary.SeenSegments;
	Out.Contacts = Summary.Contacts;
	Out.DistanceFlownM = Summary.DistanceFlownM;
	Out.bRankKnown = false;
	if (Summary.Outcome == EGTRunOutcome::Crashed && !Track.Samples.empty())
	{
		// The last track sample is the point of impact (FGTFlightRun::HandleCrash); the wall-contact flag tells a canyon wall from the ground.
		const FGTTrackSample& Hit = Track.Samples.back();
		Out.bCrashed = true;
		Out.bCrashWall = (Hit.Flags & GTTrackWallFlags::WallContact) != 0;
		Out.CrashEastM = Hit.EastM;
		Out.CrashNorthM = Hit.NorthM;
		Out.CrashAltitudeM = Hit.AltitudeM;
	}
	// Score lines (deterministic, from the summary alone).
	{
		const FGTRunScore Score = GTScoreRun(Summary);
		Out.bScore = true;
		Out.ScorePoints = Score.Points;
		Out.ScoreMaxPoints = Score.MaxPoints;
		Out.ScoreGrade = Summary.Outcome == EGTRunOutcome::Complete ? GTGradeText(Score.Grade) : "";   // a partial (crashed) result carries no grade
		Out.CompletionPoints = Score.CompletionPoints;
		Out.bAcquisitionAttempted = Summary.bAcquisitionAttempted && Summary.Outcome == EGTRunOutcome::Complete;
		Out.bAcquisitionSuccess = Out.bAcquisitionAttempted && Summary.bAcquisitionSuccess;
		Out.AcquisitionPoints = Score.AcquisitionPoints;
		Out.AcquisitionEntered = Out.bAcquisitionAttempted ? Summary.AcquisitionEntered : 0;
		Out.AcquisitionLine = !Out.bAcquisitionAttempted ? "" : Out.bAcquisitionSuccess ? "TARGET DATA ACQUIRED"
			: Out.AcquisitionEntered > 0 ? "PARTIAL TARGET DATA, " + std::to_string(Out.AcquisitionEntered) + " OF 4 CORRECT" : "RELAY REACHED, DATA NOT ACQUIRED";
		Out.LinePoints = Score.LinePoints;
		Out.CloseHiddenPoints = Score.CloseHiddenPoints;
		Out.TimePoints = Score.TimeBonusPoints;
		Out.HiddenBonusPoints = Score.HiddenBonusPoints;
		Out.ExposurePenaltyPoints = Score.ExposurePenaltyPoints;
		Out.bGates = Summary.GatesTotal > 0;
		Out.GatesTotal = Summary.GatesTotal;
		Out.GatesPassed = Summary.GatesPassed;
		Out.GateBestStreak = Summary.GateBestStreak;
		Out.GatePrecision = Summary.GatePrecision;
		Out.ScoreCloseHiddenSeconds = Summary.CloseHiddenSeconds;
	}

	const size_t N = Track.Samples.size();
	const size_t Stride = N > MaxPoints && MaxPoints > 0 ? (N + MaxPoints - 1) / MaxPoints : 1;
	for (size_t I = 0; I < N; I += Stride)
	{
		const FGTTrackSample& S = Track.Samples[I];
		Out.Track.push_back({S.TimeSeconds, S.EastM, S.NorthM, S.AltitudeM, S.IsSeen()});
	}
	if (N > 0 && (N - 1) % Stride != 0)
	{
		const FGTTrackSample& S = Track.Samples[N - 1];
		Out.Track.push_back({S.TimeSeconds, S.EastM, S.NorthM, S.AltitudeM, S.IsSeen()});
	}
	// Seen segments from the full-rate samples.
	bool bIn = false;
	FGTSeenSegment Open;
	for (const FGTTrackSample& S : Track.Samples)
	{
		if (S.IsSeen() && !bIn) { bIn = true; Open.StartSeconds = S.TimeSeconds; }
		if (!S.IsSeen() && bIn) { bIn = false; Open.EndSeconds = S.TimeSeconds; Out.SeenSegments.push_back(Open); }
	}
	if (bIn) { Open.EndSeconds = Track.Samples.back().TimeSeconds; Out.SeenSegments.push_back(Open); }
	for (const FGTStructureInfo& I : Structures)
	{
		if (!I.bFloorKnown) { continue; }
		if (I.bSeen) { ++Out.FacilitiesSeen; } else { ++Out.FacilitiesHidden; }
	}
}
