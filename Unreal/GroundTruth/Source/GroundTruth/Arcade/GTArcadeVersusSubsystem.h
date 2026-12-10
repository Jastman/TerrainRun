#pragma once

// TERRAIN RUN ARCADE: Versus Battle in the engine (Docs/GroundTruth/ARCADE_VERSUS.md). The rules are Arcade/GTArcadeVersus.h (engine-free, tested). This subsystem is only the glue:
// pilot 1 is the ordinary aircraft pawn (steered by cabinet side 0); pilot 2 is a second FGTFlightRun of the same mission, steered by side 1 and drawn as an aircraft beside it.
// Each frame it feeds both runs' gate events to the rules, fills GTArcade::Versus::StatusRef() for the HUD, and closes the round when both pilots are done.

#include <string>
#include <vector>

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"

#include "Arcade/GTArcadeVersus.h"
#include "Flight/GTFlightRun.h"
#include "Flow/GTInputLayer.h"

#include "GTArcadeVersusSubsystem.generated.h"

class AActor;
class AGTFlowDirector;
class AGTGreyboxPawn;
class UGTAircraftVisualComponent;

UCLASS()
class GROUNDTRUTH_API UGTArcadeVersusSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void Deinitialize() override;
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;

protected:
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;

private:
	void FindActors(float DeltaTime);
	void BeginRound(AGTGreyboxPawn& P);
	void AdvanceRival(float Dt);
	void ReadGates(int Who, const FGTFlightRun& Run);
	void EndRound();
	void UpdateRivalVisual(AGTGreyboxPawn* P, bool bWanted);
	void EnsureRivalActor(AGTGreyboxPawn& P);
	void FillStatus(bool bActive);

	TWeakObjectPtr<AGTGreyboxPawn> Pawn;
	TWeakObjectPtr<AGTFlowDirector> Director;
	UPROPERTY(Transient)
	TObjectPtr<AActor> RivalActor;
	UPROPERTY(Transient)
	TObjectPtr<UGTAircraftVisualComponent> RivalVisual;

	FGTFlightRun Rival;
	FGTFlightInputMapper RivalMapper;
	GTArcade::Versus::FMatch Match;
	std::vector<GTArcade::Versus::FPickup> Pickups;
	GTArcade::Versus::FPickupTracker PickupTracker;
	FGTVec3 PrevPos[2];
	bool bHavePrev = false;
	bool bTracking = false;       // a round is being flown
	bool bMatchLive = false;
	bool bRivalStarted = false;
	bool bRoundClosed = false;
	double GraceSeconds = 0.0;    // time since pilot 1 finished while pilot 2 still flies
	uint64 LastTickIndex = 0;
	std::string MatchMission;
	int MatchAircraft = -1;
	float FindTimer = 0.0f;
	double ToastAgeS = 99.0;
	int ToastBy = -1;
	int ToastKind = -1;
	bool bRivalDrawn = false;
};
