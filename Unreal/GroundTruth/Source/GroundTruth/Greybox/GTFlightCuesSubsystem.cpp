#include "Greybox/GTFlightCuesSubsystem.h"

#include "Engine/World.h"
#include "EngineUtils.h"
#include "Greybox/GTFlightCueLogic.h"
#include "Greybox/GTGreyboxPawn.h"
#include "Greybox/GTRadarCueActor.h"
#include "GroundTruth.h"
#include "HAL/FileManager.h"
#include "Misc/CommandLine.h"
#include "Misc/DateTime.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"

bool UGTFlightCuesSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	const UWorld* World = Cast<UWorld>(Outer);
	return Super::ShouldCreateSubsystem(Outer) && World && World->IsGameWorld() && !IsRunningCommandlet();
}

bool UGTFlightCuesSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

TStatId UGTFlightCuesSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UGTFlightCuesSubsystem, STATGROUP_Tickables);
}

void UGTFlightCuesSubsystem::Deinitialize()
{
	if (CueActor) { CueActor->Destroy(); CueActor = nullptr; }
	Pawn.Reset();
	Super::Deinitialize();
}

void UGTFlightCuesSubsystem::FindPawn(float DeltaTime)
{
	if (Pawn.IsValid()) { return; }
	FindTimer -= DeltaTime;
	if (FindTimer > 0.0f) { return; }
	FindTimer = 0.5f;
	UWorld* World = GetWorld();
	if (!World) { return; }
	TActorIterator<AGTGreyboxPawn> It(World);
	if (It) { Pawn = *It; }
}

void UGTFlightCuesSubsystem::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);
	FindPawn(DeltaTime);
	AGTGreyboxPawn* P = Pawn.Get();
	if (!P || !P->HasMission())
	{
		bFlying = false;
		bBeforeRun = false;
		return;
	}
	const FGTFlightRun& Run = P->GetRun();
	bFlying = Run.IsRunning() && (P->IsExternalFlow() ? P->IsFlightActive() : P->GetPhase() == EGTGreyboxPhase::Flying);
	bBeforeRun = !bFlying && !Run.IsFinished() && Run.GetElapsedSeconds() <= 0.0;
	if (!CueActor && GetWorld())
	{
		FActorSpawnParameters Params;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		CueActor = GetWorld()->SpawnActor<AGTRadarCueActor>(AGTRadarCueActor::StaticClass(), FTransform::Identity, Params);
		UE_LOG(LogGroundTruth, Log, TEXT("Cues: in-world radar cue %s (cover line, sight line and radar site marker)."), CueActor ? TEXT("started") : TEXT("FAILED to spawn"));
	}
	UpdateGateEvents();
	UpdateLockState();
	UpdateShots(DeltaTime);
}

void UGTFlightCuesSubsystem::QueueShot(const TCHAR* Why, float DelaySeconds)
{
	if (bShotsOn && ShotCount + PendingShots.Num() < 60) { PendingShots.Add({FString(Why), ShotClock + DelaySeconds}); }
}

void UGTFlightCuesSubsystem::HandleShotGate(int32 StreakNow, int32 GateIndex, int32, bool)
{
	QueueShot(*FString::Printf(TEXT("gate%d_streak%d"), GateIndex + 1, StreakNow), 0.2f);
}

void UGTFlightCuesSubsystem::HandleShotLock(EGTRadarLockState State, float)
{
	QueueShot(*FString::Printf(TEXT("lock%d"), static_cast<int32>(State)), 0.7f);
}

void UGTFlightCuesSubsystem::UpdateShots(float DeltaTime)
{
	if (!bShotsInit)
	{
		bShotsInit = true;
		bShotsOn = FParse::Param(FCommandLine::Get(), TEXT("GTCueShots"));
		float Interval = 0.0f;
		if (FParse::Value(FCommandLine::Get(), TEXT("GTCueShots="), Interval) && Interval >= 0.25f) { ShotInterval = Interval; bShotsOn = true; }
		if (bShotsOn)
		{
			ShotDir = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("GroundTruth"), TEXT("CueShots"), FDateTime::UtcNow().ToString(TEXT("%Y%m%d-%H%M%S"))));
			IFileManager::Get().MakeDirectory(*ShotDir, true);
			UE_LOG(LogGroundTruth, Display, TEXT("Cues: review pictures go to %s (-GTCueShots)"), *ShotDir);
			OnGatePassed.AddDynamic(this, &UGTFlightCuesSubsystem::HandleShotGate);
			OnRadarLockStateChanged.AddDynamic(this, &UGTFlightCuesSubsystem::HandleShotLock);
		}
	}
	if (!bShotsOn) { return; }
	ShotClock += DeltaTime;
	if (!bFlying) { PendingShots.Reset(); NextPeriodic = ShotClock + 2.0f; return; }
	if (ShotClock >= NextPeriodic) { NextPeriodic = ShotClock + ShotInterval; QueueShot(TEXT("periodic"), 0.0f); }
	if (PendingShots.IsEmpty() || FScreenshotRequest::IsScreenshotRequested() || PendingShots[0].Due > ShotClock) { return; }
	const FPendingShot Shot = PendingShots[0];
	PendingShots.RemoveAt(0);
	const AGTGreyboxPawn* P = Pawn.Get();
	if (!P) { return; }
	const FGTFlightRun& Run = P->GetRun();
	++ShotCount;
	const FString File = FString::Printf(TEXT("%02d_t%04.1f_%s_m%+d.png"), ShotCount, Run.GetElapsedSeconds(), *Shot.Why, FMath::RoundToInt(static_cast<float>(Run.GetRadar().HiddenMarginM)));
	FScreenshotRequest::RequestScreenshot(FPaths::Combine(ShotDir, File), true, false);
	UE_LOG(LogGroundTruth, Display, TEXT("Cues: picture %s (gates passed %d, streak %d, lock %d, margin %.1f m)"), *File, Run.GetGateTracker().Passed, Run.GetGateTracker().Streak, static_cast<int32>(LockState), Run.GetRadar().HiddenMarginM);
}

void UGTFlightCuesSubsystem::UpdateGateEvents()
{
	const AGTGreyboxPawn* P = Pawn.Get();
	if (!P) { return; }
	const FGTGateTracker& Tracker = P->GetRun().GetGateTracker();
	std::vector<uint8> Now;
	Now.reserve(Tracker.GetStates().size());
	for (const EGTGateState State : Tracker.GetStates()) { Now.push_back(State == EGTGateState::Passed ? GTCue::kGatePassed : (State == EGTGateState::Missed ? GTCue::kGateMissed : GTCue::kGateOpen)); }
	Streak = Tracker.Streak;
	if (Now.size() != PrevGateStates.size()) { PrevGateStates = Now; return; }
	// A run restart puts every gate back to open: that is a reset, not an event.
	for (size_t I = 0; I < Now.size(); ++I)
	{
		if (PrevGateStates[I] != GTCue::kGateOpen && Now[I] == GTCue::kGateOpen) { PrevGateStates = Now; return; }
	}
	FGTGateEvent Last;
	const bool bHasLast = Tracker.GetLastEvent(Last);
	for (size_t I = 0; I < Now.size(); ++I)
	{
		if (PrevGateStates[I] == GTCue::kGateOpen && Now[I] == GTCue::kGatePassed)
		{
			const bool bThis = bHasLast && Last.Index == static_cast<int>(I) && Last.bPassed;
			OnGatePassed.Broadcast(Tracker.Streak, static_cast<int32>(I), bThis ? Last.Points : 0, bThis && Last.bBullseye);
		}
		else if (PrevGateStates[I] == GTCue::kGateOpen && Now[I] == GTCue::kGateMissed)
		{
			OnGateMissed.Broadcast(static_cast<int32>(I));
		}
	}
	PrevGateStates = Now;
}

void UGTFlightCuesSubsystem::UpdateLockState()
{
	const AGTGreyboxPawn* P = Pawn.Get();
	if (!P) { return; }
	const FGTFlightRun& Run = P->GetRun();
	const FGTExposureTracker& Exposure = Run.GetExposure();
	const FGTRadarSample& Radar = Run.GetRadar();
	GTCue::ELockState State = GTCue::ELockState::Clear;
	if (bFlying || Run.IsFinished())
	{
		State = GTCue::LockStateOf(Radar.bFloorKnown, Radar.bSeen, Exposure.LockTimerSeconds, Exposure.Config.LockSeconds, Exposure.bLocked);
	}
	LockFraction = static_cast<float>(GTCue::LockFraction(Exposure.LockTimerSeconds, Exposure.Config.LockSeconds));
	const EGTRadarLockState NewState = static_cast<EGTRadarLockState>(static_cast<uint8>(State));
	if (NewState != LockState)
	{
		LockState = NewState;
		OnRadarLockStateChanged.Broadcast(LockState, LockFraction);
	}
}
