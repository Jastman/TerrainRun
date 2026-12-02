// Ground Truth - see GTMissionScenery.h.

#include "Look/GTMissionScenery.h"

#include "Cesium3DTileset.h"
#include "CesiumGeoreference.h"
#include "CesiumGlobeAnchorComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GroundTruth.h"
#include "Materials/MaterialInterface.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace
{
	constexpr int64 CesiumWorldTerrainAssetId = 1;
	constexpr int64 OsmBuildingsAssetId = 96188;
	constexpr int64 GooglePhotorealisticAssetId = 2275207;

	/** The mission's entry in Config/mission_scenery.json, or null (no file, no entry, or a file that is not JSON). */
	TSharedPtr<FJsonObject> ReadEntry(const FString& MissionId)
	{
		const FString Path = FPaths::Combine(FPaths::ProjectConfigDir(), TEXT("mission_scenery.json"));
		FString Text;
		if (!FFileHelper::LoadFileToString(Text, *Path)) { return nullptr; }
		TSharedPtr<FJsonObject> Root;
		if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Root) || !Root.IsValid())
		{
			UE_LOG(LogGroundTruth, Warning, TEXT("GTSCENERY %s is not valid JSON; no building layers."), *Path);
			return nullptr;
		}
		const TSharedPtr<FJsonObject>* Missions = nullptr;
		if (!Root->TryGetObjectField(TEXT("missions"), Missions) || !Missions) { return nullptr; }
		const TSharedPtr<FJsonObject>* Entry = nullptr;
		if (!(*Missions)->TryGetObjectField(MissionId, Entry) || !Entry) { return nullptr; }
		return *Entry;
	}

	double NumberOr(const TSharedPtr<FJsonObject>& Object, const TCHAR* Key, double Default)
	{
		double Value = Default;
		if (Object.IsValid()) { Object->TryGetNumberField(Key, Value); }
		return Value;
	}

	TSharedPtr<FJsonObject> ObjectOrNull(const TSharedPtr<FJsonObject>& Object, const TCHAR* Key)
	{
		const TSharedPtr<FJsonObject>* Out = nullptr;
		if (Object.IsValid() && Object->TryGetObjectField(Key, Out) && Out) { return *Out; }
		return nullptr;
	}

	bool HasTag(const AActor* Actor, const TCHAR* Tag) { return Actor && Actor->Tags.Contains(FName(Tag)); }
}

bool UGTMissionScenery::ShouldCreateSubsystem(UObject* Outer) const
{
	const UWorld* World = Cast<UWorld>(Outer);
	return Super::ShouldCreateSubsystem(Outer) && World && World->IsGameWorld() && !IsRunningCommandlet()
		&& !FParse::Param(FCommandLine::Get(), TEXT("GTNoScenery"))
		&& !FParse::Param(FCommandLine::Get(), TEXT("GTLookCheck"))     // the look check and the wow review place their own tilesets
		&& !FParse::Param(FCommandLine::Get(), TEXT("GTWowReview"));
}

bool UGTMissionScenery::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

void UGTMissionScenery::Deinitialize()
{
	ClearLayers();
	Super::Deinitialize();
}

void UGTMissionScenery::ClearLayers()
{
	for (const TWeakObjectPtr<AActor>& Layer : Layers)
	{
		if (AActor* Actor = Layer.Get()) { Actor->Destroy(); }
	}
	Layers.Reset();
	for (const TWeakObjectPtr<ACesium3DTileset>& Hidden : HiddenTerrain)
	{
		if (ACesium3DTileset* Terrain = Hidden.Get()) { Terrain->SetActorHiddenInGame(false); }
	}
	HiddenTerrain.Reset();
}

ACesium3DTileset* UGTMissionScenery::FindWorldTerrain() const
{
	UWorld* World = GetWorld();
	if (!World) { return nullptr; }
	for (TActorIterator<ACesium3DTileset> It(World); It; ++It)
	{
		ACesium3DTileset* Tileset = *It;
		if (Tileset->GetTilesetSource() == ETilesetSource::FromCesiumIon && Tileset->GetIonAssetID() == CesiumWorldTerrainAssetId
			&& !HasTag(Tileset, TEXT("gt:brief-holo")) && !HasTag(Tileset, TEXT("gt:scenery")))
		{
			return Tileset;
		}
	}
	return nullptr;
}

ACesium3DTileset* UGTMissionScenery::SpawnTileset(const TCHAR* Label, int64 AssetId, ACesium3DTileset& Terrain, UMaterialInterface* Material, double MaxSse, int64 CacheMb, const TCHAR* Tag)
{
	UWorld* World = GetWorld();
	ACesium3DTileset* Tileset = World ? World->SpawnActorDeferred<ACesium3DTileset>(ACesium3DTileset::StaticClass(), FTransform::Identity, nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn) : nullptr;
	if (!Tileset)
	{
		UE_LOG(LogGroundTruth, Warning, TEXT("GTSCENERY %s: the tileset actor could not be spawned."), Label);
		return nullptr;
	}
	Tileset->Tags.Add(FName(Tag));
	Tileset->Tags.Add(FName(TEXT("gt:picture-only")));
	Tileset->Tags.Add(FName(TEXT("gt:scenery")));
	// Same ion server, token and georeference as the map's own Cesium World Terrain (the packaged game puts the token in memory at start; it is never read here).
	Tileset->SetTilesetSource(ETilesetSource::FromCesiumIon);
	Tileset->SetIonAssetID(AssetId);
	Tileset->SetIonAccessToken(Terrain.GetIonAccessToken());
	Tileset->SetCesiumIonServer(Terrain.GetCesiumIonServer());
	Tileset->SetGeoreference(TSoftObjectPtr<ACesiumGeoreference>(Terrain.ResolveGeoreference()));
	if (Material) { Tileset->SetMaterial(Material); }
	// Picture only: no physics meshes (nothing flies against it), the credits of the layer on screen.
	Tileset->SetCreatePhysicsMeshes(false);
	Tileset->SetMaximumScreenSpaceError(MaxSse);
	Tileset->MaximumCachedBytes = CacheMb * 1024 * 1024;
	Tileset->ShowCreditsOnScreen = true;
	Tileset->FinishSpawning(FTransform::Identity);
	UE_LOG(LogGroundTruth, Display, TEXT("GTSCENERY %s: ion asset %lld, screen-space error %.1f, cache %lld MB, material %s."), Label, AssetId, MaxSse, CacheMb, Material ? *Material->GetName() : TEXT("(the plugin's own)"));
	return Tileset;
}

AActor* UGTMissionScenery::SpawnHero(const TSharedPtr<FJsonObject>& Hero, ACesium3DTileset& Terrain)
{
	FString MeshPath, MaterialPath;
	Hero->TryGetStringField(TEXT("mesh"), MeshPath);
	Hero->TryGetStringField(TEXT("material"), MaterialPath);
	UStaticMesh* Mesh = MeshPath.IsEmpty() ? nullptr : LoadObject<UStaticMesh>(nullptr, *MeshPath);
	if (!Mesh)
	{
		UE_LOG(LogGroundTruth, Warning, TEXT("GTSCENERY hero mesh '%s' not found (is the map that references it in the cook list?); no hero."), *MeshPath);
		return nullptr;
	}
	UMaterialInterface* Material = MaterialPath.IsEmpty() ? nullptr : LoadObject<UMaterialInterface>(nullptr, *MaterialPath);
	if (!MaterialPath.IsEmpty() && !Material) { UE_LOG(LogGroundTruth, Warning, TEXT("GTSCENERY hero material '%s' not found; the mesh keeps its own."), *MaterialPath); }
	UWorld* World = GetWorld();
	AStaticMeshActor* Actor = World ? World->SpawnActorDeferred<AStaticMeshActor>(AStaticMeshActor::StaticClass(), FTransform::Identity, nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn) : nullptr;
	if (!Actor) { return nullptr; }
	UStaticMeshComponent* Component = Actor->GetStaticMeshComponent();
	Component->SetMobility(EComponentMobility::Movable);
	Component->SetStaticMesh(Mesh);
	if (Material) { Component->SetMaterial(0, Material); }
	Component->SetCollisionEnabled(ECollisionEnabled::NoCollision);   // picture only: the flight reads the baked raster
	Component->SetGenerateOverlapEvents(false);
	Actor->Tags.Add(FName(TEXT("gt:hero")));
	Actor->Tags.Add(FName(TEXT("gt:picture-only")));
	Actor->Tags.Add(FName(TEXT("gt:scenery")));
	Actor->FinishSpawning(FTransform::Identity);
	// The mesh is authored in the east-north-up frame of the floor anchor: a globe anchor puts it at that longitude, latitude and height and snaps it east-south-up, like
	// Scripts/look_osm.py does in the editor.
	UCesiumGlobeAnchorComponent* Anchor = NewObject<UCesiumGlobeAnchorComponent>(Actor, TEXT("GlobeAnchor"));
	Actor->AddInstanceComponent(Anchor);
	Anchor->SetGeoreference(TSoftObjectPtr<ACesiumGeoreference>(Terrain.ResolveGeoreference()));
	Anchor->RegisterComponent();
	Anchor->MoveToLongitudeLatitudeHeight(FVector(NumberOr(Hero, TEXT("lon"), 0.0), NumberOr(Hero, TEXT("lat"), 0.0), NumberOr(Hero, TEXT("height_m"), 0.0)));
	Anchor->SnapToEastSouthUp();
	UE_LOG(LogGroundTruth, Display, TEXT("GTSCENERY hero %s at lon %.5f lat %.5f height %.2f m, material %s."), *Mesh->GetName(), NumberOr(Hero, TEXT("lon"), 0.0), NumberOr(Hero, TEXT("lat"), 0.0),
		NumberOr(Hero, TEXT("height_m"), 0.0), Material ? *Material->GetName() : TEXT("(the mesh's own)"));
	return Actor;
}

void UGTMissionScenery::ApplyMission(const FString& MissionId)
{
	UWorld* World = GetWorld();
	if (!World) { return; }
	const TSharedPtr<FJsonObject> Entry = ReadEntry(MissionId);
	FString Mode = TEXT("none");
	if (Entry.IsValid())
	{
		Entry->TryGetStringField(TEXT("buildings"), Mode);
		FString Override;
		if (FParse::Value(FCommandLine::Get(), TEXT("GTBuildings="), Override) && !Override.IsEmpty()) { Mode = Override; }
	}
	Mode = Mode.ToLower();
	if (Mode != TEXT("osm") && Mode != TEXT("google")) { Mode = TEXT("none"); }
	bool bAlive = false;
	for (const TWeakObjectPtr<AActor>& Layer : Layers) { if (Layer.IsValid()) { bAlive = true; break; } }
	if (MissionId == AppliedMission && Mode == AppliedMode && (Mode == TEXT("none") || bAlive)) { return; }

	ClearLayers();
	AppliedMission = MissionId;
	AppliedMode = TEXT("none");
	if (Mode == TEXT("none"))
	{
		UE_LOG(LogGroundTruth, Display, TEXT("GTSCENERY mission %s: no building layers."), *MissionId);
		return;
	}
	ACesium3DTileset* Terrain = FindWorldTerrain();
	if (!Terrain)
	{
		UE_LOG(LogGroundTruth, Warning, TEXT("GTSCENERY mission %s: no Cesium World Terrain tileset in the level to copy the ion server and georeference from; no building layers."), *MissionId);
		return;
	}

	if (Mode == TEXT("osm"))
	{
		const TSharedPtr<FJsonObject> Osm = ObjectOrNull(Entry, TEXT("osm"));
		FString MaterialPath;
		if (Osm.IsValid()) { Osm->TryGetStringField(TEXT("material"), MaterialPath); }
		UMaterialInterface* Material = MaterialPath.IsEmpty() ? nullptr : LoadObject<UMaterialInterface>(nullptr, *MaterialPath);
		if (!MaterialPath.IsEmpty() && !Material) { UE_LOG(LogGroundTruth, Warning, TEXT("GTSCENERY OSM material '%s' not found; the plugin's own material is used."), *MaterialPath); }
		if (ACesium3DTileset* Buildings = SpawnTileset(TEXT("Cesium OSM Buildings"), static_cast<int64>(NumberOr(Osm, TEXT("ion_asset_id"), static_cast<double>(OsmBuildingsAssetId))), *Terrain, Material,
			NumberOr(Osm, TEXT("max_sse"), 8.0), static_cast<int64>(NumberOr(Osm, TEXT("cache_mb"), 256.0)), TEXT("gt:tileset:osm-buildings-picture-only")))
		{
			Layers.Add(Buildings);
		}
		const TSharedPtr<FJsonObject> Hero = ObjectOrNull(Entry, TEXT("hero"));
		if (Hero.IsValid())
		{
			if (AActor* HeroActor = SpawnHero(Hero, *Terrain)) { Layers.Add(HeroActor); }
		}
	}
	else
	{
		const TSharedPtr<FJsonObject> Google = ObjectOrNull(Entry, TEXT("google"));
		if (ACesium3DTileset* Photoreal = SpawnTileset(TEXT("Google Photorealistic 3D Tiles"), static_cast<int64>(NumberOr(Google, TEXT("ion_asset_id"), static_cast<double>(GooglePhotorealisticAssetId))), *Terrain, nullptr,
			NumberOr(Google, TEXT("max_sse"), 8.0), static_cast<int64>(NumberOr(Google, TEXT("cache_mb"), 512.0)), TEXT("gt:tileset:google-picture-only")))
		{
			Layers.Add(Photoreal);
			bool bHideTerrain = true;
			if (Google.IsValid()) { Google->TryGetBoolField(TEXT("hide_world_terrain"), bHideTerrain); }
			if (bHideTerrain)
			{
				// The photogrammetry carries the ground too, so the Cesium World Terrain under it would z-fight with it. The Brief hologram's own clone is left alone.
				for (TActorIterator<ACesium3DTileset> It(World); It; ++It)
				{
					ACesium3DTileset* Other = *It;
					if (Other == Photoreal || Other->IsHidden() || HasTag(Other, TEXT("gt:brief-holo")) || HasTag(Other, TEXT("gt:scenery"))) { continue; }
					if (Other->GetIonAssetID() == CesiumWorldTerrainAssetId)
					{
						Other->SetActorHiddenInGame(true);
						HiddenTerrain.Add(Other);
					}
				}
			}
		}
	}
	AppliedMode = Layers.Num() > 0 ? Mode : FString(TEXT("none"));
	UE_LOG(LogGroundTruth, Display, TEXT("GTSCENERY mission %s: buildings %s, %d layer actor(s)."), *MissionId, *AppliedMode, Layers.Num());
}
