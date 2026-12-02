// Ground Truth - WS14 (gt-splat). See GTSplatSpikeSubsystem.h.

#include "Showcase/Splat/GTSplatSpikeSubsystem.h"

#include "Engine/World.h"
#include "EngineUtils.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Showcase/Splat/GTSplatSpikeDirector.h"
#include "Showcase/Splat/GTSplatTypes.h"

bool UGTSplatSpikeSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	return FParse::Param(FCommandLine::Get(), TEXT("GTSplatSpike")) && Super::ShouldCreateSubsystem(Outer);
}

bool UGTSplatSpikeSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

void UGTSplatSpikeSubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);
	if (TActorIterator<AGTSplatSpikeDirector>(&InWorld))
	{
		return; // the level already has one (for example the spike level made by make_splat_spike_level.py)
	}
	FActorSpawnParameters Params;
	Params.Name = FName(TEXT("GTSplatSpikeDirector"));
	Params.NameMode = FActorSpawnParameters::ESpawnActorNameMode::Requested;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	if (InWorld.SpawnActor<AGTSplatSpikeDirector>(AGTSplatSpikeDirector::StaticClass(), FTransform::Identity, Params))
	{
		UE_LOG(LogGTSplat, Display, TEXT("GTSPLAT -GTSplatSpike: director spawned in %s (TEST STAND-IN, NOT FOR BOOTH)"), *InWorld.GetMapName());
	}
}
