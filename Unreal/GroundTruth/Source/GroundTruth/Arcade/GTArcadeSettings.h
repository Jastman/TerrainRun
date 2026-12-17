#pragma once

// TERRAIN RUN ARCADE: the staff Settings screen of the cabinet (Jake, 2026-12-08). Plain C++, header-only, no Unreal types, tested in GroundTruthTests/Test_ArcadeSettings.cpp.
//
// HOW IT OPENS. Not from a button a player can reach: the staff hold ADMIN A and BOTH COIN BUTTONS (P1 coin and P2 coin) for 3 s without a break, with ADMIN B up. While ADMIN A is
// held on its own, every player control is ignored (Arcade/GTArcadeInputFold.h StaffModifierDown), so the coins do not start the Wall and nothing leaks into the menu underneath.
// It never collides with the staff exit: that is BOTH admin buttons for 2 s (GTArcade::kStaffChordSeconds), and the combo needs Admin B up, so the two can not be held together.
// It opens only on a menu screen (never during a flight, the loading screen or the attract demo), closes with BUTTON 2 (Back) or after 60 s without a touch.
//
// THE UPDATES SECTION talks to the launcher's updater through two files in the game's Saved folder (the game never runs PowerShell):
//   arcade_update_request.json   game -> updater   {"action":"check"|"install","utc_unix":N}
//   arcade_update_state.json     updater -> game   {currentTag,lastUpdatedUtc,lastCheckedUtc,latestTag,updateAvailable,notesPath,error,phase,installReady,handledRequestUtc,utc_unix}
// The contract is in Docs/GroundTruth/ARCADE_RELEASE.md ("Settings and Update now"); the updater side is Scripts/arcade_updater_win.ps1.

#include <algorithm>
#include <cmath>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

namespace GTArcade
{
	inline constexpr const char* kUpdateRequestFileName = "arcade_update_request.json";   // in the game's Saved folder, written by the game
	inline constexpr const char* kUpdateStateFileName = "arcade_update_state.json";       // in the game's Saved folder, written by the updater
	inline constexpr double kSettingsComboSeconds = 3.0;       // the hold that opens Settings
	inline constexpr double kSettingsIdleCloseSeconds = 60.0;  // Settings closes itself after this long without a touch
	inline constexpr double kSettingsPollSeconds = 1.0;        // the state file is read this often while Settings is open
	inline constexpr double kUpdaterAnswerSeconds = 20.0;      // a request the updater has not even started on after this long: it is not running
	inline constexpr int kNotesVisibleLines = 8;
	inline constexpr int kNotesColumns = 58;

	/** The hold combo: ADMIN A + P1 coin + P2 coin, ADMIN B up, 3 s without a break. Fires once per hold. */
	class FSettingsCombo
	{
	public:
		double HoldSeconds = kSettingsComboSeconds;

		static bool IsComboDown(bool bAdminA, bool bAdminB, bool bP1Coin, bool bP2Coin) { return bAdminA && !bAdminB && bP1Coin && bP2Coin; }

		/** True on the frame the hold reaches HoldSeconds (and not again until every control was let go). */
		bool Update(double DeltaSeconds, bool bAdminA, bool bAdminB, bool bP1Coin, bool bP2Coin)
		{
			if (IsComboDown(bAdminA, bAdminB, bP1Coin, bP2Coin)) { Held += DeltaSeconds > 0.0 ? DeltaSeconds : 0.0; }
			else { Held = 0.0; bLatched = false; }
			if (!bLatched && Held >= HoldSeconds - 1.0e-9) { bLatched = true; return true; }
			return false;
		}
		double Progress() const { return HoldSeconds > 0.0 ? std::min(1.0, Held / HoldSeconds) : 0.0; }
		void Reset() { Held = 0.0; bLatched = false; }

	private:
		double Held = 0.0;
		bool bLatched = false;
	};

	/** The players' shortcut (Jake, 2026-12-15): one side's START and COIN pressed together, the later press within kStartCoinWindowSeconds of the earlier one, opens Settings at once; the same pair again closes it.
	 *  No hold. It fires once per pair: both buttons must be let go before it can fire again, and a button already held when the other goes down long ago never counts. Per side, so P1's Start and P2's Coin do not make one. */
	inline constexpr double kStartCoinWindowSeconds = 0.3;
	class FStartCoinCombo
	{
	public:
		double WindowSeconds = kStartCoinWindowSeconds;

		/** Call every frame with the buttons' current state. True on the frame the pair completes. */
		bool Update(double DeltaSeconds, bool bStart, bool bCoin)
		{
			const double Dt = DeltaSeconds > 0.0 ? DeltaSeconds : 0.0;
			if (!bStart && !bCoin) { StartAge = CoinAge = -1.0; bLatched = false; return false; }
			StartAge = bStart ? (StartAge < 0.0 ? 0.0 : StartAge + Dt) : -1.0;
			CoinAge = bCoin ? (CoinAge < 0.0 ? 0.0 : CoinAge + Dt) : -1.0;
			if (bLatched || !bStart || !bCoin) { return false; }
			// Both are down: the gap between their presses is the difference of how long each has been down.
			if (std::fabs(StartAge - CoinAge) <= WindowSeconds + 1.0e-9) { bLatched = true; return true; }
			bLatched = true;   // one was held long before the other: not a combo, and not one until both are let go
			return false;
		}
		void Reset() { StartAge = CoinAge = -1.0; bLatched = false; }

	private:
		double StartAge = -1.0, CoinAge = -1.0;
		bool bLatched = false;
	};

	// ------------------------------------------------------------------------------------------------ the two files
	namespace SettingsDetail
	{
		inline void AppendUtf8(std::string& Out, unsigned Code)
		{
			if (Code < 0x80) { Out.push_back(static_cast<char>(Code)); }
			else if (Code < 0x800) { Out.push_back(static_cast<char>(0xC0 | (Code >> 6))); Out.push_back(static_cast<char>(0x80 | (Code & 0x3F))); }
			else { Out.push_back(static_cast<char>(0xE0 | (Code >> 12))); Out.push_back(static_cast<char>(0x80 | ((Code >> 6) & 0x3F))); Out.push_back(static_cast<char>(0x80 | (Code & 0x3F))); }
		}

		/** The TOP-LEVEL keys of one JSON object, as text: strings decoded, true/false/numbers as written, null as "". Nested objects and arrays are skipped whole (a version.json is full of
		 *  them). False when the text is not an object. */
		inline bool ParseFlat(const std::string& TextIn, std::vector<std::pair<std::string, std::string>>& Out)
		{
			Out.clear();
			size_t I = 0;
			const std::string& T = TextIn;
			if (T.size() >= 3 && static_cast<unsigned char>(T[0]) == 0xEF && static_cast<unsigned char>(T[1]) == 0xBB && static_cast<unsigned char>(T[2]) == 0xBF) { I = 3; }
			auto Ws = [&]() { while (I < T.size() && std::isspace(static_cast<unsigned char>(T[I]))) { ++I; } };
			auto ReadString = [&](std::string& S) -> bool
			{
				if (I >= T.size() || T[I] != '"') { return false; }
				++I;
				S.clear();
				while (I < T.size())
				{
					const char C = T[I++];
					if (C == '"') { return true; }
					if (C != '\\') { S.push_back(C); continue; }
					if (I >= T.size()) { return false; }
					const char E = T[I++];
					switch (E)
					{
					case 'n': S.push_back('\n'); break;
					case 'r': S.push_back('\r'); break;
					case 't': S.push_back('\t'); break;
					case 'b': S.push_back('\b'); break;
					case 'f': S.push_back('\f'); break;
					case 'u':
					{
						if (I + 4 > T.size()) { return false; }
						unsigned Code = 0;
						for (int K = 0; K < 4; ++K)
						{
							const char H = T[I++];
							Code <<= 4;
							if (H >= '0' && H <= '9') { Code |= static_cast<unsigned>(H - '0'); }
							else if (H >= 'a' && H <= 'f') { Code |= static_cast<unsigned>(H - 'a' + 10); }
							else if (H >= 'A' && H <= 'F') { Code |= static_cast<unsigned>(H - 'A' + 10); }
							else { return false; }
						}
						AppendUtf8(S, Code);
						break;
					}
					default: S.push_back(E); break;   // \" \\ \/
					}
				}
				return false;
			};
			Ws();
			if (I >= T.size() || T[I] != '{') { return false; }
			++I;
			while (true)
			{
				Ws();
				if (I < T.size() && T[I] == ',') { ++I; continue; }
				if (I < T.size() && T[I] == '}') { return true; }
				std::string Key, Value;
				if (!ReadString(Key)) { return false; }
				Ws();
				if (I >= T.size() || T[I] != ':') { return false; }
				++I;
				Ws();
				if (I >= T.size()) { return false; }
				if (T[I] == '"') { if (!ReadString(Value)) { return false; } }
				else if (T[I] == '{' || T[I] == '[')
				{
					int Depth = 0;
					bool bInString = false;
					for (; I < T.size(); ++I)
					{
						const char C = T[I];
						if (bInString) { if (C == '\\') { ++I; } else if (C == '"') { bInString = false; } continue; }
						if (C == '"') { bInString = true; }
						else if (C == '{' || C == '[') { ++Depth; }
						else if (C == '}' || C == ']') { if (--Depth == 0) { ++I; break; } }
					}
					Out.emplace_back(Key, std::string());
					continue;
				}
				else
				{
					const size_t Start = I;
					while (I < T.size() && T[I] != ',' && T[I] != '}' && !std::isspace(static_cast<unsigned char>(T[I]))) { ++I; }
					Value = T.substr(Start, I - Start);
					if (Value == "null") { Value.clear(); }
				}
				Out.emplace_back(Key, Value);
			}
		}

		inline std::string Get(const std::vector<std::pair<std::string, std::string>>& Kv, const char* Key)
		{
			for (const auto& P : Kv) { if (P.first == Key) { return P.second; } }
			return std::string();
		}
		inline bool GetBool(const std::vector<std::pair<std::string, std::string>>& Kv, const char* Key) { return Get(Kv, Key) == "true"; }
		inline long long GetNumber(const std::vector<std::pair<std::string, std::string>>& Kv, const char* Key)
		{
			const std::string V = Get(Kv, Key);
			if (V.empty() || V.size() > 18) { return 0; }
			for (const char C : V) { if (C < '0' || C > '9') { return 0; } }
			return std::atoll(V.c_str());
		}
	}

	/** What the updater says (arcade_update_state.json). An unreadable file is bValid = false, never a crash. Unknown keys are ignored. */
	struct FUpdateState
	{
		bool bValid = false;
		std::string CurrentTag, LastUpdatedUtc, LastCheckedUtc, LatestTag, NotesPath, Error, Phase;
		bool bUpdateAvailable = false;
		bool bInstallReady = false;          // the update is downloaded and verified and the updater waits for the game to leave
		long long HandledRequestUtc = 0;     // the utc_unix of the newest request the updater has answered
		long long UtcUnix = 0;               // when the updater wrote the file

		/** The updater is working on something (checking, downloading, unpacking). */
		bool IsBusy() const { return Phase == "checking" || Phase == "downloading"; }
	};

	inline FUpdateState ParseUpdateState(const std::string& Text)
	{
		FUpdateState S;
		std::vector<std::pair<std::string, std::string>> Kv;
		if (!SettingsDetail::ParseFlat(Text, Kv) || Kv.empty()) { return S; }
		S.bValid = true;
		S.CurrentTag = SettingsDetail::Get(Kv, "currentTag");
		S.LastUpdatedUtc = SettingsDetail::Get(Kv, "lastUpdatedUtc");
		S.LastCheckedUtc = SettingsDetail::Get(Kv, "lastCheckedUtc");
		S.LatestTag = SettingsDetail::Get(Kv, "latestTag");
		S.NotesPath = SettingsDetail::Get(Kv, "notesPath");
		S.Error = SettingsDetail::Get(Kv, "error");
		S.Phase = SettingsDetail::Get(Kv, "phase");
		S.bUpdateAvailable = SettingsDetail::GetBool(Kv, "updateAvailable");
		S.bInstallReady = SettingsDetail::GetBool(Kv, "installReady");
		S.HandledRequestUtc = SettingsDetail::GetNumber(Kv, "handledRequestUtc");
		S.UtcUnix = SettingsDetail::GetNumber(Kv, "utc_unix");
		return S;
	}

	/** One top-level string of a JSON file (the installed version.json: "tag", "built_utc"); empty when the key or the file is not there. */
	inline std::string JsonTopString(const std::string& Text, const char* Key)
	{
		std::vector<std::pair<std::string, std::string>> Kv;
		if (!SettingsDetail::ParseFlat(Text, Kv)) { return std::string(); }
		return SettingsDetail::Get(Kv, Key);
	}

	/** The request line the game writes (one JSON object, a line feed). Action is "check" or "install". */
	inline std::string FormatUpdateRequest(const std::string& Action, long long UtcUnix)
	{
		return "{\"action\":\"" + Action + "\",\"utc_unix\":" + std::to_string(UtcUnix) + "}\n";
	}

	/** The reading of a request (the tests round-trip it; the updater parses the same text with ConvertFrom-Json). */
	inline bool ParseUpdateRequest(const std::string& Text, std::string& Action, long long& UtcUnix)
	{
		std::vector<std::pair<std::string, std::string>> Kv;
		if (!SettingsDetail::ParseFlat(Text, Kv)) { return false; }
		Action = SettingsDetail::Get(Kv, "action");
		UtcUnix = SettingsDetail::GetNumber(Kv, "utc_unix");
		return (Action == "check" || Action == "install") && UtcUnix > 0;
	}

	// ------------------------------------------------------------------------------------------------ what the screen shows
	inline std::string VersionLabel(const std::string& Tag) { return Tag.empty() ? std::string("UNAVAILABLE") : Tag; }

	/** "2026-12-08T03:15:02Z" -> "2026-12-08 03:15 UTC"; "" -> "NEVER"; anything else is shown as it is (cut to 24 characters). */
	inline std::string FormatStamp(const std::string& Iso)
	{
		if (Iso.empty()) { return "NEVER"; }
		if (Iso.size() >= 16 && Iso[4] == '-' && Iso[7] == '-' && (Iso[10] == 'T' || Iso[10] == ' ') && Iso[13] == ':') { return Iso.substr(0, 10) + " " + Iso.substr(11, 5) + " UTC"; }
		return Iso.substr(0, 24);
	}

	// ---- the stats line (2026-12-08): the game writes arcade_stats_status.json in the Saved folder (state only, NEVER the key), the Updates page shows one line from it.
	inline constexpr const char* kStatsStatusFileName = "arcade_stats_status.json";
	struct FStatsStatus
	{
		bool bValid = false;
		std::string State;         // "on" (a key is there and the last upload worked or none is due yet), "no_key", "offline" (the last upload failed), "off" (the upload is switched off)
		std::string LastSentUtc;   // ISO 8601, "" = never
	};
	inline std::string FormatStatsStatus(const std::string& State, const std::string& LastSentUtc)
	{
		const auto Clean = [](const std::string& T) { std::string R; for (const char C : T) { if (C != '"' && C != '\\' && C != '\n' && C != '\r') { R += C; } } return R; };
		return "{\"state\":\"" + Clean(State) + "\",\"lastSentUtc\":\"" + Clean(LastSentUtc) + "\"}\n";
	}
	inline FStatsStatus ParseStatsStatus(const std::string& Text)
	{
		FStatsStatus S;
		std::vector<std::pair<std::string, std::string>> Kv;
		if (!SettingsDetail::ParseFlat(Text, Kv) || Kv.empty()) { return S; }
		S.State = SettingsDetail::Get(Kv, "state");
		S.LastSentUtc = SettingsDetail::Get(Kv, "lastSentUtc");
		S.bValid = !S.State.empty();
		return S;
	}
	/** "STATS: ON", "STATS: NO KEY", "STATS: OFF", "STATS: OFFLINE (last sent 2026-12-08 03:15 UTC)"; a missing or unreadable file is "STATS: UNKNOWN". */
	inline std::string StatsLine(const FStatsStatus& S)
	{
		if (!S.bValid) { return "STATS: UNKNOWN"; }
		if (S.State == "on") { return "STATS: ON"; }
		if (S.State == "no_key") { return "STATS: NO KEY"; }
		if (S.State == "off") { return "STATS: OFF"; }
		if (S.State == "offline") { return "STATS: OFFLINE (last sent " + (S.LastSentUtc.empty() ? std::string("never") : FormatStamp(S.LastSentUtc)) + ")"; }
		return "STATS: UNKNOWN";
	}

	/** The one-line answer under the buttons. Waiting: a request was written and the updater has not answered yet. */
	inline std::string StatusLine(const FUpdateState& S, bool bWaiting, bool bUpdaterSilent)
	{
		if (bUpdaterSilent) { return "NO ANSWER: START THE GAME WITH THE LAUNCHER TO UPDATE"; }
		if (S.Phase == "ready") { return "UPDATE READY. RESTARTING..."; }
		if (S.Phase == "downloading") { return "DOWNLOADING " + S.LatestTag + " ..."; }
		if (S.Phase == "checking" || bWaiting) { return "WORKING ..."; }
		if (!S.bValid) { return "NO UPDATE INFORMATION YET: PRESS CHECK FOR UPDATES"; }
		if (!S.Error.empty()) { return "PROBLEM: " + S.Error.substr(0, 70); }
		if (S.bUpdateAvailable) { return "NEW VERSION " + S.LatestTag + " IS READY TO INSTALL"; }
		return S.LastCheckedUtc.empty() ? "NOT CHECKED YET" : "THIS IS THE NEWEST VERSION";
	}

	/** Release notes (markdown, as the release script writes them) as plain screen lines at most Columns wide: headings lose their #, bullets keep a dash, **bold** and `code` lose
	 *  their marks, blank runs collapse to one. Everything from a heading named "Install" on is for the staff on GitHub and is left out. */
	inline std::vector<std::string> NotesToLines(const std::string& Markdown, int Columns = kNotesColumns)
	{
		std::vector<std::string> Out;
		const size_t Width = static_cast<size_t>(Columns < 12 ? 12 : Columns);
		size_t Pos = 0;
		bool bInstall = false;
		std::string Text = Markdown;
		if (Text.size() >= 3 && static_cast<unsigned char>(Text[0]) == 0xEF && static_cast<unsigned char>(Text[1]) == 0xBB && static_cast<unsigned char>(Text[2]) == 0xBF) { Text.erase(0, 3); }
		while (Pos <= Text.size() && !bInstall)
		{
			size_t End = Text.find('\n', Pos);
			if (End == std::string::npos) { End = Text.size(); }
			std::string Line = Text.substr(Pos, End - Pos);
			Pos = End + 1;
			while (!Line.empty() && (Line.back() == '\r' || Line.back() == ' ' || Line.back() == '\t')) { Line.pop_back(); }
			size_t Lead = 0;
			while (Lead < Line.size() && (Line[Lead] == ' ' || Line[Lead] == '\t')) { ++Lead; }
			Line.erase(0, Lead);
			std::string Indent;
			if (!Line.empty() && Line[0] == '#')
			{
				size_t H = 0;
				while (H < Line.size() && Line[H] == '#') { ++H; }
				while (H < Line.size() && Line[H] == ' ') { ++H; }
				Line = Line.substr(H);
				std::string Low = Line;
				for (char& C : Low) { C = static_cast<char>(std::tolower(static_cast<unsigned char>(C))); }
				if (Low == "install" || Low.rfind("install ", 0) == 0) { bInstall = true; break; }
				for (char& C : Line) { C = static_cast<char>(std::toupper(static_cast<unsigned char>(C))); }
			}
			else if (Line.size() >= 2 && (Line[0] == '-' || Line[0] == '*') && Line[1] == ' ')
			{
				Line = "- " + Line.substr(2);
				Indent = "  ";
			}
			std::string Clean;
			for (size_t K = 0; K < Line.size(); ++K)
			{
				if (Line[K] == '`') { continue; }
				if (Line[K] == '*' && K + 1 < Line.size() && Line[K + 1] == '*') { ++K; continue; }
				Clean.push_back(Line[K]);
			}
			if (Clean.empty())
			{
				if (!Out.empty() && !Out.back().empty()) { Out.push_back(std::string()); }
				continue;
			}
			// Wrap at spaces; a word longer than a line is cut. A wrapped bullet line is indented under its text.
			std::string Current;
			size_t W = 0;
			while (W < Clean.size())
			{
				size_t E = Clean.find(' ', W);
				if (E == std::string::npos) { E = Clean.size(); }
				const std::string Word = Clean.substr(W, E - W);
				W = E + 1;
				if (Word.empty()) { continue; }
				if (Current.empty() || Current == Indent) { Current += Word; }
				else if (Current.size() + 1 + Word.size() <= Width) { Current += " " + Word; }
				else { Out.push_back(Current); Current = Indent + Word; }
				while (Current.size() > Width) { Out.push_back(Current.substr(0, Width)); Current = Indent + Current.substr(Width); }
			}
			if (!Current.empty()) { Out.push_back(Current); }
		}
		while (!Out.empty() && Out.back().empty()) { Out.pop_back(); }
		return Out;
	}

	/** What the UI draws (the director fills it into the flow snapshot; all text is ready to print). */
	struct FSettingsView
	{
		bool bActive = false;            // the cabinet's Settings screen is open on its Updates page
		bool bOpenAny = false;           // Settings is open on either page
		bool bStaff = true;              // staff access: INSTALL UPDATE and QUIT are only for them
		std::string Version, LastUpdated, LastChecked, Latest, Status;
		std::string StatsLine;           // "STATS: ON / NO KEY / OFFLINE (last sent ...)"
		bool bCheckEnabled = true;
		bool bInstallEnabled = false;
		int Cursor = 0;                  // 0 CHECK FOR UPDATES, 1 INSTALL UPDATE, 2 MORE SETTINGS
		std::vector<std::string> NotesLines;   // the visible window only
		int NotesFirst = 0;
		int NotesTotal = 0;
		double ComboProgress = 0.0;
		int IdleSecondsLeft = 60;
	};

	/** The cabinet Settings screen's own state and rules (the director owns one; it does the file and exit work this class asks for). */
	class FSettingsController
	{
	public:
		enum ERow : int { RowCheck = 0, RowInstall = 1, RowMore = 2, RowCount = 3 };
		enum class EResult : uint8_t { None, SendCheck, SendInstall, ShowMore, Close };

		bool bOpen = false;
		bool bMore = false;          // the second page: the booth's volume and control rows
		bool bStaff = true;          // opened by the hidden staff combo (true) or by a player's SETTINGS item or START+COIN (false): the staff-only actions (INSTALL UPDATE, QUIT) need true
		int Cursor = 0;
		int NotesFirst = 0;
		double IdleSeconds = 0.0;
		FSettingsCombo Combo;
		FUpdateState State;
		std::string StatsLine = "STATS: UNKNOWN";   // from the Saved folder, arcade_stats_status.json, read while the screen is open
		std::string LocalTag;        // identity of the running package
		std::string LocalUpdatedUtc; // fallback for LAST UPDATED when the updater has not written its state yet
		std::vector<std::string> Notes;
		long long PendingUnix = 0;   // the request the game wrote and the updater has not answered
		std::string PendingAction;
		double PendingSeconds = 0.0;

		void Open(bool bStaffAccess = true) { bStaff = bStaffAccess; bOpen = true; bMore = false; Cursor = 0; NotesFirst = 0; IdleSeconds = 0.0; }
		void Close() { bOpen = false; bMore = false; Combo.Reset(); }

		bool IsWaiting() const { return PendingUnix != 0 && State.HandledRequestUtc < PendingUnix; }
		bool UpdaterSilent() const { return IsWaiting() && PendingSeconds >= kUpdaterAnswerSeconds && !State.IsBusy(); }
		bool IsBusy() const { return IsWaiting() || State.IsBusy() || State.Phase == "ready"; }
		bool CheckEnabled() const { return !IsBusy(); }
		bool InstallEnabled() const { return bStaff && State.bValid && State.bUpdateAvailable && !IsBusy() && State.Error.empty(); }

		/** The updater's newest state arrived. */
		void SetState(const FUpdateState& S)
		{
			State = S;
			if (PendingUnix != 0 && State.HandledRequestUtc >= PendingUnix && State.Phase != "downloading" && State.Phase != "ready") { PendingUnix = 0; PendingAction.clear(); PendingSeconds = 0.0; }
		}
		void SetNotes(const std::string& Markdown) { Notes = NotesToLines(Markdown); ClampNotes(); }
		void OnRequestWritten(const std::string& Action, long long Unix) { PendingAction = Action; PendingUnix = Unix; PendingSeconds = 0.0; }

		/** After "install" the updater reports installReady; the game then leaves by itself so the launcher swaps the files in. */
		bool ShouldLeaveForInstall() const { return bOpen && State.bInstallReady && PendingAction == "install" && State.HandledRequestUtc >= PendingUnix; }

		/** True when the 60 s of quiet are up. */
		bool Tick(double DeltaSeconds)
		{
			if (!bOpen) { return false; }
			IdleSeconds += DeltaSeconds > 0.0 ? DeltaSeconds : 0.0;
			if (PendingUnix != 0) { PendingSeconds += DeltaSeconds > 0.0 ? DeltaSeconds : 0.0; }
			return IdleSeconds >= kSettingsIdleCloseSeconds;
		}

		void ClampNotes()
		{
			const int MaxFirst = std::max(0, static_cast<int>(Notes.size()) - kNotesVisibleLines);
			NotesFirst = std::max(0, std::min(NotesFirst, MaxFirst));
		}

		/** One input frame on the Updates page. MoveY +1 is up (the loop's convention). Left and right scroll the notes by a page, a press at a time. */
		EResult Input(int MoveX, int MoveY, bool bConfirm, bool bBack)
		{
			if (MoveX != 0 || MoveY != 0 || bConfirm || bBack) { IdleSeconds = 0.0; }
			if (bBack) { return EResult::Close; }
			if (MoveY != 0) { Cursor = (Cursor + (MoveY > 0 ? -1 : 1) + RowCount) % RowCount; }
			if (MoveX != 0) { NotesFirst += MoveX > 0 ? kNotesVisibleLines - 1 : -(kNotesVisibleLines - 1); ClampNotes(); }
			if (!bConfirm) { return EResult::None; }
			if (Cursor == RowCheck) { return CheckEnabled() ? EResult::SendCheck : EResult::None; }
			if (Cursor == RowInstall) { return InstallEnabled() ? EResult::SendInstall : EResult::None; }
			return EResult::ShowMore;
		}

		FSettingsView MakeView() const
		{
			FSettingsView V;
			V.bActive = bOpen && !bMore;
			V.bOpenAny = bOpen;
			V.bStaff = bStaff;
			V.Version = VersionLabel(LocalTag.empty() && State.bValid ? State.CurrentTag : LocalTag);
			const bool bMatchingUpdate = State.bValid && (LocalTag.empty() || State.CurrentTag == LocalTag) && !State.LastUpdatedUtc.empty();
			const auto& Updated = bMatchingUpdate ? State.LastUpdatedUtc : LocalUpdatedUtc;
			V.LastUpdated = Updated.empty() ? "UNAVAILABLE" : FormatStamp(Updated);
			V.LastChecked = State.bValid && !State.LastCheckedUtc.empty() ? FormatStamp(State.LastCheckedUtc) : "NOT YET CHECKED";
			V.Latest = State.bValid ? State.LatestTag : std::string();
			V.Status = StatusLine(State, IsWaiting(), UpdaterSilent());
			V.StatsLine = StatsLine;
			V.bCheckEnabled = CheckEnabled();
			V.bInstallEnabled = InstallEnabled();
			V.Cursor = Cursor;
			V.NotesTotal = static_cast<int>(Notes.size());
			V.NotesFirst = NotesFirst;
			for (int I = 0; I < kNotesVisibleLines; ++I)
			{
				const size_t K = static_cast<size_t>(NotesFirst + I);
				V.NotesLines.push_back(K < Notes.size() ? Notes[K] : std::string());
			}
			V.ComboProgress = Combo.Progress();
			V.IdleSecondsLeft = std::max(0, static_cast<int>(kSettingsIdleCloseSeconds - IdleSeconds + 0.999));
			return V;
		}
	};
}
