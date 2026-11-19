#pragma once

// Flight cues hub (2026-11-10, gt-hud). One world subsystem that watches the greybox pawn's run and does two jobs:
//  1. It owns the in-world radar cue (AGTRadarCueActor: the local radar-floor patch near the aircraft and the radar beacon) and spawns it once the pawn has a
//     mission, so no other file needs a line for it.
//  2. It raises the two EVENTS another agent hooks sound and haptics onto. Nothing here makes audio.
//        UGTFlightCuesSubsystem* Cues = GetWorld()->GetSubsystem<UGTFlightCuesSubsystem>();
//        Cues->OnGatePassed.AddDynamic(this, &UMyAudio::HandleGatePassed);                 // (Streak, GateIndex, Points, bBullseye): streak AFTER this pass
//        Cues->OnRadarLockStateChanged.AddDynamic(this, &UMyAudio::HandleLock);            // (State, LockFraction)
//     Streak tiers for escalating a sound: GTCue::StreakTier(Streak) (Greybox/GTFlightCueLogic.h): 0 below two, 1 at 2, 2 at 3 and 4, 3 at 5 or more.
//     OnGateMissed(GateIndex) is raised too. All events are raised from the game thread once per frame at most per change; none fires outside a run.
// Radar lock states (EGTRadarLockState, the same as GTCue::ELockState): Clear, Seen (above the floor, the lock timer is rising), Fading (hidden again but
// the timer has not emptied), Locked (the timer reached its limit; the run ends). Everything about the radar is fictional and illustrative.

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"

#include <vector>

#include "GTFlightCuesSubsystem.generated.h"

class AGTGreyboxPawn;
class AGTRadarCueActor;

UENUM(BlueprintType)
enum class EGTRadarLockState : uint8
{
	Clear,
	Seen,
	Fading,
	Locked
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE_FourParams(FGTOnGatePassed, int32, Streak, int32, GateIndex, int32, Points, bool, bBullseye);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FGTOnGateMissed, int32, GateIndex);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FGTOnRadarLockStateChanged, EGTRadarLockState, State, float, LockFraction);

UCLASS()
class GROUNDTRUTH_API UGTFlightCuesSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void Deinitialize() override;
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;

	/** A gate was passed: Streak is the number of gates passed in a row after this one (use GTCue::StreakTier to pick a step). */
	UPROPERTY(BlueprintAssignable, Category = "GroundTruth|Cues")
	FGTOnGatePassed OnGatePassed;
	UPROPERTY(BlueprintAssignable, Category = "GroundTruth|Cues")
	FGTOnGateMissed OnGateMissed;
	/** The radar lock state changed (Clear, Seen, Fading, Locked). LockFraction is the lock timer as 0..1 of its limit at that moment. */
	UPROPERTY(BlueprintAssignable, Category = "GroundTruth|Cues")
	FGTOnRadarLockStateChanged OnRadarLockStateChanged;

	UFUNCTION(BlueprintPure, Category = "GroundTruth|Cues")
	EGTRadarLockState GetLockState() const { return LockState; }
	/** Lock timer as 0..1 of its limit, every frame (for a rising tone). */
	UFUNCTION(BlueprintPure, Category = "GroundTruth|Cues")
	float GetLockFraction() const { return LockFraction; }
	UFUNCTION(BlueprintPure, Category = "GroundTruth|Cues")
	int32 GetGateStreak() const { return Streak; }

	/** True while the aircraft is flying a run (not in the Brief, Scan or Debrief). */
	bool IsFlying() const { return bFlying; }
	/** True before a run has started on the loaded mission (the Drop and the Brief): the aircraft sits at its start. */
	bool IsBeforeRun() const { return bBeforeRun; }
	AGTGreyboxPawn* GetPawn() const { return Pawn.Get(); }

protected:
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;

private:
	void FindPawn(float DeltaTime);
	void UpdateGateEvents();
	void UpdateLockState();
	void UpdateShots(float DeltaTime);
	UFUNCTION()
	void HandleShotGate(int32 StreakNow, int32 GateIndex, int32 Points, bool bBullseye);
	UFUNCTION()
	void HandleShotLock(EGTRadarLockState State, float Fraction);
	void QueueShot(const TCHAR* Why, float DelaySeconds);

	TWeakObjectPtr<AGTGreyboxPawn> Pawn;
	UPROPERTY(Transient)
	TObjectPtr<AGTRadarCueActor> CueActor;
	float FindTimer = 0.0f;
	bool bFlying = false;
	bool bBeforeRun = false;
	EGTRadarLockState LockState = EGTRadarLockState::Clear;
	float LockFraction = 0.0f;
	int32 Streak = 0;
	std::vector<uint8> PrevGateStates;

	// Review pictures (-GTCueShots): while flying, a picture every few seconds and after each gate pass or change of lock state, into
	// Saved/GroundTruth/CueShots/<stamp>/. For the author's own checking of the cues; nothing in the booth uses it.
	bool bShotsOn = false;
	bool bShotsInit = false;
	FString ShotDir;
	float ShotClock = 0.0f;
	float NextPeriodic = 2.0f;
	float ShotInterval = 2.5f;
	int32 ShotCount = 0;
	struct FPendingShot { FString Why; float Due; };
	TArray<FPendingShot> PendingShots;
};
