// Ground Truth - WS7 (gt-look). Spawns the wow-review director in a game world when the process was started with
// -GTWowReview (see GTWowReviewDirector.h and Docs/GroundTruth/LOOK.md section 8). Does nothing without the flag.

#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "GTWowReviewSubsystem.generated.h"

UCLASS()
class GROUNDTRUTH_API UGTWowReviewSubsystem : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;

protected:
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;
};
