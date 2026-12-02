#include "Greybox/GTGeoMapper.h"

#include "CesiumGeoreference.h"
#include "Engine/World.h"
#include "GroundTruth.h"
#include "Greybox/GTGreyboxMission.h"
#include "Math/RotationMatrix.h"

void FGTGeoMapper::Initialize(UWorld* World, const FGTGreyboxMission& Mission, double SnapThresholdKm)
{
	WorldFrame = Mission.WorldFrame;
	HeightOffsetM = Mission.WorldHeightOffsetM;
	Georeference = World ? ACesiumGeoreference::GetDefaultGeoreference(World) : nullptr;
	ACesiumGeoreference* Geo = Georeference.Get();
	if (!Geo)
	{
		Description = TEXT("NO Cesium georeference in the level");
		UE_LOG(LogGroundTruth, Error, TEXT("Greybox: no ACesiumGeoreference found or created; the aircraft cannot be placed on the globe."));
		return;
	}
	const FVector Origin = Geo->GetOriginLongitudeLatitudeHeight();   // X lon, Y lat, Z height
	double East = 0.0, North = 0.0, Up = 0.0;
	WorldFrame.LlhToEnu(Origin.Y, Origin.X, Origin.Z, East, North, Up);
	const double DistanceM = FMath::Sqrt(East * East + North * North);
	if (Geo->GetOriginPlacement() != EOriginPlacement::CartographicOrigin || DistanceM > SnapThresholdKm * 1000.0)
	{
		UE_LOG(LogGroundTruth, Warning,
			TEXT("Greybox: the level's georeference origin (lon %.5f, lat %.5f) is %.1f km from the mission anchor (lon %.5f, lat %.5f), or is not a cartographic origin. Moving the origin to the anchor for this session (not saved)."),
			Origin.X, Origin.Y, DistanceM / 1000.0, WorldFrame.GetLonDeg(), WorldFrame.GetLatDeg());
		Geo->SetOriginPlacement(EOriginPlacement::CartographicOrigin);
		Geo->SetOriginLongitudeLatitudeHeight(FVector(WorldFrame.GetLonDeg(), WorldFrame.GetLatDeg(), WorldFrame.GetHeightM()));
		Description = FString::Printf(TEXT("georeference origin moved to the mission anchor (was %.1f km away)"), DistanceM / 1000.0);
	}
	else
	{
		Description = FString::Printf(TEXT("georeference origin %.0f m from the mission anchor"), DistanceM);
	}
}

FVector FGTGeoMapper::CoreToWorld(const FGTVec3& CorePositionM) const
{
	ACesiumGeoreference* Geo = Georeference.Get();
	const double HeightM = CorePositionM.Z + HeightOffsetM;
	if (!Geo)
	{
		// No globe: a flat East-South-Up approximation about the anchor, so the HUD and the run still work.
		return FVector(CorePositionM.X * 100.0, -CorePositionM.Y * 100.0, (HeightM - WorldFrame.GetHeightM()) * 100.0);
	}
	double Lat = 0.0, Lon = 0.0;
	WorldFrame.CoreToLatLon(CorePositionM.X, CorePositionM.Y, HeightM, Lat, Lon);
	const FVector Local = Geo->TransformLongitudeLatitudeHeightPositionToUnreal(FVector(Lon, Lat, HeightM));
	return Geo->GetActorTransform().TransformPosition(Local);
}

void FGTGeoMapper::TangentFrameToWorld(const FGTVec3& OffsetM, const FGTVec3& EnuForward, const FGTVec3& EnuUp, FVector& OutLocation, FQuat& OutRotation) const
{
	const FVector EsuOffsetCm(OffsetM.X * 100.0, -OffsetM.Y * 100.0, OffsetM.Z * 100.0);
	const FVector EsuForward(EnuForward.X, -EnuForward.Y, EnuForward.Z);
	const FVector EsuUp(EnuUp.X, -EnuUp.Y, EnuUp.Z);
	ACesiumGeoreference* Geo = Georeference.Get();
	if (!Geo)
	{
		OutLocation = EsuOffsetCm;
		OutRotation = FRotationMatrix::MakeFromXZ(EsuForward, EsuUp).ToQuat();
		return;
	}
	double Lat = 0.0, Lon = 0.0;
	WorldFrame.CoreToLatLon(0.0, 0.0, HeightOffsetM, Lat, Lon);
	const FVector Anchor = Geo->TransformLongitudeLatitudeHeightPositionToUnreal(FVector(Lon, Lat, HeightOffsetM));
	const FMatrix EsuToUnreal = Geo->ComputeEastSouthUpToUnrealTransformation(Anchor);
	const FTransform ActorTransform = Geo->GetActorTransform();
	const FVector4 Off4 = EsuToUnreal.TransformVector(EsuOffsetCm);
	const FVector4 F4 = EsuToUnreal.TransformVector(EsuForward);
	const FVector4 U4 = EsuToUnreal.TransformVector(EsuUp);
	OutLocation = ActorTransform.TransformPosition(Anchor + FVector(Off4.X, Off4.Y, Off4.Z));
	const FVector WorldForward = ActorTransform.TransformVectorNoScale(FVector(F4.X, F4.Y, F4.Z).GetSafeNormal());
	const FVector WorldUp = ActorTransform.TransformVectorNoScale(FVector(U4.X, U4.Y, U4.Z).GetSafeNormal());
	OutRotation = FRotationMatrix::MakeFromXZ(WorldForward, WorldUp).ToQuat();
}

void FGTGeoMapper::CoreFrameToWorld(const FGTVec3& CorePositionM, const FGTVec3& CoreForward, const FGTVec3& CoreUp, FVector& OutLocation, FQuat& OutRotation) const
{
	// East-South-Up vectors from the core's East-North-Up ones.
	const FVector EsuForward(CoreForward.X, -CoreForward.Y, CoreForward.Z);
	const FVector EsuUp(CoreUp.X, -CoreUp.Y, CoreUp.Z);
	ACesiumGeoreference* Geo = Georeference.Get();
	FVector WorldForward = EsuForward;
	FVector WorldUp = EsuUp;
	if (!Geo)
	{
		OutLocation = CoreToWorld(CorePositionM);
	}
	else
	{
		const double HeightM = CorePositionM.Z + HeightOffsetM;
		double Lat = 0.0, Lon = 0.0;
		WorldFrame.CoreToLatLon(CorePositionM.X, CorePositionM.Y, HeightM, Lat, Lon);
		const FVector Local = Geo->TransformLongitudeLatitudeHeightPositionToUnreal(FVector(Lon, Lat, HeightM));
		const FTransform ActorTransform = Geo->GetActorTransform();
		OutLocation = ActorTransform.TransformPosition(Local);
		const FMatrix EsuToUnreal = Geo->ComputeEastSouthUpToUnrealTransformation(Local);
		const FVector4 F4 = EsuToUnreal.TransformVector(EsuForward);
		const FVector4 U4 = EsuToUnreal.TransformVector(EsuUp);
		WorldForward = ActorTransform.TransformVectorNoScale(FVector(F4.X, F4.Y, F4.Z).GetSafeNormal());
		WorldUp = ActorTransform.TransformVectorNoScale(FVector(U4.X, U4.Y, U4.Z).GetSafeNormal());
	}
	OutRotation = FRotationMatrix::MakeFromXZ(WorldForward, WorldUp).ToQuat();
}
