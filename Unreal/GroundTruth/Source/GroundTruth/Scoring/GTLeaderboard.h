// Per-aircraft leaderboard (plain C++, no Unreal). One rank per aircraft; "today" is a caller-supplied day number (days since any epoch).
// Storage is a small tab-separated text file, one row per finished flight, so a crash never loses earlier rows and nothing needs a JSON parser.
// Only completed runs are ranked; a crash or time-out is a partial result and never enters the board.
// ARCADE (2026-12-07): a board is one mission at one difficulty (OnBoard, TopForBoard, RankOnBoard); the difficulty is the file's ninth column and a row without it is "normal".
#pragma once

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <sstream>
#include <string>
#include <vector>

struct FGTLeaderRow
{
	std::string Aircraft;       // GTAircraftName, for example "PETREL"
	std::string Initials;       // three letters A-Z
	int32_t Points = 0;
	double FlightSeconds = 0.0;
	double SeenSeconds = 0.0;
	std::string Code;           // the visitor's short flight code
	int32_t Day = 0;
	std::string Mission;        // mission id ("real_lantern_manhattan"); empty on rows saved before 2026-12-02 (matched by aircraft instead)
	std::string Difficulty = "normal";   // ARCADE (2026-12-07): a board is per mission AND per difficulty ("easy", "normal", "hard"); rows saved without the column are "normal"
};

/** A named show (for example a trade show) with an inclusive range of day numbers. While today falls inside it the Wall shows the event's boards as well as all-time. */
struct FGTBoardEvent
{
	std::string Name;           // e.g. "Expo"
	int32_t StartDay = 0;
	int32_t EndDay = -1;        // inclusive; the default (End before Start) is "no event"
	bool IsValid() const { return !Name.empty() && EndDay >= StartDay; }
	bool Contains(int32_t Day) const { return IsValid() && Day >= StartDay && Day <= EndDay; }
};

/** Day numbers are whole days since 0001-01-01, the same number Unreal's FDateTime ticks / TicksPerDay gives (2026-12-01 is 739950). */
inline int32_t GTDayNumber(int Year, int Month, int Day)
{
	const int Y = Month <= 2 ? Year - 1 : Year;
	const int Era = (Y >= 0 ? Y : Y - 399) / 400;
	const int Yoe = Y - Era * 400;
	const int Doy = (153 * (Month + (Month > 2 ? -3 : 9)) + 2) / 5 + Day - 1;
	const int Doe = Yoe * 365 + Yoe / 4 - Yoe / 100 + Doy;
	return static_cast<int32_t>(Era * 146097 + Doe - 719468 + 719162);   // days since 1970-01-01, then shifted to days since 0001-01-01
}

/** "2026-12-01" to a day number; false (and Out untouched) on anything else, so a typo in the config never takes the board down. */
inline bool GTParseDay(const std::string& Text, int32_t& Out)
{
	int Y = 0, M = 0, D = 0;
	char C1 = 0, C2 = 0;
	std::istringstream In(Text);
	if (!(In >> Y >> C1 >> M >> C2 >> D) || C1 != '-' || C2 != '-') { return false; }
	if (Y < 1970 || Y > 2200 || M < 1 || M > 12 || D < 1 || D > 31) { return false; }
	Out = GTDayNumber(Y, M, D);
	return true;
}

class FGTLeaderboard
{
public:
	/** True when row A ranks above row B: more points, then the shorter flight, then the earlier entry (stable). */
	static bool Better(const FGTLeaderRow& A, const FGTLeaderRow& B)
	{
		if (A.Points != B.Points) { return A.Points > B.Points; }
		return A.FlightSeconds < B.FlightSeconds;
	}

	/** Letters only, upper case, exactly three; anything else is replaced with 'A' so a row can never break the file format. */
	static std::string CleanInitials(const std::string& In)
	{
		std::string Out;
		for (char C : In)
		{
			if (C >= 'a' && C <= 'z') { C = static_cast<char>(C - 'a' + 'A'); }
			if (C >= 'A' && C <= 'Z') { Out.push_back(C); }
			if (Out.size() == 3) { break; }
		}
		while (Out.size() < 3) { Out.push_back('A'); }
		return Out;
	}

	/** The word a row or a board without a difficulty counts as (every row saved before the column existed, and the arcade until Easy / Normal / Hard is built). */
	static const char* DefaultDifficulty() { return "normal"; }

	/** A difficulty as a board key: lower case, letters, digits, '_' and '-' only, at most 16 characters; empty (or nothing usable) is "normal". So "Hard", "HARD" and "hard"
	 *  are one board, and a row can never break the file format. */
	static std::string CleanDifficulty(const std::string& In)
	{
		std::string Out;
		for (char C : In)
		{
			if (C >= 'A' && C <= 'Z') { C = static_cast<char>(C - 'A' + 'a'); }
			if ((C >= 'a' && C <= 'z') || (C >= '0' && C <= '9') || C == '_' || C == '-') { Out.push_back(C); }
			if (Out.size() == 16) { break; }
		}
		return Out.empty() ? std::string(DefaultDifficulty()) : Out;
	}

	void Add(FGTLeaderRow Row)
	{
		Row.Initials = CleanInitials(Row.Initials);
		Row.Difficulty = CleanDifficulty(Row.Difficulty);
		Rows.push_back(std::move(Row));
	}

	const std::vector<FGTLeaderRow>& GetRows() const { return Rows; }
	size_t Size() const { return Rows.size(); }

	/** The rank (1 = best) a result would take among today's rows for that aircraft; the rank it has once added is the same number. */
	int RankIfAdded(const std::string& Aircraft, int32_t Day, int32_t Points, double FlightSeconds) const
	{
		FGTLeaderRow Probe;
		Probe.Points = Points;
		Probe.FlightSeconds = FlightSeconds;
		int Rank = 1;
		for (const FGTLeaderRow& R : Rows)
		{
			if (R.Aircraft == Aircraft && R.Day == Day && Better(R, Probe)) { ++Rank; }
		}
		return Rank;
	}

	/** The best row for one aircraft on one day, or nullptr. */
	const FGTLeaderRow* BestFor(const std::string& Aircraft, int32_t Day) const
	{
		const FGTLeaderRow* Best = nullptr;
		for (const FGTLeaderRow& R : Rows)
		{
			if (R.Aircraft != Aircraft || R.Day != Day) { continue; }
			if (!Best || Better(R, *Best)) { Best = &R; }
		}
		return Best;
	}

	/** Today's top rows across every aircraft, best first (points, then the shorter flight), at most Count. The Wall's "top 10". */
	std::vector<FGTLeaderRow> TopToday(int32_t Day, size_t Count) const
	{
		std::vector<FGTLeaderRow> Out;
		for (const FGTLeaderRow& R : Rows) { if (R.Day == Day) { Out.push_back(R); } }
		std::stable_sort(Out.begin(), Out.end(), Better);
		if (Out.size() > Count) { Out.resize(Count); }
		return Out;
	}

	/** Today's top rows for one aircraft, best first, at most Count. */
	std::vector<FGTLeaderRow> TopFor(const std::string& Aircraft, int32_t Day, size_t Count) const
	{
		std::vector<FGTLeaderRow> Out;
		for (const FGTLeaderRow& R : Rows) { if (R.Aircraft == Aircraft && R.Day == Day) { Out.push_back(R); } }
		std::stable_sort(Out.begin(), Out.end(), Better);
		if (Out.size() > Count) { Out.resize(Count); }
		return Out;
	}

	/** True when a row belongs on one mission's board: its mission id matches, or (an older row with no mission id) its aircraft matches the mission's
	 *  LegacyAircraft. Pass an empty LegacyAircraft for a mission that must not claim older rows. */
	static bool OnMissionBoard(const FGTLeaderRow& R, const std::string& Mission, const std::string& LegacyAircraft)
	{
		if (!R.Mission.empty()) { return R.Mission == Mission; }
		return !LegacyAircraft.empty() && R.Aircraft == LegacyAircraft;
	}

	/** One mission's top rows between two day numbers (inclusive), best first, at most Count. All time = (INT32_MIN, INT32_MAX); an event = its range. */
	std::vector<FGTLeaderRow> TopForMission(const std::string& Mission, const std::string& LegacyAircraft, int32_t FirstDay, int32_t LastDay, size_t Count) const
	{
		std::vector<FGTLeaderRow> Out;
		for (const FGTLeaderRow& R : Rows)
		{
			if (R.Day >= FirstDay && R.Day <= LastDay && OnMissionBoard(R, Mission, LegacyAircraft)) { Out.push_back(R); }
		}
		std::stable_sort(Out.begin(), Out.end(), Better);
		if (Out.size() > Count) { Out.resize(Count); }
		return Out;
	}

	/** ARCADE: one BOARD is one mission at one difficulty. True when the row is on it: on the mission's board (OnMissionBoard) and saved at that difficulty. */
	static bool OnBoard(const FGTLeaderRow& R, const std::string& Mission, const std::string& LegacyAircraft, const std::string& Difficulty)
	{
		return OnMissionBoard(R, Mission, LegacyAircraft) && CleanDifficulty(R.Difficulty) == CleanDifficulty(Difficulty);
	}

	/** One board's top rows (one mission at one difficulty) between two day numbers (inclusive), best first, at most Count. All time = (INT32_MIN, INT32_MAX). */
	std::vector<FGTLeaderRow> TopForBoard(const std::string& Mission, const std::string& LegacyAircraft, const std::string& Difficulty, int32_t FirstDay, int32_t LastDay, size_t Count) const
	{
		std::vector<FGTLeaderRow> Out;
		for (const FGTLeaderRow& R : Rows)
		{
			if (R.Day >= FirstDay && R.Day <= LastDay && OnBoard(R, Mission, LegacyAircraft, Difficulty)) { Out.push_back(R); }
		}
		std::stable_sort(Out.begin(), Out.end(), Better);
		if (Out.size() > Count) { Out.resize(Count); }
		return Out;
	}

	/** The rank (1 = best) a result would take on one board (one mission at one difficulty, between two day numbers); the rank it has once added is the same number,
	 *  and it is the row's place in TopForBoard (a tie goes to the earlier entry, as there). */
	int RankOnBoard(const std::string& Mission, const std::string& LegacyAircraft, const std::string& Difficulty, int32_t FirstDay, int32_t LastDay, int32_t Points, double FlightSeconds) const
	{
		FGTLeaderRow Probe;
		Probe.Points = Points;
		Probe.FlightSeconds = FlightSeconds;
		int Rank = 1;
		for (const FGTLeaderRow& R : Rows)
		{
			if (R.Day >= FirstDay && R.Day <= LastDay && OnBoard(R, Mission, LegacyAircraft, Difficulty) && !Better(Probe, R)) { ++Rank; }
		}
		return Rank;
	}

	/** The file's nine columns (the difficulty is the last, since 2026-12-07). bWithMission false writes the oldest seven (flights.tsv appends its own outcome column after
	 *  them and the booth's follow-up uploader reads by position). */
	std::string Serialize(bool bWithMission = true) const
	{
		std::ostringstream S;
		S << (bWithMission ? "# groundtruth leaderboard 3: aircraft, initials, points, flight_seconds, seen_seconds, code, day, mission, difficulty\n"
		                   : "# groundtruth leaderboard 1: aircraft, initials, points, flight_seconds, seen_seconds, code, day\n");
		for (const FGTLeaderRow& R : Rows)
		{
			S << R.Aircraft << '\t' << R.Initials << '\t' << R.Points << '\t' << R.FlightSeconds << '\t' << R.SeenSeconds << '\t' << R.Code << '\t' << R.Day;
			if (bWithMission) { S << '\t' << R.Mission << '\t' << CleanDifficulty(R.Difficulty); }
			S << '\n';
		}
		return S.str();
	}

	/** Replaces the rows. Malformed lines are skipped, never fatal. Returns the number of rows read. */
	size_t Parse(const std::string& Text)
	{
		Rows.clear();
		std::istringstream In(Text);
		std::string Line;
		while (std::getline(In, Line))
		{
			if (Line.empty() || Line[0] == '#') { continue; }
			std::vector<std::string> F;
			size_t Start = 0;
			while (true)
			{
				const size_t Tab = Line.find('\t', Start);
				F.push_back(Line.substr(Start, Tab == std::string::npos ? std::string::npos : Tab - Start));
				if (Tab == std::string::npos) { break; }
				Start = Tab + 1;
			}
			if (F.size() < 7 || F.size() > 9 || F[0].empty()) { continue; }   // 7 = saved before the mission column existed, 8 = before the difficulty column
			FGTLeaderRow R;
			R.Aircraft = F[0];
			R.Initials = CleanInitials(F[1]);
			R.Points = static_cast<int32_t>(std::strtol(F[2].c_str(), nullptr, 10));
			R.FlightSeconds = std::strtod(F[3].c_str(), nullptr);
			R.SeenSeconds = std::strtod(F[4].c_str(), nullptr);
			R.Code = F[5];
			R.Day = static_cast<int32_t>(std::strtol(F[6].c_str(), nullptr, 10));
			if (F.size() >= 8) { R.Mission = F[7]; }
			R.Difficulty = CleanDifficulty(F.size() >= 9 ? F[8] : std::string());   // no column: "normal"
			Rows.push_back(std::move(R));
		}
		return Rows.size();
	}

private:
	std::vector<FGTLeaderRow> Rows;
};
