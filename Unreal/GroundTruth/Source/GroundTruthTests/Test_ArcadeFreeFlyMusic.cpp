// Free Fly place music (Arcade/GTArcadeFreeFlyMusic.h): a track for every place, files in the shipped music folder.
#include <fstream>
#include <set>
#include <string>

#include "Arcade/GTArcadeFreeFlyMusic.h"
#include "Arcade/GTArcadeLocations.h"
#include "GTTestHarness.h"

namespace
{
	std::string GTFMRoot()
	{
		const std::string Here = __FILE__;
		const size_t Slash = Here.find_last_of("/\\");
		return (Slash == std::string::npos ? std::string(".") : Here.substr(0, Slash)) + "/../..";   // Unreal/GroundTruth
	}
	long long GTFMSize(const std::string& Path)
	{
		std::ifstream In(Path, std::ios::binary | std::ios::ate);
		return In ? static_cast<long long>(In.tellg()) : -1;
	}
}

GT_TEST(arcade_freefly_music_every_place_has_exactly_one_track_of_its_own)
{
	GT_CHECK(GTArcade::kFreeFlyTrackCount == GTArcade::kLocationCount);
	std::set<std::string> Files;
	for (int I = 0; I < GTArcade::kLocationCount; ++I)
	{
		const char* Id = GTArcade::Location(I).Id;
		const GTArcade::FFreeFlyTrack* T = GTArcade::FindFreeFlyTrack(Id);
		GT_CHECK_MSG(T != nullptr, "%s has no music track", Id);
		if (!T) { continue; }
		GT_CHECK(std::string(T->File) == std::string("music/freefly/") + Id + ".ogg");
		GT_CHECK_MSG(Files.insert(T->File).second, "%s shares its track", Id);
	}
	GT_CHECK(GTArcade::FindFreeFlyTrack("nowhere") == nullptr && GTArcade::FindFreeFlyTrack(nullptr) == nullptr);
	for (int I = 0; I < GTArcade::kFreeFlyTrackCount; ++I) { GT_CHECK(GTArcade::FindFreeFlyTrack(GTArcade::FreeFlyTrack(I).PlaceId) != nullptr); }
}

GT_TEST(arcade_freefly_music_every_track_file_exists_in_the_shipped_music_folder_and_the_set_stays_small)
{
	// Music is outside git (bundled by the release's music zip): a checkout without the music folder skips the file checks.
	const std::string Content = GTFMRoot() + "/Content/GroundTruthData/Audio/";
	if (GTFMSize(Content + "music/rebel_base_loop.wav") < 0) { return; }
	long long Total = 0;
	for (int I = 0; I < GTArcade::kFreeFlyTrackCount; ++I)
	{
		const long long Size = GTFMSize(Content + GTArcade::FreeFlyTrack(I).File);
		GT_CHECK_MSG(Size > 100 * 1024, "%s is missing or tiny", GTArcade::FreeFlyTrack(I).File);
		GT_CHECK_MSG(Size < 6 * 1024 * 1024, "%s is over 6 MB", GTArcade::FreeFlyTrack(I).File);
		Total += Size > 0 ? Size : 0;
	}
	GT_CHECK_MSG(Total < 60ll * 1024 * 1024, "the Free Fly tracks total %lld bytes (budget 60 MB)", Total);
}

GT_TEST(arcade_freefly_music_waits_for_the_drop_and_only_plays_in_free_fly)
{
	GT_CHECK(GTArcade::FreeFlyTrackWanted(true, true));
	GT_CHECK(!GTArcade::FreeFlyTrackWanted(true, false));
	GT_CHECK(!GTArcade::FreeFlyTrackWanted(false, true));
}
