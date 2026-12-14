// Free Fly loading screen rotating lines (Arcade/GTArcadeLoadingLines.h).
#include <set>
#include <string>

#include "Arcade/GTArcadeLoadingLines.h"
#include "Arcade/GTArcadeLocations.h"
#include "GTTestHarness.h"

GT_TEST(arcade_loading_lines_pool_is_twenty_short_distinct_lines)
{
	std::set<std::string> Seen;
	for (int I = 0; I < GTArcade::kLoadingLinePoolSize; ++I)
	{
		const std::string L = GTArcade::LoadingLinePool(I);
		GT_CHECK_MSG(!L.empty() && L.size() <= 40, "line %d is empty or too long", I);
		Seen.insert(L);
	}
	GT_CHECK(Seen.size() == static_cast<size_t>(GTArcade::kLoadingLinePoolSize));
}

GT_TEST(arcade_loading_lines_rotate_every_two_and_a_half_seconds_and_never_go_backwards)
{
	GT_CHECK(GTArcade::LoadingLineSlot(-1.0) == 0);
	GT_CHECK(GTArcade::LoadingLineSlot(0.0) == 0);
	GT_CHECK(GTArcade::LoadingLineSlot(2.49) == 0);
	GT_CHECK(GTArcade::LoadingLineSlot(2.5) == 1);
	GT_CHECK(GTArcade::LoadingLineSlot(7.6) == 3);
	int Last = 0;
	for (double T = 0.0; T < 60.0; T += 0.1) { const int S = GTArcade::LoadingLineSlot(T); GT_CHECK(S >= Last); Last = S; }
	const double P = GTArcade::LoadingLinePhase(6.25);
	GT_CHECK(P > 0.49 && P < 0.51);
}

GT_TEST(arcade_loading_lines_are_deterministic_and_a_lap_shows_no_repeat)
{
	for (int I = 0; I < GTArcade::kLocationCount; ++I)
	{
		const char* Id = GTArcade::Location(I).Id;
		GT_CHECK(std::string(GTArcade::LoadingLineFor(Id, 3)) == GTArcade::LoadingLineFor(Id, 3));
		std::set<std::string> Seen;
		const int Laps = GTArcade::kLoadingLinePoolSize + (GTArcade::LoadingLinePlace(Id) ? 1 : 0);
		for (int S = 0; S < Laps; ++S)
		{
			const char* L = GTArcade::LoadingLineFor(Id, S);
			GT_CHECK(L && *L);
			Seen.insert(L);
		}
		GT_CHECK_MSG(Seen.size() == static_cast<size_t>(Laps), "%s repeats a line inside one lap", Id);
	}
}

GT_TEST(arcade_loading_lines_every_place_has_its_own_opening_line)
{
	for (int I = 0; I < GTArcade::kLocationCount; ++I)
	{
		const char* Id = GTArcade::Location(I).Id;
		GT_CHECK_MSG(GTArcade::LoadingLinePlace(Id) != nullptr, "%s has no place line", Id);
		GT_CHECK(std::string(GTArcade::LoadingLineFor(Id, 0)) == GTArcade::LoadingLinePlace(Id));
	}
	GT_CHECK(GTArcade::LoadingLinePlace("nowhere") == nullptr);
	GT_CHECK(GTArcade::LoadingLineFor("nowhere", 0) != nullptr);
	GT_CHECK(GTArcade::LoadingLineFor(nullptr, 5) != nullptr);
}

GT_TEST(arcade_philadelphia_region_line_is_plain_pennsylvania_and_other_us_places_keep_usa)
{
	GT_CHECK(std::string(GTArcade::RegionForId("philadelphia")) == "Pennsylvania");
	GT_CHECK(std::string(GTArcade::RegionForId("grand_canyon")) == "Arizona, USA");
	GT_CHECK(std::string(GTArcade::RegionForId("yosemite")) == "California, USA");
	GT_CHECK(std::string(GTArcade::RegionForId("waimea")) == "Hawaii, USA");
	GT_CHECK(std::string(GTArcade::RegionForId("new_york")) == "New York, USA");
}
