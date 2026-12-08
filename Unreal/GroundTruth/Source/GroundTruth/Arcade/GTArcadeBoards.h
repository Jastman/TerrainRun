#pragma once

// TERRAIN RUN ARCADE: the cabinet's OWN leaderboard (Jake, 2026-12-07). Plain C++, header-only, tested in GroundTruthTests/Test_ArcadeBoards.cpp.
//
// SEPARATE STORAGE. The booth keeps <Saved>\GroundTruth\Leaderboard\leaderboard.tsv; the arcade keeps <Saved>\GroundTruth\Arcade\scores_arcade.tsv (kScoresFolder, kScoresFile). Neither
// program opens the other's file, so neither can read or overwrite the other's scores. The rows are the booth's FGTLeaderRow in the booth's tab-separated format (Scoring/GTLeaderboard.h,
// which is unchanged); only the file, the two scopes and the cap are the arcade's.
//
// TWO BOARDS PER MISSION AND DIFFICULTY: ALL TIME, and THIS WEEK. A week starts on Monday at 00:00 local time. Days are whole local days since 0001-01-01 (GTDayNumber), and 0001-01-01
// was a Monday, so the Monday of any day is Day - (Day mod 7). The clock is injected (a day number is passed in), so the tests can move it. A row from an earlier week never shows on the
// weekly board but stays in the file (it still counts for ALL TIME) until the cap below drops it.
//
// CAP. Each board (one mission at one difficulty) keeps at most kBoardStoredCap rows of its best ALL-TIME runs plus at most kBoardStoredCap of the best of the week that Today is in,
// so a cabinet that runs for years does not grow the file without end and the weekly board never loses a row to the all-time cut.

#include <algorithm>
#include <cstdint>
#include <functional>
#include <limits>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "Scoring/GTLeaderboard.h"

namespace GTArcade
{
	inline constexpr const char* kScoresFolder = "Arcade";            // under <Saved>\GroundTruth
	inline constexpr const char* kScoresFile = "scores_arcade.tsv";   // never the booth's leaderboard.tsv
	inline constexpr size_t kBoardStoredCap = 100;                    // per board, per scope
	inline constexpr size_t kBoardShown = 10;                         // rows the Wall lists

	/** The Monday (00:00 local) of the week a day number is in. Works for any day from 0001-01-01 on. */
	inline int32_t WeekStartDay(int32_t Day)
	{
		int32_t R = Day % 7;
		if (R < 0) { R += 7; }
		return Day - R;
	}

	/** The injected clock: today's local day number. The game passes the real date; the tests pass any number. */
	using FDayClock = std::function<int32_t()>;

	class FGTArcadeBoards
	{
	public:
		explicit FGTArcadeBoards(FDayClock InClock = FDayClock()) : Clock(std::move(InClock)) {}

		int32_t Today() const { return Clock ? Clock() : 0; }
		int32_t WeekStart() const { return WeekStartDay(Today()); }

		size_t Parse(const std::string& Text) { return Store.Parse(Text); }
		std::string Serialize() const { return Store.Serialize(); }
		size_t Size() const { return Store.Size(); }
		const FGTLeaderboard& Rows() const { return Store; }

		/** Adds a finished run and applies the cap. */
		void Add(FGTLeaderRow Row)
		{
			Store.Add(std::move(Row));
			Trim();
		}

		/** ALL TIME: one board's best rows, best first, at most Count. */
		std::vector<FGTLeaderRow> TopAllTime(const std::string& Mission, const std::string& Difficulty, size_t Count = kBoardShown) const
		{
			return Store.TopForBoard(Mission, std::string(), Difficulty, std::numeric_limits<int32_t>::min(), std::numeric_limits<int32_t>::max(), Count);
		}

		/** THIS WEEK: the same board, only the rows of the week Today is in (Monday to Sunday). */
		std::vector<FGTLeaderRow> TopWeek(const std::string& Mission, const std::string& Difficulty, size_t Count = kBoardShown) const
		{
			const int32_t First = WeekStart();
			return Store.TopForBoard(Mission, std::string(), Difficulty, First, First + 6, Count);
		}

		/** The rank (1 = best) a result takes, or took once added, on the ALL TIME board. */
		int RankAllTime(const std::string& Mission, const std::string& Difficulty, int32_t Points, double FlightSeconds) const
		{
			return Store.RankOnBoard(Mission, std::string(), Difficulty, std::numeric_limits<int32_t>::min(), std::numeric_limits<int32_t>::max(), Points, FlightSeconds);
		}

		/** The rank (1 = best) a result takes, or took once added, on THIS WEEK's board. */
		int RankWeek(const std::string& Mission, const std::string& Difficulty, int32_t Points, double FlightSeconds) const
		{
			const int32_t First = WeekStart();
			return Store.RankOnBoard(Mission, std::string(), Difficulty, First, First + 6, Points, FlightSeconds);
		}

		/** Drops rows beyond the cap (see the top of the file). Called by Add; safe to call after Parse too. */
		void Trim()
		{
			const std::vector<FGTLeaderRow>& All = Store.GetRows();
			const int32_t First = WeekStart();
			std::map<std::pair<std::string, std::string>, std::vector<size_t>> ByBoard;
			for (size_t I = 0; I < All.size(); ++I) { ByBoard[{ All[I].Mission, FGTLeaderboard::CleanDifficulty(All[I].Difficulty) }].push_back(I); }
			std::vector<bool> Keep(All.size(), false);
			bool bDropped = false;
			for (auto& Entry : ByBoard)
			{
				std::vector<size_t>& Idx = Entry.second;
				std::stable_sort(Idx.begin(), Idx.end(), [&All](size_t A, size_t B) { return FGTLeaderboard::Better(All[A], All[B]); });
				size_t Week = 0;
				for (size_t K = 0; K < Idx.size(); ++K)
				{
					const bool bThisWeek = All[Idx[K]].Day >= First && All[Idx[K]].Day <= First + 6;
					if (K < kBoardStoredCap) { Keep[Idx[K]] = true; }
					if (bThisWeek && Week++ < kBoardStoredCap) { Keep[Idx[K]] = true; }
				}
			}
			for (size_t I = 0; I < All.size(); ++I) { if (!Keep[I]) { bDropped = true; break; } }
			if (!bDropped) { return; }
			FGTLeaderboard Kept;
			for (size_t I = 0; I < All.size(); ++I) { if (Keep[I]) { Kept.Add(All[I]); } }
			Store = std::move(Kept);
		}

	private:
		FDayClock Clock;
		FGTLeaderboard Store;
	};
}
