// TERRAIN RUN ARCADE (2026-12-08): the render quality tier. One switch for the cabinet's weakest-PC case: -GTRenderQuality=fast|balanced|high (default balanced; the console variable
// gt.Render.Quality 0|1|2 is the live equivalent). (-GTQuality=low|med|high is the older Cesium terrain tier in Look/GTFlyLookSubsystem.cpp and is left alone: its "high" costs +7 ms.)
// Applies only in the arcade executable (TerrainRunARCADE.exe) so the booth's GroundTruth.exe renders exactly as before. The values live in GTArcadeRenderQuality.cpp, one table.
#pragma once

#include "CoreMinimal.h"

namespace GTArcadeQuality
{
	enum class ETier : uint8 { Fast = 0, Balanced = 1, High = 2 };

	/** True in TerrainRunARCADE.exe (or with -GTArcadeLook, for a run of the booth exe that wants the arcade look). */
	bool IsArcadeExe();
	/** The tier from -GTRenderQuality= (default Balanced), read once. */
	ETier CurrentTier();
	const TCHAR* TierName(ETier Tier);
	/** Sets the tier's console variables (SetByCode). Idempotent; the first call per run does the work. No-op outside the arcade exe. */
	void ApplyOnce();
	/** The Cesium World Terrain water mask and its water shading (Look/GTFlyLookSubsystem.cpp): on in Balanced and High, off in Fast. */
	bool WaterMaskWanted();
	/** Post-process volume extras (Look/GTFlyLookSubsystem.cpp ApplyMissionLookTuning): ambient occlusion strength, local exposure; 0 = leave the volume as authored. */
	float AmbientOcclusionIntensity();
}
