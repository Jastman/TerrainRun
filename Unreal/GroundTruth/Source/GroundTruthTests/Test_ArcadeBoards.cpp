// TERRAIN RUN ARCADE: the cabinet's own leaderboard, ALL TIME and THIS WEEK (Arcade/GTArcadeBoards.h). The booth's board (Test_Leaderboard.cpp, Test_ArcadeScores.cpp) is unchanged.
#include <string>
#include <vector>

#include "Arcade/GTArcadeBoards.h"
#include "GTTestHarness.h"
#include "Scoring/GTLeaderboard.h"

namespace
{
	const int32_t GTABWed = 739951;   // 2026-12-02, a Wednesday (2026-12-01 is 739950, a Tuesday)

	FGTLeaderRow GTABRow(const char* Initials, int Points, double Seconds, int32_t Day, const char* Mission = "real_petrel_waimea", const char* Difficulty = "normal")
	{
		FGTLeaderRow R;
		R.Aircraft = "PETREL";
		R.Initials = Initials;
		R.Points = Points;
		R.FlightSeconds = Seconds;
		R.Code = "ABCD";
		R.Day = Day;
		R.Mission = Mission;
		R.Difficulty = Difficulty;
		return R;
	}
}

GT_TEST(arcade_boards_use_their_own_file_never_the_booths)
{
	GT_CHECK(std::string(GTArcade::kScoresFile) == "scores_arcade.tsv");
	GT_CHECK(std::string(GTArcade::kScoresFile) != "leaderboard.tsv");
	GT_CHECK(std::string(GTArcade::kScoresFolder) != "Leaderboard");
	// Two stores never see each other's rows: the booth's board is its own object and file.
	FGTLeaderboard Booth;
	Booth.Add(GTABRow("BTH", 90000, 50.0, GTABWed));
	GTArcade::FGTArcadeBoards Arcade([] { return GTABWed; });
	GT_CHECK(Arcade.Size() == 0 && Arcade.TopAllTime("real_petrel_waimea", "normal").empty());
	Arcade.Add(GTABRow("ARC", 1000, 80.0, GTABWed));
	GT_CHECK(Booth.Size() == 1 && Arcade.Size() == 1);
	// What the arcade writes reads back into the arcade's board, rows intact.
	GTArcade::FGTArcadeBoards Again([] { return GTABWed; });
	GT_CHECK(Again.Parse(Arcade.Serialize()) == 1);
	const auto Top = Again.TopAllTime("real_petrel_waimea", "normal");
	GT_CHECK(Top.size() == 1 && Top[0].Initials == "ARC" && Top[0].Points == 1000);
}

GT_TEST(arcade_boards_week_starts_on_monday_at_midnight_local)
{
	GT_CHECK_EQ(GTArcade::WeekStartDay(GTABWed), 739950 - 1);    // Monday 2026-11-30
	GT_CHECK_EQ(GTArcade::WeekStartDay(739949), 739949);         // Monday itself
	GT_CHECK_EQ(GTArcade::WeekStartDay(739948), 739942);         // Sunday 2026-11-29 belongs to the week of Monday 2026-11-23
	GT_CHECK_EQ(GTArcade::WeekStartDay(739955), 739949);         // Sunday 2026-12-06: the same week
	GT_CHECK_EQ(GTArcade::WeekStartDay(739956), 739956);         // Monday 2026-12-07: a new week
	GT_CHECK_EQ(GTArcade::WeekStartDay(GTDayNumber(2026, 11, 30)), GTDayNumber(2026, 11, 30));
	GT_CHECK(GTArcade::WeekStartDay(GTDayNumber(2027, 1, 1)) == GTDayNumber(2026, 12, 28));   // across the year end
	for (int32_t D = 739900; D < 740000; ++D)
	{
		const int32_t M = GTArcade::WeekStartDay(D);
		GT_CHECK(M <= D && D - M < 7 && M % 7 == 0);
	}
}

GT_TEST(arcade_boards_the_weekly_board_hides_older_weeks_but_the_file_keeps_them)
{
	int32_t Now = GTABWed;
	GTArcade::FGTArcadeBoards B([&Now] { return Now; });
	B.Add(GTABRow("OLD", 50000, 60.0, 739948));   // Sunday of last week
	B.Add(GTABRow("MON", 20000, 60.0, 739949));   // this Monday
	B.Add(GTABRow("WED", 30000, 60.0, GTABWed));
	const auto Week = B.TopWeek("real_petrel_waimea", "normal");
	GT_CHECK(Week.size() == 2 && Week[0].Initials == "WED" && Week[1].Initials == "MON");
	const auto All = B.TopAllTime("real_petrel_waimea", "normal");
	GT_CHECK(All.size() == 3 && All[0].Initials == "OLD");
	GT_CHECK(B.Size() == 3);                       // still in the file
	Now = 739956;                                  // next Monday: the week turns over, nothing is deleted
	GT_CHECK(B.TopWeek("real_petrel_waimea", "normal").empty());
	GT_CHECK(B.TopAllTime("real_petrel_waimea", "normal").size() == 3 && B.Size() == 3);
	GT_CHECK_EQ(B.RankWeek("real_petrel_waimea", "normal", 1, 99.0), 1);   // first on an empty week
	GT_CHECK_EQ(B.RankAllTime("real_petrel_waimea", "normal", 1, 99.0), 4);
}

GT_TEST(arcade_boards_are_per_mission_and_per_difficulty)
{
	GTArcade::FGTArcadeBoards B([] { return GTABWed; });
	B.Add(GTABRow("AAA", 10000, 60.0, GTABWed));
	B.Add(GTABRow("BBB", 90000, 60.0, GTABWed, "real_petrel_waimea", "hard"));
	B.Add(GTABRow("CCC", 80000, 60.0, GTABWed, "real_lantern_zion"));
	GT_CHECK(B.TopAllTime("real_petrel_waimea", "normal").size() == 1);
	GT_CHECK(B.TopWeek("real_petrel_waimea", "hard").size() == 1 && B.TopWeek("real_petrel_waimea", "hard")[0].Initials == "BBB");
	GT_CHECK(B.TopWeek("real_lantern_zion", "normal").size() == 1);
	GT_CHECK_EQ(B.RankWeek("real_petrel_waimea", "normal", 5000, 60.0), 2);
}

GT_TEST(arcade_boards_ties_and_ranks)
{
	GTArcade::FGTArcadeBoards B([] { return GTABWed; });
	B.Add(GTABRow("ONE", 20000, 60.0, GTABWed));
	B.Add(GTABRow("TWO", 20000, 60.0, GTABWed));    // same points, same time: the earlier entry stays ahead
	B.Add(GTABRow("FST", 20000, 55.0, GTABWed));    // same points, shorter flight: ahead of both
	B.Add(GTABRow("LOW", 10000, 40.0, GTABWed));
	for (const bool bWeek : { true, false })
	{
		const auto Top = bWeek ? B.TopWeek("real_petrel_waimea", "normal") : B.TopAllTime("real_petrel_waimea", "normal");
		GT_CHECK(Top.size() == 4 && Top[0].Initials == "FST" && Top[1].Initials == "ONE" && Top[2].Initials == "TWO" && Top[3].Initials == "LOW");
	}
	GT_CHECK_EQ(B.RankAllTime("real_petrel_waimea", "normal", 20000, 60.0), 4);   // a tie goes behind the rows already there, as the listing does
	GT_CHECK_EQ(B.RankWeek("real_petrel_waimea", "normal", 30000, 99.0), 1);
	GT_CHECK_EQ(B.RankWeek("real_petrel_waimea", "normal", 15000, 99.0), 4);
	// The rank before a run is added equals its place once added.
	const int Predicted = B.RankWeek("real_petrel_waimea", "normal", 15000, 99.0);
	B.Add(GTABRow("NEW", 15000, 99.0, GTABWed));
	const auto Top = B.TopWeek("real_petrel_waimea", "normal");
	GT_CHECK(Top.size() == 5 && Top[static_cast<size_t>(Predicted - 1)].Initials == "NEW");
}

GT_TEST(arcade_boards_the_cap_keeps_the_best_and_this_weeks_best)
{
	int32_t Now = GTABWed;
	GTArcade::FGTArcadeBoards B([&Now] { return Now; });
	// 130 old rows with high points (last month), then 130 weaker rows this week.
	for (int I = 0; I < 130; ++I) { B.Add(GTABRow("OLD", 100000 - I, 60.0, GTABWed - 30)); }
	GT_CHECK_EQ(B.Size(), GTArcade::kBoardStoredCap);                       // the cap on the all-time rows
	for (int I = 0; I < 130; ++I) { B.Add(GTABRow("NEW", 1000 + I, 60.0, GTABWed)); }
	GT_CHECK_EQ(B.Size(), GTArcade::kBoardStoredCap * 2);                    // 100 best all time + 100 best of the week
	const auto Week = B.TopWeek("real_petrel_waimea", "normal", 500);
	GT_CHECK(Week.size() == GTArcade::kBoardStoredCap && Week[0].Points == 1129);
	const auto All = B.TopAllTime("real_petrel_waimea", "normal", 500);
	GT_CHECK(All.size() == GTArcade::kBoardStoredCap * 2 && All[0].Points == 100000);
	// Another mission has its own cap.
	B.Add(GTABRow("ZZZ", 5, 60.0, GTABWed, "real_lantern_zion"));
	GT_CHECK_EQ(B.Size(), GTArcade::kBoardStoredCap * 2 + 1);
	// Trimmed rows survive a save and a load.
	GTArcade::FGTArcadeBoards Again([&Now] { return Now; });
	GT_CHECK_EQ(Again.Parse(B.Serialize()), B.Size());
}
