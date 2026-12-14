#include "Look/GTFlyoverCaptureSubsystem.h"

#include <string>

#include "Arcade/GTArcadeFlyover.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Cesium3DTileset.h"
#include "CesiumGeoreference.h"
#include "CesiumSampleHeightResult.h"
#include "CesiumSunSky.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/ExponentialHeightFogComponent.h"
#include "Components/PrimitiveComponent.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Components/VolumetricCloudComponent.h"
#include "Engine/ExponentialHeightFog.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Flow/GTFlowDirector.h"
#include "GameFramework/HUD.h"
#include "GameFramework/PlayerController.h"
#include "GroundTruth.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformTime.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/CoreMisc.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"
#include "UObject/UObjectIterator.h"

namespace
{
	constexpr int64 kGoogleAssetId = 2275207;      // Google Photorealistic 3D Tiles (ion), picture only
	constexpr int32 kProfilePoints = 320;

	bool GTFlyIsTerrainOwner(const AActor* Owner)
	{
		if (!Owner) { return false; }
		if (Owner->IsA<ACesium3DTileset>() || Owner->IsA<ACesiumSunSky>()) { return true; }
		const FString Name = Owner->GetClass()->GetName();
		return Name.Contains(TEXT("Sky")) || Name.Contains(TEXT("Fog")) || Name.Contains(TEXT("Atmosphere")) || Name.Contains(TEXT("Cloud")) || Name.Contains(TEXT("Light")) || Name.Contains(TEXT("PostProcess"));
	}

	const GTArcade::Flyover::FSpec* GTFlySpecFor(const FString& Id)
	{
		return GTArcade::Flyover::SpecFor(std::string(TCHAR_TO_UTF8(*Id.ToLower())));
	}

	FVector GTFlyLonLatHeight(const GTArcade::Flyover::FSpec& S, double EastM, double NorthM, double HeightM)
	{
		// WGS84 metres per degree at the origin's latitude (the usual series).
		const double Phi = FMath::DegreesToRadians(S.OriginLatDeg);
		const double MPerLat = 111132.92 - 559.82 * FMath::Cos(2.0 * Phi) + 1.175 * FMath::Cos(4.0 * Phi);
		const double MPerLon = 111412.84 * FMath::Cos(Phi) - 93.5 * FMath::Cos(3.0 * Phi);
		const double Lat = S.OriginLatDeg + NorthM / MPerLat;
		const double Lon = S.OriginLonDeg + EastM / MPerLon;
		return FVector(Lon, Lat, HeightM);
	}
}

bool UGTFlyoverCaptureSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	const UWorld* World = Cast<UWorld>(Outer);
	FString Id;
	return Super::ShouldCreateSubsystem(Outer) && World && World->IsGameWorld() && !IsRunningCommandlet()
		&& FParse::Value(FCommandLine::Get(), TEXT("GTFlyover="), Id) && !Id.IsEmpty();
}

bool UGTFlyoverCaptureSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

TStatId UGTFlyoverCaptureSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UGTFlyoverCaptureSubsystem, STATGROUP_Tickables);
}

void UGTFlyoverCaptureSubsystem::Quit(const TCHAR* Why)
{
	UE_LOG(LogGroundTruth, Display, TEXT("GTFLYOVER: %s; quitting."), Why);
	Stage = EStage::Done;
	FPlatformMisc::RequestExit(false);
}

float UGTFlyoverCaptureSubsystem::MinTilesetProgress(int32& OutCount) const
{
	float Min = 100.0f;
	OutCount = 0;
	if (Google) { ++OutCount; Min = Google->GetLoadProgress(); }
	return Min;
}

void UGTFlyoverCaptureSubsystem::HideEverythingButTerrain() const
{
	const UWorld* World = GetWorld();
	for (TObjectIterator<UPrimitiveComponent> It; It; ++It)
	{
		UPrimitiveComponent* C = *It;
		if (C->GetWorld() != World || !C->IsRegistered()) { continue; }
		const AActor* Owner = C->GetOwner();
		if (Owner == Camera || GTFlyIsTerrainOwner(Owner)) { continue; }
		if (C->IsVisible() || !C->bHiddenInGame) { C->SetVisibility(false, true); C->SetHiddenInGame(true, true); }
	}
}

bool UGTFlyoverCaptureSubsystem::SetupWorld()
{
	UWorld* World = GetWorld();
	const GTArcade::Flyover::FSpec* S = GTFlySpecFor(PlaceId);
	if (!S) { Quit(TEXT("no flyover path for that place id")); return false; }
	Spec = *S;
	Geo = ACesiumGeoreference::GetDefaultGeoreference(World);
	ACesium3DTileset* Terrain = nullptr;
	for (TActorIterator<ACesium3DTileset> It(World); It; ++It)
	{
		if (It->GetTilesetSource() == ETilesetSource::FromCesiumIon && It->GetIonAssetID() == 1) { Terrain = *It; break; }
	}
	if (!Geo || !Terrain) { return false; }   // the map is not up yet

	for (TActorIterator<AGTFlowDirector> It(World); It; ++It) { It->Destroy(); }   // no menus, no flow camera, no UI
	Geo->SetOriginPlacement(EOriginPlacement::CartographicOrigin);
	Geo->SetOriginLongitudeLatitudeHeight(FVector(S->OriginLonDeg, S->OriginLatDeg, S->OriginHeightM));

	// Everything else that streams is parked (the map's own tilesets: Cesium World Terrain, mission scenery); the picture is the Google tiles.
	for (TActorIterator<ACesium3DTileset> It(World); It; ++It) { It->SuspendUpdate = true; It->SetActorHiddenInGame(true); }
	ACesium3DTileset* G = World->SpawnActorDeferred<ACesium3DTileset>(ACesium3DTileset::StaticClass(), FTransform::Identity, nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
	if (!G) { Quit(TEXT("could not spawn the Google tileset")); return false; }
	G->Tags.Add(FName(TEXT("gt:tileset:google-picture-only")));
	G->SetTilesetSource(ETilesetSource::FromCesiumIon);
	G->SetIonAssetID(kGoogleAssetId);
	const FString Token = Terrain->GetIonAccessToken();   // handed over in memory, never logged
	if (!Token.IsEmpty()) { G->SetIonAccessToken(Token); }
	if (Terrain->GetCesiumIonServer()) { G->SetCesiumIonServer(Terrain->GetCesiumIonServer()); }
	G->SetGeoreference(TSoftObjectPtr<ACesiumGeoreference>(Geo));
	double Sse = 2.0;   // a render, not a game: much finer than the game's 16
	FParse::Value(FCommandLine::Get(), TEXT("GTFlyoverSse="), Sse);
	G->SetCreatePhysicsMeshes(false);
	G->EnableFogCulling = false;           // the far tiles up to the horizon stay (a black gap opened between the last tile and the sky)
	G->EnableOcclusionCulling = false;
	G->EnforceCulledScreenSpaceError = false;
	G->SetMaximumScreenSpaceError(Sse);
	G->MaximumCachedBytes = 4ll * 1024 * 1024 * 1024;
	G->MaximumSimultaneousTileLoads = 40;
	G->FinishSpawning(FTransform::Identity);
	Google = G;

	// The light: the path's date and solar time at the place (CesiumSunSky works the sun out from the georeference's place).
	for (TActorIterator<ACesiumSunSky> It(World); It; ++It)
	{
		if (It->IsHidden()) { continue; }
		It->TimeZone = S->TimeZone;
		It->UseDaylightSavingTime = false;
		It->Month = static_cast<int32>(S->SunMonth);
		It->Day = static_cast<int32>(S->SunDay);
		double Solar = S->SolarTime;
		FParse::Value(FCommandLine::Get(), TEXT("GTFlyoverSolarTime="), Solar);
		It->SolarTime = Solar;
		It->UpdateSun();
		// No distance haze: the Google tiles already carry their own photographed air, and the sky's aerial perspective
		// (plus the map's height fog) paints a pale band that starts at a fixed distance from the camera.
		if (USkyAtmosphereComponent* Sky = It->SkyAtmosphere) { Sky->SetAerialPespectiveViewDistanceScale(0.0f); Sky->SetGroundAlbedo(FColor(95, 118, 128)); }   // the albedo: the strip between the last tile and the sky's horizon was black; it now takes the colour of the far land
		for (TActorIterator<AExponentialHeightFog> Fg(World); Fg; ++Fg) { if (UExponentialHeightFogComponent* FC = Fg->GetComponent()) { FC->SetFogDensity(0.0f); FC->SetVisibility(false); } }
		if (S->FogDensity > 0.0)
		{
			// Valley mist for a mountain: the map's own height fog, thin, lying up to FogTopM (the actor's height is where its density is highest).
			for (TActorIterator<AExponentialHeightFog> Fg(World); Fg; ++Fg)
			{
				UExponentialHeightFogComponent* FC = Fg->GetComponent();
				if (!FC) { continue; }
				const FVector Top = Geo ? Geo->TransformLongitudeLatitudeHeightPositionToUnreal(FVector(S->OriginLonDeg, S->OriginLatDeg, S->FogTopM)) : FVector::ZeroVector;
				Fg->SetActorLocation(Geo ? Geo->GetActorTransform().TransformPosition(Top) : FVector::ZeroVector);
				FC->SetFogDensity(static_cast<float>(S->FogDensity));
				FC->SetFogHeightFalloff(static_cast<float>(S->FogFalloff));
				FC->SetFogMaxOpacity(static_cast<float>(S->FogMaxOpacity));
				FC->SetStartDistance(0.0f);
				FC->SetVisibility(true);
				UE_LOG(LogGroundTruth, Display, TEXT("GTFLYOVER: valley mist density %.4f falloff %.2f top %.0f m"), S->FogDensity, S->FogFalloff, S->FogTopM);
				break;
			}
		}
		if (S->CloudBottomKm > 0.0)
		{
			AVolumetricCloud* Cl = World->SpawnActor<AVolumetricCloud>(AVolumetricCloud::StaticClass(), FTransform::Identity);
			UVolumetricCloudComponent* CC = Cl ? Cl->FindComponentByClass<UVolumetricCloudComponent>() : nullptr;
			UMaterialInterface* M = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/EngineSky/VolumetricClouds/m_SimpleVolumetricCloud_Inst.m_SimpleVolumetricCloud_Inst"));
			if (CC && M)
			{
				// World-anchored clouds with real depth: a thick layer lying among the peaks, frozen (no wind: a drift would break the loop's seam and look like the clouds following the camera), traced with more
				// samples so the edges are lit and soft rather than flat. The layer's altitude is above the planet's surface in world space; nothing here follows the camera.
				UMaterialInstanceDynamic* Mid = UMaterialInstanceDynamic::Create(M, Cl);
				if (Mid)
				{
					Mid->SetVectorParameterValue(TEXT("CloudWind"), FLinearColor(0.0f, 0.0f, 0.0f, 0.0f));
					Mid->SetScalarParameterValue(TEXT("CloudWind"), 0.0f);
					{   // The wind controls live in material layers: find them by name (with their association) and stop every one, so the clouds hold still in the world.
						TArray<FMaterialParameterInfo> Inf; TArray<FGuid> Ids;
						Mid->GetAllScalarParameterInfo(Inf, Ids);
						for (const FMaterialParameterInfo& I : Inf)
						{
							float V = 0.0f; Mid->GetScalarParameterValue(I, V);
							const FString N = I.Name.ToString();
							UE_LOG(LogGroundTruth, Display, TEXT("GTFLYOVER: cloud scalar %s (assoc %d idx %d) = %.4f"), *N, static_cast<int32>(I.Association), I.Index, V);
							if (N.Contains(TEXT("Wind"), ESearchCase::IgnoreCase) || N.Contains(TEXT("Speed"), ESearchCase::IgnoreCase) || N.Contains(TEXT("Velocity"), ESearchCase::IgnoreCase) || N.Contains(TEXT("Movement"), ESearchCase::IgnoreCase)) { Mid->SetScalarParameterValueByInfo(I, 0.0f); }
						}
						TArray<FMaterialParameterInfo> VInf; TArray<FGuid> VIds;
						Mid->GetAllVectorParameterInfo(VInf, VIds);
						for (const FMaterialParameterInfo& I : VInf)
						{
							FLinearColor V; Mid->GetVectorParameterValue(I, V);
							const FString N = I.Name.ToString();
							UE_LOG(LogGroundTruth, Display, TEXT("GTFLYOVER: cloud vector %s (assoc %d idx %d) = %.3f %.3f %.3f %.3f"), *N, static_cast<int32>(I.Association), I.Index, V.R, V.G, V.B, V.A);
							if (N.Contains(TEXT("Wind"), ESearchCase::IgnoreCase)) { Mid->SetVectorParameterValueByInfo(I, FLinearColor(0, 0, 0, 0)); }
						}
					}
					double Cov = -99.0, Den = -99.0;
					FParse::Value(FCommandLine::Get(), TEXT("GTFlyoverCloudCoverage="), Cov);
					FParse::Value(FCommandLine::Get(), TEXT("GTFlyoverCloudDensity="), Den);
					if (Cov > -90.0) { Mid->SetScalarParameterValue(TEXT("Cloud_GlobalCoverage"), static_cast<float>(Cov)); }
					if (Den > -90.0) { Mid->SetScalarParameterValue(TEXT("Cloud_GlobalDensity"), static_cast<float>(Den)); }
					CC->SetMaterial(Mid);
				}
				else { CC->SetMaterial(M); }
				// The spec's altitudes are ellipsoidal; the layer's are above the sky planet's surface, which sits at the georeference origin's height.
				double CBot = S->CloudBottomKm, CHgt = S->CloudHeightKm;
				FParse::Value(FCommandLine::Get(), TEXT("GTFlyoverCloudBottomKm="), CBot);
				FParse::Value(FCommandLine::Get(), TEXT("GTFlyoverCloudHeightKm="), CHgt);
				CC->SetLayerBottomAltitude(static_cast<float>(FMath::Max(0.0, CBot - S->OriginHeightM / 1000.0)));
				CC->SetLayerHeight(static_cast<float>(CHgt));
				CC->SetViewSampleCountScale(1.6f);
				CC->SetShadowViewSampleCountScale(1.2f);
				CC->SetTracingStartMaxDistance(30.0f);   // km
				CC->SetTracingMaxDistance(40.0f);
			}
			UE_LOG(LogGroundTruth, Display, TEXT("GTFLYOVER: volumetric clouds %d mat %d, %.1f km + %.1f km"), CC != nullptr, M != nullptr, S->CloudBottomKm, S->CloudHeightKm);
		}
		UE_LOG(LogGroundTruth, Display, TEXT("GTFLYOVER: sun set to %02d-%02d solar time %.2f, zone %.1f"), It->Month, It->Day, It->SolarTime, It->TimeZone);
		break;
	}

	// The same fixed time step and off-window viewport target as Flow/GTWallCapture.
	FParse::Value(FCommandLine::Get(), TEXT("GTFlyoverFps="), Fps);
	Fps = FMath::Clamp(Fps, 10.0, 120.0);
	FParse::Value(FCommandLine::Get(), TEXT("GTFlyoverStep="), Step);
	Step = FMath::Max(1, Step);
	FApp::SetUseFixedTimeStep(true);
	FApp::SetFixedDeltaTime(1.0 / Fps);
	GIsDumpingMovie = 0;
	if (IConsoleVariable* Hud = IConsoleManager::Get().FindConsoleVariable(TEXT("gt.Greybox.Hud"))) { Hud->Set(0, ECVF_SetByCode); }
	// Offline capture: trace the clouds at full resolution every frame (no temporal reprojection, which smears a layer along with a moving camera) with many more view-ray samples.
	if (!FParse::Param(FCommandLine::Get(), TEXT("GTFlyoverCloudFast")))
	{
		auto SetCv = [](const TCHAR* N, float V) { if (IConsoleVariable* C = IConsoleManager::Get().FindConsoleVariable(N)) { C->Set(V, ECVF_SetByCode); } else { UE_LOG(LogGroundTruth, Display, TEXT("GTFLYOVER: no cvar %s"), N); } };
		SetCv(TEXT("r.VolumetricRenderTarget"), 0.0f);
		SetCv(TEXT("r.VolumetricCloud.ViewRaySampleCountMax"), 1024.0f);
		SetCv(TEXT("r.VolumetricCloud.ShadowViewRaySampleCountMax"), 160.0f);
		SetCv(TEXT("r.VolumetricCloud.ShadowSampleAtmosphereTransmittance"), 1.0f);
	}
	TotalFrames = FMath::RoundToInt(S->DurationS * Fps);
	FParse::Value(FCommandLine::Get(), TEXT("GTFlyoverFrom="), Frame);   // resume a render that died (a GPU timeout) at this frame: the frames before it stay on disk
	{ int32 To = 0; if (FParse::Value(FCommandLine::Get(), TEXT("GTFlyoverTo="), To) && To > 0) { TotalFrames = FMath::Min(TotalFrames, To); } }   // stop early (diagnostics)
	Frame = FMath::Clamp(Frame, 0, FMath::Max(0, TotalFrames - 1));

	FString Dir;
	if (FParse::Value(FCommandLine::Get(), TEXT("GTFlyoverOut="), Dir) && !Dir.IsEmpty()) { OutDir = FPaths::ConvertRelativePathToFull(Dir); }
	else { OutDir = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("GroundTruth"), TEXT("FlyoverCapture"), PlaceId)); }
	IFileManager::Get().MakeDirectory(*FPaths::Combine(OutDir, TEXT("frames")), true);

	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	Camera = World->SpawnActor<ACameraActor>(ACameraActor::StaticClass(), FTransform::Identity, Params);
	if (!Camera) { Quit(TEXT("could not spawn the camera")); return false; }
	if (UCameraComponent* Cam = Camera->GetCameraComponent())
	{
		Cam->bConstrainAspectRatio = false;
		Cam->SetFieldOfView(static_cast<float>(S->FovDeg));
		// Photographic grade: fixed exposure (no pumping between canyon and park), filmic contrast, light bloom,
		// and screen-space AO to seat the facades.
		FPostProcessSettings& P = Cam->PostProcessSettings;
		Cam->PostProcessBlendWeight = 1.0f;
		P.bOverride_AutoExposureBias = true;  P.AutoExposureBias = -0.3f;
		P.bOverride_BloomIntensity = true;  P.BloomIntensity = 0.15f;
		P.bOverride_VignetteIntensity = true;  P.VignetteIntensity = 0.25f;
		P.bOverride_AmbientOcclusionIntensity = true;  P.AmbientOcclusionIntensity = 0.6f;
		P.bOverride_AmbientOcclusionRadius = true;  P.AmbientOcclusionRadius = 600.0f;
		P.bOverride_FilmSlope = true;  P.FilmSlope = 0.9f;
		P.bOverride_FilmToe = true;  P.FilmToe = 0.5f;
		P.bOverride_FilmShoulder = true;  P.FilmShoulder = 0.24f;
		P.bOverride_SceneColorTint = true;  P.SceneColorTint = FLinearColor(1.0f, 0.985f, 0.95f);
	}
	UE_LOG(LogGroundTruth, Display, TEXT("GTFLYOVER: %s, %d frames at %.0f fps (every %d), Google tiles SSE %.1f, output %s"), *PlaceId, TotalFrames, Fps, Step, Sse, *OutDir);
	return true;
}

void UGTFlyoverCaptureSubsystem::RequestGround()
{
	bGroundRequested = true;
	const GTArcade::Flyover::FSpec& S = Spec;
	TArray<FVector> Points;
	Points.Reserve(kProfilePoints * 3);
	for (int32 I = 0; I < kProfilePoints; ++I)
	{
		const double U = static_cast<double>(I) / (kProfilePoints - 1);
		const GTArcade::Flyover::FTrackPoint P = GTArcade::Flyover::Track(S, U);
		const GTArcade::Flyover::FTrackPoint Q = GTArcade::Flyover::Track(S, FMath::Min(1.0, U + 0.01));
		const GTArcade::Flyover::FTrackPoint R = GTArcade::Flyover::Track(S, FMath::Max(0.0, U - 0.01));
		double Dx = Q.EastM - R.EastM, Dn = Q.NorthM - R.NorthM;
		const double D = FMath::Max(1e-6, FMath::Sqrt(Dx * Dx + Dn * Dn));
		Dx /= D; Dn /= D;
		for (int32 K = -1; K <= 1; ++K)
		{
			Points.Add(GTFlyLonLatHeight(S, P.EastM + Dn * S.LateralM * K, P.NorthM - Dx * S.LateralM * K, 0.0));
		}
	}
	Google->SampleHeightMostDetailed(Points, FCesiumSampleHeightMostDetailedCallback::CreateUObject(this, &UGTFlyoverCaptureSubsystem::OnGround));
	UE_LOG(LogGroundTruth, Display, TEXT("GTFLYOVER: sampling the ground at %d points of the Google tiles"), Points.Num());
}

void UGTFlyoverCaptureSubsystem::RequestSnap()
{
	bGroundRequested = true;
	const GTArcade::Flyover::FSpec& S = Spec;
	const int32 N = FMath::Min(S.SnapCount, S.WaypointCount);
	const double SnapStepM = 3.0;
	const int32 K = static_cast<int32>(2.0 * S.SnapWindowM / SnapStepM) + 1;
	TArray<FVector> Points;
	Points.Reserve(N * K);
	for (int32 I = 0; I < N; ++I)
	{
		const GTArcade::Flyover::FWaypoint& P0 = S.Waypoints[FMath::Max(0, I - 1)];
		const GTArcade::Flyover::FWaypoint& P1 = S.Waypoints[FMath::Min(S.WaypointCount - 1, I + 1)];
		double Dx = P1.EastM - P0.EastM, Dn = P1.NorthM - P0.NorthM;
		const double D = FMath::Max(1e-6, FMath::Sqrt(Dx * Dx + Dn * Dn));
		Dx /= D; Dn /= D;
		for (int32 J = 0; J < K; ++J)
		{
			const double Off = (J - K / 2) * SnapStepM;   // to the right of the direction of travel
			Points.Add(GTFlyLonLatHeight(S, S.Waypoints[I].EastM + Dn * Off, S.Waypoints[I].NorthM - Dx * Off, 0.0));
		}
	}
	Google->SampleHeightMostDetailed(Points, FCesiumSampleHeightMostDetailedCallback::CreateUObject(this, &UGTFlyoverCaptureSubsystem::OnSnap));
	UE_LOG(LogGroundTruth, Display, TEXT("GTFLYOVER: snapping %d waypoints to the street, %d samples"), N, Points.Num());
}

void UGTFlyoverCaptureSubsystem::OnSnap(ACesium3DTileset* /*Tileset*/, const TArray<FCesiumSampleHeightResult>& Results, const TArray<FString>& Warnings)
{
	const int32 N = FMath::Min(Spec.SnapCount, Spec.WaypointCount);
	const double SnapStepM = 3.0;
	const int32 K = static_cast<int32>(2.0 * Spec.SnapWindowM / SnapStepM) + 1;
	std::vector<std::vector<double>> Surface(N, std::vector<double>(K, Spec.OriginHeightM));
	int32 Failed = 0;
	for (int32 I = 0; I < N; ++I)
	{
		for (int32 J = 0; J < K; ++J)
		{
			const int32 Index = I * K + J;
			if (Index < Results.Num() && Results[Index].SampleSuccess) { Surface[I][J] = Results[Index].LongitudeLatitudeHeight.Z; }
			else { ++Failed; Surface[I][J] = (J > 0) ? Surface[I][J - 1] : 1.0e4; }
		}
	}
	const GTArcade::Flyover::FSpec Before = Spec;
	GTArcade::Flyover::SnapToStreet(Spec, Surface, SnapStepM);
	FString Csv = TEXT("i,east_before,north_before,east_after,north_after,height_after\n");
	double MaxShift = 0.0;
	for (int32 I = 0; I < N; ++I)
	{
		const double Shift = FMath::Sqrt(FMath::Square(Spec.Waypoints[I].EastM - Before.Waypoints[I].EastM) + FMath::Square(Spec.Waypoints[I].NorthM - Before.Waypoints[I].NorthM));
		MaxShift = FMath::Max(MaxShift, Shift);
		Csv += FString::Printf(TEXT("%d,%.1f,%.1f,%.1f,%.1f,%.1f\n"), I, Before.Waypoints[I].EastM, Before.Waypoints[I].NorthM, Spec.Waypoints[I].EastM, Spec.Waypoints[I].NorthM, Spec.Waypoints[I].AglM);
	}
	FFileHelper::SaveStringToFile(Csv, *FPaths::Combine(OutDir, TEXT("street_snap.csv")));
	UE_LOG(LogGroundTruth, Display, TEXT("GTFLYOVER: street snap done: %d waypoints, %d failed samples, largest sideways move %.0f m"), N, Failed, MaxShift);
	for (const FString& W : Warnings) { UE_LOG(LogGroundTruth, Warning, TEXT("GTFLYOVER snap: %s"), *W); }
	bGroundReady = true;
}

namespace
{
	constexpr int32 kClearStations = 128;
	constexpr double kRingM = 25.0;
	constexpr int32 kRingPoints = 9;   // the centre and 8 round it at kRingM
}

static void GTFlyRing(TArray<FVector>& Points, const GTArcade::Flyover::FSpec& S, double E, double N)
{
	Points.Add(GTFlyLonLatHeight(S, E, N, 0.0));
	for (int32 K = 0; K < 8; ++K)
	{
		const double A = K * UE_DOUBLE_PI / 4.0;
		Points.Add(GTFlyLonLatHeight(S, E + kRingM * FMath::Cos(A), N + kRingM * FMath::Sin(A), 0.0));
	}
}

void UGTFlyoverCaptureSubsystem::RequestClear()
{
	bGroundRequested = true;
	TArray<FVector> Points;
	Points.Reserve(kClearStations * kRingPoints);
	for (int32 I = 0; I < kClearStations; ++I)
	{
		const GTArcade::Flyover::FTrackPoint P = GTArcade::Flyover::Track(Spec, static_cast<double>(I) / kClearStations);
		GTFlyRing(Points, Spec, P.EastM, P.NorthM);
	}
	Google->SampleHeightMostDetailed(Points, FCesiumSampleHeightMostDetailedCallback::CreateUObject(this, &UGTFlyoverCaptureSubsystem::OnClear));
	UE_LOG(LogGroundTruth, Display, TEXT("GTFLYOVER: sampling the surface at %d points round the circuit for the camera heights"), Points.Num());
}

void UGTFlyoverCaptureSubsystem::OnClear(ACesium3DTileset* /*Tileset*/, const TArray<FCesiumSampleHeightResult>& Results, const TArray<FString>& Warnings)
{
	std::vector<double> Need(kClearStations, Spec.OriginHeightM);
	int32 Failed = 0;
	for (int32 I = 0; I < kClearStations; ++I)
	{
		double M = -1.0e9;
		for (int32 K = 0; K < kRingPoints; ++K)
		{
			const int32 Index = I * kRingPoints + K;
			if (Index < Results.Num() && Results[Index].SampleSuccess) { M = FMath::Max(M, static_cast<double>(Results[Index].LongitudeLatitudeHeight.Z)); } else { ++Failed; }
		}
		Need[I] = (M > -1.0e8 ? M : Spec.OriginHeightM) + Spec.ClearanceM;
	}
	const double StationM = GTArcade::Flyover::TrackLengthM(Spec) / kClearStations;
	const std::vector<double> H = GTArcade::Flyover::CoverHeights(Need, StationM, 350.0, 250.0);
	GTArcade::Flyover::ApplyStationHeights(Spec, H);
	FString Csv = TEXT("station,need_m,height_m\n");
	double Lo = 1.0e9, Hi = -1.0e9;
	for (int32 I = 0; I < kClearStations; ++I) { Csv += FString::Printf(TEXT("%d,%.1f,%.1f\n"), I, Need[I], H[I]); Lo = FMath::Min(Lo, H[I]); Hi = FMath::Max(Hi, H[I]); }
	FFileHelper::SaveStringToFile(Csv, *FPaths::Combine(OutDir, TEXT("clear_heights.csv")));
	UE_LOG(LogGroundTruth, Display, TEXT("GTFLYOVER: camera heights set from the surface: %d failed samples, %.0f to %.0f m"), Failed, Lo, Hi);
	for (const FString& W : Warnings) { UE_LOG(LogGroundTruth, Warning, TEXT("GTFLYOVER clear: %s"), *W); }
	bGroundReady = true;
}

void UGTFlyoverCaptureSubsystem::RequestVerify()
{
	bVerifyRequested = true;
	TArray<FVector> Points;
	Points.Reserve(TotalFrames * kRingPoints);
	const std::vector<double> NoProfile;
	for (int32 F = 0; F < TotalFrames; ++F)
	{
		const GTArcade::Flyover::FPose Pose = GTArcade::Flyover::PoseAt(Spec, NoProfile.empty() ? std::vector<double>(Profile.GetData(), Profile.GetData() + Profile.Num()) : NoProfile, F / Fps);
		GTFlyRing(Points, Spec, Pose.EastM, Pose.NorthM);
	}
	Google->SampleHeightMostDetailed(Points, FCesiumSampleHeightMostDetailedCallback::CreateUObject(this, &UGTFlyoverCaptureSubsystem::OnVerify));
	UE_LOG(LogGroundTruth, Display, TEXT("GTFLYOVER: clearance check at %d frames (%d samples)"), TotalFrames, Points.Num());
}

void UGTFlyoverCaptureSubsystem::OnVerify(ACesium3DTileset* /*Tileset*/, const TArray<FCesiumSampleHeightResult>& Results, const TArray<FString>& Warnings)
{
	FString Csv = TEXT("frame,camera_m,highest_surface_within_25m,clearance_m\n");
	double MinClear = 1.0e9;
	int32 MinFrame = 0, Failed = 0;
	for (int32 F = 0; F < TotalFrames; ++F)
	{
		const GTArcade::Flyover::FPose Pose = GTArcade::Flyover::PoseAt(Spec, std::vector<double>(Profile.GetData(), Profile.GetData() + Profile.Num()), F / Fps);
		double M = -1.0e9;
		for (int32 K = 0; K < kRingPoints; ++K)
		{
			const int32 Index = F * kRingPoints + K;
			if (Index < Results.Num() && Results[Index].SampleSuccess) { M = FMath::Max(M, static_cast<double>(Results[Index].LongitudeLatitudeHeight.Z)); } else { ++Failed; }
		}
		const double Clear = Pose.HeightM - M;
		if (Clear < MinClear) { MinClear = Clear; MinFrame = F; }
		Csv += FString::Printf(TEXT("%d,%.1f,%.1f,%.1f\n"), F, Pose.HeightM, M, Clear);
	}
	FFileHelper::SaveStringToFile(Csv, *FPaths::Combine(OutDir, TEXT("clearance.csv")));
	UE_LOG(LogGroundTruth, Display, TEXT("GTFLYOVER: MIN CLEARANCE %.1f m at frame %d (camera above the highest surface within %.0f m, every frame, %d failed samples)"), MinClear, MinFrame, kRingM, Failed);
	for (const FString& W : Warnings) { UE_LOG(LogGroundTruth, Warning, TEXT("GTFLYOVER verify: %s"), *W); }
	bVerifyDone = true;
}

void UGTFlyoverCaptureSubsystem::OnGround(ACesium3DTileset* /*Tileset*/, const TArray<FCesiumSampleHeightResult>& Results, const TArray<FString>& Warnings)
{
	const GTArcade::Flyover::FSpec& S = Spec;
	std::vector<double> Ground(kProfilePoints, S.OriginHeightM);
	int32 Failed = 0;
	for (int32 I = 0; I < kProfilePoints; ++I)
	{
		double Max = -1.0e9;
		for (int32 K = 0; K < 3; ++K)
		{
			const int32 J = I * 3 + K;
			if (J < Results.Num() && Results[J].SampleSuccess) { Max = FMath::Max(Max, Results[J].LongitudeLatitudeHeight.Z); } else { ++Failed; }
		}
		if (Max > -1.0e8) { Ground[I] = Max; }
		else if (I > 0) { Ground[I] = Ground[I - 1]; }
	}
	const double Len = GTArcade::Flyover::TrackLengthM(S);
	const double StepM = Len / (kProfilePoints - 1);
	const std::vector<double> H = GTArcade::Flyover::ProfileHeights(Ground, StepM, S.ClearanceM > 0.0 ? 40.0 : 120.0, S.ClearanceM > 0.0 ? 90.0 : 350.0, S.ClearanceM > 0.0 ? 35.0 : 150.0);
	Profile.Reset();
	double MinG = 1e9, MaxG = -1e9;
	for (int32 I = 0; I < kProfilePoints; ++I) { Profile.Add(H[I]); MinG = FMath::Min(MinG, Ground[I]); MaxG = FMath::Max(MaxG, Ground[I]); }
	bGroundReady = true;
	UE_LOG(LogGroundTruth, Display, TEXT("GTFLYOVER: ground profile ready: %d points, %d failed samples, ground %.0f to %.0f m, track %.0f m"), kProfilePoints, Failed, MinG, MaxG, Len);
	for (const FString& W : Warnings) { UE_LOG(LogGroundTruth, Warning, TEXT("GTFLYOVER sample: %s"), *W); }
	FString Csv = TEXT("i,ground_m,profile_m\n");
	for (int32 I = 0; I < kProfilePoints; ++I) { Csv += FString::Printf(TEXT("%d,%.1f,%.1f\n"), I, Ground[I], Profile[I]); }
	FFileHelper::SaveStringToFile(Csv, *FPaths::Combine(OutDir, TEXT("ground_profile.csv")));
}

void UGTFlyoverCaptureSubsystem::PlaceCamera(double T)
{
	{ double Hold = -1.0; if (FParse::Value(FCommandLine::Get(), TEXT("GTFlyoverHold="), Hold) && Hold >= 0.0) { T = Hold; } }   // diagnostics: freeze the camera while the world's time advances
	const GTArcade::Flyover::FSpec& S = Spec;
	std::vector<double> P(Profile.GetData(), Profile.GetData() + Profile.Num());
	const GTArcade::Flyover::FPose Pose = GTArcade::Flyover::PoseAt(S, P, T);
	const FVector EyeLLH = GTFlyLonLatHeight(S, Pose.EastM, Pose.NorthM, Pose.HeightM);
	const FVector AimLLH = GTFlyLonLatHeight(S, Pose.AimEastM, Pose.AimNorthM, Pose.AimHeightM);
	const FVector UpLLH = FVector(EyeLLH.X, EyeLLH.Y, EyeLLH.Z + 100.0);
	const FTransform GeoXf = Geo->GetActorTransform();
	const FVector Eye = GeoXf.TransformPosition(Geo->TransformLongitudeLatitudeHeightPositionToUnreal(EyeLLH));
	const FVector Aim = GeoXf.TransformPosition(Geo->TransformLongitudeLatitudeHeightPositionToUnreal(AimLLH));
	const FVector Above = GeoXf.TransformPosition(Geo->TransformLongitudeLatitudeHeightPositionToUnreal(UpLLH));
	const FVector Dir = (Aim - Eye).GetSafeNormal();
	const FVector Up = (Above - Eye).GetSafeNormal();
	FQuat Rot = FRotationMatrix::MakeFromXZ(Dir, Up).ToQuat();
	if (FMath::Abs(Pose.RollRad) > 1e-6) { Rot = FQuat(Dir, static_cast<float>(Pose.RollRad)) * Rot; }   // banked turns
	Camera->SetActorLocationAndRotation(Eye, Rot, false, nullptr, ETeleportType::TeleportPhysics);
}

void UGTFlyoverCaptureSubsystem::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);
	if (Stage == EStage::Done) { return; }
	UWorld* World = GetWorld();
	if (!World) { return; }
	Clock += DeltaTime;
	StageClock += DeltaTime;
	if (PlaceId.IsEmpty()) { FParse::Value(FCommandLine::Get(), TEXT("GTFlyover="), PlaceId); }
	if (Clock > 7200.0) { Quit(TEXT("watchdog: gave up")); return; }

	APlayerController* PC = World->GetFirstPlayerController();
	if (Stage == EStage::Setup)
	{
		if (!PC || Clock < 3.0) { return; }
		if (!SetupWorld()) { if (Stage != EStage::Done && Clock > 120.0) { Quit(TEXT("the map never came up")); } return; }
		Stage = EStage::Sampling;
		StageClock = 0.0;
		return;
	}

	if (PC && Camera && PC->GetViewTarget() != Camera)
	{
		PC->bAutoManageActiveCameraTarget = false;
		PC->SetViewTarget(Camera);
	}
	if (PC)
	{
		if (AHUD* Hud = PC->GetHUD()) { Hud->bShowHUD = false; }
		if (!bScreenMessagesOff) { bScreenMessagesOff = true; PC->ConsoleCommand(TEXT("DISABLEALLSCREENMESSAGES")); }
	}
	HideClock += DeltaTime;
	if (HideClock > 0.5) { HideClock = 0.0; HideEverythingButTerrain(); }

	switch (Stage)
	{
	case EStage::Sampling:
	{
		if (Spec.bClosed) { if (!bGroundRequested) { if (Spec.ClearanceM > 0.0) { RequestClear(); } else { bGroundRequested = true; bGroundReady = true; } } }
		else if (Spec.SnapCount > 0) { if (!bGroundRequested) { RequestSnap(); } }
		else if (Spec.bAbsoluteHeights && Spec.ClearanceM <= 0.0) { bGroundRequested = true; bGroundReady = true; }   // a city: the path's heights are the heights
		if (!bGroundRequested) { RequestGround(); }
		if (bGroundReady && Spec.bClosed && !bVerifyRequested) { RequestVerify(); }
		if (bGroundReady && (!Spec.bClosed || bVerifyDone)) { Stage = EStage::Warm; StageClock = 0.0; StableClock = 0.0; PlaceCamera(static_cast<double>(Frame) / Fps); }
		else if (StageClock > 600.0) { Quit(TEXT("the ground samples never arrived")); }
		break;
	}
	case EStage::Warm:
	{
		int32 Count = 0;
		const float Progress = MinTilesetProgress(Count);
		StableClock = (Count > 0 && Progress >= 99.9f) ? StableClock + DeltaTime : 0.0;
		static double LastLog = -10.0;
		if (Clock - LastLog > 5.0) { LastLog = Clock; UE_LOG(LogGroundTruth, Display, TEXT("GTFLYOVER: warming up, tile progress %.1f, stable %.1f s"), Progress, StableClock); }
		if ((StageClock > 15.0 && StableClock > 5.0) || StageClock > 600.0)
		{
			UE_LOG(LogGroundTruth, Display, TEXT("GTFLYOVER: warm after %.0f s; shooting."), StageClock);
			Stage = EStage::Shoot;
			StageClock = 0.0;
			FrameWait = 0.0;
			StableTicks = 0;
			bPoseApplied = false;
		}
		break;
	}
	case EStage::Shoot:
	{
		if (FScreenshotRequest::IsScreenshotRequested()) { break; }   // the last frame's picture is still being written
		if (Frame >= TotalFrames) { Stage = EStage::Done; UE_LOG(LogGroundTruth, Display, TEXT("GTFLYOVER done: %d frames saved in %s; %d frames held for tiles, worst hold %.1f s, total hold %.0f s"), Saved, *OutDir, HeldFrames, WorstHoldSeconds, HoldSecondsTotal); FPlatformMisc::RequestExit(false); break; }
		if (!bPoseApplied)
		{
			PlaceCamera(static_cast<double>(Frame) / Fps);
			bPoseApplied = true;
			StableTicks = 0;
			FrameWait = FPlatformTime::Seconds();   // real time the pose was set
			break;
		}
		// Hold the pose until every tile this view wants is in, and stays in, for a few ticks.
		int32 Count = 0;
		const float Progress = MinTilesetProgress(Count);
		StableTicks = (Progress >= 99.9f) ? StableTicks + 1 : 0;
		const bool bSaveThis = (Frame % Step) == 0;
		const double Held = FPlatformTime::Seconds() - FrameWait;
		if (StableTicks >= 3 || Held > 90.0)
		{
			if (Held > 0.5) { ++HeldFrames; }
			HoldSecondsTotal += Held;
			WorstHoldSeconds = FMath::Max(WorstHoldSeconds, Held);
			if (StableTicks < 3) { UE_LOG(LogGroundTruth, Warning, TEXT("GTFLYOVER: frame %d shot with tiles at %.1f percent after a long hold"), Frame, Progress); }
			if (bSaveThis)
			{
				const FString File = FString::Printf(TEXT("frames/f_%06d.png"), Frame);
				FScreenshotRequest::RequestScreenshot(FPaths::Combine(OutDir, File), false, false);
				++Saved;
			}
			if ((Frame % 30) == 0) { UE_LOG(LogGroundTruth, Display, TEXT("GTFLYOVER: frame %d of %d (t=%.2f s), tiles %.1f percent, %d saved"), Frame, TotalFrames, Frame / Fps, Progress, Saved); }
			++Frame;
			bPoseApplied = false;
		}
		break;
	}
	default: break;
	}
}
