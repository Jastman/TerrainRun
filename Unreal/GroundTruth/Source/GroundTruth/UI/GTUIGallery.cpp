#include "UI/GTUIGallery.h"

#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "GroundTruth.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "Misc/CommandLine.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "UI/GTUIFonts.h"
#include "UI/GTUIHost.h"
#include "UnrealClient.h"

namespace
{
	constexpr int32 GTUIGalleryShowFrames = 4;       // frames a new sample stays up before the picture is requested
	constexpr int32 GTUIGalleryCooldownFrames = 3;   // the capture costs the next frame a few hundred ms
	constexpr int32 GTUIGalleryWaitCap = 240;        // frames to wait for the screenshot to be taken before moving on
}

bool FGTUIGallery::IsRequested()
{
	return FParse::Param(FCommandLine::Get(), TEXT("GTUIGallery"));
}

FGTUIGallery::FOptions FGTUIGallery::OptionsFromCommandLine()
{
	FOptions O;
	const TCHAR* Cmd = FCommandLine::Get();
	O.bQuitWhenDone = FParse::Param(Cmd, TEXT("GTUIGalleryQuit"));
	O.bShots = !FParse::Param(Cmd, TEXT("GTUIGalleryNoShots"));
	FParse::Value(Cmd, TEXT("GTUIGalleryOnly="), O.Only);
	FString Exclude;
	if (FParse::Value(Cmd, TEXT("GTUIGalleryExclude="), Exclude)) { Exclude.ParseIntoArray(O.Exclude, TEXT(","), true); }
	float Hold = 3.0f;
	if (FParse::Value(Cmd, TEXT("GTUIGalleryHold="), Hold)) { O.HoldSeconds = FMath::Clamp(Hold, 0.5f, 60.0f); }
	return O;
}

void FGTUIGallery::Start(const FOptions& InOptions)
{
	Options = InOptions;
	Frames.Reset();
	Written.Reset();
	for (GTUI::FGalleryFrame& F : GTUI::BuildGalleryFrames())
	{
		const FString Name(UTF8_TO_TCHAR(F.Name.c_str()));
		bool bSkip = !(Options.Only.IsEmpty() || Name.Contains(Options.Only));
		for (const FString& X : Options.Exclude) { if (Name.Contains(X)) { bSkip = true; } }
		if (bSkip)
		{
			UE_LOG(LogGroundTruth, Display, TEXT("GTUIGALLERY skipping frame %s"), *Name);
			continue;
		}
		Frames.Add(MoveTemp(F));
	}
	Index = 0;
	FrameCounter = 0;
	PhaseSeconds = 0.0f;
	const FString Stamp = FDateTime::Now().ToString(TEXT("%Y%m%d_%H%M%S"));
	OutputDir = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("GroundTruth"), TEXT("UIGallery"), Stamp));
	if (Options.bShots)
	{
		IFileManager::Get().MakeDirectory(*OutputDir, true);
	}
	UE_LOG(LogGroundTruth, Display, TEXT("GTUIGALLERY start: %d frames, pictures %s, output %s"), Frames.Num(), Options.bShots ? TEXT("on") : TEXT("off"), *OutputDir);
	Phase = Frames.IsEmpty() ? EPhase::Idle : EPhase::Apply;
}

void FGTUIGallery::ApplyFrame(FGTUIHost& Host)
{
	const GTUI::FGalleryFrame& F = Frames[Index];
	Host.SetStaticFrame(F.Snapshot, F.Extras, true, F.SettleSeconds);
	FrameCounter = GTUIGalleryShowFrames;
	PhaseSeconds = 0.0f;
	UE_LOG(LogGroundTruth, Display, TEXT("GTUIGALLERY frame %d of %d: %s"), Index + 1, Frames.Num(), UTF8_TO_TCHAR(F.Name.c_str()));
	Phase = EPhase::Showing;
	if (GLog) { GLog->Flush(); }   // if painting this frame crashes, the log still names it
}

bool FGTUIGallery::Tick(float DeltaSeconds, FGTUIHost& Host)
{
	PhaseSeconds += DeltaSeconds;
	switch (Phase)
	{
	case EPhase::Idle:
		return false;
	case EPhase::Apply:
		ApplyFrame(Host);
		return true;
	case EPhase::Showing:
		if (--FrameCounter > 0) { return true; }
		if (Options.bShots)
		{
			const FString File = FPaths::Combine(OutputDir, UTF8_TO_TCHAR(Frames[Index].Name.c_str())) + TEXT(".png");
			FScreenshotRequest::RequestScreenshot(File, true, false);
			Written.Add(File);
			WriteManifest(false);
			UE_LOG(LogGroundTruth, Display, TEXT("GTUIGALLERY screenshot requested: %s"), *File);
			PhaseSeconds = 0.0f;
			FrameCounter = 0;
			Phase = EPhase::WaitSaved;
		}
		else
		{
			PhaseSeconds = 0.0f;
			Phase = EPhase::Cycling;
		}
		return true;
	case EPhase::WaitSaved:
		++FrameCounter;
		if ((!FScreenshotRequest::IsScreenshotRequested() && FrameCounter >= 2) || FrameCounter > GTUIGalleryWaitCap)
		{
			if (FrameCounter > GTUIGalleryWaitCap)
			{
				UE_LOG(LogGroundTruth, Warning, TEXT("GTUIGALLERY the screenshot was not taken within %d frames; moving on."), GTUIGalleryWaitCap);
			}
			FrameCounter = GTUIGalleryCooldownFrames;
			Phase = EPhase::Cooldown;
		}
		return true;
	case EPhase::Cooldown:
		if (--FrameCounter > 0) { return true; }
		++Index;
		if (Index >= Frames.Num())
		{
			Finish(Host);
			return Phase != EPhase::Idle;
		}
		Phase = EPhase::Apply;
		return true;
	case EPhase::Cycling:
		if (PhaseSeconds >= Options.HoldSeconds)
		{
			Index = (Index + 1) % Frames.Num();
			Phase = EPhase::Apply;
		}
		return true;
	}
	return true;
}

void FGTUIGallery::WriteManifest(bool bDone) const
{
	if (!Options.bShots) { return; }
	FIntPoint Size(0, 0);
	if (GEngine && GEngine->GameViewport && GEngine->GameViewport->Viewport)
	{
		Size = GEngine->GameViewport->Viewport->GetSizeXY();
	}
	FString Json = TEXT("{\n");
	Json += TEXT("  \"schema\": \"groundtruth.ui_gallery/1\",\n");
	Json += TEXT("  \"note\": \"Every picture is SAMPLE DATA from UI/GTUIGallerySamples; nothing in it is a real result.\",\n");
	Json += FString::Printf(TEXT("  \"complete\": %s,\n"), bDone ? TEXT("true") : TEXT("false"));
	Json += FString::Printf(TEXT("  \"viewport_px\": [%d, %d],\n"), Size.X, Size.Y);
	Json += FString::Printf(TEXT("  \"fonts\": \"%s\",\n"), *FGTUIFonts::Get().Describe().Replace(TEXT("\n"), TEXT("; ")).Replace(TEXT("\""), TEXT("'")));
	Json += TEXT("  \"frames_requested\": [\n");
	for (int32 I = 0; I < Written.Num(); ++I)
	{
		Json += FString::Printf(TEXT("    \"%s\"%s\n"), *FPaths::GetCleanFilename(Written[I]), I + 1 < Written.Num() ? TEXT(",") : TEXT(""));
	}
	Json += TEXT("  ]\n}\n");
	FFileHelper::SaveStringToFile(Json, *FPaths::Combine(OutputDir, TEXT("manifest.json")));
}

void FGTUIGallery::Finish(FGTUIHost& Host)
{
	WriteManifest(true);
	UE_LOG(LogGroundTruth, Display, TEXT("GTUIGALLERY done: %d pictures in %s"), Written.Num(), *OutputDir);
	if (Options.bQuitWhenDone)
	{
		UE_LOG(LogGroundTruth, Display, TEXT("GTUIGALLERY quitting (-GTUIGalleryQuit)."));
		FPlatformMisc::RequestExit(false);
		Phase = EPhase::Idle;
		return;
	}
	// Keep cycling so a person can look at it (no more pictures).
	Options.bShots = false;
	Index = 0;
	PhaseSeconds = 0.0f;
	Phase = EPhase::Apply;
	(void)Host;
}
