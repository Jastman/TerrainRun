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
	constexpr double kSpaceAerialScale = 0.4;
	constexpr double kSpaceAtmGroundKm = 12.0;
	constexpr double kStarNits = 22000.0;

	double SmoothStep01(double T) { T = FMath::Clamp(T, 0.0, 1.0); return T * T * (3.0 - 2.0 * T); }

	double GetSunSkyNumber(ACesiumSunSky* Sky, const TCHAR* Name, double Fallback)
	{
		FProperty* P = ACesiumSunSky::StaticClass()->FindPropertyByName(FName(Name));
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
	FProperty* P = ACesiumSunSky::StaticClass()->FindPropertyByName(FName(Name));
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
	if (S == LastSpace && bApplied && bHoldMapSse == bLastHoldSse) { return; }
	LastSpace = S;
	bLastHoldSse = bHoldMapSse;
	bApplied = true;

	if (StarMat) { StarMat->SetVectorParameterValue(TEXT("Color"), FLinearColor(0.85f, 0.92f, 1.0f) * static_cast<float>(kStarNits * S)); }
	if (Fog && Fog->GetComponent())
	{
		Fog->GetComponent()->SetFogDensity(MapFogDensity * static_cast<float>(1.0 - S));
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
	SetSunSkyNumber(TEXT("CircumscribedGroundHeight"), FMath::Lerp(MapAtmGroundKm, kSpaceAtmGroundKm, S));   // kills the dark blob grid on the far ocean
	SetSunSkyNumber(TEXT("AerialPerspectiveViewDistanceScale"), FMath::Lerp(MapAerialScale, kSpaceAerialScale, S));
	UE_LOG(LogGroundTruth, Display, TEXT("GTFLOW globe S %.3f alt %.0f km (atm ground %.1f km, AP %.2f)"), S, AltitudeM / 1000.0, GetSunSkyNumber(SunSky, TEXT("CircumscribedGroundHeight"), -1.0), GetSunSkyNumber(SunSky, TEXT("AerialPerspectiveViewDistanceScale"), -1.0));
	if (Camera)
	{
		FPostProcessSettings& P = Camera->PostProcessSettings;
		if (S > 0.01)
		{
			// The auto-exposure range narrows onto one value as S rises, so there is no hunting in space and no pop on the way down.
			P.bOverride_AutoExposureMinBrightness = true;
			P.bOverride_AutoExposureMaxBrightness = true;
			P.bOverride_AutoExposureBias = true;
			P.AutoExposureMinBrightness = static_cast<float>(FMath::Lerp(-10.0, kSpaceEv100, S));
			P.AutoExposureMaxBrightness = static_cast<float>(FMath::Lerp(20.0, kSpaceEv100, S));
			P.AutoExposureBias = static_cast<float>(FMath::Lerp(0.3, 0.0, S));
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
	if (Stars) { Stars->SetVisibility(false); }
	if (Fog && Fog->GetComponent())
	{
		Fog->GetComponent()->SetFogDensity(MapFogDensity);
		Fog->SetActorHiddenInGame(false);
	}
	for (int32 I = 0; I < Tilesets.Num(); ++I)
	{
		if (ACesium3DTileset* T = Tilesets[I].Get()) { T->SetMaximumScreenSpaceError(MapSse[I]); }
	}
	SetSunSkyNumber(TEXT("CircumscribedGroundHeight"), MapAtmGroundKm);
	SetSunSkyNumber(TEXT("AerialPerspectiveViewDistanceScale"), MapAerialScale);
	if (Camera)
	{
		FPostProcessSettings& P = Camera->PostProcessSettings;
		P.bOverride_AutoExposureMinBrightness = false;
		P.bOverride_AutoExposureMaxBrightness = false;
		P.bOverride_AutoExposureBias = false;
	}
}
