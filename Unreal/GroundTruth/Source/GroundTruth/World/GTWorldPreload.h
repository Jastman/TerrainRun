#pragma once

#include "CoreMinimal.h"
#include "CesiumCamera.h"
#include "Flow/GTLoadGate.h"

class UWorld;
class ACesium3DTileset;
class UCesiumRasterOverlay;

/**
 * The Unreal side of the world load gate (Flow/GTLoadGate.h; 2026-11-18, Jake: never show 3D tiles or terrain that is low-res or not fully loaded).
 *
 * Cesium only loads what its cameras can see. This helper adds a set of VIRTUAL cameras (Cesium's ACesiumCameraManager::AdditionalCameras: the drop path, the start
 * view, points along the route) so the tilesets stream everything the next scene will show, and reads back the lowest load progress of every tileset in the world
 * (the terrain, the buildings, the Brief hologram's copy). The cameras are released when the world is revealed or the booth is back at the Wall.
 *
 * Picture only: these views never move anything or touch the radar floor; they just keep tiles resident.
 */
class FGTWorldPreload
{
public:
	/** Replaces the virtual views (keeps whatever other code had put in AdditionalCameras, to restore it in Clear). */
	void SetViews(UWorld* World, const TArray<FCesiumCamera>& Views);
	/** Removes our views and restores the manager's earlier ones. Safe to call when nothing is set. */
	void Clear(UWorld* World);
	bool HasViews() const { return bActive; }

	/** A virtual camera at a world position (centimetres) looking along Rotation. */
	static FCesiumCamera MakeCamera(const FVector& WorldLocation, const FQuat& Rotation, double FovDegrees);

	/** A virtual camera at a geodetic eye looking at a geodetic target (degrees, metres above the ellipsoid), placed through the world's default
	 *  georeference. Works before the mission is loaded (the georeference may still sit on another continent: positions are doubles). */
	static bool MakeGeoCamera(UWorld* World, double EyeLonDeg, double EyeLatDeg, double EyeHeightM, double AtLonDeg, double AtLatDeg, double AtHeightM, double FovDegrees, FCesiumCamera& Out);

	/**
	 * Streaming boost (2026-11-30, Jake: "find ways to improve loading speeds by at least 50%"). The flight profile caps parallel tile requests at 18 (terrain)
	 * and 12 (imagery) to keep frame times flat in flight; behind a loading screen or a preload that cap only makes the wait longer. While bOn, every tileset
	 * and raster overlay gets at least TilesetLoads / OverlayLoads; when bOn goes false the values found are put back (unless something else changed them
	 * meanwhile). Call it every tick: tilesets spawned later (Manhattan's buildings) join the boost. 0 = leave that kind alone.
	 * Measured 2026-11-30: 48 / 32 halved the frame rate during the load and slowed it, so the director passes 0 by default (gt.Flow.LoadBoost* cvars).
	 */
	void SetStreamingBoost(UWorld* World, bool bOn, int32 TilesetLoads, int32 OverlayLoads);
	bool IsBoosted() const { return bBoosted; }

	/** The load state now: how many tilesets count and the lowest GetLoadProgress (0..100) among them. */
	static FGTLoadSample Sample(const UWorld* World, bool bSupportReady);

	// [Gemini GEM-LOOK] Instance overload using per-instance LastLogTimeSeconds (resets cleanly on PIE restart / Clear).
	FGTLoadSample SampleProgress(const UWorld* World, bool bSupportReady);

private:
	static FGTLoadSample SampleImpl(const UWorld* World, bool bSupportReady, double& InOutLastLogSeconds, TWeakObjectPtr<const UWorld>& InOutLastLogWorld);

	bool bActive = false;
	TArray<FCesiumCamera> Saved;
	// [Gemini GEM-LOOK] Moved out of function-local static so PIE restarts never suppress GTLOADPROGRESS logs.
	double LastLogTimeSeconds = -10.0;
	TWeakObjectPtr<const UWorld> LastLogWorld;

	bool bBoosted = false;
	struct FBoostedTileset { TWeakObjectPtr<ACesium3DTileset> Tileset; int32 Original = 0; int32 Boosted = 0; };
	struct FBoostedOverlay { TWeakObjectPtr<UCesiumRasterOverlay> Overlay; int32 Original = 0; int32 Boosted = 0; };
	TArray<FBoostedTileset> BoostedTilesets;
	TArray<FBoostedOverlay> BoostedOverlays;
};
