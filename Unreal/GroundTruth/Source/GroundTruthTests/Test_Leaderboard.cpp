// Per-aircraft leaderboard (Scoring/GTLeaderboard.h): ranks per aircraft per day, file round trip, hostile input.
#include <limits>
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

// ---- per-mission boards and the show's dates (2026-12-02: a hard mission must not rank beside an easy one) ----

static FGTLeaderRow MissionRow(const char* Aircraft, const char* Initials, int Points, double Seconds, int Day, const char* Mission)
{
	FGTLeaderRow R = MakeRow(Aircraft, Initials, Points, Seconds, Day);
	R.Mission = Mission;
	return R;
}

GT_TEST(leaderboard_day_numbers_match_unreal_and_parse_strictly)
{
	GT_CHECK_EQ(GTDayNumber(2026, 12, 1), 739950);   // FDateTime ticks / TicksPerDay on 2026-12-01, as in the booth's leaderboard.tsv
	GT_CHECK_EQ(GTDayNumber(2026, 12, 2), 739951);
	GT_CHECK_EQ(GTDayNumber(2028, 3, 1) - GTDayNumber(2028, 2, 28), 2);   // 2028 is a leap year
	int32_t D = 0;
	GT_CHECK(GTParseDay("2026-12-03", D) && D == 739952);
	GT_CHECK(!GTParseDay("12/03/2026", D) && !GTParseDay("2026-13-01", D) && !GTParseDay("", D) && !GTParseDay("2026-12", D));
	FGTBoardEvent E;
	E.Name = "Expo"; E.StartDay = 739950; E.EndDay = 739952;
	GT_CHECK(E.Contains(739950) && E.Contains(739952) && !E.Contains(739949) && !E.Contains(739953));
	GT_CHECK(!FGTBoardEvent().Contains(0));   // no event configured: never inside one
}

GT_TEST(leaderboard_missions_have_separate_boards_over_a_day_range)
{
	FGTLeaderboard B;
	B.Add(MissionRow("LANTERN", "EAS", 30000, 40.0, 739950, "nyc"));      // an easy mission's high score
	B.Add(MissionRow("PETREL", "MED", 20000, 30.0, 739950, "waimea"));
	B.Add(MissionRow("PETREL", "OLD", 22000, 31.0, 739940, "waimea"));   // before the show
	B.Add(MissionRow("PETREL", "LEG", 21000, 31.0, 739949, ""));          // saved before the mission column existed
	const int32_t Lo = std::numeric_limits<int32_t>::min(), Hi = std::numeric_limits<int32_t>::max();
	const auto Easy = B.TopForMission("nyc", "LANTERN", Lo, Hi, 10);
	GT_CHECK_EQ(Easy.size(), 1);   // the 30000 never appears on the other missions' boards
	const auto AllTime = B.TopForMission("waimea", "PETREL", Lo, Hi, 10);
	GT_CHECK_EQ(AllTime.size(), 3);   // the older row without a mission joins its aircraft's first mission
	GT_CHECK(AllTime[0].Initials == "OLD" && AllTime[1].Initials == "LEG" && AllTime[2].Initials == "MED");
	const auto Show = B.TopForMission("waimea", "PETREL", 739950, 739952, 10);
	GT_CHECK(Show.size() == 1 && Show[0].Initials == "MED");
	GT_CHECK(B.TopForMission("waimea_2", "", Lo, Hi, 10).empty());   // a second mission of the same aircraft claims no older rows
	GT_CHECK_EQ(B.TopForMission("waimea", "PETREL", Lo, Hi, 2).size(), 2);   // the cut to ten (here two)
}

GT_TEST(leaderboard_mission_column_round_trips_and_flights_stay_seven_columns)
{
	FGTLeaderboard A;
	A.Add(MissionRow("HALCYON", "ABC", 777, 12.5, 10, "lauterbrunnen"));
	FGTLeaderboard B;
	GT_CHECK_EQ(B.Parse(A.Serialize()), 1);
	GT_CHECK(B.GetRows()[0].Mission == "lauterbrunnen");
	GT_CHECK_EQ(B.Parse("PETREL\tABC\t10\t1.0\t0.0\tQ\t3\n"), 1);   // an older seven-column row still loads, with no mission
	GT_CHECK(B.GetRows()[0].Mission.empty());
	GT_CHECK(A.Serialize(false).find("lauterbrunnen") == std::string::npos);   // flights.tsv appends its own outcome column; the uploader reads by position
	GT_CHECK_EQ(B.Parse("PETREL\tABC\t10\t1.0\t0.0\tQ\t3\tm\textra\n"), 1);   // nine columns: the ninth is the difficulty (ARCADE, 2026-12-07; Test_ArcadeScores.cpp)
	GT_CHECK(B.GetRows()[0].Mission == "m" && B.GetRows()[0].Difficulty == "extra");
	GT_CHECK_EQ(B.Parse("PETREL\tABC\t10\t1.0\t0.0\tQ\t3\tm\thard\textra\n"), 0);   // ten columns: not a row
}
