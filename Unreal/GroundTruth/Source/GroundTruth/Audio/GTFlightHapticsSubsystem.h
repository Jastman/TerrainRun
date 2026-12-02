#pragma once

// [Gemini GEM-AUDIO] Full-flight Xbox controller haptics (boost ignition & burn, high-G bank buffet, gate/bullseye punch,
// GPWS terrain pulse, crash slam). Auto-instantiated UTickableWorldSubsystem guarded by gt.Haptics.Flight = 1.
// Strictly active during EGTFlowState::Fly (and crash tail) and immediately stops/yields on Acquire so it never conflicts
// with AGTFlowDirector::UpdateAcqHaptics.

#include "CoreMinimal.h"
#include "GameFramework/PlayerController.h"
#include "Subsystems/WorldSubsystem.h"
#include "Flow/GTFlowSnapshot.h"
#include "GTFlightHapticsSubsystem.generated.h"

class AGTFlowDirector;

UCLASS()
class GROUNDTRUTH_API UGTFlightHapticsSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void Deinitialize() override;
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;
	virtual bool IsTickableWhenPaused() const override { return true; }

protected:
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;

private:
	void ApplyMotor(APlayerController* InPC, FDynamicForceFeedbackHandle& InHandle, float InIntensity, bool bIsLarge);
	void StopAllFeedback(APlayerController* InPC);
	void ResetFlightState();

	TWeakObjectPtr<AGTFlowDirector> Director;
	TWeakObjectPtr<APlayerController> LastController;
	FDynamicForceFeedbackHandle LargeHandle = 0;
	FDynamicForceFeedbackHandle SmallHandle = 0;

	EGTFlowState PrevState = EGTFlowState::Wall;
	bool bHavePrevState = false;

	bool bBoostWasActive = false;
	float BoostPunchRemaining = 0.f;

	int32 PrevGatesPassed = 0;
	float GatePulseRemaining = 0.f;
	float GatePulseLarge = 0.f;
	float GatePulseSmall = 0.f;

	bool bPrevImpactWarning = false;
	float GpwsTimer = 0.f;
	float GpwsPulseRemaining = 0.f;
	float GpwsPulseLarge = 0.f;
	float GpwsPulseSmall = 0.f;

	bool bPrevCrashed = false;
	float CrashPulseRemaining = 0.f;
};
