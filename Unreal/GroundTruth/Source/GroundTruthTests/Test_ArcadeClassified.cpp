// TERRAIN RUN ARCADE: the CLASSIFIED treatment of the locked ANTIPODE (Arcade/GTArcadeUnlocks.h): what is hidden, what stays readable, and that nothing of the real words is left.
#include <string>

#include "Arcade/GTArcadeUnlocks.h"
#include "GTTestHarness.h"

GT_TEST(classified_view_hides_the_locked_unlock_aircraft_but_never_its_stats)
{
	using namespace GTArcade;
	const FClassifiedView Locked = ClassifiedView("ANTIPODE", false);
	GT_CHECK(Locked.bClassified && Locked.bHideImage && Locked.bRedactName && Locked.bRedactBio);
	GT_CHECK(Locked.bShowStats);                                            // agility and speed stay readable
	const FClassifiedView Open = ClassifiedView("ANTIPODE", true);
	GT_CHECK(!Open.bClassified && !Open.bHideImage && !Open.bRedactName && !Open.bRedactBio && Open.bShowStats);
	for (const char* Other : {"PETREL", "LANTERN", "HALCYON", "WREN", ""})
	{
		const FClassifiedView V = ClassifiedView(Other, false);             // every other aircraft is never classified, locked state or not
		GT_CHECK(!V.bClassified && !V.bHideImage && !V.bRedactName && !V.bRedactBio);
	}
}

GT_TEST(classified_redaction_runs_cover_each_word_and_leave_no_letters)
{
	using namespace GTArcade;
	const auto Runs = RedactionRuns("Banks hard, never hovers");
	GT_CHECK_EQ(Runs.size(), 4);
	GT_CHECK(Runs[0].Start == 0 && Runs[0].Length == 5);
	GT_CHECK(Runs[1].Start == 6 && Runs[1].Length == 5);                    // "hard," keeps its comma inside the bar
	GT_CHECK(Runs[3].Start == 18 && Runs[3].Length == 6);
	GT_CHECK(RedactionRuns("").empty() && RedactionRuns("   ").empty());
	GT_CHECK_EQ(RedactionRuns("ANTIPODE").size(), 1);
	const std::string Hidden = RedactedText("ANTIPODE jet 2");
	GT_CHECK(Hidden == "######## ### #");
	GT_CHECK(Hidden.find('A') == std::string::npos && Hidden.find("jet") == std::string::npos);
}

GT_TEST(locked_unlock_lines_state_the_requirement)
{
	using namespace GTArcade;
	const std::string Short = kLockedLineShort, Full = kLockedLineFull;
	GT_CHECK(Short.rfind("LOCKED:", 0) == 0 && Full.rfind("LOCKED:", 0) == 0);
	GT_CHECK(Full.find("GATES") != std::string::npos && Full.find("PAR") != std::string::npos && Full.find("SCAN") != std::string::npos);
	GT_CHECK(std::string(kClassifiedStamp) == "CLASSIFIED" && std::string(kNewAircraftLine) == "NEW AIRCRAFT UNLOCKED");
}
