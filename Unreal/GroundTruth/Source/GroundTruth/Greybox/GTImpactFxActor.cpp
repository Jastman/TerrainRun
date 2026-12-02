#include "Greybox/GTImpactFxActor.h"

#include "Components/PointLightComponent.h"
#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "UObject/ConstructorHelpers.h"

namespace
{
	constexpr float GTFxLifeSeconds = 4.0f;
	constexpr float GTFxFlashSeconds = 0.30f;
	constexpr float GTFxGravity = 980.0f;      // cm/s^2
	constexpr float LightPeak = 4000.0f;       // small: warm wash only, never the flash itself
	// Soft warm orange, low peak, fading to nothing (photosensitivity: no white, no harsh strobe).
	FLinearColor FlashColor(float T) { const float K = 0.9f * FMath::Square(1.0f - T); return FLinearColor(1.0f * K, 0.34f * K, 0.05f * K); }
}

AGTImpactFxActor::AGTImpactFxActor()
{
	PrimaryActorTick.bCanEverTick = true;
	SetCanBeDamaged(false);
	Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	SetRootComponent(Root);
	static ConstructorHelpers::FObjectFinder<UStaticMesh> SphereFinder(TEXT("/Engine/BasicShapes/Sphere.Sphere"));
	static ConstructorHelpers::FObjectFinder<UStaticMesh> CubeFinder(TEXT("/Engine/BasicShapes/Cube.Cube"));
	auto Prepare = [this](UStaticMeshComponent* C, UStaticMesh* Mesh)
	{
		C->SetupAttachment(Root);
		if (Mesh) { C->SetStaticMesh(Mesh); }
		C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		C->SetGenerateOverlapEvents(false);
		C->SetCastShadow(false);
		C->SetVisibility(false);
	};
	Flash = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Flash"));
	Prepare(Flash, SphereFinder.Object);
	Light = CreateDefaultSubobject<UPointLightComponent>(TEXT("Light"));
	// WINDOWS-REVIEW 2026-11-29: a light created in code is not Movable by default. A non-Movable light has no baked lighting here, so the engine counts every
	// primitive it touches as "unbuilt" and draws the red "LIGHTING NEEDS TO BE REBUILT" overlay, and the light itself brightens the whole scene around the burst.
	// The afterburner light (GTAircraftVisual.cpp) is already Movable; this one was missed.
	Light->SetMobility(EComponentMobility::Movable);
	Light->SetupAttachment(Root);
	Light->SetIntensity(0.0f);
	Light->SetAttenuationRadius(6000.0f);
	Light->SetLightColor(FLinearColor(1.0f, 0.55f, 0.15f));
	Light->SetCastShadows(false);
	for (int32 I = 0; I < DebrisCount; ++I)
	{
		UStaticMeshComponent* Piece = CreateDefaultSubobject<UStaticMeshComponent>(*FString::Printf(TEXT("Debris%d"), I));
		Prepare(Piece, CubeFinder.Object);
		Debris.Add(Piece);
	}
}

void AGTImpactFxActor::Burst(const FVector& TravelDirection, bool bWall)
{
	UMaterialInterface* Base = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
	// Flash: unlit emissive (not lit by the point light, so it cannot blow out to white); colour is faded in Tick.
	UMaterialInterface* Emissive = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/EngineMaterials/EmissiveMeshMaterial.EmissiveMeshMaterial"));
	if (Emissive)
	{
		FlashMaterial = UMaterialInstanceDynamic::Create(Emissive, this);
		if (FlashMaterial) { FlashMaterial->SetVectorParameterValue(TEXT("Color"), FlashColor(0.0f)); Flash->SetMaterial(0, FlashMaterial); }
	}
	Velocities.SetNum(DebrisCount);
	Spins.SetNum(DebrisCount);
	FRandomStream Random(9173);
	const FVector Back = -TravelDirection.GetSafeNormal();
	UMaterialInstanceDynamic* HotDebrisMat = nullptr;
	UMaterialInstanceDynamic* DarkDebrisMat = nullptr;
	if (Base)
	{
		// [Gemini GEM-FLIGHT] Share 2 MIDs across all debris pieces instead of allocating 18 per crash.
		HotDebrisMat = UMaterialInstanceDynamic::Create(Base, this);
		if (HotDebrisMat) { HotDebrisMat->SetVectorParameterValue(TEXT("Color"), FLinearColor(1.0f, 0.38f, 0.04f)); }
		DarkDebrisMat = UMaterialInstanceDynamic::Create(Base, this);
		if (DarkDebrisMat) { DarkDebrisMat->SetVectorParameterValue(TEXT("Color"), FLinearColor(0.22f, 0.20f, 0.18f)); }
	}
	for (int32 I = 0; I < DebrisCount; ++I)
	{
		UStaticMeshComponent* Piece = Debris[I];
		if (UMaterialInstanceDynamic* DebrisMat = (I % 4 == 0) ? HotDebrisMat : DarkDebrisMat)
		{
			Piece->SetMaterial(0, DebrisMat);
		}
		const FVector Scatter = FVector(Random.FRandRange(-1.0f, 1.0f), Random.FRandRange(-1.0f, 1.0f), Random.FRandRange(0.0f, 1.0f));
		Velocities[I] = (-Back * Random.FRandRange(100.0f, 600.0f) + Scatter * 1100.0f + FVector(0.0f, 0.0f, bWall ? 500.0f : 1400.0f)) * Random.FRandRange(0.6f, 1.2f);
		Spins[I] = FVector(Random.FRandRange(-400.0f, 400.0f), Random.FRandRange(-400.0f, 400.0f), Random.FRandRange(-400.0f, 400.0f));
		Piece->SetRelativeLocation(FVector(0.0f, 0.0f, 100.0f));
		const float Size = Random.FRandRange(0.35f, 0.9f);
		Piece->SetRelativeScale3D(FVector(Size, Size * Random.FRandRange(0.4f, 1.0f), Size * 0.4f));
		Piece->SetVisibility(true);
	}
	Flash->SetRelativeScale3D(FVector(0.5f));
	Flash->SetVisibility(true);
	Light->SetIntensity(LightPeak);
	AgeSeconds = 0.0f;
	bBursting = true;
}

void AGTImpactFxActor::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (!bBursting) { return; }
	AgeSeconds += DeltaSeconds;
	if (AgeSeconds >= GTFxLifeSeconds) { Destroy(); return; }
	const float FlashT = FMath::Clamp(AgeSeconds / GTFxFlashSeconds, 0.0f, 1.0f);
	if (FlashT >= 1.0f) { Flash->SetVisibility(false); Light->SetIntensity(0.0f); }
	else
	{
		// swells quickly to about 5.5 m across, then fades; the light follows
		const float Swell = 1.0f - FMath::Square(1.0f - FMath::Min(1.0f, FlashT * 2.5f));
		Flash->SetRelativeScale3D(FVector(0.5f + 3.0f * Swell) * (1.0f - 0.6f * FlashT));
		Light->SetIntensity(LightPeak * FMath::Square(1.0f - FlashT));
		if (FlashMaterial) { FlashMaterial->SetVectorParameterValue(TEXT("Color"), FlashColor(FlashT)); }
	}
	const float Fade = 1.0f - FMath::Clamp((AgeSeconds - 2.2f) / (GTFxLifeSeconds - 2.2f), 0.0f, 1.0f);
	for (int32 I = 0; I < Debris.Num(); ++I)
	{
		UStaticMeshComponent* Piece = Debris[I];
		Velocities[I].Z -= GTFxGravity * DeltaSeconds;
		Velocities[I] *= FMath::Max(0.0f, 1.0f - 0.5f * DeltaSeconds);
		Piece->AddRelativeLocation(Velocities[I] * DeltaSeconds);
		Piece->AddLocalRotation(FRotator(Spins[I].X, Spins[I].Y, Spins[I].Z) * DeltaSeconds);
		// [Gemini GEM-FLIGHT] Framerate-independent debris shrink during fade-out (matches ~0.985/frame at 60 fps).
		if (Fade < 1.0f)
		{
			const float Shrink = FMath::Pow(0.4f, FMath::Max(DeltaSeconds, 0.0f) * (1.0f - Fade));
			Piece->SetRelativeScale3D(Piece->GetRelativeScale3D() * Shrink);
		}
	}
}
