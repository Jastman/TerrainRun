#include "World/GTWorldPreload.h"

#include "Cesium3DTileset.h"
#include "CesiumCameraManager.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GroundTruth.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

namespace
{
	FVector2D ViewportOrDefault()
	{
		FVector2D Size(1920.0, 1080.0);
		if (GEngine && GEngine->GameViewport)
		{
			FVector2D V = FVector2D::ZeroVector;
			GEngine->GameViewport->GetViewportSize(V);
			if (V.X > 16.0 && V.Y > 16.0) { Size = V; }
		}
		return Size;
	}
}

FCesiumCamera FGTWorldPreload::MakeCamera(const FVector& WorldLocation, const FQuat& Rotation, double FovDegrees)
{
	return FCesiumCamera(ViewportOrDefault(), WorldLocation, Rotation.Rotator(), FovDegrees);
}

void FGTWorldPreload::SetViews(UWorld* World, const TArray<FCesiumCamera>& Views)
{
	ACesiumCameraManager* Manager = World ? ACesiumCameraManager::GetDefaultCameraManager(World) : nullptr;
	if (!Manager) { return; }
	if (!bActive) { Saved = Manager->AdditionalCameras; }
	Manager->AdditionalCameras = Saved;
	Manager->AdditionalCameras.Append(Views);
	bActive = true;
}

void FGTWorldPreload::Clear(UWorld* World)
{
	if (!bActive) { return; }
	bActive = false;
	if (ACesiumCameraManager* Manager = World ? ACesiumCameraManager::GetDefaultCameraManager(World) : nullptr)
	{
		Manager->AdditionalCameras = Saved;
	}
	Saved.Reset();
}

FGTLoadSample FGTWorldPreload::Sample(const UWorld* World, bool bSupportReady)
{
	FGTLoadSample S;
	S.bSupportReady = bSupportReady;
	if (!World) { return S; }
	double Lowest = 100.0;
	static double LastLog = -10.0;   // which tileset holds the load gate back, every 5 s while a gate runs (this is only called then); -GTQuietTilesetProgress silences it
	const bool bLogNow = World->GetTimeSeconds() - LastLog > 5.0 && !FParse::Param(FCommandLine::Get(), TEXT("GTQuietTilesetProgress"));
	if (bLogNow) { LastLog = World->GetTimeSeconds(); }
	for (TActorIterator<ACesium3DTileset> It(const_cast<UWorld*>(World)); It; ++It)
	{
		const ACesium3DTileset* T = *It;
		if (!T || T->SuspendUpdate) { continue; }   // a tileset that was switched off does not count
		const double P = static_cast<double>(T->GetLoadProgress());
		if (bLogNow && P < 99.9) { UE_LOG(LogGroundTruth, Display, TEXT("GTLOADPROGRESS %s (%s) %.1f%% hidden=%d"), *T->GetActorLabel(), *T->GetName(), P, T->IsHidden() ? 1 : 0); }
		// The Brief hologram's own terrain tileset is hidden through the whole Drop and sits at a miniature transform away from every preload
		// view, so it only ever loads its coarse tiles (~15-20 %). Counting it held every load gate at 75 s (2026-11-18). A hidden tileset is not
		// on screen, so it does not hold the gate.
		if (T->IsHidden()) { continue; }
		++S.TilesetCount;
		Lowest = std::min(Lowest, P);
	}
	S.MinProgress = S.TilesetCount > 0 ? Lowest : 0.0;
	return S;
}
