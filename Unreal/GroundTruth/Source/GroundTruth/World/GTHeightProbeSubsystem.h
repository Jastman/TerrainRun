// Ground Truth - WS4 (gt-world). Spawns AGTHeightProbeActor in a game world when the process was started with
// -GTHeightProbe=<points json>. Does nothing without the flag. Same pattern as gt-splat's UGTSplatSpikeSubsystem.

#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "GTHeightProbeSubsystem.generated.h"

UCLASS()
class GROUNDTRUTH_API UGTHeightProbeSubsystem : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;

protected:
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;
};
