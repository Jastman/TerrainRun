// Ground Truth - building layers for a mission, added at run time (Glass Canyon follow-up, 2026-11-29, Jake: "there's no 3D buildings in NYC, it's all flat").
//
// The packaged flow never travels to a mission's own map: every mission runs in the startup map (GT_Petrel_Waimea) and AGTGreyboxPawn::LoadMission only moves the
// georeference. The per-mission maps that Scripts/world_build_map.py writes (GT_Lantern_Manhattan_OSM, ...) are used only when one is passed on the command line, so
// whatever a mission needs in its picture besides Cesium World Terrain has to be put in the world at run time. This subsystem does that for building layers, from
// Config/mission_scenery.json (an entry per mission id):
//   "buildings": "osm"     Cesium OSM Buildings (ion 96188) with the authored facade material, plus an optional hand-built hero mesh anchored on the globe
//                          (One World Trade Center for TR-01 GLASS CANYON)
//                "google"  Google Photorealistic 3D Tiles (ion 2275207) as the PICTURE only; Cesium World Terrain is hidden while it shows
//                "none"    nothing (also every mission without an entry)
// -GTBuildings=osm|google|none overrides the file for one run (A/B captures); -GTNoScenery turns the subsystem off.
// Every layer is picture only: no physics meshes, never sampled. Flight, collision and the radar floor read the baked rasters (Docs/GroundTruth/FLIGHT.md).
// The pawn calls ApplyMission after every mission load, so the previous mission's layers go and the new one's come, and the load gate (FGTWorldPreload) waits for
// the new tilesets like for the terrain.
#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "GTMissionScenery.generated.h"

class ACesium3DTileset;
class FJsonObject;
class UMaterialInterface;

UCLASS()
class GROUNDTRUTH_API UGTMissionScenery : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void Deinitialize() override;

	/** Puts the mission's building layers in the world and takes the previous mission's out. The same mission and mode again changes nothing. */
	void ApplyMission(const FString& MissionId);

	/** "osm", "google" or "none": what the layers are now (for logs and the QA scripts). */
	const FString& GetAppliedMode() const { return AppliedMode; }

protected:
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;

private:
	void ClearLayers();
	ACesium3DTileset* FindWorldTerrain() const;
	ACesium3DTileset* SpawnTileset(const TCHAR* Label, int64 AssetId, ACesium3DTileset& Terrain, UMaterialInterface* Material, double MaxSse, int64 CacheMb, const TCHAR* Tag);
	AActor* SpawnHero(const TSharedPtr<FJsonObject>& Hero, ACesium3DTileset& Terrain);

	FString AppliedMission;
	FString AppliedMode;
	TArray<TWeakObjectPtr<AActor>> Layers;
	TArray<TWeakObjectPtr<ACesium3DTileset>> HiddenTerrain;
};
