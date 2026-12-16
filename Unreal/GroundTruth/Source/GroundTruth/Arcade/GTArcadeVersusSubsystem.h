#pragma once

// TERRAIN RUN ARCADE: Versus Battle in the engine (Docs/GroundTruth/ARCADE_VERSUS.md). The rules are Arcade/GTArcadeVersus.h (engine-free, tested). This subsystem is only the glue:
// pilot 1 is the ordinary aircraft pawn (steered by cabinet side 0); pilot 2 is a second FGTFlightRun of the same mission, steered by side 1 and drawn as an aircraft beside it.
// Each frame it feeds both runs' gate events to the rules, fills GTArcade::Versus::StatusRef() for the HUD, and closes the round when both pilots are done.

#include <string>
#include <vector>

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"

#include "Arcade/GTArcadeVersus.h"
#include "Cameras/GTChaseCamera.h"
#include "Flight/GTFlightRun.h"
#include "Flow/GTInputLayer.h"

#include "GTArcadeVersusSubsystem.generated.h"

class AActor;
class AGTFlowDirector;
class AGTGateRingsActor;
class ACesium3DTileset;
class AGTGreyboxPawn;
class UGTAircraftVisualComponent;
class ACameraActor;
class ULocalPlayer;

UCLASS()
class GROUNDTRUTH_API UGTArcadeVersusSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void Deinitialize() override;
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;

	/** The second view's run and camera pose while two views are on screen (null otherwise): the director fills pilot 2's HUD numbers from them. */
	const FGTFlightRun* GetSplitRival() const { return bSplitOn ? &Rival : nullptr; }
	const FGTChaseCameraPose& GetRivalCameraPose() const { return RivalPose; }
	/** The countdown cinematic: a camera on pilot 2, or on both (the 3-2-1 cuts pilot 1, pilot 2, both); false = the ordinary flight view (pilot 1). */
	bool GetLaunchPose(FGTChaseCameraPose& Out) const { if (!bLaunchPoseOn) { return false; } Out = LaunchPose; return true; }

protected:
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;

private:
	void FindActors(float DeltaTime);
	void BeginRound(AGTGreyboxPawn& P);
	void AdvanceRival(float Dt);
	void ReadGates(int Who, const FGTFlightRun& Run);
	void EndRound();
	void UpdateRivalVisual(AGTGreyboxPawn* P, bool bWanted, bool bPre = false);
	void StartRival(AGTGreyboxPawn& P);
	void TickPreRoll(AGTGreyboxPawn& P, float Dt, int Phase, int Count);
	void ComputeRivalPose(float Dt, AGTGreyboxPawn& P);
	void ApplyTileBudget(bool bOn);
	void EnsureRivalRings(AGTGreyboxPawn& P);
	void ApplySplitLayout(double Pilot1Share);
	double WipeFraction() const;
	void EnsureRivalActor(AGTGreyboxPawn& P);
	void FillStatus(bool bActive);
	void FillTags(const GTArcade::Versus::FRound& R);
	void DoRespawn(AGTGreyboxPawn& P, int Who);
	void TickLives(AGTGreyboxPawn& P, float RealDt);
	void TickPause(AGTGreyboxPawn& P, float RealDt);
	void SetSimPaused(bool bPaused);
	/** Two side-by-side views (a second local player whose camera follows pilot 2) while a Versus round is flown; back to one view otherwise. */
	void SetSplit(bool bOn);
	void UpdateRivalCamera(float Dt, AGTGreyboxPawn& P);
	void ResetRivalCamera(AGTGreyboxPawn& P);
	void MarkWinner(AGTGreyboxPawn& P);
	void LogFrameTime(float RealDt);
	/** Split screen: each pilot sees only their own aircraft in their own view (the other is drawn in the other view only), so the two never overlap on one screen. */
	void ApplySplitVisibility(bool bOn);
	/** Development only (-GTVersusPauseDemo): pauses as pilot 2 two seconds into the round, takes a picture of the pause screen, resumes, and logs the music duck. */
	void TickPauseDemo(float RealDt, const FGTFlightRun& Run);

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
	GTArcade::Versus::FPause Pause;
	FGTVec3 StartPos;
	FGTVec3 StartFwd = FGTVec3(0.0, 1.0, 0.0);
	bool bPrevStart[2] = {false, false};
	bool bPrevNav[2][3] = {{false, false, false}, {false, false, false}};
	float SavedDilation = 1.0f;
	bool bDilationHeld = false;
	bool bEndedByRules = false;
	FGTChaseCamera RivalCam;
	FGTChaseCameraPose RivalPose;
	bool bSplitOn = false;
	TWeakObjectPtr<ULocalPlayer> SecondPlayer;
	UPROPERTY(Transient)
	TObjectPtr<ACameraActor> RivalCamActor;
	std::vector<float> RouteCache;
	int WinWho = -1;              // who the results camera shows (-1 none)
	double FrameAccumS = 0.0;     // real time and frames since the last frame-time log line, while two views are on screen
	double FrameWorstS = 0.0;
	int FrameCount = 0;
	int DemoStage = 0;
	int VisTick = 0;
	double SplitAspect = 0.0;     // width over height of one view
	double DemoRealS = 0.0;
	bool bPreRolled = false;      // pilot 2 is already placed beside pilot 1 (the countdown)
	bool bLaunchPoseOn = false;
	FGTChaseCameraPose LaunchPose;
	FGTVec3 PreRight = FGTVec3(1.0, 0.0, 0.0);
	double PreSpacing = 10.0;
	float RivalBoost = 0.0f;
	double WipeS = 9.0;           // seconds since the split began (the divider slides in over kWipeS)
	double WipeDur = 0.5;         // the divider's slide (seconds; -GTVersusWipeS= slows it for stills)
	double OtherWaitS = 0.0;      // how long one pilot has been finished while the other still flies
	double DemoBoostFrom = -1.0;  // -GTVersusP2Boost=<seconds>: pilot 2 holds boost for 4 s from then (a scripted cabinet press does not reach pilot 2's raw input)
	bool bBoostLogged = false;
	UPROPERTY(Transient)
	TObjectPtr<AGTGateRingsActor> RivalRings;
	struct FTileSave { double Sse = 0.0; int64 Cache = 0; };
	TMap<TWeakObjectPtr<ACesium3DTileset>, FTileSave> TileSaved;
};
