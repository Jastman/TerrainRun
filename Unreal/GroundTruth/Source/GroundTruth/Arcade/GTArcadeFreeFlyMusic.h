#pragma once

// TERRAIN RUN ARCADE Free Fly music (Jake, 2026-12-14): every Free Fly place plays its own track, chosen to suit the place (all CC0, see Content/GroundTruthData/Audio/LICENSES.md).
// Plain C++, no Unreal types, tested in GroundTruthTests/Test_ArcadeFreeFlyMusic.cpp. The audio subsystem (Audio/GTAudioSubsystem.cpp) crossfades the menu bed into the place's
// track at the Drop (the loading dive), loops it for the whole flight and ducks it with the rest of the music. The files live in Content/GroundTruthData/Audio/music/freefly/
// (music is outside git, bundled by the release's tokens/music zip). Ogg Vorbis, stereo 44.1 kHz, -16 LUFS, 50 to 80 s, the loop seam blended over kFreeFlyLoopFadeSeconds.

#include <cstring>

namespace GTArcade
{
	inline constexpr float kFreeFlyTrackGain = 0.45f;          // the mission beds' level (audio.json: 0.4 to 0.55); the tracks are all normalised alike
	inline constexpr float kFreeFlyLoopFadeSeconds = 4.0f;     // the tail is blended into the head over this long (the tracks are trimmed, not made as loops)

	struct FFreeFlyTrack
	{
		const char* PlaceId;   // GTArcade::Location(i).Id
		const char* File;      // relative to Content/GroundTruthData/Audio
	};

	inline constexpr int kFreeFlyTrackCount = 17;

	inline const FFreeFlyTrack& FreeFlyTrack(int Index)
	{
		static const FFreeFlyTrack Table[kFreeFlyTrackCount] = {
			{"grand_canyon",   "music/freefly/grand_canyon.ogg"},    // Spaghetti Western: American guitar
			{"philadelphia",   "music/freefly/philadelphia.ogg"},    // Jazz Slower
			{"new_york",       "music/freefly/new_york.ogg"},        // Midnight Cruiser: night-city jazz
			{"machu_picchu",   "music/freefly/machu_picchu.ogg"},    // Slow Pipes
			{"fitz_roy",       "music/freefly/fitz_roy.ogg"},        // Faraway
			{"rio",            "music/freefly/rio.ogg"},             // Bossa Town
			{"iceland",        "music/freefly/iceland.ogg"},         // Snowfall
			{"aurlandsfjord",  "music/freefly/aurlandsfjord.ogg"},   // Medieval: Exploration
			{"matterhorn",     "music/freefly/matterhorn.ogg"},      // Blue Meadow In Green Sky: pastoral flutes
			{"table_mountain", "music/freefly/table_mountain.ogg"},  // Jungle Simple Style 1
			{"dubai",          "music/freefly/dubai.ogg"},           // Arabian style
			{"everest",        "music/freefly/everest.ogg"},         // Temple of Harmony
			{"hong_kong",      "music/freefly/hong_kong.ogg"},       // Asian oriental
			{"fuji",           "music/freefly/fuji.ogg"},            // Koto
			{"milford_sound",  "music/freefly/milford_sound.ogg"},   // Beautiful Forest: neutral orchestral ambient
			{"waimea",         "music/freefly/waimea.ogg"},          // Vintage Hawaii
			{"yosemite",       "music/freefly/yosemite.ogg"},        // Apple Cider: acoustic guitar
		};
		return Table[Index < 0 ? 0 : (Index >= kFreeFlyTrackCount ? kFreeFlyTrackCount - 1 : Index)];
	}

	/** The track for a place id ("matterhorn"), or nullptr when the place has none. */
	inline const FFreeFlyTrack* FindFreeFlyTrack(const char* PlaceId)
	{
		if (!PlaceId) { return nullptr; }
		for (int I = 0; I < kFreeFlyTrackCount; ++I) { if (std::strcmp(FreeFlyTrack(I).PlaceId, PlaceId) == 0) { return &FreeFlyTrack(I); } }
		return nullptr;
	}

	/** Free Fly plays the place's track from the Drop (the loading dive) on, once it is decoded; before that the menu bed plays on. */
	inline bool FreeFlyTrackWanted(bool bFreeFly, bool bDropOrLater) { return bFreeFly && bDropOrLater; }
}
