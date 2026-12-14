#include "Flow/GTGreyboxGameMode.h"

#include "GroundTruth.h"
#include "Engine/World.h"
#include "Flow/GTFlowDirector.h"
#include "Greybox/GTGreyboxHUD.h"
#include "Greybox/GTGreyboxSettings.h"
#include "Greybox/GTGreyboxPawn.h"
#include "HAL/IConsoleManager.h"
#include "Kismet/GameplayStatics.h"

AGTGreyboxGameMode::AGTGreyboxGameMode()
{
	DefaultPawnClass = AGTGreyboxPawn::StaticClass();
	HUDClass = AGTGreyboxHUD::StaticClass();
}

bool AGTGreyboxGameMode::PlayerCanRestart_Implementation(APlayerController* Player)
{
	const ULocalPlayer* Local = Player ? Player->GetLocalPlayer() : nullptr;
	if (Local && Local->GetLocalPlayerIndex() > 0) { return false; }
	return Super::PlayerCanRestart_Implementation(Player);
}

void AGTGreyboxGameMode::InitGame(const FString& MapName, const FString& Options, FString& ErrorMessage)
{
	Super::InitGame(MapName, Options, ErrorMessage);
	// URL options become the console variables the pawn reads, so one mechanism serves the command line and the console.
	auto ApplyOption = [&Options](const TCHAR* Key, const TCHAR* VariableName)
	{
		const FString Value = UGameplayStatics::ParseOption(Options, Key);
		if (Value.IsEmpty()) { return; }
		if (IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(VariableName))
		{
			Variable->Set(*Value, ECVF_SetByGameSetting);
			UE_LOG(LogGroundTruth, Log, TEXT("Greybox: URL option %s=%s sets %s"), Key, *Value, VariableName);
		}
	};
	ApplyOption(TEXT("Aircraft"), TEXT("gt.Aircraft"));
	ApplyOption(TEXT("Mission"), TEXT("gt.Mission"));
}

void AGTGreyboxGameMode::StartPlay()
{
	Super::StartPlay();
	if (GTGreyboxReadSettings().bFlowEnabled && GetWorld())
	{
		FActorSpawnParameters Params;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		FlowDirector = GetWorld()->SpawnActor<AGTFlowDirector>(AGTFlowDirector::StaticClass(), FTransform::Identity, Params);
		UE_LOG(LogGroundTruth, Log, TEXT("Greybox: booth loop (flow director) %s."), FlowDirector ? TEXT("started") : TEXT("FAILED to spawn"));
	}
}
