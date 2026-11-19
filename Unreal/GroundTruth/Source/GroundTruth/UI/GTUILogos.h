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
	bool LoadOne(const TCHAR* FileName, const TCHAR* ResourceName, int32 MaxWidth, FGTUILogo& Out) const;
};
