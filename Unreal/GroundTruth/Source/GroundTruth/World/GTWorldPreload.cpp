#include "World/GTWorldPreload.h"

#include "Cesium3DTileset.h"
#include "CesiumCameraManager.h"
#include "CesiumGeoreference.h"
#include "CesiumRasterOverlay.h"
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

bool FGTWorldPreload::MakeGeoCamera(UWorld* World, double EyeLonDeg, double EyeLatDeg, double EyeHeightM, double AtLonDeg, double AtLatDeg, double AtHeightM, double FovDegrees, FCesiumCamera& Out)
{
	ACesiumGeoreference* Geo = World ? ACesiumGeoreference::GetDefaultGeoreference(World) : nullptr;
	if (!Geo) { return false; }
	const FVector Eye = Geo->TransformLongitudeLatitudeHeightPositionToUnreal(FVector(EyeLonDeg, EyeLatDeg, EyeHeightM));
	const FVector At = Geo->TransformLongitudeLatitudeHeightPositionToUnreal(FVector(AtLonDeg, AtLatDeg, AtHeightM));
	const FVector Above = Geo->TransformLongitudeLatitudeHeightPositionToUnreal(FVector(EyeLonDeg, EyeLatDeg, EyeHeightM + 100.0));
	const FVector Dir = (At - Eye).GetSafeNormal();
	const FVector Up = (Above - Eye).GetSafeNormal();
	if (Dir.IsNearlyZero() || Up.IsNearlyZero()) { return false; }
	const FQuat Rot = FMath::Abs(FVector::DotProduct(Dir, Up)) > 0.99 ? FRotationMatrix::MakeFromX(Dir).ToQuat() : FRotationMatrix::MakeFromXZ(Dir, Up).ToQuat();
	Out = MakeCamera(Eye, Rot, FovDegrees);
	return true;
}

void FGTWorldPreload::SetStreamingBoost(UWorld* World, bool bOn, int32 TilesetLoads, int32 OverlayLoads)
{
	if (!bOn || !World)
	{
		if (!bBoosted) { return; }
		for (const FBoostedTileset& B : BoostedTilesets)
		{
			if (ACesium3DTileset* T = B.Tileset.Get()) { if (T->MaximumSimultaneousTileLoads == B.Boosted) { T->MaximumSimultaneousTileLoads = B.Original; } }
		}
		for (const FBoostedOverlay& B : BoostedOverlays)
		{
			if (UCesiumRasterOverlay* O = B.Overlay.Get()) { if (O->GetMaximumSimultaneousTileLoads() == B.Boosted) { O->SetMaximumSimultaneousTileLoads(B.Original); } }
		}
		UE_LOG(LogGroundTruth, Display, TEXT("GTLOADBOOST off: %d tileset(s), %d overlay(s) back to their flight limits"), BoostedTilesets.Num(), BoostedOverlays.Num());
		BoostedTilesets.Reset();
		BoostedOverlays.Reset();
		bBoosted = false;
		return;
	}
	int32 Added = 0;
	for (TActorIterator<ACesium3DTileset> It(World); It; ++It)
	{
		ACesium3DTileset* T = *It;
		if (!T) { continue; }
		if (TilesetLoads > 0 && !BoostedTilesets.ContainsByPredicate([T](const FBoostedTileset& B) { return B.Tileset.Get() == T; }))
		{
			FBoostedTileset B;
			B.Tileset = T;
			B.Original = T->MaximumSimultaneousTileLoads;
			B.Boosted = FMath::Max(B.Original, TilesetLoads);
			T->MaximumSimultaneousTileLoads = B.Boosted;   // read into the native options on the tileset's next tick
			BoostedTilesets.Add(B);
			++Added;
		}
		if (OverlayLoads > 0)
		{
			TArray<UCesiumRasterOverlay*> Overlays;
			T->GetComponents<UCesiumRasterOverlay>(Overlays);
			for (UCesiumRasterOverlay* O : Overlays)
			{
				if (!O || BoostedOverlays.ContainsByPredicate([O](const FBoostedOverlay& B) { return B.Overlay.Get() == O; })) { continue; }
				FBoostedOverlay B;
				B.Overlay = O;
				B.Original = O->GetMaximumSimultaneousTileLoads();
				B.Boosted = FMath::Max(B.Original, OverlayLoads);
				O->SetMaximumSimultaneousTileLoads(B.Boosted);
				BoostedOverlays.Add(B);
				++Added;
			}
		}
	}
	if (Added > 0 || !bBoosted)
	{
		UE_LOG(LogGroundTruth, Display, TEXT("GTLOADBOOST on: tile loads >= %d, overlay loads >= %d (%d tileset(s), %d overlay(s))"), TilesetLoads, OverlayLoads, BoostedTilesets.Num(), BoostedOverlays.Num());
	}
	bBoosted = true;
}

void FGTWorldPreload::SetViews(UWorld* World, const TArray<FCesiumCamera>& Views)
{
	ACesiumCameraManager* Manager = World ? ACesiumCameraManager::GetDefaultCameraManager(World) : nullptr;
	if (!Manager) { return; }
	if (!bActive)
	{
		Saved = Manager->AdditionalCameras;
		LastLogTimeSeconds = -10.0;
		LastLogWorld = World;
	}
	Manager->AdditionalCameras = Saved;
	Manager->AdditionalCameras.Append(Views);
	bActive = true;
}

void FGTWorldPreload::Clear(UWorld* World)
{
	LastLogTimeSeconds = -10.0;
	LastLogWorld.Reset();
	if (!bActive) { return; }
	bActive = false;
	if (ACesiumCameraManager* Manager = World ? ACesiumCameraManager::GetDefaultCameraManager(World) : nullptr)
	{
		Manager->AdditionalCameras = Saved;
	}
	Saved.Reset();
}

FGTLoadSample FGTWorldPreload::SampleImpl(const UWorld* World, bool bSupportReady, double& InOutLastLogSeconds, TWeakObjectPtr<const UWorld>& InOutLastLogWorld)
{
	FGTLoadSample S;
	S.bSupportReady = bSupportReady;
	if (!World) { return S; }
	double Lowest = 100.0;
	// [Gemini GEM-LOOK] Reset throttle timer when UWorld changes or world time wraps back (PIE restart) so GTLOADPROGRESS is never suppressed.
	const double NowSeconds = World->GetTimeSeconds();
	if (InOutLastLogWorld.Get() != World || NowSeconds < InOutLastLogSeconds)
	{
		InOutLastLogWorld = World;
		InOutLastLogSeconds = -10.0;
	}
	const bool bLogNow = NowSeconds - InOutLastLogSeconds > 5.0 && !FParse::Param(FCommandLine::Get(), TEXT("GTQuietTilesetProgress"));
	if (bLogNow) { InOutLastLogSeconds = NowSeconds; }
	for (TActorIterator<ACesium3DTileset> It(const_cast<UWorld*>(World)); It; ++It)
	{
		const ACesium3DTileset* T = *It;
		if (!T || T->SuspendUpdate) { continue; }   // a tileset that was switched off does not count
		const double P = static_cast<double>(T->GetLoadProgress());
#if WITH_EDITOR
		const FString TilesetLabel = T->GetActorLabel();   // GetActorLabel exists only in editor builds; the packaged game falls back to the object name
#else
		const FString TilesetLabel = T->GetName();
#endif
		if (bLogNow && P < 99.9) { UE_LOG(LogGroundTruth, Display, TEXT("GTLOADPROGRESS %s (%s) %.1f%% hidden=%d"), *TilesetLabel, *T->GetName(), P, T->IsHidden() ? 1 : 0); }
		// The Brief hologram's own terrain tileset is hidden through the whole Drop and sits at a miniature transform away from every preload
		// view, so it only ever loads its coarse tiles (~15-20 %). Counting it held every load gate at 75 s (2026-11-18). A hidden tileset is not
		// on screen, so it does not hold the gate.
		if (T->IsHidden()) { continue; }
		++S.TilesetCount;
		Lowest = FMath::Min(Lowest, P);
	}
	S.MinProgress = S.TilesetCount > 0 ? Lowest : 0.0;
	return S;
}

FGTLoadSample FGTWorldPreload::SampleProgress(const UWorld* World, bool bSupportReady)
{
	return SampleImpl(World, bSupportReady, LastLogTimeSeconds, LastLogWorld);
}

FGTLoadSample FGTWorldPreload::Sample(const UWorld* World, bool bSupportReady)
{
	static double StaticLastLogSeconds = -10.0;
	static TWeakObjectPtr<const UWorld> StaticLastLogWorld;
	return SampleImpl(World, bSupportReady, StaticLastLogSeconds, StaticLastLogWorld);
}
