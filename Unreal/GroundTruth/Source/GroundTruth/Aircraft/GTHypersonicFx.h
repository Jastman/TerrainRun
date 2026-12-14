// TERRAIN RUN ARCADE (2026-12-08): the hypersonic picture effects of ANTIPODE, driven by GTArcade::FHyperDriver (Arcade/GTArcadeHypersonic.h).
// One actor component on the flight pawn. It only builds anything for ANTIPODE (Bind with another aircraft removes everything), so the other jets and the booth are untouched.
// Effects: leading-edge heat glow (dynamic material instances of the jet's own heat slots), the plasma bow-shock sheath, the Mach 1 vapour cone and shock ring, wingtip
// vortex trails and vapour over the upper wings, a dust wake on the terrain, and a refractive heat haze behind the nozzles. All code-built: no authored assets beyond
// M_GT_HeatHaze (Scripts/hypersonic_make_materials.py, optional: without it the haze is skipped). Picture only.

#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"

#include "Arcade/GTArcadeHypersonic.h"

#include "GTHypersonicFx.generated.h"

class UGTAircraftVisualComponent;
class UGTCueMeshComponent;
class UMaterialInstanceDynamic;
class UStaticMeshComponent;
struct FGTCueVertex;

UCLASS(ClassGroup = (GroundTruth))
class GROUNDTRUTH_API UGTHypersonicFxComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	struct FFrame
	{
		float Dt = 0.0f;
		FVector CameraWorld = FVector::ZeroVector;
		bool bGround = false;
		FVector GroundWorld = FVector::ZeroVector;   // the terrain point under the jet
		double AltitudeM = 0.0;                      // above the ellipsoid: drives the near-space look (Arcade/GTArcadeCeiling.h)
		FVector WorldUp = FVector::UpVector;         // local up in world space (the stars sit on the sphere above it)
	};

	/** Once a frame: builds the effects when the aircraft is ANTIPODE and its model is up (and again when the model is rebuilt); removes them otherwise. */
	void Sync(UGTAircraftVisualComponent* InVisual, bool bAntipode);
	bool IsBound() const { return Visual != nullptr; }
	/** Once a frame, after the aircraft transform is set. Cheap when everything is at zero. */
	void Update(const GTArcade::FHyperOutput& H, const FFrame& Frame);

private:
	void Bind(UGTAircraftVisualComponent* InVisual);
	void Teardown();
	UGTCueMeshComponent* MakeCue(bool bAttached, TObjectPtr<UMaterialInstanceDynamic>& OutMaterial, float Boost);
	void UpdateHeat(const GTArcade::FHyperOutput& H);
	void UpdatePlasma(const GTArcade::FHyperOutput& H, const FFrame& F);
	void UpdateBoom(const GTArcade::FHyperOutput& H, const FFrame& F);
	void UpdateTrails(const GTArcade::FHyperOutput& H, const FFrame& F);
	void UpdateVaporSheet(const GTArcade::FHyperOutput& H, const FFrame& F);
	void UpdateHaze(const GTArcade::FHyperOutput& H, const FFrame& F);
	void UpdateNearSpace(const FFrame& F);
	void RestoreSky();

	UPROPERTY(Transient)
	TObjectPtr<UGTAircraftVisualComponent> Visual;
	TWeakObjectPtr<UStaticMeshComponent> BoundBody;
	UPROPERTY(Transient)
	TArray<TObjectPtr<UMaterialInstanceDynamic>> HeatMaterials;
	TArray<float> HeatBase;                        // per HeatMaterials: the slot's emissive strength at gain 1 (0 = no heat glow)
	TArray<float> RimBase;                         // per HeatMaterials: the slot's rim-light strength (0 = none)
	UPROPERTY(Transient)
	TObjectPtr<UGTCueMeshComponent> Plasma;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> PlasmaMaterial;
	UPROPERTY(Transient)
	TObjectPtr<UGTCueMeshComponent> Boom;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> BoomMaterial;
	UPROPERTY(Transient)
	TObjectPtr<UGTCueMeshComponent> Sheet;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> SheetMaterial;
	UPROPERTY(Transient)
	TObjectPtr<UGTCueMeshComponent> VortexTrail;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> VortexMaterial;
	UPROPERTY(Transient)
	TObjectPtr<UGTCueMeshComponent> DustTrail;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> DustMaterial;
	UPROPERTY(Transient)
	TArray<TObjectPtr<UStaticMeshComponent>> HazePlanes;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> HazeMaterial;

	UPROPERTY(Transient)
	TObjectPtr<UGTCueMeshComponent> Stars;
	TObjectPtr<UGTCueMeshComponent> Aurora;
	TObjectPtr<UMaterialInstanceDynamic> AuroraMaterial;
	float AuroraClock = 0.0f;
	float NearStars = 0.0f;
	bool bSunSaved = false;
	float SunWas = 0.0f;
	float BlendWeightWas = 0.0f;
	FQuat SkyQuat(const FFrame& F);
	FQuat SkyQuatValue = FQuat::Identity;
	bool bSkyQuatSet = false;
	void BuildStarField();
	void UpdateAurora(const FFrame& F, double StarLevel);
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> StarMaterial;
	TWeakObjectPtr<class ACesiumSunSky> SunSky;
	TWeakObjectPtr<class AVolumetricCloud> CloudActor;
	TWeakObjectPtr<class AExponentialHeightFog> FogActor;
	bool bSkyTouched = false;
	bool bExposureSaved = false;
	bool bExposureWas = false;
	bool bExposureManual = false;
	float ExposureWas = 0.0f;
	float ScanClock = 0.0f;
	float SkyRayleigh = 1.0f, SkyMie = 1.0f, SkyAerial = 1.0f, FogDensity = 0.0f;
	bool bCloudWasVisible = true;

	struct FTrailSample { FVector Left, Right, Ground; FVector Up; float Age = 0.0f; };
	TArray<FTrailSample> History;
	uint32 SeenBoom = 0;
	float BoomAge = 99.0f;
	float Clock = 0.0f;
	float LogClock = 0.0f;
	bool bHaveSeenBoom = false;
};
