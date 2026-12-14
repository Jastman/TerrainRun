#pragma once

// Ground Truth UI (WS6, gt-ui): the Cesium and Bentley Systems logos, loaded at run time from the unmodified brand files copied to
// Content/GroundTruthData/UI/Brand (copies of Docs/GroundTruth/brand/*.png; docs/GroundTruth/brand/README.md says which to use
// where). Reversed variants on the dark booth screens. The files are never recoloured, stretched, outlined or shadowed: the only
// processing is an area-average reduction in memory so a 2000 px wordmark drawn 300 px wide does not shimmer.
//
// Where they go (storyboard, brand README): the Wall (top left) and What you just saw (bottom right), clear of the bottom strip
// that Cesium for Unreal uses for the data credits (Google's must stay visible; no other logo may overlap them).

#include "CoreMinimal.h"
#include "Brushes/SlateDynamicImageBrush.h"

struct FGTUILogo
{
	TSharedPtr<FSlateDynamicImageBrush> Brush;
	/** Width over height of the original artwork. */
	float Aspect = 1.0f;
	bool IsValid() const { return Brush.IsValid() && Aspect > 0.0f; }
};

/** A per-mission Sentinel-2 basemap baked once by Tools/radar_floor/bake_basemap.py (Content/GroundTruthData/UI/Maps/<mission_id>.png + .json).
 *  Drawn dimmed under the HUD minimap and the Debrief map at its ENU rectangle; with none, the maps keep the vector-only look. */
struct FGTUIBasemap
{
	FString MissionId;
	TSharedPtr<FSlateDynamicImageBrush> Brush;
	double MinEastM = 0.0, MaxEastM = 0.0, MinNorthM = 0.0, MaxNorthM = 0.0;
	/** Short on-map credit (sidecar "map_credit") and the full imagery credit for the footer (sidecar "attribution"). */
	FString Credit;
	FString CreditFull;
	bool IsValid() const { return Brush.IsValid() && MaxEastM > MinEastM && MaxNorthM > MinNorthM; }
};

class FGTUILogos
{
public:
	/** Load the files that exist. Needs the Slate renderer (not a commandlet). Returns the number loaded. Safe to call twice. */
	int32 Load();
	/** Release the GPU resources (before Slate shuts down). */
	void Release();

	/** Colour icon with white wordmark: the default on dark. */
	FGTUILogo CesiumReversed;
	/** White wordmark: the only Bentley option on dark. */
	FGTUILogo BentleyWhite;
	/** All white: for busy backgrounds where the colour icon will not read. Loaded but not used by a screen yet. */
	FGTUILogo CesiumWhite;
	/** Full-frame Wall (welcome) backdrop from Content/GroundTruthData/UI/Hero/wall-hero.jpg: the HALCYON hero render, jet on the right so the headline sits on open terrain. Optional: with none, the Wall shows the live flythrough as before. */
	FGTUILogo WallHero;
	/** New key art (Content/GroundTruthData/UI/Splash/terrain_run_key_art_4k.jpg, ArtSource/KeyArt): the Wall's still and fallback, the Wall's title card over the loop movie, and the loading screen's picture when a mission has no still of its own. Optional: without it WallHero is used as before. */
	FGTUILogo KeyArt;
	/** The Wall loop movie's current frame (UI/GTWallMovie.h), set by FGTUIHost every tick; null when no movie is playing, and the Wall then draws WallHero. */
	const FSlateBrush* WallMovieBrush = nullptr;
	float WallMovieAspect = 16.0f / 9.0f;
	float WallMovieSeconds = 0.0f;       // playback position in the current pass of the loop movie
	float WallMovieLoopSeconds = 0.0f;   // the movie's length, 0 when unknown
	/** ARCADE loading cutscene (UI/GTUIHost.cpp, Arcade/GTArcadeLoadingClip.h): the current frame of the clip that plays instead of the loading bar, its aspect and how visible it is (0..1, eased). Null / 0 when there is none. */
	const FSlateBrush* LoadingClipBrush = nullptr;
	float LoadingClipAspect = 16.0f / 9.0f;
	float LoadingClipAlpha = 0.0f;
	bool bLoadingClipSkipHint = false;

	/** Per-mission loading backdrops: Content/GroundTruthData/UI/Loading/<mission_id>.png (or .jpg), a still of the Cesium terrain the player is about to fly, rendered by
	 *  the -GTLoadingStill capture mode (Look/GTLoadingStillSubsystem.h). Optional: a mission without one loads over the hero render. */
	TMap<FString, FGTUILogo> LoadingStills;
	/** Aircraft portraits for the Choose screen: Content/GroundTruthData/UI/Aircraft/<NAME>.png (LANTERN, PETREL, HALCYON, MOTH), cut-outs with an alpha channel made by
	 *  Tools/aircraft_portraits from the -GTAircraftShowcase renders. Optional: without one the card draws the aircraft's icon large instead. */
	TMap<FString, FGTUILogo> AircraftImages;
	// [Gemini GEM-R2] Proper Xbox Series button icons (Content/GroundTruthData/UI/Icons/Xbox/{A,B,X,Y,LB,RB,LT,RT}.png) for Target Acquisition.
	TMap<FString, FGTUILogo> XboxIcons;
	// [Gemini GEM-R2] 4 illustrated pre-mission briefing cards (Content/GroundTruthData/UI/Brief/{brief_gates,brief_terrain,brief_clock,brief_scan}.jpg).
	TMap<FString, FGTUILogo> BriefCards;
	/** ARCADE mode cards (Content/GroundTruthData/UI/Modes/{mode_single,mode_versus,mode_freefly}.jpg): in-game renders (the HALCYON hero render; HALCYON and PETREL over their Cesium terrain stills for the
	 *  split screen; LANTERN over Zion) composed with ffmpeg, no hand-drawn art. Optional: a card without its file draws a plain gradient and the aircraft icon. */
	TMap<FString, FGTUILogo> ModeCards;
	const FGTUILogo* FindModeCard(const FString& Key) const
	{
		const FGTUILogo* Found = ModeCards.Find(Key);
		return (Found && Found->IsValid()) ? Found : nullptr;
	}
	/** ARCADE aircraft select (UI/GTUIScreensArcade.cpp): the hangar pictures, Content/GroundTruthData/UI/Hangar/<art key>.jpg and <art key>_locked.jpg, keyed by the lower-case file
	 *  name (Arcade/GTArcadeFreeFly.h names the keys; Tools/hangar_art renders them). Optional: a roster row without its picture draws the aircraft's line icon. */
	TMap<FString, FGTUILogo> HangarArt;
	const FGTUILogo* FindHangarArt(const FString& Key) const
	{
		const FGTUILogo* Found = HangarArt.Find(Key);
		return (Found && Found->IsValid()) ? Found : nullptr;
	}
	const FGTUILogo* FindAircraftImage(const FString& UpperName) const
	{
		const FGTUILogo* Found = AircraftImages.Find(UpperName);
		return (Found && Found->IsValid()) ? Found : nullptr;
	}
	const FGTUILogo* FindLoadingStill(const FString& MissionId) const
	{
		const FGTUILogo* Found = LoadingStills.Find(MissionId);
		return (Found && Found->IsValid()) ? Found : nullptr;
	}
	const FGTUILogo* FindXboxIcon(const FString& UpperKey) const
	{
		const FGTUILogo* Found = XboxIcons.Find(UpperKey);
		return (Found && Found->IsValid()) ? Found : nullptr;
	}
	const FGTUILogo* FindBriefCard(const FString& Key) const
	{
		const FGTUILogo* Found = BriefCards.Find(Key);
		return (Found && Found->IsValid()) ? Found : nullptr;
	}

	/** Baked mission basemaps (all of UI/Maps, loaded with the logos). */
	TArray<FGTUIBasemap> Basemaps;
	const FGTUIBasemap* FindBasemap(const FString& MissionId) const
	{
		for (const FGTUIBasemap& B : Basemaps) { if (B.MissionId == MissionId && B.IsValid()) { return &B; } }
		return nullptr;
	}

	bool bLoaded = false;

private:
	int32 LoadBasemaps();
	int32 LoadLoadingStills();
	int32 LoadAircraftImages();
	int32 LoadXboxIcons();
	int32 LoadBriefCards();
	int32 LoadModeCards();
	int32 LoadHangarArt();
	bool LoadOne(const TCHAR* FileName, const TCHAR* ResourceName, int32 MaxWidth, FGTUILogo& Out, const TCHAR* SubDir = TEXT("Brand")) const;
};
