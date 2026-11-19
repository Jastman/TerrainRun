#pragma once

#include "CoreMinimal.h"
#include "UObject/WeakObjectPtr.h"

#include "Flight/GTMath.h"
#include "Radar/GTHeightGridIO.h"

class ACesiumGeoreference;
class UWorld;
struct FGTGreyboxMission;

/**
 * Converts the flight core's local frame (East, North tangent-plane metres, Z absolute ellipsoidal height) to Unreal world
 * space through the level's ACesiumGeoreference, so the aircraft sits on the Cesium terrain the player sees.
 *
 * Which frame: the mission's WorldFrame (the floor anchor, see GTGreyboxMission.h). A core position (E, N, Z) goes to
 * lat and lon from WorldFrame.CoreToLatLon(E, N, Z + HeightOffset) and ellipsoidal height Z + HeightOffset, then
 * through TransformLongitudeLatitudeHeightPositionToUnreal and the georeference actor's own transform. Directions
 * go through the East-South-Up frame at that spot (Unreal's Y is south once georeferenced), so the aircraft's attitude and the
 * camera's view agree with the globe.
 *
 * If the level's georeference origin is far (more than SnapThresholdKm) from the mission anchor, the origin is moved to the
 * anchor for this play session only (never saved), with a warning: it makes the greybox usable in a level that was not built
 * for the mission. Nothing here uses Google geometry, and the ground heights stay on the baked rasters.
 */
class FGTGeoMapper
{
public:
	/** Finds (or creates) the default georeference and binds the mission frames. */
	void Initialize(UWorld* World, const FGTGreyboxMission& Mission, double SnapThresholdKm);

	double GetHeightOffsetM() const { return HeightOffsetM; }
	bool HasGeoreference() const { return Georeference.IsValid(); }

	/** Core position (E, N, Z) to an Unreal world position (centimetres). */
	FVector CoreToWorld(const FGTVec3& CorePositionM) const;

	/** Position and orientation from the core's forward and up vectors (ENU directions). */
	void CoreFrameToWorld(const FGTVec3& CorePositionM, const FGTVec3& CoreForward, const FGTVec3& CoreUp, FVector& OutLocation, FQuat& OutRotation) const;

	/** Like CoreFrameToWorld, but the position and directions are metres in the exact East-North-Up tangent frame at the anchor (Z measured up from the anchor's
	 *  height), however far away: the Choose globe view. The flat lat/lon mapping above is only valid over a map-sized area. */
	void TangentFrameToWorld(const FGTVec3& OffsetM, const FGTVec3& EnuForward, const FGTVec3& EnuUp, FVector& OutLocation, FQuat& OutRotation) const;

	/** One line for the log and the HUD: georeference origin, distance from the anchor. */
	FString Describe() const { return Description; }

private:
	TWeakObjectPtr<ACesiumGeoreference> Georeference;
	FGTEnuFrame WorldFrame;
	double HeightOffsetM = 0.0;
	FString Description;
};
