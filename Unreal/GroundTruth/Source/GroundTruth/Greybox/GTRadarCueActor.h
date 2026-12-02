#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"

#include "GTRadarCueActor.generated.h"

class AGTGreyboxPawn;
class UGTCueMeshComponent;
class UMaterialInterface;

/**
 * The in-world radar cue (calmed 2026-11-18: the filled sheet, grid, rings and sweeping beam were a messy wash). Three things, in the HUD's colours
 * (cyan = hidden, red = seen), and only when the margin is small (GTCue::ExposureGate):
 *  - The COVER LINE: a low curtain (foot 5 m up, 12 to 60 m high) standing on the radar floor where it meets the aircraft's height, over the terrain ahead. Terrain on the high side of it
 *    hides the aircraft. Marching squares over a 29 x 29 grid (GTCue::ContourSegments).
 *  - The SIGHT LINE: from the radar antenna to the aircraft; when hidden it stops where the floor blocks the view (GTCue::SightLineEnd).
 *  - A steady, dim RADAR SITE column so the way to the radar is visible. It is the radar of the mission, not a real system.
 * It reads the greybox pawn's run (position, radar sample, baked floor) and never writes to it. It is spawned by UGTFlightCuesSubsystem. The material is
 * /Game/GroundTruth/Materials/M_GT_RadarCueBand (Scripts/hud_make_cue_material.py; vertex Aux (0, 0) = plain vertex opacity); without it nothing is drawn
 * and the log says so once.
 * Console: gt.Cue.RadarPatch 0 hides the cover line, gt.Cue.RadarBeacon 0 hides the site column and the sight line.
 */
UCLASS()
class GROUNDTRUTH_API AGTRadarCueActor : public AActor
{
	GENERATED_BODY()

public:
	AGTRadarCueActor();
	virtual void Tick(float DeltaSeconds) override;

private:
	void BuildCue(const AGTGreyboxPawn& Pawn);

	UPROPERTY(VisibleAnywhere, Category = "Cue")
	TObjectPtr<UGTCueMeshComponent> Mesh;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInterface> Material;
	bool bMaterialTried = false;
};
