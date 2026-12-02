// See GTStreetScene.h.
#include "Look/GTStreetScene.h"

#include "Cesium3DTileset.h"
#include "CesiumCartographicPolygon.h"
#include "CesiumGeoreference.h"
#include "CesiumGlobeAnchorComponent.h"
#include "CesiumPolygonRasterOverlay.h"
#include "Components/HierarchicalInstancedStaticMeshComponent.h"
#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

DEFINE_LOG_CATEGORY_STATIC(LogGTStreet, Log, All);

namespace
{
	const TCHAR* const AssetDir = TEXT("/Game/GroundTruth/StreetScene/");

	UStaticMesh* LoadMesh(const FString& Name)
	{
		const FString Path = FString(AssetDir) + Name + TEXT(".") + Name;
		return LoadObject<UStaticMesh>(nullptr, *Path, nullptr, LOAD_NoWarn | LOAD_Quiet);
	}

	TSharedPtr<FJsonObject> ReadJson(const FString& RelPath)
	{
		const FString Path = FPaths::Combine(FPaths::ProjectContentDir(), TEXT("GroundTruthData"), RelPath);
		FString Text;
		if (!FFileHelper::LoadFileToString(Text, *Path)) { return nullptr; }
		TSharedPtr<FJsonObject> Root;
		const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Text);
		if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid()) { return nullptr; }
		return Root;
	}

	/** An actor whose root is placed by a globe anchor at the mission's ENU origin, snapped east-south-up: actor-local X = east, Y = south, Z = up, in cm.
	 *  The meshes from Tools/* (ENU metres -> glTF -> Interchange) come out in exactly that frame, as the hero mesh does. */
	template <class T>
	T* SpawnAnchored(UWorld& World, ACesiumGeoreference* Geo, double Lon, double Lat, double H, const TCHAR* Tag)
	{
		T* Actor = World.SpawnActorDeferred<T>(T::StaticClass(), FTransform::Identity, nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
		if (!Actor) { return nullptr; }
		if (!Actor->GetRootComponent())
		{
			USceneComponent* Root = NewObject<USceneComponent>(Actor, TEXT("Root"));
			Actor->SetRootComponent(Root);
			Actor->AddInstanceComponent(Root);
		}
		Actor->GetRootComponent()->SetMobility(EComponentMobility::Movable);
		Actor->Tags.Add(FName(TEXT("gt:scenery")));
		Actor->Tags.Add(FName(TEXT("gt:picture-only")));
		Actor->Tags.Add(FName(Tag));
		Actor->FinishSpawning(FTransform::Identity);
		UCesiumGlobeAnchorComponent* Anchor = NewObject<UCesiumGlobeAnchorComponent>(Actor, TEXT("GlobeAnchor"));
		Actor->AddInstanceComponent(Anchor);
		if (Geo) { Anchor->SetGeoreference(TSoftObjectPtr<ACesiumGeoreference>(Geo)); }
		Anchor->RegisterComponent();
		Anchor->MoveToLongitudeLatitudeHeight(FVector(Lon, Lat, H));
		Anchor->SnapToEastSouthUp();
		return Actor;
	}

	AStaticMeshActor* SpawnMesh(UWorld& World, ACesiumGeoreference* Geo, UStaticMesh* Mesh, double Lon, double Lat, double H, const TCHAR* Tag, bool bShadow)
	{
		AStaticMeshActor* A = SpawnAnchored<AStaticMeshActor>(World, Geo, Lon, Lat, H, Tag);
		if (!A) { return nullptr; }
		UStaticMeshComponent* C = A->GetStaticMeshComponent();
		C->SetMobility(EComponentMobility::Movable);
		C->SetStaticMesh(Mesh);
		C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		C->SetGenerateOverlapEvents(false);
		C->SetCastShadow(bShadow);
		return A;
	}

	uint32 Hash32(uint32 X)
	{
		X ^= X >> 16; X *= 0x7feb352dU; X ^= X >> 15; X *= 0x846ca68bU; X ^= X >> 16;
		return X;
	}
}

FGTStreetSceneResult GTSpawnStreetScene(UWorld& World, ACesiumGeoreference* Geo, ACesium3DTileset* Terrain, const FString& MissionId,
	double AnchorLon, double AnchorLat, double AnchorHeight)
{
	FGTStreetSceneResult R;
	if (FParse::Param(FCommandLine::Get(), TEXT("GTNoStreetScene"))) { return R; }

	// 1. East River water: SM_GT_RiverWater carries M_GT_RiverWater (Tools/river_water/gen_water.py, a curvature-following grid at -34.10 m).
	if (!FParse::Param(FCommandLine::Get(), TEXT("GTNoWater")))
	{
		if (UStaticMesh* Water = LoadMesh(TEXT("SM_GT_RiverWater")))
		{
			if (AStaticMeshActor* A = SpawnMesh(World, Geo, Water, AnchorLon, AnchorLat, AnchorHeight, TEXT("gt:water"), false))
			{
				R.Actors.Add(A);
				R.bWater = true;
			}
		}
		else
		{
			UE_LOG(LogGTStreet, Warning, TEXT("GTSTREET water mesh SM_GT_RiverWater missing (run Scripts/look_street_scene.py --water)"));
		}
	}

	const FString SceneDir = FString::Printf(TEXT("StreetScene/%s"), *MissionId);

	// 2. Street ground: the mesh tile(s) and the Cesium World Terrain clip under them (clip.json: lon/lat rings slightly inside the mesh edge).
	TArray<UStaticMesh*> Grounds;
	if (UStaticMesh* G = LoadMesh(TEXT("SM_GT_StreetGround"))) { Grounds.Add(G); }
	for (int32 I = 0; I < 16; ++I)
	{
		if (UStaticMesh* G = LoadMesh(FString::Printf(TEXT("SM_GT_StreetGround_%d"), I))) { Grounds.Add(G); }
	}
	if (Grounds.Num() > 0 && !FParse::Param(FCommandLine::Get(), TEXT("GTNoStreetGround")))
	{
		for (UStaticMesh* G : Grounds)
		{
			if (AStaticMeshActor* A = SpawnMesh(World, Geo, G, AnchorLon, AnchorLat, AnchorHeight, TEXT("gt:street-ground"), false))
			{
				A->GetStaticMeshComponent()->bReceivesDecals = true;
				R.Actors.Add(A);
				++R.GroundMeshes;
			}
		}
		const TSharedPtr<FJsonObject> Clip = ReadJson(SceneDir / TEXT("clip.json"));
		const TArray<TSharedPtr<FJsonValue>>* Polys = nullptr;
		if (Terrain && Clip.IsValid() && (Clip->TryGetArrayField(TEXT("polygons"), Polys) || Clip->TryGetArrayField(TEXT("rings"), Polys)) && Polys)
		{
			UCesiumPolygonRasterOverlay* Overlay = NewObject<UCesiumPolygonRasterOverlay>(Terrain, TEXT("GTStreet_GroundClip"));
			FActorSpawnParameters Params;
			Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
			int32 Vertices = 0;
			for (const TSharedPtr<FJsonValue>& PV : *Polys)
			{
				// a polygon is either [[lon, lat], ...] or {"ring": [[lon, lat], ...]} / {"outer": ...}
				const TArray<TSharedPtr<FJsonValue>>* Ring = nullptr;
				if (PV->Type == EJson::Array) { Ring = &PV->AsArray(); }
				else if (PV->Type == EJson::Object)
				{
					const TSharedPtr<FJsonObject> O = PV->AsObject();
					if (!O->TryGetArrayField(TEXT("ring_lonlat"), Ring) && !O->TryGetArrayField(TEXT("ring"), Ring)) { O->TryGetArrayField(TEXT("outer"), Ring); }
				}
				if (!Ring || Ring->Num() < 3) { continue; }
				TArray<FVector> Points;
				FVector Mid = FVector::ZeroVector;
				for (const TSharedPtr<FJsonValue>& P : *Ring)
				{
					const TArray<TSharedPtr<FJsonValue>>& LL = P->AsArray();
					if (LL.Num() < 2) { continue; }
					const FVector V(LL[0]->AsNumber(), LL[1]->AsNumber(), AnchorHeight);
					Points.Add(V);
					Mid += V;
				}
				if (Points.Num() < 3) { continue; }
				Mid /= Points.Num();
				const FVector Where = Geo ? Geo->TransformLongitudeLatitudeHeightPositionToUnreal(Mid) : FVector::ZeroVector;
				ACesiumCartographicPolygon* Polygon = World.SpawnActor<ACesiumCartographicPolygon>(ACesiumCartographicPolygon::StaticClass(), Where, FRotator::ZeroRotator, Params);
				if (!Polygon) { continue; }
				Polygon->Tags.Add(FName(TEXT("gt:scenery")));
				Polygon->SetPolygonPoints(ECesiumCoordinateReferenceSystem::LongitudeLatitudeHeight, Points);
				Overlay->Polygons.Add(TSoftObjectPtr<ACesiumCartographicPolygon>(Polygon));
				R.Actors.Add(Polygon);
				Vertices += Points.Num();
			}
			if (Overlay->Polygons.Num() > 0)
			{
				Overlay->InvertSelection = false;
				Overlay->ExcludeSelectedTiles = true;
				Terrain->AddInstanceComponent(Overlay);
				Overlay->RegisterComponent();
				Overlay->Refresh();
				R.TerrainClip = Overlay;
				UE_LOG(LogGTStreet, Display, TEXT("GTSTREET terrain clipped under the street ground: %d polygon(s), %d vertices"), Overlay->Polygons.Num(), Vertices);
			}
		}
	}

	// 3. Street props: props.json placements, props_index.json variant meshes, one HISM per variant mesh.
	const TSharedPtr<FJsonObject> Placements = ReadJson(SceneDir / TEXT("props.json"));
	const TSharedPtr<FJsonObject> Index = ReadJson(TEXT("StreetProps/props_index.json"));
	const TArray<TSharedPtr<FJsonValue>>* Instances = nullptr;
	const TSharedPtr<FJsonObject>* Types = nullptr;
	if (Placements.IsValid() && Index.IsValid() && Placements->TryGetArrayField(TEXT("instances"), Instances) && Index->TryGetObjectField(TEXT("types"), Types)
		&& !FParse::Param(FCommandLine::Get(), TEXT("GTNoStreetProps")))
	{
		AActor* Props = SpawnAnchored<AActor>(World, Geo, AnchorLon, AnchorLat, AnchorHeight, TEXT("gt:street-props"));
		if (Props)
		{
			R.Actors.Add(Props);
			TMap<FString, TArray<UHierarchicalInstancedStaticMeshComponent*>> Variants;
			auto VariantsOf = [&](const FString& Type) -> TArray<UHierarchicalInstancedStaticMeshComponent*>&
			{
				if (TArray<UHierarchicalInstancedStaticMeshComponent*>* Found = Variants.Find(Type)) { return *Found; }
				TArray<UHierarchicalInstancedStaticMeshComponent*>& List = Variants.Add(Type);
				const TSharedPtr<FJsonObject>* T = nullptr;
				const TArray<TSharedPtr<FJsonValue>>* Files = nullptr;
				if ((*Types)->TryGetObjectField(Type, T) && (*T)->TryGetArrayField(TEXT("lod0"), Files))
				{
					const bool bTree = Type.StartsWith(TEXT("tree"));
					const bool bTall = bTree || Type == TEXT("street_lamp") || Type == TEXT("traffic_signal");
					for (const TSharedPtr<FJsonValue>& F : *Files)
					{
						UStaticMesh* Mesh = LoadMesh(TEXT("SM_GT_Prop_") + FPaths::GetBaseFilename(F->AsString()));
						if (!Mesh) { continue; }
						UHierarchicalInstancedStaticMeshComponent* H = NewObject<UHierarchicalInstancedStaticMeshComponent>(Props);
						H->SetMobility(EComponentMobility::Movable);
						H->SetStaticMesh(Mesh);
						H->SetCollisionEnabled(ECollisionEnabled::NoCollision);
						H->SetGenerateOverlapEvents(false);
						H->SetCastShadow(true);
						H->SetCullDistances(0, bTall ? 220000 : 140000);   // trees and poles to 2.2 km, vehicles to 1.4 km
						H->SetupAttachment(Props->GetRootComponent());
						Props->AddInstanceComponent(H);
						H->RegisterComponent();
						List.Add(H);
					}
				}
				return List;
			};
			int32 Missing = 0;
			for (int32 I = 0; I < Instances->Num(); ++I)
			{
				const TSharedPtr<FJsonObject> O = (*Instances)[I]->AsObject();
				if (!O.IsValid()) { continue; }
				const FString Type = O->GetStringField(TEXT("type"));
				TArray<UHierarchicalInstancedStaticMeshComponent*>& List = VariantsOf(Type);
				if (List.Num() == 0) { ++Missing; continue; }
				double Scale = 1.0;
				O->TryGetNumberField(TEXT("scale"), Scale);
				// ENU metres -> actor-local cm (X east, Y south, Z up); compass yaw (0 = north, clockwise) = Unreal yaw about local Z here.
				const FVector Loc(O->GetNumberField(TEXT("e")) * 100.0, -O->GetNumberField(TEXT("n")) * 100.0, O->GetNumberField(TEXT("z")) * 100.0);
				// Meshes face north at rest (Tools/street_props), except the signal, whose heads face west: its placement yaw is where the lights face, so add 90.
				const double YawOffset = Type == TEXT("traffic_signal") ? 90.0 : 0.0;
				const FRotator Rot(0.0, O->GetNumberField(TEXT("yaw_deg")) + YawOffset, 0.0);
				UHierarchicalInstancedStaticMeshComponent* H = List[Hash32(static_cast<uint32>(I) * 2654435761U) % static_cast<uint32>(List.Num())];
				H->AddInstance(FTransform(Rot, Loc, FVector(FMath::Clamp(Scale, 0.3, 3.0))), false);
				++R.PropInstances;
			}
			UE_LOG(LogGTStreet, Display, TEXT("GTSTREET street props: %d instances in %d types (%d skipped: no mesh)"), R.PropInstances, Variants.Num(), Missing);
		}
	}
	else
	{
		UE_LOG(LogGTStreet, Display, TEXT("GTSTREET no street props (props.json or props_index.json missing)"));
	}
	UE_LOG(LogGTStreet, Display, TEXT("GTSTREET %s: water %s, ground meshes %d, prop instances %d"), *MissionId, R.bWater ? TEXT("on") : TEXT("off"), R.GroundMeshes, R.PropInstances);
	return R;
}

void GTClearStreetScene(FGTStreetSceneResult& Scene)
{
	if (UActorComponent* Clip = Scene.TerrainClip.Get())
	{
		if (AActor* Owner = Clip->GetOwner()) { Owner->RemoveInstanceComponent(Clip); }
		Clip->DestroyComponent();
	}
	for (TWeakObjectPtr<AActor>& A : Scene.Actors)
	{
		if (AActor* Actor = A.Get()) { Actor->Destroy(); }
	}
	Scene = FGTStreetSceneResult();
}
