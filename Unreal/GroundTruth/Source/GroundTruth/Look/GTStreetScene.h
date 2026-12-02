// Glass Canyon (real_lantern_manhattan) street scene, 2026-11-30: the East River water surface, the clean street-level ground (painted from
// OpenStreetMap, with Cesium World Terrain clipped out under it) and instanced street props (cars, trees, lamps, signals). Picture only: nothing
// collides; flight, radar floor and collision read the baked rasters. Assets come from Scripts/look_street_scene.py (/Game/GroundTruth/StreetScene,
// always cooked), data from Content/GroundTruthData/{RiverWater,StreetScene,StreetProps} (staged as plain files). Every piece is optional: a
// missing asset or file only skips that piece with a log line. -GTNoStreetScene skips all of it.
#pragma once

#include "CoreMinimal.h"

class AActor;
class ACesium3DTileset;
class ACesiumGeoreference;
class UWorld;

struct FGTStreetSceneResult
{
	TArray<TWeakObjectPtr<AActor>> Actors;           // spawned actors (water, ground, props, clip polygons)
	TWeakObjectPtr<class UActorComponent> TerrainClip; // the polygon raster overlay added to the terrain tileset
	int32 PropInstances = 0;
	int32 GroundMeshes = 0;
	bool bWater = false;
};

/** Spawn the scene anchored at the mission's ENU origin (AnchorLon/Lat/Height, the same anchor as the hero mesh). Terrain may be null (no clip). */
FGTStreetSceneResult GTSpawnStreetScene(UWorld& World, ACesiumGeoreference* Geo, ACesium3DTileset* Terrain, const FString& MissionId,
	double AnchorLon, double AnchorLat, double AnchorHeight);

/** Destroy what GTSpawnStreetScene made (and remove the terrain clip). */
void GTClearStreetScene(FGTStreetSceneResult& Scene);
