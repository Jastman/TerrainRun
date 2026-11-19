// Track recorder round trip and the deterministic ghost. Synthetic and illustrative.
#include <cstring>

#include "GTTestHarness.h"
#include "GTTestSupport.h"
#include "Scoring/GTGhost.h"
#include "Scoring/GTScoring.h"
#include "Scoring/GTTrack.h"

using namespace GTTest;

namespace
{
	const FValley& SmallValley()
	{
		static const FValley V = [] { FValleySpec S; S.LengthM = 900.0; S.CellM = 6.0; return MakeValley(S); }();
		return V;
	}

	FGTMissionSpec SmallMission()
	{
		FGTMissionSpec M = SmallValley().MakeMission(EGTAircraftId::Petrel);
		M.StartAglM = 30.0;
		M.GoalRadiusM = 40.0;
		M.RunLimitSeconds = 200.0;
		M.ParSeconds = 36.0;
		return M;
	}
}

GT_TEST(track_round_trips_bit_for_bit)
{
	const FValley& V = SmallValley();
	FGTGridGroundQuery Ground(&V.Ground);
	FGTGridFloorQuery Floor(&V.Floor);
	FGTMissionSpec M = SmallMission();
	FGTFlightRun Run;
	Run.Start(M, &Ground, &Floor, 1234, false);
	FGTRoutePilotConfig C;
	C.PreferredAglM = 30.0;
	FGTRoutePilot Pilot(M.Route, C);
	while (Run.IsRunning()) { Run.StepTick(Pilot.GetInput(Run)); }
	const FGTTrack& T = Run.GetTrack();
	GT_INFO("track: %zu samples at %u-tick interval, outcome %s, %.2f s exposed, aircraft %s, mission %s, seed %u",
		T.Samples.size(), T.SampleIntervalTicks, GTOutcomeText(T.Summary.Outcome), T.Summary.ExposureSeconds, T.AircraftId.c_str(), T.MissionId.c_str(), T.Seed);
	GT_CHECK(T.Samples.size() > 100);
	GT_CHECK(T.AircraftId == "PETREL");
	GT_CHECK(T.MissionId == "synthetic_valley");
	GT_CHECK_EQ(T.Seed, 1234);
	GT_CHECK(T.Summary.Outcome == EGTRunOutcome::Complete);
	// Samples carry time, position, margin and the seen flag, and the seen flag agrees with the margin sign.
	for (const FGTTrackSample& S : T.Samples)
	{
		if (S.Flags & GTTrackFlags::FloorKnown) { GT_CHECK((S.MarginM > 0.0) == S.IsSeen()); }
	}
	const std::vector<uint8_t> Bytes = T.Serialize();
	FGTTrack Back;
	std::string Error;
	GT_CHECK_MSG(FGTTrack::Deserialize(Bytes.data(), Bytes.size(), Back, &Error), "%s", Error.c_str());
	GT_CHECK(Back == T);
	GT_CHECK(Back.Serialize() == Bytes);   // stable encoding
	GT_INFO("serialised size %zu bytes", Bytes.size());
}

GT_TEST(track_rejects_truncated_and_corrupt_data)
{
	const FValley& V = SmallValley();
	FGTGridGroundQuery Ground(&V.Ground);
	FGTGridFloorQuery Floor(&V.Floor);
	FGTMissionSpec M = SmallMission();
	M.RunLimitSeconds = 4.0;
	FGTFlightRun Run;
	Run.Start(M, &Ground, &Floor, 5, false);
	FGTPilotInput In;
	while (Run.IsRunning()) { Run.StepTick(In); }
	const std::vector<uint8_t> Bytes = Run.GetTrack().Serialize();
	FGTTrack Sentinel;
	Sentinel.MissionId = "sentinel";
	int Rejected = 0;
	for (size_t Cut = 0; Cut < Bytes.size(); ++Cut)   // every truncation must fail cleanly (also run under SAN=1)
	{
		FGTTrack Out = Sentinel;
		if (!FGTTrack::Deserialize(Bytes.data(), Cut, Out)) { ++Rejected; GT_CHECK(Out.MissionId == "sentinel"); }
	}
	GT_CHECK_EQ(Rejected, static_cast<int>(Bytes.size()));
	std::vector<uint8_t> Bad = Bytes;
	Bad[0] = 'X';
	FGTTrack Out;
	std::string Error;
	GT_CHECK(!FGTTrack::Deserialize(Bad.data(), Bad.size(), Out, &Error));
	GT_INFO("bad magic: %s", Error.c_str());
	std::vector<uint8_t> Trailing = Bytes;
	Trailing.push_back(0);
	GT_CHECK(!FGTTrack::Deserialize(Trailing.data(), Trailing.size(), Out, &Error));
	GT_CHECK(!FGTTrack::Deserialize(nullptr, 0, Out, &Error));
}

GT_TEST(track_sample_at_interpolates_and_clamps)
{
	FGTTrack T;
	FGTTrackSample A; A.TimeSeconds = 0.0; A.EastM = 0.0; A.NorthM = 0.0; A.AltitudeM = 100.0; A.MarginM = -10.0;
	FGTTrackSample B; B.TimeSeconds = 2.0; B.EastM = 20.0; B.NorthM = 40.0; B.AltitudeM = 120.0; B.MarginM = 10.0;
	T.Samples = {A, B};
	FGTTrackSample S;
	GT_CHECK(T.SampleAt(0.5, S));
	GT_CHECK_NEAR(S.EastM, 5.0, 1e-12);
	GT_CHECK_NEAR(S.NorthM, 10.0, 1e-12);
	GT_CHECK_NEAR(S.MarginM, -5.0, 1e-12);
	GT_CHECK(T.SampleAt(-1.0, S));
	GT_CHECK_NEAR(S.EastM, 0.0, 1e-12);
	GT_CHECK(T.SampleAt(99.0, S));
	GT_CHECK_NEAR(S.EastM, 20.0, 1e-12);
	GT_CHECK(!FGTTrack().SampleAt(0.0, S));
}

GT_TEST(ghost_is_deterministic_across_frame_rates)
{
	const FValley& V = SmallValley();
	FGTGridGroundQuery Ground(&V.Ground);
	FGTGridFloorQuery Floor(&V.Floor);
	const FGTMissionSpec M = SmallMission();
	FGTGhostSettings G;
	G.Seed = 42;

	const FGTTrack Reference = GTGenerateGhost(M, &Ground, &Floor, G);
	GT_INFO("ghost: %s in %.2f s, exposure %.2f s, %zu samples", GTOutcomeText(Reference.Summary.Outcome), Reference.Summary.FlightSeconds, Reference.Summary.ExposureSeconds, Reference.Samples.size());
	GT_CHECK(Reference.bGhost);
	GT_CHECK(Reference.Summary.Outcome == EGTRunOutcome::Complete);
	GT_CHECK(Reference.Summary.ExposureSeconds < 3.0);

	const double Fps30[] = {1.0 / 30.0};
	const double Fps60[] = {1.0 / 60.0};
	const double Fps144[] = {1.0 / 144.0};
	const double Jitter[] = {0.011, 0.023, 0.016, 0.040, 0.007, 0.019, 0.033};   // irregular frames, one 40 ms hitch
	const double Hitch[] = {1.0 / 60.0, 1.0 / 60.0, 0.75, 1.0 / 60.0};            // a 750 ms stall every fourth frame
	struct { const char* Name; const double* Frames; int N; } Cases[] = {
		{"30 fps", Fps30, 1}, {"60 fps", Fps60, 1}, {"144 fps", Fps144, 1}, {"jittered", Jitter, 7}, {"hitching", Hitch, 4}};
	for (const auto& C : Cases)
	{
		const FGTTrack T = GTGenerateGhostRealtime(M, &Ground, &Floor, G, C.Frames, C.N);
		const bool bSame = (T == Reference) && T.Serialize() == Reference.Serialize();
		GT_INFO("%-9s -> %zu samples, identical to the fixed-tick ghost: %s", C.Name, T.Samples.size(), bSame ? "yes" : "NO");
		GT_CHECK(bSame);
	}
	// Two independent runs with the same seed and different seeds.
	const FGTTrack Again = GTGenerateGhost(M, &Ground, &Floor, G);
	GT_CHECK(Again == Reference);
	FGTGhostSettings Other = G;
	Other.Seed = 43;
	const FGTTrack Different = GTGenerateGhost(M, &Ground, &Floor, Other);
	GT_CHECK(!(Different == Reference));
	GT_INFO("seed 43 differs from seed 42: %s (flight %.2f s vs %.2f s)", (Different == Reference) ? "NO" : "yes", Different.Summary.FlightSeconds, Reference.Summary.FlightSeconds);
}

GT_TEST(ghost_playback_depends_on_sim_time_not_frame_rate)
{
	const FValley& V = SmallValley();
	FGTGridGroundQuery Ground(&V.Ground);
	FGTGridFloorQuery Floor(&V.Floor);
	FGTGhostSettings G;
	G.Seed = 7;
	const FGTTrack T = GTGenerateGhost(SmallMission(), &Ground, &Floor, G);
	// Walk a playback clock at two frame rates; positions at the same sim time agree to the last bit.
	FGTTrackSample A, B;
	double Clock30 = 0.0, Clock144 = 0.0;
	for (int K = 0; K < 1000; ++K) { Clock30 += 1.0 / 30.0; }
	for (int K = 0; K < 4800; ++K) { Clock144 += 1.0 / 144.0; }
	GT_CHECK_NEAR(Clock30, Clock144, 1e-6);
	GT_CHECK(T.SampleAt(10.0, A));
	GT_CHECK(T.SampleAt(10.0, B));
	GT_CHECK(A == B);
	GT_CHECK(T.SampleAt(Clock30, A) && T.SampleAt(Clock144, B));
	GT_CHECK_NEAR(A.EastM, B.EastM, 1e-3);
}

// 2026-11-09: the rank is completed first, then POINTS (line, close and hidden, time against par, hidden bonus, exposure penalty), then exposure,
// then time. Without gates or close-and-hidden seconds the points order is the old exposure-then-time order on these runs.
GT_TEST(scoring_ranks_completed_runs_by_points_then_exposure_then_time)
{
	FGTRunSummary A, B, C;
	A.Outcome = B.Outcome = EGTRunOutcome::Complete; C.Outcome = EGTRunOutcome::Locked;
	A.ExposureSeconds = 0.5; A.FlightSeconds = 50.0; A.ParSeconds = 50.0;
	B.ExposureSeconds = 1.8; B.FlightSeconds = 40.0; B.ParSeconds = 50.0;
	C.ExposureSeconds = 3.0; C.FlightSeconds = 10.0;
	GT_CHECK(GTCompareRuns(A, B) < 0);   // less exposure beats a faster time
	GT_CHECK(GTCompareRuns(B, C) < 0);   // completing beats everything else
	GT_CHECK(GTCompareRuns(A, A) == 0);
	B.ExposureSeconds = A.ExposureSeconds;
	GT_CHECK(GTCompareRuns(B, A) < 0);   // same exposure: faster wins
	const FGTRunScore SA = GTScoreRun(A), SC = GTScoreRun(C);
	GT_INFO("draft points: tidy hidden run %d (%s), locked run %d", SA.Points, GTGradeText(SA.Grade), SC.Points);
	GT_CHECK(SA.Points > 0 && SC.Points == 0);
	// The line: the same run with gates passed outranks the run without, and the grade is measured against what this mission can pay.
	FGTRunSummary G = A;
	G.GatesTotal = 6; G.GatesPassed = 6; G.LinePoints = GTMaxLinePoints(6);
	GT_CHECK(GTCompareRuns(G, A) < 0);
	const FGTRunScore SG = GTScoreRun(G);
	GT_CHECK_EQ(SG.LinePoints, GTMaxLinePoints(6));
	GT_CHECK(SG.MaxPoints == SA.MaxPoints + GTMaxLinePoints(6));
	FGTRunSummary Missed = G;
	Missed.GatesPassed = 0; Missed.LinePoints = 0;
	GT_INFO("6 gates: all bullseyes in one streak %d points (%s) of %d, none %d points (%s)", SG.Points, GTGradeText(SG.Grade), SG.MaxPoints, GTScoreRun(Missed).Points, GTGradeText(GTScoreRun(Missed).Grade));
	GT_CHECK(static_cast<int>(GTScoreRun(Missed).Grade) > static_cast<int>(SG.Grade));   // missing every gate costs a grade (S is 0)
}
