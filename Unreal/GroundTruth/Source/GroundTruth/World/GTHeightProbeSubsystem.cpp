// Ground Truth - WS4 (gt-world). See GTHeightProbeSubsystem.h.

#include "World/GTHeightProbeSubsystem.h"

#include "Engine/World.h"
#include "EngineUtils.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "World/GTHeightProbeActor.h"

bool UGTHeightProbeSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	FString Path;
	return FParse::Value(FCommandLine::Get(), TEXT("GTHeightProbe="), Path) && !Path.IsEmpty() && Super::ShouldCreateSubsystem(Outer);
}

bool UGTHeightProbeSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

void UGTHeightProbeSubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);
	if (TActorIterator<AGTHeightProbeActor>(&InWorld))
	{
		return;
	}
	FActorSpawnParameters Params;
	Params.Name = FName(TEXT("GTHeightProbe"));
	Params.NameMode = FActorSpawnParameters::ESpawnActorNameMode::Requested;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	InWorld.SpawnActor<AGTHeightProbeActor>(AGTHeightProbeActor::StaticClass(), FTransform::Identity, Params);
}
