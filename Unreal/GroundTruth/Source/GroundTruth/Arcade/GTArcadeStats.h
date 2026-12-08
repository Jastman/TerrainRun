#pragma once

// TERRAIN RUN ARCADE: fun usage statistics kept on the cabinet PC (Jake, 2026-12-08). Plain C++, header-only, tested in GroundTruthTests/Test_ArcadeStats.cpp.
// The game side (Arcade/GTArcadeStatsRuntime.cpp) feeds it the flight's seconds, kilometres, tiles, location, aircraft and results; the Wall shows the FUN FACTS built here; the
// owner publishes them with windows\Export-ArcadeStats.ps1.
//
// NO PERSONAL DATA: counters and per-key counts only (place, aircraft, hour of day, mode). No initials, names, scores or session ids are ever written.
//
// FILES under <Saved>\GroundTruth\Arcade: stats_arcade.json (the cumulative store, one object, rewritten atomically: temp file then rename) and stats_arcade_daily.tsv (append-only,
// one row per flush that had something new: date, flight seconds, km, tiles, sessions; rows of one date add up, so any quarter's totals can be computed from it).
// A missing or corrupt stats file reads as empty (the game keeps the corrupt file as stats_arcade.json.bad and starts again).

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

namespace GTArcade
{
	// ---- Constants: the Wall's FUN FACTS card, in one place -------------------------------------------------------------------------
	inline constexpr const char* kStatsFile = "stats_arcade.json";
	inline constexpr const char* kStatsDailyFile = "stats_arcade_daily.tsv";
	inline constexpr double kFunFactIntervalSeconds = 180.0;   // a card every three minutes on the Wall...
	inline constexpr double kFunFactShowSeconds = 10.0;        // ...for ten seconds
	inline constexpr double kFunFactFirstDelaySeconds = 45.0;  // the first one, counted from the Wall coming up
	inline constexpr double kStatsFlushSeconds = 60.0;         // a dirty store is written at least this often
	inline constexpr double kEarthCircumferenceKm = 40075.0;
	inline constexpr size_t kStatsKeyCap = 64;                 // per-key tables never grow past this many distinct keys (new keys are dropped, old ones keep counting)

	using FCountMap = std::map<std::string, uint64_t>;

	struct FStats
	{
		double FlightSeconds = 0.0;
		double Km = 0.0;
		double TopMach = 0.0;
		uint64_t Tiles = 0;      // tiles that newly entered the rendered set (see the game side for exactly what is counted)
		uint64_t Sessions = 0;   // Wall Start presses by a visitor (not the attract demo)
		uint64_t Flights = 0;
		uint64_t Gates = 0;
		uint64_t Crashes = 0;
		uint64_t AceRuns = 0;
		uint64_t Unlocks = 0;    // ANTIPODE unlocks
		FCountMap Location, Aircraft, Hour, Mode;

		bool IsEmpty() const { return FlightSeconds <= 0.0 && Km <= 0.0 && Tiles == 0 && Sessions == 0 && Flights == 0; }
	};

	/** The one daily row's numbers (the change since the last flush). */
	struct FDaily
	{
		double FlightSeconds = 0.0;
		double Km = 0.0;
		uint64_t Tiles = 0;
		uint64_t Sessions = 0;
		bool IsZero() const { return FlightSeconds <= 0.0 && Km <= 0.0 && Tiles == 0 && Sessions == 0; }
	};

	// ---- JSON (the one shape this file has: numbers and one level of {"key": number} tables) ----------------------------------------
	namespace StatsDetail
	{
		inline std::string Escape(const std::string& S)
		{
			std::string O;
			for (unsigned char C : S)
			{
				if (C == '"' || C == '\\') { O += '\\'; O += static_cast<char>(C); }
				else if (C < 0x20) { O += ' '; }
				else { O += static_cast<char>(C); }
			}
			return O;
		}

		inline std::string Num(double V)
		{
			if (!std::isfinite(V) || V < 0.0) { V = 0.0; }
			char B[64];
			std::snprintf(B, sizeof(B), "%.3f", V);
			return B;
		}

		struct FCursor
		{
			const std::string& T;
			size_t I = 0;
			explicit FCursor(const std::string& Text) : T(Text) {}
			void Ws() { while (I < T.size() && (T[I] == ' ' || T[I] == '\t' || T[I] == '\r' || T[I] == '\n')) { ++I; } }
			bool Eat(char C) { Ws(); if (I < T.size() && T[I] == C) { ++I; return true; } return false; }
			bool Str(std::string& Out)
			{
				Ws();
				if (I >= T.size() || T[I] != '"') { return false; }
				++I;
				Out.clear();
				while (I < T.size() && T[I] != '"')
				{
					if (T[I] == '\\' && I + 1 < T.size()) { ++I; }
					Out += T[I++];
				}
				if (I >= T.size()) { return false; }
				++I;
				return true;
			}
			bool Number(double& Out)
			{
				Ws();
				const char* Begin = T.c_str() + I;
				char* End = nullptr;
				const double V = std::strtod(Begin, &End);
				if (End == Begin) { return false; }
				I += static_cast<size_t>(End - Begin);
				Out = std::isfinite(V) && V >= 0.0 ? V : 0.0;
				return true;
			}
		};
	}

	inline std::string StatsToJson(const FStats& S)
	{
		using namespace StatsDetail;
		std::ostringstream O;
		O << "{\n  \"version\": 1,\n";
		O << "  \"flightSeconds\": " << Num(S.FlightSeconds) << ",\n  \"km\": " << Num(S.Km) << ",\n  \"topMach\": " << Num(S.TopMach) << ",\n";
		O << "  \"tiles\": " << S.Tiles << ",\n  \"sessions\": " << S.Sessions << ",\n  \"flights\": " << S.Flights << ",\n  \"gates\": " << S.Gates << ",\n";
		O << "  \"crashes\": " << S.Crashes << ",\n  \"aceRuns\": " << S.AceRuns << ",\n  \"unlocks\": " << S.Unlocks;
		const std::pair<const char*, const FCountMap*> Tables[4] = {{"location", &S.Location}, {"aircraft", &S.Aircraft}, {"hour", &S.Hour}, {"mode", &S.Mode}};
		for (const auto& T : Tables)
		{
			O << ",\n  \"" << T.first << "\": {";
			bool bFirst = true;
			for (const auto& KV : *T.second)
			{
				O << (bFirst ? "" : ", ") << "\"" << Escape(KV.first) << "\": " << KV.second;
				bFirst = false;
			}
			O << "}";
		}
		O << "\n}\n";
		return O.str();
	}

	/** Reads what StatsToJson wrote (unknown keys are skipped). False on anything malformed, with Out left empty. */
	inline bool StatsFromJson(const std::string& Text, FStats& Out)
	{
		using namespace StatsDetail;
		Out = FStats();
		FStats R;
		FCursor C(Text);
		if (!C.Eat('{')) { return false; }
		if (C.Eat('}')) { Out = R; return true; }
		for (;;)
		{
			std::string Key;
			if (!C.Str(Key) || !C.Eat(':')) { return false; }
			C.Ws();
			if (C.I < Text.size() && Text[C.I] == '{')
			{
				C.Eat('{');
				FCountMap Table;
				if (!C.Eat('}'))
				{
					for (;;)
					{
						std::string K;
						double V = 0.0;
						if (!C.Str(K) || !C.Eat(':') || !C.Number(V)) { return false; }
						if (Table.size() < kStatsKeyCap || Table.count(K)) { Table[K] = static_cast<uint64_t>(V); }
						if (C.Eat(',')) { continue; }
						if (C.Eat('}')) { break; }
						return false;
					}
				}
				if (Key == "location") { R.Location = Table; }
				else if (Key == "aircraft") { R.Aircraft = Table; }
				else if (Key == "hour") { R.Hour = Table; }
				else if (Key == "mode") { R.Mode = Table; }
			}
			else
			{
				double V = 0.0;
				if (!C.Number(V)) { return false; }
				if (Key == "flightSeconds") { R.FlightSeconds = V; }
				else if (Key == "km") { R.Km = V; }
				else if (Key == "topMach") { R.TopMach = V; }
				else if (Key == "tiles") { R.Tiles = static_cast<uint64_t>(V); }
				else if (Key == "sessions") { R.Sessions = static_cast<uint64_t>(V); }
				else if (Key == "flights") { R.Flights = static_cast<uint64_t>(V); }
				else if (Key == "gates") { R.Gates = static_cast<uint64_t>(V); }
				else if (Key == "crashes") { R.Crashes = static_cast<uint64_t>(V); }
				else if (Key == "aceRuns") { R.AceRuns = static_cast<uint64_t>(V); }
				else if (Key == "unlocks") { R.Unlocks = static_cast<uint64_t>(V); }
			}
			if (C.Eat(',')) { continue; }
			if (C.Eat('}')) { break; }
			return false;
		}
		Out = R;
		return true;
	}

	// ---- Files: atomic write, tolerant read -----------------------------------------------------------------------------------------
	/** Writes Text to Path through Path + ".tmp" and a rename, so a reader (or a power cut) never sees half a file. */
	inline bool WriteFileAtomic(const std::string& Path, const std::string& Text)
	{
		namespace fs = std::filesystem;
		std::error_code Ec;
		const fs::path P(Path);
		if (P.has_parent_path()) { fs::create_directories(P.parent_path(), Ec); }
		const std::string Tmp = Path + ".tmp";
		{
			std::ofstream F(Tmp, std::ios::binary | std::ios::trunc);
			if (!F) { return false; }
			F.write(Text.data(), static_cast<std::streamsize>(Text.size()));
			F.flush();
			if (!F) { return false; }
		}
		fs::rename(Tmp, P, Ec);
		if (Ec) { fs::remove(Tmp, Ec); return false; }
		return true;
	}

	inline bool ReadFileText(const std::string& Path, std::string& Out)
	{
		std::ifstream F(Path, std::ios::binary);
		if (!F) { return false; }
		std::ostringstream B;
		B << F.rdbuf();
		Out = B.str();
		return true;
	}

	enum class ELoad : uint8_t { Missing, Ok, Corrupt };

	inline ELoad LoadStats(const std::string& Path, FStats& Out)
	{
		Out = FStats();
		std::string Text;
		if (!ReadFileText(Path, Text)) { return ELoad::Missing; }
		return StatsFromJson(Text, Out) ? ELoad::Ok : ELoad::Corrupt;
	}

	// ---- Daily history ---------------------------------------------------------------------------------------------------------------
	inline std::string DailyHeader() { return "date\tflight_seconds\tkm\ttiles\tsessions\n"; }

	inline std::string DailyRow(const std::string& Date, const FDaily& D)
	{
		char B[160];
		std::snprintf(B, sizeof(B), "%s\t%.1f\t%.3f\t%llu\t%llu\n", Date.c_str(), D.FlightSeconds, D.Km, static_cast<unsigned long long>(D.Tiles), static_cast<unsigned long long>(D.Sessions));
		return B;
	}

	/** Appends one row (the header first when the file is new). */
	inline bool AppendDaily(const std::string& Path, const std::string& Date, const FDaily& D)
	{
		namespace fs = std::filesystem;
		std::error_code Ec;
		const fs::path P(Path);
		if (P.has_parent_path()) { fs::create_directories(P.parent_path(), Ec); }
		const bool bNew = !fs::exists(P, Ec) || fs::file_size(P, Ec) == 0;
		std::ofstream F(Path, std::ios::binary | std::ios::app);
		if (!F) { return false; }
		if (bNew) { F << DailyHeader(); }
		F << DailyRow(Date, D);
		return static_cast<bool>(F);
	}

	/** Sums the rows (several per date are normal) by date; rows before Since (yyyy-mm-dd, compared as text; empty = all) are left out. Bad lines are skipped. */
	inline std::map<std::string, FDaily> ParseDaily(const std::string& Text, const std::string& Since = std::string())
	{
		std::map<std::string, FDaily> Out;
		std::istringstream In(Text);
		std::string Line;
		while (std::getline(In, Line))
		{
			if (!Line.empty() && Line.back() == '\r') { Line.pop_back(); }
			std::vector<std::string> F;
			std::string Cell;
			std::istringstream L(Line);
			while (std::getline(L, Cell, '\t')) { F.push_back(Cell); }
			if (F.size() < 5 || F[0].size() != 10 || F[0][4] != '-' || F[0][7] != '-') { continue; }
			if (!Since.empty() && F[0] < Since) { continue; }
			char* E = nullptr;
			FDaily D;
			D.FlightSeconds = std::strtod(F[1].c_str(), &E);
			D.Km = std::strtod(F[2].c_str(), &E);
			D.Tiles = static_cast<uint64_t>(std::strtod(F[3].c_str(), &E));
			D.Sessions = static_cast<uint64_t>(std::strtod(F[4].c_str(), &E));
			FDaily& T = Out[F[0]];
			T.FlightSeconds += D.FlightSeconds; T.Km += D.Km; T.Tiles += D.Tiles; T.Sessions += D.Sessions;
		}
		return Out;
	}

	// ---- The store -------------------------------------------------------------------------------------------------------------------
	class FGTArcadeStats
	{
	public:
		FStats S;

		void AddFlightTime(double Seconds, double Km) { if (Seconds > 0.0) { S.FlightSeconds += Seconds; } if (Km > 0.0) { S.Km += Km; } Touch(); }
		void AddTiles(uint64_t N) { if (N) { S.Tiles += N; Touch(); } }
		void AddSession() { ++S.Sessions; Touch(); }
		void FlightStarted(const std::string& Location, const std::string& Aircraft, const std::string& Mode, int Hour)
		{
			++S.Flights;
			Bump(S.Location, Location);
			Bump(S.Aircraft, Aircraft);
			Bump(S.Mode, Mode);
			Bump(S.Hour, std::to_string(Hour < 0 ? 0 : (Hour > 23 ? 23 : Hour)));
			Touch();
		}
		void FlightResult(int GatesPassed, bool bCrashed, bool bAce, bool bUnlockedJet)
		{
			if (GatesPassed > 0) { S.Gates += static_cast<uint64_t>(GatesPassed); }
			if (bCrashed) { ++S.Crashes; }
			if (bAce) { ++S.AceRuns; }
			if (bUnlockedJet) { ++S.Unlocks; }
			Touch();
		}
		void NoteMach(double Mach) { if (std::isfinite(Mach) && Mach > S.TopMach) { S.TopMach = Mach; Touch(); } }

		bool IsDirty() const { return bDirty; }
		void MarkClean() { bDirty = false; }
		void Replace(const FStats& Loaded) { S = Loaded; bDirty = false; Baseline = Current(); }

		/** The change since the last call (for the daily history); the next call starts from here. */
		FDaily TakeDailyDelta()
		{
			const FDaily Now = Current();
			FDaily D;
			D.FlightSeconds = std::max(0.0, Now.FlightSeconds - Baseline.FlightSeconds);
			D.Km = std::max(0.0, Now.Km - Baseline.Km);
			D.Tiles = Now.Tiles >= Baseline.Tiles ? Now.Tiles - Baseline.Tiles : 0;
			D.Sessions = Now.Sessions >= Baseline.Sessions ? Now.Sessions - Baseline.Sessions : 0;
			Baseline = Now;
			return D;
		}

	private:
		bool bDirty = false;
		FDaily Baseline;
		void Touch() { bDirty = true; }
		FDaily Current() const { FDaily D; D.FlightSeconds = S.FlightSeconds; D.Km = S.Km; D.Tiles = S.Tiles; D.Sessions = S.Sessions; return D; }
		static void Bump(FCountMap& M, const std::string& Key)
		{
			if (Key.empty()) { return; }
			auto It = M.find(Key);
			if (It != M.end()) { ++It->second; }
			else if (M.size() < kStatsKeyCap) { M[Key] = 1; }
		}
	};

	// ---- Fun facts for the Wall -------------------------------------------------------------------------------------------------------
	struct FFunFact
	{
		std::string Big;     // the large line: a number ("1,284") or a short name ("WAIMEA CANYON")
		std::string Label;   // the short line under it: "KM FLOWN"
	};

	inline std::string Thousands(uint64_t V)
	{
		std::string D = std::to_string(V);
		for (int I = static_cast<int>(D.size()) - 3; I > 0; I -= 3) { D.insert(static_cast<size_t>(I), ","); }
		return D;
	}

	inline std::string Upper(std::string S) { for (char& C : S) { if (C >= 'a' && C <= 'z') { C = static_cast<char>(C - 32); } } return S; }

	/** The key with the highest count (the first in alphabetical order on a tie); empty when the table is empty. */
	inline std::string TopKey(const FCountMap& M, uint64_t* CountOut = nullptr)
	{
		std::string Best;
		uint64_t BestN = 0;
		for (const auto& KV : M) { if (KV.second > BestN) { Best = KV.first; BestN = KV.second; } }
		if (CountOut) { *CountOut = BestN; }
		return Best;
	}

	inline std::string HourText(int H)
	{
		const int Twelve = H % 12 == 0 ? 12 : H % 12;
		return std::to_string(Twelve) + (H < 12 ? " AM" : " PM");
	}

	/** Up to ten facts, in the order the Wall rotates them; a fact with no data behind it is left out (so an empty store gives none). Fixed form: Big over Label. */
	inline std::vector<FFunFact> BuildFunFacts(const FStats& S)
	{
		std::vector<FFunFact> F;
		char B[64];
		if (S.FlightSeconds >= 60.0)
		{
			const double Hours = S.FlightSeconds / 3600.0;
			if (Hours >= 10.0) { F.push_back({Thousands(static_cast<uint64_t>(Hours + 0.5)), "HOURS FLOWN"}); }
			else if (Hours >= 1.0) { std::snprintf(B, sizeof(B), "%.1f", Hours); F.push_back({B, "HOURS FLOWN"}); }
			else { F.push_back({Thousands(static_cast<uint64_t>(S.FlightSeconds / 60.0)), "MINUTES FLOWN"}); }
		}
		if (S.Km >= 1.0) { F.push_back({Thousands(static_cast<uint64_t>(S.Km + 0.5)), "KM FLOWN"}); }
		if (S.Tiles > 0) { F.push_back({Thousands(S.Tiles), "3D TILES SHOWN"}); }
		if (S.Sessions > 0) { F.push_back({Thousands(S.Sessions), S.Sessions == 1 ? "SESSION PLAYED" : "SESSIONS PLAYED"}); }
		if (S.Gates > 0) { F.push_back({Thousands(S.Gates), "GATES PASSED"}); }
		if (S.Crashes > 0) { F.push_back({Thousands(S.Crashes), S.Crashes == 1 ? "CRASH" : "CRASHES"}); }
		if (S.AceRuns > 0) { F.push_back({Thousands(S.AceRuns), S.AceRuns == 1 ? "ACE RUN" : "ACE RUNS"}); }
		if (S.Unlocks > 0) { F.push_back({Thousands(S.Unlocks), "ANTIPODE UNLOCKS"}); }
		if (S.TopMach >= 0.5) { std::snprintf(B, sizeof(B), "MACH %.1f", S.TopMach); F.push_back({B, "FASTEST FLOWN"}); }
		const std::string Place = TopKey(S.Location);
		if (!Place.empty()) { F.push_back({Upper(Place), "MOST POPULAR PLACE"}); }
		const std::string Plane = TopKey(S.Aircraft);
		if (!Plane.empty()) { F.push_back({Upper(Plane), "MOST POPULAR AIRCRAFT"}); }
		const std::string Hour = TopKey(S.Hour);
		if (!Hour.empty()) { F.push_back({HourText(std::atoi(Hour.c_str())), "BUSIEST HOUR"}); }
		// Ten at most; with this many to choose from keep the most fun ones, dropping crashes first, then the aircraft.
		for (const char* Drop : {"CRASHES", "CRASH", "MOST POPULAR AIRCRAFT"})
		{
			if (F.size() <= 10) { break; }
			F.erase(std::remove_if(F.begin(), F.end(), [Drop](const FFunFact& X) { return X.Label == Drop; }), F.end());
		}
		return F;
	}

	/** When the card shows. Call every frame with the real-time clock while the Wall is up (bOnWall); it returns the index of the fact to show, or -1 for no card. Leaving the Wall
	 *  resets it, so a card never appears in the first seconds of a Wall return. The next card comes kFunFactIntervalSeconds after the last one ended. */
	class FFunFactClock
	{
	public:
		int Update(double NowSeconds, bool bOnWall, int FactCount, double FirstDelay = kFunFactFirstDelaySeconds, double Interval = kFunFactIntervalSeconds, double Show = kFunFactShowSeconds)
		{
			if (!bOnWall || FactCount <= 0) { bArmed = false; bShowing = false; return -1; }
			if (!bArmed) { bArmed = true; bShowing = false; NextStart = NowSeconds + FirstDelay; }
			if (bShowing && NowSeconds >= ShowUntil) { bShowing = false; NextStart = NowSeconds + Interval; }
			if (!bShowing && NowSeconds >= NextStart)
			{
				bShowing = true;
				ShowUntil = NowSeconds + Show;
				Index = (Index + 1) % FactCount;
			}
			if (!bShowing) { return -1; }
			return Index % FactCount;
		}

	private:
		bool bArmed = false, bShowing = false;
		double NextStart = 0.0, ShowUntil = 0.0;
		int Index = -1;
	};

	/** "flown the equivalent of N times around the Earth" and the like, for the export. */
	inline double EarthLaps(double Km) { return Km / kEarthCircumferenceKm; }

	// ---- Upload to the insights site (INSIGHTS_STATS_HANDOFF.md): the payload and the timing rules, plain C++ ---------------------------
	inline constexpr const char* kStatsDefaultUrl = "https://terrainrun-insights.netlify.app/api/stats";
	inline constexpr double kStatsUploadIntervalSeconds = 1800.0;   // at most every 30 minutes (and once on a clean quit)
	inline constexpr size_t kStatsUploadDailyRows = 400;            // the newest dates only, so the body stays small

	/** The JSON body: {product, machineId, version, sentAtUtc, totals, perKey, daily}. Counts only: no initials, names, scores or hostnames. */
	inline std::string BuildUploadPayload(const std::string& Product, const std::string& MachineId, const std::string& Version, const std::string& SentAtUtc,
		const FStats& S, const std::map<std::string, FDaily>& Daily)
	{
		using namespace StatsDetail;
		std::ostringstream O;
		O << "{\"product\":\"" << Escape(Product) << "\",\"machineId\":\"" << Escape(MachineId) << "\",\"version\":\"" << Escape(Version) << "\",\"sentAtUtc\":\"" << Escape(SentAtUtc) << "\",";
		O << "\"totals\":{\"flightSeconds\":" << Num(S.FlightSeconds) << ",\"km\":" << Num(S.Km) << ",\"topMach\":" << Num(S.TopMach) << ",\"tiles\":" << S.Tiles << ",\"sessions\":" << S.Sessions
		  << ",\"flights\":" << S.Flights << ",\"gates\":" << S.Gates << ",\"crashes\":" << S.Crashes << ",\"aceRuns\":" << S.AceRuns << ",\"unlocks\":" << S.Unlocks << "},";
		O << "\"perKey\":{";
		const std::pair<const char*, const FCountMap*> Tables[4] = {{"location", &S.Location}, {"aircraft", &S.Aircraft}, {"hour", &S.Hour}, {"mode", &S.Mode}};
		bool bFirstTable = true;
		for (const auto& T : Tables)
		{
			O << (bFirstTable ? "" : ",") << "\"" << T.first << "\":{";
			bFirstTable = false;
			bool bFirst = true;
			for (const auto& KV : *T.second) { O << (bFirst ? "" : ",") << "\"" << Escape(KV.first) << "\":" << KV.second; bFirst = false; }
			O << "}";
		}
		O << "},\"daily\":[";
		size_t Skip = Daily.size() > kStatsUploadDailyRows ? Daily.size() - kStatsUploadDailyRows : 0;
		bool bFirstRow = true;
		for (const auto& KV : Daily)
		{
			if (Skip > 0) { --Skip; continue; }
			O << (bFirstRow ? "" : ",") << "{\"date\":\"" << Escape(KV.first) << "\",\"flightSeconds\":" << Num(KV.second.FlightSeconds) << ",\"km\":" << Num(KV.second.Km)
			  << ",\"tiles\":" << KV.second.Tiles << ",\"sessions\":" << KV.second.Sessions << "}";
			bFirstRow = false;
		}
		O << "]}";
		return O.str();
	}

	/** A key file's text: the first line, trimmed. Empty when there is nothing usable (then the upload is skipped silently). */
	inline std::string TrimKey(const std::string& Text)
	{
		size_t B = 0;
		while (B < Text.size() && (Text[B] == ' ' || Text[B] == '\t' || Text[B] == '\r' || Text[B] == '\n' || static_cast<unsigned char>(Text[B]) == 0xEF || static_cast<unsigned char>(Text[B]) == 0xBB || static_cast<unsigned char>(Text[B]) == 0xBF)) { ++B; }
		size_t E = B;
		while (E < Text.size() && Text[E] != '\r' && Text[E] != '\n') { ++E; }
		while (E > B && (Text[E - 1] == ' ' || Text[E - 1] == '\t')) { --E; }
		return Text.substr(B, E - B);
	}

	/** Whether an upload is due: never before the first interval after start (FirstDelay), then every Interval since the last attempt; Dirty = something changed since the last success. */
	inline bool UploadDue(double Now, double LastAttempt, bool bEverAttempted, bool bDirty, double FirstDelay = 120.0, double Interval = kStatsUploadIntervalSeconds)
	{
		if (!bDirty) { return false; }
		return bEverAttempted ? Now - LastAttempt >= Interval : Now >= FirstDelay;
	}
}
