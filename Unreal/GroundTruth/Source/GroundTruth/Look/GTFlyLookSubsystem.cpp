// Ground Truth - see GTFlyLookSubsystem.h.

#include "Look/GTFlyLookSubsystem.h"

#include "Camera/PlayerCameraManager.h"
#include "Cesium3DTileset.h"
#include "CesiumSunSky.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/SkyLightComponent.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "CesiumRasterOverlay.h"
#include "Components/ExponentialHeightFogComponent.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Components/VolumetricCloudComponent.h"
#include "Engine/ExponentialHeightFog.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Look/GTLookCheckDirector.h"
#include "Materials/MaterialInterface.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

namespace
{
	constexpr int64 CesiumWorldTerrainAssetId = 1; // Google tiles (picture only) are a different asset and are left alone.

	struct FTier { double Sse; int64 CacheMb; };

	FTier PickTier(const FString& Name)
	{
		if (Name.Equals(TEXT("low"), ESearchCase::IgnoreCase)) { return {8.0, 256}; }  // as baked (default)
		if (Name.Equals(TEXT("med"), ESearchCase::IgnoreCase)) { return {4.0, 512}; }
		return {2.0, 1024};                                                                    // high: +7 ms, no visible sharpness gain (2026-11-12 captures)
	}
}


namespace
{
	// -GTLookDiag: read-only state dump (2026-11-12, root-cause pass). Logs what the sky, exposure, tilesets and cvars really are at run time.
	void LogCVar(const TCHAR* Name)
	{
		if (IConsoleVariable* V = IConsoleManager::Get().FindConsoleVariable(Name)) { UE_LOG(LogGTLook, Display, TEXT("GTDIAG cvar %s = %s"), Name, *V->GetString()); }
		else { UE_LOG(LogGTLook, Display, TEXT("GTDIAG cvar %s = (missing)"), Name); }
	}

	void DumpDiag(UWorld& W, const TCHAR* When)
	{
		UE_LOG(LogGTLook, Display, TEXT("GTDIAG ==== %s"), When);
		for (TActorIterator<ACesiumSunSky> It(&W); It; ++It)
		{
			ACesiumSunSky* S = *It;
			UE_LOG(LogGTLook, Display, TEXT("GTDIAG sunsky solar=%.2f lightPitch=%.1f lightYaw=%.1f dirlight=%.2f skylight=%.2f skylightCastShadow=%d atmos=%d"),
				S->SolarTime, S->DirectionalLight ? S->DirectionalLight->GetComponentRotation().Pitch : 0.f, S->DirectionalLight ? S->DirectionalLight->GetComponentRotation().Yaw : 0.f,
				S->DirectionalLight ? S->DirectionalLight->Intensity : -1.f, S->SkyLight ? S->SkyLight->Intensity : -1.f,
				S->SkyLight ? (int32)S->SkyLight->CastShadows : -1, S->SkyAtmosphere ? 1 : 0);
		}
		for (TActorIterator<APostProcessVolume> It(&W); It; ++It)
		{
			const FPostProcessSettings& P = It->Settings;
			UE_LOG(LogGTLook, Display, TEXT("GTDIAG ppv %s unbound=%d prio=%.1f weight=%.2f | expMethod(ov=%d)=%d bias(ov=%d)=%.2f min(ov=%d)=%.2f max(ov=%d)=%.2f | bloom(ov=%d)=%.2f | mblur(ov=%d)=%.2f | vignette=%.2f | gi/lumen ov=%d"),
				*It->GetName(), It->bUnbound, It->Priority, It->BlendWeight,
				P.bOverride_AutoExposureMethod, (int32)P.AutoExposureMethod, P.bOverride_AutoExposureBias, P.AutoExposureBias,
				P.bOverride_AutoExposureMinBrightness, P.AutoExposureMinBrightness, P.bOverride_AutoExposureMaxBrightness, P.AutoExposureMaxBrightness,
				P.bOverride_BloomIntensity, P.BloomIntensity, P.bOverride_MotionBlurAmount, P.MotionBlurAmount, P.VignetteIntensity, P.bOverride_DynamicGlobalIlluminationMethod);
		}
		for (TActorIterator<AExponentialHeightFog> It(&W); It; ++It)
		{
			if (UExponentialHeightFogComponent* F = It->GetComponent()) { UE_LOG(LogGTLook, Display, TEXT("GTDIAG fog density=%.5f falloff=%.3f startDist=%.0f maxOpacity=%.2f"), F->FogDensity, F->FogHeightFalloff, F->StartDistance, F->FogMaxOpacity); }
		}
		int32 Clouds = 0, Atmos = 0;
		for (TActorIterator<AVolumetricCloud> It(&W); It; ++It) { ++Clouds; }
		for (TObjectIterator<USkyAtmosphereComponent> It; It; ++It) { if (It->GetWorld() == &W) { ++Atmos; } }
		UE_LOG(LogGTLook, Display, TEXT("GTDIAG skyatmosphere_components=%d volumetric_cloud_actors=%d"), Atmos, Clouds);
		for (TActorIterator<ACesium3DTileset> It(&W); It; ++It)
		{
			ACesium3DTileset* T = *It;
			UE_LOG(LogGTLook, Display, TEXT("GTDIAG tileset %s asset=%lld hidden=%d sse=%.2f cacheMB=%lld fogCull=%d frustumCull=%d enforceCulledSSE=%d culledSSE=%.1f preloadAnc=%d material=%s"),
				*T->GetName(), T->GetIonAssetID(), T->IsHidden(), T->GetMaximumScreenSpaceError(), T->MaximumCachedBytes / (1024 * 1024), T->EnableFogCulling, T->EnableFrustumCulling,
				T->EnforceCulledScreenSpaceError, T->CulledScreenSpaceError, T->PreloadAncestors, T->GetMaterial() ? *T->GetMaterial()->GetName() : TEXT("(default)"));
			TArray<UCesiumRasterOverlay*> Overlays; T->GetComponents<UCesiumRasterOverlay>(Overlays);
			for (UCesiumRasterOverlay* O : Overlays)
			{
				UE_LOG(LogGTLook, Display, TEXT("GTDIAG   overlay %s class=%s sse=%.2f maxTex=%d maxTileLoads=%d active=%d"), *O->GetName(), *O->GetClass()->GetName(), O->GetMaximumScreenSpaceError(), O->GetMaximumTextureSize(), O->GetMaximumSimultaneousTileLoads(), O->IsActive());
			}
		}
		if (APlayerController* PC = W.GetFirstPlayerController())
		{
			if (PC->PlayerCameraManager)
			{
				const FMinimalViewInfo& V = PC->PlayerCameraManager->GetCameraCacheView();
				UE_LOG(LogGTLook, Display, TEXT("GTDIAG camera loc=(%.0f,%.0f,%.0f) rot=(%.1f,%.1f,%.1f) fov=%.1f pp_weight=%.2f pp_mblur_ov=%d pp_expMethod_ov=%d"), V.Location.X, V.Location.Y, V.Location.Z, V.Rotation.Pitch, V.Rotation.Yaw, V.Rotation.Roll, V.FOV,
					V.PostProcessBlendWeight, V.PostProcessSettings.bOverride_MotionBlurAmount, V.PostProcessSettings.bOverride_AutoExposureMethod);
			}
		}
		static const TCHAR* CVars[] = { TEXT("r.ScreenPercentage"), TEXT("r.AntiAliasingMethod"), TEXT("r.TSR.History.ScreenPercentage"), TEXT("r.MotionBlurQuality"), TEXT("r.DefaultFeature.MotionBlur"),
			TEXT("r.DefaultFeature.AutoExposure"), TEXT("r.DefaultFeature.AutoExposure.Method"), TEXT("r.DefaultFeature.AutoExposure.ExtendDefaultLuminanceRange"), TEXT("r.EyeAdaptation.CachedLightingPreExposure"), TEXT("r.EyeAdaptationQuality"),
			TEXT("r.Tonemapper.Sharpen"), TEXT("r.VolumetricCloud"), TEXT("r.SkyAtmosphere"), TEXT("r.SceneColorFormat"), TEXT("r.Streaming.PoolSize"), TEXT("r.Streaming.MipBias"), TEXT("r.MaxAnisotropy"),
			TEXT("r.Lumen.DiffuseIndirect.Allow"), TEXT("r.Mobile.MaxPixelDensity"), TEXT("r.DynamicRes.OperationMode"), TEXT("t.MaxFPS"), TEXT("sg.ViewDistanceQuality"), TEXT("sg.ShadingQuality") };
		for (const TCHAR* C : CVars) { LogCVar(C); }
	}
}

bool UGTFlyLookSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	return !FParse::Param(FCommandLine::Get(), TEXT("GTLookCheck"))
		&& Super::ShouldCreateSubsystem(Outer);
}

bool UGTFlyLookSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

void UGTFlyLookSubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);
	bDiag = FParse::Param(FCommandLine::Get(), TEXT("GTLookDiag"));
	if (bDiag) { DumpDiag(InWorld, TEXT("begin play")); }
	{	// experiment flag: -GTSolarTime=<hours> moves the sun (one variable per capture)
		// Root cause of the washed-out Waimea sky: at the baked 16:00 the sun sits in front of the autopilot camera (forward scatter + bloom white out the sky strip). 10:00 puts it behind/side.
		double Hours = 0.0;
		bool bHours = FParse::Value(FCommandLine::Get(), TEXT("GTSolarTime="), Hours);
		if (!bHours && !FParse::Param(FCommandLine::Get(), TEXT("GTNoFlyLook")) && InWorld.GetMapName().Contains(TEXT("Waimea"))) { Hours = 10.0; bHours = true; }
		if (bHours)
		{
			for (TActorIterator<ACesiumSunSky> It(&InWorld); It; ++It) { It->SolarTime = Hours; It->UpdateSun(); }
			UE_LOG(LogGTLook, Display, TEXT("GTFLYLOOK experiment: solar time %.2f"), Hours);
		}
	}
	{	// experiment flags (one variable per capture): -GTExpTerrainSse= -GTExpOverlaySse= -GTExpOverlayTex= -GTExpCacheMb=
		double TSse = 0, OSse = 0; int32 OTex = 0, CacheMb = 0;
		const bool bT = FParse::Value(FCommandLine::Get(), TEXT("GTExpTerrainSse="), TSse);
		const bool bO = FParse::Value(FCommandLine::Get(), TEXT("GTExpOverlaySse="), OSse);
		const bool bX = FParse::Value(FCommandLine::Get(), TEXT("GTExpOverlayTex="), OTex);
		const bool bC = FParse::Value(FCommandLine::Get(), TEXT("GTExpCacheMb="), CacheMb);
		int32 TileLoads = 0;
		const bool bL = FParse::Value(FCommandLine::Get(), TEXT("GTExpTileLoads="), TileLoads);   // MaximumSimultaneousTileLoads (load-gate throughput test, 2026-11-19)
		if (bT || bO || bX || bC || bL)
		{
			for (TActorIterator<ACesium3DTileset> It(&InWorld); It; ++It)
			{
				if (It->GetTilesetSource() != ETilesetSource::FromCesiumIon || It->GetIonAssetID() != CesiumWorldTerrainAssetId) { continue; }
				if (bT) { It->SetMaximumScreenSpaceError(TSse); }
				if (bC) { It->MaximumCachedBytes = (int64)CacheMb * 1024 * 1024; }
				if (bL) { It->MaximumSimultaneousTileLoads = TileLoads; }
				TArray<UCesiumRasterOverlay*> Ov; It->GetComponents<UCesiumRasterOverlay>(Ov);
				for (UCesiumRasterOverlay* O : Ov) { if (bO) { O->SetMaximumScreenSpaceError(OSse); } if (bX) { O->SetMaximumTextureSize(OTex); } }
			}
			UE_LOG(LogGTLook, Display, TEXT("GTFLYLOOK experiment: terrainSse=%.2f(%d) overlaySse=%.2f(%d) overlayTex=%d(%d) cacheMb=%d(%d)"), TSse, bT, OSse, bO, OTex, bX, CacheMb, bC);
		}
	}
	{	// experiment flag: -GTExpCloudBottom=<km> [-GTExpCloudHeight=<km>] spawns engine volumetric clouds (one variable per capture)
		double Bot = 0, Hgt = 4.0;
		if (FParse::Value(FCommandLine::Get(), TEXT("GTExpCloudBottom="), Bot))
		{
			FParse::Value(FCommandLine::Get(), TEXT("GTExpCloudHeight="), Hgt);
			AVolumetricCloud* Cl = InWorld.SpawnActor<AVolumetricCloud>(AVolumetricCloud::StaticClass(), FTransform::Identity);
			UVolumetricCloudComponent* CC = Cl ? Cl->FindComponentByClass<UVolumetricCloudComponent>() : nullptr;
			UMaterialInterface* M = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/EngineSky/VolumetricClouds/m_SimpleVolumetricCloud_Inst.m_SimpleVolumetricCloud_Inst"));
			UE_LOG(LogGTLook, Display, TEXT("GTFLYLOOK experiment: clouds actor=%d comp=%d mat=%s bottom=%.2f height=%.2f"), Cl != nullptr, CC != nullptr, M ? *M->GetName() : TEXT("NULL"), Bot, Hgt);
			if (CC && M) { CC->SetMaterial(M); CC->SetLayerBottomAltitude((float)Bot); CC->SetLayerHeight((float)Hgt); }
		}
	}
	if (FParse::Param(FCommandLine::Get(), TEXT("GTNoFlyLook"))) { UE_LOG(LogGTLook, Display, TEXT("GTFLYLOOK disabled (-GTNoFlyLook): map as baked")); return; }
	FString TierName = TEXT("low");
	FParse::Value(FCommandLine::Get(), TEXT("-GTQuality="), TierName);
	const FTier Tier = PickTier(TierName);

	int32 Tilesets = 0;
	for (TActorIterator<ACesium3DTileset> It(&InWorld); It; ++It)
	{
		if (It->GetTilesetSource() == ETilesetSource::FromCesiumIon && It->GetIonAssetID() == CesiumWorldTerrainAssetId)
		{
			It->SetMaximumScreenSpaceError(Tier.Sse);
			It->MaximumCachedBytes = Tier.CacheMb * 1024 * 1024;
			// 2026-11-19 (terrain pass): the mission load crept ~1 %/s with 5 or 8 preload views alike, so it is stream-bound, not view-bound. Cesium's default is 20
			// parallel tile loads for the tileset and for each overlay; try 40 (-GTTileLoads=N overrides, 20 restores the default).
			int32 TileLoads = 40;
			FParse::Value(FCommandLine::Get(), TEXT("-GTTileLoads="), TileLoads);
			TileLoads = FMath::Clamp(TileLoads, 8, 128);
			It->MaximumSimultaneousTileLoads = TileLoads;
			TArray<UCesiumRasterOverlay*> Overlays;
			It->GetComponents<UCesiumRasterOverlay>(Overlays);
			for (UCesiumRasterOverlay* O : Overlays) { O->SetMaximumScreenSpaceError(Tier.Sse <= 2.0 ? 1.0 : 2.0); O->SetMaximumSimultaneousTileLoads(TileLoads); }
			++Tilesets;
		}
	}

	// Motion blur off: smears the (data-limited) terrain texture; slight visible gain, free.
	for (TActorIterator<APostProcessVolume> It(&InWorld); It; ++It)
	{
		It->Settings.bOverride_MotionBlurAmount = true; It->Settings.MotionBlurAmount = 0.0f;
	}
	UE_LOG(LogGTLook, Display, TEXT("GTFLYLOOK tier=%s sse=%.1f cache_mb=%lld terrain_tilesets=%d"), *TierName, Tier.Sse, Tier.CacheMb, Tilesets);
}

void UGTFlyLookSubsystem::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);
	DiagTime += DeltaTime;
	if (bDiag && !bDiagLate && DiagTime > 25.0 && GetWorld()) { bDiagLate = true; DumpDiag(*GetWorld(), TEXT("t=25s")); }
	WinSum += DeltaTime; WinTime += DeltaTime; ++WinFrames; WinMax = FMath::Max<double>(WinMax, DeltaTime);
	if (WinTime >= 10.0)
	{
		UE_LOG(LogGTLook, Display, TEXT("GTFLYLOOK frame_ms avg=%.2f max=%.2f frames=%d"), 1000.0 * WinSum / WinFrames, 1000.0 * WinMax, WinFrames);
		WinSum = WinMax = WinTime = 0.0; WinFrames = 0;
	}
}
