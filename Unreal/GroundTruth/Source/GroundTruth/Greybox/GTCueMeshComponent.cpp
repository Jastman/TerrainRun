#include "Greybox/GTCueMeshComponent.h"

#include "DynamicMeshBuilder.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialRenderProxy.h"
#include "MaterialDomain.h"
#include "PrimitiveSceneProxy.h"
#include "PrimitiveViewRelevance.h"
#include "SceneInterface.h"
#include "SceneManagement.h"
#include "SceneView.h"

namespace
{
	/** The render-thread copy of the mesh. Updated only through a render command from the component. */
	class FGTCueSceneProxy final : public FPrimitiveSceneProxy
	{
	public:
		SIZE_T GetTypeHash() const override
		{
			static size_t UniquePointer;
			return reinterpret_cast<size_t>(&UniquePointer);
		}

		FGTCueSceneProxy(const UGTCueMeshComponent* Component, const TArray<FGTCueVertex>& InVertices, const TArray<uint32>& InIndices)
			: FPrimitiveSceneProxy(Component)
			, MaterialRelevance(Component->GetMaterial(0) ? Component->GetMaterial(0)->GetRelevance_Concurrent(GetScene().GetShaderPlatform()) : FMaterialRelevance())
			, Material(Component->GetMaterial(0))
			, Vertices(InVertices)
			, Indices(InIndices)
		{
			bWillEverBeLit = false;
		}

		void UpdateMesh_RenderThread(TArray<FGTCueVertex>&& InVertices, TArray<uint32>&& InIndices)
		{
			Vertices = MoveTemp(InVertices);
			Indices = MoveTemp(InIndices);
		}

		virtual void GetDynamicMeshElements(const TArray<const FSceneView*>& Views, const FSceneViewFamily& ViewFamily, uint32 VisibilityMap, FMeshElementCollector& Collector) const override
		{
			if (Vertices.Num() < 3 || Indices.Num() < 3 || !Material) { return; }
			const FMaterialRenderProxy* RenderProxy = Material->GetRenderProxy();
			if (!RenderProxy) { return; }
			for (int32 ViewIndex = 0; ViewIndex < Views.Num(); ++ViewIndex)
			{
				if (!(VisibilityMap & (1 << ViewIndex))) { continue; }
				FDynamicMeshBuilder Builder(Views[ViewIndex]->GetFeatureLevel());
				Builder.ReserveVertices(Vertices.Num());
				Builder.ReserveTriangles(Indices.Num() / 3);
				for (const FGTCueVertex& V : Vertices)
				{
					Builder.AddVertex(FDynamicMeshVertex(V.Position, V.Aux, V.Color));
				}
				for (int32 I = 0; I + 2 < Indices.Num(); I += 3)
				{
					Builder.AddTriangle(static_cast<int32>(Indices[I]), static_cast<int32>(Indices[I + 1]), static_cast<int32>(Indices[I + 2]));
				}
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
		TArray<FGTCueVertex> Vertices;
		TArray<uint32> Indices;
	};
}

namespace
{
	TAutoConsoleVariable<FString> GTCVarCueMaterial(TEXT("gt.Cue.MaterialPath"), TEXT(""), TEXT("Ground Truth debugging: an asset path to draw the flight cues with instead of M_GT_RadarCueBand (empty = the default)."), ECVF_Default);
}

UMaterialInterface* UGTCueMeshComponent::LoadCueMaterial()
{
	FString Path = GTCVarCueMaterial.GetValueOnGameThread();
	if (Path.IsEmpty()) { Path = TEXT("/Game/GroundTruth/Materials/M_GT_RadarCueBand.M_GT_RadarCueBand"); }
	return LoadObject<UMaterialInterface>(nullptr, *Path);
}

UGTCueMeshComponent::UGTCueMeshComponent()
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

void UGTCueMeshComponent::SetCueMaterial(UMaterialInterface* InMaterial)
{
	CueMaterial = InMaterial;
	MarkRenderStateDirty();
}

void UGTCueMeshComponent::SetMesh(TArray<FGTCueVertex>&& InVertices, TArray<uint32>&& InIndices)
{
	Vertices = MoveTemp(InVertices);
	Indices = MoveTemp(InIndices);
	FBox Box(ForceInit);
	for (const FGTCueVertex& V : Vertices) { Box += FVector(V.Position); }
	const bool bBoundsChanged = !Box.Equals(LocalBox, 1.0);
	LocalBox = Box;
	if (SceneProxy)
	{
		FGTCueSceneProxy* Proxy = static_cast<FGTCueSceneProxy*>(SceneProxy);
		TArray<FGTCueVertex> VertexCopy = Vertices;
		TArray<uint32> IndexCopy = Indices;
		ENQUEUE_RENDER_COMMAND(GTCueMeshUpdate)([Proxy, VertexCopy = MoveTemp(VertexCopy), IndexCopy = MoveTemp(IndexCopy)](FRHICommandListImmediate&) mutable
		{
			Proxy->UpdateMesh_RenderThread(MoveTemp(VertexCopy), MoveTemp(IndexCopy));
		});
	}
	else if (Vertices.Num() >= 3)
	{
		MarkRenderStateDirty();
	}
	if (bBoundsChanged) { UpdateBounds(); MarkRenderTransformDirty(); }
}

FPrimitiveSceneProxy* UGTCueMeshComponent::CreateSceneProxy()
{
	if (Vertices.Num() < 3 || !CueMaterial) { return nullptr; }
	return new FGTCueSceneProxy(this, Vertices, Indices);
}

FBoxSphereBounds UGTCueMeshComponent::CalcBounds(const FTransform& LocalToWorld) const
{
	if (!LocalBox.IsValid) { return FBoxSphereBounds(LocalToWorld.GetLocation(), FVector(100.0), 100.0); }
	return FBoxSphereBounds(LocalBox).TransformBy(LocalToWorld);
}
