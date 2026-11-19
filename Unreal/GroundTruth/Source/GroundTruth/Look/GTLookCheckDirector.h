// Ground Truth - WS7 (gt-look). The repeatable LOOK CHECK: with -GTLookCheck -GTLookVariant=<name> in a standalone game
// (-game) on a mission map, this actor applies one look variant, places a camera at the shots listed in the look data
// (Content/GroundTruth/Look/milford_look.json, written by Scripts/look_terrain_diag.py: six chase-camera positions along
// the PETREL route at about 40 m above ground plus two overviews), waits until the visible tilesets report 100% loaded,
// measures frame time, takes a screenshot per shot under Saved/GroundTruth/LookCheck/<variant>/<stamp>/, writes
// results.json and quits. Follows the pattern of the splat spike director.
//
// Variants:
//   baseline          the map as built (Cesium World Terrain + Bing), radar floor and markers hidden
//   baseline_floor    the same with the translucent radar-floor greybox mesh visible (to attribute dark shapes)
//   water_plane_only  (a) a flat water surface at the sea level measured from the raster (ellipsoidal metres, never 0)
//   water             (a)+(b): the water surface, the water mask clipped out of Cesium World Terrain with a polygon raster
//                     overlay (our own terrain, never Google), and rock curtain walls where the clipped edge is above water
//   water_detail      water + a cliff detail decal driven by a slope mask baked from the raster (d)
//   water_bathy       (c) the terrain tileset switched to Cesium World Bathymetry (ion 2426648) + the water surface, no clip
//   floor_hologram    the radar-floor greybox shown with the WS7 hologram material (M_GT_LookFloorHologram)
//   google            (e) Google Photorealistic 3D Tiles (ion 2275207) as the picture only: no physics meshes, no
//                     clipping, never sampled, credits on screen; Cesium World Terrain stays loaded but hidden
// Heights are sampled (SampleHeightMostDetailed) at the diagnostic points from the visible Cesium terrain tileset only
// (World Terrain or Bathymetry), never from Google.
//
// Other flags: -GTLookSSE=<n> (default 2), -GTLookData=<path relative to Content>, -GTLookKeepOpen, -GTLookShots=<n>,
// -GTLookTimeout=<s per shot, default 60>. The ion token is never read or logged here (the module puts it in memory).

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "GTLookCheckDirector.generated.h"

class ACameraActor;
class ACesium3DTileset;
class ACesiumGeoreference;
class UInstancedStaticMeshComponent;
struct FCesium3DTilesetLoadFailureDetails;
struct FCesiumSampleHeightResult;

DECLARE_LOG_CATEGORY_EXTERN(LogGTLook, Log, All);

struct FGTLookShot
{
	FString Id;
	FString Kind;
	FVector CameraLLH = FVector::ZeroVector;  // lon, lat, ellipsoidal height
	FVector TargetLLH = FVector::ZeroVector;
	double FovDeg = 78.0;
};

struct FGTLookShotResult
{
	FString Id;
	FString File;
	bool bSettled = false;
	double WaitSeconds = 0.0;
	int32 Frames = 0;
	double AvgMs = 0.0;
	double P95Ms = 0.0;
	double AvgGpuMs = 0.0;
	double AvgGameMs = 0.0;
	double AvgRenderMs = 0.0;
};

UCLASS(NotPlaceable, Transient)
class GROUNDTRUTH_API AGTLookCheckDirector : public AActor
{
	GENERATED_BODY()

public:
	AGTLookCheckDirector();

	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;
	virtual void Tick(float DeltaSeconds) override;

private:
	enum class EPhase : uint8 { Boot, WaitHeights, MoveCamera, WaitTiles, Measure, Capture, Done };

	bool LoadData(FString& OutError);
	void BootWorld();
	void ApplyVariant();
	void SpawnWater();
	void SpawnClip();
	void SpawnCurtains();
	void SpawnDetailDecal();
	void SpawnGoogle();
	void RequestHeights();
	void OnHeights(ACesium3DTileset* Tileset, const TArray<FCesiumSampleHeightResult>& Results, const TArray<FString>& Warnings);
	void OnLoadFailure(const FCesium3DTilesetLoadFailureDetails& Details);
	void PlaceCamera(const FGTLookShot& Shot);
	bool TilesSettled() const;
	FVector LlhToWorld(const FVector& LonLatHeight) const;
	FMatrix EsuAt(const FVector& WorldLocation) const;
	UMaterialInterface* LoadMaterialOr(const TCHAR* Path, const FLinearColor& FallbackColor);
	FString OutputDir() const;
	void WriteResults();
	void Finish(const FString& Error);

	// Settings
	FString Variant = TEXT("baseline");
	FString DataFile = TEXT("GroundTruth/Look/milford_look.json");
	double Sse = 2.0;
	double ShotTimeoutSeconds = 60.0;
	int32 MaxShots = 0;
	bool bKeepOpen = false;
	bool bShowFloor = false;

	// Data
	double WaterLevelM = 3.7;
	double WaterPlaneSizeM = 9000.0;
	FVector2D WaterCenterLonLat = FVector2D::ZeroVector;
	double BoundsWest = 0.0, BoundsSouth = 0.0, BoundsEast = 0.0, BoundsNorth = 0.0;
	TArray<TArray<FVector2D>> ClipPolygons;
	struct FCurtain { FVector2D A; FVector2D B; double TopM = 0.0; };
	TArray<FCurtain> Curtains;
	TArray<FGTLookShot> Shots;
	struct FDiagPoint { FString Id; double Lon = 0.0; double Lat = 0.0; double RasterM = 0.0; bool bHasRaster = false; };
	TArray<FDiagPoint> DiagPoints;

	// World
	UPROPERTY() TObjectPtr<ACesiumGeoreference> Georeference;
	UPROPERTY() TObjectPtr<ACesium3DTileset> Terrain;
	UPROPERTY() TObjectPtr<ACesium3DTileset> Google;
	UPROPERTY() TObjectPtr<ACameraActor> Camera;
	UPROPERTY() TObjectPtr<UInstancedStaticMeshComponent> CurtainMeshes;
	UPROPERTY() TArray<TObjectPtr<AActor>> Spawned;

	// Run state
	EPhase Phase = EPhase::Boot;
	double PhaseTime = 0.0;
	double SettledFor = 0.0;
	int32 ShotIndex = 0;
	int32 CaptureFrames = 0;
	TArray<double> FrameMs, GpuMs, GameMs, RenderMs;
	TArray<FGTLookShotResult> ShotResults;
	TArray<FString> Applied;
	TArray<FString> Warnings;
	TArray<FString> LoadFailures;
	TArray<TSharedPtr<class FJsonValue>> HeightRows;
	bool bHeightsDone = false;
	double HeightRequestTime = 0.0;
	FString RunStamp;
	FString FailReason;
	FDelegateHandle LoadFailureHandle;
};
