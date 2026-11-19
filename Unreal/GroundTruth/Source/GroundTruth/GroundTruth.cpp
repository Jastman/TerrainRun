#include "GroundTruth.h"
#include "CesiumIonServer.h"
#include "HAL/PlatformMisc.h"
#include "Misc/CommandLine.h"
#include "Misc/CoreMisc.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"

DEFINE_LOG_CATEGORY(LogGroundTruth);

namespace
{
	// Process-memory only. The token is never written to config, assets or logs.
	constexpr const TCHAR* IonTokenEnvironmentVariable = TEXT("CESIUM_ION_TOKEN");
	// Gitignored file Jake supplies (one line). Lives in Config/Private/, which Unreal does not stage as config.
	constexpr const TCHAR* IonTokenPrivateFile = TEXT("Private/cesium_ion_token.txt");
}

class FGroundTruthModule final : public FDefaultGameModuleImpl
{
public:
	virtual void StartupModule() override
	{
		// Never inject a local credential into assets being serialized by the cooker or another commandlet.
		if (IsRunningCommandlet())
		{
			return;
		}
		if (FParse::Param(FCommandLine::Get(), TEXT("GTForceOffline")))
		{
			UE_LOG(LogGroundTruth, Display, TEXT("Forced offline mode: Cesium ion credential loading is disabled."));
			return;
		}

		FString Token = FPlatformMisc::GetEnvironmentVariable(IonTokenEnvironmentVariable);
		Token.TrimStartAndEndInline();
		if (Token.IsEmpty())
		{
			FFileHelper::LoadFileToString(Token, *FPaths::Combine(FPaths::ProjectConfigDir(), IonTokenPrivateFile));
			Token.TrimStartAndEndInline();
		}
		if (Token.IsEmpty())
		{
			UE_LOG(LogGroundTruth, Warning,
				TEXT("Cesium ion credential unavailable. Set CESIUM_ION_TOKEN or place the token Jake supplies in Config/Private/cesium_ion_token.txt. Streaming from Cesium ion will fail until then."));
			return;
		}

		UCesiumIonServer* Server = UCesiumIonServer::GetDefaultServer();
		if (!Server)
		{
			UE_LOG(LogGroundTruth, Error, TEXT("Cesium ion default server is unavailable."));
			return;
		}
		Server->SetRuntimeIonAccessToken(MoveTemp(Token));
		UE_LOG(LogGroundTruth, Log, TEXT("Cesium ion credential configured in memory; value is not logged or saved."));
	}
};

IMPLEMENT_PRIMARY_GAME_MODULE(FGroundTruthModule, GroundTruth, "GroundTruth");
