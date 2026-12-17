#include "Greybox/GTFreeFlyObstacles.h"

#include "Cesium3DTileset.h"
#include "CesiumGeoreference.h"
#include "CollisionQueryParams.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Actor.h"
#include "GroundTruth.h"
#include "Greybox/GTGeoMapper.h"
#include "HAL/PlatformTime.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

namespace
{
	constexpr int64 GTFFCollisionTerrainAssetId = 1;         // Cesium World Terrain (ion)
	constexpr int64 GTFFCollisionBuildingsAssetId = 96188;   // Cesium OSM Buildings (ion), the missions' building layer
}

void FGTFreeFlyObstacles::Enable(UWorld* World, const FGTGeoMapper* InMapper, AActor* InIgnore, bool bBuildings)
{
	Disable();
	if (!World || !InMapper || FParse::Param(FCommandLine::Get(), TEXT("GTFreeFlyNoCollision"))) { return; }
	WorldPtr = World;
	Mapper = InMapper;
	Ignore = InIgnore;
	ACesium3DTileset* TerrainTileset = nullptr;
	for (TActorIterator<ACesium3DTileset> It(World); It; ++It)
	{
		if (It->GetTilesetSource() == ETilesetSource::FromCesiumIon && It->GetIonAssetID() == GTFFCollisionTerrainAssetId
			&& !It->Tags.Contains(FName(TEXT("gt:brief-holo"))) && !It->Tags.Contains(FName(TEXT("gt:scenery")))) { TerrainTileset = *It; break; }
	}
	if (!TerrainTileset)
	{
		UE_LOG(LogGroundTruth, Warning, TEXT("GTFFCOLLISION no Cesium World Terrain tileset in the world: Free Fly has no terrain collision."));
		return;
	}
	Terrain = TerrainTileset;
	bTerrainPhysicsWas = TerrainTileset->GetCreatePhysicsMeshes();
	bTerrainPhysicsChanged = !bTerrainPhysicsWas;
	if (bTerrainPhysicsChanged) { TerrainTileset->SetCreatePhysicsMeshes(true); }

	if (bBuildings)
	{
		ACesium3DTileset* Osm = World->SpawnActorDeferred<ACesium3DTileset>(ACesium3DTileset::StaticClass(), FTransform::Identity, nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
		if (Osm)
		{
			Osm->Tags.Add(FName(TEXT("gt:scenery")));   // the other scenery code leaves scenery-tagged tilesets alone
			Osm->Tags.Add(FName(TEXT("gt:freefly-collision")));
			Osm->SetTilesetSource(ETilesetSource::FromCesiumIon);
			Osm->SetIonAssetID(GTFFCollisionBuildingsAssetId);
			const FString Token = TerrainTileset->GetIonAccessToken();   // handed over in memory, never read from a file here and never logged
			if (!Token.IsEmpty()) { Osm->SetIonAccessToken(Token); }
			if (TerrainTileset->GetCesiumIonServer()) { Osm->SetCesiumIonServer(TerrainTileset->GetCesiumIonServer()); }
			if (ACesiumGeoreference* Geo = TerrainTileset->ResolveGeoreference()) { Osm->SetGeoreference(TSoftObjectPtr<ACesiumGeoreference>(Geo)); }
			Osm->SetCreatePhysicsMeshes(true);
			Osm->SetMaximumScreenSpaceError(16.0);
			Osm->MaximumCachedBytes = 256ll * 1024 * 1024;
			Osm->ShowCreditsOnScreen = false;
			Osm->FinishSpawning(FTransform::Identity);
			Osm->SetActorHiddenInGame(true);   // collision only: the picture is the Google tiles
			Buildings = Osm;
		}
	}
	Sweeps = 0; SweepSecondsTotal = 0.0; SweepSecondsMax = 0.0; HitsLogged = 0;
	bEnabled = true;
	UE_LOG(LogGroundTruth, Display, TEXT("GTFFCOLLISION on: Cesium World Terrain physics meshes %s, OSM Buildings (ion %lld) %s. Google Photorealistic tiles are never swept."),
		bTerrainPhysicsChanged ? TEXT("switched on (hidden tileset)") : TEXT("already on"), GTFFCollisionBuildingsAssetId, Buildings.IsValid() ? TEXT("spawned hidden with physics meshes") : TEXT("not used here"));
}

void FGTFreeFlyObstacles::Disable()
{
	if (bEnabled)
	{
		UE_LOG(LogGroundTruth, Display, TEXT("GTFFCOLLISION off: %lld sweeps, mean %.1f us, worst %.1f us."), Sweeps, Sweeps > 0 ? 1.0e6 * SweepSecondsTotal / static_cast<double>(Sweeps) : 0.0, 1.0e6 * SweepSecondsMax);
	}
	if (ACesium3DTileset* Old = Buildings.Get()) { Old->Destroy(); }
	Buildings = nullptr;
	if (ACesium3DTileset* T = Terrain.Get()) { if (bTerrainPhysicsChanged) { T->SetCreatePhysicsMeshes(bTerrainPhysicsWas); } }
	Terrain = nullptr;
	bTerrainPhysicsChanged = false;
	bEnabled = false;
	Mapper = nullptr;
}

TOptional<float> FGTFreeFlyObstacles::CopterSpawnLoadProgress() const
{
	const ACesium3DTileset* T = Terrain.Get();
	const ACesium3DTileset* B = Buildings.Get();
	if (!T || !B || T->SuspendUpdate || B->SuspendUpdate) { return {}; }
	return FMath::Min(T->GetLoadProgress(), B->GetLoadProgress());
}

bool FGTFreeFlyObstacles::IsCopterSpawnClear(const FGTVec3& Start, double Heading, double HullRadiusM, double ProbeTopM) const
{
	UWorld* World = WorldPtr.Get();
	if (!World || !Mapper || !Mapper->HasGeoreference() || CopterSpawnLoadProgress().Get(-1.0f) < 100.0f) { return false; }
	constexpr double MaxStreetClearanceM = 65.0;
	if (ProbeTopM <= Start.Z) { return false; }
	const ACesium3DTileset* T = Terrain.Get();
	const ACesium3DTileset* B = Buildings.Get();
	const FCollisionQueryParams Params(SCENE_QUERY_STAT(GTFreeFlyCopterSpawn), false, Ignore.Get());
	const FCollisionObjectQueryParams Objects(FCollisionObjectQueryParams::AllObjects);
	const FVector Above = Mapper->CoreToWorld(FGTVec3(Start.X, Start.Y, ProbeTopM));
	const FVector Below = Mapper->CoreToWorld(Start - FGTVec3(0.0, 0.0, MaxStreetClearanceM));
	TArray<FHitResult> Hits;
	World->LineTraceMultiByObjectType(Hits, Above, Below, Objects, Params);
	const FHitResult* Street = Hits.FindByPredicate([T](const FHitResult& H) { return H.GetActor() == T; });
	const double ProbeHeightAboveStartM = ProbeTopM - Start.Z;
	if (!Street || Street->Time * (ProbeHeightAboveStartM + MaxStreetClearanceM) - ProbeHeightAboveStartM < 15.0) { return false; }

	// An empty corridor only counts if nearby buildings actually have collision meshes.
	Hits.Reset();
	World->SweepMultiByObjectType(Hits, Above, Below, FQuat::Identity, Objects, FCollisionShape::MakeSphere(15000.0f), Params);
	if (!Hits.ContainsByPredicate([B](const FHitResult& H) { return H.GetActor() == B; })) { return false; }
	return GTArcade::FFCollision::CopterCorridorClear(*this, Start, Heading, HullRadiusM, ProbeTopM);
}

bool FGTFreeFlyObstacles::SegmentHit(const FGTVec3& A, const FGTVec3& B, double Radius, double& OutT, bool& bOutWall) const
{
	UWorld* World = WorldPtr.Get();
	if (!bEnabled || !World || !Mapper) { return false; }
	const double Start = FPlatformTime::Seconds();
	const FVector WA = Mapper->CoreToWorld(A);
	const FVector WB = Mapper->CoreToWorld(B);
	FCollisionQueryParams Params(SCENE_QUERY_STAT(GTFreeFlyCollision), false, Ignore.Get());
	TArray<FHitResult> Hits;
	World->SweepMultiByObjectType(Hits, WA, WB, FQuat::Identity, FCollisionObjectQueryParams(FCollisionObjectQueryParams::AllObjects), FCollisionShape::MakeSphere(static_cast<float>(Radius * 100.0)), Params);
	const ACesium3DTileset* TerrainTileset = Terrain.Get();
	const ACesium3DTileset* BuildingTileset = Buildings.Get();
	const FHitResult* Best = nullptr;
	for (const FHitResult& H : Hits)
	{
		const AActor* Owner = H.GetActor();
		if (!Owner || (Owner != TerrainTileset && Owner != BuildingTileset)) { continue; }   // only the two layers: Google, the sky, the aircraft's own parts and the rest never count
		if (!Best || H.Time < Best->Time) { Best = &H; }
	}
	bool bHit = false;
	if (Best)
	{
		OutT = FMath::Clamp(static_cast<double>(Best->Time), 0.0, 1.0);
		const FVector Up = (Mapper->CoreToWorld(A + FGTVec3(0.0, 0.0, 1.0)) - WA).GetSafeNormal();
		bOutWall = FVector::DotProduct(Best->ImpactNormal.GetSafeNormal(), Up) < 0.6;
		bHit = true;
		if (HitsLogged < 8)
		{
			++HitsLogged;
			UE_LOG(LogGroundTruth, Display, TEXT("GTFFCOLLISION hit %s at t=%.2f of a %.1f m segment (sphere %.1f m): %s."), Best->GetActor() == BuildingTileset ? TEXT("a building") : TEXT("terrain"), OutT, (B - A).Size(), Radius, bOutWall ? TEXT("side") : TEXT("surface"));
		}
	}
	if (Sweeps % 900 == 0)
	{
		UE_LOG(LogGroundTruth, Display, TEXT("GTFFCOLLISION layers: terrain tiles %.0f%% loaded, buildings %s (sweep %lld)."), TerrainTileset ? TerrainTileset->GetLoadProgress() : -1.0f, BuildingTileset ? *FString::Printf(TEXT("%.0f%% loaded"), BuildingTileset->GetLoadProgress()) : TEXT("not used"), Sweeps);
	}
	const double Spent = FPlatformTime::Seconds() - Start;
	++Sweeps; SweepSecondsTotal += Spent; if (Spent > SweepSecondsMax) { SweepSecondsMax = Spent; }
	return bHit;
}
