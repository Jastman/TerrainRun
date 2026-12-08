// TERRAIN RUN ARCADE: the cabinet's usage statistics and the Wall's FUN FACTS (Arcade/GTArcadeStats.h).
#include <filesystem>
#include <string>

#include "Arcade/GTArcadeStats.h"
#include "GTTestHarness.h"

namespace
{
	std::string GTASDir()
	{
		const std::filesystem::path D = std::filesystem::temp_directory_path() / "gt_arcade_stats_test";
		std::error_code Ec;
		std::filesystem::remove_all(D, Ec);
		std::filesystem::create_directories(D, Ec);
		return D.string();
	}

	GTArcade::FGTArcadeStats GTASSample()
	{
		GTArcade::FGTArcadeStats A;
		A.AddSession();
		A.FlightStarted("Waimea \"Canyon\"", "PETREL", "single", 14);
		A.FlightStarted("Waimea \"Canyon\"", "HALCYON", "single", 14);
		A.FlightStarted("Manhattan", "PETREL", "freefly", 9);
		A.AddFlightTime(7380.5, 1284.4);
		A.AddTiles(2500000);
		A.FlightResult(7, true, true, true);
		A.NoteMach(4.37);
		return A;
	}
}

GT_TEST(arcade_stats_use_their_own_files_and_hold_no_personal_data)
{
	GT_CHECK(std::string(GTArcade::kStatsFile) == "stats_arcade.json");
	GT_CHECK(std::string(GTArcade::kStatsDailyFile) == "stats_arcade_daily.tsv");
	const std::string Json = GTArcade::StatsToJson(GTASSample().S);
	GT_CHECK(Json.find("initials") == std::string::npos && Json.find("score") == std::string::npos && Json.find("name") == std::string::npos);
}

GT_TEST(arcade_stats_round_trip_through_json_with_odd_keys)
{
	const GTArcade::FStats A = GTASSample().S;
	GTArcade::FStats B;
	GT_CHECK(GTArcade::StatsFromJson(GTArcade::StatsToJson(A), B));
	GT_CHECK(B.Tiles == 2500000 && B.Sessions == 1 && B.Flights == 3 && B.Gates == 7 && B.Crashes == 1 && B.AceRuns == 1 && B.Unlocks == 1);
	GT_CHECK(std::abs(B.FlightSeconds - 7380.5) < 0.01 && std::abs(B.Km - 1284.4) < 0.01 && std::abs(B.TopMach - 4.37) < 0.01);
	GT_CHECK(B.Location.at("Waimea \"Canyon\"") == 2 && B.Location.at("Manhattan") == 1);
	GT_CHECK(B.Aircraft.at("PETREL") == 2 && B.Hour.at("14") == 2 && B.Hour.at("9") == 1 && B.Mode.at("freefly") == 1);
}

GT_TEST(arcade_stats_tolerate_missing_and_corrupt_files)
{
	const std::string Dir = GTASDir();
	GTArcade::FStats S;
	GT_CHECK(GTArcade::LoadStats(Dir + "/nope.json", S) == GTArcade::ELoad::Missing && S.IsEmpty());
	GT_CHECK(GTArcade::WriteFileAtomic(Dir + "/bad.json", "{\"km\": 12, \"tiles\": "));
	GT_CHECK(GTArcade::LoadStats(Dir + "/bad.json", S) == GTArcade::ELoad::Corrupt && S.IsEmpty());
	GT_CHECK(GTArcade::WriteFileAtomic(Dir + "/junk.json", "not json at all"));
	GT_CHECK(GTArcade::LoadStats(Dir + "/junk.json", S) == GTArcade::ELoad::Corrupt);
	GT_CHECK(GTArcade::WriteFileAtomic(Dir + "/neg.json", "{\"km\": -5, \"tiles\": -3, \"future\": 9, \"location\": {\"A\": 2}}"));
	GT_CHECK(GTArcade::LoadStats(Dir + "/neg.json", S) == GTArcade::ELoad::Ok && S.Km == 0.0 && S.Tiles == 0 && S.Location.at("A") == 2);
}

GT_TEST(arcade_stats_save_atomically_and_merge_across_restarts)
{
	const std::string Dir = GTASDir();
	const std::string Path = Dir + "/sub/" + GTArcade::kStatsFile;
	GTArcade::FGTArcadeStats First = GTASSample();
	GT_CHECK(GTArcade::WriteFileAtomic(Path, GTArcade::StatsToJson(First.S)));
	GT_CHECK(!std::filesystem::exists(Path + ".tmp"));   // the temp file is renamed away
	GTArcade::FGTArcadeStats Second;   // a restart: load, then keep counting
	GTArcade::FStats Loaded;
	GT_CHECK(GTArcade::LoadStats(Path, Loaded) == GTArcade::ELoad::Ok);
	Second.Replace(Loaded);
	GT_CHECK(!Second.IsDirty());
	Second.AddSession();
	Second.AddTiles(500);
	Second.FlightStarted("Manhattan", "WREN", "single", 14);
	GT_CHECK(Second.IsDirty());
	GT_CHECK(Second.S.Sessions == 2 && Second.S.Tiles == 2500500 && Second.S.Location.at("Manhattan") == 2 && Second.S.Flights == 4);
	GT_CHECK(GTArcade::WriteFileAtomic(Path, GTArcade::StatsToJson(Second.S)));   // overwriting an existing file works
	GTArcade::FStats Again;
	GT_CHECK(GTArcade::LoadStats(Path, Again) == GTArcade::ELoad::Ok && Again.Sessions == 2 && Again.Tiles == 2500500);
}

GT_TEST(arcade_stats_daily_rows_append_and_add_up_by_date)
{
	const std::string Dir = GTASDir();
	const std::string Path = Dir + "/" + GTArcade::kStatsDailyFile;
	GTArcade::FGTArcadeStats A;
	A.AddSession(); A.AddFlightTime(100.0, 20.0); A.AddTiles(1000);
	GT_CHECK(GTArcade::AppendDaily(Path, "2026-12-07", A.TakeDailyDelta()));
	GT_CHECK(A.TakeDailyDelta().IsZero());   // nothing new since the last flush
	A.AddFlightTime(50.0, 10.0); A.AddTiles(500);
	GT_CHECK(GTArcade::AppendDaily(Path, "2026-12-07", A.TakeDailyDelta()));
	A.AddSession(); A.AddFlightTime(10.0, 1.0);
	GT_CHECK(GTArcade::AppendDaily(Path, "2026-12-09", A.TakeDailyDelta()));
	std::string Text;
	GT_CHECK(GTArcade::ReadFileText(Path, Text) && Text.rfind("date\t", 0) == 0);   // one header, written once
	const auto All = GTArcade::ParseDaily(Text);
	GT_CHECK(All.size() == 2 && std::abs(All.at("2026-12-07").FlightSeconds - 150.0) < 0.01 && All.at("2026-12-07").Tiles == 1500 && All.at("2026-12-07").Sessions == 1);
	GT_CHECK(GTArcade::ParseDaily(Text, "2026-12-08").size() == 1);   // -Since
	GT_CHECK(GTArcade::ParseDaily("garbage\nsome\tbad\tline\n").empty());
}

GT_TEST(arcade_stats_per_key_tables_are_capped)
{
	GTArcade::FGTArcadeStats A;
	for (size_t I = 0; I < GTArcade::kStatsKeyCap + 20; ++I) { A.FlightStarted("place" + std::to_string(I), "X", "single", 3); }
	GT_CHECK(A.S.Location.size() == GTArcade::kStatsKeyCap);
	A.FlightStarted("place0", "X", "single", 3);   // an existing key still counts
	GT_CHECK(A.S.Location.at("place0") == 2);
}

GT_TEST(arcade_fun_facts_need_data_and_keep_one_fixed_form)
{
	GT_CHECK(GTArcade::BuildFunFacts(GTArcade::FStats()).empty());
	const auto F = GTArcade::BuildFunFacts(GTASSample().S);
	GT_CHECK(F.size() >= 6 && F.size() <= 10);
	bool bKm = false, bPlace = false, bHour = false, bMach = false;
	for (const auto& X : F)
	{
		GT_CHECK(!X.Big.empty() && !X.Label.empty() && X.Big.size() <= 18 && X.Label.size() <= 24);   // short, so the card never needs a second line
		if (X.Big == "1,284" && X.Label == "KM FLOWN") { bKm = true; }
		if (X.Big == "WAIMEA \"CANYON\"" && X.Label == "MOST POPULAR PLACE") { bPlace = true; }
		if (X.Big == "2 PM" && X.Label == "BUSIEST HOUR") { bHour = true; }
		if (X.Big == "MACH 4.4") { bMach = true; }
	}
	GT_CHECK(bKm && bPlace && bHour && bMach);
	GT_CHECK(GTArcade::Thousands(0) == "0" && GTArcade::Thousands(999) == "999" && GTArcade::Thousands(1000) == "1,000" && GTArcade::Thousands(12345678) == "12,345,678");
	GT_CHECK(GTArcade::HourText(0) == "12 AM" && GTArcade::HourText(12) == "12 PM" && GTArcade::HourText(23) == "11 PM");
}

GT_TEST(arcade_fun_fact_clock_shows_a_card_every_interval_for_its_duration_and_rotates)
{
	GTArcade::FFunFactClock C;
	GT_CHECK(C.Update(0.0, true, 7, 10.0, 100.0, 10.0) == -1);
	GT_CHECK(C.Update(9.9, true, 7, 10.0, 100.0, 10.0) == -1);
	GT_CHECK(C.Update(10.0, true, 7, 10.0, 100.0, 10.0) == 0);
	GT_CHECK(C.Update(19.9, true, 7, 10.0, 100.0, 10.0) == 0);
	GT_CHECK(C.Update(20.0, true, 7, 10.0, 100.0, 10.0) == -1);
	GT_CHECK(C.Update(119.9, true, 7, 10.0, 100.0, 10.0) == -1);
	GT_CHECK(C.Update(120.0, true, 7, 10.0, 100.0, 10.0) == 1);   // the next fact
	GT_CHECK(C.Update(131.0, true, 7, 10.0, 100.0, 10.0) == -1);
	GT_CHECK(C.Update(135.0, false, 7, 10.0, 100.0, 10.0) == -1);   // off the Wall: nothing, and the countdown restarts
	GT_CHECK(C.Update(136.0, true, 7, 10.0, 100.0, 10.0) == -1);
	GT_CHECK(C.Update(146.0, true, 7, 10.0, 100.0, 10.0) == 2);
	GT_CHECK(C.Update(300.0, true, 0, 10.0, 100.0, 10.0) == -1);   // no facts, no card
	GT_CHECK(GTArcade::kFunFactIntervalSeconds >= 120.0 && GTArcade::kFunFactShowSeconds >= 8.0 && GTArcade::kFunFactShowSeconds <= 12.0);
}

GT_TEST(arcade_stats_earth_laps)
{
	GT_CHECK(std::abs(GTArcade::EarthLaps(40075.0) - 1.0) < 1e-9);
}

GT_TEST(arcade_stats_upload_payload_has_the_agreed_shape_and_no_personal_data)
{
	GTArcade::FGTArcadeStats A = GTASSample();
	std::map<std::string, GTArcade::FDaily> Daily;
	Daily["2026-12-07"].FlightSeconds = 100.0; Daily["2026-12-07"].Km = 12.5; Daily["2026-12-07"].Tiles = 900; Daily["2026-12-07"].Sessions = 2;
	const std::string P = GTArcade::BuildUploadPayload("arcade", "3f2a9c", "1.2", "2026-12-08T10:00:00Z", A.S, Daily);
	for (const char* Want : {"\"product\":\"arcade\"", "\"machineId\":\"3f2a9c\"", "\"version\":\"1.2\"", "\"sentAtUtc\":\"2026-12-08T10:00:00Z\"", "\"totals\":{", "\"tiles\":2500000", "\"perKey\":{",
		"\"location\":{", "\"hour\":{\"14\":2,\"9\":1}", "\"daily\":[{\"date\":\"2026-12-07\"", "\"sessions\":2}]}"})
	{
		GT_CHECK(P.find(Want) != std::string::npos);
	}
	GT_CHECK(P.find("initials") == std::string::npos && P.find("score") == std::string::npos && P.find("host") == std::string::npos);
	GT_CHECK(P.front() == '{' && P.back() == '}');
	// Escaping keeps the body valid JSON for an odd place name.
	GT_CHECK(P.find("\"Waimea \\\"Canyon\\\"\":2") != std::string::npos);
}

GT_TEST(arcade_stats_upload_payload_caps_the_daily_rows_to_the_newest)
{
	std::map<std::string, GTArcade::FDaily> Daily;
	for (int I = 0; I < 500; ++I) { char D[16]; std::snprintf(D, sizeof(D), "2026-%02d-%02d", 1 + I / 28, 1 + I % 28); Daily[D].Km = 1.0; }
	const std::string P = GTArcade::BuildUploadPayload("booth", "m", "v", "t", GTArcade::FStats(), Daily);
	size_t Rows = 0;
	for (size_t At = P.find("\"date\""); At != std::string::npos; At = P.find("\"date\"", At + 1)) { ++Rows; }
	GT_CHECK(Rows == GTArcade::kStatsUploadDailyRows);
	GT_CHECK(P.find("\"date\":\"2026-01-01\"") == std::string::npos);   // the oldest went
}

GT_TEST(arcade_stats_upload_key_and_timing_rules)
{
	GT_CHECK(GTArcade::TrimKey("  abc123  \r\nsecond line\n") == "abc123");
	GT_CHECK(GTArcade::TrimKey("\n\n").empty() && GTArcade::TrimKey("").empty());
	GT_CHECK(!GTArcade::UploadDue(10.0, 0.0, false, true));          // not before the first delay
	GT_CHECK(GTArcade::UploadDue(121.0, 0.0, false, true));
	GT_CHECK(!GTArcade::UploadDue(5000.0, 0.0, false, false));       // nothing new: nothing sent
	GT_CHECK(!GTArcade::UploadDue(1000.0, 0.0, true, true));         // less than 30 minutes since the last attempt
	GT_CHECK(GTArcade::UploadDue(1800.0, 0.0, true, true));
	GT_CHECK(std::string(GTArcade::kStatsDefaultUrl) == "https://terrainrun-insights.netlify.app/api/stats");
}
