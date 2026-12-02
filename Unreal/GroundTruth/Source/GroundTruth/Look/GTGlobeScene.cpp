#include "Look/GTGlobeScene.h"

#include "Camera/CameraComponent.h"
#include "Cesium3DTileset.h"
#include "CesiumSunSky.h"
#include "Components/ExponentialHeightFogComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SceneComponent.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Engine/ExponentialHeightFog.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GroundTruth.h"
#include "HAL/IConsoleManager.h"
#include "Look/GTFlyLookSubsystem.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Math/RandomStream.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "UObject/UnrealType.h"

namespace
{
	constexpr double kGroundKm = 30.0;    // at or below: the map as it is lit for the mission
	constexpr double kSpaceKm = 300.0;    // at or above: the full space look
	constexpr double kSpaceEv100 = 13.0;  // fixed exposure in space (stills, 2026-11-13); the map's own value is auto exposure
	// 2026-11-29 (Jake: "squares visible on mission globe"): 0.4 until now. The dark lattice over the ocean is the SkyAtmosphere aerial-perspective haze breaking at the terrain tile
	// corners; it is gone at 0 (and only fainter at 0.1 or 0.2), and the globe then reads as a crisp blue marble with a thin bright rim. The map's own value is restored on the way down.
	constexpr double kSpaceAerialScale = 0.0;
	constexpr double kSpaceAtmGroundKm = 12.0;
	constexpr double kStarNits = 22000.0;

	// 2026-11-29 (Jake: "squares visible on mission globe"): experiment switches for the far-ocean tile lattice, so settings can be tried from the command line (-ExecCmds="gt.Globe.AtmGroundKm 40")
	// without a rebuild. Negative = the built-in value below.
	TAutoConsoleVariable<float> GTGlobeCVarAtmGround(TEXT("gt.Globe.AtmGroundKm"), -1.0f, TEXT("Globe: CesiumSunSky CircumscribedGroundHeight (km) in the space view; negative = built-in."), ECVF_Default);
	TAutoConsoleVariable<float> GTGlobeCVarAerial(TEXT("gt.Globe.AerialScale"), -1.0f, TEXT("Globe: CesiumSunSky AerialPerspectiveViewDistanceScale in the space view; negative = built-in."), ECVF_Default);

	double SmoothStep01(double T) { T = FMath::Clamp(T, 0.0, 1.0); return T * T * (3.0 - 2.0 * T); }

	// [Gemini GEM-LOOK] Cache CesiumSunSky FProperty* lookups once per UClass instead of calling FindPropertyByName every tick.
	FProperty* FindSunSkyPropertyCached(const TCHAR* Name)
	{
		UClass* SunSkyClass = ACesiumSunSky::StaticClass();
		static UClass* CachedClass = nullptr;
		static TMap<FName, FProperty*> PropCache;
		if (CachedClass != SunSkyClass)
		{
			PropCache.Reset();
			CachedClass = SunSkyClass;
		}
		const FName Key(Name);
		if (FProperty** Found = PropCache.Find(Key))
		{
			return *Found;
		}
		FProperty* FoundProp = SunSkyClass ? SunSkyClass->FindPropertyByName(Key) : nullptr;
		PropCache.Add(Key, FoundProp);
		return FoundProp;
	}

	double GetSunSkyNumber(ACesiumSunSky* Sky, const TCHAR* Name, double Fallback)
	{
		if (!Sky) { return Fallback; }
		FProperty* P = FindSunSkyPropertyCached(Name);
		if (const FDoubleProperty* D = CastField<FDoubleProperty>(P)) { return D->GetPropertyValue_InContainer(Sky); }
		if (const FFloatProperty* F = CastField<FFloatProperty>(P)) { return F->GetPropertyValue_InContainer(Sky); }
		return Fallback;
	}
}

AGTGlobeSceneActor::AGTGlobeSceneActor()
{
	PrimaryActorTick.bCanEverTick = false;
	SetCanBeDamaged(false);
	SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("Root")));
	GetRootComponent()->SetMobility(EComponentMobility::Movable);
}

double AGTGlobeSceneActor::SpaceFactor(double AltitudeM)
{
	const double Km = FMath::Max(AltitudeM, 1.0) / 1000.0;
	const double T = (FMath::Loge(Km) - FMath::Loge(kGroundKm)) / (FMath::Loge(kSpaceKm) - FMath::Loge(kGroundKm));
	return SmoothStep01(T);
}

void AGTGlobeSceneActor::SetSunSkyNumber(const TCHAR* Name, double Value)
{
	if (!SunSky) { return; }
	FProperty* P = FindSunSkyPropertyCached(Name);
	if (const FDoubleProperty* D = CastField<FDoubleProperty>(P)) { D->SetPropertyValue_InContainer(SunSky.Get(), Value); }
	else if (const FFloatProperty* F = CastField<FFloatProperty>(P)) { F->SetPropertyValue_InContainer(SunSky.Get(), static_cast<float>(Value)); }
	else { UE_LOG(LogGroundTruth, Warning, TEXT("Globe: CesiumSunSky has no number property %s"), Name); }
}

bool AGTGlobeSceneActor::Setup()
{
	if (bSetUp) { return true; }
	UWorld* World = GetWorld();
	if (!World) { return false; }
	{
		TActorIterator<ACesiumSunSky> SkyIt(World);
		if (SkyIt) { SunSky = *SkyIt; }
		TActorIterator<AExponentialHeightFog> FogIt(World);
		if (FogIt) { Fog = *FogIt; }
	}
	if (!SunSky)
	{
		UE_LOG(LogGroundTruth, Warning, TEXT("Globe: no CesiumSunSky in the map; the globe scene is off (the old Drop is unchanged)."));
		return false;
	}
	MapAtmGroundKm = GetSunSkyNumber(SunSky, TEXT("CircumscribedGroundHeight"), 0.0);
	MapAerialScale = GetSunSkyNumber(SunSky, TEXT("AerialPerspectiveViewDistanceScale"), 1.0);
	if (Fog && Fog->GetComponent())
	{
		Fog->GetRootComponent()->SetMobility(EComponentMobility::Movable);
		MapFogDensity = Fog->GetComponent()->FogDensity;
	}
	FParse::Value(FCommandLine::Get(), TEXT("GTGlobeSSE="), GlobeSse);
	bGlobeNoFogCull = FParse::Param(FCommandLine::Get(), TEXT("GTGlobeNoFogCull"));
	for (TActorIterator<ACesium3DTileset> It(World); It; ++It)
	{
		Tilesets.Add(*It);
		MapSse.Add(It->MaximumScreenSpaceError);
	}
	BuildStars();
	bSetUp = true;
	UE_LOG(LogGroundTruth, Display, TEXT("GTFLOW globe scene ready: sky %s, fog %s, %d stars"), *SunSky->GetName(), Fog ? TEXT("yes") : TEXT("none"), Stars ? Stars->GetInstanceCount() : 0);
	return true;
}

void AGTGlobeSceneActor::BuildStars()
{
	UStaticMesh* Sphere = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Sphere.Sphere"));
	UMaterialInterface* Emissive = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/EngineMaterials/EmissiveMeshMaterial.EmissiveMeshMaterial"));
	if (!Sphere || !Emissive)
	{
		UE_LOG(LogGroundTruth, Warning, TEXT("Globe: star sphere or emissive material not found; no stars."));
		return;
	}
	Stars = NewObject<UInstancedStaticMeshComponent>(this, TEXT("Stars"));
	Stars->SetMobility(EComponentMobility::Movable);
	Stars->SetupAttachment(GetRootComponent());
	Stars->SetStaticMesh(Sphere);
	StarMat = UMaterialInstanceDynamic::Create(Emissive, this);
	StarMat->SetVectorParameterValue(TEXT("Color"), FLinearColor(0.85f, 0.92f, 1.0f) * static_cast<float>(kStarNits));
	Stars->SetMaterial(0, StarMat);
	Stars->SetCastShadow(false);
	Stars->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Stars->bAffectDistanceFieldLighting = false;
	Stars->bAffectDynamicIndirectLighting = false;
	Stars->bUseAsOccluder = false;
	Stars->SetVisibility(false);
	Stars->RegisterComponent();
	// Shell radius 200,000 km (beyond any globe view); the unit sphere radius is 50 uu, so scale = R * angular radius / 50.
	constexpr double ShellR = 2.0e10;
	FRandomStream Rng(20261113);
	for (int32 I = 0; I < 2700; ++I)
	{
		const FVector Dir = Rng.GetUnitVector();
		const double Ang = FMath::Lerp(0.00060, 0.0016, FMath::Pow(Rng.FRand(), 3.0));   // mostly faint, a few brighter
		Stars->AddInstance(FTransform(FQuat::Identity, Dir * ShellR, FVector(ShellR * Ang / 50.0)), false);
	}
}

void AGTGlobeSceneActor::Apply(double AltitudeM, const FVector& EyeWorldCm, UCameraComponent* Camera, bool bHoldMapSse)
{
	if (!bSetUp) { return; }
	const double S = SpaceFactor(AltitudeM);
	SetActorLocation(EyeWorldCm);   // the star shell follows the eye, so the stars never parallax
	if (Stars) { Stars->SetVisibility(S > 0.02); }
	// [Gemini GEM-LOOK] Ensure camera post-process blend weight stays 1.0f while the space EV100 lock is active.
	if (Camera && S > 0.01) { Camera->PostProcessBlendWeight = 1.0f; }
	const double SpaceAtmKm = GTGlobeCVarAtmGround.GetValueOnGameThread() >= 0.0f ? static_cast<double>(GTGlobeCVarAtmGround.GetValueOnGameThread()) : kSpaceAtmGroundKm;
	const double SpaceAerial = GTGlobeCVarAerial.GetValueOnGameThread() >= 0.0f ? static_cast<double>(GTGlobeCVarAerial.GetValueOnGameThread()) : kSpaceAerialScale;
	const bool bCvarChanged = (SpaceAtmKm != LastSpaceAtmKm) || (SpaceAerial != LastSpaceAerial);
	if (S == LastSpace && bApplied && bHoldMapSse == bLastHoldSse && !bCvarChanged) { return; }
	const double PrevSpace = LastSpace;
	LastSpaceAtmKm = SpaceAtmKm;
	LastSpaceAerial = SpaceAerial;
	LastSpace = S;
	bLastHoldSse = bHoldMapSse;
	bApplied = true;

	// [Gemini GEM-LOOK] Honour active mission fog/atmosphere/exposure targets from UGTFlyLookSubsystem instead of stale startup defaults.
	const UGTFlyLookSubsystem* Look = GetWorld() ? GetWorld()->GetSubsystem<UGTFlyLookSubsystem>() : nullptr;
	const float TargetFogDensity = Look ? Look->GetDesiredFogDensity(MapFogDensity) : MapFogDensity;
	const float TargetSecondFogDensity = Look ? Look->GetDesiredSecondFogDensity(0.0f) : 0.0f;
	const double TargetAerialScale = Look ? static_cast<double>(Look->GetDesiredAerialPerspectiveScale(static_cast<float>(MapAerialScale))) : MapAerialScale;
	const double TargetExposureBias = Look ? static_cast<double>(Look->GetDesiredExposureBias(-0.15f)) : -0.15;

	if (StarMat) { StarMat->SetVectorParameterValue(TEXT("Color"), FLinearColor(0.85f, 0.92f, 1.0f) * static_cast<float>(kStarNits * S)); }
	if (Fog && Fog->GetComponent())
	{
		Fog->GetComponent()->SetFogDensity(TargetFogDensity * static_cast<float>(1.0 - S));
		Fog->GetComponent()->SetSecondFogDensity(TargetSecondFogDensity * static_cast<float>(1.0 - S));
		Fog->SetActorHiddenInGame(S > 0.999);   // fog under the camera made space blue and blew out the terminator
	}
	for (int32 I = 0; I < Tilesets.Num(); ++I)
	{
		if (ACesium3DTileset* T = Tilesets[I].Get())
		{
			T->SetMaximumScreenSpaceError(FMath::Lerp(MapSse[I], FMath::Min(MapSse[I], GlobeSse), bHoldMapSse ? 0.0 : S));
			if (bGlobeNoFogCull) { T->EnableFogCulling = false; }
		}
	}
	const double AppliedAtmKm = FMath::Lerp(MapAtmGroundKm, SpaceAtmKm, S);
	const double AppliedAerial = FMath::Lerp(TargetAerialScale, SpaceAerial, S);
	SetSunSkyNumber(TEXT("CircumscribedGroundHeight"), AppliedAtmKm);   // kills the dark blob grid on the far ocean
	SetSunSkyNumber(TEXT("AerialPerspectiveViewDistanceScale"), AppliedAerial);

	// [Gemini GEM-LOOK] Log only on meaningful S milestones or CVar changes instead of every Drop tick.
	static TWeakObjectPtr<const AGTGlobeSceneActor> LastLoggedActor;
	static double LastLoggedS = -1.0;
	const bool bFirstForActor = LastLoggedActor.Get() != this || PrevSpace < 0.0;
	const bool bHitEndpoint = (S >= 0.999 && LastLoggedS < 0.999) || (S <= 0.001 && LastLoggedS > 0.001);
	if (bFirstForActor || bCvarChanged || bHitEndpoint || FMath::Abs(S - LastLoggedS) >= 0.15)
	{
		LastLoggedActor = this;
		LastLoggedS = S;
		UE_LOG(LogGroundTruth, Display, TEXT("GTFLOW globe S %.3f alt %.0f km (atm ground %.1f km, AP %.2f)"), S, AltitudeM / 1000.0, AppliedAtmKm, AppliedAerial);
	}
	if (Camera)
	{
		FPostProcessSettings& P = Camera->PostProcessSettings;
		if (S > 0.01)
		{
			// The auto-exposure range narrows onto one value as S rises, so there is no hunting in space and no pop on the way down.
			Camera->PostProcessBlendWeight = 1.0f;
			P.bOverride_AutoExposureMinBrightness = true;
			P.bOverride_AutoExposureMaxBrightness = true;
			P.bOverride_AutoExposureBias = true;
			P.AutoExposureMinBrightness = static_cast<float>(FMath::Lerp(-10.0, kSpaceEv100, S));
			P.AutoExposureMaxBrightness = static_cast<float>(FMath::Lerp(20.0, kSpaceEv100, S));
			P.AutoExposureBias = static_cast<float>(FMath::Lerp(TargetExposureBias, 0.0, S));
		}
		else
		{
			P.bOverride_AutoExposureMinBrightness = false;
			P.bOverride_AutoExposureMaxBrightness = false;
			P.bOverride_AutoExposureBias = false;
		}
	}
}

void AGTGlobeSceneActor::Release(UCameraComponent* Camera)
{
	if (!bSetUp || !bApplied) { return; }
	bApplied = false;
	LastSpace = -1.0;
	const UGTFlyLookSubsystem* Look = GetWorld() ? GetWorld()->GetSubsystem<UGTFlyLookSubsystem>() : nullptr;
	const float TargetFogDensity = Look ? Look->GetDesiredFogDensity(MapFogDensity) : MapFogDensity;
	const float TargetSecondFogDensity = Look ? Look->GetDesiredSecondFogDensity(0.0f) : 0.0f;
	const double TargetAerialScale = Look ? static_cast<double>(Look->GetDesiredAerialPerspectiveScale(static_cast<float>(MapAerialScale))) : MapAerialScale;
	if (Stars) { Stars->SetVisibility(false); }
	if (Fog && Fog->GetComponent())
	{
		Fog->GetComponent()->SetFogDensity(TargetFogDensity);
		Fog->GetComponent()->SetSecondFogDensity(TargetSecondFogDensity);
		Fog->SetActorHiddenInGame(false);
	}
	for (int32 I = 0; I < Tilesets.Num(); ++I)
	{
		if (ACesium3DTileset* T = Tilesets[I].Get()) { T->SetMaximumScreenSpaceError(MapSse[I]); }
	}
	SetSunSkyNumber(TEXT("CircumscribedGroundHeight"), MapAtmGroundKm);
	SetSunSkyNumber(TEXT("AerialPerspectiveViewDistanceScale"), TargetAerialScale);
	if (Camera)
	{
		FPostProcessSettings& P = Camera->PostProcessSettings;
		P.bOverride_AutoExposureMinBrightness = false;
		P.bOverride_AutoExposureMaxBrightness = false;
		P.bOverride_AutoExposureBias = false;
	}
}
