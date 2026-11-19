// Ground Truth - Waimea fly-view look pass (2026-11-12). The map bakes its sky, fog, exposure and tileset detail at build time
// (Scripts/world_common.py); this world subsystem re-tunes them at run time for the flying game: finer Cesium World Terrain
// (lower screen-space error, bigger tile cache), a bluer sky with volumetric clouds, less haze, neutral exposure.
// Flags: -GTQuality=low|med|high (default high), -GTNoFlyLook (map as baked). Never touches Google Photorealistic tiles.
#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "GTFlyLookSubsystem.generated.h"

UCLASS()
class GROUNDTRUTH_API UGTFlyLookSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override { RETURN_QUICK_DECLARE_CYCLE_STAT(UGTFlyLookSubsystem, STATGROUP_Tickables); }

private:
	bool bDiag = false, bDiagLate = false; double DiagTime = 0.0;
	double WinSum = 0.0, WinMax = 0.0, WinTime = 0.0; int32 WinFrames = 0;

protected:
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;
};
