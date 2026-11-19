#include "UI/GTUISubsystem.h"

#include "Engine/World.h"
#include "GroundTruth.h"
#include "Misc/CommandLine.h"
#include "Stats/Stats.h"

bool UGTUISubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	return Super::ShouldCreateSubsystem(Outer) && !IsRunningDedicatedServer() && !IsRunningCommandlet();
}

bool UGTUISubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

TStatId UGTUISubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UGTUISubsystem, STATGROUP_Tickables);
}

void UGTUISubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);
	if (!FGTUIGallery::IsRequested())
	{
		return;
	}
	if (!Host.IsValid())
	{
		Host = MakeShared<FGTUIHost>();
	}
	if (!Host->Attach(&InWorld))
	{
		UE_LOG(LogGroundTruth, Error, TEXT("GTUIGALLERY: the UI could not be attached to the game viewport; the gallery will not run."));
		return;
	}
	Gallery.Start(FGTUIGallery::OptionsFromCommandLine());
}

void UGTUISubsystem::Deinitialize()
{
	if (Host.IsValid())
	{
		Host->Detach();
		Host.Reset();
	}
	Super::Deinitialize();
}

void UGTUISubsystem::SetInputSink(IGTUIInputSink* Sink)
{
	if (Host.IsValid()) { Host->SetInputSink(Sink); }
}

void UGTUISubsystem::UpdateExtras(const FGTUIExtras& Extras)
{
	if (Host.IsValid()) { Host->UpdateExtras(Extras); }
}

void UGTUISubsystem::ShowFlow(const IGTFlowSnapshotSource* Source, const FGTUIExtras& Extras, IGTUIInputSink* Sink)
{
	if (!Host.IsValid())
	{
		Host = MakeShared<FGTUIHost>();
	}
	if (!Host->Attach(GetWorld()))
	{
		return;
	}
	Host->SetLiveSource(Source, Extras);
	Host->SetInputSink(Sink);
	Host->SetVisible(true);
}

void UGTUISubsystem::HideUI()
{
	if (Host.IsValid())
	{
		Host->SetInputSink(nullptr);
		Host->SetLiveSource(nullptr, FGTUIExtras());
		Host->Detach();
	}
}

void UGTUISubsystem::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);
	if (!Host.IsValid() || !Host->IsAttached())
	{
		return;
	}
	if (Gallery.IsRunning())
	{
		Gallery.Tick(DeltaTime, *Host);
	}
	Host->Tick(DeltaTime);
}
