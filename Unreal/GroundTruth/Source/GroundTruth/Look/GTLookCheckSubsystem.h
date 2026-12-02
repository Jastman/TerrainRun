// Ground Truth - WS7 (gt-look). Spawns the look-check director in any game world when the process was started with
// -GTLookCheck (see GTLookCheckDirector.h and Docs/GroundTruth/LOOK.md). Does nothing without the flag.

#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "GTLookCheckSubsystem.generated.h"

UCLASS()
class GROUNDTRUTH_API UGTLookCheckSubsystem : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;

protected:
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;
};
