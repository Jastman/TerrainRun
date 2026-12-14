#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameModeBase.h"

#include "GTGreyboxGameMode.generated.h"

/**
 * Game mode of the Gate 1 greybox: spawns AGTGreyboxPawn (which runs the flight core) and shows AGTGreyboxHUD. The aircraft is
 * chosen by the console variable gt.Aircraft (PETREL by default; LANTERN or HALCYON) or the URL option ?Aircraft=HALCYON, and a
 * mission by gt.Mission or ?Mission=<mission_id>; see GTGreyboxSettings.h. Use it with
 *   UnrealEditor-Cmd ... /Game/GroundTruth/Maps/GT_Petrel?game=/Script/GroundTruth.GTGreyboxGameMode
 * or set it as the level's GameMode Override. The full booth state machine (Wall, Choose, Drop, Brief, Scan, Recap) is later work.
 */
UCLASS()
class GROUNDTRUTH_API AGTGreyboxGameMode : public AGameModeBase
{
	GENERATED_BODY()

public:
	AGTGreyboxGameMode();

	virtual void InitGame(const FString& MapName, const FString& Options, FString& ErrorMessage) override;
	virtual void StartPlay() override;
	/** ARCADE Versus split screen: the second local player only has a view (Arcade/GTArcadeVersusSubsystem.cpp drives its camera); it never gets an aircraft pawn. */
	virtual bool PlayerCanRestart_Implementation(APlayerController* Player) override;

	/** The booth loop driver (null when gt.Flow.Enabled is 0, the bare Gate 1 greybox). */
	class AGTFlowDirector* GetFlowDirector() const { return FlowDirector; }

private:
	UPROPERTY(Transient)
	TObjectPtr<class AGTFlowDirector> FlowDirector;
};
