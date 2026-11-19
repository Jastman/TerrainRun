// Ground Truth - WS7 (gt-look). See GTWowReviewSubsystem.h.

#include "Look/GTWowReviewSubsystem.h"

#include "Engine/World.h"
#include "EngineUtils.h"
#include "Look/GTWowReviewDirector.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

bool UGTWowReviewSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	return FParse::Param(FCommandLine::Get(), TEXT("GTWowReview")) && Super::ShouldCreateSubsystem(Outer);
}

bool UGTWowReviewSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

void UGTWowReviewSubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);
	if (TActorIterator<AGTWowReviewDirector>(&InWorld))
	{
		return;
	}
	FActorSpawnParameters Params;
	Params.Name = FName(TEXT("GTWowReviewDirector"));
	Params.NameMode = FActorSpawnParameters::ESpawnActorNameMode::Requested;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	if (InWorld.SpawnActor<AGTWowReviewDirector>(AGTWowReviewDirector::StaticClass(), FTransform::Identity, Params))
	{
		UE_LOG(LogGTWow, Display, TEXT("GTWOW -GTWowReview: director spawned in %s"), *InWorld.GetMapName());
	}
}
