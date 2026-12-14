#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"

#include <vector>

#include "Arcade/GTArcadePowerUps.h"
#include "Scoring/GTGates.h"

#include "GTGateRingsActor.generated.h"

class FGTGeoMapper;
struct FGTCueVertex;
class UGTCueMeshComponent;
class UMaterialInterface;

/**
 * Gate markers (2026-11-09, FLIGHT.md "Gates"; reworked 2026-11-10, gt-hud, after Jake could not read the count): glowing rings drawn by one dynamic mesh.
 *  - In flight ONLY THE NEXT open gate is drawn at full strength (amber; its colour steps up with the streak at x2, x3 and x5), the open gate after it as a
 *    dim hint, later open gates not at all, missed gates not at all.
 *  - PASSED gates stay in the world but are faded: they show (cyan, dim) only when the camera looks back at them, fading out with distance.
 *  - Passing a gate fires a BURST: expanding rings that flash and fade (1 ring at no streak, then 2, 3 and 4 rings with brighter, warmer colours at the streak
 *    steps). The burst is driven by UGTFlightCuesSubsystem::OnGatePassed, which is also the hook for a gate sound.
 *  - Before a run (Drop, Brief) every open gate is drawn dim as an overview; after it nothing is drawn.
 * The gates score without the rings, and gt.Flight.GateRings 0 (or -GTNoGateRings) never spawns this actor. No collision: a ring is never an obstacle. The material
 * is /Game/GroundTruth/Materials/M_GT_RadarCueBand (translucent unlit, vertex colour and opacity; Scripts/hud_make_cue_material.py).
 */
UCLASS()
class GROUNDTRUTH_API AGTGateRingsActor : public AActor
{
	GENERATED_BODY()

public:
	AGTGateRingsActor();

	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;
	virtual void Tick(float DeltaSeconds) override;

	/** Builds the gate frames in the world through the mapper. Call once after spawning. */
	void Build(const std::vector<FGTGate>& Gates, const FGTGeoMapper& Mapper);
	/**
	 * The FINALE marker (2026-11-18, Jake: "not clear when the finale scan sequence starts"): a green dome (stacked rings), a ground ring of the goal's radius and a
	 * tall light beam at the goal. Flying into the goal circle ends the run and starts the target scan, so the dome is the "fly in here to finish" cue. CentreM is the
	 * goal on the ground in core metres. Drawn in flight and in the pre-run overview (dim), gone after the run. Works without gates.
	 */
	void BuildFinale(const FGTVec3& CentreM, double RadiusM, const FGTGeoMapper& Mapper);
	/**
	 * AERIAL finale (2026-12-02, Jake: on Glass Canyon the green dome sat on the street under the tower, so it read as "go down to the ground to get in"): the SCAN PORTAL,
	 * used when the scan target is a real building seen from a high flight level. A hexagonal frame (a gate is a circle) standing in the air at the flight height, facing
	 * along the approach, with two smaller echo frames beyond it (a fly-through tunnel pointing at the target), a bright scan line sweeping down across it and a small
	 * targeting reticle in the middle. No ground ring, dome or beam. CentreM is the GOAL centre with its Z at the flight height (absolute core metres); ForwardM the
	 * horizontal direction of the final approach. The portal plane stands one goal radius before the centre: the goal test is the horizontal circle, so on the
	 * route flying through the portal IS entering the goal.
	 */
	void BuildFinaleAerial(const FGTVec3& CentreM, const FGTVec3& ForwardM, double RadiusM, const FGTGeoMapper& Mapper);
	/** False when the run has gates switched off: the rings are not drawn (the finale still is). */
	void SetGatesDrawn(bool bDrawn) { bGatesDrawn = bDrawn; }
	/** ARCADE, EASY missions only (Arcade/GTArcadeCamera.h ChevronTrail): a faint holographic chevron stream from the active gate to the next one, so the player can pre-align the bank. Picture only. */
	void SetChevronTrail(bool bOn) { bChevronTrail = bOn; }
	/** ARCADE power-ups (Arcade/GTArcadePowerUps.h): holographic pickups along the line (a spinning octahedron, two rings and a thin beam in the kind's colour). Call after Build (it uses the same origin). */
	void BuildPickups(const std::vector<GTArcade::PowerUps::FPickup>& Pickups, const FGTGeoMapper& Mapper);
	/** Which pickups are taken (hidden), every frame like ApplyStates. */
	void ApplyPickups(const GTArcade::PowerUps::FTracker& Tracker);
	/** The run's gate states (the pawn calls this every frame). */
	void ApplyStates(const std::vector<EGTGateState>& States);

	/** Bound to UGTFlightCuesSubsystem::OnGatePassed. */
	UFUNCTION()
	void HandleGatePassed(int32 Streak, int32 GateIndex, int32 Points, bool bBullseye);

	/** Hides the finale marker (dome, ground ring, beam at the relay) while true: a scan target that is a real building (splat_targets.json "scene_target") marks itself once the Scan starts. */
	void SetFinaleSuppressed(bool bSuppressed) { bFinaleSuppressed = bSuppressed; }

private:
	bool bFinaleSuppressed = false;
	TArray<FVector> PickupLocal;          // relative to the actor origin, centimetres
	TArray<uint8> PickupKind;             // GTArcade::PowerUps::EKind
	TArray<uint8> PickupTaken;
	TArray<double> PickupTakenAt;         // world seconds of the pickup, -1 when not taken (the pickup flash)
	void AppendPickups(TArray<FGTCueVertex>& Vertices, TArray<uint32>& Indices, const FVector& CameraLocalCm, const FVector& AircraftLocalCm, double Now, bool bOverview) const;
	bool bChevronTrail = false;
	int32 ChevronLoggedGate = -2;
	void AppendChevronTrail(TArray<FGTCueVertex>& Vertices, TArray<uint32>& Indices, const FVector& FromLocalCm, const FVector& ToLocalCm, const FVector& CameraLocalCm, double Now) const;
	struct FGateFrame
	{
		FVector CentreLocal = FVector::ZeroVector;    // relative to the actor origin, centimetres
		FQuat Frame = FQuat::Identity;                // X along the flight direction, Y right, Z up (Unreal axes)
		FVector CentreWorld = FVector::ZeroVector;
		double RadiusM = 18.0;
	};

	void AppendRing(TArray<FGTCueVertex>& Vertices, TArray<uint32>& Indices, const FGateFrame& Gate, double RadiusScale, double TubeM, const FColor& Colour, bool bTube, float HaloScale = 1.0f) const;
	void AppendFinale(TArray<FGTCueVertex>& Vertices, TArray<uint32>& Indices, const FVector& CameraLocation, double Now, bool bOverview) const;
	void AppendFlatRing(TArray<FGTCueVertex>& Vertices, TArray<uint32>& Indices, const FGateFrame& Gate, double RadiusM, double WidthM, const FColor& Colour, int32 Segments = 0) const;
	/** The last gate's four pips (2026-12-02): small squares along the top of the inside of the ring; the first Lit are bright, the rest dim. Alpha is 0..1 (the gate's own fade). */
	void AppendGatePips(TArray<FGTCueVertex>& Vertices, TArray<uint32>& Indices, const FGateFrame& Gate, int32 Lit, float Alpha) const;
	void AppendScanPortal(TArray<FGTCueVertex>& Vertices, TArray<uint32>& Indices, const FVector& CameraLocation, double Now, bool bOverview, bool bPreview) const;
	/** A regular polygon frame (a square-section tube, vertices at 0, 360/Sides ... degrees in the frame's Y-Z plane, so a hexagon has flat top and bottom) with a soft halo. */
	void AppendPolyFrame(TArray<FGTCueVertex>& Vertices, TArray<uint32>& Indices, const FGateFrame& Gate, double CircumRadiusM, int32 Sides, double TubeM, const FColor& Colour, float HaloScale) const;

	UPROPERTY(VisibleAnywhere, Category = "Gates")
	TObjectPtr<UGTCueMeshComponent> Mesh;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInterface> Material;
	bool bMaterialTried = false;

	TArray<FGateFrame> Frames;
	TArray<uint8> States;                 // 0 open, 1 passed, 2 missed (GTCue::kGate*)
	TArray<double> PassTime;              // world seconds of the pass, -1 when none
	TArray<int32> BurstTier;
	FVector Origin = FVector::ZeroVector;
	bool bGatesDrawn = true;
	bool bHasFinale = false;
	FVector FinaleWorld = FVector::ZeroVector;
	double FinaleRadiusM = 0.0;
	bool bFinaleAerial = false;           // the scan portal instead of the ground dome
	FQuat FinaleFrame = FQuat::Identity;  // aerial only: X along the approach, Y right, Z up
};
