#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"

#include <vector>

#include "Flow/GTFlowSnapshot.h"
#include "Scoring/GTGates.h"

#include "GTBriefHoloActor.generated.h"

class ACesium3DTileset;
class FGTGeoMapper;
class IGTGroundQuery;
class UGTCueMeshComponent;
class UMaterialInstanceDynamic;
class UMaterialInterface;
class UMaterialParameterCollection;
class UStaticMeshComponent;
class UTextureRenderTarget2D;
class USceneCaptureComponent2D;
class UGameViewportClient;
class SImage;
struct FSlateBrush;
struct FGTGreyboxMission;

/**
 * The Mission Brief hologram (2026-11-12): a clipped slab of the real Cesium terrain drawn as a military-hologram map (contour lines, a grid, hill-shade, a bright cut
 * edge), with the suggested route, the gates, the radar coverage and a blue drone that flies the route and the gates in a loop, all in the same world position as the real
 * terrain (so the Fly state needs nothing rebuilt).
 *
 * How: a second tileset on the same Cesium World Terrain asset is spawned, with the unlit masked material M_GT_BriefHoloTerrain. That material clips itself to the slab's
 * world rectangle, which this actor writes each frame into the Material Parameter Collection MPC_GT_BriefHolo (the tile material instances are Cesium-internal, so a
 * collection is the way to reach them). The skirt, route, gates, markers, coverage, radar sweep, drone and its trail are dynamic triangle meshes (UGTCueMeshComponent), and a
 * big sphere with M_GT_BriefBackdrop gives the sky and the floor grid. While shown, the rest of the world (the main tilesets, the sun and sky, fog, the compound, the gate
 * rings, the radar-floor sheet) is hidden and restored on exit; if the terrain asset or any of the materials is missing, Build returns false and the caller keeps the old Brief.
 *
 * Presentation only: the flight core, the radar floor and the scoring never read any of it. Scripts/brief_make_materials.py makes the two materials and the collection.
 * Positions come from the baked ground raster, never from Google tiles.
 */
UCLASS()
class GROUNDTRUTH_API AGTBriefHoloActor : public AActor
{
	GENERATED_BODY()

public:
	AGTBriefHoloActor();

	virtual void Tick(float DeltaSeconds) override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;

	/** Builds the slab for this mission (once per mission load). False when the terrain tileset, a material or the collection is missing (nothing is spawned then). */
	bool Build(const FGTMissionBrief& Brief, const std::vector<FGTGate>& Gates, const FGTGeoMapper& Mapper, const IGTGroundQuery& Ground);

	/** Shows or hides the hologram and, with it, hides or restores the real world. */
	void SetShown(bool bShown);
	/** Lets the terrain copy load its tiles before the Brief (it draws nothing until shown: the material clips everything while the reveal is 0). */
	void SetPrewarm(bool bPrewarm);
	bool IsShown() const { return bShown; }
	/** The Drop -> Brief glide (2026-11-18): the camera keeps flying over the REAL world for this long while the hologram terrain loads unseen (slab reveal 0), then the
	 *  world is hidden and the slab reveals. The director blends the camera over the same span. */
	static constexpr double kGlideSeconds = 1.8;
	/** The swap (2026-11-19, third attempt): the camera holds at the Brief pose over the real world at least kHoldMinSeconds and at most kHoldMaxSeconds, until the hologram
	 *  terrain has loaded to kSwapProgress percent (or its load stalls). Then the real-world frame is frozen into a render target and drawn over the viewport (below the UI),
	 *  the world is swapped for the dome underneath it, and the frozen frame fades out over kCrossfadeSeconds: a true cross-fade of two images, no dark frame. */
	static constexpr double kHoldMinSeconds = 0.4;
	static constexpr double kHoldMaxSeconds = 4.0;
	static constexpr float kSwapProgress = 85.0f;
	static constexpr double kCrossfadeSeconds = 1.4;
	static constexpr double kCrossfadeOutSeconds = 1.0;   // Brief -> Launch: the frozen hologram frame fades out over the real world
	static constexpr float kRevealStart = 0.7f;
	bool IsBuilt() const { return bBuilt; }
	/** The Y toggle: the radar coverage cells and the radar sweep. */
	void SetCoverageVisible(bool bVisible);

	/** The slab in the flight core frame: the centre (E, N, ground there) and the larger side in metres, for the Brief camera. */
	FVector GetFrameCentreCore() const { return FrameCentreCore; }
	double GetFrameSpanM() const { return FrameSpanM; }
	/** The chase camera's focus for the Brief (r7): a point just ahead of the drone along its route (flight core frame, metres), and the route heading there in radians (atan2(N, E)). The camera follows the drone while it flies, holds a moment at the end, then glides back to the start as a smooth ease (no jump at the loop restart). False until the route exists. */
	bool GetBriefCamera(FVector& OutFocusCore, double& OutHeadingRad) const;

private:
	struct FPathPoint
	{
		FVector World = FVector::ZeroVector;     // the flight path, world centimetres
		FVector Ground = FVector::ZeroVector;    // the point under it on the terrain (a little above), world centimetres
		FVector Core = FVector::ZeroVector;      // the flight path in the flight core frame (E, N, up), metres
		FVector Forward = FVector::ForwardVector;
		double DistanceM = 0.0;
	};

	void HideWorld();
	void RestoreWorld();
	void PushCollection(float Reveal, float SweepV);
	void BuildStatic(const FGTMissionBrief& Brief, const std::vector<FGTGate>& Gates, const FGTGeoMapper& Mapper, const IGTGroundQuery& Ground);
	void BuildDynamic(double Seconds, double Reveal);
	bool SampleDrone(double DistanceM, FVector& OutWorld, FVector& OutForward) const;
	FVector SampleCore(double DistanceM) const;
	/** One loop of the drone: it flies the route, holds at the end, then (hidden) the camera eases back to the start. */
	void DroneClock(double Seconds, double& OutDroneDist, double& OutCamDist, bool& bOutDroneVisible) const;
	FVector ToLocal(const FVector& World) const { return World - Origin; }

	UPROPERTY(Transient)
	TObjectPtr<USceneComponent> SceneRoot;
	UPROPERTY(Transient)
	TObjectPtr<UGTCueMeshComponent> StaticCues;
	UPROPERTY(Transient)
	TObjectPtr<UGTCueMeshComponent> CoverageCues;
	UPROPERTY(Transient)
	TObjectPtr<UGTCueMeshComponent> DynamicCues;
	UPROPERTY(Transient)
	TObjectPtr<UStaticMeshComponent> Dome;
	UPROPERTY(Transient)
	TObjectPtr<ACesium3DTileset> Tileset;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialParameterCollection> Collection;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> CueMid;

	TArray<TWeakObjectPtr<AActor>> HiddenByUs;

	bool bBuilt = false;
	bool bShown = false;
	bool bCoverageVisible = true;
	bool bHasRadar = false;

	FVector Origin = FVector::ZeroVector;            // world centimetres: the slab centre at the base height
	FVector2D SlabMin = FVector2D::ZeroVector;       // world X, Y centimetres
	FVector2D SlabMax = FVector2D::ZeroVector;
	double BaseZ = 0.0;                              // world centimetres
	double RangeZ = 1.0;
	double ContourCm = 2500.0;
	double SlabMinE = 0.0, SlabMaxE = 0.0, SlabMinN = 0.0, SlabMaxN = 0.0;   // the slab in core metres
	FVector FrameCentreCore = FVector::ZeroVector;
	double FrameSpanM = 1000.0;
	double DroneSizeCm = 2000.0;

	// Drone loop.
	TArray<FPathPoint> Path;
	TArray<FVector> GateLabelPos;   // component-local, above each gate, where its number is drawn
	double PathLengthM = 0.0;
	double DroneSpeedMps = 100.0;
	double TrailLengthM = 400.0;
	double DroneClockSeconds = 0.0;   // the clock BuildDynamic and the Brief camera share

	// Radar: a precomputed polar ground grid (world centimetres, Z draped on the ground) so the sweep wedge costs nothing per frame.
	static constexpr int32 PolarColumns = 120;
	static constexpr int32 PolarRings = 24;
	TArray<FVector> PolarGrid;          // PolarColumns * (PolarRings + 1)
	TArray<uint8> PolarValid;
	double RadarRangeM = 0.0;

	// Clock: seconds since the hologram was shown, and since the terrain finished loading (the reveal starts then, or after a timeout).
	double ShownSeconds = 0.0;
	double RevealStartSeconds = -1.0;
	bool bLoggedReveal = false;
	bool bWorldHidden = false;           // the glide is over: the real world is hidden and the dome shown
	double ExposureFastUntil = -1.0;     // world time until which the camera's auto-exposure adapts fast (hand-over between the dark hologram and the bright world)
	bool bExposureFast = false;
	// The frozen-frame cross-fade: BeginFreeze() renders the current view into FreezeRT and shows it as a Slate image over the game viewport (under the UI).
	bool BeginFreeze(double FadeSeconds);
	void TickFreeze(float DeltaSeconds);
	void EndFreeze();
	UPROPERTY(Transient)
	TObjectPtr<UTextureRenderTarget2D> FreezeRT;
	UPROPERTY(Transient)
	TObjectPtr<USceneCaptureComponent2D> FreezeCapture;
	TSharedPtr<FSlateBrush> FreezeBrush;
	TSharedPtr<SImage> FreezeImage;
	TWeakObjectPtr<UGameViewportClient> FreezeViewport;
	double FreezeFadeSeconds = 1.0;
	double FreezeAge = -1.0;             // seconds since the frozen frame went up; < 0 when none
	float LastProgress = -1.0f;
	double LastProgressChangeSeconds = 0.0;
	void SetExposureFast(bool bFast);
};
