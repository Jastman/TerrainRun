#pragma once

// Ground Truth UI: the runtime Bing Maps basemap for the Fly minimap and the Recap/Debrief map. Fetched through Cesium ion (the ion
// Bing Aerial asset hands out the Bing key and URL; the ion token is read here at run time from env CESIUM_ION_TOKEN or
// Config/Private/cesium_ion_token.txt, kept in a local variable only, and is never logged or written). The tiles are composed into one
// image covering the mission's map extent and kept IN MEMORY for the session (no copy is written to disk: Bing terms limit caching).
// Any failure (no token, offline, ion refusing the asset) leaves the baked basemap, or none, in place: nothing here may break a run.
// Game thread only.

#include "CoreMinimal.h"

struct FGTMissionBrief;
class FGTUILogos;

class FGTBingBasemapService
{
public:
	static FGTBingBasemapService& Get();

	/** Start the fetch for this mission (once per mission id per session; a failed id is not retried). Needs the brief's geo frame. */
	void Request(const FGTMissionBrief& Mission);
	/** Move finished basemaps into the logos, in front of any baked one for the same mission. Call every frame from the UI host. */
	void Poll(FGTUILogos& Logos);

	struct FJob;

private:
	TArray<TSharedPtr<FJob>> Jobs;
	TSet<FString> Started;
};
