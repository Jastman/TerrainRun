// Ground Truth - mission splat target: one captured scene (for example a substation) placed at a mission's relay site
// and shown as ONE Cesium ion Gaussian-splat tileset at a time, chosen by camera distance from a set of LOD assets.
//
// Why a set of assets: Cesium for Unreal cannot clip splats at run time (the splat classes are private), so the scan is
// cropped offline (Tools/splat_crop) into one single-tile asset per LOD. This actor swaps between them with hysteresis
// and pre-warms the next one so the swap never shows a hole.
//
// The scan has its OWN ion access token (separate from the terrain token). The token is read at run time from the
// environment variable GT_SPLAT_ION_TOKEN or from ~/.config/groundtruth/cesium_ion_splat_token and is never logged,
// printed or written anywhere.
//
// No collision against splats (physics meshes off). Google Photorealistic 3D Tiles are never touched.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Greybox/GTRelayCompound.h"
#include "Showcase/Splat/GTSplatTypes.h"
#include "GTSplatTargetActor.generated.h"

class ACesium3DTileset;
class ACesiumCartographicPolygon;
class ACesiumGeoreference;
class UCesiumPolygonRasterOverlay;
class UGTSplatPostScopeComponent;

/** Broadcast when the scan starts or stops being on screen (true = a splat LOD is now showing). */
DECLARE_MULTICAST_DELEGATE_OneParam(FGTSplatShowingChanged, bool /*bShowing*/);

USTRUCT(BlueprintType)
struct FGTSplatTargetConfig
{
	GENERATED_BODY()

	/** ion asset ids, coarsest first (LOD0 ... LOD3). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "GroundTruth|SplatTarget")
	TArray<int64> LodAssetIds;

	/**
	 * Camera distances (m) at which the next finer LOD takes over, descending, one fewer than LodAssetIds.
	 * Example for 4 LODs: {900, 400, 150} -> LOD0 beyond 900 m, LOD1 400-900, LOD2 150-400, LOD3 inside 150.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "GroundTruth|SplatTarget")
	TArray<double> SwitchDistancesM;

	/** Dead band (m) either side of a switch distance, so the camera never flips back and forth. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "GroundTruth|SplatTarget")
	double HysteresisM = 40.0;

	/** The neighbouring LOD starts loading this far (m) before its switch distance. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "GroundTruth|SplatTarget")
	double PrewarmMarginM = 150.0;

	/** Nothing is spawned or loaded while the camera is farther than this (m) from the target. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "GroundTruth|SplatTarget")
	double ActivateDistanceM = 1200.0;

	/**
	 * Where the cropped scan's origin sits on the globe: X longitude deg, Y latitude deg, Z ellipsoid height (m).
	 * The crop tool prints the origin in the capture's East-North-Up frame; Tools/splat_crop/origin_llh.py converts it.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "GroundTruth|SplatTarget")
	FVector SourceOriginLonLatHeight = FVector(4.66875, 45.265095, 453.5);

	/**
	 * True for scans uploaded in their own local frame (not georeferenced), e.g. Cochem and the telescope: the tileset
	 * origin (TilesetPoint) is put on the mission site, LocalUpAxis marks up and UniformScale converts to metres.
	 * False (default) uses SourceOriginLonLatHeight on the globe.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "GroundTruth|SplatTarget")
	bool bLocalFrameScan = false;

	/** Local-frame scans: anchor point in the tileset frame (source units). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "GroundTruth|SplatTarget")
	FVector LocalTilesetPoint = FVector::ZeroVector;

	/** Local-frame scans: which tileset axis is up. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "GroundTruth|SplatTarget")
	FVector LocalUpAxis = FVector(0.0, 0.0, 1.0);

	/** Local-frame scans: source units to metres. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "GroundTruth|SplatTarget")
	double LocalUniformScale = 1.0;

	/** Compass heading (deg) of the scan's main face as captured. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "GroundTruth|SplatTarget")
	double SourceHeadingDeg = 0.0;

	/** Heading (deg) the scan's main face should point at the mission site. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "GroundTruth|SplatTarget")
	double TargetHeadingDeg = 0.0;

	/** Added along local up at the site (m). Negative sinks the scan; tune by eye per mission. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "GroundTruth|SplatTarget")
	double VerticalOffsetM = 0.0;

	/** Radius (m) of the hole cut in Cesium World Terrain under the scan so its own ground shows. 0 = none. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "GroundTruth|SplatTarget")
	double TerrainHoleRadiusM = 0.0;

	/** WINDOWS-FIX 2026-12-02: multiplier on this scan's splat colours while it is on screen (cesium.Splat.ColorScale, put back to 1 afterwards). 1 = as captured.
	 *  For a pale capture (the Byurakan dish) that reads washed out. JSON key: splat_color_scale. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "GroundTruth|SplatTarget")
	double SplatColorScale = 1.0;

	/** Inside this camera distance (m) the finest LOD is always used, whatever the switch distances say. 0 = off (distance switching only). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "GroundTruth|SplatTarget")
	double FinestWithinM = 0.0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "GroundTruth|SplatTarget")
	float MaximumScreenSpaceError = 16.0f;

	/**
	 * The scan target is part of the map itself (a real building drawn by the mission's tilesets and look layers): there is no splat to stream, so no actor is
	 * spawned. The structure layout still applies: its volumes ghost over the building in the Scan and the Debrief and stay hidden otherwise (as over a splat).
	 * JSON: "scene_target": true.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "GroundTruth|SplatTarget")
	bool bSceneTarget = false;
};

UCLASS()
class GROUNDTRUTH_API AGTSplatTargetActor : public AActor
{
	GENERATED_BODY()

public:
	AGTSplatTargetActor();

	/**
	 * Sets where the scan goes: GroundWorldCm is the Unreal world position of the ground point at the site (for example
	 * FGTGeoMapper::CoreToWorld of the relay with its ground height). Call once after spawning.
	 */
	void Configure(const FGTSplatTargetConfig& InConfig, const FVector& GroundWorldCm);

	virtual void Tick(float DeltaSeconds) override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;

	/** True only while a splat LOD is loaded, placed and visible. A rejected token or a failed load keeps it false. */
	bool IsShowing() const { return ShownLod >= 0; }

	/** Fires when IsShowing changes. The flow hides the placeholder boxes on true and brings them back on false (out of range, load failure). */
	FGTSplatShowingChanged OnShowingChanged;
	/** Radius (m) of the live Cesium polygon-overlay clip cut in the terrain under the scan, or 0 when no clip exists (not configured or the terrain was not found). */
	double GetTerrainClipRadiusM() const { return HolePolygon != nullptr ? Config.TerrainHoleRadiusM : 0.0; }

	/** Index of the LOD currently shown, or -1. */
	int32 GetShownLod() const { return ShownLod; }

	/**
	 * One call for the flow: destroys any earlier splat target, then, if Config/splat_targets.json has an entry for
	 * MissionId, spawns the actor at GroundWorldCm. Returns the actor or null (no entry is not an error).
	 */
	static AGTSplatTargetActor* SpawnForMission(UWorld* World, const FString& MissionId, const FVector& GroundWorldCm);

	/** Parses one mission's entry from the JSON text of Config/splat_targets.json. False when absent or malformed. */
	static bool ParseMissionConfig(const FString& JsonText, const FString& MissionId, FGTSplatTargetConfig& OutConfig);

	/**
	 * The structures that stand over this mission's scan (the ghost volumes, the Scan's pick, the Debrief list): the entry's
	 * "structures" object, or that of the entry named by "structures_from" (HALCYON reuses the telescope's), placed with THIS
	 * entry's own yaw, scale and vertical offset so they follow the splat. False when there is no entry, no structures or an invalid
	 * layout (OutWhy says which); the flow then keeps its default compound.
	 */
	static bool ParseStructureLayout(const FString& JsonText, const FString& MissionId, FGTRelayLayout& OutLayout, FGTLayoutPlacement& OutPlacement, FString& OutWhy);

	/** ParseStructureLayout over Config/splat_targets.json. Also false under -GTNoSplatTarget, so a run without the scan keeps the default compound. */
	static bool LoadStructureLayout(const FString& MissionId, FGTRelayLayout& OutLayout, FGTLayoutPlacement& OutPlacement, FString& OutWhy);

	/** True when this mission's entry in Config/splat_targets.json says "scene_target": true (a real building in the map; no splat is streamed). False under -GTNoSplatTarget. */
	static bool LoadIsSceneTarget(const FString& MissionId);

	/** Reads the scan's ion token (env, then file). Empty if neither exists. Never log the result. */
	static FString ReadSplatToken();

	/** Pure LOD choice with hysteresis. Exposed for tests. Thresholds descending; Current -1 = no history. */
	static int32 ChooseLod(double DistanceM, const TArray<double>& SwitchDistancesM, double HysteresisM, int32 Current);

private:
	ACesium3DTileset* SpawnLod(int32 Lod);
	void DestroyLod(int32 Lod);
	/** Cuts the terrain hole once. True when it is done or not wanted; false when the terrain tileset or georeference is not there yet (try again later). */
	bool CreateTerrainHole();
	// [Gemini GEM-LOOK] Cleanly detach the Cesium polygon raster overlay from the terrain tileset and destroy the polygon actor.
	void RemoveTerrainHole();
	/** The one place ShownLod changes, so OnShowingChanged fires exactly when IsShowing flips. */
	void SetShownLod(int32 Lod);

	FGTSplatTargetConfig Config;
	FVector GroundWorld = FVector::ZeroVector;
	FString Token;
	bool bConfigured = false;
	bool bFailedToken = false;
	bool bFailedLoad = false;
	bool bHoleDone = false;
	float LoadStallSeconds = 0.0f;
	float LoadWaitSeconds = 0.0f;

	UPROPERTY(Transient)
	TArray<TObjectPtr<ACesium3DTileset>> Tilesets; // one slot per LOD, null until spawned

	TArray<bool> Placed;

	int32 ShownLod = -1;

	UPROPERTY(Transient)
	TObjectPtr<ACesiumCartographicPolygon> HolePolygon;

	// [Gemini GEM-LOOK] Tracked overlay so EndPlay and splat load-failure fallback cleanly call RemoveFromTileset() + DestroyComponent().
	TWeakObjectPtr<UCesiumPolygonRasterOverlay> HoleOverlay;

	// [Gemini GEM-LOOK] Drives AO / Lumen ShortRangeAO / DOF suppression while a splat LOD is actively shown.
	UPROPERTY(Transient)
	TObjectPtr<UGTSplatPostScopeComponent> PostScope;
};
