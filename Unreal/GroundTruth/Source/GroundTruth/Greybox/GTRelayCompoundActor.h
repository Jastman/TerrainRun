#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"

#include "Flow/GTFlowSnapshot.h"
#include "Greybox/GTRelayCompound.h"

#include "GTRelayCompoundActor.generated.h"

class FGTGeoMapper;
class UMaterialInstanceDynamic;
class UGTCueMeshComponent;
class UStaticMeshComponent;

/** How the placeholder boxes are drawn. Solid: the opaque basic shapes. Ghost: translucent volumes in the same lens colours (the project's cue material, unlit), for when a captured scene
 *  replaces the boxes but the scan pick, the component cue and the debrief colours still need something to sit on. Hidden: not drawn. */
enum class EGTBodyMode : uint8 { Solid, Ghost, Hidden };

/** One placeholder box as built (world centre and rotation, half size in cm in its own axes), kept so the ghost can be drawn from it. PartIndex or ComponentIndex says which colour it wears. */
struct FGTGhostBox
{
	FVector Center = FVector::ZeroVector;
	FQuat Rotation = FQuat::Identity;
	FVector HalfCm = FVector::ZeroVector;
	bool bCylinder = false;
	int32 PartIndex = -1;
	int32 ComponentIndex = -1;
};

/**
 * PLACEHOLDER relay compound drawn from engine basic shapes (shed, store, generator, mast with a dish) at the mission's relay site.
 * It stands in for the authored models (gt-drone) and carries the metadata of FGTRelayCompound. Its colours come from the floor
 * query (cyan hidden, red seen) or the Category lens, applied by project code: this is NOT a Cesium style class and the capability
 * log never counts it as one.
 */
UCLASS()
class GROUNDTRUTH_API AGTRelayCompoundActor : public AActor
{
	GENERATED_BODY()

public:
	AGTRelayCompoundActor();

	/** Builds the shapes in the world through the mapper. Call once after spawning. */
	void Build(const FGTRelayCompound& Compound, const FGTGeoMapper& Mapper);

	/** Recolours every structure for a lens. PickedIndex (or -1) is brightened by Pulse (0..1) to show the scan pick. ActiveComponent (or -1)
	 *  lights one mast component amber and dims the rest of the mast, as the scan reads the mast's component metadata. */
	void ApplyLens(EGTLens Lens, const std::vector<FGTStructureInfo>& Infos, int PickedIndex, float Pulse, int ActiveComponent = -1);

	int32 GetPartCount() const { return PartMaterials.Num(); }

	/** Switches how the placeholder boxes are drawn (see EGTBodyMode); true when the mode changed. The data, structures and the amber scan cue are unaffected (a captured scene stands in
	 *  for the look). A ghost wears the colours of the latest ApplyLens and follows every later one. */
	bool SetBodyMode(EGTBodyMode Mode);
	EGTBodyMode GetBodyMode() const { return BodyMode; }

private:
	/** Draws the ghost from GhostBoxes and the latest lens colours. Draws nothing until ApplyLens has run once. */
	void RebuildGhost();
	/** Creates a cue mesh child on first use, with the project's cue material. */
	void EnsureCueMesh(TObjectPtr<UGTCueMeshComponent>& Mesh);
	UStaticMeshComponent* AddShape(const TCHAR* MeshPath, const FVector& Location, const FQuat& Rotation, const FVector& ScaleMeters);

	UPROPERTY(VisibleAnywhere, Category = "Relay")
	TObjectPtr<USceneComponent> Root;
	UPROPERTY(Transient)
	TArray<TObjectPtr<UStaticMeshComponent>> Shapes;
	/** One material per structure. */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UMaterialInstanceDynamic>> PartMaterials;
	/** One material per mast component, in the order of FGTRelayCompound::MastComponents. */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UMaterialInstanceDynamic>> ComponentMaterials;
	int32 MastPartIndex = -1;
	TArray<FVector> ComponentLocations;
	TArray<FQuat> ComponentRotations;
	/** Half the size of each component in centimetres, in its own axes. */
	TArray<FVector> ComponentHalfCm;
	/** An unlit amber shell around the active component (the project's cue material: readable in full sun whatever the exposure). */
	UPROPERTY(Transient)
	TObjectPtr<UGTCueMeshComponent> GlowMesh;

	EGTBodyMode BodyMode = EGTBodyMode::Solid;
	/** Every box as built (structures, then mast components in build order), for the ghost. */
	TArray<FGTGhostBox> GhostBoxes;
	/** The latest ApplyLens colour per structure and per mast component; A is the ghost opacity (zero = not applied yet, drawn as nothing). */
	TArray<FLinearColor> PartGhostColours;
	TArray<FLinearColor> ComponentGhostColours;
	/** The translucent stand-in for the boxes while BodyMode is Ghost (cue material: unlit, so the lens colours stay readable in full sun). */
	UPROPERTY(Transient)
	TObjectPtr<UGTCueMeshComponent> GhostMesh;
};
