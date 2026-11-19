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
	/** The same by name (PETREL, LANTERN, HALCYON, MOTH; case-insensitive). False when the name is not an aircraft. */
	UFUNCTION(BlueprintCallable, Category = "GroundTruth|Aircraft")
	bool SetAircraftByName(const FString& AircraftName);

	/** 0 to 1: how fast the props turn (0 idle, 1 full). Pass speed over the aircraft's maximum speed. Ignored by aircraft without props. */
	UFUNCTION(BlueprintCallable, Category = "GroundTruth|Aircraft")
	void SetSpeedFraction(float Fraction);
	/** False stops the props (on the pad, in a cinematic); true lets them turn at the speed fraction. Default true. */
	UFUNCTION(BlueprintCallable, Category = "GroundTruth|Aircraft")
	void SetPropsRunning(bool bRunning);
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

	void Rebuild();
	void ClearModel();
	UStaticMeshComponent* MakePart(UStaticMesh* Mesh, const FGTVisualPart& Part, bool bGround);
	void SetFallback(const FString& Reason);
	void ApplyVisibility();

	UPROPERTY(Transient)
	TArray<TObjectPtr<UStaticMeshComponent>> Parts;
	UPROPERTY(Transient)
	TArray<TObjectPtr<UStaticMeshComponent>> GroundComponents;
	UPROPERTY(Transient)
	TObjectPtr<UStaticMeshComponent> Body;

	TArray<FSpinner> Spinners;
	FGTPropSpinSpec SpinSpec;
	EGTAircraftId AircraftId = EGTAircraftId::Petrel;
	bool bHasAircraft = false;
	bool bAuthored = false;
	bool bPropsRunning = true;
	bool bGearDown = false;
	bool bModelVisible = true;
	double SpeedFraction = 0.0;
	double CurrentRpm = 0.0;
	double VisualScale = 1.0;
	FString Status = TEXT("no aircraft chosen");
	FString LastLoggedStatus;
};
