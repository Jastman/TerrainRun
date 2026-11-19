// Ground Truth - WS14 (gt-splat). Splat statistics, re-anchoring and proxy-registration helpers.
// Owned by gt-splat. See Docs/GroundTruth/SPIKE_SPLATS.md.
//
// Why this exists: the Cesium for Unreal 2.31 splat classes (UCesiumGltfGaussianSplatComponent,
// UCesiumGaussianSplatSubsystem, UCesiumGaussianSplatDataInterface) are PRIVATE to CesiumRuntime and not exported,
// so this module never includes or links them. Statistics come from public sources only:
//  - cesium-native's view-update result and the glTF models of the tiles selected for rendering
//    (ACesium3DTileset::GetTileset() is public C++), and
//  - the "SplatCount" user parameter of the plugin's Niagara system, read through UNiagaraComponent (public).

#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "Showcase/Splat/GTSplatTypes.h"
#include "GTSplatLibrary.generated.h"

class ACesium3DTileset;
class ACesiumGeoreference;

/** A local East-South-Up frame (Unreal units, cm) placed on the globe, expressed as a matrix to Unreal world space. */
struct FGTSplatLocalFrame
{
	/** Row-vector matrix (Unreal convention): local ESU centimetres -> Unreal world centimetres. */
	FMatrix LocalEsuToUnreal = FMatrix::Identity;
	/** Anchor in ECEF metres. */
	FVector AnchorEcef = FVector::ZeroVector;
	/** True if the frame uses the ellipsoid's East-North-Up at the anchor; false for a non-georeferenced tileset. */
	bool bGeoreferenced = true;
};

UCLASS()
class GROUNDTRUTH_API UGTSplatLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/** Per-frame LOD and splat statistics for one tileset (valid after the tileset has ticked once). */
	UFUNCTION(BlueprintCallable, Category = "GroundTruth|Splat")
	static FGTSplatFrameStats SampleSplatStats(ACesium3DTileset* Tileset);

	/**
	 * Splats resident on the GPU for the whole world, read from the Cesium splat Niagara system's "SplatCount" user
	 * parameter (all loaded splat tiles, including cached hidden ones that the compute shader discards).
	 * Returns -1 if the Niagara system or the parameter could not be found.
	 */
	UFUNCTION(BlueprintCallable, Category = "GroundTruth|Splat", meta = (WorldContext = "WorldContextObject"))
	static int64 GetResidentSplatCount(const UObject* WorldContextObject);

	/**
	 * World-space box of all resident splats as last set by the plugin (UNiagaraComponent::GetSystemFixedBounds of the
	 * splat system). Returns false if not available. Used for the vertical registration check.
	 */
	UFUNCTION(BlueprintCallable, Category = "GroundTruth|Splat", meta = (WorldContext = "WorldContextObject"))
	static bool GetResidentSplatBounds(const UObject* WorldContextObject, FBox& OutWorldBounds);

	/**
	 * Computes the source anchor of a splat tileset in ECEF metres from its root tile (needs the root tile, i.e. the
	 * tileset.json, to be loaded). OutHalfExtentsM: half size of the root bounding box in metres, X/Y horizontal
	 * (approximate, along the box axes most aligned with east and north), Z along local up.
	 */
	UFUNCTION(BlueprintCallable, Category = "GroundTruth|Splat")
	static bool ComputeSourceAnchor(
		ACesium3DTileset* Tileset,
		const FGTSplatSourceAnchor& Anchor,
		FVector& OutAnchorEcef,
		FVector& OutCenterEcef,
		FVector& OutHalfExtentsM,
		bool& bOutGeoreferenced);

	/** Actor transform that moves content anchored at SourceAnchorEcef to the target site (same georeference). */
	UFUNCTION(BlueprintCallable, Category = "GroundTruth|Splat")
	static FTransform ComputeReanchorTransform(
		ACesiumGeoreference* Georeference,
		FVector SourceAnchorEcef,
		bool bSourceGeoreferenced,
		FVector SourceLocalUpAxis,
		double SourceHeadingDeg,
		double UniformScale,
		FVector TargetLongitudeLatitudeHeight,
		double TargetHeadingDeg);

	/**
	 * One call for gt-world / gt-flow: computes the source anchor and sets the tileset's actor transform so the scan
	 * sits on the site. The tileset's root component must be Movable. Returns false (and changes nothing) until the
	 * root tile is available; call again next frame. Re-call after any georeference origin change.
	 */
	UFUNCTION(BlueprintCallable, Category = "GroundTruth|Splat")
	static bool ApplyRelayAnchor(
		ACesium3DTileset* Tileset,
		const FGTSplatSourceAnchor& SourceAnchor,
		const FGTSplatSite& Site,
		FTransform& OutAppliedTransform);

	/**
	 * Placement analysis: writes a deterministic subsample (every Nth splat, at most about MaxPoints) of the splat
	 * positions of the tiles selected for rendering, in the TILESET frame (ECEF for georeferenced tilesets, the
	 * tileset's own frame otherwise; source units), with colour and largest scale, to a CSV. Positions go through the
	 * same chain as the plugin: tile transform, RTC centre, glTF up-axis to Z-up, node transforms.
	 * OutSummary: point count, bounds and per-axis percentiles over ALL splats of those tiles.
	 */
	static bool DumpSplatPoints(ACesium3DTileset* Tileset, const FString& CsvPath, int32 MaxPoints, FString& OutSummary);

	/** Unreal world position of a point given in a local ENU frame (metres) at an ECEF anchor, rotated by YawDeg. */
	UFUNCTION(BlueprintCallable, Category = "GroundTruth|Splat")
	static FVector EnuMetersToUnreal(
		ACesiumGeoreference* Georeference,
		FVector AnchorEcef,
		bool bGeoreferenced,
		FVector LocalUpAxis,
		FVector EnuMeters,
		double YawDeg);

	// C++ helpers.

	/**
	 * Local ESU frame at an ECEF anchor: the ellipsoid's ENU if georeferenced, else a right-handed ENU built from the
	 * tileset's own axes with LocalUpAxis as up.
	 */
	static FGTSplatLocalFrame MakeLocalFrame(
		ACesiumGeoreference* Georeference, const FVector& AnchorEcef, bool bGeoreferenced, const FVector& LocalUpAxis);

	/** East, North, Up unit vectors (in the tileset/ECEF frame) used by MakeLocalFrame. */
	static void EnuAxes(
		ACesiumGeoreference* Georeference, const FVector& Ecef, bool bGeoreferenced, const FVector& LocalUpAxis,
		FVector& OutEast, FVector& OutNorth, FVector& OutUp);

	/** ENU metres -> local ESU centimetres (east, -north, up, times 100). */
	static FVector EnuMetersToLocalEsuCm(const FVector& EnuMeters);

	/** Compass yaw (deg clockwise from north) as a rotation about local up in an ESU frame. */
	static FMatrix CompassYawMatrix(double YawDeg);
};
