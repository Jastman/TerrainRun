// Ground Truth aircraft showcase (gt-assets). A standalone capture of the authored aircraft models, nothing else: with -GTAircraftShowcase in a
// standalone game (-game) on any map, the director builds a neutral scene (grey backdrop, floor, a sun and a sky light), puts each aircraft in it
// through the same UGTAircraftVisualComponent the pawn uses, takes pictures from several angles (three-quarter, side, top, front, and for the
// aircraft with props a close view with the props stopped and at full speed), then a line-up of all four at true relative size, writes
// results.json and quits. Output: Saved/GroundTruth/AircraftShowcase/<UTC stamp>/NN_<aircraft>_<view>.png. Log lines start with GTAVIS; the last is
// "GTAVIS RESULT OK" or "GTAVIS RESULT FAIL".
//
// Flags: -GTAvisIds=PETREL,LANTERN,HALCYON,MOTH (default all four)   -GTAvisSettle=<seconds per picture, default 2.0>   -GTAvisKeepOpen
// Everything shown is fictional and illustrative.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Subsystems/WorldSubsystem.h"

#include "Flight/GTAircraft.h"

#include "GTAircraftShowcase.generated.h"

class ACameraActor;
class AStaticMeshActor;
class UGTAircraftVisualComponent;

DECLARE_LOG_CATEGORY_EXTERN(LogGTAircraftShowcase, Log, All);

/** Holds one aircraft's visual component, built the same way the pawn builds it (CreateDefaultSubobject, then SetAircraft). */
UCLASS(NotPlaceable, Transient)
class GROUNDTRUTH_API AGTAircraftShowcaseHolder : public AActor
{
	GENERATED_BODY()

public:
	AGTAircraftShowcaseHolder();

	UPROPERTY(VisibleAnywhere, Category = "Showcase")
	TObjectPtr<USceneComponent> Root;
	UPROPERTY(VisibleAnywhere, Category = "Showcase")
	TObjectPtr<UGTAircraftVisualComponent> Visual;
};

UCLASS(NotPlaceable, Transient)
class GROUNDTRUTH_API AGTAircraftShowcaseDirector : public AActor
{
	GENERATED_BODY()

public:
	AGTAircraftShowcaseDirector();

	virtual void BeginPlay() override;
	virtual void Tick(float DeltaSeconds) override;

private:
	struct FShot
	{
		EGTAircraftId Id = EGTAircraftId::Petrel;
		FString View;              // 3q, side, top, front, prop_stopped, prop_fast, lineup
		double SpeedFraction = 0.0;
		bool bPropsRunning = false;
		double FovDeg = 40.0;
	};
	enum class EPhase : uint8 { Boot, Prepare, Settle, Capture, Done };

	void BuildScene();
	void BuildShotList();
	void PrepareShot(const FShot& Shot);
	void Finish(const FString& Error);
	FString OutputDir() const;
	void WriteResults();

	TArray<EGTAircraftId> Ids;
	TArray<FShot> Shots;
	AGTAircraftShowcaseHolder* GetHolder(EGTAircraftId Id) const;

	UPROPERTY(Transient)
	TMap<int32, TObjectPtr<AGTAircraftShowcaseHolder>> Holders;
	UPROPERTY(Transient)
	TObjectPtr<ACameraActor> Camera;
	UPROPERTY(Transient)
	TObjectPtr<AStaticMeshActor> Floor;
	UPROPERTY(Transient)
	TObjectPtr<AStaticMeshActor> Backdrop;

	EPhase Phase = EPhase::Boot;
	double PhaseTime = 0.0;
	int32 ShotIndex = 0;
	int32 CaptureFrames = 0;
	int32 BootFrames = 0;
	double SettleSeconds = 2.0;
	bool bKeepOpen = false;
	FString RunStamp;
	FString FailReason;
	TArray<FString> Lines;        // one JSON object per shot, written to results.json
	TArray<FString> Warnings;
	double AngleAtPrepare = 0.0;
	int32 ShotFrames = 0;
};

/** Spawns the director in any game world when the process was started with -GTAircraftShowcase. Does nothing without the flag. */
UCLASS()
class GROUNDTRUTH_API UGTAircraftShowcaseSubsystem : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;

protected:
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;
};
