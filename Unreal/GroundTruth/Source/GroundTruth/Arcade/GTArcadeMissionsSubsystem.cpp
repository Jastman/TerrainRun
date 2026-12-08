#include "Arcade/GTArcadeMissionsSubsystem.h"

#include "Arcade/GTArcadeMissions.h"
#include "GroundTruth.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"

void UGTArcadeMissionsSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	GTArcade::RemoveMissionOverlay();
	if (!GTArcade::kLongMissions || FParse::Param(FCommandLine::Get(), UTF8_TO_TCHAR(GTArcade::kBoothMissionsSwitch)))
	{
		UE_LOG(LogGroundTruth, Display, TEXT("Arcade missions: the booth's missions fly (long missions switched off)."));
		return;
	}
	const FString Path = FPaths::Combine(FPaths::ConvertRelativePathToFull(FPaths::ProjectDir()), FString(UTF8_TO_TCHAR(GTArcade::kMissionOverlayFile)));
	FString Text;
	if (!FFileHelper::LoadFileToString(Text, *Path))
	{
		UE_LOG(LogGroundTruth, Warning, TEXT("Arcade missions: cannot read %s; the booth's missions fly. Run Scripts/world_gen_missions.py --arcade --write."), *Path);
		return;
	}
	std::string Error;
	int Count = 0;
	if (!GTArcade::InstallMissionOverlay(std::string(TCHAR_TO_UTF8(*Text)), Error, &Count))
	{
		UE_LOG(LogGroundTruth, Error, TEXT("Arcade missions: %s is not usable (%s); the booth's missions fly."), *Path, UTF8_TO_TCHAR(Error.c_str()));
		return;
	}
	UE_LOG(LogGroundTruth, Display, TEXT("Arcade missions: %d long missions installed from %s."), Count, *Path);
}

void UGTArcadeMissionsSubsystem::Deinitialize()
{
	GTArcade::RemoveMissionOverlay();
	Super::Deinitialize();
}
