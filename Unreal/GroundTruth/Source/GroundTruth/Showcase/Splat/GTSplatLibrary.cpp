// Ground Truth - WS14 (gt-splat). See GTSplatLibrary.h.

#include "Showcase/Splat/GTSplatLibrary.h"

#include "Cesium3DTileset.h"
#include "CesiumEllipsoid.h"
#include "CesiumGeoreference.h"
#include "Components/SceneComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Math/RotationMatrix.h"
#include "Math/ScaleMatrix.h"
#include "Misc/FileHelper.h"
#include "NiagaraComponent.h"
#include "UObject/UObjectGlobals.h"

// cesium-native (public include path of CesiumRuntime; Cesium3DTileset.h already pulls in Tileset.h).
#include <Cesium3DTilesSelection/BoundingVolume.h>
#include <Cesium3DTilesSelection/Tile.h>
#include <Cesium3DTilesSelection/TileContent.h>
#include <Cesium3DTilesSelection/Tileset.h>
#include <Cesium3DTilesSelection/TilesetViewGroup.h>
#include <Cesium3DTilesSelection/ViewUpdateResult.h>
#include <CesiumGeometry/OrientedBoundingBox.h>
#include <CesiumGltf/ExtensionKhrGaussianSplatting.h>
#include <CesiumGltf/AccessorView.h>
#include <CesiumGltf/Model.h>
#include <CesiumGltfContent/GltfUtilities.h>
#include <CesiumGeometry/Transforms.h>
#include <CesiumUtility/JsonValue.h>
#include <glm/gtc/type_precision.hpp>

#include <algorithm>
#include <vector>

#include <cmath>

DEFINE_LOG_CATEGORY(LogGTSplat);

namespace
{
	// Class path of the plugin's private, unexported singleton actor that owns the splat Niagara component
	// (CesiumGaussianSplatSubsystem.h). Looked up by reflection only; never linked.
	// A tileset whose root bounding volume centre lies closer than this to the Earth's centre is not georeferenced.
	constexpr double MinGeoreferencedRadiusM = 1.0e6;

	constexpr const TCHAR* SplatActorClassPath = TEXT("/Script/CesiumRuntime.CesiumGaussianSplatActor");

	int32 TileDepth(const Cesium3DTilesSelection::Tile* Tile)
	{
		int32 Depth = 0;
		for (const Cesium3DTilesSelection::Tile* Parent = Tile ? Tile->getParent() : nullptr; Parent; Parent = Parent->getParent())
		{
			++Depth;
		}
		return Depth;
	}

	// Splat count of one tile's render content: sum of POSITION accessor counts over KHR_gaussian_splatting primitives.
	int64 CountTileSplats(const Cesium3DTilesSelection::Tile& Tile)
	{
		const Cesium3DTilesSelection::TileRenderContent* Render = Tile.getContent().getRenderContent();
		if (!Render)
		{
			return 0;
		}
		const CesiumGltf::Model& Model = Render->getModel();
		int64 Count = 0;
		for (const CesiumGltf::Mesh& Mesh : Model.meshes)
		{
			for (const CesiumGltf::MeshPrimitive& Primitive : Mesh.primitives)
			{
				if (!Primitive.hasExtension<CesiumGltf::ExtensionKhrGaussianSplatting>())
				{
					continue;
				}
				const auto It = Primitive.attributes.find("POSITION");
				if (It == Primitive.attributes.end())
				{
					continue;
				}
				const int32_t AccessorIndex = It->second;
				if (AccessorIndex >= 0 && static_cast<size_t>(AccessorIndex) < Model.accessors.size())
				{
					Count += Model.accessors[static_cast<size_t>(AccessorIndex)].count;
				}
			}
		}
		return Count;
	}

	UNiagaraComponent* FindSplatNiagaraComponent(UWorld* World)
	{
		if (!World)
		{
			return nullptr;
		}
		UClass* SplatActorClass = FindObject<UClass>(nullptr, SplatActorClassPath);
		if (!SplatActorClass)
		{
			return nullptr;
		}
		for (TActorIterator<AActor> It(World, SplatActorClass); It; ++It)
		{
			if (UNiagaraComponent* Niagara = It->FindComponentByClass<UNiagaraComponent>())
			{
				return Niagara;
			}
		}
		return nullptr;
	}

	FVector ToFVector(const glm::dvec3& V) { return FVector(V.x, V.y, V.z); }

}

FGTSplatFrameStats UGTSplatLibrary::SampleSplatStats(ACesium3DTileset* Tileset)
{
	FGTSplatFrameStats Stats;
	if (!IsValid(Tileset))
	{
		return Stats;
	}
	Stats.LoadProgress = Tileset->GetLoadProgress();

	Cesium3DTilesSelection::Tileset* Native = Tileset->GetTileset();
	if (!Native)
	{
		return Stats;
	}
	Stats.bValid = true;
	Stats.TilesLoaded = Native->getNumberOfTilesLoaded();

	const Cesium3DTilesSelection::ViewUpdateResult& Result = Native->getDefaultViewGroup().getViewUpdateResult();
	Stats.TilesRendered = static_cast<int32>(Result.tilesToRenderThisFrame.size());
	Stats.MaxDepthVisited = static_cast<int32>(Result.maxDepthVisited);
	Stats.WorkerLoadQueue = Result.workerThreadTileLoadQueueLength;
	Stats.MainLoadQueue = Result.mainThreadTileLoadQueueLength;

	for (const Cesium3DTilesSelection::Tile::ConstPointer& TilePtr : Result.tilesToRenderThisFrame)
	{
		const Cesium3DTilesSelection::Tile* Tile = TilePtr.get();
		if (!Tile)
		{
			continue;
		}
		const int64 TileSplats = CountTileSplats(*Tile);
		if (TileSplats > 0)
		{
			++Stats.SplatTilesRendered;
			Stats.SplatsRendered += TileSplats;
		}
		Stats.DeepestRenderedDepth = FMath::Max(Stats.DeepestRenderedDepth, TileDepth(Tile));
		const double GeometricError = Tile->getGeometricError();
		if (Stats.MinRenderedGeometricErrorM < 0.0 || GeometricError < Stats.MinRenderedGeometricErrorM)
		{
			Stats.MinRenderedGeometricErrorM = GeometricError;
		}
	}
	return Stats;
}

int64 UGTSplatLibrary::GetResidentSplatCount(const UObject* WorldContextObject)
{
	UWorld* World = GEngine ? GEngine->GetWorldFromContextObject(WorldContextObject, EGetWorldErrorMode::ReturnNull) : nullptr;
	UNiagaraComponent* Niagara = FindSplatNiagaraComponent(World);
	if (!Niagara)
	{
		return -1;
	}
	bool bValid = false;
	int32 Value = Niagara->GetVariableInt(FName(TEXT("SplatCount")), bValid);
	if (!bValid)
	{
		Value = Niagara->GetVariableInt(FName(TEXT("User.SplatCount")), bValid);
	}
	return bValid ? static_cast<int64>(Value) : -1;
}

bool UGTSplatLibrary::GetResidentSplatBounds(const UObject* WorldContextObject, FBox& OutWorldBounds)
{
	UWorld* World = GEngine ? GEngine->GetWorldFromContextObject(WorldContextObject, EGetWorldErrorMode::ReturnNull) : nullptr;
	UNiagaraComponent* Niagara = FindSplatNiagaraComponent(World);
	if (!Niagara)
	{
		return false;
	}
	const FBox Local = Niagara->GetSystemFixedBounds();
	if (!Local.IsValid)
	{
		return false;
	}
	// The plugin sets the bounds in the Niagara component's local space; its actor sits at the world origin.
	OutWorldBounds = Local.TransformBy(Niagara->GetComponentTransform());
	return true;
}

void UGTSplatLibrary::EnuAxes(
	ACesiumGeoreference* Georeference, const FVector& Ecef, bool bGeoreferenced, const FVector& LocalUpAxis,
	FVector& E, FVector& N, FVector& U)
{
	if (bGeoreferenced && Georeference && Georeference->GetEllipsoid())
	{
		U = Georeference->GetEllipsoid()->GeodeticSurfaceNormal(Ecef).GetSafeNormal();
		E = FVector::CrossProduct(FVector(0, 0, 1), U);
		if (E.SizeSquared() < 1e-20)
		{
			E = FVector(1, 0, 0); // at a pole; heading is undefined there anyway
		}
		E.Normalize();
		N = FVector::CrossProduct(U, E).GetSafeNormal();
		return;
	}
	// Not georeferenced: the tileset's own axes. Up is data (LocalUpAxis); east is the first tileset axis that is not
	// parallel to up; north completes a right-handed frame (E x N = U).
	U = LocalUpAxis.GetSafeNormal();
	if (U.IsNearlyZero())
	{
		U = FVector(0, 0, 1);
	}
	E = FMath::Abs(U.X) > 0.9 ? FVector(0, 1, 0) : FVector(1, 0, 0);
	E = (E - U * FVector::DotProduct(E, U)).GetSafeNormal();
	N = FVector::CrossProduct(U, E).GetSafeNormal();
}

bool UGTSplatLibrary::ComputeSourceAnchor(
	ACesium3DTileset* Tileset,
	const FGTSplatSourceAnchor& Anchor,
	FVector& OutAnchorEcef,
	FVector& OutCenterEcef,
	FVector& OutHalfExtentsM,
	bool& bOutGeoreferenced)
{
	if (!IsValid(Tileset))
	{
		return false;
	}
	Cesium3DTilesSelection::Tileset* Native = Tileset->GetTileset();
	if (!Native)
	{
		return false;
	}
	const Cesium3DTilesSelection::Tile* Root = Native->getRootTile();
	if (!Root)
	{
		return false;
	}
	ACesiumGeoreference* Georeference = Tileset->ResolveGeoreference();

	const CesiumGeometry::OrientedBoundingBox Obb =
		Cesium3DTilesSelection::getOrientedBoundingBoxFromBoundingVolume(Root->getBoundingVolume());
	const FVector Center = ToFVector(Obb.getCenter());
	const glm::dmat3& HalfAxes = Obb.getHalfAxes();
	const FVector H0 = ToFVector(HalfAxes[0]);
	const FVector H1 = ToFVector(HalfAxes[1]);
	const FVector H2 = ToFVector(HalfAxes[2]);

	// ion reports both current stand-ins as "georeferenced": false; their content sits near the Earth's centre.
	bOutGeoreferenced = Center.Size() >= MinGeoreferencedRadiusM;
	FVector E, N, U;
	EnuAxes(Georeference, Center, bOutGeoreferenced, Anchor.LocalUpAxis, E, N, U);

	auto ExtentAlong = [&](const FVector& Dir)
	{
		return FMath::Abs(FVector::DotProduct(H0, Dir)) + FMath::Abs(FVector::DotProduct(H1, Dir)) + FMath::Abs(FVector::DotProduct(H2, Dir));
	};
	// Source units (metres for georeferenced tilesets; arbitrary for the non-georeferenced stand-ins).
	OutHalfExtentsM = FVector(ExtentAlong(E), ExtentAlong(N), ExtentAlong(U));
	OutCenterEcef = Center;

	switch (Anchor.Mode)
	{
	case EGTSplatSourceAnchorMode::BoundingBoxCenter:
		OutAnchorEcef = Center;
		break;
	case EGTSplatSourceAnchorMode::ExplicitLongitudeLatitudeHeight:
		if (!bOutGeoreferenced || !Georeference || !Georeference->GetEllipsoid())
		{
			UE_LOG(LogGTSplat, Warning, TEXT("GTSPLAT explicit source anchor needs a georeferenced tileset; using box bottom."));
			OutAnchorEcef = Center - U * OutHalfExtentsM.Z;
		}
		else
		{
			OutAnchorEcef = Georeference->GetEllipsoid()->LongitudeLatitudeHeightToEllipsoidCenteredEllipsoidFixed(Anchor.LongitudeLatitudeHeight);
		}
		break;
	case EGTSplatSourceAnchorMode::TilesetPoint:
		OutAnchorEcef = Anchor.TilesetPoint;
		break;
	case EGTSplatSourceAnchorMode::BoundingBoxBottom:
	default:
		OutAnchorEcef = Center - U * OutHalfExtentsM.Z;
		break;
	}
	OutAnchorEcef += U * Anchor.VerticalOffsetM;
	return true;
}

FVector UGTSplatLibrary::EnuMetersToLocalEsuCm(const FVector& EnuMeters)
{
	return FVector(EnuMeters.X * 100.0, -EnuMeters.Y * 100.0, EnuMeters.Z * 100.0);
}

FMatrix UGTSplatLibrary::CompassYawMatrix(double YawDeg)
{
	// In an East-South-Up frame a positive Unreal yaw turns +X (east) toward +Y (south): clockwise seen from above,
	// which is the compass sense (east -> south -> west -> north).
	return FRotationMatrix(FRotator(0.0, YawDeg, 0.0));
}

FGTSplatLocalFrame UGTSplatLibrary::MakeLocalFrame(
	ACesiumGeoreference* Georeference, const FVector& AnchorEcef, bool bGeoreferenced, const FVector& LocalUpAxis)
{
	FGTSplatLocalFrame Frame;
	Frame.AnchorEcef = AnchorEcef;
	Frame.bGeoreferenced = bGeoreferenced;
	if (!Georeference)
	{
		return Frame;
	}
	FVector E, N, U;
	EnuAxes(Georeference, AnchorEcef, bGeoreferenced, LocalUpAxis, E, N, U);

	// Local ESU centimetres -> tileset/ECEF metres (row-vector convention: p_ecef = p_local * LocalToEcef).
	const FVector S = -N;
	const FMatrix LocalToEcef(
		FPlane(E.X * 0.01, E.Y * 0.01, E.Z * 0.01, 0.0),
		FPlane(S.X * 0.01, S.Y * 0.01, S.Z * 0.01, 0.0),
		FPlane(U.X * 0.01, U.Y * 0.01, U.Z * 0.01, 0.0),
		FPlane(AnchorEcef.X, AnchorEcef.Y, AnchorEcef.Z, 1.0));
	Frame.LocalEsuToUnreal = LocalToEcef * Georeference->ComputeEarthCenteredEarthFixedToUnrealTransformation();
	return Frame;
}

FTransform UGTSplatLibrary::ComputeReanchorTransform(
	ACesiumGeoreference* Georeference,
	FVector SourceAnchorEcef,
	bool bSourceGeoreferenced,
	FVector SourceLocalUpAxis,
	double SourceHeadingDeg,
	double UniformScale,
	FVector TargetLongitudeLatitudeHeight,
	double TargetHeadingDeg)
{
	if (!Georeference || !Georeference->GetEllipsoid())
	{
		return FTransform::Identity;
	}
	const double Scale = UniformScale > 0.0 ? UniformScale : 1.0;
	const FVector TargetEcef =
		Georeference->GetEllipsoid()->LongitudeLatitudeHeightToEllipsoidCenteredEllipsoidFixed(TargetLongitudeLatitudeHeight);
	const FGTSplatLocalFrame Source = MakeLocalFrame(Georeference, SourceAnchorEcef, bSourceGeoreferenced, SourceLocalUpAxis);
	const FGTSplatLocalFrame Target = MakeLocalFrame(Georeference, TargetEcef, true, FVector(0, 0, 1));

	// Unreal (where Cesium places the source) -> source local ESU -> scale about the anchor -> turn about up
	// -> target local ESU -> Unreal.
	const FMatrix M = Source.LocalEsuToUnreal.Inverse() * FScaleMatrix(FVector(Scale)) *
		CompassYawMatrix(TargetHeadingDeg - SourceHeadingDeg) * Target.LocalEsuToUnreal;
	FTransform Result;
	Result.SetFromMatrix(M);
	return Result;
}

bool UGTSplatLibrary::ApplyRelayAnchor(
	ACesium3DTileset* Tileset,
	const FGTSplatSourceAnchor& SourceAnchor,
	const FGTSplatSite& Site,
	FTransform& OutAppliedTransform)
{
	if (!IsValid(Tileset))
	{
		return false;
	}
	ACesiumGeoreference* Georeference = Tileset->ResolveGeoreference();
	FVector AnchorEcef, CenterEcef, HalfExtents;
	bool bGeoreferenced = true;
	if (!Georeference || !ComputeSourceAnchor(Tileset, SourceAnchor, AnchorEcef, CenterEcef, HalfExtents, bGeoreferenced))
	{
		return false;
	}
	USceneComponent* Root = Tileset->GetRootComponent();
	if (!Root || Root->Mobility != EComponentMobility::Movable)
	{
		UE_LOG(LogGTSplat, Warning, TEXT("GTSPLAT ApplyRelayAnchor: tileset root is not Movable; set it Movable before the tileset loads."));
		return false;
	}
	OutAppliedTransform = ComputeReanchorTransform(
		Georeference,
		AnchorEcef,
		bGeoreferenced,
		SourceAnchor.LocalUpAxis,
		SourceAnchor.HeadingDeg,
		SourceAnchor.UniformScale,
		FVector(Site.LongitudeDeg, Site.LatitudeDeg, Site.HeightM),
		Site.HeadingDeg);
	Tileset->SetActorTransform(OutAppliedTransform, false, nullptr, ETeleportType::TeleportPhysics);
	return true;
}

FVector UGTSplatLibrary::EnuMetersToUnreal(
	ACesiumGeoreference* Georeference,
	FVector AnchorEcef,
	bool bGeoreferenced,
	FVector LocalUpAxis,
	FVector EnuMeters,
	double YawDeg)
{
	const FGTSplatLocalFrame Frame = MakeLocalFrame(Georeference, AnchorEcef, bGeoreferenced, LocalUpAxis);
	const FVector LocalCm = CompassYawMatrix(YawDeg).TransformPosition(EnuMetersToLocalEsuCm(EnuMeters));
	return Frame.LocalEsuToUnreal.TransformPosition(LocalCm);
}

bool UGTSplatLibrary::DumpSplatPoints(ACesium3DTileset* Tileset, const FString& CsvPath, int32 MaxPoints, FString& OutSummary)
{
	if (!IsValid(Tileset) || MaxPoints <= 0)
	{
		return false;
	}
	Cesium3DTilesSelection::Tileset* Native = Tileset->GetTileset();
	if (!Native)
	{
		return false;
	}
	const Cesium3DTilesSelection::ViewUpdateResult& Result = Native->getDefaultViewGroup().getViewUpdateResult();

	int64 Total = 0;
	for (const Cesium3DTilesSelection::Tile::ConstPointer& TilePtr : Result.tilesToRenderThisFrame)
	{
		if (TilePtr.get())
		{
			Total += CountTileSplats(*TilePtr.get());
		}
	}
	if (Total <= 0)
	{
		OutSummary = TEXT("no splats in the rendered tiles");
		return false;
	}
	const int64 Stride = FMath::Max<int64>(1, Total / MaxPoints);

	FString Csv = TEXT("# TEST STAND-IN, NOT FOR BOOTH\n# frame: tileset (ECEF if georeferenced, else the tileset's own frame), source units\nx,y,z,r,g,b,a,scale_max,tile\n");
	std::vector<double> Xs, Ys, Zs;
	Xs.reserve(static_cast<size_t>(Total));
	Ys.reserve(static_cast<size_t>(Total));
	Zs.reserve(static_cast<size_t>(Total));
	int64 Index = 0;
	int64 Written = 0;
	int32 TileNumber = 0;
	int32 InvalidViews = 0;
	int32 UpAxisSeen = -1;

	for (const Cesium3DTilesSelection::Tile::ConstPointer& TilePtr : Result.tilesToRenderThisFrame)
	{
		const Cesium3DTilesSelection::Tile* Tile = TilePtr.get();
		const Cesium3DTilesSelection::TileRenderContent* Render = Tile ? Tile->getContent().getRenderContent() : nullptr;
		if (!Render || CountTileSplats(*Tile) <= 0)
		{
			continue;
		}
		const CesiumGltf::Model& Model = Render->getModel();

		// Same chain as the plugin (CesiumGltfComponent.cpp): tile transform, RTC centre, glTF up axis.
		glm::dmat4 Root = CesiumGltfContent::GltfUtilities::applyRtcCenter(Model, Tile->getTransform());
		int32 UpAxis = 1; // glTF default: Y up
		const auto UpIt = Model.extras.find("gltfUpAxis");
		if (UpIt != Model.extras.end())
		{
			UpAxis = static_cast<int32>(UpIt->second.getSafeNumberOrDefault<double>(1.0));
		}
		UpAxisSeen = UpAxis;
		if (UpAxis == 0)
		{
			Root = Root * CesiumGeometry::Transforms::X_UP_TO_Z_UP;
		}
		else if (UpAxis == 1)
		{
			Root = Root * CesiumGeometry::Transforms::Y_UP_TO_Z_UP;
		}

		const int32 ThisTile = TileNumber++;
		Model.forEachPrimitiveInScene(-1,
			[&](const CesiumGltf::Model& Gltf, const CesiumGltf::Node& /*Node*/, const CesiumGltf::Mesh& /*Mesh*/,
				const CesiumGltf::MeshPrimitive& Primitive, const glm::dmat4& NodeTransform)
			{
				if (!Primitive.hasExtension<CesiumGltf::ExtensionKhrGaussianSplatting>())
				{
					return;
				}
				const auto PosIt = Primitive.attributes.find("POSITION");
				if (PosIt == Primitive.attributes.end())
				{
					return;
				}
				const CesiumGltf::AccessorView<glm::vec3> Positions(Gltf, PosIt->second);
				if (Positions.status() != CesiumGltf::AccessorViewStatus::Valid)
				{
					++InvalidViews;
					return;
				}
				const auto ColIt = Primitive.attributes.find("COLOR_0");
				const CesiumGltf::AccessorView<glm::u8vec4> Colors8 = ColIt != Primitive.attributes.end()
					? CesiumGltf::AccessorView<glm::u8vec4>(Gltf, ColIt->second) : CesiumGltf::AccessorView<glm::u8vec4>();
				const CesiumGltf::AccessorView<glm::vec4> ColorsF = ColIt != Primitive.attributes.end()
					? CesiumGltf::AccessorView<glm::vec4>(Gltf, ColIt->second) : CesiumGltf::AccessorView<glm::vec4>();
				const auto ScaleIt = Primitive.attributes.find("KHR_gaussian_splatting:SCALE");
				const CesiumGltf::AccessorView<glm::vec3> Scales = ScaleIt != Primitive.attributes.end()
					? CesiumGltf::AccessorView<glm::vec3>(Gltf, ScaleIt->second) : CesiumGltf::AccessorView<glm::vec3>();
				const bool bC8 = Colors8.status() == CesiumGltf::AccessorViewStatus::Valid;
				const bool bCF = !bC8 && ColorsF.status() == CesiumGltf::AccessorViewStatus::Valid;
				const bool bScale = Scales.status() == CesiumGltf::AccessorViewStatus::Valid;

				const glm::dmat4 T = Root * NodeTransform;
				for (int64_t i = 0; i < Positions.size(); ++i)
				{
					const glm::vec3 P = Positions[i];
					const glm::dvec4 W = T * glm::dvec4(P.x, P.y, P.z, 1.0);
					Xs.push_back(W.x);
					Ys.push_back(W.y);
					Zs.push_back(W.z);
					if ((Index++ % Stride) != 0)
					{
						continue;
					}
					double R = 0.5, G = 0.5, B = 0.5, A = 1.0;
					if (bC8 && i < Colors8.size())
					{
						const glm::u8vec4 C = Colors8[i];
						R = C.x / 255.0; G = C.y / 255.0; B = C.z / 255.0; A = C.w / 255.0;
					}
					else if (bCF && i < ColorsF.size())
					{
						const glm::vec4 C = ColorsF[i];
						R = C.x; G = C.y; B = C.z; A = C.w;
					}
					double ScaleMax = -1.0;
					if (bScale && i < Scales.size())
					{
						const glm::vec3 S = Scales[i];
						ScaleMax = FMath::Max3(static_cast<double>(S.x), static_cast<double>(S.y), static_cast<double>(S.z));
					}
					Csv += FString::Printf(TEXT("%.5f,%.5f,%.5f,%.4f,%.4f,%.4f,%.4f,%.6g,%d\n"), W.x, W.y, W.z, R, G, B, A, ScaleMax, ThisTile);
					++Written;
				}
			});
	}

	auto Pct = [](std::vector<double>& V, double P)
	{
		if (V.empty())
		{
			return 0.0;
		}
		const size_t K = static_cast<size_t>(FMath::Clamp(P, 0.0, 1.0) * (V.size() - 1));
		std::nth_element(V.begin(), V.begin() + K, V.end());
		return V[K];
	};
	auto AxisLine = [&](const TCHAR* Name, std::vector<double>& V)
	{
		return FString::Printf(TEXT("%s p0.1=%.3f p1=%.3f p5=%.3f p25=%.3f p50=%.3f p75=%.3f p95=%.3f p99=%.3f p99.9=%.3f"), Name,
			Pct(V, 0.001), Pct(V, 0.01), Pct(V, 0.05), Pct(V, 0.25), Pct(V, 0.5), Pct(V, 0.75), Pct(V, 0.95), Pct(V, 0.99), Pct(V, 0.999));
	};
	OutSummary = FString::Printf(TEXT("splats=%lld written=%lld stride=%lld tiles=%d gltfUpAxis=%d invalid_views=%d | %s | %s | %s"),
		static_cast<long long>(Xs.size()), Written, Stride, TileNumber, UpAxisSeen, InvalidViews,
		*AxisLine(TEXT("X"), Xs), *AxisLine(TEXT("Y"), Ys), *AxisLine(TEXT("Z"), Zs));
	return FFileHelper::SaveStringToFile(Csv, *CsvPath);
}
