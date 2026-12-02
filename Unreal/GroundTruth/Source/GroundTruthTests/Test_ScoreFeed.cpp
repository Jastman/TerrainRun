// The live score feed (Scoring/GTScoreFeed.h, 2026-12-02): gate passes, missed gates and lost combos turn into short-lived HUD pops, fed by the real gate tracker.
#include "GTTestHarness.h"
#include "GTTestSupport.h"
#include "Scoring/GTGates.h"
#include "Scoring/GTScoreFeed.h"

using namespace GTTest;

namespace
{
	FGTGate FeedGateAt(double N)
	{
		FGTGate G;
		G.CentreM = FGTVec3(0.0, N, 100.0);
		G.RadiusM = 18.0;
		G.Forward = FGTVec3(0.0, 1.0, 0.0);
		return G;
	}

	/** The feed input the flow director builds from the tracker. */
	FGTScoreFeedInput InputFrom(const FGTGateTracker& T, double Now)
	{
		FGTScoreFeedInput In;
		In.NowSeconds = Now;
		In.GatesPassed = T.Passed;
		In.GatesMissed = T.Missed;
		In.Streak = T.Streak;
		In.Multiplier = T.GetCurrentMultiplier();
		FGTGateEvent E;
		if (T.GetLastEvent(E) && E.bPassed) { In.LastGatePoints = E.Points; In.bLastGateBullseye = E.bBullseye; In.LastGateMultiplier = E.Multiplier; }
		return In;
	}

	/** One path segment of a run through the tracker, then one feed update (one UI frame per segment). */
	void Step(FGTGateTracker& T, FGTScoreFeed& Feed, const std::vector<FGTGate>& Gates, const FGTVec3& From, const FGTVec3& To, double& Clock, bool bSeen = false)
	{
		Clock += 0.05;
		T.Tick(Gates, From, To, Clock, bSeen);
		Feed.Update(InputFrom(T, Clock));
	}
}

GT_TEST(score_feed_pops_a_pass_with_its_points_and_the_combo_it_builds)
{
	const std::vector<FGTGate> Gates = {FeedGateAt(100.0), FeedGateAt(300.0), FeedGateAt(500.0)};
	FGTGateTracker T;
	T.Reset(Gates);
	FGTScoreFeed Feed;
	double Clock = 0.0;
	Feed.Update(InputFrom(T, Clock));
	GT_CHECK(Feed.Active(Clock).empty());
	// Straight through the first gate's centre: a bullseye, the first of a streak (the next pass pays 1.5x).
	Step(T, Feed, Gates, FGTVec3(0, 50, 100), FGTVec3(0, 150, 100), Clock);
	std::vector<FGTScorePop> Pops = Feed.Active(Clock);
	GT_CHECK_EQ(Pops.size(), 1);
	GT_CHECK(Pops[0].Kind == EGTScorePopKind::GatePass);
	GT_CHECK(Pops[0].bBullseye);
	GT_CHECK_EQ(Pops[0].Points, GTGateConstants::PassPoints + GTGateConstants::PrecisionMaxPoints);   // streak 0: 1.0x
	GT_CHECK_NEAR(Pops[0].Multiplier, 1.0, 1e-9);
	GT_CHECK_NEAR(Pops[0].NextMultiplier, 1.5, 1e-9);
	GT_CHECK_EQ(Pops[0].Streak, 1);
	// The second gate pays 1.5x and the combo grows; the pops come newest first.
	Step(T, Feed, Gates, FGTVec3(0, 250, 100), FGTVec3(0, 350, 100), Clock);
	Pops = Feed.Active(Clock);
	GT_CHECK_EQ(Pops.size(), 2);
	GT_CHECK_EQ(Pops[0].Points, static_cast<int>(std::lround((GTGateConstants::PassPoints + GTGateConstants::PrecisionMaxPoints) * 1.5)));
	GT_CHECK_NEAR(Pops[0].NextMultiplier, 2.0, 1e-9);
	GT_CHECK_EQ(Pops[0].Streak, 2);
	GT_CHECK(Pops[0].AgeSeconds < Pops[1].AgeSeconds);
	// The sum of the pass pops is the tracker's line points (nothing invented, nothing lost).
	GT_CHECK_EQ(Pops[0].Points + Pops[1].Points, T.LinePoints);
}

GT_TEST(score_feed_pops_a_missed_gate_with_the_combo_it_ended)
{
	const std::vector<FGTGate> Gates = {FeedGateAt(100.0), FeedGateAt(300.0), FeedGateAt(500.0)};
	FGTGateTracker T;
	T.Reset(Gates);
	FGTScoreFeed Feed;
	double Clock = 0.0;
	Feed.Update(InputFrom(T, Clock));
	Step(T, Feed, Gates, FGTVec3(0, 50, 100), FGTVec3(0, 150, 100), Clock);
	Step(T, Feed, Gates, FGTVec3(0, 250, 100), FGTVec3(0, 350, 100), Clock);
	// Fly past the third gate 40 m to the side (outside the 18 m radius, inside the miss window): missed, and the 2-gate streak ends.
	Step(T, Feed, Gates, FGTVec3(40, 450, 100), FGTVec3(40, 550, 100), Clock);
	GT_CHECK_EQ(T.Missed, 1);
	const std::vector<FGTScorePop> Pops = Feed.Active(Clock);
	GT_CHECK_EQ(Pops.size(), 3);
	GT_CHECK(Pops[0].Kind == EGTScorePopKind::GateMiss);
	GT_CHECK_EQ(Pops[0].Streak, 2);
	GT_CHECK_NEAR(Pops[0].Multiplier, 2.0, 1e-9);   // the 2.0x the next gate would have paid
	GT_CHECK_EQ(Pops[0].Points, 0);
}

GT_TEST(score_feed_pops_a_combo_lost_to_the_radar_and_nothing_without_a_combo)
{
	const std::vector<FGTGate> Gates = {FeedGateAt(100.0), FeedGateAt(300.0)};
	FGTGateTracker T;
	T.Reset(Gates);
	FGTScoreFeed Feed;
	double Clock = 0.0;
	Feed.Update(InputFrom(T, Clock));
	// Being seen with no streak costs no combo: no pop.
	Step(T, Feed, Gates, FGTVec3(0, 0, 100), FGTVec3(0, 10, 100), Clock, true);
	GT_CHECK(Feed.Active(Clock).empty());
	Step(T, Feed, Gates, FGTVec3(0, 50, 100), FGTVec3(0, 150, 100), Clock);
	GT_CHECK_EQ(T.Streak, 1);
	// Seen again: the streak resets with no missed gate.
	Step(T, Feed, Gates, FGTVec3(0, 150, 100), FGTVec3(0, 160, 100), Clock, true);
	GT_CHECK_EQ(T.Streak, 0);
	GT_CHECK_EQ(T.Missed, 0);
	const std::vector<FGTScorePop> Pops = Feed.Active(Clock);
	GT_CHECK_EQ(Pops.size(), 2);
	GT_CHECK(Pops[0].Kind == EGTScorePopKind::ComboLost);
	GT_CHECK(Pops[0].bBySeen);
	GT_CHECK_EQ(Pops[0].Streak, 1);
	GT_CHECK_NEAR(Pops[0].Multiplier, 1.5, 1e-9);
	GT_CHECK(Pops[1].Kind == EGTScorePopKind::GatePass);
}

GT_TEST(score_feed_pops_expire_and_a_new_run_clears_them)
{
	FGTScoreFeed Feed;
	FGTScoreFeedInput In;
	In.NowSeconds = 10.0;
	Feed.Update(In);
	In.NowSeconds = 10.5; In.GatesPassed = 1; In.Streak = 1; In.Multiplier = 1.5; In.LastGatePoints = 750; In.LastGateMultiplier = 1.0;
	Feed.Update(In);
	GT_CHECK_EQ(Feed.Active(10.5).size(), 1);
	GT_CHECK_EQ(Feed.Active(10.5)[0].Points, 750);
	GT_CHECK_NEAR(Feed.Active(11.0)[0].AgeSeconds, 0.5, 1e-9);
	GT_CHECK(Feed.Active(10.5 + FGTScoreFeed::PassSeconds + 0.01).empty());
	// A loss stays up longer than a pass.
	In.NowSeconds = 12.0; In.GatesMissed = 1; In.Streak = 0; In.Multiplier = 1.0;
	Feed.Update(In);
	GT_CHECK_EQ(Feed.Active(12.0 + FGTScoreFeed::PassSeconds + 0.1).size(), 1);
	GT_CHECK(Feed.Active(12.0 + FGTScoreFeed::LossSeconds + 0.1).empty());
	// At most three at once, newest first.
	for (int I = 0; I < 5; ++I)
	{
		In.NowSeconds += 0.1; In.GatesPassed += 1; In.Streak += 1; In.LastGatePoints = 100 * (I + 1);
		Feed.Update(In);
	}
	const std::vector<FGTScorePop> Many = Feed.Active(In.NowSeconds);
	GT_CHECK_EQ(Many.size(), FGTScoreFeed::MaxPops);
	GT_CHECK_EQ(Many[0].Points, 500);
	// The clock going back (a new run) clears it; counters that went down do too.
	In.NowSeconds = 0.2; In.GatesPassed = 0; In.GatesMissed = 0; In.Streak = 0; In.Multiplier = 1.0;
	Feed.Update(In);
	GT_CHECK(Feed.Active(0.2).empty());
	// The first update never pops gates that were already passed (joining a run in progress).
	FGTScoreFeed Late;
	In.NowSeconds = 30.0; In.GatesPassed = 4; In.GatesMissed = 1; In.Streak = 3; In.Multiplier = 2.5;
	Late.Update(In);
	GT_CHECK(Late.Active(30.0).empty());
}
