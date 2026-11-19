#pragma once

#include "CoreMinimal.h"
#include "Components/PrimitiveComponent.h"

#include "GTCueMeshComponent.generated.h"

/** One vertex of a cue mesh: a position relative to the component (centimetres) and a colour whose RGB is the glow colour and whose A is the opacity. */
struct FGTCueVertex
{
	FVector3f Position = FVector3f::ZeroVector;
	FColor Color = FColor::White;
	/** Texture coordinate 0, read by the material: for the radar-floor patch X is the floor height minus the aircraft's altitude in metres (the contour line is where it is 0)
	 *  and Y is 1; every other cue leaves it (0, 0). */
	FVector2f Aux = FVector2f::ZeroVector;
};

/**
 * A small dynamic triangle mesh with per-vertex colour and opacity, for the in-world flight cues (the radar cover line, the sight line, the radar site marker, the gate rings and
 * their pass bursts). Rebuilt by its owner every frame it changes; no collision, no shadow, never part of navigation. It draws through the engine's dynamic mesh
 * builder with a translucent unlit material that reads the vertex colour (/Game/GroundTruth/Materials/M_GT_RadarCueBand, made by Scripts/hud_make_cue_material.py). 2026-11-10.
 *
 * Positions are LOCAL to the component, so the owner puts the component at an origin close to the mesh (the first gate, the aircraft) and keeps float precision.
 * Everything drawn is illustrative: the radar floor is synthetic.
 */
UCLASS(ClassGroup = (Rendering), meta = (BlueprintSpawnableComponent))
class GROUNDTRUTH_API UGTCueMeshComponent : public UPrimitiveComponent
{
	GENERATED_BODY()

public:
	UGTCueMeshComponent();

	/** Replaces the mesh (game thread). Indices are triangles (three per face). An empty mesh draws nothing. */
	void SetMesh(TArray<FGTCueVertex>&& InVertices, TArray<uint32>&& InIndices);
	void ClearMesh() { SetMesh(TArray<FGTCueVertex>(), TArray<uint32>()); }
	int32 GetVertexCount() const { return Vertices.Num(); }

	/** Loads the cue material (/Game/GroundTruth/Materials/M_GT_RadarCueBand, or the asset path in the console variable gt.Cue.MaterialPath, a debugging aid). Null when missing. */
	static UMaterialInterface* LoadCueMaterial();

	/** The material the mesh is drawn with (a translucent unlit material that reads vertex colour). */
	void SetCueMaterial(UMaterialInterface* InMaterial);

	virtual FPrimitiveSceneProxy* CreateSceneProxy() override;
	virtual FBoxSphereBounds CalcBounds(const FTransform& LocalToWorld) const override;
	virtual int32 GetNumMaterials() const override { return 1; }
	virtual void GetUsedMaterials(TArray<UMaterialInterface*>& OutMaterials, bool bGetDebugMaterials = false) const override { if (CueMaterial) { OutMaterials.Add(CueMaterial.Get()); } }
	virtual UMaterialInterface* GetMaterial(int32 ElementIndex) const override { return ElementIndex == 0 ? CueMaterial.Get() : nullptr; }
	virtual void SetMaterial(int32 ElementIndex, UMaterialInterface* InMaterial) override { if (ElementIndex == 0) { SetCueMaterial(InMaterial); } }

private:
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInterface> CueMaterial;

	TArray<FGTCueVertex> Vertices;
	TArray<uint32> Indices;
	FBox LocalBox = FBox(ForceInit);
};
