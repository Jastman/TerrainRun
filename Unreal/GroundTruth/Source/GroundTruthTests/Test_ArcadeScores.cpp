// TERRAIN RUN ARCADE (ARCADE.md feature 11): local high scores. One board per mission and per difficulty, the file's ninth column, and the held-stick repeat of the initials entry
// (Arcade/GTArcadeScores.h, Scoring/GTLeaderboard.h, the held direction in Flow/GTInputLayer.h). The result screen's flow is in Test_ArcadeResult.cpp.
#include <limits>
#include <string>
#include <vector>

#include "Arcade/GTArcadeScores.h"
#include "Flow/GTInputLayer.h"
#include "GTTestHarness.h"
#include "Scoring/GTLeaderboard.h"

namespace
{
	const int32_t GTASLo = std::numeric_limits<int32_t>::min();
	const int32_t GTASHi = std::numeric_limits<int32_t>::max();

	FGTLeaderRow GTASRow(const char* Aircraft, const char* Initials, int Points, double Seconds, const char* Mission, const char* Difficulty = nullptr, int Day = 739957)
	{
		FGTLeaderRow R;
		R.Aircraft = Aircraft;
		R.Initials = Initials;
		R.Points = Points;
		R.FlightSeconds = Seconds;
		R.SeenSeconds = 0.5;
		R.Code = "ABCD";
		R.Day = Day;
		R.Mission = Mission;
		if (Difficulty) { R.Difficulty = Difficulty; }
		return R;
	}

	/** A small cabinet's worth of scores: Waimea at normal (three rows and one from before the mission column), Waimea at hard, Zion at normal. */
	FGTLeaderboard GTASBoard()
	{
		FGTLeaderboard B;
		B.Add(GTASRow("PETREL", "JAK", 21000, 61.0, "real_petrel_waimea"));
		B.Add(GTASRow("PETREL", "AMY", 24000, 58.0, "real_petrel_waimea", "normal"));
		B.Add(GTASRow("PETREL", "HRD", 30000, 55.0, "real_petrel_waimea", "hard"));        // a hard run scores more: it must not sit on the normal board
		B.Add(GTASRow("PETREL", "BOB", 19000, 70.0, "real_petrel_waimea", "normal", 739950));
		B.Add(GTASRow("PETREL", "OLD", 20000, 66.0, ""));                                  // saved before the mission column existed
		B.Add(GTASRow("LANTERN", "ZIO", 26000, 80.0, "real_lantern_zion"));
		return B;
	}

	/** Seconds of one held direction in 1/60 steps; returns the times (since the hold began) of every step the repeat gave. */
	std::vector<double> GTASHold(GTArcade::FHoldRepeat& R, int Direction, double Seconds, int* OutSum = nullptr)
	{
		std::vector<double> Times;
		const int Frames = static_cast<int>(Seconds * 60.0 + 0.5);
		for (int I = 0; I < Frames; ++I)
		{
			const int Step = R.Update(Direction, 1.0 / 60.0);
			if (Step != 0) { Times.push_back(static_cast<double>(I) / 60.0); }
			if (OutSum) { *OutSum += Step; }
		}
		return Times;
	}
}

GT_TEST(arcade_scores_the_default_difficulty_is_the_word_older_rows_get)
{
	GT_CHECK(std::string(GTArcade::kDefaultDifficulty) == "normal");
	GT_CHECK(std::string(GTArcade::kDefaultDifficulty) == FGTLeaderboard::DefaultDifficulty());
	GT_CHECK(FGTLeaderRow().Difficulty == GTArcade::kDefaultDifficulty);                   // a row nobody set a difficulty on
	GT_CHECK(FGTLeaderboard::CleanDifficulty("") == GTArcade::kDefaultDifficulty);
	GT_CHECK(FGTLeaderboard::CleanDifficulty("Hard") == "hard" && FGTLeaderboard::CleanDifficulty("HARD") == "hard" && FGTLeaderboard::CleanDifficulty(" hard ") == "hard");
	GT_CHECK(FGTLeaderboard::CleanDifficulty("ha\trd\n") == "hard");                       // a tab or a line end can never reach the file
	GT_CHECK(FGTLeaderboard::CleanDifficulty("\t\n !") == GTArcade::kDefaultDifficulty);   // nothing usable: normal
	GT_CHECK(FGTLeaderboard::CleanDifficulty("an_extremely_long_difficulty_name").size() == 16);
}

GT_TEST(arcade_scores_every_board_is_one_mission_at_one_difficulty)
{
	const FGTLeaderboard B = GTASBoard();
	const auto Normal = B.TopForBoard("real_petrel_waimea", "PETREL", "normal", GTASLo, GTASHi, 10);
	GT_CHECK_EQ(Normal.size(), 4);                                                         // the hard 30000 is not here, the older row without a mission is
	GT_CHECK(Normal.size() == 4 && Normal[0].Initials == "AMY" && Normal[1].Initials == "JAK" && Normal[2].Initials == "OLD" && Normal[3].Initials == "BOB");
	const auto Hard = B.TopForBoard("real_petrel_waimea", "PETREL", "hard", GTASLo, GTASHi, 10);
	GT_CHECK(Hard.size() == 1 && Hard[0].Initials == "HRD");
	GT_CHECK(B.TopForBoard("real_petrel_waimea", "PETREL", "easy", GTASLo, GTASHi, 10).empty());   // nobody has flown it on easy yet
	GT_CHECK_EQ(B.TopForBoard("real_petrel_waimea", "PETREL", "Hard", GTASLo, GTASHi, 10).size(), 1);   // the key ignores case
	GT_CHECK_EQ(B.TopForBoard("real_petrel_waimea", "PETREL", "", GTASLo, GTASHi, 10).size(), 4);       // no difficulty asked for: normal
	const auto Zion = B.TopForBoard("real_lantern_zion", "LANTERN", GTArcade::kDefaultDifficulty, GTASLo, GTASHi, 10);
	GT_CHECK(Zion.size() == 1 && Zion[0].Initials == "ZIO");                               // another mission is another board
	GT_CHECK_EQ(B.TopForBoard("real_petrel_waimea", "PETREL", "normal", GTASLo, GTASHi, 2).size(), 2);  // the cut to the top N
	GT_CHECK_EQ(B.TopForBoard("real_petrel_waimea", "PETREL", "normal", 739957, 739957, 10).size(), 3); // a day range (an event's board)
	GT_CHECK_EQ(B.TopForBoard("real_petrel_waimea", "", "normal", GTASLo, GTASHi, 10).size(), 3);       // without the legacy aircraft the older row is nobody's
	// The booth's own query is untouched: one mission, every difficulty.
	GT_CHECK_EQ(B.TopForMission("real_petrel_waimea", "PETREL", GTASLo, GTASHi, 10).size(), 5);
	GT_CHECK(FGTLeaderboard::OnBoard(B.GetRows()[2], "real_petrel_waimea", "PETREL", "hard") && !FGTLeaderboard::OnBoard(B.GetRows()[2], "real_petrel_waimea", "PETREL", "normal"));
}

GT_TEST(arcade_scores_the_rank_is_the_place_the_run_takes_on_its_board)
{
	FGTLeaderboard B = GTASBoard();
	const char* M = "real_petrel_waimea";
	GT_CHECK_EQ(B.RankOnBoard(M, "PETREL", "normal", GTASLo, GTASHi, 25000, 60.0), 1);     // the hard 30000 does not outrank a normal run
	GT_CHECK_EQ(B.RankOnBoard(M, "PETREL", "normal", GTASLo, GTASHi, 22000, 60.0), 2);
	GT_CHECK_EQ(B.RankOnBoard(M, "PETREL", "normal", GTASLo, GTASHi, 100, 60.0), 5);
	GT_CHECK_EQ(B.RankOnBoard(M, "PETREL", "hard", GTASLo, GTASHi, 25000, 60.0), 2);       // the same run on the hard board
	GT_CHECK_EQ(B.RankOnBoard(M, "PETREL", "easy", GTASLo, GTASHi, 100, 60.0), 1);         // an empty board: first
	GT_CHECK_EQ(B.RankOnBoard("real_lantern_zion", "LANTERN", "normal", GTASLo, GTASHi, 100, 60.0), 2);
	GT_CHECK_EQ(B.RankOnBoard(M, "PETREL", "normal", 739957, 739957, 19500, 60.0), 4);     // inside a day range, the older 19000 does not count
	// Equal points: the shorter flight is ahead. Equal points and time: the earlier entry keeps its place, so the newcomer is behind it.
	GT_CHECK_EQ(B.RankOnBoard(M, "PETREL", "normal", GTASLo, GTASHi, 24000, 50.0), 1);
	GT_CHECK_EQ(B.RankOnBoard(M, "PETREL", "normal", GTASLo, GTASHi, 24000, 59.0), 2);
	GT_CHECK_EQ(B.RankOnBoard(M, "PETREL", "normal", GTASLo, GTASHi, 24000, 58.0), 2);
	// The rank shown on the Debrief is the row's place on the Wall's board once it is saved, for any score.
	const int Points[6] = {26000, 24000, 23999, 20000, 19000, 5};
	for (int I = 0; I < 6; ++I)
	{
		FGTLeaderboard Copy = B;
		const int Rank = Copy.RankOnBoard(M, "PETREL", "normal", GTASLo, GTASHi, Points[I], 58.0);
		Copy.Add(GTASRow("PETREL", "NEW", Points[I], 58.0, M));
		const auto Top = Copy.TopForBoard(M, "PETREL", "normal", GTASLo, GTASHi, 100);
		GT_CHECK_MSG(Rank >= 1 && static_cast<size_t>(Rank) <= Top.size() && Top[static_cast<size_t>(Rank - 1)].Initials == "NEW", "%d points: rank %d is not the row's place", Points[I], Rank);
	}
}

GT_TEST(arcade_scores_the_file_keeps_the_difficulty_and_older_files_still_load)
{
	const FGTLeaderboard A = GTASBoard();
	const std::string Text = A.Serialize();
	GT_CHECK(Text.find("difficulty") != std::string::npos);                                // the header names the ninth column
	GT_CHECK(Text.find("real_petrel_waimea\thard\n") != std::string::npos && Text.find("real_petrel_waimea\tnormal\n") != std::string::npos);
	FGTLeaderboard B;
	GT_CHECK_EQ(B.Parse(Text), 6);
	// Closing the game and starting it again shows the same boards (the file is the only thing that survives).
	const auto Before = A.TopForBoard("real_petrel_waimea", "PETREL", "normal", GTASLo, GTASHi, 10);
	const auto After = B.TopForBoard("real_petrel_waimea", "PETREL", "normal", GTASLo, GTASHi, 10);
	GT_CHECK_EQ(Before.size(), After.size());
	for (size_t I = 0; I < Before.size() && I < After.size(); ++I)
	{
		GT_CHECK(Before[I].Initials == After[I].Initials && Before[I].Points == After[I].Points && Before[I].Mission == After[I].Mission && Before[I].Difficulty == After[I].Difficulty);
	}
	GT_CHECK_EQ(B.TopForBoard("real_petrel_waimea", "PETREL", "hard", GTASLo, GTASHi, 10).size(), 1);
	GT_CHECK(B.Serialize() == Text);                                                       // and saving it again changes nothing
	// A file from before the column (eight columns), and from before the mission column (seven): every row is a normal one.
	FGTLeaderboard Old;
	GT_CHECK_EQ(Old.Parse("# groundtruth leaderboard 2: aircraft, initials, points, flight_seconds, seen_seconds, code, day, mission\n"
		"PETREL\tJAK\t21000\t61\t0.5\tABCD\t739957\treal_petrel_waimea\nPETREL\tOLD\t20000\t66\t0.5\tABCD\t739950\n"), 2);
	GT_CHECK(Old.GetRows()[0].Difficulty == "normal" && Old.GetRows()[1].Difficulty == "normal" && Old.GetRows()[1].Mission.empty());
	GT_CHECK_EQ(Old.TopForBoard("real_petrel_waimea", "PETREL", GTArcade::kDefaultDifficulty, GTASLo, GTASHi, 10).size(), 2);
	GT_CHECK(Old.Serialize().find("\treal_petrel_waimea\tnormal\n") != std::string::npos); // the next save writes the column
	GT_CHECK_EQ(Old.Parse("PETREL\tJAK\t21000\t61\t0.5\tABCD\t739957\treal_petrel_waimea\t\n"), 1);   // an empty ninth column: normal
	GT_CHECK(Old.GetRows()[0].Difficulty == "normal");
	// What is added is cleaned, so a row can never break the file.
	FGTLeaderboard C;
	C.Add(GTASRow("PETREL", "abc", 1, 2.0, "m", "Ha\trd!"));
	C.Add(GTASRow("PETREL", "abc", 1, 2.0, "m", ""));
	GT_CHECK(C.GetRows()[0].Difficulty == "hard" && C.GetRows()[1].Difficulty == "normal");
	// The seven-column form (the booth's flights feed) never grows a column.
	const std::string Seven = A.Serialize(false);
	GT_CHECK(Seven.find("hard") == std::string::npos && Seven.find("real_petrel_waimea") == std::string::npos);
	const size_t RowStart = Seven.find('\n') + 1;
	const std::string FirstRow = Seven.substr(RowStart, Seven.find('\n', RowStart) - RowStart);
	int Tabs = 0;
	for (char Ch : FirstRow) { if (Ch == '\t') { ++Tabs; } }
	GT_CHECK_EQ(Tabs, 6);
}

GT_TEST(arcade_scores_a_held_stick_repeats_after_a_delay_at_a_steady_rate)
{
	GTArcade::FHoldRepeat R;
	R.Update(0, 1.0 / 60.0);                                                               // the stick at rest
	GT_CHECK_EQ(R.Update(1, 1.0 / 60.0), 0);                                               // the push itself is the input layer's step, not a repeat
	int Sum = 0;
	std::vector<double> Times = GTASHold(R, 1, 3.0, &Sum);
	GT_CHECK(!Times.empty());
	if (!Times.empty())
	{
		GT_CHECK_RANGE(Times.front(), GTArcade::kInitialsRepeatDelaySeconds - 0.02, GTArcade::kInitialsRepeatDelaySeconds + 0.04);   // nothing before the delay
		for (size_t I = 1; I < Times.size(); ++I)
		{
			GT_CHECK_MSG(Times[I] - Times[I - 1] >= GTArcade::kInitialsRepeatIntervalSeconds - 1.0e-9, "steps %g s apart", Times[I] - Times[I - 1]);
			GT_CHECK_MSG(Times[I] - Times[I - 1] <= GTArcade::kInitialsRepeatIntervalSeconds + 0.02, "steps %g s apart", Times[I] - Times[I - 1]);
		}
	}
	GT_CHECK_EQ(Sum, static_cast<int>(Times.size()));                                      // every step is one letter up
	GT_CHECK_RANGE(static_cast<double>(Times.size()), 21.0, 25.0);                         // about 23 letters in 3 s: the whole alphabet takes about that long
	GT_INFO("a 3 s hold gives %d repeat steps after the first (delay %.2f s, interval %.2f s)", static_cast<int>(Times.size()), GTArcade::kInitialsRepeatDelaySeconds, GTArcade::kInitialsRepeatIntervalSeconds);
	// Letting go ends it; the next hold waits the delay again; the other direction steps the other way.
	R.Update(0, 1.0 / 60.0);
	R.Update(-1, 1.0 / 60.0);
	GT_CHECK(GTASHold(R, -1, 0.3).empty());
	Sum = 0;
	Times = GTASHold(R, -1, 0.5, &Sum);
	GT_CHECK(Times.size() >= 3 && Sum == -static_cast<int>(Times.size()));
	// Up to down without passing through rest (both keys for a frame, a fast flick): the delay starts again.
	R.Update(1, 1.0 / 60.0);
	GT_CHECK(GTASHold(R, 1, 0.3).empty());
}

GT_TEST(arcade_scores_a_stuck_stick_stops_repeating_and_a_long_frame_gives_one_step)
{
	GTArcade::FHoldRepeat R;
	R.Update(0, 1.0 / 60.0);
	R.Update(1, 1.0 / 60.0);
	const std::vector<double> Times = GTASHold(R, 1, 60.0);                                // an elbow on the stick for a minute
	GT_CHECK(!Times.empty() && Times.back() <= GTArcade::kInitialsRepeatMaxSeconds + 1.0e-6);
	GT_CHECK(Times.size() >= 90 && Times.size() <= 110);                                   // about 12 s of repeats, then nothing more
	R.Update(0, 1.0 / 60.0);                                                               // let go and push again: it repeats again
	R.Update(1, 1.0 / 60.0);
	GT_CHECK(!GTASHold(R, 1, 1.0).empty());
	// One long frame (a hitch) is one step, not a burst, and the next step is a whole interval later.
	GTArcade::FHoldRepeat H;
	H.Update(0, 0.016);
	H.Update(1, 0.016);
	GT_CHECK_EQ(H.Update(1, 2.0), 1);
	GT_CHECK_EQ(H.Update(1, 0.016), 0);
	GT_CHECK_EQ(H.Update(1, 0.016), 0);
	GT_CHECK_EQ(H.Update(1, 0.10), 1);
}

GT_TEST(arcade_scores_a_stick_held_when_the_screen_opens_is_ignored_until_it_is_let_go)
{
	GTArcade::FHoldRepeat R;                                                               // new, or Reset(): the result screen has just opened
	GT_CHECK(GTASHold(R, 1, 5.0).empty());                                                 // still pulled from the flight: no letter turns
	R.Update(0, 1.0 / 60.0);
	R.Update(1, 1.0 / 60.0);
	GT_CHECK(!GTASHold(R, 1, 1.0).empty());                                                // let go and pushed again: it works
	R.Reset();
	GT_CHECK(GTASHold(R, 1, 5.0).empty());                                                 // and Reset() asks for a fresh push again
}

GT_TEST(arcade_scores_the_input_mapper_reports_the_held_up_or_down)
{
	using C = EGTControl;
	const C Ups[3] = {C::PadDUp, C::KeyUp, C::KeyW};
	const C Downs[3] = {C::PadDDown, C::KeyDown, C::KeyS};
	for (int I = 0; I < 3; ++I)
	{
		FGTFlowInputMapper Mapper;
		FGTRawInput Raw;
		GT_CHECK_EQ(Mapper.Update(Raw).InitialsHoldY, 0);
		Raw.Set(Ups[I], true);
		FGTFlowInput In = Mapper.Update(Raw);
		GT_CHECK(In.MoveY == 1 && In.InitialsHoldY == 1);                                  // the push: one step, and held
		In = Mapper.Update(Raw);
		GT_CHECK(In.MoveY == 0 && In.InitialsHoldY == 1);                                  // still held: no second edge, the hold is what the Debrief repeats on
		Raw.Set(Downs[I], true);
		GT_CHECK_EQ(Mapper.Update(Raw).InitialsHoldY, 0);                                  // up and down together: neither
		Raw.Set(Ups[I], false);
		GT_CHECK_EQ(Mapper.Update(Raw).InitialsHoldY, -1);
		Raw.Set(Downs[I], false);
		GT_CHECK_EQ(Mapper.Update(Raw).InitialsHoldY, 0);
	}
	// The analog stick: held from the step threshold until it falls back under the release point (the mapper's own hysteresis).
	FGTFlowInputMapper Mapper;
	FGTRawInput Raw;
	Mapper.Update(Raw);
	Raw.LeftY = 0.9f;
	FGTFlowInput In = Mapper.Update(Raw);
	GT_CHECK(In.MoveY == 1 && In.InitialsHoldY == 1);
	Raw.LeftY = 0.5f;
	GT_CHECK_EQ(Mapper.Update(Raw).InitialsHoldY, 1);
	Raw.LeftY = 0.2f;
	GT_CHECK_EQ(Mapper.Update(Raw).InitialsHoldY, 0);
	Raw.LeftY = -0.9f;
	GT_CHECK_EQ(Mapper.Update(Raw).InitialsHoldY, -1);
	// Left and right, and every button, are not it.
	FGTRawInput Other;
	Other.Set(C::PadDLeft, true);
	Other.Set(C::KeyRight, true);
	Other.Set(C::PadA, true);
	Other.LeftX = 1.0f;
	FGTFlowInputMapper Side;
	GT_CHECK_EQ(Side.Update(Other).InitialsHoldY, 0);
}
