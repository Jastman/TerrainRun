// Ground Truth - WS7 (gt-look). See GTLookCheckSubsystem.h.

#include "Look/GTLookCheckSubsystem.h"

#include "Engine/World.h"
#include "EngineUtils.h"
#include "Look/GTLookCheckDirector.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

bool UGTLookCheckSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	return FParse::Param(FCommandLine::Get(), TEXT("GTLookCheck")) && Super::ShouldCreateSubsystem(Outer);
}

bool UGTLookCheckSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

void UGTLookCheckSubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);
	if (TActorIterator<AGTLookCheckDirector>(&InWorld))
	{
		return;
	}
	FActorSpawnParameters Params;
	Params.Name = FName(TEXT("GTLookCheckDirector"));
	Params.NameMode = FActorSpawnParameters::ESpawnActorNameMode::Requested;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	if (InWorld.SpawnActor<AGTLookCheckDirector>(AGTLookCheckDirector::StaticClass(), FTransform::Identity, Params))
	{
		UE_LOG(LogGTLook, Display, TEXT("GTLOOK -GTLookCheck: director spawned in %s"), *InWorld.GetMapName());
	}
}
