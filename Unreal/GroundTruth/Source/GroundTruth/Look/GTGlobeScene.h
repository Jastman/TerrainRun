// Ground Truth - globe scene (Choose + Drop). Docs/GroundTruth/GLOBE_PICKER.md.
//
// The look of the orbit view and the dive, on the map the flow already runs in: black space with a star shell, the thin blue limb of the
// stock CesiumSunSky atmosphere, a fixed exposure, no height fog. Everything is a function of the camera's altitude, so the same code
// carries the dive from orbit down to the mission and hands the map back its own fog, exposure and atmosphere on arrival:
//   Space factor S = 1 above kSpaceKm (pure space look), 0 below kGroundKm (the map as the mission maps are lit), eased in log altitude.
// Recipe validated from stills on 2026-11-13 (Look/GTWowReviewDirector, WowReview/20261113-210026): fog hidden, EV100 13 fixed,
// CircumscribedGroundHeight 12 km (kills the dark blob grid), AerialPerspectiveViewDistanceScale 0.4 (cuts the haze).
// Motion (shimmer, tile pop) is not yet judged.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "GTGlobeScene.generated.h"

class ACesium3DTileset;
class ACesiumSunSky;
class AExponentialHeightFog;
class UCameraComponent;
class UInstancedStaticMeshComponent;
class UMaterialInstanceDynamic;

UCLASS(NotPlaceable, Transient)
class GROUNDTRUTH_API AGTGlobeSceneActor : public AActor
{
	GENERATED_BODY()

public:
	AGTGlobeSceneActor();

	/** Finds the map's sky and fog and builds the (hidden) star shell. Call once the map is up. Returns false when there is no sky. */
	bool Setup();
	bool IsSetUp() const { return bSetUp; }

	/** Space factor 0..1 for an altitude in metres above the ellipsoid (pure function; used by the tests and the readout). */
	static double SpaceFactor(double AltitudeM);

	/** Per frame while the globe scene is on screen. Camera: the player camera whose exposure is driven. EyeWorldCm: where it is. */
	/** bHoldMapSse: keep the map's own terrain SSE (no globe SSE 4) while a mission preload runs, so the preload views are not refined at 4x the tiles (2026-11-19). */
	void Apply(double AltitudeM, const FVector& EyeWorldCm, UCameraComponent* Camera, bool bHoldMapSse = false);

	/** Gives the map its own fog, exposure and atmosphere back. Idempotent. */
	void Release(UCameraComponent* Camera);

private:
	void BuildStars();
	void SetSunSkyNumber(const TCHAR* Name, double Value);

	bool bSetUp = false;
	bool bApplied = false;
	double LastSpace = -1.0;
	bool bLastHoldSse = false;
	double LastSpaceAtmKm = -1.0;
	double LastSpaceAerial = -1.0;

	UPROPERTY() TObjectPtr<ACesiumSunSky> SunSky;
	UPROPERTY() TObjectPtr<AExponentialHeightFog> Fog;
	UPROPERTY() TObjectPtr<UInstancedStaticMeshComponent> Stars;
	UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> StarMat;
	// Tilesets in the map: far out they are asked for more detail (smaller screen-space error) so the low-LOD tile quilt on the ocean goes away.
	TArray<TWeakObjectPtr<ACesium3DTileset>> Tilesets;
	TArray<double> MapSse;
	double GlobeSse = 4.0;   // -GTGlobeSSE=<n>
	bool bGlobeNoFogCull = false;   // -GTGlobeNoFogCull (experiment)

	// The map's own values, read in Setup, restored by Release.
	double MapAtmGroundKm = 0.0;
	double MapAerialScale = 1.0;
	float MapFogDensity = 0.02f;
};
