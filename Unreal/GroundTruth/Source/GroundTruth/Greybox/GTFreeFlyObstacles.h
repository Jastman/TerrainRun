// TERRAIN RUN ARCADE, Free Fly: the engine side of the collision (Arcade/GTArcadeFreeFlyCollision.h holds the rules and the tests).
//
// The two layers the aircraft cannot pass through are Cesium World Terrain and, at a city, Cesium OSM Buildings (ion 96188). Both are loaded and never drawn in Free Fly (World Terrain is
// hidden under the Google picture, the buildings tileset is spawned hidden), with their physics meshes on. A frame's movement is swept as a sphere against those meshes only: the Google
// Photorealistic 3D Tiles have no physics meshes and are never asked. Enable at the free flight's load, Disable when the session ends.
#pragma once

#include "CoreMinimal.h"
#include "Arcade/GTArcadeFreeFlyCollision.h"

class ACesium3DTileset;
class AActor;
class UWorld;
class FGTGeoMapper;

class FGTFreeFlyObstacles final : public GTArcade::FFCollision::IObstacle
{
public:
	/** Turns the collision layers on for the world: World Terrain gets its physics meshes, and with bBuildings an OSM Buildings tileset is spawned (hidden, physics on). */
	void Enable(UWorld* World, const FGTGeoMapper* InMapper, AActor* InIgnore, bool bBuildings);
	/** Restores World Terrain as it was and removes the buildings tileset. Logs the cost of the sweeps made. */
	void Disable();
	bool IsEnabled() const { return bEnabled; }
	TOptional<float> CopterSpawnLoadProgress() const;
	bool IsCopterSpawnClear(const FGTVec3& Start, double Heading, double HullRadiusM, double ProbeTopM) const;

	virtual bool SegmentHit(const FGTVec3& A, const FGTVec3& B, double Radius, double& OutT, bool& bOutWall) const override;

private:
	bool bEnabled = false;
	TWeakObjectPtr<UWorld> WorldPtr;
	const FGTGeoMapper* Mapper = nullptr;
	TWeakObjectPtr<AActor> Ignore;
	TWeakObjectPtr<ACesium3DTileset> Terrain;
	TWeakObjectPtr<ACesium3DTileset> Buildings;
	bool bTerrainPhysicsWas = false;
	bool bTerrainPhysicsChanged = false;
	// Cost bookkeeping (mutable: SegmentHit is const).
	mutable int64 Sweeps = 0;
	mutable double SweepSecondsTotal = 0.0;
	mutable double SweepSecondsMax = 0.0;
	mutable int32 HitsLogged = 0;
};
