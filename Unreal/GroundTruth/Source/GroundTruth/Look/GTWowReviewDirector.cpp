// Ground Truth - WS7 (gt-look). See GTWowReviewDirector.h and Docs/GroundTruth/LOOK.md section 8.

#include "Look/GTWowReviewDirector.h"

#include "Async/Async.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Camera/PlayerCameraManager.h"
#include "Cesium3DTileset.h"
#include "Cesium3DTilesetLoadFailureDetails.h"
#include "CesiumGeoreference.h"
#include "CesiumRasterOverlay.h"
#include "CesiumRasterOverlayLoadFailureDetails.h"
#include "CesiumSunSky.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/Engine.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/ExponentialHeightFog.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformProcess.h"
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

DEFINE_LOG_CATEGORY(LogGTWow);

namespace
{
	constexpr int64 CesiumWorldTerrainAsset = 1;
	constexpr int64 GooglePhotorealisticAsset = 2275207;
	const FName CwtTag(TEXT("gt:tileset:cwt"));
	const FName GoogleTag(TEXT("gt:tileset:google-picture-only"));

	bool ReadVec3(const TSharedPtr<FJsonObject>& Obj, const TCHAR* Field, FVector& Out)
	{
		const TArray<TSharedPtr<FJsonValue>>* A = nullptr;
		if (!Obj->TryGetArrayField(Field, A) || !A || A->Num() < 3) return false;
		Out = FVector((*A)[0]->AsNumber(), (*A)[1]->AsNumber(), (*A)[2]->AsNumber());
		return true;
	}

	double MeanOf(const TArray<double>& V)
	{
		double S = 0.0;
		for (double X : V) S += X;
		return V.Num() ? S / V.Num() : 0.0;
	}
}

AGTWowReviewDirector::AGTWowReviewDirector()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bStartWithTickEnabled = true;
	PrimaryActorTick.TickGroup = TG_PostUpdateWork;
	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
}

void AGTWowReviewDirector::BeginPlay()
{
	Super::BeginPlay();
	const TCHAR* Cmd = FCommandLine::Get();
	ViewsFile = FPaths::Combine(FPaths::ProjectContentDir(), TEXT("GroundTruth/Look/wow_views.json"));
	FParse::Value(Cmd, TEXT("GTWowViews="), ViewsFile);
	FParse::Value(Cmd, TEXT("GTWowVariant="), Variant);
	Variant = Variant.ToLower();
	FParse::Value(Cmd, TEXT("GTWowOut="), OutDir);
	FString Sites;
	if (FParse::Value(Cmd, TEXT("GTWowSites="), Sites))
	{
		Sites.ParseIntoArray(SiteFilter, TEXT(","), true);
	}
	FParse::Value(Cmd, TEXT("GTWowSSE="), Sse);
	FParse::Value(Cmd, TEXT("GTWowTimeout="), TimeoutSeconds);
	FParse::Value(Cmd, TEXT("GTWowMaxMinutes="), MaxMinutes);
	bKeepMapSun = FParse::Param(Cmd, TEXT("GTWowKeepMapSun"));
	bNoFog = FParse::Param(Cmd, TEXT("GTWowNoFog"));
	bStars = FParse::Param(Cmd, TEXT("GTWowStars"));
	FParse::Value(Cmd, TEXT("GTWowEV="), ForceEv);
	FParse::Value(Cmd, TEXT("GTWowStarNits="), StarNits);
	FParse::Value(Cmd, TEXT("GTWowAtmGroundKm="), AtmGroundKm);
	FParse::Value(Cmd, TEXT("GTWowAP="), AerialScale);
	FParse::Value(Cmd, TEXT("GTWowAtmH="), AtmHeightKm);
	FParse::Value(Cmd, TEXT("GTWowMie="), MieScale);

	// Self-quit watchdog on its own thread: the process ends even if the game thread stalls (no external kill is used).
	WatchdogStop = MakeShared<FThreadSafeBool, ESPMode::ThreadSafe>(false);
	{
		TSharedPtr<FThreadSafeBool, ESPMode::ThreadSafe> Stop = WatchdogStop;
		const double Seconds = FMath::Max(1.0, MaxMinutes) * 60.0;
		Async(EAsyncExecution::Thread, [Stop, Seconds]()
		{
			const double Start = FPlatformTime::Seconds();
			while (!*Stop)
			{
				if (FPlatformTime::Seconds() - Start > Seconds)
				{
					UE_LOG(LogGTWow, Error, TEXT("GTWOW watchdog: %.0f s elapsed, forcing exit"), Seconds);
					GLog->Flush();
					FPlatformMisc::RequestExit(true, TEXT("GTWowWatchdog"));
					return;
				}
				FPlatformProcess::Sleep(1.0f);
			}
		});
	}

	if (Variant != TEXT("cwt") && Variant != TEXT("google"))
	{
		Finish(FString::Printf(TEXT("unknown variant '%s' (cwt or google)"), *Variant));
		return;
	}
	const FString SavedFull = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir());
	if (OutDir.IsEmpty())
	{
		OutDir = FPaths::Combine(SavedFull, TEXT("GroundTruth/WowReview"), FDateTime::UtcNow().ToString(TEXT("%Y%m%d-%H%M%S")));
	}
	OutDir = FPaths::ConvertRelativePathToFull(OutDir);
	if (!OutDir.StartsWith(SavedFull))
	{
		Finish(TEXT("-GTWowOut must be inside the project's Saved/ folder"));
		return;
	}
	IFileManager::Get().MakeDirectory(*OutDir, true);
	FString Error;
	if (!LoadViews(Error))
	{
		Finish(Error);
		return;
	}
	TilesetFailureHandle = OnCesium3DTilesetLoadFailure.AddUObject(this, &AGTWowReviewDirector::OnTilesetFailure);
	OverlayFailureHandle = OnCesiumRasterOverlayLoadFailure.AddUObject(this, &AGTWowReviewDirector::OnOverlayFailure);
	UE_LOG(LogGTWow, Display, TEXT("GTWOW start variant=%s views=%d sse=%.1f timeout=%.0fs out=%s"), *Variant, Views.Num(), Sse, TimeoutSeconds, *OutDir);
}

void AGTWowReviewDirector::EndPlay(const EEndPlayReason::Type Reason)
{
	if (WatchdogStop.IsValid()) *WatchdogStop = true;
	if (TilesetFailureHandle.IsValid()) OnCesium3DTilesetLoadFailure.Remove(TilesetFailureHandle);
	if (OverlayFailureHandle.IsValid()) OnCesiumRasterOverlayLoadFailure.Remove(OverlayFailureHandle);
	Super::EndPlay(Reason);
}

bool AGTWowReviewDirector::LoadViews(FString& OutError)
{
	FString Text;
	if (!FFileHelper::LoadFileToString(Text, *ViewsFile))
	{
		OutError = FString::Printf(TEXT("views file not found: %s (run Scripts/look_wow_views.py)"), *ViewsFile);
		return false;
	}
	TSharedPtr<FJsonObject> Root;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Text);
	if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid())
	{
		OutError = TEXT("views file is not valid JSON");
		return false;
	}
	const bool bGoogle = Variant == TEXT("google");
	const TArray<TSharedPtr<FJsonValue>>* SitesArr = nullptr;
	if (!Root->TryGetArrayField(TEXT("sites"), SitesArr) || !SitesArr)
	{
		OutError = TEXT("views file has no sites");
		return false;
	}
	for (const TSharedPtr<FJsonValue>& SV : *SitesArr)
	{
		const TSharedPtr<FJsonObject> SO = SV->AsObject();
		if (!SO.IsValid()) continue;
		FString SiteId, SiteName;
		SO->TryGetStringField(TEXT("id"), SiteId);
		SO->TryGetStringField(TEXT("name"), SiteName);
		if (SiteFilter.Num() > 0 && !SiteFilter.Contains(SiteId)) continue;
		FVector Origin;
		if (!ReadVec3(SO, TEXT("origin"), Origin)) continue;
		const TArray<TSharedPtr<FJsonValue>>* VArr = nullptr;
		if (!SO->TryGetArrayField(TEXT("views"), VArr) || !VArr) continue;
		for (const TSharedPtr<FJsonValue>& VV : *VArr)
		{
			const TSharedPtr<FJsonObject> VO = VV->AsObject();
			if (!VO.IsValid()) continue;
			FGTWowView V;
			V.SiteId = SiteId;
			V.SiteName = SiteName;
			V.Origin = Origin;
			VO->TryGetStringField(TEXT("id"), V.ViewId);
			double Lon = 0, Lat = 0, H = 0;
			VO->TryGetNumberField(TEXT("lon"), Lon);
			VO->TryGetNumberField(TEXT("lat"), Lat);
			VO->TryGetNumberField(TEXT("height_m"), H);
			FVector Target;
			ReadVec3(VO, TEXT("target"), Target);
			if (!bGoogle)
			{
				// Milford: the Cesium World Terrain eye clears the raw raster's lid on the same line and heading
				double HC = 0;
				if (VO->TryGetNumberField(TEXT("height_cwt_m"), HC)) H = HC;
				FVector TC;
				if (ReadVec3(VO, TEXT("target_cwt"), TC)) Target = TC;
			}
			V.CameraLLH = FVector(Lon, Lat, H);
			double Agl = 0.0;
			VO->TryGetNumberField(TEXT("agl_m"), Agl);
			V.GroundM = H - Agl;
			V.TargetLLH = Target;
			VO->TryGetNumberField(TEXT("fov_deg"), V.FovDeg);
			VO->TryGetNumberField(TEXT("heading_deg"), V.HeadingDeg);
			VO->TryGetNumberField(TEXT("ev"), V.Ev);
			const TSharedPtr<FJsonObject>* Sun = nullptr;
			if (VO->TryGetObjectField(TEXT("sun"), Sun) && Sun)
			{
				(*Sun)->TryGetNumberField(TEXT("year"), V.Year);
				(*Sun)->TryGetNumberField(TEXT("month"), V.Month);
				(*Sun)->TryGetNumberField(TEXT("day"), V.Day);
				V.bHasSun = (*Sun)->TryGetNumberField(TEXT("utc_hours"), V.UtcHours);
			}
			Views.Add(V);
		}
	}
	if (Views.Num() == 0)
	{
		OutError = TEXT("no views selected");
		return false;
	}
	return true;
}

void AGTWowReviewDirector::BootWorld()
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
	if (TActorIterator<ACesiumSunSky> It(World); It)
	{
		SunSky = *It;
	}
	if (SunSky)
	{
		// These CesiumSunSky properties are protected; set them through reflection (they are UPROPERTYs).
		auto SetNum = [this](const TCHAR* Name, double Value)
		{
			if (FMath::IsNaN(Value)) return;
			FProperty* P = ACesiumSunSky::StaticClass()->FindPropertyByName(FName(Name));
			if (const FDoubleProperty* D = CastField<FDoubleProperty>(P)) { D->SetPropertyValue_InContainer(SunSky.Get(), Value); }
			else if (const FFloatProperty* F = CastField<FFloatProperty>(P)) { F->SetPropertyValue_InContainer(SunSky.Get(), static_cast<float>(Value)); }
			else { Warnings.Add(FString::Printf(TEXT("sunsky property %s not found"), Name)); }
		};
		SetNum(TEXT("CircumscribedGroundHeight"), AtmGroundKm);
		SetNum(TEXT("AerialPerspectiveViewDistanceScale"), AerialScale);
		SetNum(TEXT("AtmosphereHeight"), AtmHeightKm);
		if (!FMath::IsNaN(MieScale) && SunSky->SkyAtmosphere) SunSky->SkyAtmosphere->SetMieScatteringScale(static_cast<float>(MieScale));
	}
	if (!SunSky) Warnings.Add(TEXT("no CesiumSunSky in the map: the time of day cannot be set"));
	for (TActorIterator<AExponentialHeightFog> It(World); It; ++It)
	{
		Fog = *It;
		if (Fog->GetRootComponent()) Fog->GetRootComponent()->SetMobility(EComponentMobility::Movable);
		if (bNoFog) Fog->SetActorHiddenInGame(true);
	}
	if (bStars) SpawnStars();

	// Hide any gameplay greybox if this runs on a mission map (GT_WowReview has none).
	static const TCHAR* const GameplayTags[] = {TEXT("gt:floor"), TEXT("gt:route"), TEXT("gt:radar"), TEXT("gt:goal"), TEXT("gt:relay"), TEXT("gt:start")};
	for (TActorIterator<AActor> It(World); It; ++It)
	{
		for (const TCHAR* Tag : GameplayTags)
		{
			if (It->ActorHasTag(FName(Tag))) { It->SetActorHiddenInGame(true); break; }
		}
	}

	if (Variant == TEXT("google"))
	{
		if (Terrain)
		{
			// Runtime only (the map file is not changed): no Cesium World Terrain or Bing in a Google picture or its credits.
			Terrain->Destroy();
			Terrain = nullptr;
		}
		SpawnGoogle();
	}
	else if (!Terrain)
	{
		Warnings.Add(TEXT("no Cesium World Terrain tileset in the map (run on GT_WowReview)"));
	}
	else
	{
		Terrain->SetMaximumScreenSpaceError(Sse);
		Terrain->SetActorHiddenInGame(false);
		if (!Terrain->ShowCreditsOnScreen)
		{
			Terrain->ShowCreditsOnScreen = true;
			Terrain->RefreshTileset();
		}
	}

	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	Camera = World->SpawnActor<ACameraActor>(ACameraActor::StaticClass(), FVector(0, 0, 10000.0), FRotator(-10.0, 0.0, 0.0), Params);
	if (Camera && Camera->GetCameraComponent())
	{
		UCameraComponent* C = Camera->GetCameraComponent();
		C->bConstrainAspectRatio = false;
		C->PostProcessSettings.bOverride_AutoExposureSpeedUp = true;
		C->PostProcessSettings.AutoExposureSpeedUp = 10.0f;
		C->PostProcessSettings.bOverride_AutoExposureSpeedDown = true;
		C->PostProcessSettings.AutoExposureSpeedDown = 10.0f;
		C->PostProcessBlendWeight = 1.0f;
	}
	if (APlayerController* PC = World->GetFirstPlayerController())
	{
		if (APawn* Pawn = PC->GetPawn()) Pawn->SetActorHiddenInGame(true);
		PC->bAutoManageActiveCameraTarget = false;
		PC->SetViewTargetWithBlend(Camera, 0.0f);
	}
	if (GEngine) GEngine->Exec(World, TEXT("DisableAllScreenMessages"));
}

void AGTWowReviewDirector::SpawnGoogle()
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
	// Faster, more complete loads for a still picture: no sibling preloading (it never shows in a fixed view but keeps the
	// progress below 100%), more parallel requests, a larger cache. Picture quality (SSE) is unchanged.
	Google->PreloadSiblings = false;
	Google->MaximumSimultaneousTileLoads = 40;
	Google->MaximumCachedBytes = 1024ll * 1024 * 1024;
	Google->Tags.Add(GoogleTag);
	Google->FinishSpawning(FTransform::Identity);
}

void AGTWowReviewDirector::SpawnStars()
{
	UStaticMesh* Sphere = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Sphere.Sphere"));
	UMaterialInterface* Emissive = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/EngineMaterials/EmissiveMeshMaterial.EmissiveMeshMaterial"));
	if (!Sphere || !Emissive)
	{
		Warnings.Add(TEXT("stars: sphere or emissive material not found"));
		return;
	}
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	StarShell = GetWorld()->SpawnActor<AActor>(AActor::StaticClass(), FTransform::Identity, Params);
	UInstancedStaticMeshComponent* Ism = NewObject<UInstancedStaticMeshComponent>(StarShell, TEXT("Stars"));
	Ism->SetMobility(EComponentMobility::Movable);
	StarShell->SetRootComponent(Ism);
	Ism->SetStaticMesh(Sphere);
	UMaterialInstanceDynamic* M = UMaterialInstanceDynamic::Create(Emissive, StarShell);
	M->SetVectorParameterValue(TEXT("Color"), FLinearColor(0.85f, 0.92f, 1.0f) * static_cast<float>(StarNits));
	Ism->SetMaterial(0, M);
	Ism->SetCastShadow(false);
	Ism->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Ism->bAffectDistanceFieldLighting = false;
	Ism->bAffectDynamicIndirectLighting = false;
	Ism->bUseAsOccluder = false;
	Ism->RegisterComponent();
	// Shell radius 200,000 km (beyond any globe view); the unit sphere radius is 50 uu, so scale = R * angular radius / 50.
	constexpr double ShellR = 2.0e10;
	FRandomStream Rng(20261113);
	for (int32 I = 0; I < 1800; ++I)
	{
		const FVector Dir = Rng.GetUnitVector();
		const double Ang = FMath::Lerp(0.00035, 0.0010, FMath::Pow(Rng.FRand(), 3.0));   // mostly faint, a few brighter
		const double S = ShellR * Ang / 50.0;
		Ism->AddInstance(FTransform(FQuat::Identity, Dir * ShellR, FVector(S)), false);
	}
}

FVector AGTWowReviewDirector::LlhToWorld(const FVector& LonLatHeight) const
{
	if (!Georeference) return FVector::ZeroVector;
	const FVector Local = Georeference->TransformLongitudeLatitudeHeightPositionToUnreal(LonLatHeight);
	return Georeference->GetActorTransform().TransformPosition(Local);
}

void AGTWowReviewDirector::ApplyView(const FGTWowView& View)
{
	if (Georeference && View.SiteId != CurrentSite)
	{
		Georeference->SetOriginLongitudeLatitudeHeight(View.Origin);
		CurrentSite = View.SiteId;
		UE_LOG(LogGTWow, Display, TEXT("GTWOW site %s: georeference at lon %.5f lat %.5f h %.1f"), *View.SiteId, View.Origin.X, View.Origin.Y, View.Origin.Z);
	}
	if (SunSky && View.bHasSun && !bKeepMapSun)
	{
		SunSky->TimeZone = 0.0;                  // SolarTime is then UTC
		SunSky->UseDaylightSavingTime = false;
		SunSky->Year = View.Year;
		SunSky->Month = View.Month;
		SunSky->Day = View.Day;
		SunSky->SolarTime = View.UtcHours;
		SunSky->UpdateSun();
	}
	if (!Camera) return;
	const FVector Pos = LlhToWorld(View.CameraLLH);
	const FVector Target = LlhToWorld(View.TargetLLH);
	// Up = the ellipsoid normal at the eye (east-south-up frame of the georeference)
	const FTransform T = Georeference ? Georeference->GetActorTransform() : FTransform::Identity;
	FVector Up = FVector::UpVector;
	if (Georeference)
	{
		const FMatrix Esu = Georeference->ComputeEastSouthUpToUnrealTransformation(T.InverseTransformPosition(Pos));
		Up = T.TransformVectorNoScale(Esu.GetUnitAxis(EAxis::Z)).GetSafeNormal();
	}
	if (StarShell) StarShell->SetActorLocation(Pos);
	if (UCameraComponent* Cc = Camera->GetCameraComponent())
	{
		const double Ev = FMath::IsNaN(View.Ev) ? ForceEv : View.Ev;
		if (!FMath::IsNaN(Ev))
		{
			// Fixed exposure: min = max brightness (EV100 with the extended luminance range) and no bias, so the globe never hunts.
			FPostProcessSettings& P = Cc->PostProcessSettings;
			P.bOverride_AutoExposureMinBrightness = true;
			P.bOverride_AutoExposureMaxBrightness = true;
			P.bOverride_AutoExposureBias = true;
			P.AutoExposureMinBrightness = static_cast<float>(Ev);
			P.AutoExposureMaxBrightness = static_cast<float>(Ev);
			P.AutoExposureBias = 0.0f;
		}
	}
	if (Fog && !bNoFog)
	{
		// The mission maps' height fog sits at the mission's ground; keep it at the ground under this view the same way
		// (otherwise terrain below the anchor sits in exponentially thick fog).
		const FVector Ground = LlhToWorld(FVector(View.CameraLLH.X, View.CameraLLH.Y, View.GroundM));
		Fog->SetActorLocation(FVector(Ground.X, Ground.Y, Ground.Z));
	}
	const FVector Forward = (Target - Pos).GetSafeNormal();
	Camera->SetActorLocationAndRotation(Pos, FRotationMatrix::MakeFromXZ(Forward, Up).Rotator());
	if (UCameraComponent* C = Camera->GetCameraComponent()) C->SetFieldOfView(static_cast<float>(View.FovDeg));
	if (APlayerController* PC = GetWorld()->GetFirstPlayerController())
	{
		if (PC->GetViewTarget() != Camera) PC->SetViewTargetWithBlend(Camera, 0.0f);
		if (PC->PlayerCameraManager) PC->PlayerCameraManager->SetViewTarget(Camera);
	}
}

float AGTWowReviewDirector::VisibleProgress() const
{
	if (Google) return Google->GetLoadProgress();
	if (Terrain) return Terrain->GetLoadProgress();
	return 0.0f;
}

bool AGTWowReviewDirector::TilesSettled() const
{
	return VisibleProgress() >= 99.99f;
}

FString AGTWowReviewDirector::PngPath(const FGTWowView& V) const
{
	return FPaths::Combine(OutDir, V.SiteId, FString::Printf(TEXT("%s_%s.png"), *Variant, *V.ViewId));
}

FString AGTWowReviewDirector::SidecarPath(const FGTWowView& V) const
{
	return FPaths::Combine(OutDir, V.SiteId, FString::Printf(TEXT("%s_%s.json"), *Variant, *V.ViewId));
}

void AGTWowReviewDirector::OnTilesetFailure(const FCesium3DTilesetLoadFailureDetails& Details)
{
	const ACesium3DTileset* Failed = Details.Tileset.Get();
	// The message can carry request URLs; record the type and HTTP status only.
	const FString Line = FString::Printf(TEXT("%s tileset type=%d http=%d"), Failed && Failed == Google ? TEXT("google") : TEXT("terrain"),
		static_cast<int32>(Details.Type), Details.HttpStatusCode);
	ViewFailures.Add(Line);
	AllFailures.AddUnique(Line);
	UE_LOG(LogGTWow, Error, TEXT("GTWOW load failure: %s"), *Line);
}

void AGTWowReviewDirector::OnOverlayFailure(const FCesiumRasterOverlayLoadFailureDetails& Details)
{
	const FString Line = FString::Printf(TEXT("imagery overlay type=%d http=%d"), static_cast<int32>(Details.Type), Details.HttpStatusCode);
	ViewFailures.Add(Line);
	AllFailures.AddUnique(Line);
	UE_LOG(LogGTWow, Error, TEXT("GTWOW load failure: %s"), *Line);
}

void AGTWowReviewDirector::WriteSidecar()
{
	const FGTWowView& V = Views[ViewIndex];
	TSharedPtr<FJsonObject> O = MakeShared<FJsonObject>();
	O->SetStringField(TEXT("schema"), TEXT("groundtruth.wowreview.view/1"));
	O->SetStringField(TEXT("site"), V.SiteId);
	O->SetStringField(TEXT("view"), V.ViewId);
	O->SetStringField(TEXT("variant"), Variant);
	O->SetStringField(TEXT("picture"), Variant == TEXT("google")
		? TEXT("Google Photorealistic 3D Tiles (Cesium ion 2275207), picture only")
		: TEXT("Cesium World Terrain (ion 1) + Bing Maps aerial (ion 2)"));
	O->SetStringField(TEXT("file"), FPaths::GetCleanFilename(PngPath(V)));
	O->SetBoolField(TEXT("settled"), bSettled);
	O->SetNumberField(TEXT("wait_s"), WaitSeconds);
	O->SetNumberField(TEXT("load_progress_pct"), ProgressAtCapture);
	O->SetNumberField(TEXT("frames"), FrameMs.Num());
	O->SetNumberField(TEXT("avg_frame_ms"), MeanOf(FrameMs));
	O->SetNumberField(TEXT("avg_gpu_ms"), MeanOf(GpuMs));
	O->SetNumberField(TEXT("sse"), Sse);
	O->SetNumberField(TEXT("fov_deg"), V.FovDeg);
	TArray<TSharedPtr<FJsonValue>> Cam = {MakeShared<FJsonValueNumber>(V.CameraLLH.X), MakeShared<FJsonValueNumber>(V.CameraLLH.Y), MakeShared<FJsonValueNumber>(V.CameraLLH.Z)};
	O->SetArrayField(TEXT("camera_llh"), Cam);
	O->SetNumberField(TEXT("heading_deg"), V.HeadingDeg);
	if (SunSky && !bKeepMapSun)
	{
		O->SetStringField(TEXT("sun_utc"), FString::Printf(TEXT("%04d-%02d-%02d %05.2f h UTC"), V.Year, V.Month, V.Day, V.UtcHours));
		// The sun sky's computed angles are protected; read them through reflection (they are UPROPERTYs).
		auto ReadDouble = [this](const TCHAR* Name)
		{
			const FDoubleProperty* P = FindFProperty<FDoubleProperty>(ACesiumSunSky::StaticClass(), FName(Name));
			return P ? P->GetPropertyValue_InContainer(SunSky.Get()) : -999.0;
		};
		O->SetNumberField(TEXT("sun_elevation_deg"), ReadDouble(TEXT("CorrectedElevation")));
		O->SetNumberField(TEXT("sun_azimuth_deg"), ReadDouble(TEXT("Azimuth")));
	}
	TArray<TSharedPtr<FJsonValue>> F;
	for (const FString& S : ViewFailures) F.Add(MakeShared<FJsonValueString>(S));
	O->SetArrayField(TEXT("load_failures"), F);
	FString Text;
	const TSharedRef<TJsonWriter<>> W = TJsonWriterFactory<>::Create(&Text);
	FJsonSerializer::Serialize(O.ToSharedRef(), W);
	FFileHelper::SaveStringToFile(Text, *SidecarPath(V));
}

void AGTWowReviewDirector::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (Phase == EPhase::Done) return;
	PhaseTime += DeltaSeconds;
	// Stop file from the run script's disk and cache guard: quit cleanly at once (finished views stay; the folder resumes).
	StopCheck += DeltaSeconds;
	if (StopCheck >= 1.0)
	{
		StopCheck = 0.0;
		if (IFileManager::Get().FileExists(*FPaths::Combine(OutDir, TEXT("STOP"))))
		{
			Finish(TEXT("STOP file present (disk or cache guard in look_run_wow.sh)"));
			return;
		}
	}

	switch (Phase)
	{
	case EPhase::Boot:
		if (PhaseTime < 0.5) return;
		BootWorld();
		Phase = EPhase::NextView;
		PhaseTime = 0.0;
		return;

	case EPhase::NextView:
	{
		++ViewIndex;
		while (ViewIndex < Views.Num() && IFileManager::Get().FileExists(*PngPath(Views[ViewIndex])) &&
			IFileManager::Get().FileExists(*SidecarPath(Views[ViewIndex])))
		{
			++Skipped;
			++ViewIndex;
		}
		if (ViewIndex >= Views.Num())
		{
			Finish(FString());
			return;
		}
		const bool bNewSite = Views[ViewIndex].SiteId != CurrentSite;
		ApplyView(Views[ViewIndex]);
		ViewFailures.Reset();
		SettledFor = 0.0;
		// After a re-anchor the old site's tiles are still "loaded"; give the new site's tiles time to be requested.
		WaitSeconds = bNewSite ? -2.0 : 0.0;
		Phase = EPhase::WaitTiles;
		PhaseTime = 0.0;
		return;
	}

	case EPhase::WaitTiles:
		SettledFor = (PhaseTime >= 2.0 && TilesSettled()) ? SettledFor + DeltaSeconds : 0.0;
		if ((PhaseTime >= (WaitSeconds < 0.0 ? 6.0 : 4.0) && SettledFor >= 1.5) || PhaseTime >= TimeoutSeconds)
		{
			bSettled = SettledFor >= 1.5;
			WaitSeconds = PhaseTime;
			if (!bSettled)
			{
				Warnings.Add(FString::Printf(TEXT("%s/%s: not settled after %.0f s (%.1f%%)"), *Views[ViewIndex].SiteId, *Views[ViewIndex].ViewId,
					PhaseTime, VisibleProgress()));
			}
			FrameMs.Reset();
			GpuMs.Reset();
			Phase = EPhase::Measure;
			PhaseTime = 0.0;
		}
		return;

	case EPhase::Measure:
		FrameMs.Add(DeltaSeconds * 1000.0);
		GpuMs.Add(FPlatformTime::ToMilliseconds(RHIGetGPUFrameCycles(0)));
		if (PhaseTime >= 1.0)
		{
			ProgressAtCapture = VisibleProgress();
			const FString Png = PngPath(Views[ViewIndex]);
			IFileManager::Get().MakeDirectory(*FPaths::GetPath(Png), true);
			FScreenshotRequest::RequestScreenshot(Png, true, false);   // with UI: the on-screen credits
			UE_LOG(LogGTWow, Display, TEXT("GTWOW view %s/%s %s: settled=%s wait=%.1fs load=%.1f%% avg=%.1fms gpu=%.1fms failures=%d -> %s"),
				*Views[ViewIndex].SiteId, *Views[ViewIndex].ViewId, *Variant, bSettled ? TEXT("yes") : TEXT("no"), WaitSeconds, ProgressAtCapture,
				MeanOf(FrameMs), MeanOf(GpuMs), ViewFailures.Num(), *Png);
			CaptureFrames = 0;
			Phase = EPhase::Capture;
			PhaseTime = 0.0;
		}
		return;

	case EPhase::Capture:
		// The screenshot is written a frame or two later; the sidecar marks the view as done (resume skips it).
		if (++CaptureFrames >= 6 && (IFileManager::Get().FileExists(*PngPath(Views[ViewIndex])) || PhaseTime > 10.0))
		{
			WriteSidecar();
			++Captured;
			Phase = EPhase::NextView;
			PhaseTime = 0.0;
		}
		return;

	default:
		return;
	}
}

void AGTWowReviewDirector::Finish(const FString& Error)
{
	Phase = EPhase::Done;
	if (!Error.IsEmpty()) UE_LOG(LogGTWow, Error, TEXT("GTWOW FAIL: %s"), *Error);
	for (const FString& W : Warnings) UE_LOG(LogGTWow, Warning, TEXT("GTWOW warning: %s"), *W);
	for (const FString& F : AllFailures) UE_LOG(LogGTWow, Warning, TEXT("GTWOW failure seen: %s"), *F);
	UE_LOG(LogGTWow, Display, TEXT("GTWOW RESULT %s variant=%s captured=%d skipped=%d of %d out=%s"), Error.IsEmpty() ? TEXT("OK") : TEXT("FAIL"),
		*Variant, Captured, Skipped, Views.Num(), *OutDir);
	if (WatchdogStop.IsValid()) *WatchdogStop = true;
	GLog->Flush();
	FPlatformMisc::RequestExit(false, TEXT("GTWowReview"));
}
