#pragma once

// TERRAIN RUN ARCADE Free Fly loading screen: the playful lines that rotate under the bar (Arcade/GTArcadeLoadingLines.h, tested in
// GroundTruthTests/Test_ArcadeLoadingLines.cpp). Plain C++, no Unreal types. The lines are decoration only: the status words and the percentage
// above the bar stay the real ones. The order is deterministic (the same place always shows the same lines in the same order).

#include <cstring>

namespace GTArcade
{
	inline constexpr double kLoadingLineSeconds = 2.5;   // each line holds this long
	inline constexpr int kLoadingLinePoolSize = 20;

	inline const char* LoadingLinePool(int Index)
	{
		static const char* const Pool[kLoadingLinePoolSize] = {
			"Convincing 3D tiles to stand still",
			"Unfolding the planet",
			"Asking the satellites nicely",
			"Teaching the mountains to render",
			"Polishing every last pixel of ground",
			"Aligning the ellipsoid",
			"Counting contour lines",
			"Rolling out the world's biggest map",
			"Checking which way is north",
			"Warming up the globe",
			"Straightening the horizon",
			"Dusting off the valleys",
			"Tuning the sun to local time",
			"Measuring the height of everything",
			"Stitching tiles at the seams",
			"Chasing a few stray clouds away",
			"Tightening the terrain mesh",
			"Fact-checking the coastline",
			"Pressurizing the cockpit",
			"Buckling up for geodesy",
		};
		return Pool[((Index % kLoadingLinePoolSize) + kLoadingLinePoolSize) % kLoadingLinePoolSize];
	}

	/** One line about this place, or nullptr when the place has none (the pool still fills every slot). */
	inline const char* LoadingLinePlace(const char* PlaceId)
	{
		struct FEntry { const char* Id; const char* Line; };
		static const FEntry Table[] = {
			{"grand_canyon", "Excavating a mile of canyon"},
			{"new_york", "Counting the skyscrapers"},
			{"machu_picchu", "Climbing the terraces"},
			{"fitz_roy", "Waiting for the Patagonian wind"},
			{"rio", "Finding the sugarloaf"},
			{"iceland", "Heating the geysers"},
			{"aurlandsfjord", "Filling the fjord"},
			{"matterhorn", "Sharpening the Matterhorn"},
			{"table_mountain", "Spreading the tablecloth"},
			{"dubai", "Stacking up the tallest tower"},
			{"everest", "Thinning the air"},
			{"hong_kong", "Switching on the harbour lights"},
			{"fuji", "Dusting Fuji with snow"},
			{"milford_sound", "Waking the waterfalls"},
			{"waimea", "Painting the canyon red"},
			{"yosemite", "Polishing the granite"},
			{"philadelphia", "Ringing the Liberty Bell"},
		};
		if (!PlaceId) { return nullptr; }
		for (const FEntry& E : Table) { if (std::strcmp(E.Id, PlaceId) == 0) { return E.Line; } }
		return nullptr;
	}

	/** A stable start offset into the pool for a place id (FNV-1a), so two places do not open with the same words. */
	inline int LoadingLineOffset(const char* PlaceId)
	{
		unsigned H = 2166136261u;
		for (const char* P = PlaceId ? PlaceId : ""; *P; ++P) { H = (H ^ static_cast<unsigned char>(*P)) * 16777619u; }
		return static_cast<int>(H % kLoadingLinePoolSize);
	}

	/** Which line slot is showing after this many seconds of loading (never negative). */
	inline int LoadingLineSlot(double ElapsedSeconds)
	{
		return ElapsedSeconds <= 0.0 ? 0 : static_cast<int>(ElapsedSeconds / kLoadingLineSeconds);
	}

	/** 0..1 through the current line's hold, for the fade. */
	inline double LoadingLinePhase(double ElapsedSeconds)
	{
		if (ElapsedSeconds <= 0.0) { return 0.0; }
		const double S = ElapsedSeconds / kLoadingLineSeconds;
		return S - static_cast<double>(static_cast<int>(S));
	}

	/** The line for a slot: slot 0 is the place's own line (when it has one), then the pool in a fixed stride-7 walk (7 is coprime with 20, so a full lap shows every line once). */
	inline const char* LoadingLineFor(const char* PlaceId, int Slot)
	{
		if (Slot < 0) { Slot = 0; }
		const char* Place = LoadingLinePlace(PlaceId);
		if (Place)
		{
			if (Slot == 0) { return Place; }
			--Slot;
		}
		return LoadingLinePool(LoadingLineOffset(PlaceId) + 7 * Slot);
	}
}
