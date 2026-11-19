// Ground Truth - WS14 (gt-splat). Gaussian splat spike S: shared data types.
// Owned by gt-splat. See Docs/GroundTruth/SPIKE_SPLATS.md.
//
// Truthful labelling: any splat tileset flagged as a test stand-in is for internal rendering and performance
// testing only and is NEVER shown at the booth, in a recap, a capability card or a provenance entry.

#pragma once

#include "CoreMinimal.h"
#include "GTSplatTypes.generated.h"

DECLARE_LOG_CATEGORY_EXTERN(LogGTSplat, Log, All);

/** Where on the captured splat tileset the "ground anchor" sits, before it is re-anchored to a relay site. */
UENUM(BlueprintType)
enum class EGTSplatSourceAnchorMode : uint8
{
	/** Bottom of the root tile's oriented bounding box along the local ellipsoid normal (default for scans with ground). */
	BoundingBoxBottom,
	/** Centre of the root tile's bounding volume. */
	BoundingBoxCenter,
	/** Explicit longitude, latitude, height (from the capture notes in CAPTURE_BRIEF.md). */
	ExplicitLongitudeLatitudeHeight,
	/** Explicit point in the tileset's own frame (source units), for example the ground under the scan's subject. */
	TilesetPoint
};

/** How the captured tileset's own location is turned into an anchor point and heading. */
USTRUCT(BlueprintType)
struct FGTSplatSourceAnchor
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "GroundTruth|Splat")
	EGTSplatSourceAnchorMode Mode = EGTSplatSourceAnchorMode::BoundingBoxBottom;

	/** Used only with ExplicitLongitudeLatitudeHeight: X longitude deg, Y latitude deg, Z ellipsoid height m. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "GroundTruth|Splat")
	FVector LongitudeLatitudeHeight = FVector::ZeroVector;

	/** Used only with TilesetPoint: anchor in the tileset frame (ECEF for georeferenced tilesets), source units. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "GroundTruth|Splat")
	FVector TilesetPoint = FVector::ZeroVector;

	/** Compass heading (deg, clockwise from north) of the capture's "main face" in its own location. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "GroundTruth|Splat")
	double HeadingDeg = 0.0;

	/** Added along local up after the anchor is computed, in SOURCE units (before scaling). Negative sinks the scan. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "GroundTruth|Splat")
	double VerticalOffsetM = 0.0;

	/**
	 * Non-georeferenced tilesets only (ion "georeferenced": false; both current stand-ins): which axis of the tileset's
	 * own frame is "up", as a vector (any direction; normalized). Ignored for georeferenced tilesets.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "GroundTruth|Splat")
	FVector LocalUpAxis = FVector(0.0, 0.0, 1.0);

	/** Uniform scale from source units to metres (for example real dish size / dish size in source units). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "GroundTruth|Splat")
	double UniformScale = 1.0;
};

/** A relay site the scan is re-anchored to. One per mission (per aircraft), data-driven. */
USTRUCT(BlueprintType)
struct FGTSplatSite
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "GroundTruth|Splat")
	FString Id;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "GroundTruth|Splat")
	double LongitudeDeg = 0.0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "GroundTruth|Splat")
	double LatitudeDeg = 0.0;

	/** Ellipsoid height (m) of the pad, from the same terrain source as the radar floor. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "GroundTruth|Splat")
	double HeightM = 0.0;

	/** Spike only: ignore HeightM and sample Cesium World Terrain at the site (also measures pad slope). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "GroundTruth|Splat")
	bool bSampleHeightFromTerrain = false;

	/** Compass heading (deg) the scan's main face should point at this site. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "GroundTruth|Splat")
	double HeadingDeg = 0.0;

	/** Radius (m) of the ring of terrain samples used for the "gentle pad" check. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "GroundTruth|Splat")
	double PadCheckRadiusM = 15.0;

	/** Camera distance (m) at which the relay tileset is pre-warmed. Per mission; set from measured load time. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "GroundTruth|Splat")
	double PrewarmDistanceM = 1000.0;

	/**
	 * Radius (m) of the octagonal hole cut in Cesium World Terrain under the scan (UCesiumPolygonRasterOverlay +
	 * ACesiumCartographicPolygon) so the scan's own ground shows. 0 = no hole. A value in [-1, 0) means automatic:
	 * that fraction of the placed scan's smaller horizontal half extent (feathering by overlap). Never applied to
	 * Google tiles.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "GroundTruth|Splat")
	double TerrainHoleRadiusM = 0.0;

	/** True while the site is a synthetic placeholder (no confirmed mission location). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "GroundTruth|Splat")
	bool bSynthetic = true;
};

/** A facility proxy volume authored in the capture's own East-North-Up frame (metres, origin = source anchor). */
USTRUCT(BlueprintType)
struct FGTSplatProxy
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "GroundTruth|Splat")
	FString Id;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "GroundTruth|Splat")
	FString Category;

	/** Centre in source ENU metres: X east, Y north, Z up. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "GroundTruth|Splat")
	FVector CenterSourceEnuM = FVector::ZeroVector;

	/** Full size in metres along the proxy's own axes (X, Y after yaw; Z up). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "GroundTruth|Splat")
	FVector SizeM = FVector(1.0, 1.0, 1.0);

	/** Yaw in the source ENU frame, deg clockwise from north. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "GroundTruth|Splat")
	double YawDeg = 0.0;
};

/** One frame's worth of splat and LOD statistics for one tileset. */
USTRUCT(BlueprintType)
struct FGTSplatFrameStats
{
	GENERATED_BODY()

	/** False until the native tileset exists. */
	UPROPERTY(BlueprintReadOnly, Category = "GroundTruth|Splat")
	bool bValid = false;

	UPROPERTY(BlueprintReadOnly, Category = "GroundTruth|Splat")
	float LoadProgress = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "GroundTruth|Splat")
	int32 TilesLoaded = 0;

	UPROPERTY(BlueprintReadOnly, Category = "GroundTruth|Splat")
	int32 TilesRendered = 0;

	/** Rendered tiles whose glTF has at least one KHR_gaussian_splatting primitive. */
	UPROPERTY(BlueprintReadOnly, Category = "GroundTruth|Splat")
	int32 SplatTilesRendered = 0;

	/** Sum of POSITION accessor counts of splat primitives in the tiles selected for rendering this frame. */
	UPROPERTY(BlueprintReadOnly, Category = "GroundTruth|Splat")
	int64 SplatsRendered = 0;

	/** cesium-native ViewUpdateResult::maxDepthVisited (traversal depth, root = 0). */
	UPROPERTY(BlueprintReadOnly, Category = "GroundTruth|Splat")
	int32 MaxDepthVisited = 0;

	/** Deepest tile depth among the tiles selected for rendering (root = 0). The LOD the visitor sees. */
	UPROPERTY(BlueprintReadOnly, Category = "GroundTruth|Splat")
	int32 DeepestRenderedDepth = 0;

	/** Smallest geometric error (m) among rendered tiles; falls as LOD refines. -1 if none. */
	UPROPERTY(BlueprintReadOnly, Category = "GroundTruth|Splat")
	double MinRenderedGeometricErrorM = -1.0;

	UPROPERTY(BlueprintReadOnly, Category = "GroundTruth|Splat")
	int32 WorkerLoadQueue = 0;

	UPROPERTY(BlueprintReadOnly, Category = "GroundTruth|Splat")
	int32 MainLoadQueue = 0;
};
