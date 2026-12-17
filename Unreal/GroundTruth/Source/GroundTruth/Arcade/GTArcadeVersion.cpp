#include "Arcade/GTArcadeVersion.h"

#include "Arcade/GTArcadeStatus.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

const GTArcade::FArcadeBuild& GTArcade::InstalledBuild()
{
	static const FArcadeBuild Build = []()
	{
		const FString Root = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectDir(), TEXT("..")));
		FString Release, Package;
		FFileHelper::LoadFileToString(Release, *FPaths::Combine(Root, TEXT("version.json")));
		FFileHelper::LoadFileToString(Package, *FPaths::Combine(Root, TEXT("arcade-build.json")));
		// Direct UAT packages may have neither manifest. Never use the cabinet's launch time.
		const FDateTime Stamp = IFileManager::Get().GetTimeStamp(FPlatformProcess::ExecutablePath());
		return ResolveBuild(TCHAR_TO_UTF8(*Release), TCHAR_TO_UTF8(*Package),
			Stamp > FDateTime::MinValue() ? FormatUtcIso8601(Stamp.ToUnixTimestamp()) : std::string());
	}();
	return Build;
}
