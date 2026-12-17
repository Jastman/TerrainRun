// TERRAIN RUN ARCADE (Jake, 2026-12-08): the staff Settings screen. The hold combo that opens it (ADMIN A + P1 coin + P2 coin, 3 s, ADMIN B up) and how it keeps clear of the staff
// exit (both admin buttons, 2 s), the reading of the updater's state file, the request file the game writes, the plain-text release notes and the screen's own rules
// (Arcade/GTArcadeSettings.h). Pure C++: the files and the exit are the director's (Flow/GTFlowDirectorArcadeSettings.cpp) and are not run here.
#include <initializer_list>
#include <string>
#include <vector>

#include "Arcade/GTArcadeInput.h"
#include "Arcade/GTArcadeInputFold.h"
#include "Arcade/GTArcadeSettings.h"
#include "Flow/GTInputLayer.h"
#include "GTTestHarness.h"

namespace
{
	constexpr double kASDt = 1.0 / 60.0;

	FGTRawInput GTASCab(std::initializer_list<EGTControl> Controls)
	{
		FGTRawInput R;
		R.bArcadeProfile = true;
		for (EGTControl K : Controls) { R.Set(K, true); }
		return R;
	}

	/** Holds the combo's controls for Seconds; returns the time of the first fire, or -1. */
	double GTASHold(GTArcade::FSettingsCombo& C, bool bA, bool bB, bool bP1, bool bP2, double Seconds)
	{
		double T = 0.0;
		for (int I = 0; I < static_cast<int>(Seconds * 60.0 + 0.5); ++I)
		{
			T += kASDt;
			if (C.Update(kASDt, bA, bB, bP1, bP2)) { return T; }
		}
		return -1.0;
	}

	const char* kASState = "{\"currentTag\":\"arcade-2026.12.07-1\",\"lastUpdatedUtc\":\"2026-12-07T03:15:02Z\",\"lastCheckedUtc\":\"2026-12-08T01:00:00Z\",\"latestTag\":\"arcade-2026.12.08-1\","
		"\"updateAvailable\":true,\"notesPath\":\"C:\\\\Cab\\\\release_notes.md\",\"error\":null,\"phase\":\"idle\",\"installReady\":false,\"handledRequestUtc\":1796700000,\"utc_unix\":1796700100,\"extra\":{\"a\":[1,2,{\"b\":\"}\"}]}}";
}

GT_TEST(arcade_settings_combo_needs_three_seconds_of_admin_a_and_both_coins)
{
	GTArcade::FSettingsCombo C;
	GT_CHECK(GTASHold(C, true, false, true, true, 2.9) < 0.0);
	GTArcade::FSettingsCombo D;
	const double At = GTASHold(D, true, false, true, true, 3.2);
	GT_CHECK(At > 2.95 && At < 3.05);
	GT_CHECK(GTArcade::kSettingsComboSeconds == 3.0);
}

GT_TEST(arcade_settings_combo_fires_once_per_hold_and_a_break_starts_it_again)
{
	GTArcade::FSettingsCombo C;
	GT_CHECK(GTASHold(C, true, false, true, true, 3.1) > 0.0);
	GT_CHECK(GTASHold(C, true, false, true, true, 5.0) < 0.0);      // still held: not again
	GTASHold(C, true, false, false, true, 0.1);                       // a coin let go
	GT_CHECK(GTASHold(C, true, false, true, true, 2.5) < 0.0);        // a new hold starts from zero
	GT_CHECK(GTASHold(C, true, false, true, true, 1.0) > 0.0);        // and fires 3 s after it began
	GTArcade::FSettingsCombo Broken;
	GTASHold(Broken, true, false, true, true, 2.0);
	Broken.Update(kASDt, false, false, true, true);                   // Admin A slips off for one frame
	GT_CHECK(GTASHold(Broken, true, false, true, true, 2.5) < 0.0);
}

GT_TEST(arcade_settings_combo_is_not_any_smaller_part_of_it)
{
	for (int Mask = 0; Mask < 16; ++Mask)   // every combination of the four controls except the combo itself (A + P1 + P2, B up = mask 13)
	{
		if (Mask == 13) { continue; }
		GTArcade::FSettingsCombo C;
		GT_CHECK_MSG(GTASHold(C, Mask & 1, Mask & 2, Mask & 4, Mask & 8, 10.0) < 0.0, "mask %d", Mask);
	}
	GTArcade::FSettingsCombo Both;
	GT_CHECK(GTASHold(Both, true, true, true, true, 10.0) < 0.0);     // Admin B down too: that is the staff exit, never this
}

GT_TEST(arcade_settings_combo_never_collides_with_the_staff_exit)
{
	// Both admin buttons: the exit fires at 2 s and the combo never starts. Admin A and both coins: the combo fires at 3 s and the exit never starts.
	FGTQuitGuard Guard;
	GTArcade::FSettingsCombo Combo;
	const FGTRawInput Chord = GTASCab({EGTControl::ArcAdminA, EGTControl::ArcAdminB, EGTControl::ArcP1Coin, EGTControl::ArcP2Coin});
	bool bQuit = false, bCombo = false;
	for (int I = 0; I < 300; ++I)
	{
		if (Guard.Update(kASDt, Chord) == EGTQuitReason::StaffChord) { bQuit = true; }
		if (Combo.Update(kASDt, Chord.IsDown(EGTControl::ArcAdminA), Chord.IsDown(EGTControl::ArcAdminB), Chord.IsDown(EGTControl::ArcP1Coin), Chord.IsDown(EGTControl::ArcP2Coin))) { bCombo = true; }
	}
	GT_CHECK(bQuit && !bCombo);
	FGTQuitGuard Guard2;
	GTArcade::FSettingsCombo Combo2;
	const FGTRawInput Settings = GTASCab({EGTControl::ArcAdminA, EGTControl::ArcP1Coin, EGTControl::ArcP2Coin});
	bQuit = false; bCombo = false;
	for (int I = 0; I < 300; ++I)
	{
		if (Guard2.Update(kASDt, Settings) != EGTQuitReason::None) { bQuit = true; }
		if (Combo2.Update(kASDt, Settings.IsDown(EGTControl::ArcAdminA), Settings.IsDown(EGTControl::ArcAdminB), Settings.IsDown(EGTControl::ArcP1Coin), Settings.IsDown(EGTControl::ArcP2Coin))) { bCombo = true; }
	}
	GT_CHECK(!bQuit && bCombo);
	GT_CHECK(GTArcade::kStaffChordSeconds < GTArcade::kSettingsComboSeconds);
	GT_CHECK(GTArcade::StaffChordDown(Chord) && !GTArcade::StaffModifierDown(Chord));
	GT_CHECK(!GTArcade::StaffChordDown(Settings) && GTArcade::StaffModifierDown(Settings));
}

GT_TEST(arcade_settings_admin_a_held_alone_makes_every_player_control_silent)
{
	// So the two coins of the combo do not start the Wall, and nothing leaks into the menu underneath.
	FGTRawInput Scratch;
	const FGTRawInput Held = GTASCab({EGTControl::ArcAdminA, EGTControl::ArcP1Coin, EGTControl::ArcP2Coin, EGTControl::ArcP1B1, EGTControl::ArcP1Start});
	const FGTRawInput& Out = GTArcade::FoldForFlow(Held, -1, false, Scratch);
	GT_CHECK(!Out.bAnyStartKeyDown && !Out.IsDown(EGTControl::PadA) && !Out.IsDown(EGTControl::KeyEnter));
	FGTRawInput Scratch2;
	const FGTRawInput Free = GTASCab({EGTControl::ArcP1Coin});
	GT_CHECK(GTArcade::FoldForFlow(Free, -1, false, Scratch2).bAnyStartKeyDown);           // without Admin A a coin is a start press, as before
	FGTRawInput Scratch3;
	const FGTRawInput Both = GTASCab({EGTControl::ArcAdminA, EGTControl::ArcAdminB, EGTControl::ArcP1B1});
	GT_CHECK(GTArcade::FoldForFlow(Both, -1, false, Scratch3).IsDown(EGTControl::PadA));   // the exit chord does not silence players (it is gone in 2 s)
	FGTArcadeInputMapper Mapper;
	const FGTArcadeInputFrame Frame = Mapper.Update(Held, kASDt, true, true);
	GT_CHECK(!Frame.Player[0].bStartPressed && !Frame.Player[0].bCoinPressed && !Frame.Player[1].bCoinPressed);
	GT_CHECK(!Frame.Player[0].bAnyDown && !Frame.Player[1].bAnyDown && Frame.Player[0].ButtonsDown == 0);
}

GT_TEST(arcade_settings_state_file_is_read_with_nulls_unknown_keys_and_nested_values)
{
	const GTArcade::FUpdateState S = GTArcade::ParseUpdateState(kASState);
	GT_CHECK(S.bValid);
	GT_CHECK(S.CurrentTag == "arcade-2026.12.07-1" && S.LatestTag == "arcade-2026.12.08-1");
	GT_CHECK(S.LastUpdatedUtc == "2026-12-07T03:15:02Z" && S.LastCheckedUtc == "2026-12-08T01:00:00Z");
	GT_CHECK(S.NotesPath == "C:\\Cab\\release_notes.md");
	GT_CHECK(S.Error.empty() && S.Phase == "idle" && S.bUpdateAvailable && !S.bInstallReady);
	GT_CHECK_EQ(S.HandledRequestUtc, 1796700000);
	GT_CHECK_EQ(S.UtcUnix, 1796700100);
}

GT_TEST(arcade_settings_state_file_that_is_broken_is_invalid_and_never_throws)
{
	GT_CHECK(!GTArcade::ParseUpdateState("").bValid);
	GT_CHECK(!GTArcade::ParseUpdateState("not json").bValid);
	GT_CHECK(!GTArcade::ParseUpdateState("{\"currentTag\":\"abc").bValid);
	GT_CHECK(!GTArcade::ParseUpdateState("[1,2]").bValid);
	GT_CHECK(!GTArcade::ParseUpdateState("{}").bValid);
	const GTArcade::FUpdateState Bom = GTArcade::ParseUpdateState("\xEF\xBB\xBF{\"currentTag\":\"x\",\"error\":\"line\\nbreak \\u00e9\",\"updateAvailable\":false}");
	GT_CHECK(Bom.bValid && Bom.CurrentTag == "x" && !Bom.bUpdateAvailable && Bom.Error == "line\nbreak \xC3\xA9");
}

GT_TEST(arcade_settings_version_comes_from_version_json_or_says_dev)
{
	const std::string V = "{\"schema\":1,\"tag\":\"arcade-2026.12.07-1\",\"parts\":[{\"name\":\"core\",\"tag\":\"nested\"}],\"files\":[{\"path\":\"a\"}],\"built_utc\":\"2026-12-07T20:00:00Z\"}";
	GT_CHECK(GTArcade::JsonTopString(V, "tag") == "arcade-2026.12.07-1");
	GT_CHECK(GTArcade::JsonTopString(V, "built_utc") == "2026-12-07T20:00:00Z");
	GT_CHECK(GTArcade::JsonTopString(V, "nope").empty() && GTArcade::JsonTopString("", "tag").empty());
	GT_CHECK(GTArcade::VersionLabel("") == "UNAVAILABLE" && GTArcade::VersionLabel("arcade-2026.12.07-1") == "arcade-2026.12.07-1");
	GT_CHECK(GTArcade::FormatStamp("2026-12-07T03:15:02Z") == "2026-12-07 03:15 UTC" && GTArcade::FormatStamp("") == "NEVER");
}

GT_TEST(arcade_settings_request_file_round_trips_and_names_only_two_actions)
{
	std::string Action;
	long long Unix = 0;
	GT_CHECK(GTArcade::ParseUpdateRequest(GTArcade::FormatUpdateRequest("check", 1796700000), Action, Unix) && Action == "check" && Unix == 1796700000);
	GT_CHECK(GTArcade::ParseUpdateRequest(GTArcade::FormatUpdateRequest("install", 5), Action, Unix) && Action == "install");
	GT_CHECK(!GTArcade::ParseUpdateRequest(GTArcade::FormatUpdateRequest("format", 5), Action, Unix));
	GT_CHECK(!GTArcade::ParseUpdateRequest("{\"action\":\"check\"}", Action, Unix));
	GT_CHECK(GTArcade::FormatUpdateRequest("check", 7) == "{\"action\":\"check\",\"utc_unix\":7}\n");
}

GT_TEST(arcade_settings_notes_become_plain_wrapped_lines_without_the_install_part)
{
	const std::string Md = "# Terrain Run ARCADE arcade-2026.12.08-1\r\n\r\nBuilt 2026-12-08.\r\n\r\n## What is new\r\n\r\n- **Settings** can be opened by the staff with a hold.\r\n- The `Updates` section shows the version.\r\n\r\n\r\n- A very long line that has to wrap because it is longer than the width of the screen by quite a margin.\r\n\r\n## Install\r\n\r\nDo not show this.\r\n";
	const std::vector<std::string> L = GTArcade::NotesToLines(Md, 40);
	GT_CHECK(!L.empty() && L[0] == "TERRAIN RUN ARCADE ARCADE-2026.12.08-1");
	bool bBold = false, bInstall = false, bWrapped = false, bBlankRun = false;
	for (size_t I = 0; I < L.size(); ++I)
	{
		GT_CHECK_MSG(L[I].size() <= 40, "line %zu is %zu wide", I, L[I].size());
		if (L[I].find("**") != std::string::npos || L[I].find('`') != std::string::npos) { bBold = true; }
		if (L[I].find("Do not show") != std::string::npos || L[I].find("INSTALL") != std::string::npos) { bInstall = true; }
		if (L[I].rfind("  ", 0) == 0 && !L[I].empty()) { bWrapped = true; }
		if (I > 0 && L[I].empty() && L[I - 1].empty()) { bBlankRun = true; }
	}
	GT_CHECK(!bBold && !bInstall && bWrapped && !bBlankRun);
	GT_CHECK(!L.back().empty());
	GT_CHECK(GTArcade::NotesToLines("").empty());
}

GT_TEST(arcade_settings_screen_rules_buttons_scroll_back_and_the_sixty_second_close)
{
	using GTArcade::FSettingsController;
	FSettingsController S;
	S.Open();
	std::string Md = "## What is new\n";
	for (int I = 0; I < 30; ++I) { Md += "- line " + std::to_string(I) + "\n"; }
	S.SetNotes(Md);
	S.SetState(GTArcade::ParseUpdateState(kASState));
	GT_CHECK(S.InstallEnabled() && S.CheckEnabled());
	GT_CHECK(S.Input(0, 0, true, false) == FSettingsController::EResult::SendCheck);          // row 0 is CHECK FOR UPDATES
	S.OnRequestWritten("check", 1796700001);
	GT_CHECK(S.IsWaiting() && !S.CheckEnabled() && !S.InstallEnabled());                      // working: nothing can be pressed twice
	GT_CHECK(S.Input(0, 0, true, false) == FSettingsController::EResult::None);
	GT_CHECK(S.Input(0, -1, false, false) == FSettingsController::EResult::None && S.Cursor == 1);   // MoveY -1 is down: the INSTALL row
	GT_CHECK(S.Input(0, 0, true, false) == FSettingsController::EResult::None);               // still working
	GTArcade::FUpdateState Answer = GTArcade::ParseUpdateState(kASState);
	Answer.HandledRequestUtc = 1796700001;
	S.SetState(Answer);
	GT_CHECK(!S.IsWaiting() && S.InstallEnabled());
	GT_CHECK(S.Input(0, 0, true, false) == FSettingsController::EResult::SendInstall);
	Answer.bUpdateAvailable = false;                                                          // up to date: INSTALL does nothing
	S.SetState(Answer);
	GT_CHECK(!S.InstallEnabled() && S.Input(0, 0, true, false) == FSettingsController::EResult::None);
	S.Input(0, -1, false, false);
	GT_CHECK(S.Input(0, 0, true, false) == FSettingsController::EResult::ShowMore);
	GT_CHECK(S.Input(1, 0, false, false) == FSettingsController::EResult::None && S.NotesFirst == GTArcade::kNotesVisibleLines - 1);   // right scrolls a page
	for (int I = 0; I < 10; ++I) { S.Input(1, 0, false, false); }
	GT_CHECK_EQ(S.NotesFirst, static_cast<int>(S.Notes.size()) - GTArcade::kNotesVisibleLines);   // clamped at the end
	for (int I = 0; I < 10; ++I) { S.Input(-1, 0, false, false); }
	GT_CHECK_EQ(S.NotesFirst, 0);
	GT_CHECK(S.Input(0, 0, false, true) == FSettingsController::EResult::Close);              // Back closes
	const GTArcade::FSettingsView V = S.MakeView();
	GT_CHECK(V.bActive && V.NotesLines.size() == static_cast<size_t>(GTArcade::kNotesVisibleLines) && V.Version == "arcade-2026.12.07-1");
}

GT_TEST(arcade_settings_closes_after_sixty_seconds_without_a_touch_and_a_touch_restarts_it)
{
	GTArcade::FSettingsController S;
	GT_CHECK(!S.Tick(100.0));                                    // closed: nothing to close
	S.Open();
	GT_CHECK(!S.Tick(59.0));
	S.Input(0, -1, false, false);                                // a touch
	GT_CHECK(!S.Tick(59.0));
	GT_CHECK(S.Tick(1.5));
	GT_CHECK(GTArcade::kSettingsIdleCloseSeconds == 60.0);
	S.Close();
	GT_CHECK(!S.bOpen && !S.MakeView().bActive);
}

GT_TEST(arcade_settings_leaves_for_an_install_only_after_the_updater_says_it_is_ready)
{
	GTArcade::FSettingsController S;
	S.Open();
	GTArcade::FUpdateState A = GTArcade::ParseUpdateState(kASState);
	S.SetState(A);
	S.OnRequestWritten("install", 1796700005);
	GT_CHECK(!S.ShouldLeaveForInstall());
	A.HandledRequestUtc = 1796700005; A.Phase = "downloading";
	S.SetState(A);
	GT_CHECK(S.IsBusy() && !S.ShouldLeaveForInstall() && S.MakeView().Status.find("DOWNLOADING") == 0);
	A.Phase = "ready"; A.bInstallReady = true;
	S.SetState(A);
	GT_CHECK(S.ShouldLeaveForInstall());
	GTArcade::FSettingsController Other;                          // an install flag left from an earlier request does not make a fresh screen leave
	Other.Open();
	Other.SetState(A);
	GT_CHECK(!Other.ShouldLeaveForInstall());
}

GT_TEST(arcade_settings_says_so_when_nobody_answers)
{
	GTArcade::FSettingsController S;
	S.Open();
	S.OnRequestWritten("check", 100);
	S.Tick(5.0);
	GT_CHECK(S.IsWaiting() && !S.UpdaterSilent());
	S.Tick(GTArcade::kUpdaterAnswerSeconds);
	GT_CHECK(S.UpdaterSilent() && S.MakeView().Status.find("NO ANSWER") == 0);
	GTArcade::FSettingsController Fresh;
	Fresh.Open();
	GT_CHECK(Fresh.MakeView().Version == "UNAVAILABLE" && Fresh.MakeView().LastChecked == "NOT YET CHECKED");
}

GT_TEST(arcade_settings_uses_package_date_until_matching_install_record)
{
	GTArcade::FSettingsController S;
	S.Open();
	S.LocalTag = "arcade-2026.12.14-1";
	S.LocalUpdatedUtc = "2026-12-14T03:12:08Z";
	GT_CHECK(S.MakeView().LastUpdated == "2026-12-14 03:12 UTC");
	S.SetState(GTArcade::ParseUpdateState(R"({"currentTag":"old","lastUpdatedUtc":"2026-12-10T02:00:00Z"})"));
	GT_CHECK(S.MakeView().Version == S.LocalTag && S.MakeView().LastUpdated == "2026-12-14 03:12 UTC");
	S.SetState(GTArcade::ParseUpdateState(R"({"currentTag":"arcade-2026.12.14-1","lastUpdatedUtc":"2026-12-15T02:00:00Z"})"));
	GT_CHECK(S.MakeView().LastUpdated == "2026-12-15 02:00 UTC");
}

GT_TEST(arcade_settings_stats_line_names_the_state_and_never_carries_a_key)
{
	using namespace GTArcade;
	GT_CHECK(StatsLine(ParseStatsStatus(FormatStatsStatus("on", "2026-12-08T03:15:02Z"))) == "STATS: ON");
	GT_CHECK(StatsLine(ParseStatsStatus(FormatStatsStatus("no_key", ""))) == "STATS: NO KEY");
	GT_CHECK(StatsLine(ParseStatsStatus(FormatStatsStatus("off", ""))) == "STATS: OFF");
	GT_CHECK(StatsLine(ParseStatsStatus(FormatStatsStatus("offline", "2026-12-08T03:15:02Z"))) == "STATS: OFFLINE (last sent 2026-12-08 03:15 UTC)");
	GT_CHECK(StatsLine(ParseStatsStatus(FormatStatsStatus("offline", ""))) == "STATS: OFFLINE (last sent never)");
	GT_CHECK(StatsLine(ParseStatsStatus("")) == "STATS: UNKNOWN");
	GT_CHECK(StatsLine(ParseStatsStatus("not json")) == "STATS: UNKNOWN");
	const std::string Written = FormatStatsStatus("on", "2026-12-08T03:15:02Z");
	GT_CHECK(Written.find("key") == std::string::npos && Written.find("secret") == std::string::npos);   // state and time only
	FSettingsController C;
	C.Open();
	C.StatsLine = "STATS: NO KEY";
	GT_CHECK(C.MakeView().StatsLine == "STATS: NO KEY");
}
