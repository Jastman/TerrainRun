#include "Audio/GTFlightHapticsSubsystem.h"

#include "Flow/GTFlowDirector.h"
#include "Greybox/GTGreyboxPawn.h"

#include "Engine/World.h"
#include "EngineUtils.h"
#include "HAL/IConsoleManager.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

namespace
{
	// [Gemini GEM-AUDIO] Runtime toggle and overall intensity multiplier for full-flight Xbox controller rumble.
	TAutoConsoleVariable<int32> CVarFlightHaptics(
		TEXT("gt.Haptics.Flight"),
		1,
		TEXT("Full-flight Xbox controller haptics during Fly (1 = on, 0 = off)."));

	TAutoConsoleVariable<float> CVarFlightHapticsScale(
		TEXT("gt.Haptics.Scale"),
		1.f,
		TEXT("Overall intensity multiplier for full-flight haptics, 0..1."));

	constexpr float kMotorFailsafeSeconds = 0.25f;
}

bool UGTFlightHapticsSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	static const bool bDisabled = FParse::Param(FCommandLine::Get(), TEXT("GTNoHaptics"));
	return !bDisabled && Super::ShouldCreateSubsystem(Outer);
}

bool UGTFlightHapticsSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

TStatId UGTFlightHapticsSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UGTFlightHapticsSubsystem, STATGROUP_Tickables);
}

void UGTFlightHapticsSubsystem::Deinitialize()
{
	UWorld* World = GetWorld();
	APlayerController* ActivePC = LastController.IsValid()
		? LastController.Get()
		: (World ? World->GetFirstPlayerController() : nullptr);
	StopAllFeedback(ActivePC);
	ResetFlightState();
	LastController.Reset();
	Director.Reset();
	bHavePrevState = false;
	Super::Deinitialize();
}

void UGTFlightHapticsSubsystem::ApplyMotor(APlayerController* InPC, FDynamicForceFeedbackHandle& InHandle, float InIntensity, bool bIsLarge)
{
	const bool bLeftLarge = bIsLarge;
	const bool bRightLarge = bIsLarge;
	const bool bLeftSmall = !bIsLarge;
	const bool bRightSmall = !bIsLarge;
	const float Clamped = FMath::Clamp(InIntensity, 0.f, 1.f);

	if (Clamped <= 0.01f || !InPC)
	{
		if (InHandle != 0 && InPC)
		{
			InPC->PlayDynamicForceFeedback(0.f, 0.f, bLeftLarge, bLeftSmall, bRightLarge, bRightSmall, EDynamicForceFeedbackAction::Stop, InHandle);
		}
		InHandle = 0;
		return;
	}

	// [Gemini GEM-AUDIO] Refresh tracked handle with short failsafe duration so a frame hitch or exit can never leave motors stuck on.
	if (InHandle != 0)
	{
		InHandle = InPC->PlayDynamicForceFeedback(Clamped, kMotorFailsafeSeconds, bLeftLarge, bLeftSmall, bRightLarge, bRightSmall, EDynamicForceFeedbackAction::Update, InHandle);
	}
	if (InHandle == 0)
	{
		InHandle = InPC->PlayDynamicForceFeedback(Clamped, kMotorFailsafeSeconds, bLeftLarge, bLeftSmall, bRightLarge, bRightSmall, EDynamicForceFeedbackAction::Start, 0);
	}
}

void UGTFlightHapticsSubsystem::StopAllFeedback(APlayerController* InPC)
{
	if (LastController.IsValid() && LastController.Get() != InPC)
	{
		APlayerController* OldPC = LastController.Get();
		ApplyMotor(OldPC, LargeHandle, 0.f, true);
		ApplyMotor(OldPC, SmallHandle, 0.f, false);
	}
	else if (InPC)
	{
		ApplyMotor(InPC, LargeHandle, 0.f, true);
		ApplyMotor(InPC, SmallHandle, 0.f, false);
	}
	LargeHandle = 0;
	SmallHandle = 0;
}

void UGTFlightHapticsSubsystem::ResetFlightState()
{
	bBoostWasActive = false;
	BoostPunchRemaining = 0.f;
	PrevGatesPassed = 0;
	GatePulseRemaining = 0.f;
	GatePulseLarge = 0.f;
	GatePulseSmall = 0.f;
	bPrevImpactWarning = false;
	GpwsTimer = 0.f;
	GpwsPulseRemaining = 0.f;
	GpwsPulseLarge = 0.f;
	GpwsPulseSmall = 0.f;
	bPrevCrashed = false;
	CrashPulseRemaining = 0.f;
}

void UGTFlightHapticsSubsystem::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);

	UWorld* World = GetWorld();
	if (!World) { return; }

	APlayerController* PC = World->GetFirstPlayerController();
	if (LastController.IsValid() && LastController.Get() != PC)
	{
		StopAllFeedback(LastController.Get());
		LastController.Reset();
	}

	if (CVarFlightHaptics.GetValueOnGameThread() == 0 || World->IsPaused() || !PC)
	{
		StopAllFeedback(PC);
		ResetFlightState();
		bHavePrevState = false;
		return;
	}

	if (!Director.IsValid())
	{
		TActorIterator<AGTFlowDirector> It(World);
		if (It) { Director = *It; }
		if (!Director.IsValid())
		{
			StopAllFeedback(PC);
			return;
		}
	}

	const IGTFlowSnapshotSource* SnapshotSource = Director.Get();
	const FGTFlowSnapshot& Snap = SnapshotSource->GetSnapshot();
	const float Dt = FMath::Clamp(static_cast<float>(FApp::GetDeltaTime()), 0.f, 0.1f);
	const float Scale = FMath::Clamp(CVarFlightHapticsScale.GetValueOnGameThread(), 0.f, 1.f);

	// [Gemini GEM-AUDIO] CRITICAL: Immediately stop our own handles and yield on Acquire so GTFlowDirector::UpdateAcqHaptics owns rumble exclusively.
	if (Snap.State == EGTFlowState::Acquire)
	{
		StopAllFeedback(PC);
		ResetFlightState();
		PrevState = Snap.State;
		bHavePrevState = true;
		return;
	}

	if (Snap.State != EGTFlowState::Fly)
	{
		// Allow an active crash slam to finish its brief tail if Debrief entered before 0.38 s elapsed.
		if (Snap.State == EGTFlowState::Debrief && bPrevCrashed && CrashPulseRemaining > 0.f)
		{
			LastController = PC;
			ApplyMotor(PC, LargeHandle, 1.0f * Scale, true);
			ApplyMotor(PC, SmallHandle, 0.8f * Scale, false);
			CrashPulseRemaining = FMath::Max(0.f, CrashPulseRemaining - Dt);
			if (CrashPulseRemaining <= 0.f)
			{
				StopAllFeedback(PC);
				ResetFlightState();
			}
		}
		else
		{
			StopAllFeedback(PC);
			ResetFlightState();
		}
		PrevState = Snap.State;
		bHavePrevState = true;
		return;
	}

	// Entering Fly: capture baseline without spurious edge taps.
	if (!bHavePrevState || PrevState != EGTFlowState::Fly)
	{
		ResetFlightState();
		PrevGatesPassed = Snap.Live.GatesPassed;
		bPrevCrashed = Snap.Live.bCrashed;
	}

	const AGTGreyboxPawn* Pawn = Cast<AGTGreyboxPawn>(PC->GetPawn());
	const FGTLiveFlight& Live = Snap.Live;
	float Large = 0.f;
	float Small = 0.f;

	// 1. Crash Slam: heavy Large 1.0 + Small 0.8 for 0.38 s on crash rising edge; cuts all flight channels.
	if (Live.bCrashed && !bPrevCrashed)
	{
		CrashPulseRemaining = 0.38f;
		BoostPunchRemaining = 0.f;
		GatePulseRemaining = 0.f;
		GpwsPulseRemaining = 0.f;
		bBoostWasActive = false;
	}
	if (CrashPulseRemaining > 0.f)
	{
		Large = FMath::Max(Large, 1.0f);
		Small = FMath::Max(Small, 0.8f);
		CrashPulseRemaining = FMath::Max(0.f, CrashPulseRemaining - Dt);
	}

	if (!Live.bCrashed)
	{
		// 2. Boost Ignition Punch (Large 0.70 / 0.14 s) + continuous subtle burn (Large 0.20 * Boost, Small 0.14 * Boost).
		const float Boost = Pawn
			? FMath::Clamp(Pawn->GetBoostLookAmount(), 0.f, 1.f)
			: (Live.bBoostActive ? 1.f : 0.f);
		if (Boost > 0.15f && !bBoostWasActive)
		{
			bBoostWasActive = true;
			BoostPunchRemaining = 0.14f;
		}
		else if (Boost < 0.05f)
		{
			bBoostWasActive = false;
		}
		Large = FMath::Max(Large, 0.20f * Boost);
		Small = FMath::Max(Small, 0.14f * Boost);
		if (BoostPunchRemaining > 0.f)
		{
			Large = FMath::Max(Large, 0.70f);
			BoostPunchRemaining = FMath::Max(0.f, BoostPunchRemaining - Dt);
		}

		// 3. High-G Bank Buffet: Small motor scales smoothly with load factor (or bank fallback) and speed.
		float LoadG = 1.f;
		const float SpeedFrac = FMath::Clamp(static_cast<float>(Live.SpeedFraction), 0.f, 1.f);
		if (Pawn && Pawn->HasMission() && Pawn->GetRun().IsRunning())
		{
			LoadG = static_cast<float>(Pawn->GetRun().GetLoadFactor());
			if (LoadG <= 1.05f && Pawn->GetRun().GetSpec().IsFixedWing())
			{
				const FGTVec3 BodyUp = Pawn->GetRun().GetModel().Attitude.GetUpVector();
				const float CosBank = FMath::Clamp(static_cast<float>(BodyUp.Z), 0.2f, 1.f);
				LoadG = 1.f / CosBank;
			}
		}
		const float GNorm = FMath::Clamp((LoadG - 2.0f) / 3.5f, 0.f, 1.f);
		Small = FMath::Max(Small, 0.35f * GNorm * (0.4f + 0.6f * SpeedFrac));

		// 4. Gate Pass / Bullseye Punch on gate count increment.
		if (Live.GatesPassed > PrevGatesPassed)
		{
			const bool bStrongGate = Live.bLastGateBullseye || (Live.GateStreak >= 3);
			if (bStrongGate)
			{
				GatePulseLarge = 0.55f;
				GatePulseSmall = 0.75f;
				GatePulseRemaining = 0.12f;
			}
			else
			{
				GatePulseLarge = 0.f;
				GatePulseSmall = 0.45f;
				GatePulseRemaining = 0.08f;
			}
		}
		if (GatePulseRemaining > 0.f)
		{
			Large = FMath::Max(Large, GatePulseLarge);
			Small = FMath::Max(Small, GatePulseSmall);
			GatePulseRemaining = FMath::Max(0.f, GatePulseRemaining - Dt);
		}

		// 5. Terrain Warning GPWS Pulse: rhythmic pulse matching ImpactIntensity (0.45 s -> 0.11 s cadence).
		if (Live.bImpactWarning)
		{
			const float Intensity = FMath::Clamp(static_cast<float>(Live.ImpactIntensity), 0.f, 1.f);
			const float Interval = FMath::Lerp(0.45f, 0.11f, Intensity);
			if (!bPrevImpactWarning || GpwsTimer >= Interval)
			{
				GpwsTimer = 0.f;
				GpwsPulseRemaining = FMath::Min(0.065f, Interval * 0.5f);
				GpwsPulseLarge = FMath::Lerp(0.18f, 0.55f, Intensity);
				GpwsPulseSmall = FMath::Lerp(0.30f, 0.70f, Intensity);
			}
			else
			{
				GpwsTimer += Dt;
			}
			bPrevImpactWarning = true;
		}
		else
		{
			bPrevImpactWarning = false;
			GpwsTimer = 0.f;
		}
		if (GpwsPulseRemaining > 0.f)
		{
			Large = FMath::Max(Large, GpwsPulseLarge);
			Small = FMath::Max(Small, GpwsPulseSmall);
			GpwsPulseRemaining = FMath::Max(0.f, GpwsPulseRemaining - Dt);
		}
	}

	LastController = PC;
	ApplyMotor(PC, LargeHandle, Large * Scale, true);
	ApplyMotor(PC, SmallHandle, Small * Scale, false);

	PrevGatesPassed = Live.GatesPassed;
	bPrevCrashed = Live.bCrashed;
	PrevState = Snap.State;
	bHavePrevState = true;
}
