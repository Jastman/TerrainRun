// TERRAIN RUN ARCADE: every aircraft has a bio, under the word cap (Arcade/GTArcadeBios.h).
#include <string>

#include "Arcade/GTArcadeBios.h"
#include "Flight/GTAircraft.h"
#include "GTTestHarness.h"

GT_TEST(every_aircraft_has_a_non_empty_bio_under_the_word_cap)
{
	for (int I = 0; I < static_cast<int>(EGTAircraftId::Count); ++I)
	{
		const std::string Name = GTGetAircraftSpec(static_cast<EGTAircraftId>(I)).Name;
		const std::string_view Bio = GTArcade::BioFor(Name);
		GT_CHECK(!Bio.empty());
		GT_CHECK(GTArcade::BioWordCount(Bio) >= 12);
		GT_CHECK(GTArcade::BioWordCount(Bio) <= GTArcade::kBioMaxWords);
		GT_CHECK(Bio.size() <= 260);   // five lines of about 52 characters: it fits the panels at 1080p
	}
	GT_CHECK(GTArcade::BioFor("NOT AN AIRCRAFT").empty());
}

GT_TEST(bios_name_no_real_company_or_unit)
{
	const char* Banned[] = {"Boeing", "Lockheed", "Airbus", "DJI", "NASA", "Air Force", "Navy", "Army", "Skunk"};
	for (int I = 0; I < static_cast<int>(EGTAircraftId::Count); ++I)
	{
		const std::string Bio(GTArcade::BioFor(GTGetAircraftSpec(static_cast<EGTAircraftId>(I)).Name));
		for (const char* B : Banned) { GT_CHECK(Bio.find(B) == std::string::npos); }
	}
}
