#include "Look/GTSeaPlane.h"

#include "Arcade/GTArcadeLocations.h"
#include "Camera/PlayerCameraManager.h"
#include "Cesium3DTileset.h"
#include "CesiumGeoreference.h"
#include "DynamicMeshBuilder.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialRenderProxy.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "PrimitiveSceneProxy.h"
#include "PrimitiveViewRelevance.h"
#include "SceneManagement.h"
#include "SceneView.h"

DEFINE_LOG_CATEGORY_STATIC(LogGTSea, Log, All);

namespace
{
	TAutoConsoleVariable<int32> GTCVarSea(TEXT("gt.Water.Sea"), 1, TEXT("Ground Truth ARCADE: 1 = a water surface over the sea at Free Fly coasts (Look/GTSeaPlane.cpp); 0 = the Google tiles' own sea. -GTNoSea = 0."), ECVF_Default);
	TAutoConsoleVariable<int32> GTCVarSeaDebug(TEXT("gt.Water.SeaDebug"), 0, TEXT("Ground Truth ARCADE: 1 = paint the sea plane magenta (to see where it is)."), ECVF_Default);
	TAutoConsoleVariable<float> GTCVarSeaBiasM(TEXT("gt.Water.SeaBiasM"), 3.5f, TEXT("Ground Truth ARCADE: metres the sea plane sits above the table's sea height (so it covers the Google tiles' own sea)."), ECVF_Default);
	const TCHAR* GTSeaMaterialPath = TEXT("/Game/GroundTruth/Materials/Water/M_GT_Sea.M_GT_Sea");

	/** Sea height (ellipsoidal metres, from the 2026-12-07 height-probe measurements noted in Arcade/GTArcadeLocations.h) at the Free Fly places that have open sea. */
	struct FSeaPlace { const char* Id; double SeaM; double BiasM; double FarKm; };   // BiasM < 0: the gt.Water.SeaBiasM default; FarKm: the plane's reach (50 = full; lakes and rivers get a short one so the plane cannot flood lower land far away)
	const FSeaPlace GTSeaPlaces[] = {
		{ "new_york", -34.5, -1.0, 50.0 },      // the Upper Bay
		{ "rio", -5.6, -1.0, 50.0 },            // the mouth of Guanabara Bay
		{ "hong_kong", -2.1, -1.0, 50.0 },      // Victoria Harbour
		{ "dubai", -34.5, -1.0, 50.0 },         // the Gulf: not probed (the table's floor is -33); the first stills say whether it covers the shore
		{ "milford_sound", 14.0, -1.0, 50.0 },  // the outer reach
		{ "aurlandsfjord", 45.5, -1.0, 50.0 },  // mid-fjord
		// 2026-12-14, ALL water: ESTIMATED from the geoid at each place (mean sea level + the EGM geoid undulation), NOT probed with the height probe; the stills say whether the Google tiles' own water shows through (too low) or the plane floods the shore (too high).
		{ "philadelphia", -33.5, 1.5, 8.0 },    // the Delaware at Penn's Landing (tidal, geoid about -33 m); short reach and a small bias so the plane stays on the river
		{ "iceland", 66.0, -1.0, 50.0 },        // the south coast sea beyond Skogar (geoid about +66 m)
		{ "table_mountain", 30.0, -1.0, 50.0 }, // Table Bay and the Atlantic (geoid about +30 m)
		{ "fuji", 871.0, 0.8, 6.0 },            // Lake Kawaguchi (the table's lake height); short reach so the plane cannot flood the lower valleys
	};

	constexpr double kEarthRadiusCm = 637813700.0;

	float FarEdgeCm() { static const float V = []() { double Km = 50.0; FParse::Value(FCommandLine::Get(), TEXT("GTSeaFarKm="), Km); return float(FMath::Clamp(Km, 2.0, 100.0) * 100000.0); }(); return V; }

	class FGTSeaSceneProxy final : public FPrimitiveSceneProxy
	{
	public:
		SIZE_T GetTypeHash() const override { static size_t UniquePointer; return reinterpret_cast<size_t>(&UniquePointer); }

		FGTSeaSceneProxy(const UGTSeaPlaneComponent* Component, const TArray<FDynamicMeshVertex>& InVertices, const TArray<uint32>& InIndices)
			: FPrimitiveSceneProxy(Component)
			, MaterialRelevance(Component->GetMaterial(0)->GetRelevance_Concurrent(GetScene().GetShaderPlatform()))
			, Material(Component->GetMaterial(0))
			, Vertices(InVertices)
			, Indices(InIndices)
		{
			bCastDynamicShadow = false;
			bAffectDynamicIndirectLighting = false;
			bAffectDistanceFieldLighting = false;
		}

		virtual void GetDynamicMeshElements(const TArray<const FSceneView*>& Views, const FSceneViewFamily& ViewFamily, uint32 VisibilityMap, FMeshElementCollector& Collector) const override
		{
			const FMaterialRenderProxy* RenderProxy = Material ? Material->GetRenderProxy() : nullptr;
			if (!RenderProxy) { return; }
			for (int32 ViewIndex = 0; ViewIndex < Views.Num(); ++ViewIndex)
			{
				if (!(VisibilityMap & (1 << ViewIndex))) { continue; }
				FDynamicMeshBuilder Builder(Views[ViewIndex]->GetFeatureLevel());
				Builder.ReserveVertices(Vertices.Num());
				Builder.ReserveTriangles(Indices.Num() / 3);
				for (const FDynamicMeshVertex& V : Vertices) { Builder.AddVertex(V); }
				for (int32 I = 0; I + 2 < Indices.Num(); I += 3) { Builder.AddTriangle(int32(Indices[I]), int32(Indices[I + 1]), int32(Indices[I + 2])); }
				Builder.GetMesh(GetLocalToWorld(), RenderProxy, SDPG_World, /*bDisableBackfaceCulling*/ true, /*bReceivesDecals*/ false, ViewIndex, Collector);
			}
		}

		virtual FPrimitiveViewRelevance GetViewRelevance(const FSceneView* View) const override
		{
			FPrimitiveViewRelevance Result;
			Result.bDrawRelevance = IsShown(View);
			Result.bShadowRelevance = false;
			Result.bDynamicRelevance = true;
			Result.bRenderInMainPass = ShouldRenderInMainPass();
			Result.bVelocityRelevance = false;
			MaterialRelevance.SetPrimitiveViewRelevance(Result);
			return Result;
		}

		virtual uint32 GetMemoryFootprint() const override { return sizeof(*this) + GetAllocatedSize(); }
		uint32 GetAllocatedSize() const { return FPrimitiveSceneProxy::GetAllocatedSize() + Vertices.GetAllocatedSize() + Indices.GetAllocatedSize(); }

	private:
		FMaterialRelevance MaterialRelevance;
		UMaterialInterface* Material = nullptr;
		TArray<FDynamicMeshVertex> Vertices;
		TArray<uint32> Indices;
	};

	/** Polar grid: a centre vertex, then NumRings rings of NumSegs vertices at geometrically growing radius. Front faces are clockwise seen from above (the engine's winding). */
	void BuildGrid(TArray<FDynamicMeshVertex>& OutV, TArray<uint32>& OutI)
	{
		constexpr int32 NumSegs = 96;
		constexpr int32 NumRings = 56;
		const float R0 = 12000.0f;   // 120 m: the first ring
		const float Growth = FMath::Pow(FarEdgeCm() / R0, 1.0f / float(NumRings - 1));
		OutV.Reset(); OutI.Reset();
		OutV.Reserve(1 + NumSegs * NumRings);
		OutV.Add(FDynamicMeshVertex(FVector3f(0.f, 0.f, 0.f), FVector2f(0.f, 0.f), FColor::White));
		float R = R0;
		for (int32 Ring = 0; Ring < NumRings; ++Ring, R *= Growth)
		{
			for (int32 Seg = 0; Seg < NumSegs; ++Seg)
			{
				const float A = UE_TWO_PI * float(Seg) / float(NumSegs);
				OutV.Add(FDynamicMeshVertex(FVector3f(R * FMath::Cos(A), R * FMath::Sin(A), 0.f), FVector2f(0.f, 0.f), FColor::White));
			}
		}
		auto Idx = [NumSegs](int32 Ring, int32 Seg) { return uint32(1 + Ring * NumSegs + (Seg % NumSegs)); };
		for (int32 Seg = 0; Seg < NumSegs; ++Seg)
		{
			OutI.Add(0); OutI.Add(Idx(0, Seg)); OutI.Add(Idx(0, Seg + 1));
		}
		for (int32 Ring = 0; Ring + 1 < NumRings; ++Ring)
		{
			for (int32 Seg = 0; Seg < NumSegs; ++Seg)
			{
				const uint32 A = Idx(Ring, Seg), B = Idx(Ring + 1, Seg), C = Idx(Ring + 1, Seg + 1), D = Idx(Ring, Seg + 1);
				OutI.Add(A); OutI.Add(B); OutI.Add(C);
				OutI.Add(A); OutI.Add(C); OutI.Add(D);
			}
		}
	}
}

UGTSeaPlaneComponent::UGTSeaPlaneComponent()
{
	PrimaryComponentTick.bCanEverTick = false;
	SetCollisionEnabled(ECollisionEnabled::NoCollision);
	SetGenerateOverlapEvents(false);
	SetCanEverAffectNavigation(false);
	SetCastShadow(false);
	bUseAsOccluder = false;
	bSelectable = false;
	Mobility = EComponentMobility::Movable;
}

void UGTSeaPlaneComponent::SetSeaMaterial(UMaterialInterface* InMaterial)
{
	SeaMaterial = InMaterial;
	MarkRenderStateDirty();
}

FPrimitiveSceneProxy* UGTSeaPlaneComponent::CreateSceneProxy()
{
	if (!SeaMaterial) { return nullptr; }
	TArray<FDynamicMeshVertex> V; TArray<uint32> I;
	BuildGrid(V, I);
	return new FGTSeaSceneProxy(this, V, I);
}

FBoxSphereBounds UGTSeaPlaneComponent::CalcBounds(const FTransform& LocalToWorld) const
{
	// The material bends the grid down with the Earth's curve (up to ~200 m at the far edge): the bounds hold it all.
	const float Far = FarEdgeCm();
	const FBox Box(FVector(-Far, -Far, -40000.0), FVector(Far, Far, 2000.0));
	return FBoxSphereBounds(Box).TransformBy(LocalToWorld);
}

AGTSeaPlaneActor::AGTSeaPlaneActor()
{
	PrimaryActorTick.bCanEverTick = false;
	Plane = CreateDefaultSubobject<UGTSeaPlaneComponent>(TEXT("Plane"));
	SetRootComponent(Plane);
}

bool AGTSeaPlaneActor::SetupMaterial()
{
	UMaterialInterface* Base = LoadObject<UMaterialInterface>(nullptr, GTSeaMaterialPath);
	if (!Base) { UE_LOG(LogGTSea, Warning, TEXT("GTSEA: material %s not found; no sea plane."), GTSeaMaterialPath); return false; }
	Mid = UMaterialInstanceDynamic::Create(Base, this);
	Plane->SetSeaMaterial(Mid);
	return true;
}

void AGTSeaPlaneActor::Follow(const FVector& CameraWorldCm, const FVector& SeaTangentWorldCm)
{
	SetActorLocation(FVector(CameraWorldCm.X, CameraWorldCm.Y, SeaTangentWorldCm.Z), false, nullptr, ETeleportType::TeleportPhysics);
	if (Mid)
	{
		Mid->SetVectorParameterValue(TEXT("SeaO"), FLinearColor(float(SeaTangentWorldCm.X), float(SeaTangentWorldCm.Y), float(SeaTangentWorldCm.Z), 0.f));
		Mid->SetScalarParameterValue(TEXT("DebugTint"), (GTCVarSeaDebug.GetValueOnGameThread() != 0 || FParse::Param(FCommandLine::Get(), TEXT("GTSeaDebug"))) ? 1.0f : 0.0f);
	}
}

bool UGTSeaPlaneSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	const UWorld* W = Cast<UWorld>(Outer);
	return W && W->IsGameWorld() && FApp::CanEverRender() && !FParse::Param(FCommandLine::Get(), TEXT("GTNoSea"));
}

void UGTSeaPlaneSubsystem::Deinitialize()
{
	Retire();
	Super::Deinitialize();
}

void UGTSeaPlaneSubsystem::Retire()
{
	if (AGTSeaPlaneActor* A = Actor.Get()) { A->Destroy(); }
	Actor = nullptr;
}

void UGTSeaPlaneSubsystem::Tick(float DeltaTime)
{
	UWorld* W = GetWorld();
	if (!W) { return; }
	SinceCheck += DeltaTime;
	if (SinceCheck >= 0.5f)
	{
		SinceCheck = 0.0f;
		bool bFreeFly = false;
		if (GTCVarSea.GetValueOnGameThread() != 0)
		{
			for (TActorIterator<ACesium3DTileset> It(W); It; ++It)
			{
				if (It->Tags.Contains(FName(TEXT("gt:freefly"))) && !It->IsActorBeingDestroyed()) { bFreeFly = true; break; }
			}
		}
		ACesiumGeoreference* Geo = bFreeFly ? ACesiumGeoreference::GetDefaultGeoreference(W) : nullptr;
		bool bPlace = false;
		if (Geo)
		{
			const FVector Llh = Geo->GetOriginLongitudeLatitudeHeight();
			const int32 Near = GTArcade::NearestLocation(Llh.Y, Llh.X);
			const GTArcade::FLocation& Loc = GTArcade::Location(Near);
			if (GTArcade::GlobeAngleDeg(Llh.Y, Llh.X, Loc.LatDeg, Loc.LonDeg) < 1.0)
			{
				for (const FSeaPlace& S : GTSeaPlaces)
				{
					if (FCStringAnsi::Strcmp(S.Id, Loc.Id) == 0) { double BiasM = GTCVarSeaBiasM.GetValueOnGameThread(); FParse::Value(FCommandLine::Get(), TEXT("GTSeaBiasM="), BiasM); SeaM = S.SeaM + (S.BiasM >= 0.0 ? S.BiasM : BiasM); SeaFarKm = S.FarKm; bPlace = true; break; }
				}
			}
		}
		if (bPlace != bWanted)
		{
			bWanted = bPlace;
			if (!bWanted) { Retire(); UE_LOG(LogGTSea, Display, TEXT("GTSEA: sea plane removed.")); }
		}
		if (bWanted && !Actor.IsValid())
		{
			FActorSpawnParameters P;
			P.ObjectFlags |= RF_Transient;
			AGTSeaPlaneActor* A = W->SpawnActor<AGTSeaPlaneActor>(AGTSeaPlaneActor::StaticClass(), FTransform::Identity, P);
			if (A && A->SetupMaterial()) { Actor = A; A->SetActorScale3D(FVector(float(SeaFarKm / 50.0), float(SeaFarKm / 50.0), 1.0f)); UE_LOG(LogGTSea, Display, TEXT("GTSEA: sea plane on, sea height %.1f m (ellipsoid, incl. bias)."), SeaM); }
			else { if (A) { A->Destroy(); } bWanted = false; SinceCheck = -5.0f; }
		}
	}
	AGTSeaPlaneActor* A = Actor.Get();
	if (!A) { return; }
	ACesiumGeoreference* Geo = ACesiumGeoreference::GetDefaultGeoreference(W);
	APlayerController* PC = W->GetFirstPlayerController();
	if (!Geo || !PC || !PC->PlayerCameraManager) { return; }
	const FVector Cam = PC->PlayerCameraManager->GetCameraLocation();
	// The sea's tangent point: the georeference origin at the sea height, in Unreal world centimetres. The material bends the plane down with the distance from it.
	const FVector Origin = Geo->GetOriginLongitudeLatitudeHeight();
	const FVector Local = Geo->TransformLongitudeLatitudeHeightPositionToUnreal(FVector(Origin.X, Origin.Y, SeaM));
	const FVector World = Geo->GetActorTransform().TransformPosition(Local);
	A->Follow(Cam, World);
	if (FParse::Param(FCommandLine::Get(), TEXT("GTSeaDebug")))
	{
		SinceLog += DeltaTime;
		if (SinceLog > 2.0f)
		{
			SinceLog = 0.0f;
			UE_LOG(LogGTSea, Display, TEXT("GTSEA debug: cam %s sea %s actor %s proxy %d registered %d visible %d geoXform %s"), *Cam.ToString(), *World.ToString(), *A->GetActorLocation().ToString(), A->Plane && A->Plane->SceneProxy ? 1 : 0, A->Plane && A->Plane->IsRegistered() ? 1 : 0, A->Plane && A->Plane->IsVisible() ? 1 : 0, *Geo->GetActorLocation().ToString());
		}
	}
}
