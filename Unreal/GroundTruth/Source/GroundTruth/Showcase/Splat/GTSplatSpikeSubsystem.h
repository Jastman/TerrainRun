// Ground Truth - WS14 (gt-splat). Spawns the spike S director in any game world when the process was started with
// -GTSplatSpike, so the spike runs in a standalone (-game) or packaged session on any map (for example
// /Engine/Maps/Entry or a gt-world mission map) without authoring a level. Does nothing without the flag.
// TEST STAND-IN, NOT FOR BOOTH.

#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "GTSplatSpikeSubsystem.generated.h"

UCLASS()
class GROUNDTRUTH_API UGTSplatSpikeSubsystem : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;

protected:
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;
};
