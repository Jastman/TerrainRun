// Ground Truth - WS7 (gt-look). See GTLookCheckDirector.h and Docs/GroundTruth/LOOK.md.

#include "Look/GTLookCheckDirector.h"

#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Cesium3DTileset.h"
#include "Cesium3DTilesetLoadFailureDetails.h"
#include "CesiumCartographicPolygon.h"
#include "CesiumGeoreference.h"
#include "CesiumPolygonRasterOverlay.h"
#include "CesiumSampleHeightResult.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/DecalComponent.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/LightComponent.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Components/SkyLightComponent.h"
#include "Engine/DirectionalLight.h"
#include "Engine/SkyLight.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "DynamicRHI.h"
#include "Engine/DecalActor.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Misc/CommandLine.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "RHIGlobals.h"
#include "RenderTimer.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "UnrealClient.h"

DEFINE_LOG_CATEGORY(LogGTLook);

namespace
{
	constexpr int64 CesiumWorldTerrainAsset = 1;
	constexpr int64 CesiumWorldBathymetryAsset = 2426648;
	constexpr int64 GooglePhotorealisticAsset = 2275207;
	const FName CwtTag(TEXT("gt:tileset:cwt"));
	const FName GoogleTag(TEXT("gt:tileset:google-picture-only"));

	const TCHAR* const WaterMaterialPath = TEXT("/Game/GroundTruth/Materials/M_GT_LookWater.M_GT_LookWater");
	const TCHAR* const RockMaterialPath = TEXT("/Game/GroundTruth/Materials/M_GT_LookRock.M_GT_LookRock");
	const TCHAR* const FloorMaterialPath = TEXT("/Game/GroundTruth/Materials/M_GT_LookFloorHologram.M_GT_LookFloorHologram");
	const TCHAR* const DecalMaterialPath = TEXT("/Game/GroundTruth/Materials/M_GT_LookCliffDecal.M_GT_LookCliffDecal");

	double Percentile(TArray<double> V, double P)
	{
		if (V.Num() == 0) return 0.0;
		V.Sort();
		return V[FMath::Clamp(FMath::CeilToInt(P * V.Num()) - 1, 0, V.Num() - 1)];
	}

	double Mean(const TArray<double>& V)
	{
		double S = 0.0;
		for (double X : V) S += X;
		return V.Num() ? S / V.Num() : 0.0;
	}

	bool ReadLonLat(const TSharedPtr<FJsonValue>& Value, FVector2D& Out)
	{
		const TArray<TSharedPtr<FJsonValue>>* A = nullptr;
		if (!Value.IsValid() || !Value->TryGetArray(A) || !A || A->Num() < 2) return false;
		Out = FVector2D((*A)[0]->AsNumber(), (*A)[1]->AsNumber());
		return true;
	}

	bool ReadLlh(const TSharedPtr<FJsonObject>& Obj, const TCHAR* Field, FVector& Out)
	{
		const TArray<TSharedPtr<FJsonValue>>* A = nullptr;
		if (!Obj->TryGetArrayField(Field, A) || !A || A->Num() < 3) return false;
		Out = FVector((*A)[0]->AsNumber(), (*A)[1]->AsNumber(), (*A)[2]->AsNumber());
		return true;
	}
}

AGTLookCheckDirector::AGTLookCheckDirector()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bStartWithTickEnabled = true;
	PrimaryActorTick.TickGroup = TG_PostUpdateWork;
	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
}

void AGTLookCheckDirector::BeginPlay()
{
	Super::BeginPlay();
	const TCHAR* Cmd = FCommandLine::Get();
	FParse::Value(Cmd, TEXT("GTLookVariant="), Variant);
	Variant = Variant.ToLower();
	FParse::Value(Cmd, TEXT("GTLookData="), DataFile);
	FParse::Value(Cmd, TEXT("GTLookSSE="), Sse);
	FParse::Value(Cmd, TEXT("GTLookTimeout="), ShotTimeoutSeconds);
	FParse::Value(Cmd, TEXT("GTLookShots="), MaxShots);
	bKeepOpen = FParse::Param(Cmd, TEXT("GTLookKeepOpen"));
	bShowFloor = FParse::Param(Cmd, TEXT("GTLookShowFloor")) || Variant == TEXT("baseline_floor") || Variant == TEXT("floor_hologram");
	RunStamp = FDateTime::UtcNow().ToString(TEXT("%Y%m%d-%H%M%S"));

	static const TArray<FString> Known = {TEXT("baseline"), TEXT("baseline_floor"), TEXT("water_plane_only"), TEXT("water"),
		TEXT("water_detail"), TEXT("water_bathy"), TEXT("google"), TEXT("floor_hologram")};
	if (!Known.Contains(Variant))
	{
		Finish(FString::Printf(TEXT("unknown variant '%s'"), *Variant));
		return;
	}
	FString Error;
	if (!LoadData(Error))
	{
		Finish(Error);
		return;
	}
	LoadFailureHandle = OnCesium3DTilesetLoadFailure.AddUObject(this, &AGTLookCheckDirector::OnLoadFailure);
	UE_LOG(LogGTLook, Display, TEXT("GTLOOK variant=%s sse=%.1f shots=%d water_level=%.2f m clip_polygons=%d curtains=%d out=%s"),
		*Variant, Sse, Shots.Num(), WaterLevelM, ClipPolygons.Num(), Curtains.Num(), *OutputDir());
}

void AGTLookCheckDirector::EndPlay(const EEndPlayReason::Type Reason)
{
	if (LoadFailureHandle.IsValid())
	{
		OnCesium3DTilesetLoadFailure.Remove(LoadFailureHandle);
	}
	Super::EndPlay(Reason);
}

bool AGTLookCheckDirector::LoadData(FString& OutError)
{
	FString Path = DataFile;
	if (FPaths::IsRelative(Path))
	{
		Path = FPaths::Combine(FPaths::ProjectContentDir(), Path);
	}
	FString Text;
	if (!FFileHelper::LoadFileToString(Text, *Path))
	{
		OutError = FString::Printf(TEXT("look data not found: %s (run Scripts/look_terrain_diag.py)"), *Path);
		return false;
	}
	TSharedPtr<FJsonObject> Root;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Text);
	if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid())
	{
		OutError = FString::Printf(TEXT("look data is not valid JSON: %s"), *Path);
		return false;
	}
	Root->TryGetNumberField(TEXT("water_level_m"), WaterLevelM);
	if (WaterLevelM <= 0.5)
	{
		OutError = TEXT("water_level_m must be the measured ellipsoidal sea level (about 3 to 4 m here), never zero");
		return false;
	}
	const TSharedPtr<FJsonObject>* Plane = nullptr;
	if (Root->TryGetObjectField(TEXT("water_plane"), Plane) && Plane)
	{
		(*Plane)->TryGetNumberField(TEXT("size_m"), WaterPlaneSizeM);
		const TSharedPtr<FJsonValue> C = (*Plane)->TryGetField(TEXT("center_lonlat"));
		ReadLonLat(C, WaterCenterLonLat);
	}
	const TSharedPtr<FJsonObject>* Src = nullptr;
	const TSharedPtr<FJsonObject>* Bounds = nullptr;
	if (Root->TryGetObjectField(TEXT("source_raster"), Src) && Src && (*Src)->TryGetObjectField(TEXT("bounds"), Bounds) && Bounds)
	{
		(*Bounds)->TryGetNumberField(TEXT("west"), BoundsWest);
		(*Bounds)->TryGetNumberField(TEXT("south"), BoundsSouth);
		(*Bounds)->TryGetNumberField(TEXT("east"), BoundsEast);
		(*Bounds)->TryGetNumberField(TEXT("north"), BoundsNorth);
	}
	if (WaterCenterLonLat.IsZero())
	{
		WaterCenterLonLat = FVector2D(0.5 * (BoundsWest + BoundsEast), 0.5 * (BoundsSouth + BoundsNorth));
	}

	const TArray<TSharedPtr<FJsonValue>>* Polys = nullptr;
	if (Root->TryGetArrayField(TEXT("clip_polygons"), Polys) && Polys)
	{
		for (const TSharedPtr<FJsonValue>& PV : *Polys)
		{
			const TSharedPtr<FJsonObject> PO = PV->AsObject();
			const TArray<TSharedPtr<FJsonValue>>* Pts = nullptr;
			if (!PO.IsValid() || !PO->TryGetArrayField(TEXT("points_lonlat"), Pts) || !Pts) continue;
			TArray<FVector2D> Poly;
			for (const TSharedPtr<FJsonValue>& P : *Pts)
			{
				FVector2D LL;
				if (ReadLonLat(P, LL)) Poly.Add(LL);
			}
			if (Poly.Num() >= 3) ClipPolygons.Add(MoveTemp(Poly));
		}
	}
	const TArray<TSharedPtr<FJsonValue>>* Cs = nullptr;
	if (Root->TryGetArrayField(TEXT("curtains"), Cs) && Cs)
	{
		for (const TSharedPtr<FJsonValue>& CV : *Cs)
		{
			const TSharedPtr<FJsonObject> CO = CV->AsObject();
			FCurtain C;
			if (CO.IsValid() && ReadLonLat(CO->TryGetField(TEXT("a")), C.A) && ReadLonLat(CO->TryGetField(TEXT("b")), C.B) &&
				CO->TryGetNumberField(TEXT("top_m"), C.TopM))
			{
				Curtains.Add(C);
			}
		}
	}
	const TArray<TSharedPtr<FJsonValue>>* Ss = nullptr;
	if (Root->TryGetArrayField(TEXT("shots"), Ss) && Ss)
	{
		for (const TSharedPtr<FJsonValue>& SV : *Ss)
		{
			const TSharedPtr<FJsonObject> SO = SV->AsObject();
			FGTLookShot S;
			if (!SO.IsValid() || !ReadLlh(SO, TEXT("camera"), S.CameraLLH) || !ReadLlh(SO, TEXT("target"), S.TargetLLH)) continue;
			SO->TryGetStringField(TEXT("id"), S.Id);
			SO->TryGetStringField(TEXT("kind"), S.Kind);
			SO->TryGetNumberField(TEXT("fov_deg"), S.FovDeg);
			Shots.Add(S);
		}
	}
	if (MaxShots > 0 && Shots.Num() > MaxShots)
	{
		Shots.SetNum(MaxShots);
	}
	const TArray<TSharedPtr<FJsonValue>>* Ds = nullptr;
	if (Root->TryGetArrayField(TEXT("diag_points"), Ds) && Ds)
	{
		for (const TSharedPtr<FJsonValue>& DV : *Ds)
		{
			const TSharedPtr<FJsonObject> DO = DV->AsObject();
			FDiagPoint D;
			if (!DO.IsValid() || !DO->TryGetNumberField(TEXT("lon"), D.Lon) || !DO->TryGetNumberField(TEXT("lat"), D.Lat)) continue;
			DO->TryGetStringField(TEXT("id"), D.Id);
			D.bHasRaster = DO->TryGetNumberField(TEXT("raster_m"), D.RasterM);
			DiagPoints.Add(D);
		}
	}
	if (Shots.Num() == 0)
	{
		OutError = TEXT("look data has no shots");
		return false;
	}
	return true;
}

// ------------------------------------------------------------------------------------------------ world setup

void AGTLookCheckDirector::BootWorld()
{
	UWorld* World = GetWorld();
	Georeference = ACesiumGeoreference::GetDefaultGeoreference(this);

	for (TActorIterator<ACesium3DTileset> It(World); It; ++It)
	{
		if (It->ActorHasTag(CwtTag) || (!Terrain && It->GetTilesetSource() == ETilesetSource::FromCesiumIon && It->GetIonAssetID() == CesiumWorldTerrainAsset))
		{
			Terrain = *It;
		}
	}
	if (!Terrain)
	{
		Warnings.Add(TEXT("no Cesium World Terrain tileset in the map: run this on the mission map (GT_Petrel_Milford_R2)"));
	}
	else
	{
		Terrain->SetMaximumScreenSpaceError(Sse);
		if (!Terrain->ShowCreditsOnScreen)
		{
			Terrain->ShowCreditsOnScreen = true;
			Terrain->RefreshTileset();
		}
		Applied.Add(FString::Printf(TEXT("terrain SSE %.1f, credits on screen"), Sse));
	}

	// Hide ONLY the gameplay greybox: the radar-floor mesh and the route, radar, goal, relay and start markers. gt-world
	// tags every map actor (terrain, sun and sky, lights, fog, post process) with "gt:world" as well, so the rule matches
	// these explicit tags and never touches tilesets or lighting (run 1 hid all 51 gt: actors, terrain and sun included,
	// which gave black frames).
	static const TCHAR* const GameplayTags[] = {TEXT("gt:route"), TEXT("gt:radar"), TEXT("gt:goal"), TEXT("gt:relay"), TEXT("gt:start")};
	int32 Hidden = 0;
	int32 FloorActors = 0;
	for (TActorIterator<AActor> It(World); It; ++It)
	{
		AActor* A = *It;
		if (A->IsA<ACesium3DTileset>() || A->FindComponentByClass<ULightComponent>() || A->FindComponentByClass<USkyAtmosphereComponent>())
		{
			continue;
		}
		if (A->ActorHasTag(FName(TEXT("gt:floor"))))
		{
			++FloorActors;
			if (!bShowFloor)
			{
				A->SetActorHiddenInGame(true);
				++Hidden;
			}
			continue;
		}
		for (const TCHAR* Tag : GameplayTags)
		{
			if (A->ActorHasTag(FName(Tag)))
			{
				A->SetActorHiddenInGame(true);
				++Hidden;
				break;
			}
		}
	}
	Applied.Add(FString::Printf(TEXT("hid %d gameplay greybox actors; floor actors %d, floor %s"), Hidden, FloorActors,
		bShowFloor ? TEXT("VISIBLE") : TEXT("hidden")));

	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

	// Lighting safety net: the mission maps carry a CesiumSunSky (or a sun, sky atmosphere and sky light); only if none
	// is present, add a sun, sky atmosphere and real-time sky light so a frame can never be black for lack of light.
	bool bHasDirectional = false;
	for (TActorIterator<AActor> It(World); It && !bHasDirectional; ++It)
	{
		bHasDirectional = It->FindComponentByClass<UDirectionalLightComponent>() != nullptr;
	}
	if (!bHasDirectional)
	{
		if (ADirectionalLight* Sun = World->SpawnActor<ADirectionalLight>(ADirectionalLight::StaticClass(), FVector::ZeroVector, FRotator(-35.0, 40.0, 0.0), Params))
		{
			if (UDirectionalLightComponent* L = Cast<UDirectionalLightComponent>(Sun->GetLightComponent()))
			{
				L->SetMobility(EComponentMobility::Movable);
				L->SetAtmosphereSunLight(true);
				L->SetIntensity(8.0f);
			}
			Spawned.Add(Sun);
		}
		Spawned.Add(World->SpawnActor<ASkyAtmosphere>(ASkyAtmosphere::StaticClass(), FVector::ZeroVector, FRotator::ZeroRotator, Params));
		if (ASkyLight* Sky = World->SpawnActor<ASkyLight>(ASkyLight::StaticClass(), FVector::ZeroVector, FRotator::ZeroRotator, Params))
		{
			if (USkyLightComponent* S = Sky->GetLightComponent())
			{
				S->SetMobility(EComponentMobility::Movable);
				S->SetRealTimeCapture(true);
				S->RecaptureSky();
			}
			Spawned.Add(Sky);
		}
		Warnings.Add(TEXT("map had no directional light: spawned a sun, sky atmosphere and sky light"));
	}
	else
	{
		Applied.Add(TEXT("map lighting kept (directional light present)"));
	}

	Camera = World->SpawnActor<ACameraActor>(ACameraActor::StaticClass(), FVector(0, 0, 10000.0), FRotator(-20.0, 0.0, 0.0), Params);
	if (Camera && Camera->GetCameraComponent())
	{
		UCameraComponent* C = Camera->GetCameraComponent();
		C->bConstrainAspectRatio = false;
		// Eye adaptation: keep the map's auto exposure but let it settle within the shot's wait (each shot waits >= 3 s).
		C->PostProcessSettings.bOverride_AutoExposureSpeedUp = true;
		C->PostProcessSettings.AutoExposureSpeedUp = 10.0f;
		C->PostProcessSettings.bOverride_AutoExposureSpeedDown = true;
		C->PostProcessSettings.AutoExposureSpeedDown = 10.0f;
		C->PostProcessBlendWeight = 1.0f;
	}
	if (APlayerController* PC = World->GetFirstPlayerController())
	{
		if (APawn* Pawn = PC->GetPawn())
		{
			Pawn->SetActorHiddenInGame(true);
		}
	}
	if (GEngine)
	{
		GEngine->Exec(World, TEXT("DisableAllScreenMessages"));
	}
}

void AGTLookCheckDirector::ApplyVariant()
{
	if (Variant == TEXT("water_plane_only"))
	{
		SpawnWater();
	}
	else if (Variant == TEXT("water"))
	{
		SpawnWater();
		SpawnClip();
		SpawnCurtains();
	}
	else if (Variant == TEXT("water_detail"))
	{
		SpawnWater();
		SpawnClip();
		SpawnCurtains();
		SpawnDetailDecal();
	}
	else if (Variant == TEXT("water_bathy"))
	{
		if (Terrain)
		{
			Terrain->SetIonAssetID(CesiumWorldBathymetryAsset);  // keeps its imagery overlay; the tileset reloads on the next tick
			Applied.Add(TEXT("terrain switched to Cesium World Bathymetry (ion 2426648)"));
		}
		SpawnWater();
	}
	else if (Variant == TEXT("google"))
	{
		SpawnGoogle();
	}
	else if (Variant == TEXT("floor_hologram"))
	{
		// The greybox floor with the WS7 hologram material instead of gt-world's flat unlit translucent one (this run only;
		// the map is not changed). The floor stays a debugging aid; the material is the candidate booth look.
		UMaterialInterface* Holo = LoadObject<UMaterialInterface>(nullptr, FloorMaterialPath, nullptr, LOAD_NoWarn | LOAD_Quiet);
		int32 Swapped = 0;
		for (TActorIterator<AActor> It(GetWorld()); It && Holo; ++It)
		{
			if (!It->ActorHasTag(FName(TEXT("gt:floor")))) continue;
			TArray<UStaticMeshComponent*> Comps;
			It->GetComponents(Comps);
			for (UStaticMeshComponent* C : Comps)
			{
				for (int32 i = 0; i < C->GetNumMaterials(); ++i) { C->SetMaterial(i, Holo); ++Swapped; }
			}
		}
		if (!Holo) Warnings.Add(TEXT("floor_hologram: M_GT_LookFloorHologram missing (run Scripts/look_make_materials.py)"));
		Applied.Add(FString::Printf(TEXT("floor hologram material on %d floor material slot(s)"), Swapped));
	}
}

UMaterialInterface* AGTLookCheckDirector::LoadMaterialOr(const TCHAR* Path, const FLinearColor& FallbackColor)
{
	if (UMaterialInterface* M = LoadObject<UMaterialInterface>(nullptr, Path, nullptr, LOAD_NoWarn | LOAD_Quiet))
	{
		return M;
	}
	Warnings.Add(FString::Printf(TEXT("material %s missing (run Scripts/look_make_materials.py); using a flat colour"), Path));
	UMaterialInterface* Base = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
	if (!Base)
	{
		return nullptr;
	}
	UMaterialInstanceDynamic* Mid = UMaterialInstanceDynamic::Create(Base, this);
	Mid->SetVectorParameterValue(TEXT("Color"), FallbackColor);
	return Mid;
}

FVector AGTLookCheckDirector::LlhToWorld(const FVector& LonLatHeight) const
{
	if (!Georeference)
	{
		return FVector::ZeroVector;
	}
	const FVector Local = Georeference->TransformLongitudeLatitudeHeightPositionToUnreal(LonLatHeight);
	return Georeference->GetActorTransform().TransformPosition(Local);
}

FMatrix AGTLookCheckDirector::EsuAt(const FVector& WorldLocation) const
{
	if (!Georeference)
	{
		return FMatrix::Identity;
	}
	const FTransform T = Georeference->GetActorTransform();
	const FMatrix Esu = Georeference->ComputeEastSouthUpToUnrealTransformation(T.InverseTransformPosition(WorldLocation));
	const FVector E = T.TransformVectorNoScale(Esu.GetUnitAxis(EAxis::X));
	const FVector S = T.TransformVectorNoScale(Esu.GetUnitAxis(EAxis::Y));
	const FVector U = T.TransformVectorNoScale(Esu.GetUnitAxis(EAxis::Z));
	return FMatrix(E, S, U, FVector::ZeroVector);
}

void AGTLookCheckDirector::SpawnWater()
{
	UStaticMesh* Plane = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Plane.Plane"));
	if (!Plane || !Georeference)
	{
		Warnings.Add(TEXT("water: plane mesh or georeference missing"));
		return;
	}
	const FVector Center = LlhToWorld(FVector(WaterCenterLonLat.X, WaterCenterLonLat.Y, WaterLevelM));
	const FMatrix Axes = EsuAt(Center);
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	AStaticMeshActor* Water = GetWorld()->SpawnActor<AStaticMeshActor>(AStaticMeshActor::StaticClass(), Center, Axes.Rotator(), Params);
	if (!Water)
	{
		Warnings.Add(TEXT("water: spawn failed"));
		return;
	}
	UStaticMeshComponent* C = Water->GetStaticMeshComponent();
	C->SetMobility(EComponentMobility::Movable);
	C->SetStaticMesh(Plane);
	C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	C->SetCastShadow(false);
	C->SetMaterial(0, LoadMaterialOr(WaterMaterialPath, FLinearColor(0.010f, 0.032f, 0.036f)));
	const double Scale = WaterPlaneSizeM;  // the engine plane is 100 cm wide: size in metres = scale
	Water->SetActorScale3D(FVector(Scale, Scale, 1.0));
	Water->Tags.Add(TEXT("gt:look:water"));
	Spawned.Add(Water);
	Applied.Add(FString::Printf(TEXT("water plane at %.2f m ellipsoidal, %.0f m wide, centre lon %.5f lat %.5f"), WaterLevelM,
		WaterPlaneSizeM, WaterCenterLonLat.X, WaterCenterLonLat.Y));
}

void AGTLookCheckDirector::SpawnClip()
{
	if (!Terrain || ClipPolygons.Num() == 0)
	{
		Warnings.Add(TEXT("clip: no terrain or no polygons"));
		return;
	}
	// Cesium World Terrain only. Never on Google Photorealistic 3D Tiles (no holes may be cut in them).
	UCesiumPolygonRasterOverlay* Clip = NewObject<UCesiumPolygonRasterOverlay>(Terrain, TEXT("GTLook_WaterClip"));
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	int32 Vertices = 0;
	for (const TArray<FVector2D>& Poly : ClipPolygons)
	{
		FVector2D Mid(0, 0);
		TArray<FVector> Points;
		for (const FVector2D& P : Poly)
		{
			Points.Add(FVector(P.X, P.Y, WaterLevelM));
			Mid += P;
		}
		Mid /= Poly.Num();
		ACesiumCartographicPolygon* Polygon = GetWorld()->SpawnActor<ACesiumCartographicPolygon>(ACesiumCartographicPolygon::StaticClass(),
			LlhToWorld(FVector(Mid.X, Mid.Y, WaterLevelM)), FRotator::ZeroRotator, Params);
		if (!Polygon) continue;
		Polygon->SetPolygonPoints(ECesiumCoordinateReferenceSystem::LongitudeLatitudeHeight, Points);
		Clip->Polygons.Add(TSoftObjectPtr<ACesiumCartographicPolygon>(Polygon));
		Spawned.Add(Polygon);
		Vertices += Points.Num();
	}
	Clip->InvertSelection = false;
	Clip->ExcludeSelectedTiles = true;
	Terrain->AddInstanceComponent(Clip);
	Clip->RegisterComponent();
	Clip->Refresh();
	Applied.Add(FString::Printf(TEXT("water mask clipped from Cesium World Terrain: %d polygon(s), %d vertices"), Clip->Polygons.Num(), Vertices));
}

void AGTLookCheckDirector::SpawnCurtains()
{
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!Cube || !Georeference || Curtains.Num() == 0)
	{
		Warnings.Add(TEXT("curtains: cube mesh, georeference or data missing"));
		return;
	}
	CurtainMeshes = NewObject<UInstancedStaticMeshComponent>(this, TEXT("GTLook_Curtains"));
	CurtainMeshes->SetMobility(EComponentMobility::Movable);
	CurtainMeshes->SetStaticMesh(Cube);
	CurtainMeshes->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	CurtainMeshes->SetMaterial(0, LoadMaterialOr(RockMaterialPath, FLinearColor(0.09f, 0.085f, 0.075f)));
	CurtainMeshes->SetupAttachment(RootComponent);
	CurtainMeshes->RegisterComponent();
	AddInstanceComponent(CurtainMeshes);
	const double BottomM = WaterLevelM - 2.0;
	for (const FCurtain& C : Curtains)
	{
		const FVector A = LlhToWorld(FVector(C.A.X, C.A.Y, BottomM));
		const FVector B = LlhToWorld(FVector(C.B.X, C.B.Y, BottomM));
		const FVector Up = EsuAt(A).GetUnitAxis(EAxis::Z);
		const double HeightCm = FMath::Max(1.0, C.TopM - BottomM) * 100.0;
		const FVector Along = (B - A);
		const double LenCm = Along.Size();
		if (LenCm < 1.0) continue;
		const FQuat Rot = FRotationMatrix::MakeFromXZ(Along / LenCm, Up).ToQuat();
		const FVector Center = 0.5 * (A + B) + Up * (0.5 * HeightCm);
		CurtainMeshes->AddInstance(FTransform(Rot, Center, FVector(LenCm / 100.0 * 1.05, 1.5, HeightCm / 100.0)), true);
	}
	Applied.Add(FString::Printf(TEXT("%d rock curtain segments from the water to the clipped edge height"), CurtainMeshes->GetInstanceCount()));
}

void AGTLookCheckDirector::SpawnDetailDecal()
{
	UMaterialInterface* Base = LoadObject<UMaterialInterface>(nullptr, DecalMaterialPath, nullptr, LOAD_NoWarn | LOAD_Quiet);
	if (!Base || !Georeference)
	{
		Warnings.Add(TEXT("detail: M_GT_LookCliffDecal missing (run Scripts/look_make_materials.py); water_detail equals water"));
		return;
	}
	const FVector NW = LlhToWorld(FVector(BoundsWest, BoundsNorth, 0.0));
	const FVector SE = LlhToWorld(FVector(BoundsEast, BoundsSouth, 0.0));
	const FVector Center = LlhToWorld(FVector(0.5 * (BoundsWest + BoundsEast), 0.5 * (BoundsSouth + BoundsNorth), 500.0));
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	// Decals project along their local X: pitch -90 points it down.
	ADecalActor* Decal = GetWorld()->SpawnActor<ADecalActor>(ADecalActor::StaticClass(), Center, FRotator(-90.0, 0.0, 0.0), Params);
	if (!Decal || !Decal->GetDecal())
	{
		Warnings.Add(TEXT("detail: decal spawn failed"));
		return;
	}
	UDecalComponent* D = Decal->GetDecal();
	D->DecalSize = FVector(140000.0, 0.55 * FMath::Abs(SE.Y - NW.Y), 0.55 * FMath::Abs(SE.X - NW.X));
	D->SetDecalMaterial(Base);
	if (UMaterialInstanceDynamic* Mid = D->CreateDynamicMaterialInstance())
	{
		Mid->SetScalarParameterValue(TEXT("MaskOriginX"), NW.X);
		Mid->SetScalarParameterValue(TEXT("MaskOriginY"), NW.Y);
		Mid->SetScalarParameterValue(TEXT("MaskSizeX"), SE.X - NW.X);
		Mid->SetScalarParameterValue(TEXT("MaskSizeY"), SE.Y - NW.Y);
	}
	D->MarkRenderStateDirty();
	Spawned.Add(Decal);
	Applied.Add(TEXT("cliff detail decal over the raster box, slope mask from look_terrain_diag.py"));
}

void AGTLookCheckDirector::SpawnGoogle()
{
	Google = GetWorld()->SpawnActorDeferred<ACesium3DTileset>(ACesium3DTileset::StaticClass(), FTransform::Identity, this, nullptr,
		ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
	if (!Google)
	{
		Warnings.Add(TEXT("google: spawn failed"));
		return;
	}
	// Picture only: no physics meshes, never sampled, never clipped, credits on screen.
	Google->SetTilesetSource(ETilesetSource::FromCesiumIon);
	Google->SetIonAssetID(GooglePhotorealisticAsset);
	Google->SetCreatePhysicsMeshes(false);
	Google->SetMaximumScreenSpaceError(Sse);
	Google->ShowCreditsOnScreen = true;
	Google->Tags.Add(GoogleTag);
	Google->FinishSpawning(FTransform::Identity);
	Spawned.Add(Google);
	if (Terrain)
	{
		Terrain->SetActorHiddenInGame(true);  // stays loaded as the truth for heights; hidden from the picture
	}
	Applied.Add(TEXT("Google Photorealistic 3D Tiles as the picture only (no physics, no clip, credits on); Cesium World Terrain hidden"));
}

// ------------------------------------------------------------------------------------------------ heights

void AGTLookCheckDirector::RequestHeights()
{
	HeightRequestTime = PhaseTime;
	if (!Terrain || DiagPoints.Num() == 0)
	{
		bHeightsDone = true;
		return;
	}
	TArray<FVector> Points;
	for (const FDiagPoint& D : DiagPoints)
	{
		Points.Add(FVector(D.Lon, D.Lat, 0.0));
	}
	// The Cesium terrain tileset only (World Terrain or Bathymetry). Google geometry is never sampled.
	Terrain->SampleHeightMostDetailed(Points, FCesiumSampleHeightMostDetailedCallback::CreateUObject(this, &AGTLookCheckDirector::OnHeights));
}

void AGTLookCheckDirector::OnHeights(ACesium3DTileset* /*Tileset*/, const TArray<FCesiumSampleHeightResult>& Results, const TArray<FString>& InWarnings)
{
	if (bHeightsDone)
	{
		return;
	}
	for (int32 i = 0; i < Results.Num() && i < DiagPoints.Num(); ++i)
	{
		const FDiagPoint& D = DiagPoints[i];
		TSharedPtr<FJsonObject> O = MakeShared<FJsonObject>();
		O->SetStringField(TEXT("id"), D.Id);
		O->SetNumberField(TEXT("lon"), D.Lon);
		O->SetNumberField(TEXT("lat"), D.Lat);
		O->SetBoolField(TEXT("sampled"), Results[i].SampleSuccess);
		if (Results[i].SampleSuccess)
		{
			O->SetNumberField(TEXT("sampled_height_m"), Results[i].LongitudeLatitudeHeight.Z);
		}
		if (D.bHasRaster)
		{
			O->SetNumberField(TEXT("raster_cwt_m"), D.RasterM);
			if (Results[i].SampleSuccess)
			{
				O->SetNumberField(TEXT("sampled_minus_raster_m"), Results[i].LongitudeLatitudeHeight.Z - D.RasterM);
			}
		}
		UE_LOG(LogGTLook, Display, TEXT("GTLOOK height %-16s sampled=%s %.2f m (raster CWT %.2f m)"), *D.Id,
			Results[i].SampleSuccess ? TEXT("yes") : TEXT("no"), Results[i].SampleSuccess ? Results[i].LongitudeLatitudeHeight.Z : 0.0, D.RasterM);
		HeightRows.Add(MakeShared<FJsonValueObject>(O));
	}
	if (InWarnings.Num() > 0)
	{
		Warnings.Add(FString::Printf(TEXT("height sampling returned %d warning(s) (text not logged: may contain URLs)"), InWarnings.Num()));
	}
	bHeightsDone = true;
}

void AGTLookCheckDirector::OnLoadFailure(const FCesium3DTilesetLoadFailureDetails& Details)
{
	ACesium3DTileset* Failed = Details.Tileset.Get();
	if (Failed != Terrain && Failed != Google)
	{
		return;
	}
	// The message can carry request URLs; record the type and HTTP status only.
	const FString Line = FString::Printf(TEXT("%s type=%d http=%d"), Failed == Google ? TEXT("google") : TEXT("terrain"),
		static_cast<int32>(Details.Type), Details.HttpStatusCode);
	LoadFailures.Add(Line);
	UE_LOG(LogGTLook, Error, TEXT("GTLOOK load failure: %s"), *Line);
}

// ------------------------------------------------------------------------------------------------ shots

void AGTLookCheckDirector::PlaceCamera(const FGTLookShot& Shot)
{
	if (!Camera)
	{
		return;
	}
	const FVector Pos = LlhToWorld(Shot.CameraLLH);
	const FVector Target = LlhToWorld(Shot.TargetLLH);
	const FVector Up = EsuAt(Pos).GetUnitAxis(EAxis::Z);
	const FVector Forward = (Target - Pos).GetSafeNormal();
	Camera->SetActorLocationAndRotation(Pos, FRotationMatrix::MakeFromXZ(Forward, Up).Rotator());
	if (UCameraComponent* C = Camera->GetCameraComponent())
	{
		C->SetFieldOfView(static_cast<float>(Shot.FovDeg));
	}
	if (APlayerController* PC = GetWorld()->GetFirstPlayerController())
	{
		if (PC->GetViewTarget() != Camera)
		{
			PC->SetViewTargetWithBlend(Camera, 0.0f);
		}
		if (PC->PlayerCameraManager)
		{
			PC->PlayerCameraManager->SetViewTarget(Camera);  // no auto-manage hand-back to the (hidden) pawn
		}
		PC->bAutoManageActiveCameraTarget = false;
	}
}

bool AGTLookCheckDirector::TilesSettled() const
{
	auto Done = [](const ACesium3DTileset* T) { return !T || T->GetLoadProgress() >= 99.99f; };
	const bool bTerrainVisible = Terrain && !Terrain->IsHidden();
	return (!bTerrainVisible || Done(Terrain)) && Done(Google);
}

FString AGTLookCheckDirector::OutputDir() const
{
	const FString Dir = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("GroundTruth"), TEXT("LookCheck"), Variant, RunStamp);
	IFileManager::Get().MakeDirectory(*Dir, true);
	return FPaths::ConvertRelativePathToFull(Dir);
}

void AGTLookCheckDirector::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (Phase == EPhase::Done)
	{
		return;
	}
	PhaseTime += DeltaSeconds;

	switch (Phase)
	{
	case EPhase::Boot:
		if (PhaseTime < 0.5)
		{
			return;  // let the map's actors and the player controller come up
		}
		BootWorld();
		ApplyVariant();
		RequestHeights();
		Phase = EPhase::WaitHeights;
		PhaseTime = 0.0;
		return;

	case EPhase::WaitHeights:
		if (!bHeightsDone && PhaseTime < 90.0)
		{
			return;
		}
		if (!bHeightsDone)
		{
			Warnings.Add(TEXT("height sampling timed out after 90 s"));
			bHeightsDone = true;
		}
		Phase = EPhase::MoveCamera;
		PhaseTime = 0.0;
		return;

	case EPhase::MoveCamera:
	{
		if (ShotIndex >= Shots.Num())
		{
			Finish(FString());
			return;
		}
		PlaceCamera(Shots[ShotIndex]);
		FGTLookShotResult R;
		R.Id = Shots[ShotIndex].Id;
		ShotResults.Add(R);
		SettledFor = 0.0;
		Phase = EPhase::WaitTiles;
		PhaseTime = 0.0;
		return;
	}

	case EPhase::WaitTiles:
		SettledFor = TilesSettled() ? SettledFor + DeltaSeconds : 0.0;
		if ((PhaseTime >= 3.0 && SettledFor >= 1.5) || PhaseTime >= ShotTimeoutSeconds)
		{
			ShotResults.Last().bSettled = SettledFor >= 1.5;
			ShotResults.Last().WaitSeconds = PhaseTime;
			if (!ShotResults.Last().bSettled)
			{
				Warnings.Add(FString::Printf(TEXT("%s: tiles not settled after %.0f s (terrain %.1f%%)"), *ShotResults.Last().Id, PhaseTime,
					Terrain ? Terrain->GetLoadProgress() : 0.0f));
			}
			FrameMs.Reset(); GpuMs.Reset(); GameMs.Reset(); RenderMs.Reset();
			Phase = EPhase::Measure;
			PhaseTime = 0.0;
		}
		return;

	case EPhase::Measure:
		FrameMs.Add(DeltaSeconds * 1000.0);
		GpuMs.Add(FPlatformTime::ToMilliseconds(RHIGetGPUFrameCycles(0)));
		GameMs.Add(FPlatformTime::ToMilliseconds(GGameThreadTime));
		RenderMs.Add(FPlatformTime::ToMilliseconds(GRenderThreadTime));
		if (PhaseTime >= 2.0)
		{
			FGTLookShotResult& R = ShotResults.Last();
			R.Frames = FrameMs.Num();
			R.AvgMs = Mean(FrameMs);
			R.P95Ms = Percentile(FrameMs, 0.95);
			R.AvgGpuMs = Mean(GpuMs);
			R.AvgGameMs = Mean(GameMs);
			R.AvgRenderMs = Mean(RenderMs);
			R.File = FString::Printf(TEXT("%02d_%s.png"), ShotIndex + 1, *R.Id);
			FScreenshotRequest::RequestScreenshot(FPaths::Combine(OutputDir(), R.File), true, false);
			const APlayerController* VPC = GetWorld()->GetFirstPlayerController();
			const AActor* ViewTarget = VPC ? VPC->GetViewTarget() : nullptr;
			if (ViewTarget != Camera)
			{
				Warnings.Add(FString::Printf(TEXT("%s: view target is %s, not the look camera"), *R.Id, ViewTarget ? *ViewTarget->GetName() : TEXT("none")));
			}
			UE_LOG(LogGTLook, Display, TEXT("GTLOOK shot %s: view_target=%s terrain_visible=%s terrain_load=%.1f%%"), *R.Id,
				ViewTarget ? *ViewTarget->GetName() : TEXT("none"), (Terrain && !Terrain->IsHidden()) ? TEXT("yes") : TEXT("no"),
				Terrain ? Terrain->GetLoadProgress() : 0.0f);
			UE_LOG(LogGTLook, Display, TEXT("GTLOOK shot %s: settled=%s wait=%.1fs frames=%d avg=%.2fms p95=%.2fms gpu=%.2fms -> %s"), *R.Id,
				R.bSettled ? TEXT("yes") : TEXT("no"), R.WaitSeconds, R.Frames, R.AvgMs, R.P95Ms, R.AvgGpuMs, *R.File);
			CaptureFrames = 0;
			Phase = EPhase::Capture;
			PhaseTime = 0.0;
		}
		return;

	case EPhase::Capture:
		if (++CaptureFrames >= 4)
		{
			++ShotIndex;
			Phase = EPhase::MoveCamera;
			PhaseTime = 0.0;
		}
		return;

	default:
		return;
	}
}

// ------------------------------------------------------------------------------------------------ results

void AGTLookCheckDirector::WriteResults()
{
	TSharedPtr<FJsonObject> Root = MakeShared<FJsonObject>();
	Root->SetStringField(TEXT("schema"), TEXT("groundtruth.lookcheck/1"));
	Root->SetStringField(TEXT("variant"), Variant);
	Root->SetStringField(TEXT("map"), GetWorld() ? GetWorld()->GetMapName() : FString());
	Root->SetStringField(TEXT("data"), DataFile);
	Root->SetNumberField(TEXT("sse"), Sse);
	Root->SetNumberField(TEXT("water_level_m"), WaterLevelM);
	Root->SetBoolField(TEXT("floor_visible"), bShowFloor);
	Root->SetStringField(TEXT("rhi"), GDynamicRHI ? FString(GDynamicRHI->GetName()) : FString());
	Root->SetStringField(TEXT("result"), FailReason.IsEmpty() ? TEXT("OK") : TEXT("FAIL"));
	Root->SetStringField(TEXT("error"), FailReason);
	auto Strings = [](const TArray<FString>& In)
	{
		TArray<TSharedPtr<FJsonValue>> Out;
		for (const FString& S : In) Out.Add(MakeShared<FJsonValueString>(S));
		return Out;
	};
	Root->SetArrayField(TEXT("applied"), Strings(Applied));
	Root->SetArrayField(TEXT("warnings"), Strings(Warnings));
	Root->SetArrayField(TEXT("load_failures"), Strings(LoadFailures));
	Root->SetArrayField(TEXT("heights"), HeightRows);
	TArray<TSharedPtr<FJsonValue>> ShotRows;
	TArray<double> AllAvg, AllGpu;
	for (const FGTLookShotResult& R : ShotResults)
	{
		TSharedPtr<FJsonObject> O = MakeShared<FJsonObject>();
		O->SetStringField(TEXT("id"), R.Id);
		O->SetStringField(TEXT("file"), R.File);
		O->SetBoolField(TEXT("settled"), R.bSettled);
		O->SetNumberField(TEXT("wait_s"), R.WaitSeconds);
		O->SetNumberField(TEXT("frames"), R.Frames);
		O->SetNumberField(TEXT("avg_ms"), R.AvgMs);
		O->SetNumberField(TEXT("p95_ms"), R.P95Ms);
		O->SetNumberField(TEXT("avg_gpu_ms"), R.AvgGpuMs);
		O->SetNumberField(TEXT("avg_game_ms"), R.AvgGameMs);
		O->SetNumberField(TEXT("avg_render_ms"), R.AvgRenderMs);
		ShotRows.Add(MakeShared<FJsonValueObject>(O));
		if (R.Frames > 0) { AllAvg.Add(R.AvgMs); AllGpu.Add(R.AvgGpuMs); }
	}
	Root->SetArrayField(TEXT("shots"), ShotRows);
	Root->SetNumberField(TEXT("mean_of_shot_avg_ms"), Mean(AllAvg));
	Root->SetNumberField(TEXT("mean_of_shot_gpu_ms"), Mean(AllGpu));
	FString Text;
	const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Text);
	FJsonSerializer::Serialize(Root.ToSharedRef(), Writer);
	const FString Path = FPaths::Combine(OutputDir(), TEXT("results.json"));
	FFileHelper::SaveStringToFile(Text, *Path);
	UE_LOG(LogGTLook, Display, TEXT("GTLOOK RESULT %s variant=%s shots=%d mean_avg=%.2fms mean_gpu=%.2fms results=%s"),
		FailReason.IsEmpty() ? TEXT("OK") : TEXT("FAIL"), *Variant, ShotResults.Num(), Mean(AllAvg), Mean(AllGpu), *Path);
	for (const FString& A : Applied) UE_LOG(LogGTLook, Display, TEXT("GTLOOK applied: %s"), *A);
	for (const FString& W : Warnings) UE_LOG(LogGTLook, Warning, TEXT("GTLOOK warning: %s"), *W);
}

void AGTLookCheckDirector::Finish(const FString& Error)
{
	FailReason = Error;
	if (!Error.IsEmpty())
	{
		UE_LOG(LogGTLook, Error, TEXT("GTLOOK FAIL: %s"), *Error);
	}
	Phase = EPhase::Done;
	WriteResults();
	if (!bKeepOpen)
	{
		FPlatformMisc::RequestExit(false, TEXT("GTLookCheck"));
	}
}
