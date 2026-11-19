// Optional gates (Scoring/GTGates.h): the segment pass test and the tracker rules. Synthetic gates only; illustrative.
#include "GTTestHarness.h"
#include "GTTestSupport.h"
#include "Scoring/GTGates.h"

using namespace GTTest;

namespace
{
	FGTGate GateAt(double E, double N, double Z, double Radius = 18.0, const FGTVec3& Forward = FGTVec3(0.0, 1.0, 0.0))
	{
		FGTGate G;
		G.CentreM = FGTVec3(E, N, Z);
		G.RadiusM = Radius;
		G.Forward = Forward;
		return G;
	}

	/** Flies a straight line from A to B in steps of StepM through the tracker (Seen for every step when bSeen). */
	void FlyLine(FGTGateTracker& T, const std::vector<FGTGate>& Gates, const FGTVec3& A, const FGTVec3& B, double StepM, double& Clock, bool bSeen = false)
	{
		const double Length = (B - A).Size();
		const int Steps = std::max(1, static_cast<int>(std::ceil(Length / StepM)));
		FGTVec3 Prev = A;
		for (int K = 1; K <= Steps; ++K)
		{
			const FGTVec3 P = A + (B - A) * (static_cast<double>(K) / Steps);
			Clock += 1.0 / 120.0;
			T.Tick(Gates, Prev, P, Clock, bSeen);
			Prev = P;
		}
	}
}

GT_TEST(gate_segment_test_matches_the_old_racer_and_cannot_be_tunnelled)
{
	// The old project's own cases (SegmentPassesGate in FOBApp_DroneFlightTest.cpp, centimetres there, metres here).
	GT_CHECK(GTSegmentPassesGate(FGTVec3(-500, 0, 0), FGTVec3(500, 0, 0), FGTVec3(0, 3, 0), 4.0));
	GT_CHECK(!GTSegmentPassesGate(FGTVec3(-500, 0, 0), FGTVec3(500, 0, 0), FGTVec3(0, 5, 0), 4.0));
	// Fast segment: both ends far outside an 18 m gate, the middle through it (a 1 km tick, far beyond any aircraft).
	double Miss = 0.0;
	GT_CHECK(GTSegmentPassesGate(FGTVec3(0, -500, 30), FGTVec3(0, 500, 30), FGTVec3(10, 0, 30), 18.0, &Miss));
	GT_CHECK_NEAR(Miss, 10.0, 1e-9);
	// Height counts: 20 m above the centre of an 18 m gate misses.
	GT_CHECK(!GTSegmentPassesGate(FGTVec3(0, -50, 50), FGTVec3(0, 50, 50), FGTVec3(0, 0, 30), 18.0));
	// Zero-length segment: a point test.
	GT_CHECK(GTSegmentPassesGate(FGTVec3(1, 1, 1), FGTVec3(1, 1, 1), FGTVec3(0, 0, 0), 2.0));
	// Precision: full within a quarter of the radius, zero at the rim.
	GT_CHECK_NEAR(GTGatePrecision(0.0, 18.0), 1.0, 1e-12);
	GT_CHECK_NEAR(GTGatePrecision(4.5, 18.0), 1.0, 1e-12);
	GT_CHECK_NEAR(GTGatePrecision(18.0, 18.0), 0.0, 1e-12);
	GT_CHECK_NEAR(GTGatePrecision(11.25, 18.0), 0.5, 1e-9);
}

GT_TEST(gate_tracker_pass_miss_double_pass_order_and_tunnelling)
{
	const std::vector<FGTGate> Gates = {GateAt(0, 100, 30), GateAt(0, 200, 30), GateAt(0, 300, 30), GateAt(0, 400, 30)};
	double Clock = 0.0;
	{
		// Pass all four down the middle at PETREL speed (28 m/s = 0.233 m per tick): four bullseyes, a streak of four.
		FGTGateTracker T;
		T.Reset(Gates);
		FlyLine(T, Gates, FGTVec3(0, 0, 30), FGTVec3(0, 500, 30), 28.0 / 120.0, Clock);
		GT_CHECK_EQ(T.Passed, 4); GT_CHECK_EQ(T.Missed, 0); GT_CHECK_EQ(T.Bullseyes, 4); GT_CHECK_EQ(T.BestStreak, 4);
		GT_CHECK_EQ(T.LinePoints, GTMaxLinePoints(4));
		GT_INFO("four bullseyes in a row: %d line points (multipliers 1, 1.5, 2, 2.5)", T.LinePoints);
		GT_CHECK_EQ(T.LinePoints, static_cast<int>(750 * (1.0 + 1.5 + 2.0 + 2.5)));
	}
	{
		// Miss: fly past gate 1 at 30 m lateral (outside 18 m, inside the 3-radius window): MISSED, the streak is broken.
		FGTGateTracker T;
		T.Reset(Gates);
		FlyLine(T, Gates, FGTVec3(30, 0, 30), FGTVec3(30, 150, 30), 1.0, Clock);
		GT_CHECK(T.GetStates()[0] == EGTGateState::Missed);
		GT_CHECK_EQ(T.Missed, 1); GT_CHECK_EQ(T.Passed, 0); GT_CHECK_EQ(T.Streak, 0);
		FGTGateEvent E;
		GT_CHECK(T.GetLastEvent(E) && !E.bPassed && E.Index == 0);
		// A missed gate cannot be passed afterwards (fly back through it).
		FlyLine(T, Gates, FGTVec3(30, 150, 30), FGTVec3(0, 90, 30), 1.0, Clock);
		FlyLine(T, Gates, FGTVec3(0, 90, 30), FGTVec3(0, 110, 30), 1.0, Clock);
		GT_CHECK(T.GetStates()[0] == EGTGateState::Missed);
		GT_CHECK_EQ(T.Passed, 0);
	}
	{
		// Far away (5 radii): neither passed nor missed yet (it may still be flown later).
		FGTGateTracker T;
		T.Reset(Gates);
		FlyLine(T, Gates, FGTVec3(90, 0, 30), FGTVec3(90, 150, 30), 1.0, Clock);
		GT_CHECK(T.GetStates()[0] == EGTGateState::Open);
		GT_CHECK_EQ(T.GetNextOpen(), 0);
	}
	{
		// Double pass: through gate 1, turn round and through it again, then on: gate 1 counts once.
		FGTGateTracker T;
		T.Reset(Gates);
		FlyLine(T, Gates, FGTVec3(0, 0, 30), FGTVec3(0, 130, 30), 1.0, Clock);
		FlyLine(T, Gates, FGTVec3(0, 130, 30), FGTVec3(0, 70, 30), 1.0, Clock);
		FlyLine(T, Gates, FGTVec3(0, 70, 30), FGTVec3(0, 130, 30), 1.0, Clock);
		GT_CHECK_EQ(T.Passed, 1);
		GT_CHECK_EQ(T.LinePoints, 750);
	}
	{
		// Order: skip gate 2 (fly round it at 80 m) and pass gate 3: gate 2 is closed as missed and gate 3 starts a new streak (x1).
		FGTGateTracker T;
		T.Reset(Gates);
		FlyLine(T, Gates, FGTVec3(0, 0, 30), FGTVec3(0, 150, 30), 1.0, Clock);      // gate 1
		FlyLine(T, Gates, FGTVec3(0, 150, 30), FGTVec3(80, 160, 30), 1.0, Clock);
		FlyLine(T, Gates, FGTVec3(80, 160, 30), FGTVec3(80, 260, 30), 1.0, Clock);  // round gate 2, 80 m off (outside its miss window)
		FlyLine(T, Gates, FGTVec3(80, 260, 30), FGTVec3(0, 280, 30), 1.0, Clock);
		FlyLine(T, Gates, FGTVec3(0, 280, 30), FGTVec3(0, 320, 30), 1.0, Clock);    // gate 3
		GT_CHECK(T.GetStates()[0] == EGTGateState::Passed);
		GT_CHECK(T.GetStates()[1] == EGTGateState::Missed);
		GT_CHECK(T.GetStates()[2] == EGTGateState::Passed);
		GT_CHECK_EQ(T.Streak, 1);
		GT_CHECK_EQ(T.LinePoints, 750 + 750);
		GT_CHECK_EQ(T.GetNextOpen(), 3);
	}
	{
		// Tunnelling: one tick of 150 m straight through gate 1 (and 20 m wide of the centre) still passes it.
		FGTGateTracker T;
		T.Reset(Gates);
		T.Tick(Gates, FGTVec3(12, 20, 30), FGTVec3(12, 170, 30), 1.0, false);
		GT_CHECK(T.GetStates()[0] == EGTGateState::Passed);
		FGTGateEvent E;
		GT_CHECK(T.GetLastEvent(E) && E.bPassed && std::fabs(E.MissM - 12.0) < 1e-9 && !E.bBullseye);
		GT_CHECK_NEAR(E.Precision, GTGatePrecision(12.0, 18.0), 1e-12);
	}
	{
		// Being seen resets the streak (any exposure): gate 1, seen on the way to gate 2, gate 2 earns x1 again.
		FGTGateTracker T;
		T.Reset(Gates);
		FlyLine(T, Gates, FGTVec3(0, 0, 30), FGTVec3(0, 150, 30), 1.0, Clock);
		GT_CHECK_EQ(T.Streak, 1);
		FlyLine(T, Gates, FGTVec3(0, 150, 30), FGTVec3(0, 160, 30), 1.0, Clock, true);
		GT_CHECK_EQ(T.Streak, 0);
		FlyLine(T, Gates, FGTVec3(0, 160, 30), FGTVec3(0, 220, 30), 1.0, Clock);
		GT_CHECK_EQ(T.LinePoints, 750 + 750);
		GT_CHECK_EQ(T.BestStreak, 1);
	}
	{
		// No gates: nothing happens, nothing is owed.
		FGTGateTracker T;
		const std::vector<FGTGate> None;
		T.Reset(None);
		FlyLine(T, None, FGTVec3(0, 0, 30), FGTVec3(0, 500, 30), 5.0, Clock);
		GT_CHECK(!T.HasGates() && T.LinePoints == 0 && T.GetNextOpen() == -1);
		GT_CHECK_EQ(GTMaxLinePoints(0), 0);
	}
}

GT_TEST(gates_in_the_run_core_never_change_the_flight_and_missing_them_is_not_a_failure)
{
	// The same scripted stick with and without gates: the flight is bit-identical; the gates only score. A line that misses every gate completes.
	FFlatGround Ground(100.0);
	FGTMissionSpec M;
	M.MissionId = "gates_flat";
	M.Aircraft = EGTAircraftId::Petrel;
	M.StartAglM = 30.0;
	M.GoalNorthM = 1200.0;
	M.Route = {{0.0, 0.0}, {0.0, 1200.0}};
	FGTMissionSpec WithGates = M;
	for (double N : {200.0, 400.0, 600.0, 800.0, 1000.0}) { WithGates.Gates.push_back(GateAt(40.0, N, 130.0)); }    // 40 m to the right (inside the 54 m miss window): all missed
	FGTFlightRun A, B;
	A.Start(M, &Ground, nullptr);
	B.Start(WithGates, &Ground, nullptr);
	FGTPilotInput In;
	while (A.IsRunning() && B.IsRunning()) { A.StepTick(In); B.StepTick(In); }
	GT_CHECK(A.GetOutcome() == EGTRunOutcome::Complete && B.GetOutcome() == EGTRunOutcome::Complete);
	GT_CHECK(A.GetPositionM().X == B.GetPositionM().X && A.GetPositionM().Y == B.GetPositionM().Y && A.GetPositionM().Z == B.GetPositionM().Z);
	const FGTRunSummary S = B.GetSummary();
	GT_INFO("five gates 40 m off the line: passed %d, missed %d, line points %d, outcome %s", S.GatesPassed, S.GatesMissed, S.LinePoints, GTOutcomeText(S.Outcome));
	GT_CHECK_EQ(S.GatesTotal, 5);
	GT_CHECK_EQ(S.GatesPassed, 0);
	GT_CHECK_EQ(S.GatesMissed, 5);
	GT_CHECK_EQ(S.LinePoints, 0);
}
