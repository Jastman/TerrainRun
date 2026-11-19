// Per-aircraft leaderboard (Scoring/GTLeaderboard.h): ranks per aircraft per day, file round trip, hostile input.
#include <string>

#include "GTTestHarness.h"
#include "Scoring/GTLeaderboard.h"

static FGTLeaderRow MakeRow(const char* Aircraft, const char* Initials, int Points, double Seconds, int Day = 10)
{
	FGTLeaderRow R;
	R.Aircraft = Aircraft;
	R.Initials = Initials;
	R.Points = Points;
	R.FlightSeconds = Seconds;
	R.SeenSeconds = 1.5;
	R.Code = "ABCD";
	R.Day = Day;
	return R;
}

GT_TEST(leaderboard_ranks_per_aircraft_and_per_day)
{
	FGTLeaderboard B;
	B.Add(MakeRow("PETREL", "AAA", 800, 60.0));
	B.Add(MakeRow("PETREL", "BBB", 900, 70.0));
	B.Add(MakeRow("LANTERN", "CCC", 1000, 50.0));
	B.Add(MakeRow("PETREL", "OLD", 5000, 40.0, 9));   // yesterday never counts
	GT_CHECK_EQ(B.RankIfAdded("PETREL", 10, 950, 65.0), 1);
	GT_CHECK_EQ(B.RankIfAdded("PETREL", 10, 850, 65.0), 2);
	GT_CHECK_EQ(B.RankIfAdded("PETREL", 10, 100, 65.0), 3);
	GT_CHECK_EQ(B.RankIfAdded("HALCYON", 10, 100, 65.0), 1);   // an empty board: first
	GT_CHECK(B.BestFor("PETREL", 10) && B.BestFor("PETREL", 10)->Initials == "BBB");
	GT_CHECK(B.BestFor("HALCYON", 10) == nullptr);
	// A tie on points goes to the shorter flight.
	GT_CHECK_EQ(B.RankIfAdded("PETREL", 10, 900, 60.0), 1);
	GT_CHECK_EQ(B.RankIfAdded("PETREL", 10, 900, 80.0), 2);
	const auto Top = B.TopFor("PETREL", 10, 5);
	GT_CHECK_EQ(Top.size(), 2);
	GT_CHECK(Top[0].Initials == "BBB" && Top[1].Initials == "AAA");
}

GT_TEST(leaderboard_file_round_trip_and_hostile_input)
{
	FGTLeaderboard A;
	A.Add(MakeRow("HALCYON", "xy1z", 777, 123.4));
	A.Add(MakeRow("LANTERN", "", 12, 5.0));
	GT_CHECK(A.GetRows()[0].Initials == "XYZ");
	GT_CHECK(A.GetRows()[1].Initials == "AAA");
	FGTLeaderboard B;
	GT_CHECK_EQ(B.Parse(A.Serialize()), 2);
	GT_CHECK(B.GetRows()[0].Aircraft == "HALCYON" && B.GetRows()[0].Points == 777 && B.GetRows()[0].Day == 10);
	GT_CHECK_NEAR(B.GetRows()[0].FlightSeconds, 123.4, 1e-6);
	// Garbage lines are skipped, good lines survive.
	FGTLeaderboard C;
	GT_CHECK_EQ(C.Parse("not a row\n\tonly\ttabs\n# comment\nPETREL\tABC\t10\t1.0\t0.0\tQ\t3\n\n"), 1);
}
