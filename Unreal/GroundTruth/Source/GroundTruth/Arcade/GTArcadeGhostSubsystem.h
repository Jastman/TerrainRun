#pragma once

// TERRAIN RUN ARCADE ghost racing, the Unreal side (ARCADE.md feature 9, 2026-12-07). One world subsystem, no line needed anywhere else:
//  1. It watches the greybox pawn's run (FGTFlightRun). When a run starts it picks the ghost for (mission, aircraft, difficulty): the player's own best of the
//     sitting when there is one, else the cabinet's all-time best (Scoring/GTGhost.h), and flies a TRANSLUCENT copy of the aircraft along that recorded track,
//     on the run's own clock, through the pawn's mapper. The copy is the aircraft's own model drawn with the cue material (translucent, unlit, vertex colour
//     and opacity) and a flat cool colour; it casts no shadow and collides with nothing.
//  2. When a run reaches the goal it offers the track to the store; a new cabinet best is written to
//     <project Saved>/GroundTruth/Ghosts/<mission>.<AIRCRAFT>.<difficulty>.gtghost (in the packaged game: ...\Windows\GroundTruth\Saved\GroundTruth\Ghosts\,
//     which windows\Build-Arcade.ps1 never deletes, so the ghosts survive a rebuild). Autopilot (-GTFlowAutopilot), input-script (-GTInputScript) and attract
//     runs are never recorded, unless -GTGhostRecordAny is on the command line (a development aid for checking the feature without a pilot).
//  3. It fills GTArcade::GhostStatus() (Arcade/GTArcadeGhost.h) every frame: which ghost, whether it is drawn, the split in seconds, new bests. A screen
//     reads that; nothing here draws UI.
// The ghost is hidden outside the Fly state, in the attract demo, when the option is off (anything but single player: the mode comes from the flow
// director, AGTFlowDirector::GetPlayMode; GTArcade::GhostOptions().Choice Off; -GTGhostOff), while it sits on top of the player's own aircraft (the
// start) or at the camera (GTArcade::FGhostVeil), and a moment after it has reached the goal. Only a single-player run can become a best. Everything about
// the aircraft is fictional and illustrative.

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"

#include "Arcade/GTArcadeGhost.h"

#include "GTArcadeGhostSubsystem.generated.h"

class AGTFlowDirector;
class AGTGreyboxPawn;
class UGTAircraftVisualComponent;
class UGTCueMeshComponent;
class UMaterialInterface;

UCLASS()
class GROUNDTRUTH_API UGTArcadeGhostSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;

	/** The same status as GTArcade::GhostStatus(). The options (which ghost, the difficulty of the slot) are GTArcade::GhostOptions(). */
	const FGTGhostRaceStatus& GetStatus() const { return GTArcade::GhostStatus(); }
	/** Absolute folder of the cabinet's ghost files. */
	static FString GetGhostDirectory();
	/** ARCADE ghost intro (Arcade/GTArcadeCamera.h): loads the ghost this mission and aircraft would race and returns whether there is one to show (single player, the option on, not
	 *  the attract demo, a track stored, the model drawable). The director calls it as the Launch begins; ShowIntro then draws that ghost on the start line while the intro runs. */
	bool PrepareIntro(AGTGreyboxPawn& P, bool bAttract);

protected:
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;

private:
	void FindActors(float DeltaTime);
	void BeginRun(AGTGreyboxPawn& P, bool bAttract, bool bModeAllowed, bool bAllowed);
	void EndRun(AGTGreyboxPawn& P);
	void UpdateGhost(AGTGreyboxPawn& P, bool bWanted);
	bool EnsureGhostActor(EGTAircraftId Aircraft);
	void ApplyGhostLook();
	void SetGhostHidden(bool bHidden);
	void ShowIntro(AGTGreyboxPawn& P);
	bool bIntroShown = false;

	TWeakObjectPtr<AGTGreyboxPawn> Pawn;
	TWeakObjectPtr<AGTFlowDirector> Director;
	UPROPERTY(Transient)
	TObjectPtr<AActor> GhostActor;
	UPROPERTY(Transient)
	TObjectPtr<UGTAircraftVisualComponent> GhostVisual;
	/** A plain dart drawn when the authored aircraft model is not available. */
	UPROPERTY(Transient)
	TObjectPtr<UGTCueMeshComponent> GhostFallback;
	/** The floating diamond that keeps a far ghost visible (GTArcade::kGhostMarker*). */
	UPROPERTY(Transient)
	TObjectPtr<UGTCueMeshComponent> GhostMarker;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInterface> GhostMaterial;

	FGTGhostPlayback Playback;
	FGTGhostKey Key;
	uint64 Fingerprint = 0;
	EGTAircraftId GhostAircraft = EGTAircraftId::Petrel;
	bool bHaveGhostAircraft = false;
	/** False when nothing translucent can be drawn (the cue material is missing): the ghost is then never shown, the bests and the split still work. */
	bool bGhostDrawable = false;
	double GhostBodyLengthM = 4.0;
	double SplitReachM = 80.0;
	double NextSplitLogSeconds = 0.0;
	float FindTimer = 0.0f;
	uint64 LastTickIndex = 0;
	bool bRunTracked = false;
	bool bRunRecordable = false;
	/** Why the tracked run cannot become a best (for the log); null when it can. */
	const TCHAR* NotRecordedWhy = nullptr;
	bool bGhostHidden = true;
	GTArcade::FGhostVeil Veil;
	bool bRecordAny = false;
	bool bSwitchedOff = false;
};
