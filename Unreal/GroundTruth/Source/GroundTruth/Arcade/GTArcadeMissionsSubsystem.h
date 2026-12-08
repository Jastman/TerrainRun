// TERRAIN RUN ARCADE, longer missions (ARCADE.md feature 8): the Unreal side of Arcade/GTArcadeMissions.h. At game start it reads the long missions' data file
// (Content/GroundTruthData/Arcade/missions_arcade.json) and installs it as the missions hook, before any level asks for Config/missions.json. One log line says what
// it did. -GTBoothMissions keeps the booth's missions for that run. It reads no token and no setting.

#pragma once

#include "CoreMinimal.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "GTArcadeMissionsSubsystem.generated.h"

UCLASS()
class GROUNDTRUTH_API UGTArcadeMissionsSubsystem : public UGameInstanceSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
};
