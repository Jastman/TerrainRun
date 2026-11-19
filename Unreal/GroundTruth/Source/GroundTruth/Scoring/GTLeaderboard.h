// Per-aircraft leaderboard (plain C++, no Unreal). One rank per aircraft; "today" is a caller-supplied day number (days since any epoch).
// Storage is a small tab-separated text file, one row per finished flight, so a crash never loses earlier rows and nothing needs a JSON parser.
// Only completed runs are ranked; a crash or time-out is a partial result and never enters the board.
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
};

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

	void Add(FGTLeaderRow Row)
	{
		Row.Initials = CleanInitials(Row.Initials);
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

	/** Today's top rows for one aircraft, best first, at most Count. */
	std::vector<FGTLeaderRow> TopFor(const std::string& Aircraft, int32_t Day, size_t Count) const
	{
		std::vector<FGTLeaderRow> Out;
		for (const FGTLeaderRow& R : Rows) { if (R.Aircraft == Aircraft && R.Day == Day) { Out.push_back(R); } }
		std::stable_sort(Out.begin(), Out.end(), Better);
		if (Out.size() > Count) { Out.resize(Count); }
		return Out;
	}

	std::string Serialize() const
	{
		std::ostringstream S;
		S << "# groundtruth leaderboard 1: aircraft, initials, points, flight_seconds, seen_seconds, code, day\n";
		for (const FGTLeaderRow& R : Rows)
		{
			S << R.Aircraft << '\t' << R.Initials << '\t' << R.Points << '\t' << R.FlightSeconds << '\t' << R.SeenSeconds << '\t' << R.Code << '\t' << R.Day << '\n';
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
			if (F.size() != 7 || F[0].empty()) { continue; }
			FGTLeaderRow R;
			R.Aircraft = F[0];
			R.Initials = CleanInitials(F[1]);
			R.Points = static_cast<int32_t>(std::strtol(F[2].c_str(), nullptr, 10));
			R.FlightSeconds = std::strtod(F[3].c_str(), nullptr);
			R.SeenSeconds = std::strtod(F[4].c_str(), nullptr);
			R.Code = F[5];
			R.Day = static_cast<int32_t>(std::strtol(F[6].c_str(), nullptr, 10));
			Rows.push_back(std::move(R));
		}
		return Rows.size();
	}

private:
	std::vector<FGTLeaderRow> Rows;
};
