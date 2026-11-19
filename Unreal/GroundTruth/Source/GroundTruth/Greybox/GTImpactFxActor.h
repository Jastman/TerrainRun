#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"

#include "GTImpactFxActor.generated.h"

class UStaticMeshComponent;
class UPointLightComponent;
class UMaterialInstanceDynamic;

/**
 * The impact effect of a crash (2026-11-10, FLIGHT.md "Crashes"): a bright flash (a sphere that swells and fades, with a point light) and a puff of debris
 * (small cubes thrown back along the line of travel and up, falling under gravity, shrinking away). Engine basic shapes only, no particle system and no
 * assets; it destroys itself after about 3 s. Fictional and illustrative: dark grey and orange debris, nothing that shows a real aircraft or a person.
 */
UCLASS()
class GROUNDTRUTH_API AGTImpactFxActor : public AActor
{
	GENERATED_BODY()

public:
	AGTImpactFxActor();
	virtual void Tick(float DeltaSeconds) override;
	/** Starts the effect at this actor's location. TravelDirection is the aircraft's direction of travel in world space (debris is thrown back along it). */
	void Burst(const FVector& TravelDirection, bool bWall);

private:
	static constexpr int32 DebrisCount = 18;

	UPROPERTY()
	TObjectPtr<USceneComponent> Root;
	UPROPERTY()
	TObjectPtr<UStaticMeshComponent> Flash;
	UPROPERTY()
	TObjectPtr<UPointLightComponent> Light;
	UPROPERTY()
	TArray<TObjectPtr<UStaticMeshComponent>> Debris;
	UPROPERTY()
	TObjectPtr<UMaterialInstanceDynamic> FlashMaterial;

	TArray<FVector> Velocities;
	TArray<FVector> Spins;
	float AgeSeconds = 0.0f;
	bool bBursting = false;
};
