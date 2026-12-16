// TERRAIN RUN ARCADE: the ANTIPODE unlock that lasts for the day (Arcade/GTArcadeUnlocks.h FDayUnlock): same day, next day, a missing or corrupt file, the clock going backwards.
#include <string>
#include <vector>

#include "Arcade/GTArcadeUnlocks.h"
#include "GTTestHarness.h"

GT_TEST(day_unlock_survives_a_restart_on_the_same_day)
{
	GTArcade::FDayUnlock A;
	GT_CHECK(A.Grant("2026-12-15"));
	GT_CHECK(!A.Grant("2026-12-15"));                 // a second ACE RUN the same day changes nothing, so the file is not rewritten
	GTArcade::FDayUnlock B;
	B.Load(A.ToJson(), "2026-12-15");
	GT_CHECK(B.IsUnlocked());
	GT_CHECK(!B.Refresh("2026-12-15"));
}

GT_TEST(day_unlock_locks_again_on_the_next_day_at_start_up_and_while_running)
{
	GTArcade::FDayUnlock A;
	A.Grant("2026-12-15");
	GTArcade::FDayUnlock B;
	B.Load(A.ToJson(), "2026-12-16");
	GT_CHECK(!B.IsUnlocked());
	GT_CHECK(A.Refresh("2026-12-16"));                // a cabinet left running past midnight
	GT_CHECK(!A.IsUnlocked());
	GT_CHECK(!A.Refresh("2026-12-16"));               // only reports the change once
	GT_CHECK(A.Grant("2026-12-16"));                  // and a new ACE RUN opens it again for the new day
}

GT_TEST(day_unlock_ignores_a_missing_empty_or_corrupt_file)
{
	const char* Bad[] = {"", "garbage", "{", "{\"date\": \"2026-12-15\"}", "{\"date\": \"2026-13-40\", \"unlocked\": [\"ANTIPODE\"]}", "{\"date\": \"2026-12-15\", \"unlocked\": [\"ANTIPODE\"",
		"{\"date\": \"2026-12-15\", \"unlocked\": [\"ANTIPODE]}", "{\"date\": 5, \"unlocked\": [\"ANTIPODE\"]}", "{\"date\": \"2026-12-15\", \"unlocked\": [\"PETREL\"]}", "{\"date\": \"2026-12-15\", \"unlocked\": []}"};
	for (const char* Text : Bad)
	{
		GTArcade::FDayUnlock D;
		D.Load(Text, "2026-12-15");
		GT_CHECK(!D.IsUnlocked());
	}
	GTArcade::FDayUnlock E;
	E.Load("{\"date\": \"2026-12-15\", \"unlocked\": [\"ANTIPODE\"]}", "not a date");   // a clock that gave nothing readable never unlocks
	GT_CHECK(!E.IsUnlocked());
	GT_CHECK(!E.Grant("not a date"));
}

GT_TEST(day_unlock_locks_when_the_clock_goes_backwards)
{
	GTArcade::FDayUnlock A;
	A.Grant("2026-12-15");
	GTArcade::FDayUnlock B;
	B.Load(A.ToJson(), "2026-12-14");                 // the stored day is in the future
	GT_CHECK(!B.IsUnlocked());
	GT_CHECK(A.Refresh("2026-12-14"));                // a running game whose clock was set back
	GT_CHECK(!A.IsUnlocked());
}

GT_TEST(day_unlock_file_round_trips_and_holds_no_personal_data)
{
	std::string Date;
	std::vector<std::string> Ids;
	const std::string Json = GTArcade::DayUnlockJson("2026-12-15", {"ANTIPODE"});
	GT_CHECK(GTArcade::ParseDayUnlock(Json, Date, Ids));
	GT_CHECK(Date == "2026-12-15" && Ids.size() == 1 && Ids[0] == "ANTIPODE");
	GT_CHECK(GTArcade::IsDateString("2026-12-15") && !GTArcade::IsDateString("2026-12-1") && !GTArcade::IsDateString("20261215"));
	GTArcade::FDayUnlock None;
	GT_CHECK(None.ToJson().find("ANTIPODE") == std::string::npos);   // a locked state writes no ids
}

GT_TEST(unlock_flourish_runs_from_classified_to_revealed_to_the_small_line)
{
	using namespace GTArcade;
	GT_CHECK(FlourishReveal(0.0) == 0.0 && FlourishReveal(kFlourishWipeStart) == 0.0);
	GT_CHECK(FlourishReveal(kFlourishWipeStart + 0.5 * kFlourishWipeSeconds) > 0.4 && FlourishReveal(kFlourishWipeStart + 0.5 * kFlourishWipeSeconds) < 0.6);
	GT_CHECK(FlourishReveal(kFlourishWipeStart + kFlourishWipeSeconds + 1.0) == 1.0);
	GT_CHECK(FlourishBig(1.0) == 1.0 && FlourishBig(kFlourishHoldUntil + kFlourishSettleSeconds + 1.0) == 0.0);
}
