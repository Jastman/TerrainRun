// Ground Truth - see GTFlyLookSubsystem.h.

#include "Look/GTFlyLookSubsystem.h"

#include "Greybox/GTGreyboxPawn.h"
#include "Arcade/GTArcadeRenderQuality.h"
#include "Camera/PlayerCameraManager.h"
#include "Cesium3DTileset.h"
#include "CesiumGeoreference.h"
#include "CesiumGlobeAnchorComponent.h"
#include "CesiumRasterOverlay.h"
#include "CesiumSunSky.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/ExponentialHeightFogComponent.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Components/SkyLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/VolumetricCloudComponent.h"
#include "Engine/ExponentialHeightFog.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Framework/Application/IInputProcessor.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "Input/Events.h"
#include "InputCoreTypes.h"
#include "Look/GTLookCheckDirector.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "UObject/UnrealType.h"

namespace
{
	constexpr int64 CesiumWorldTerrainAssetId = 1; // Google tiles (picture only) are a different asset and are left alone.
	constexpr int64 CesiumOsmBuildingsAssetId = 96188;
	// [Gemini GEM-LOOK/GEM-33] Midtown Flatiron & Manhattan Bridge fallback floor anchor from Config/missions.json (real_lantern_manhattan).
	// 2026-12-01: the mission moved to Midtown (6th Avenue -> Rockefeller Center at 120 m), frame centre 40.758 N 73.988 W.
	constexpr double ManhattanAnchorLonDeg = -73.988;
	constexpr double ManhattanAnchorLatDeg = 40.758;
	constexpr double ManhattanAnchorHeightM = -18.456;
	constexpr float ManhattanHeroMaskHalfM = 2400.0f;
	// The hero mesh (Manhattan Bridge, One Manhattan Square, Flatiron) and its landmark mask were authored in the 2026-11-30 river-run frame. They are
	// drawn only when the mission frame is that frame; any other frame skips the hero and turns the mask clip off (else the mask would cut holes
	// in unrelated buildings and the bridge would stand in the wrong place).
	constexpr double ManhattanHeroFrameLonDeg = -73.9905;
	constexpr double ManhattanHeroFrameLatDeg = 40.7220;
	// The per-building facade style map (Tools/osm_landmarks/gen_facade_style.py -> T_GT_FacadeStyle, the default of the material's FacadeStyle
	// parameter) is baked in the Midtown frame, 2048 m each way; it is switched on only in that frame (2026-12-01).
	constexpr double ManhattanStyleFrameLonDeg = -73.988;
	constexpr double ManhattanStyleFrameLatDeg = 40.758;
	constexpr float ManhattanStyleHalfM = 2048.0f;

	TAutoConsoleVariable<int32> GTCVarClouds(TEXT("gt.Look.Clouds"), -1,
		TEXT("Ground Truth: volumetric clouds at world start. -1 auto (map name has WadiRum at start, then follows the loaded mission: on where its lighting block gives clouds_bottom_km), 0 off, 1 on. -GTNoClouds turns them off."), ECVF_Default);
	TAutoConsoleVariable<int32> GTCVarForceClouds(TEXT("gt.Look.ForceClouds"), 0,
		TEXT("Ground Truth: 1 = force volumetric clouds on across all missions; 0 = gate clouds strictly to missions with lighting.clouds_bottom_km > 0 (or Showcase Preset 3)."), ECVF_Default);
	TAutoConsoleVariable<float> GTCVarCloudBottomKm(TEXT("gt.Look.CloudBottomKm"), 3.0f,
		TEXT("Ground Truth: cloud layer base, km above the ellipsoid (sky atmosphere ground). A mission's lighting.clouds_bottom_km wins in auto mode."), ECVF_Default);
	TAutoConsoleVariable<float> GTCVarCloudHeightKm(TEXT("gt.Look.CloudHeightKm"), 3.0f,
		TEXT("Ground Truth: cloud layer thickness in km."), ECVF_Default);
	TAutoConsoleVariable<int32> GTCVarRakingSun(TEXT("gt.Look.RakingSun"), 1,
		TEXT("Ground Truth: 1 = apply site-specific raking sun solar time (Waimea 08:30, Lauterbrunnen 16:45, Manhattan 14:15); 0 = use missions.json solar_time verbatim."), ECVF_Default);
	TAutoConsoleVariable<int32> GTCVarPreset(TEXT("gt.Look.Preset"), 0,
		TEXT("Ground Truth: live showcase lighting preset (0 = Mission Default, 1 = Crisp Morning 08:30, 2 = Golden Hour 17:00, 3 = Alpine Dramatic Clouds). Hotkeys F5-F8 in packaged builds."), ECVF_Default);
	TAutoConsoleVariable<int32> GTCVarCwtPhysicsMeshes(TEXT("gt.Look.CwtPhysicsMeshes"), 0,
		TEXT("Ground Truth: 0 = disable Chaos physics mesh creation on Cesium World Terrain (baked rasters drive flight/floor/collision); 1 = leave enabled."), ECVF_Default);
	// 2026-12-01 (Jake: low missions "look kinda flat"): close-range detail material on Cesium World Terrain, built by Scripts/look_terrain_detail.py
	// (a copy of the plugin's base material + instance with the same layer stack, so imagery overlays and clipping still bind). Picture only.
	TAutoConsoleVariable<int32> GTCVarTerrainDetail(TEXT("gt.Look.TerrainDetail"), 1,
		TEXT("Ground Truth: 1 = Cesium World Terrain uses MI_GT_TerrainDetail (close-range bump, albedo and strata detail, fades out by ~1.8 km); 0 = the plugin's own material. Read at world start; -GTNoTerrainDetail = 0."), ECVF_Default);
	const TCHAR* GTTerrainDetailMaterialPath = TEXT("/Game/GroundTruth/Materials/Terrain/MI_GT_TerrainDetail.MI_GT_TerrainDetail");

	struct FTier { double Sse; int64 CacheMb; };

	FTier PickTier(const FString& Name)
	{
		// [Gemini GEM-LOOK] Keep CWT SSE = 8.0 (1.0 px QM error) while raising low-tier cache 256 -> 512 MB.
		if (Name.Equals(TEXT("low"), ESearchCase::IgnoreCase)) { return {8.0, 512}; }  // default
		if (Name.Equals(TEXT("med"), ESearchCase::IgnoreCase)) { return {4.0, 512}; }
		return {2.0, 1024};                                                                    // high: +7 ms, no visible sharpness gain (2026-11-12 captures)
	}

	// [Gemini GEM-LOOK] Per-site visual look profile (fog, zero-cost SecondFogData valley mist, ACES/exposure, SkyAtmosphere, raking sun).
	struct FGTMissionLookProfile
	{
		bool bUseAbsoluteFogHeightM = false;
		double FogFallbackHeightM = -40.0; // absolute WGS84 ellipsoid m if bUseAbsoluteFogHeightM, else relative offset below origin
		float FogDensity = 0.00055f;
		float FogHeightFalloff = 0.06f;
		float FogStartDistanceCm = 25000.0f;
		float FogMaxOpacity = 0.60f;
		FLinearColor DirectionalInscatteringColor = FLinearColor(1.0f, 0.84f, 0.62f, 1.0f);
		float SecondFogDensity = 0.0f;
		float SecondFogFalloff = 0.2f;
		float SecondFogHeightOffsetCm = 0.0f;

		float AutoExposureBias = -0.15f;
		float AutoExposureMinBrightness = 11.5f;
		float AutoExposureMaxBrightness = 14.5f;
		float BloomIntensity = 0.20f;
		float ColorSaturation = 1.08f;
		float ColorContrast = 1.06f;
		float WhiteTemp = 6500.0f;

		float AerialPerspectiveScale = 1.20f;
		float MieScatteringScale = 0.0040f;
		float SkyLightIntensity = 1.0f;

		bool bHasRakingSolarTime = false;
		double RakingSolarTime = 16.0;
	};

	FGTMissionLookProfile PickSiteProfile(const FString& SiteTag)
	{
		FGTMissionLookProfile P;
		if (SiteTag.Contains(TEXT("lauterbrunnen"), ESearchCase::IgnoreCase))
		{
			P.bUseAbsoluteFogHeightM = true;
			P.FogFallbackHeightM = 920.0;
			P.FogDensity = 0.00050f;
			P.FogHeightFalloff = 0.055f;
			P.FogStartDistanceCm = 35000.0f;
			P.FogMaxOpacity = 0.68f;
			P.DirectionalInscatteringColor = FLinearColor(1.0f, 0.82f, 0.62f, 1.0f);
			P.SecondFogDensity = 0.0020f;
			P.SecondFogFalloff = 0.38f;
			P.SecondFogHeightOffsetCm = 6000.0f;
			P.AutoExposureBias = -0.35f; // protects alpine snow from clipping
			P.AutoExposureMinBrightness = 11.8f;
			P.AutoExposureMaxBrightness = 15.0f;
			P.BloomIntensity = 0.20f;
			P.ColorSaturation = 1.08f;
			P.ColorContrast = 1.06f;
			P.WhiteTemp = 6200.0f;
			P.AerialPerspectiveScale = 1.30f;
			P.MieScatteringScale = 0.0040f;
			P.bHasRakingSolarTime = true;
			P.RakingSolarTime = 16.75; // 16:45 alpine alpenglow
		}
		else if (SiteTag.Contains(TEXT("waimea"), ESearchCase::IgnoreCase) || SiteTag.Contains(TEXT("kauai"), ESearchCase::IgnoreCase))
		{
			P.bUseAbsoluteFogHeightM = true;
			P.FogFallbackHeightM = 450.0;
			P.FogDensity = 0.00055f;
			P.FogHeightFalloff = 0.06f;
			P.FogStartDistanceCm = 25000.0f;
			P.FogMaxOpacity = 0.62f;
			P.DirectionalInscatteringColor = FLinearColor(1.0f, 0.86f, 0.65f, 1.0f);
			P.SecondFogDensity = 0.0010f;
			P.SecondFogFalloff = 0.35f;
			P.SecondFogHeightOffsetCm = 4000.0f;
			P.AutoExposureBias = -0.15f;
			P.AutoExposureMinBrightness = 11.5f;
			P.AutoExposureMaxBrightness = 14.5f;
			P.BloomIntensity = 0.20f;
			P.ColorSaturation = 1.12f;
			P.ColorContrast = 1.07f;
			P.WhiteTemp = 6600.0f;
			P.AerialPerspectiveScale = 1.20f;
			P.MieScatteringScale = 0.0042f;
			P.bHasRakingSolarTime = true;
			P.RakingSolarTime = 8.5; // 08:30 ESE raking cross-light
		}
		else if (SiteTag.Contains(TEXT("manhattan"), ESearchCase::IgnoreCase))
		{
			P.bUseAbsoluteFogHeightM = false;
			P.FogFallbackHeightM = -35.0;
			P.FogDensity = 0.00060f;
			P.FogHeightFalloff = 0.08f;
			P.FogStartDistanceCm = 22000.0f;
			P.FogMaxOpacity = 0.65f;
			P.DirectionalInscatteringColor = FLinearColor(1.0f, 0.84f, 0.62f, 1.0f);
			// [Gemini GEM-R2] Brighten NYC Glass Canyon: lift exposure (+0.15 bias, 9.5 min brightness), boost SkyLight ambient fill (1.35x),
			// and raise sun from 17:10 (~10 deg behind skyscrapers) to 14:15 (~36 deg angling down Church St & One WTC glass).
			P.AutoExposureBias = 0.15f;
			P.AutoExposureMinBrightness = 9.5f;
			P.AutoExposureMaxBrightness = 14.5f;
			P.BloomIntensity = 0.24f;
			P.ColorSaturation = 1.09f;
			P.ColorContrast = 1.06f;
			P.WhiteTemp = 6500.0f;
			P.AerialPerspectiveScale = 1.20f;
			P.MieScatteringScale = 0.0040f;
			P.SkyLightIntensity = 1.35f;
			P.bHasRakingSolarTime = true;
			P.RakingSolarTime = 14.25; // 14:15 high-afternoon golden sun
		}
		else if (SiteTag.Contains(TEXT("zion"), ESearchCase::IgnoreCase))
		{
			P.bUseAbsoluteFogHeightM = true;
			P.FogFallbackHeightM = 1510.0;
			P.FogDensity = 0.00045f;
			P.FogHeightFalloff = 0.05f;
			P.FogStartDistanceCm = 30000.0f;
			P.FogMaxOpacity = 0.55f;
			P.DirectionalInscatteringColor = FLinearColor(1.0f, 0.78f, 0.52f, 1.0f);
			P.AutoExposureBias = -0.10f;
			P.AutoExposureMinBrightness = 11.0f;
			P.AutoExposureMaxBrightness = 14.0f;
			P.BloomIntensity = 0.20f;
			P.ColorSaturation = 1.10f;
			P.ColorContrast = 1.08f;
			P.WhiteTemp = 6800.0f;
			P.AerialPerspectiveScale = 1.15f;
			P.MieScatteringScale = 0.0038f;
			P.bHasRakingSolarTime = false; // missions.json 16:00 already rakes Zion walls
		}
		return P;
	}

	// [Gemini GEM-LOOK] ACesiumSunSky::AerialPerspectiveViewDistanceScale is protected; set via cached FProperty* reflection (matching GTGlobeScene.cpp).
	void SetSunSkyAerialPerspectiveScale(ACesiumSunSky* SunSkyActor, float ScaleValue)
	{
		if (!SunSkyActor) { return; }
		UClass* SunSkyClass = ACesiumSunSky::StaticClass();
		static UClass* CachedSunSkyClass = nullptr;
		static FProperty* CachedAerialProp = nullptr;
		if (CachedSunSkyClass != SunSkyClass)
		{
			CachedSunSkyClass = SunSkyClass;
			CachedAerialProp = SunSkyClass ? SunSkyClass->FindPropertyByName(FName(TEXT("AerialPerspectiveViewDistanceScale"))) : nullptr;
		}
		if (const FFloatProperty* FloatProp = CastField<FFloatProperty>(CachedAerialProp))
		{
			FloatProp->SetPropertyValue_InContainer(SunSkyActor, ScaleValue);
		}
		else if (const FDoubleProperty* DoubleProp = CastField<FDoubleProperty>(CachedAerialProp))
		{
			DoubleProp->SetPropertyValue_InContainer(SunSkyActor, static_cast<double>(ScaleValue));
		}
	}

	// [Gemini GEM-LOOK] Lightweight booth VIP showcase hotkey listener (F5-F8, gated on !GIsEditor).
	class FGTLookShowcaseKeys final : public IInputProcessor
	{
	public:
		explicit FGTLookShowcaseKeys(UGTFlyLookSubsystem* InOwner) : Owner(InOwner) {}
		virtual void Tick(const float DeltaTime, FSlateApplication& SlateApp, TSharedRef<ICursor> Cursor) override {}
		virtual bool HandleKeyDownEvent(FSlateApplication& SlateApp, const FKeyEvent& InKeyEvent) override
		{
			if (InKeyEvent.IsRepeat() || InKeyEvent.IsControlDown() || InKeyEvent.IsAltDown() || InKeyEvent.IsShiftDown())
			{
				return false;
			}
			int32 Preset = -1;
			const FKey Key = InKeyEvent.GetKey();
			if (Key == EKeys::F5) { Preset = 0; }
			else if (Key == EKeys::F6) { Preset = 1; }
			else if (Key == EKeys::F7) { Preset = 2; }
			else if (Key == EKeys::F8) { Preset = 3; }
			if (Preset < 0) { return false; }
			if (UGTFlyLookSubsystem* Sub = Owner.Get())
			{
				Sub->ApplyShowcasePreset(Preset);
				return true;
			}
			return false;
		}
		virtual const TCHAR* GetDebugName() const override { return TEXT("GTLookShowcaseKeys"); }

	private:
		TWeakObjectPtr<UGTFlyLookSubsystem> Owner;
	};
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
	GTArcadeQuality::ApplyOnce();   // ARCADE render tier (-GTRenderQuality=fast|balanced|high); no-op in the booth exe
	bDiag = FParse::Param(FCommandLine::Get(), TEXT("GTLookDiag"));
	if (bDiag) { DumpDiag(InWorld, TEXT("begin play")); }
	{	// experiment flag: -GTSolarTime=<hours> moves the sun (one variable per capture)
		// [Gemini GEM-LOOK] Upgrade hardcoded Waimea 10:00 override to site-specific raking sun (Waimea 08:30 ESE, Lauterbrunnen 16:45, Manhattan 17:10) gated by gt.Look.RakingSun.
		double Hours = 0.0;
		bool bHours = FParse::Value(FCommandLine::Get(), TEXT("GTSolarTime="), Hours);
		if (!bHours && !FParse::Param(FCommandLine::Get(), TEXT("GTNoFlyLook")) && GTCVarRakingSun.GetValueOnGameThread() != 0)
		{
			const FGTMissionLookProfile StartupProf = PickSiteProfile(InWorld.GetMapName());
			if (StartupProf.bHasRakingSolarTime) { Hours = StartupProf.RakingSolarTime; bHours = true; }
		}
		if (bHours)
		{
			for (TActorIterator<ACesiumSunSky> It(&InWorld); It; ++It) { It->SolarTime = Hours; It->UpdateSun(); }
			UE_LOG(LogGTLook, Display, TEXT("GTFLYLOOK startup solar time %.2f"), Hours);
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

	UMaterialInterface* TerrainDetail = nullptr;
	if (GTCVarTerrainDetail.GetValueOnGameThread() != 0 && !FParse::Param(FCommandLine::Get(), TEXT("GTNoTerrainDetail")))
	{
		TerrainDetail = LoadObject<UMaterialInterface>(nullptr, GTTerrainDetailMaterialPath);
		if (!TerrainDetail) { UE_LOG(LogGTLook, Warning, TEXT("GTFLYLOOK terrain detail material %s not found; the plugin's own material stays."), GTTerrainDetailMaterialPath); }
	}
	int32 Tilesets = 0;
	for (TActorIterator<ACesium3DTileset> It(&InWorld); It; ++It)
	{
		if (It->GetTilesetSource() == ETilesetSource::FromCesiumIon && It->GetIonAssetID() == CesiumWorldTerrainAssetId)
		{
			ACesium3DTileset* T = *It;
			// Only a tileset still on the plugin's default material: a map or tool that set its own keeps it. SetMaterial reloads the tileset, so it is done here, before the first load.
			if (TerrainDetail && !T->GetMaterial()) { T->SetMaterial(TerrainDetail); UE_LOG(LogGTLook, Display, TEXT("GTFLYLOOK terrain detail material on %s"), *T->GetActorNameOrLabel()); }
			// ARCADE water (2026-12-08): the water mask on Cesium World Terrain and MI_GT_TerrainWater (the terrain detail plus a water block: waves, tint, foam, sun glitter) on the tiles that touch water. Built by Scripts/look_water.py.
			if (GTArcadeQuality::WaterMaskWanted() && !T->GetWaterMaterial())
			{
				if (UMaterialInterface* WaterMat = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/GroundTruth/Materials/Water/MI_GT_TerrainWater.MI_GT_TerrainWater")))
				{
					T->SetWaterMaterial(WaterMat);
					T->SetEnableWaterMask(true);
					UE_LOG(LogGTLook, Display, TEXT("GTFLYLOOK water mask + water material on %s"), *T->GetActorNameOrLabel());
				}
				else { UE_LOG(LogGTLook, Warning, TEXT("GTFLYLOOK water material MI_GT_TerrainWater not found; the plugin's own stays.")); }
			}
			T->SetMaximumScreenSpaceError(Tier.Sse);
			T->MaximumCachedBytes = Tier.CacheMb * 1024 * 1024;
			// [Gemini GEM-LOOK] Verified Cesium 2.31.0 streaming profile (CWT only, never Google 2275207):
			// drop parallel tile loads 40 -> 18 (CWT) and 12 (Bing raster overlay) to curb main-thread tile spikes,
			// disable Chaos physics meshes on CWT during startup before load gate (baked rasters drive flight/floor/collision),
			// and tighten descendant/sibling/culled-SSE traversal budgets.
			int32 TileLoads = 18;
			FParse::Value(FCommandLine::Get(), TEXT("-GTTileLoads="), TileLoads);
			TileLoads = FMath::Clamp(TileLoads, 8, 128);
			T->MaximumSimultaneousTileLoads = TileLoads;
			if (GTCVarCwtPhysicsMeshes.GetValueOnGameThread() == 0 && T->GetCreatePhysicsMeshes())
			{
				T->SetCreatePhysicsMeshes(false);
			}
			T->PreloadSiblings = false;
			T->ForbidHoles = false;
			T->LoadingDescendantLimit = 12;
			T->EnforceCulledScreenSpaceError = true;
			T->CulledScreenSpaceError = 64.0;
			T->UseLodTransitions = false;

			const int32 OverlayLoads = 12;
			TArray<UCesiumRasterOverlay*> Overlays;
			T->GetComponents<UCesiumRasterOverlay>(Overlays);
			for (UCesiumRasterOverlay* O : Overlays)
			{
				O->SetMaximumScreenSpaceError(Tier.Sse <= 2.0 ? 1.0 : 2.0);
				O->SetMaximumSimultaneousTileLoads(OverlayLoads);
			}
			++Tilesets;
		}
	}

	// Volumetric clouds (2026-11-28, Jake: "this mission could be great with realistic volumetric clouds"): engine cumulus layer + cloud shadows on the terrain.
	// [Gemini GEM-LOOK] Cloud Gate Rule: keep clouds active ONLY when lighting.clouds_bottom_km > 0 unless gt.Look.ForceClouds=1 (or gt.Look.Clouds=1 / Showcase Preset 3).
	const int32 CloudMode = GTCVarClouds.GetValueOnGameThread();
	const bool bForceClouds = GTCVarForceClouds.GetValueOnGameThread() != 0;
	const bool bClouds = (CloudMode != 0) && (CloudMode > 0 || bForceClouds || (CloudMode < 0 && InWorld.GetMapName().Contains(TEXT("WadiRum"))));
	if (bClouds && !FString(FCommandLine::Get()).Contains(TEXT("GTExpCloudBottom="))) { SetCloudsEnabled(InWorld, true); }

	// [Gemini GEM-LOOK] Apply initial ACES color grade, exposure clamp, SkyAtmosphere, fog tuning, and MotionBlurAmount = 0 on the startup map.
	ApplyMissionLookTuning(InWorld, InWorld.GetMapName(), 0);

	// [Gemini GEM-LOOK] Register live booth showcase hotkeys (F5-F8) in standalone/packaged builds only (!GIsEditor).
	if (!GIsEditor && FApp::CanEverRender() && FSlateApplication::IsInitialized() && !ShowcaseKeys.IsValid())
	{
		ShowcaseKeys = MakeShared<FGTLookShowcaseKeys>(this);
		FSlateApplication::Get().RegisterInputPreProcessor(ShowcaseKeys);
	}

	LastPolledPresetCVar = GTCVarPreset.GetValueOnGameThread();
	if (LastPolledPresetCVar != 0)
	{
		ApplyShowcasePreset(LastPolledPresetCVar);
	}

	UE_LOG(LogGTLook, Display, TEXT("GTFLYLOOK tier=%s sse=%.1f cache_mb=%lld terrain_tilesets=%d"), *TierName, Tier.Sse, Tier.CacheMb, Tilesets);
}

void UGTFlyLookSubsystem::Deinitialize()
{
	ClearRuntimeScenery();
	if (ShowcaseKeys.IsValid() && FSlateApplication::IsInitialized())
	{
		FSlateApplication::Get().UnregisterInputPreProcessor(ShowcaseKeys);
	}
	ShowcaseKeys.Reset();
	Super::Deinitialize();
}

void UGTFlyLookSubsystem::ClearRuntimeScenery()
{
	if (ACesium3DTileset* Osm = RuntimeOsmTileset.Get())
	{
		Osm->Destroy();
	}
	RuntimeOsmTileset.Reset();
	if (AStaticMeshActor* Hero = RuntimeHeroActor.Get())
	{
		Hero->Destroy();
	}
	RuntimeHeroActor.Reset();
	GTClearStreetScene(StreetScene);
}

void UGTFlyLookSubsystem::EnsureManhattanScenery(UWorld& InWorld, bool bEnable)
{
	// [Gemini GEM-LOOK] Dynamically spawn Cesium OSM Buildings (ion 96188) + One WTC hero when real_lantern_manhattan runs in the packaged GT_Petrel_Waimea loop,
	// and tear down runtime-spawned actors cleanly when switching to any non-Manhattan mission.
	if (!bEnable)
	{
		if (RuntimeOsmTileset.IsValid() || RuntimeHeroActor.IsValid() || StreetScene.Actors.Num() > 0)
		{
			ClearRuntimeScenery();
			UE_LOG(LogGTLook, Display, TEXT("GTFLYLOOK Manhattan runtime scenery cleared."));
		}
		return;
	}
	if (FParse::Param(FCommandLine::Get(), TEXT("GTNoScenery"))) { return; }

	ACesium3DTileset* Terrain = nullptr;
	ACesium3DTileset* ExistingOsm = nullptr;
	for (TActorIterator<ACesium3DTileset> It(&InWorld); It; ++It)
	{
		ACesium3DTileset* Tileset = *It;
		if (Tileset->GetTilesetSource() == ETilesetSource::FromCesiumIon && Tileset->GetIonAssetID() == CesiumOsmBuildingsAssetId)
		{
			ExistingOsm = Tileset;
		}
		if (!Terrain && Tileset->GetTilesetSource() == ETilesetSource::FromCesiumIon && Tileset->GetIonAssetID() == CesiumWorldTerrainAssetId
			&& !Tileset->Tags.Contains(FName(TEXT("gt:brief-holo"))) && !Tileset->Tags.Contains(FName(TEXT("gt:scenery"))))
		{
			Terrain = Tileset;
		}
	}

	AStaticMeshActor* ExistingHero = nullptr;
	for (TActorIterator<AStaticMeshActor> It(&InWorld); It; ++It)
	{
		if (It->Tags.Contains(FName(TEXT("gt:hero"))))
		{
			ExistingHero = *It;
			break;
		}
	}

	// [Gemini GEM-33] Prefer active mission WorldFrame dynamically over static fallback so re-centered bakes align automatically.
	double AnchorLon = ManhattanAnchorLonDeg;
	double AnchorLat = ManhattanAnchorLatDeg;
	double AnchorHeight = ManhattanAnchorHeightM;
	for (TActorIterator<AGTGreyboxPawn> It(&InWorld); It; ++It)
	{
		if (It->HasMission() && It->GetMission())
		{
			const FGTEnuFrame& WF = It->GetMission()->WorldFrame;
			AnchorLon = WF.GetLonDeg();
			AnchorLat = WF.GetLatDeg();
			AnchorHeight = WF.GetHeightM();
			break;
		}
	}
	const bool bHeroFrame = FMath::Abs(AnchorLon - ManhattanHeroFrameLonDeg) < 1e-6 && FMath::Abs(AnchorLat - ManhattanHeroFrameLatDeg) < 1e-6;
	const float LandmarkClipOn = bHeroFrame ? 1.0f : 0.0f;
	const bool bStyleFrame = FMath::Abs(AnchorLon - ManhattanStyleFrameLonDeg) < 1e-6 && FMath::Abs(AnchorLat - ManhattanStyleFrameLatDeg) < 1e-6;
	const float FacadeStyleOn = (bStyleFrame && !FParse::Param(FCommandLine::Get(), TEXT("GTNoFacadeStyle"))) ? 1.0f : 0.0f;

	ACesiumGeoreference* Geo = Terrain ? Terrain->ResolveGeoreference() : ACesiumGeoreference::GetDefaultGeoreference(&InWorld);
	float GroundZCm = 0.0f;
	if (Geo)
	{
		const FVector LocalAnchor = Geo->TransformLongitudeLatitudeHeightPositionToUnreal(FVector(AnchorLon, AnchorLat, AnchorHeight));
		GroundZCm = static_cast<float>(Geo->GetActorTransform().TransformPosition(LocalAnchor).Z);
	}

	if (!ExistingOsm)
	{
		ACesium3DTileset* Osm = InWorld.SpawnActorDeferred<ACesium3DTileset>(ACesium3DTileset::StaticClass(), FTransform::Identity, nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
		if (Osm)
		{
			Osm->Tags.Add(FName(TEXT("gt:tileset:osm-buildings-picture-only")));
			Osm->Tags.Add(FName(TEXT("gt:picture-only")));
			Osm->Tags.Add(FName(TEXT("gt:scenery")));
			Osm->SetTilesetSource(ETilesetSource::FromCesiumIon);
			Osm->SetIonAssetID(CesiumOsmBuildingsAssetId);
			if (Terrain)
			{
				const FString TerrainToken = Terrain->GetIonAccessToken();
				if (!TerrainToken.IsEmpty()) { Osm->SetIonAccessToken(TerrainToken); }
				if (Terrain->GetCesiumIonServer()) { Osm->SetCesiumIonServer(Terrain->GetCesiumIonServer()); }
			}
			if (Geo) { Osm->SetGeoreference(TSoftObjectPtr<ACesiumGeoreference>(Geo)); }

			UMaterialInterface* BaseOsmMat = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/GroundTruth/Maps/Materials/MI_GT_OSM_Buildings_Hero.MI_GT_OSM_Buildings_Hero"));
			if (!BaseOsmMat)
			{
				BaseOsmMat = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/GroundTruth/Maps/Materials/MI_GT_OSM_Buildings.MI_GT_OSM_Buildings"));
			}
			if (BaseOsmMat)
			{
				UMaterialInstanceDynamic* OsmMid = UMaterialInstanceDynamic::Create(BaseOsmMat, Osm);
				if (OsmMid)
				{
					OsmMid->SetScalarParameterValue(TEXT("GroundZ"), GroundZCm);
					OsmMid->SetScalarParameterValue(TEXT("MaskHalfM"), ManhattanHeroMaskHalfM);
					OsmMid->SetScalarParameterValue(TEXT("ClipOn"), LandmarkClipOn);
					OsmMid->SetScalarParameterValue(TEXT("StyleOn"), FacadeStyleOn);
					OsmMid->SetScalarParameterValue(TEXT("GeoNormal"), FParse::Param(FCommandLine::Get(), TEXT("GTOldFacadeNormals")) ? 0.0f : 1.0f);   // before-shot switch for the 2026-12-11 facade fix
					OsmMid->SetScalarParameterValue(TEXT("StyleHalfM"), ManhattanStyleHalfM);
					// [Gemini GEM-R2] Daytime bright glass (Dusk 0.35 -> 0.08) and reduced street-level AO crush (AOAmt 0.55 -> 0.25).
					OsmMid->SetScalarParameterValue(TEXT("Dusk"), 0.08f);
					OsmMid->SetScalarParameterValue(TEXT("AOAmt"), 0.25f);
					OsmMid->SetScalarParameterValue(TEXT("GlassRough"), 0.10f);
					Osm->SetMaterial(OsmMid);
				}
				else
				{
					Osm->SetMaterial(BaseOsmMat);
				}
			}

			// Picture-only 60 FPS Cesium streaming profile for OSM Buildings.
			Osm->SetCreatePhysicsMeshes(false);
			Osm->SetMaximumScreenSpaceError(12.0);
			Osm->MaximumCachedBytes = 256 * 1024 * 1024;
			Osm->MaximumSimultaneousTileLoads = 16;
			Osm->PreloadSiblings = false;
			Osm->ForbidHoles = false;
			Osm->LoadingDescendantLimit = 12;
			Osm->EnforceCulledScreenSpaceError = true;
			Osm->CulledScreenSpaceError = 64.0;
			Osm->UseLodTransitions = false;
			Osm->ShowCreditsOnScreen = true;
			Osm->FinishSpawning(FTransform::Identity);
			Osm->RefreshTileset();
			RuntimeOsmTileset = Osm;
			UE_LOG(LogGTLook, Display, TEXT("GTFLYLOOK Manhattan OSM Buildings spawned: ion=%lld sse=12.0 cache=256MB mat=%s ground_z=%.1f cm mask_half=%.0f m"),
				CesiumOsmBuildingsAssetId, BaseOsmMat ? *BaseOsmMat->GetName() : TEXT("(default)"), GroundZCm, ManhattanHeroMaskHalfM);
		}
	}
	else
	{
		if (UMaterialInstanceDynamic* ExistingMid = Cast<UMaterialInstanceDynamic>(ExistingOsm->GetMaterial()))
		{
			ExistingMid->SetScalarParameterValue(TEXT("GroundZ"), GroundZCm);
			ExistingMid->SetScalarParameterValue(TEXT("MaskHalfM"), ManhattanHeroMaskHalfM);
			ExistingMid->SetScalarParameterValue(TEXT("ClipOn"), LandmarkClipOn);
			ExistingMid->SetScalarParameterValue(TEXT("StyleOn"), FacadeStyleOn);
			ExistingMid->SetScalarParameterValue(TEXT("GeoNormal"), FParse::Param(FCommandLine::Get(), TEXT("GTOldFacadeNormals")) ? 0.0f : 1.0f);
			ExistingMid->SetScalarParameterValue(TEXT("StyleHalfM"), ManhattanStyleHalfM);
		}
	}

	if (!bHeroFrame)
	{
		if (ExistingHero) { ExistingHero->SetActorHiddenInGame(true); }
		UE_LOG(LogGTLook, Display, TEXT("GTFLYLOOK Manhattan hero skipped and landmark clip off: mission frame (%.4f, %.4f) is not the hero's (%.4f, %.4f)."),
			AnchorLon, AnchorLat, ManhattanHeroFrameLonDeg, ManhattanHeroFrameLatDeg);
	}
	else if (!ExistingHero)
	{
		UStaticMesh* HeroMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Game/GroundTruth/Meshes/OsmLandmarks/SM_OsmHero_real_lantern_manhattan.SM_OsmHero_real_lantern_manhattan"));
		if (HeroMesh)
		{
			UMaterialInterface* BaseHeroMat = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/GroundTruth/Maps/Materials/MI_GT_Hero.MI_GT_Hero"));
			AStaticMeshActor* HeroActor = InWorld.SpawnActorDeferred<AStaticMeshActor>(AStaticMeshActor::StaticClass(), FTransform::Identity, nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
			if (HeroActor)
			{
				UStaticMeshComponent* MeshComp = HeroActor->GetStaticMeshComponent();
				MeshComp->SetMobility(EComponentMobility::Movable);
				MeshComp->SetStaticMesh(HeroMesh);
				if (BaseHeroMat)
				{
					UMaterialInstanceDynamic* HeroMid = UMaterialInstanceDynamic::Create(BaseHeroMat, HeroActor);
					if (HeroMid)
					{
						HeroMid->SetScalarParameterValue(TEXT("GroundZ"), GroundZCm);
						HeroMid->SetScalarParameterValue(TEXT("Dusk"), 0.08f);
						HeroMid->SetScalarParameterValue(TEXT("AOAmt"), 0.25f);
						MeshComp->SetMaterial(0, HeroMid);
					}
					else
					{
						MeshComp->SetMaterial(0, BaseHeroMat);
					}
				}
				MeshComp->SetCollisionEnabled(ECollisionEnabled::NoCollision); // picture only: flight reads baked rasters
				MeshComp->SetGenerateOverlapEvents(false);
				HeroActor->Tags.Add(FName(TEXT("gt:hero")));
				HeroActor->Tags.Add(FName(TEXT("gt:picture-only")));
				HeroActor->Tags.Add(FName(TEXT("gt:scenery")));
				HeroActor->FinishSpawning(FTransform::Identity);

				UCesiumGlobeAnchorComponent* Anchor = NewObject<UCesiumGlobeAnchorComponent>(HeroActor, TEXT("GlobeAnchor"));
				HeroActor->AddInstanceComponent(Anchor);
				if (Geo) { Anchor->SetGeoreference(TSoftObjectPtr<ACesiumGeoreference>(Geo)); }
				Anchor->RegisterComponent();
				Anchor->MoveToLongitudeLatitudeHeight(FVector(AnchorLon, AnchorLat, AnchorHeight));
				Anchor->SnapToEastSouthUp();

				RuntimeHeroActor = HeroActor;
				UE_LOG(LogGTLook, Display, TEXT("GTFLYLOOK Manhattan Flatiron + Bridge hero spawned: mesh=%s mat=%s anchor=(%.4f, %.4f, %.2f)"),
					*HeroMesh->GetName(), BaseHeroMat ? *BaseHeroMat->GetName() : TEXT("(default)"), AnchorLon, AnchorLat, AnchorHeight);
			}
		}
		else
		{
			UE_LOG(LogGTLook, Warning, TEXT("GTFLYLOOK Manhattan hero mesh SM_OsmHero_real_lantern_manhattan not found (is GT_Lantern_Manhattan_OSM in the cook list?)."));
		}
	}
	else
	{
		if (UCesiumGlobeAnchorComponent* ExistingAnchor = ExistingHero->FindComponentByClass<UCesiumGlobeAnchorComponent>())
		{
			if (Geo) { ExistingAnchor->SetGeoreference(TSoftObjectPtr<ACesiumGeoreference>(Geo)); }
			ExistingAnchor->MoveToLongitudeLatitudeHeight(FVector(AnchorLon, AnchorLat, AnchorHeight));
			ExistingAnchor->SnapToEastSouthUp();
		}
		if (UStaticMeshComponent* MeshComp = ExistingHero->GetStaticMeshComponent())
		{
			if (UMaterialInstanceDynamic* HeroMid = Cast<UMaterialInstanceDynamic>(MeshComp->GetMaterial(0)))
			{
				HeroMid->SetScalarParameterValue(TEXT("GroundZ"), GroundZCm);
			}
		}
	}

	// 2026-11-30: East River water, street ground (Cesium World Terrain clipped under it) and street props, anchored like the hero (Look/GTStreetScene.h).
	if (StreetScene.Actors.Num() == 0)
	{
		StreetScene = GTSpawnStreetScene(InWorld, Geo, Terrain, TEXT("real_lantern_manhattan"), AnchorLon, AnchorLat, AnchorHeight);
	}
}

void UGTFlyLookSubsystem::SetCloudsEnabled(UWorld& InWorld, bool bOn, double BottomKm, double HeightKm)
{
	if (bOn && FParse::Param(FCommandLine::Get(), TEXT("GTNoClouds"))) { bOn = false; }
	if (!bOn)
	{
		if (AVolumetricCloud* Old = CloudActor.Get())
		{
			if (UVolumetricCloudComponent* OldCC = Old->FindComponentByClass<UVolumetricCloudComponent>()) { OldCC->SetVisibility(false); }
			for (TActorIterator<ACesiumSunSky> It(&InWorld); It; ++It)
			{
				if (UDirectionalLightComponent* L = It->DirectionalLight) { L->bCastCloudShadows = false; L->bCastShadowsOnClouds = false; L->MarkRenderStateDirty(); }
			}
			UE_LOG(LogGTLook, Display, TEXT("GTFLYLOOK clouds off"));
		}
		return;
	}
	AVolumetricCloud* Cl = CloudActor.Get();
	UMaterialInterface* M = nullptr;
	if (!Cl)
	{
		M = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/EngineSky/VolumetricClouds/m_SimpleVolumetricCloud_Inst.m_SimpleVolumetricCloud_Inst"));
		Cl = M ? InWorld.SpawnActor<AVolumetricCloud>(AVolumetricCloud::StaticClass(), FTransform::Identity) : nullptr;
		CloudActor = Cl;
	}
	UVolumetricCloudComponent* CC = Cl ? Cl->FindComponentByClass<UVolumetricCloudComponent>() : nullptr;
	if (!CC)
	{
		UE_LOG(LogGTLook, Warning, TEXT("GTFLYLOOK clouds requested but not spawned (material=%s)"), M ? *M->GetName() : TEXT("NULL, not cooked?"));
		return;
	}
	// Altitudes are km above the sky atmosphere ground (the ellipsoid under CesiumSunSky). The mission gives them (lighting.clouds_bottom_km, e.g.
	// Lauterbrunnen: base above the 2.3 km run top, round the 4 km peaks); otherwise the gt.Look.CloudBottomKm / CloudHeightKm CVars.
	const float Bottom = BottomKm > 0.0 ? (float)BottomKm : GTCVarCloudBottomKm.GetValueOnGameThread();
	const float Height = HeightKm > 0.0 ? (float)HeightKm : GTCVarCloudHeightKm.GetValueOnGameThread();
	if (M) { CC->SetMaterial(M); }
	CC->SetLayerBottomAltitude(Bottom);
	CC->SetLayerHeight(Height);
	// [Gemini GEM-LOOK] 60 FPS volumetric cloud raymarch caps (verified UE 5.8.3 API).
	CC->SetViewSampleCountScale(0.6f);
	CC->SetShadowViewSampleCountScale(0.5f);
	CC->SetReflectionViewSampleCountScale(0.35f);
	CC->SetTracingMaxDistance(120.0f);
	CC->SetShadowTracingDistance(8.0f);
	CC->SetVisibility(true);
	int32 Shadowed = 0;
	for (TActorIterator<ACesiumSunSky> It(&InWorld); It; ++It)
	{
		if (UDirectionalLightComponent* L = It->DirectionalLight)
		{
			// [Gemini GEM-LOOK] Keep cloud shadows on terrain but disable expensive terrain-on-clouds shadows for 60 FPS budget.
			L->bCastCloudShadows = true; L->CloudShadowStrength = 0.6f; L->bCastShadowsOnClouds = false;
			L->MarkRenderStateDirty(); ++Shadowed;
		}
	}
	UE_LOG(LogGTLook, Display, TEXT("GTFLYLOOK clouds on: bottom=%.2f km height=%.2f km cloudShadowLights=%d"), Bottom, Height, Shadowed);
}

void UGTFlyLookSubsystem::ApplyMissionLookTuning(UWorld& InWorld, const FString& SiteTag, int32 PresetIndex)
{
	if (FParse::Param(FCommandLine::Get(), TEXT("GTNoFlyLook"))) { return; }

	FGTMissionLookProfile Prof = PickSiteProfile(SiteTag);
	// [Gemini GEM-LOOK] Showcase preset grading adjustments layered over the active site's baseline.
	if (PresetIndex == 1) // Crisp Morning 08:30
	{
		Prof.WhiteTemp = 6400.0f;
		Prof.DirectionalInscatteringColor = FLinearColor(1.0f, 0.90f, 0.72f, 1.0f);
	}
	else if (PresetIndex == 2) // Golden Hour 17:00
	{
		Prof.WhiteTemp = 7000.0f;
		Prof.AutoExposureBias -= 0.05f;
		Prof.BloomIntensity = FMath::Max(Prof.BloomIntensity, 0.25f);
		Prof.DirectionalInscatteringColor = FLinearColor(1.0f, 0.72f, 0.42f, 1.0f);
	}
	else if (PresetIndex == 3) // Alpine Dramatic Clouds
	{
		Prof.WhiteTemp = 6500.0f;
		Prof.AutoExposureBias -= 0.10f;
		Prof.DirectionalInscatteringColor = FLinearColor(1.0f, 0.80f, 0.56f, 1.0f);
	}

	bHasMissionProfile = true;
	DesiredAerialPerspectiveScale = Prof.AerialPerspectiveScale;
	DesiredFogDensity = Prof.FogDensity;
	DesiredSecondFogDensity = Prof.SecondFogDensity;
	DesiredExposureBias = Prof.AutoExposureBias;

	// [Gemini GEM-LOOK] Fix +0.3 exposure blow-out and apply filmic ACES color grading on PP_Global while preserving MotionBlurAmount = 0.
	for (TActorIterator<APostProcessVolume> It(&InWorld); It; ++It)
	{
		if (!It->bUnbound && !It->GetName().Contains(TEXT("PP_Global"))) { continue; }
		FPostProcessSettings& S = It->Settings;
		S.bOverride_MotionBlurAmount = true;
		S.MotionBlurAmount = 0.0f;

		S.bOverride_AutoExposureMethod = true;
		S.AutoExposureMethod = EAutoExposureMethod::AEM_Histogram;
		S.bOverride_AutoExposureBias = true;
		S.AutoExposureBias = Prof.AutoExposureBias;
		S.bOverride_AutoExposureMinBrightness = true;
		S.AutoExposureMinBrightness = Prof.AutoExposureMinBrightness;
		S.bOverride_AutoExposureMaxBrightness = true;
		S.AutoExposureMaxBrightness = Prof.AutoExposureMaxBrightness;
		S.bOverride_AutoExposureSpeedUp = true;
		S.AutoExposureSpeedUp = 4.0f;
		S.bOverride_AutoExposureSpeedDown = true;
		S.AutoExposureSpeedDown = 2.0f;

		S.bOverride_FilmSlope = true;
		S.FilmSlope = 0.90f;
		S.bOverride_FilmToe = true;
		S.FilmToe = 0.58f;
		S.bOverride_FilmShoulder = true;
		S.FilmShoulder = 0.28f;

		S.bOverride_BloomIntensity = true;
		S.BloomIntensity = Prof.BloomIntensity;
		S.bOverride_BloomThreshold = true;
		S.BloomThreshold = 1.25f;
		S.bOverride_VignetteIntensity = true;
		S.VignetteIntensity = 0.22f;

		S.bOverride_ColorSaturation = true;
		S.ColorSaturation = FVector4(Prof.ColorSaturation, Prof.ColorSaturation, Prof.ColorSaturation, 1.0);
		S.bOverride_ColorContrast = true;
		S.ColorContrast = FVector4(Prof.ColorContrast, Prof.ColorContrast, Prof.ColorContrast, 1.0);
		S.bOverride_WhiteTemp = true;
		S.WhiteTemp = Prof.WhiteTemp;
	}

	// [Gemini GEM-LOOK] Tune HeightFog foreground clarity, directional sun inscattering, and zero-cost SecondFogData valley mist.
	AExponentialHeightFog* Fog = FogActor.Get();
	if (!Fog)
	{
		for (TActorIterator<AExponentialHeightFog> It(&InWorld); It; ++It) { Fog = *It; break; }
		FogActor = Fog;
	}
	if (Fog)
	{
		if (UExponentialHeightFogComponent* Comp = Fog->GetComponent())
		{
			Comp->SetFogDensity(Prof.FogDensity);
			Comp->SetFogHeightFalloff(Prof.FogHeightFalloff);
			Comp->SetStartDistance(Prof.FogStartDistanceCm);
			Comp->SetFogMaxOpacity(Prof.FogMaxOpacity);
			Comp->SetDirectionalInscatteringExponent(6.0f);
			Comp->SetDirectionalInscatteringStartDistance(60000.0f);
			Comp->SetDirectionalInscatteringColor(Prof.DirectionalInscatteringColor);

			FExponentialHeightFogData SecondFog;
			SecondFog.FogDensity = Prof.SecondFogDensity;
			SecondFog.FogHeightFalloff = Prof.SecondFogFalloff;
			SecondFog.FogHeightOffset = Prof.SecondFogHeightOffsetCm;
			Comp->SetSecondFogData(SecondFog);
			Comp->MarkRenderStateDirty();
		}
	}

	// [Gemini GEM-LOOK] Tune SkyAtmosphere AerialPerspectiveViewDistanceScale & MieScatteringScale (keep CesiumSunSky property in sync so Tick preserves it).
	for (TActorIterator<ACesiumSunSky> It(&InWorld); It; ++It)
	{
		SetSunSkyAerialPerspectiveScale(*It, Prof.AerialPerspectiveScale);
		if (USkyAtmosphereComponent* Sky = It->SkyAtmosphere)
		{
			Sky->SetAerialPespectiveViewDistanceScale(Prof.AerialPerspectiveScale);
			Sky->SetMieScatteringScale(Prof.MieScatteringScale);
		}
		// [Gemini GEM-R2] Boost SkyLight ambient bounce on Manhattan (1.35) and restore 1.0 on other missions.
		if (USkyLightComponent* SkyLightComp = It->SkyLight)
		{
			SkyLightComp->SetIntensity(Prof.SkyLightIntensity);
		}
	}
}

bool UGTFlyLookSubsystem::ComputeFallbackFogZCm(UWorld& InWorld, const FString& SiteTag, double& OutWorldZCm) const
{
	const FGTMissionLookProfile Prof = PickSiteProfile(SiteTag);
	ACesiumGeoreference* Geo = ACesiumGeoreference::GetDefaultGeoreference(&InWorld);
	if (Prof.bUseAbsoluteFogHeightM)
	{
		if (Geo)
		{
			const FVector OriginLlh = Geo->GetOriginLongitudeLatitudeHeight();
			const FVector LocalPos = Geo->TransformLongitudeLatitudeHeightPositionToUnreal(FVector(OriginLlh.X, OriginLlh.Y, Prof.FogFallbackHeightM));
			OutWorldZCm = Geo->GetActorTransform().TransformPosition(LocalPos).Z;
			return true;
		}
		OutWorldZCm = FogAuthoredZCm - 4000.0;
		return true;
	}
	const double OffsetCm = Prof.FogFallbackHeightM * 100.0;
	if (Geo)
	{
		OutWorldZCm = Geo->GetActorTransform().TransformPosition(FVector(0.0, 0.0, OffsetCm)).Z;
		return true;
	}
	OutWorldZCm = FogAuthoredZCm + OffsetCm;
	return true;
}

void UGTFlyLookSubsystem::ApplyMission(const FString& MissionId, bool bHasLighting, double TimeZone, double SolarTime, int32 Day, int32 Month, int32 Year, bool bDaylightSaving,
	double CloudBottomKm, double CloudHeightKm)
{
	UWorld* W = GetWorld();
	if (!W) { return; }

	ActiveMissionId = MissionId;
	bHasSavedMissionLighting = bHasLighting;
	SavedTimeZone = TimeZone;
	SavedSolarTime = SolarTime;
	SavedDay = Day;
	SavedMonth = Month;
	SavedYear = Year;
	bSavedDaylightSaving = bDaylightSaving;
	SavedCloudBottomKm = CloudBottomKm;
	SavedCloudHeightKm = CloudHeightKm;
	ActivePresetIndex = 0;

	// [Gemini GEM-LOOK] Apply per-mission ACES/exposure, HeightFog + SecondFogData valley mist, and SkyAtmosphere tuning.
	ApplyMissionLookTuning(*W, MissionId, 0);

	// [Gemini GEM-LOOK] Spawn 3D OSM Buildings + One WTC hero for real_lantern_manhattan inside the packaged GT_Petrel_Waimea loop, and clear on non-Manhattan missions.
	const bool bIsManhattan = MissionId.Equals(TEXT("real_lantern_manhattan"), ESearchCase::IgnoreCase) || MissionId.Contains(TEXT("manhattan"), ESearchCase::IgnoreCase);
	EnsureManhattanScenery(*W, bIsManhattan);

	if (bHasLighting)
	{
		double Hours = SolarTime;
		const bool bExplicit = FParse::Value(FCommandLine::Get(), TEXT("GTSolarTime="), Hours);
		if (!bExplicit && !FParse::Param(FCommandLine::Get(), TEXT("GTNoFlyLook")) && GTCVarRakingSun.GetValueOnGameThread() != 0)
		{
			const FGTMissionLookProfile SiteProf = PickSiteProfile(MissionId);
			if (SiteProf.bHasRakingSolarTime) { Hours = SiteProf.RakingSolarTime; }
		}
		int32 Suns = 0;
		for (TActorIterator<ACesiumSunSky> It(W); It; ++It)
		{
			It->TimeZone = (float)TimeZone; It->SolarTime = (float)Hours; It->Day = Day; It->Month = Month; It->Year = Year; It->UseDaylightSavingTime = bDaylightSaving;
			It->UpdateSun(); ++Suns;
		}
		UE_LOG(LogGTLook, Display, TEXT("GTFLYLOOK mission %s lighting: time_zone=%.1f solar_time=%.2f%s date=%04d-%02d-%02d dst=%d sunsky_actors=%d"), *MissionId, TimeZone, Hours, bExplicit ? TEXT(" (-GTSolarTime override)") : TEXT(""), Year, Month, Day, bDaylightSaving ? 1 : 0, Suns);
	}

	// [Gemini GEM-LOOK] Cloud Gate Rule: keep clouds active ONLY when lighting.clouds_bottom_km > 0 unless gt.Look.ForceClouds=1 or gt.Look.Clouds=1.
	const int32 CloudMode = GTCVarClouds.GetValueOnGameThread();
	const bool bForceClouds = GTCVarForceClouds.GetValueOnGameThread() != 0;
	if (CloudMode == 0)
	{
		SetCloudsEnabled(*W, false);
	}
	else if (CloudMode > 0 || bForceClouds)
	{
		SetCloudsEnabled(*W, true, CloudBottomKm, CloudHeightKm);
	}
	else if (!FParse::Param(FCommandLine::Get(), TEXT("GTFlyLookNoCloudFollow")))
	{
		SetCloudsEnabled(*W, bHasLighting && CloudBottomKm > 0.0, CloudBottomKm, CloudHeightKm);
	}
}

void UGTFlyLookSubsystem::SetFogReference(bool bHas, double WorldZCm)
{
	// WINDOWS-FIX 2026-11-29 (Jake: "near the end of the Halcyon mission there is a lot of fog or greyness"). The maps bake an exponential height fog (density 0.0008, falloff 0.05
	// = twice as dense every 200 m of descent) that sits at the level's world Z 0. The packaged build snaps the georeference to the mission anchor, so for Lauterbrunnen world Z 0 is the
	// 2,197 m saddle and the valley floor at Stechelberg is 1,235 m below the fog: 2^6 = 64 times denser than authored, a pea-soup haze that grows through the whole descent. A mission
	// that gives lighting.fog_ref_height_m moves the fog down to that height, so the authored density applies there and thins above it. gt.Look.FogRef 0 or -GTNoFogRef: map as baked.
	static TAutoConsoleVariable<int32> GTCVarFogRef(TEXT("gt.Look.FogRef"), 1, TEXT("Ground Truth: 1 = honour a mission's lighting.fog_ref_height_m (moves the height fog to that height); 0 = keep the fog where the map baked it."), ECVF_Default);
	UWorld* W = GetWorld();
	if (!W) { return; }
	AExponentialHeightFog* Fog = FogActor.Get();
	if (!Fog)
	{
		for (TActorIterator<AExponentialHeightFog> It(W); It; ++It) { Fog = *It; break; }
		FogActor = Fog;
	}
	if (!Fog) { return; }
	const FVector Where = Fog->GetActorLocation();
	if (!bFogMoved) { FogAuthoredZCm = Where.Z; }   // the baked height, remembered before the first move so a later mission without a reference puts it back
	const bool bFogRefEnabled = GTCVarFogRef.GetValueOnGameThread() != 0 && !FParse::Param(FCommandLine::Get(), TEXT("GTNoFogRef"));
	const bool bNoFlyLook = FParse::Param(FCommandLine::Get(), TEXT("GTNoFlyLook"));

	// [Gemini GEM-LOOK] Preserve S3 explicit fog_ref_height_m; when absent and fly-look is active, anchor below known mission valley floors (Waimea 450m, Zion 1510m, Lauterbrunnen 920m, Manhattan -35m, fallback -40m).
	bool bWant = bHas && bFogRefEnabled;
	double TargetZCm = WorldZCm;
	const TCHAR* AnchorReason = TEXT("mission fog_ref_height_m");
	if (!bHas && bFogRefEnabled && !bNoFlyLook)
	{
		const FString SiteTag = ActiveMissionId.IsEmpty() ? W->GetMapName() : ActiveMissionId;
		if (ComputeFallbackFogZCm(*W, SiteTag, TargetZCm))
		{
			bWant = true;
			AnchorReason = TEXT("site valley-floor anchor");
		}
	}
	if (!bWant && !bFogMoved) { return; }
	const double NewZ = bWant ? TargetZCm : FogAuthoredZCm;
	if (USceneComponent* Root = Fog->GetRootComponent()) { Root->SetMobility(EComponentMobility::Movable); }
	Fog->SetActorLocation(FVector(Where.X, Where.Y, NewZ), false, nullptr, ETeleportType::TeleportPhysics);
	if (UExponentialHeightFogComponent* Comp = Fog->GetComponent()) { Comp->MarkRenderStateDirty(); }
	bFogMoved = bWant;
	UE_LOG(LogGTLook, Display, TEXT("GTFLYLOOK fog %s: height fog reference z %.0f cm (baked z %.0f cm)"), bWant ? AnchorReason : TEXT("restored to the baked height"), NewZ, FogAuthoredZCm);
}

void UGTFlyLookSubsystem::ApplyShowcasePreset(int32 PresetIndex)
{
	UWorld* W = GetWorld();
	if (!W) { return; }
	const int32 Clamped = FMath::Clamp(PresetIndex, 0, 3);
	ActivePresetIndex = Clamped;
	LastPolledPresetCVar = Clamped;
	if (IConsoleVariable* Var = IConsoleManager::Get().FindConsoleVariable(TEXT("gt.Look.Preset")))
	{
		if (Var->GetInt() != Clamped) { Var->Set(Clamped, ECVF_SetByCode); }
	}

	const FString SiteTag = ActiveMissionId.IsEmpty() ? W->GetMapName() : ActiveMissionId;
	ApplyMissionLookTuning(*W, SiteTag, Clamped);

	// Sweep CesiumSunSky solar time according to the showcase preset.
	double TargetHours = 16.0;
	if (Clamped == 0)
	{
		TargetHours = bHasSavedMissionLighting ? SavedSolarTime : 16.0;
		const bool bExplicit = FParse::Value(FCommandLine::Get(), TEXT("GTSolarTime="), TargetHours);
		if (!bExplicit && !FParse::Param(FCommandLine::Get(), TEXT("GTNoFlyLook")) && GTCVarRakingSun.GetValueOnGameThread() != 0)
		{
			const FGTMissionLookProfile SiteProf = PickSiteProfile(SiteTag);
			if (SiteProf.bHasRakingSolarTime) { TargetHours = SiteProf.RakingSolarTime; }
		}
	}
	else if (Clamped == 1) { TargetHours = 8.5; }   // Crisp Morning 08:30
	else if (Clamped == 2) { TargetHours = 17.0; }  // Golden Hour 17:00
	else if (Clamped == 3) { TargetHours = 16.5; }  // Alpine Dramatic Clouds

	for (TActorIterator<ACesiumSunSky> It(W); It; ++It)
	{
		if (bHasSavedMissionLighting)
		{
			It->TimeZone = (float)SavedTimeZone;
			It->Day = SavedDay;
			It->Month = SavedMonth;
			It->Year = SavedYear;
			It->UseDaylightSavingTime = bSavedDaylightSaving;
		}
		It->SolarTime = (float)TargetHours;
		It->UpdateSun();
	}

	// Preset 3 forces volumetric clouds on for VIP showcase; Presets 0..2 restore the Cloud Gate Rule.
	if (Clamped == 3)
	{
		const double BottomKm = SavedCloudBottomKm > 0.0 ? SavedCloudBottomKm : (double)GTCVarCloudBottomKm.GetValueOnGameThread();
		const double HeightKm = SavedCloudBottomKm > 0.0 ? SavedCloudHeightKm : 3.2;
		SetCloudsEnabled(*W, true, BottomKm, HeightKm);
	}
	else
	{
		const int32 CloudMode = GTCVarClouds.GetValueOnGameThread();
		const bool bForceClouds = GTCVarForceClouds.GetValueOnGameThread() != 0;
		const bool bWantClouds = (CloudMode != 0) && (CloudMode > 0 || bForceClouds || (bHasSavedMissionLighting && SavedCloudBottomKm > 0.0));
		SetCloudsEnabled(*W, bWantClouds, SavedCloudBottomKm, SavedCloudHeightKm);
	}

	static const TCHAR* PresetNames[] = { TEXT("Mission Default"), TEXT("Crisp Morning 08:30"), TEXT("Golden Hour 17:00"), TEXT("Alpine Dramatic Clouds") };
	UE_LOG(LogGTLook, Display, TEXT("GTFLYLOOK showcase preset %d (%s): site=%s solar=%.2f"), Clamped, PresetNames[Clamped], *SiteTag, TargetHours);
}

void UGTFlyLookSubsystem::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);
	const int32 PolledPreset = GTCVarPreset.GetValueOnGameThread();
	if (PolledPreset != LastPolledPresetCVar)
	{
		ApplyShowcasePreset(PolledPreset);
	}
	DiagTime += DeltaTime;
	if (bDiag && !bDiagLate && DiagTime > 25.0 && GetWorld()) { bDiagLate = true; DumpDiag(*GetWorld(), TEXT("t=25s")); }
	WinSum += DeltaTime; WinTime += DeltaTime; ++WinFrames; WinMax = FMath::Max<double>(WinMax, DeltaTime);
	if (WinTime >= 10.0)
	{
		UE_LOG(LogGTLook, Display, TEXT("GTFLYLOOK frame_ms avg=%.2f max=%.2f frames=%d"), 1000.0 * WinSum / WinFrames, 1000.0 * WinMax, WinFrames);
		WinSum = WinMax = WinTime = 0.0; WinFrames = 0;
	}
}
