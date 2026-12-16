#include "Arcade/GTArcadeStatusSubsystem.h"

#include "Arcade/GTArcadeStatus.h"
#include "CoreGlobals.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Flow/GTFlowDirector.h"
#include "Framework/Application/IInputProcessor.h"
#include "Framework/Application/SlateApplication.h"
#include "GroundTruth.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Input/Events.h"
#include "Misc/CommandLine.h"
#include "Misc/CoreMisc.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "UObject/NameTypes.h"

namespace
{
	/** Sees every key, button, stick and pointer event before the game does, and only counts them (GTArcade::FActivityTally). It never consumes one. */
	class FGTArcadeActivityProcessor : public IInputProcessor
	{
	public:
		virtual void Tick(const float DeltaTime, FSlateApplication& SlateApp, TSharedRef<ICursor> Cursor) override {}
		virtual bool HandleKeyDownEvent(FSlateApplication& SlateApp, const FKeyEvent& InKeyEvent) override { Tally.Press(InKeyEvent.IsRepeat()); return false; }
		virtual bool HandleAnalogInputEvent(FSlateApplication& SlateApp, const FAnalogInputEvent& InAnalogInputEvent) override { Tally.Analog(InAnalogInputEvent.GetAnalogValue()); return false; }
		virtual bool HandleMouseMoveEvent(FSlateApplication& SlateApp, const FPointerEvent& MouseEvent) override { Tally.Pointer(MouseEvent.GetCursorDelta().X, MouseEvent.GetCursorDelta().Y); return false; }
		virtual bool HandleMouseButtonDownEvent(FSlateApplication& SlateApp, const FPointerEvent& MouseEvent) override { Tally.Press(); return false; }
		virtual bool HandleMouseButtonDoubleClickEvent(FSlateApplication& SlateApp, const FPointerEvent& MouseEvent) override { Tally.Press(); return false; }
		virtual bool HandleMouseWheelOrGestureEvent(FSlateApplication& SlateApp, const FPointerEvent& InWheelEvent, const FPointerEvent* InGestureEvent) override { Tally.Press(); return false; }
		virtual const TCHAR* GetDebugName() const override { return TEXT("GTArcadeActivity"); }

		GTArcade::FActivityTally Tally;
	};
}

struct UGTArcadeStatusSubsystem::FState
{
	GTArcade::FStatusBeacon Beacon;
	TSharedPtr<FGTArcadeActivityProcessor> Processor;
	TWeakObjectPtr<AGTFlowDirector> Director;
	double NextDirectorSearchSeconds = 0.0;
	FString StatusPath;
	FString StatusTmpPath;
	FString FlagPath;
	double RetryWriteSeconds = 0.0;   // > 0: the last status write did not get through; try again at this time
	bool bExitRequested = false;
	bool bExitWritten = false;
	double FNameMb = 0.0;                 // last measured size of the engine's FName string table
	double NextFNameSampleSeconds = 0.0;
	double NextFNameDumpSeconds = 0.0;
	int32 FNameBaseline = -1;
	bool bRestartNeeded = false;
};

bool UGTArcadeStatusSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	// Opt-in: only the arcade launcher passes -GTArcadeStatus, so tool runs, captures and the editor are untouched.
	return Super::ShouldCreateSubsystem(Outer) && !IsRunningCommandlet() && !IsRunningDedicatedServer() && FParse::Param(FCommandLine::Get(), TEXT("GTArcadeStatus"));
}

void UGTArcadeStatusSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	State = MakeShared<FState>();
	const FString SavedDir = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir());
	IFileManager::Get().MakeDirectory(*SavedDir, true);
	State->StatusPath = FPaths::Combine(SavedDir, UTF8_TO_TCHAR(GTArcade::kStatusFileName));
	State->StatusTmpPath = State->StatusPath + TEXT(".tmp");
	State->FlagPath = FPaths::Combine(SavedDir, UTF8_TO_TCHAR(GTArcade::kQuitFlagFileName));
	// A flag left by an earlier run (a launcher that died after writing it) must not close this one.
	if (IFileManager::Get().FileExists(*State->FlagPath))
	{
		IFileManager::Get().Delete(*State->FlagPath, false, true, true);
		UE_LOG(LogGroundTruth, Display, TEXT("GTARCADE status: removed a quit flag left over from an earlier run."));
	}
	double Floor = GTArcade::kQuitMinIdleFloorSeconds;
	if (FParse::Value(FCommandLine::Get(), TEXT("GTArcadeQuitFloor="), Floor))
	{
		State->Beacon.QuitFloorSeconds = FMath::Max(0.0, Floor);
		UE_LOG(LogGroundTruth, Warning, TEXT("GTARCADE status: the quit idle floor is %.0f s instead of %.0f s (-GTArcadeQuitFloor, tests only)."), State->Beacon.QuitFloorSeconds, GTArcade::kQuitMinIdleFloorSeconds);
	}
	if (FSlateApplication::IsInitialized())
	{
		State->Processor = MakeShared<FGTArcadeActivityProcessor>();
		// The Engine group runs before the game groups: the staff key-log screen (a PreGame processor) consumes every event while it is up, and a touch must count here even then.
		FSlateApplication::Get().RegisterInputPreProcessor(State->Processor, EInputPreProcessorType::Engine);
	}
	TickHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateUObject(this, &UGTArcadeStatusSubsystem::TickBeacon), 0.0f);
	UE_LOG(LogGroundTruth, Display, TEXT("GTARCADE status beacon on: %s every %.0f s; quit flag %s, read only while nobody is playing, honoured only on the Wall (input counting %s)."),
		*State->StatusPath, GTArcade::kStatusWriteSeconds, UTF8_TO_TCHAR(GTArcade::kQuitFlagFileName), State->Processor.IsValid() ? TEXT("on") : TEXT("off: no Slate application"));
}

void UGTArcadeStatusSubsystem::Deinitialize()
{
	FTSTicker::RemoveTicker(TickHandle);
	TickHandle.Reset();
	if (State.IsValid())
	{
		if (State->Processor.IsValid() && FSlateApplication::IsInitialized()) { FSlateApplication::Get().UnregisterInputPreProcessor(State->Processor); }
		if (!State->bExitWritten) { WriteStatus(true); }   // an orderly exit by any road (the staff chord, Alt+F4): the launcher can tell it from a crash
		State.Reset();
	}
	Super::Deinitialize();
}

bool UGTArcadeStatusSubsystem::WriteStatus(bool bExiting)
{
	FState& S = *State;
	const long long Pid = static_cast<long long>(FPlatformProcess::GetCurrentProcessId());
	const long long NowUnix = static_cast<long long>(FDateTime::UtcNow().ToUnixTimestamp());
	GTArcade::FStatus Status = bExiting ? S.Beacon.MakeExitStatus(Pid, NowUnix) : S.Beacon.MakeStatus(Pid, NowUnix);
	Status.FNameMb = S.FNameMb;
	Status.bRestartNeeded = S.bRestartNeeded;
	const FString Json = UTF8_TO_TCHAR(GTArcade::FormatStatusJson(Status).c_str());
	// A whole-file replace, so a reader never sees half a file (for an instant it may see none, and then simply reads again). The replace fails while another process has
	// the file open without sharing it for delete (measured on this PC, 2026-12-07). An ordinary write is then left to the caller, which tries again a quarter of a second
	// later: the game thread never waits for a reader. The LAST file of an exit is tried here for up to a second, because the launcher reads from it why the game left.
	const int32 Tries = bExiting ? 50 : 1;
	bool bDone = false;
	for (int32 Try = 0; Try < Tries && !bDone; ++Try)
	{
		if (Try > 0) { FPlatformProcess::Sleep(0.02f); }
		bDone = FFileHelper::SaveStringToFile(Json, *S.StatusTmpPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM)
			&& IFileManager::Get().Move(*S.StatusPath, *S.StatusTmpPath, true, true, false, true);
	}
	if (bExiting)
	{
		S.bExitWritten = true;
		if (!bDone) { UE_LOG(LogGroundTruth, Warning, TEXT("GTARCADE status: the last status file could not be written (%s is held open by another process)."), *S.StatusPath); }
	}
	return bDone;
}

void UGTArcadeStatusSubsystem::ReadQuitFlag()
{
	FState& S = *State;
	FString Text;
	if (!FFileHelper::LoadFileToString(Text, *S.FlagPath)) { return; }   // the launcher is still writing it: look again in a second
	const long long NowUnix = static_cast<long long>(FDateTime::UtcNow().ToUnixTimestamp());
	const GTArcade::EQuitDecision Decision = S.Beacon.OnQuitFlag(std::string(TCHAR_TO_UTF8(*Text)), NowUnix);
	IFileManager::Get().Delete(*S.FlagPath, false, true, true);   // answered either way; the answer is in the next status file
	UE_LOG(LogGroundTruth, Display, TEXT("GTARCADE quit request: %s (untouched for %.0f s, on the Wall %d, attract flight %d)%s"), UTF8_TO_TCHAR(GTArcade::QuitDecisionName(Decision)),
		S.Beacon.IdleSeconds(), S.Beacon.IsOnWall() ? 1 : 0, S.Beacon.IsAttract() ? 1 : 0,
		Decision == GTArcade::EQuitDecision::Accept ? TEXT("; the game leaves the next time it is on the Wall, unless somebody touches it first") : TEXT(""));
}

bool UGTArcadeStatusSubsystem::TickBeacon(float DeltaSeconds)
{
	if (!State.IsValid()) { return false; }
	FState& S = *State;
	if (S.bExitRequested) { return true; }   // the last status is written; the engine is on its way out
	const double Now = FPlatformTime::Seconds();
	if (!S.Director.IsValid() && Now >= S.NextDirectorSearchSeconds)
	{
		S.NextDirectorSearchSeconds = Now + 1.0;
		const UGameInstance* Instance = GetGameInstance();
		UWorld* World = Instance ? Instance->GetWorld() : nullptr;
		if (World)
		{
			for (TActorIterator<AGTFlowDirector> It(World); It; ++It) { S.Director = *It; break; }
		}
	}
	// 2026-12-15: the FName table is never freed; an 8 h Wall run died of "FName overflow, allocated 1024MB". Measure it every 30 s (GTSTATS line), and past 600 MB leave
	// in an orderly way while nobody is playing, so the launcher starts a fresh process (the status file says restart_needed).
	if (Now >= S.NextFNameSampleSeconds)
	{
		S.NextFNameSampleSeconds = Now + 30.0;
		S.FNameMb = static_cast<double>(FName::GetNameEntryMemorySize()) / (1024.0 * 1024.0);
		UE_LOG(LogGroundTruth, Display, TEXT("GTSTATS fnames=%d mb=%.1f state=%s"), FName::GetNumAnsiNames() + FName::GetNumWideNames(), S.FNameMb, S.Director.IsValid() ? UTF8_TO_TCHAR(GTFlowStateName(S.Director->GetSnapshot().State)) : TEXT("none"));
	}
	if (FParse::Param(FCommandLine::Get(), TEXT("GTFNameDump")) && Now >= S.NextFNameDumpSeconds)   // a check: which names were added last (the table is in creation order)
	{
		S.NextFNameDumpSeconds = Now + 120.0;
		const TArray<const FNameEntry*> Entries = FName::DebugDump();
		if (S.FNameBaseline < 0) { S.FNameBaseline = Entries.Num(); }
		else
		{
			// What was added since the first sample, with the digits folded to '#': the top patterns are the culprits.
			TMap<FString, int32> Patterns;
			for (int32 I = S.FNameBaseline; I < Entries.Num(); ++I)
			{
				FString N = Entries[I]->GetPlainNameString().Left(70);
				for (TCHAR& C : N) { if (FChar::IsDigit(C)) { C = TEXT('#'); } }
				Patterns.FindOrAdd(N) += 1;
			}
			int32 Samples = 0;
			for (int32 I = Entries.Num() - 1; I >= S.FNameBaseline && Samples < 6; --I)
			{
				const FString Full = Entries[I]->GetPlainNameString();
				if (Full.StartsWith(TEXT("/Game/"))) { UE_LOG(LogGroundTruth, Display, TEXT("GTFNAMEFULL %d %s"), I, *Full.Right(200)); ++Samples; }
			}
			Patterns.ValueSort([](int32 A, int32 B) { return A > B; });
			int32 Shown = 0;
			for (const TPair<FString, int32>& P : Patterns) { UE_LOG(LogGroundTruth, Display, TEXT("GTFNAMEPAT added=%d of %d: %6d  %s"), Entries.Num() - S.FNameBaseline, Patterns.Num(), P.Value, *P.Key); if (++Shown >= 12) { break; } }
		}
	}
	GTArcade::FStatusBeacon::FIn In;
	In.NowSeconds = Now;
	In.bInputActivity = S.Processor.IsValid() && S.Processor->Tally.Consume(Now);
	if (const AGTFlowDirector* Director = S.Director.Get())
	{
		const FGTFlowSnapshot& Snapshot = Director->GetSnapshot();
		In.bHaveFlow = true;
		In.State = GTFlowStateName(Snapshot.State);
		In.bOnWall = Snapshot.State == EGTFlowState::Wall;
		In.bAttract = Snapshot.bAttractDemo;
		In.bLoading = Snapshot.Loading.bActive;
	}
	const bool bWasArmed = S.Beacon.IsArmed();
	const GTArcade::FStatusBeacon::FOut Out = S.Beacon.Tick(In);
	static const double RestartMb = []() { double V = 600.0; FParse::Value(FCommandLine::Get(), TEXT("GTFNameRestartMb="), V); return V; }();   // -GTFNameRestartMb=<mb>: tests only
	if (S.FNameMb > RestartMb && S.Beacon.IsUnattended() && !S.bExitRequested)
	{
		S.bRestartNeeded = true;
		S.bExitRequested = true;
		WriteStatus(true);
		UE_LOG(LogGroundTruth, Warning, TEXT("GTARCADE restart needed: the FName table is %.0f MB (the engine stops at 1024 MB); leaving in an orderly way so the launcher can restart the game."), S.FNameMb);
		FPlatformMisc::RequestExit(false, TEXT("GTArcadeFNameRestart"));
		return true;
	}
	if (Out.bExitNow)
	{
		S.bExitRequested = true;
		WriteStatus(true);
		UE_LOG(LogGroundTruth, Display, TEXT("GTARCADE quit request honoured on the Wall (untouched for %.0f s): leaving so the launcher can update."), S.Beacon.IdleSeconds());
		FPlatformMisc::RequestExit(false, TEXT("GTArcadeStatus"));   // the engine's orderly exit path, never a kill
		return true;
	}
	if (bWasArmed && !S.Beacon.IsArmed())
	{
		UE_LOG(LogGroundTruth, Display, TEXT("GTARCADE quit request dropped: %s."), UTF8_TO_TCHAR(S.Beacon.GetLastQuit().c_str()));
	}
	if (Out.bPollQuitFlag && IFileManager::Get().FileExists(*S.FlagPath)) { ReadQuitFlag(); }
	if (Out.bWriteStatus || (S.RetryWriteSeconds > 0.0 && Now >= S.RetryWriteSeconds))
	{
		S.RetryWriteSeconds = WriteStatus(false) ? 0.0 : Now + 0.25;   // a status a reader kept out is not left 10 s stale
	}
	return true;
}
