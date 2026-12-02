// Ground Truth - Waimea fly-view look pass (2026-11-12). The map bakes its sky, fog, exposure and tileset detail at build time
// (Scripts/world_common.py); this world subsystem re-tunes them at run time for the flying game: finer Cesium World Terrain
// (lower screen-space error, bigger tile cache), a bluer sky with volumetric clouds, less haze, neutral exposure.
// Flags: -GTQuality=low|med|high (default high), -GTNoFlyLook (map as baked). Never touches Google Photorealistic tiles.
#pragma once

#include "CoreMinimal.h"
#include "Look/GTStreetScene.h"
#include "Subsystems/WorldSubsystem.h"
#include "GTFlyLookSubsystem.generated.h"

class IInputProcessor;

UCLASS()
class GROUNDTRUTH_API UGTFlyLookSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;
	virtual void Deinitialize() override;
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override { RETURN_QUICK_DECLARE_CYCLE_STAT(UGTFlyLookSubsystem, STATGROUP_Tickables); }

	/** Called by the greybox pawn after a mission loads (the packaged flow runs every mission in the startup map): applies the mission's sun
	 *  (CesiumSunSky time zone, solar time, date; -GTSolarTime= still wins) and, in gt.Look.Clouds auto mode, turns the volumetric clouds on for missions
	 *  whose lighting block gives clouds_bottom_km (CloudBottomKm > 0), at that base and thickness. */
	void ApplyMission(const FString& MissionId, bool bHasLighting, double TimeZone, double SolarTime, int32 Day, int32 Month, int32 Year, bool bDaylightSaving,
		double CloudBottomKm = -1.0, double CloudHeightKm = 3.0);

	/**
	 * WINDOWS-FIX 2026-11-29. Called by the greybox pawn after every mission load. bHas = the mission's lighting block gives fog_ref_height_m: the level's exponential
	 * height fog is moved to WorldZCm (Unreal world centimetres, where that height sits), so its authored density applies there and thins above. bHas = false puts the
	 * fog back where the map baked it (or anchors it to the site's valley floor when fly-look is active). Reason: the fog density doubles every 200 m below its actor,
	 * and a mission that dives 1,200 m under the snapped georeference origin (Lauterbrunnen) was flying the last kilometres in a fog dozens of times denser than authored.
	 */
	void SetFogReference(bool bHas, double WorldZCm);

	// [Gemini GEM-LOOK] Live booth showcase presets: 0 = Mission Default, 1 = Crisp Morning 08:30, 2 = Golden Hour 17:00, 3 = Alpine Dramatic Clouds.
	void ApplyShowcasePreset(int32 PresetIndex);

	// [Gemini GEM-LOOK] Active mission look targets so GTGlobeSceneActor restores mission fog/atmosphere/exposure instead of stale startup defaults.
	float GetDesiredAerialPerspectiveScale(float Fallback) const { return bHasMissionProfile ? DesiredAerialPerspectiveScale : Fallback; }
	float GetDesiredFogDensity(float Fallback) const { return bHasMissionProfile ? DesiredFogDensity : Fallback; }
	float GetDesiredSecondFogDensity(float Fallback) const { return bHasMissionProfile ? DesiredSecondFogDensity : Fallback; }
	float GetDesiredExposureBias(float Fallback) const { return bHasMissionProfile ? DesiredExposureBias : Fallback; }

private:
	void SetCloudsEnabled(UWorld& InWorld, bool bOn, double BottomKm = -1.0, double HeightKm = -1.0);
	void ApplyMissionLookTuning(UWorld& InWorld, const FString& SiteTag, int32 PresetIndex);
	bool ComputeFallbackFogZCm(UWorld& InWorld, const FString& SiteTag, double& OutWorldZCm) const;
	// [Gemini GEM-LOOK] Runtime NYC 3D OSM Buildings (ion 96188) + One WTC hero spawning when Glass Canyon runs inside the packaged GT_Petrel_Waimea startup map.
	void EnsureManhattanScenery(UWorld& InWorld, bool bEnable);
	void ClearRuntimeScenery();

	TWeakObjectPtr<class AVolumetricCloud> CloudActor;
	TWeakObjectPtr<class AExponentialHeightFog> FogActor;
	TWeakObjectPtr<class ACesium3DTileset> RuntimeOsmTileset;
	TWeakObjectPtr<class AStaticMeshActor> RuntimeHeroActor;
	/** 2026-11-30: Glass Canyon's East River water, street ground and street props (Look/GTStreetScene.h). */
	FGTStreetSceneResult StreetScene;
	double FogAuthoredZCm = 0.0;
	bool bFogMoved = false;
	bool bDiag = false, bDiagLate = false; double DiagTime = 0.0;
	double WinSum = 0.0, WinMax = 0.0, WinTime = 0.0; int32 WinFrames = 0;

	// [Gemini GEM-LOOK] Cached mission lighting & showcase preset state for F5-F8 / gt.Look.Preset live sweeps.
	FString ActiveMissionId;
	bool bHasSavedMissionLighting = false;
	double SavedTimeZone = -10.0;
	double SavedSolarTime = 16.0;
	int32 SavedDay = 15;
	int32 SavedMonth = 10;
	int32 SavedYear = 2026;
	bool bSavedDaylightSaving = false;
	double SavedCloudBottomKm = -1.0;
	double SavedCloudHeightKm = 3.0;
	int32 ActivePresetIndex = 0;
	int32 LastPolledPresetCVar = 0;
	bool bHasMissionProfile = false;
	float DesiredAerialPerspectiveScale = 1.20f;
	float DesiredFogDensity = 0.00055f;
	float DesiredSecondFogDensity = 0.0f;
	float DesiredExposureBias = -0.15f;
	TSharedPtr<IInputProcessor> ShowcaseKeys;

protected:
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;
};
