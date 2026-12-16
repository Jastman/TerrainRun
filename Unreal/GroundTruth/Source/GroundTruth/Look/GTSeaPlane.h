// TERRAIN RUN ARCADE (2026-12-08): a sea for the Free Fly coasts. Free Fly shows Google Photorealistic 3D Tiles (picture only), whose sea is a flat photogrammetry skin; this draws a real
// water surface over it: a polar grid that follows the camera, bent with the Earth's curve by the material's world position offset (M_GT_Sea, built by Scripts/look_water.py), at the
// place's sea height (ellipsoidal metres, a small table in GTSeaPlane.cpp) plus 3.5 m (measured over New York: the Google tiles' sea varies by a few metres from tile to tile) so it covers the tiles' own sea and nothing above it. Land higher than that stays in
// front of it (ordinary depth test). Picture only: no collision, no shadow, never part of flight, floor or radar. -GTNoSea or gt.Water.Sea 0 turns it off.
#pragma once

#include "CoreMinimal.h"
#include "Components/PrimitiveComponent.h"
#include "GameFramework/Actor.h"
#include "Subsystems/WorldSubsystem.h"
#include "GTSeaPlane.generated.h"

class UMaterialInstanceDynamic;

/** The grid mesh: polar rings from 120 m to the far edge, geometric spacing, drawn through the dynamic mesh builder (one proxy, no per-frame upload beyond the engine's own). */
UCLASS()
class GROUNDTRUTH_API UGTSeaPlaneComponent : public UPrimitiveComponent
{
	GENERATED_BODY()

public:
	UGTSeaPlaneComponent();

	void SetSeaMaterial(UMaterialInterface* InMaterial);
	virtual FPrimitiveSceneProxy* CreateSceneProxy() override;
	virtual FBoxSphereBounds CalcBounds(const FTransform& LocalToWorld) const override;
	virtual int32 GetNumMaterials() const override { return 1; }
	virtual void GetUsedMaterials(TArray<UMaterialInterface*>& OutMaterials, bool bGetDebugMaterials = false) const override { if (SeaMaterial) { OutMaterials.Add(SeaMaterial.Get()); } }
	virtual UMaterialInterface* GetMaterial(int32 ElementIndex) const override { return ElementIndex == 0 ? SeaMaterial.Get() : nullptr; }
	virtual void SetMaterial(int32 ElementIndex, UMaterialInterface* InMaterial) override { if (ElementIndex == 0) { SetSeaMaterial(InMaterial); } }

	static constexpr float kFarEdgeCm = 5000000.0f;   // 50 km

private:
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInterface> SeaMaterial;
};

UCLASS()
class GROUNDTRUTH_API AGTSeaPlaneActor : public AActor
{
	GENERATED_BODY()

public:
	AGTSeaPlaneActor();

	/** Places the plane under the camera and tells the material where the sea's tangent point is (world centimetres). */
	void Follow(const FVector& CameraWorldCm, const FVector& SeaTangentWorldCm);
	bool SetupMaterial();

	UPROPERTY(Transient)
	TObjectPtr<UGTSeaPlaneComponent> Plane;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> Mid;
};

/** Spawns the plane while a Free Fly flight is at a place with open sea, removes it afterwards. Self-contained: it reads the Cesium georeference and the Free Fly Google tileset's tag
 *  ("gt:freefly"); the flow director is not touched. */
UCLASS()
class GROUNDTRUTH_API UGTSeaPlaneSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void Deinitialize() override;
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override { RETURN_QUICK_DECLARE_CYCLE_STAT(UGTSeaPlaneSubsystem, STATGROUP_Tickables); }

private:
	void Retire();

	TWeakObjectPtr<AGTSeaPlaneActor> Actor;
	float SinceCheck = 99.0f;
	float SinceLog = 0.0f;
	double SeaM = 0.0;       // ellipsoidal height of the sea at the current place (metres, includes the cover bias)
	bool bWanted = false;
	double SeaFarKm = 50.0;   // the plane's reach at the current place (the actor's XY scale is SeaFarKm / 50)
};
