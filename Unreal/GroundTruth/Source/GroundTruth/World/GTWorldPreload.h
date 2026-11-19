#pragma once

#include "CoreMinimal.h"
#include "CesiumCamera.h"
#include "Flow/GTLoadGate.h"

class UWorld;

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

	/** The load state now: how many tilesets count and the lowest GetLoadProgress (0..100) among them. */
	static FGTLoadSample Sample(const UWorld* World, bool bSupportReady);

private:
	bool bActive = false;
	TArray<FCesiumCamera> Saved;
};
