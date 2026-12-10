#include "GroundTruth.h"
#include "CesiumIonServer.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "Misc/CommandLine.h"
#include "Misc/CoreMisc.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Framework/Application/IInputProcessor.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/GameUserSettings.h"
#include "Greybox/GTRawInputUnreal.h"
#include "InputCoreTypes.h"
#include "Input/Events.h"
#include "Misc/CoreDelegates.h"
#include "Widgets/SWindow.h"

DEFINE_LOG_CATEGORY(LogGroundTruth);

namespace
{
	// WINDOWS-FIX (see WINDOWS_FIXES.md): the game had no way to change window mode. F11 or Alt+Enter flips between windowed and borderless
	// full screen at any time, on any screen (menus, loading, flight). Handled before the game sees the key, so Alt+Enter does not also confirm.
	void GTToggleWindowMode()
	{
		UGameUserSettings* Settings = GEngine ? GEngine->GetGameUserSettings() : nullptr;
		if (!Settings)
		{
			return;
		}
		EWindowMode::Type Current = Settings->GetFullscreenMode();
		if (GEngine->GameViewport)
		{
			if (const TSharedPtr<SWindow> Window = GEngine->GameViewport->GetWindow())
			{
				Current = Window->GetWindowMode();   // the real mode, which a -windowed / -fullscreen launch flag may differ from the saved setting
			}
		}
		const FIntPoint Desktop = Settings->GetDesktopResolution();
		if (Current == EWindowMode::Windowed)
		{
			Settings->SetFullscreenMode(EWindowMode::WindowedFullscreen);
			Settings->SetScreenResolution(Desktop);
		}
		else
		{
			// A 16:9 window that fits the desktop with room for the title bar and taskbar.
			int32 H = FMath::Max(540, FMath::RoundToInt(Desktop.Y * 0.80f));
			int32 W = H * 16 / 9;
			if (W > Desktop.X * 9 / 10)
			{
				W = Desktop.X * 9 / 10;
				H = W * 9 / 16;
			}
			Settings->SetFullscreenMode(EWindowMode::Windowed);
			Settings->SetScreenResolution(FIntPoint(W, H));
		}
		Settings->ApplyResolutionSettings(false);
		UE_LOG(LogGroundTruth, Display, TEXT("Window mode toggled to %s."), Current == EWindowMode::Windowed ? TEXT("borderless full screen") : TEXT("windowed"));
	}

	class FGTWindowModeKeys final : public IInputProcessor
	{
	public:
		virtual void Tick(const float DeltaTime, FSlateApplication& SlateApp, TSharedRef<ICursor> Cursor) override {}
		virtual bool HandleKeyDownEvent(FSlateApplication& SlateApp, const FKeyEvent& InKeyEvent) override
		{
			const FKey Key = InKeyEvent.GetKey();
			// ARCADE: with the cabinet input profile on, LAlt and Enter are two of the cabinet's buttons (Arcade/GTArcadeKeyMap.h), so only F11 changes the window mode there.
			if (Key == EKeys::F11 || (Key == EKeys::Enter && InKeyEvent.IsAltDown() && !GTArcadeCabinetProfileOn()))
			{
				if (!InKeyEvent.IsRepeat())
				{
					GTToggleWindowMode();
				}
				return true;
			}
			return false;
		}
		virtual const TCHAR* GetDebugName() const override { return TEXT("GTWindowModeKeys"); }
	};

	TSharedPtr<FGTWindowModeKeys> GWindowModeKeys;
	FDelegateHandle GWindowModeKeysHook;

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
		// Slate does not exist yet this early in a packaged start, so register the F11 / Alt+Enter window-mode keys once the engine is up.
		// [Gemini GEM-OPS] Guard with !GIsEditor so we don't hijack Unreal Editor's F11 shortcut.
		if (!GIsEditor && FApp::CanEverRender())
		{
			GWindowModeKeysHook = FCoreDelegates::OnPostEngineInit.AddLambda([]()
			{
				if (FSlateApplication::IsInitialized() && !GWindowModeKeys.IsValid())
				{
					GWindowModeKeys = MakeShared<FGTWindowModeKeys>();
					FSlateApplication::Get().RegisterInputPreProcessor(GWindowModeKeys);
				}
			});
		}
		if (FParse::Param(FCommandLine::Get(), TEXT("GTForceOffline")))
		{
			UE_LOG(LogGroundTruth, Display, TEXT("Forced offline mode: Cesium ion credential loading is disabled."));
			return;
		}

		FString Token = FPlatformMisc::GetEnvironmentVariable(IonTokenEnvironmentVariable);
		Token.TrimStartAndEndInline();
		const TCHAR* TokenSource = TEXT("environment variable CESIUM_ION_TOKEN");
		if (Token.IsEmpty())
		{
			const FString PrivatePath = FPaths::Combine(FPaths::ProjectConfigDir(), IonTokenPrivateFile);
			const bool bFileExists = IFileManager::Get().FileExists(*PrivatePath);
			FFileHelper::LoadFileToString(Token, *PrivatePath);
			Token.TrimStartAndEndInline();
			TokenSource = TEXT("Config/Private/cesium_ion_token.txt");
			// One non-secret line saying where the lookup ended (never the value): the first thing to read when terrain does not stream.
			if (Token.IsEmpty())
			{
				UE_LOG(LogGroundTruth, Warning, TEXT("Cesium ion token: NOT FOUND (CESIUM_ION_TOKEN is unset; %s is %s)."), *PrivatePath, bFileExists ? TEXT("present but empty") : TEXT("missing"));
			}
		}
		if (!Token.IsEmpty())
		{
			UE_LOG(LogGroundTruth, Display, TEXT("Cesium ion token: found in %s (value not logged)."), TokenSource);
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

	virtual void ShutdownModule() override
	{
		FCoreDelegates::OnPostEngineInit.Remove(GWindowModeKeysHook);
		if (GWindowModeKeys.IsValid() && FSlateApplication::IsInitialized())
		{
			FSlateApplication::Get().UnregisterInputPreProcessor(GWindowModeKeys);
		}
		GWindowModeKeys.Reset();
	}
};

IMPLEMENT_PRIMARY_GAME_MODULE(FGroundTruthModule, GroundTruth, "GroundTruth");
