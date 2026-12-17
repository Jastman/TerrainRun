// Ground Truth aircraft visual (gt-assets). A scene component that shows the authored, high-definition model of one aircraft (PETREL, LANTERN,
// HALCYON or MOTH): it picks the body mesh, the rotors and the materials from Content/GroundTruthData/Aircraft/aircraft_visuals.json, attaches
// them, and spins the props from a speed fraction (SetSpeedFraction). With no data file, no imported meshes or a bad entry it shows nothing and
// says so (IsAuthoredModelActive() is false), so an owner can keep its stand-in shapes. It never crashes and never half-builds an aircraft:
// the body and every rotor mesh must load, or none is attached.
//
// All aircraft are fictional and illustrative. The prop speeds are display speeds, not rotor speeds of any real aircraft.

#pragma once

#include "CoreMinimal.h"
#include "Components/SceneComponent.h"

#include "Aircraft/GTAircraftVisualData.h"
#include "Flight/GTAircraft.h"

#include "GTAircraftVisual.generated.h"

class UStaticMeshComponent;
class UStaticMesh;
class UMaterialInterface;
class UGTCueMeshComponent;
class UPointLightComponent;
class UMaterialInstanceDynamic;

DECLARE_LOG_CATEGORY_EXTERN(LogGTAircraftVisual, Log, All);

UCLASS(ClassGroup = (GroundTruth), meta = (BlueprintSpawnableComponent))
class GROUNDTRUTH_API UGTAircraftVisualComponent : public USceneComponent
{
	GENERATED_BODY()

public:
	UGTAircraftVisualComponent();

	virtual void BeginPlay() override;
	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;

	/** Chooses the aircraft and builds its model. Safe to call again with another aircraft (the old model is removed first). Before the component is
	 *  registered the choice is remembered and applied at BeginPlay. */
	void SetAircraft(EGTAircraftId Id);
	/** Opt the flight model into the subtle contrast rim before SetAircraft builds it. */
	void EnableFlightRim() { bFlightRim = true; }
	/** The same by name (PETREL, LANTERN, HALCYON, MOTH; case-insensitive). False when the name is not an aircraft. */
	UFUNCTION(BlueprintCallable, Category = "GroundTruth|Aircraft")
	bool SetAircraftByName(const FString& AircraftName);

	/** 0 to 1: how fast the props turn (0 idle, 1 full). Pass speed over the aircraft's maximum speed. Ignored by aircraft without props. */
	UFUNCTION(BlueprintCallable, Category = "GroundTruth|Aircraft")
	void SetSpeedFraction(float Fraction);
	/** False stops the props (on the pad, in a cinematic); true lets them turn at the speed fraction. Default true. */
	UFUNCTION(BlueprintCallable, Category = "GroundTruth|Aircraft")
	void SetPropsRunning(bool bRunning);
	/** 0 to 1: boost applied this frame (FGTBoostState::Intensity, 0 when not flying). HALCYON only: drives the afterburner flame and light at the
	 *  nozzle, eased in and out here (2026-11-28, boost session). Ignored by aircraft without an afterburner. */
	void SetBoostAmount(float Amount);
	/** The eased afterburner amount, 0..1 (0 for aircraft without one). For captures, tests and the engine sound. */
	float GetAfterburnerAmount() const { return AfterburnerAmount; }
	/** ANTIPODE only (2026-12-08): 0 turbine plumes (yellow-orange flame), 1 dual-mode plumes (tight violet-blue shock diamonds), from GTArcade::FHyperDriver (Mach 3.5). */
	void SetEngineMode(float Blend) { EngineMode = FMath::Clamp(Blend, 0.0f, 1.0f); }
	/** Control surface demand this frame, each -1..1 (pitch up, roll right, yaw right positive; GTSurfaceDemandFrom). Aircraft with moving surfaces
	 *  (HALCYON's elevons and rudders) turn them toward the mixed deflection with a short servo lag. Zero centres them. */
	void SetSurfaceDemand(const FGTSurfaceDemand& Demand) { SurfaceDemand = Demand; }
	/** ANTIPODE only (2026-12-09), from GTArcade::FHyperDriver: Authority scales the demanded deflection, FlutterDeg is the amplitude of the high-Mach flutter and ToeOutDeg the
	 *  split-rudder air brake (the left rudder trailing edge left, the right one right). 1, 0, 0 for everything else. */
	void SetSurfaceFx(float Authority, float FlutterDeg, float ToeOutDeg) { FxAuthority = Authority; FxFlutterDeg = FlutterDeg; FxToeOutDeg = ToeOutDeg; }
	int32 GetSurfaceCount() const { return Surfaces.Num(); }
	/** Current deflection of surface Index, degrees (positive = trailing edge up for an elevon, right for a rudder). Zero for a bad index. */
	double GetSurfaceAngleDegrees(int32 Index) const { return Surfaces.IsValidIndex(Index) ? Surfaces[Index].ShownDeg : 0.0; }

	/** Shows or hides the ground parts (skids, landing gear). Default hidden (flying). */
	UFUNCTION(BlueprintCallable, Category = "GroundTruth|Aircraft")
	void SetGearDown(bool bDown);
	/** Shows or hides the whole model. */
	UFUNCTION(BlueprintCallable, Category = "GroundTruth|Aircraft")
	void SetModelVisible(bool bShow);

	/** True when the authored model is attached. False means nothing is shown by this component: the owner keeps its stand-in. */
	UFUNCTION(BlueprintPure, Category = "GroundTruth|Aircraft")
	bool IsAuthoredModelActive() const { return bAuthored; }
	/** One line: what is shown, or why nothing is. */
	UFUNCTION(BlueprintPure, Category = "GroundTruth|Aircraft")
	FString GetStatusText() const { return Status; }

	int32 GetRotorCount() const { return Spinners.Num(); }
	/** Current turn angle of rotor Index, degrees in [0, 360). Zero for a bad index. */
	double GetPropAngleDegrees(int32 Index) const;
	/** Rotor Index for a first-person copy (2026-11-30): its mesh, the hub position in the aircraft frame (cm, X forward, Y right, Z up, at the
	 *  visual scale), the authored basis, the spin sign, the part scale, the disc radius (cm, from the mesh bounds) and its materials. False for a bad index. */
	bool GetRotorInfo(int32 Index, UStaticMesh*& OutMesh, FVector& OutHubCm, FQuat& OutBasis, double& OutSpin, FVector& OutScale, double& OutRadiusCm, TArray<UMaterialInterface*>& OutMaterials) const;
	/** The speed the props are showing now, rpm (spooled toward the target). */
	double GetCurrentRpm() const { return CurrentRpm; }
	/** Size of the body mesh in metres (X length, Y span, Z height) at the current visual scale; zero when no model. */
	FVector GetBodySizeMeters() const;
	/** The mesh body component (null when no model). For captures and tests. */
	UStaticMeshComponent* GetBodyComponent() const { return Body; }

	/** Loads the data file (once; later calls reuse it). Null with OutError set when the file is missing or invalid. */
	static const FGTAircraftVisualTable* GetTable(FString& OutError);
	/** Forgets the loaded data file so the next use reads it again (tests, hot edits). */
	static void ReloadTable();

private:
	struct FSpinner
	{
		TWeakObjectPtr<UStaticMeshComponent> Component;
		FQuat Basis = FQuat::Identity;
		double Spin = 1.0;
		double AngleDeg = 0.0;
	};
	struct FSurface
	{
		TWeakObjectPtr<UStaticMeshComponent> Component;
		FGTControlSurface Spec;
		FVector HingeA = FVector::ZeroVector;
		FVector Axis = FVector::YAxisVector;
		FVector Location = FVector::ZeroVector;
		FQuat Rotation = FQuat::Identity;
		double AngleDeg = 0.0;        // the servo angle
		double ShownDeg = 0.0;        // AngleDeg plus the hypersonic flutter and toe-out
	};
	float FxAuthority = 1.0f, FxFlutterDeg = 0.0f, FxToeOutDeg = 0.0f;
	double FxClock = 0.0;

	void Rebuild();
	void UpdateSurfaces(float DeltaTime);
	void ClearModel();
	UStaticMeshComponent* MakePart(UStaticMesh* Mesh, const FGTVisualPart& Part, bool bGround);
	void SetFallback(const FString& Reason);
	void ApplyVisibility();
	void MakeAfterburner();
	void UpdateAfterburner(float DeltaTime);
	/** [Gemini GEM-32] High-contrast front cyan-green nose cue + rear red-orange tail bars for multirotors (Lantern/Moth). */
	void MakeNavCue();

	UPROPERTY(Transient)
	TArray<TObjectPtr<UStaticMeshComponent>> Parts;
	UPROPERTY(Transient)
	TArray<TObjectPtr<UStaticMeshComponent>> GroundComponents;
	UPROPERTY(Transient)
	TObjectPtr<UStaticMeshComponent> Body;
	UPROPERTY(Transient)
	TObjectPtr<UGTCueMeshComponent> Afterburner;
	/** ANTIPODE (2026-12-07): the second of its twin nozzles (the same flame mesh, mirrored across the centreline); null for HALCYON. */
	UPROPERTY(Transient)
	TObjectPtr<UGTCueMeshComponent> AfterburnerTwin;
	FVector NozzleCm = FVector(-490.2, 0.0, -4.5);
	float NozzleRadiusCm = 25.0f;
	float FlameLengthCm = 600.0f;
	UPROPERTY(Transient)
	TObjectPtr<UPointLightComponent> AfterburnerLight;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> AfterburnerMaterial;
	UPROPERTY(Transient)
	TObjectPtr<UGTCueMeshComponent> NavCue;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> NavCueMaterial;

	TArray<FSpinner> Spinners;
	TArray<FSurface> Surfaces;
	FGTSurfaceDemand SurfaceDemand;
	double SurfaceSeconds = 0.08;
	FGTPropSpinSpec SpinSpec;
	EGTAircraftId AircraftId = EGTAircraftId::Petrel;
	bool bHasAircraft = false;
	bool bAuthored = false;
	bool bFlightRim = false;
	bool bPropsRunning = true;
	bool bGearDown = false;
	bool bModelVisible = true;
	double SpeedFraction = 0.0;
	float BoostTarget = 0.0f;
	float AfterburnerAmount = 0.0f;
	float AfterburnerTime = 0.0f;
	float EngineMode = 0.0f;
	double CurrentRpm = 0.0;
	double VisualScale = 1.0;
	FString Status = TEXT("no aircraft chosen");
	FString LastLoggedStatus;
};
