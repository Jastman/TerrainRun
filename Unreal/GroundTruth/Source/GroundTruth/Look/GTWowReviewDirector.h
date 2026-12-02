// Ground Truth - WS7 (gt-look). The WOW REVIEW: with -GTWowReview in a standalone game (-game) on the generic map
// GT_WowReview, this actor reads a list of sites and hero views (Content/GroundTruth/Look/wow_views.json, written from the
// held terrain rasters by Scripts/look_wow_views.py), and for each site re-anchors the Cesium georeference, sets the
// CesiumSunSky to the view's UTC date and time (low sun chosen per view), places a camera, waits until the visible tileset
// reports 100% loaded (timeout per view), measures 1 s of frame time and takes a 1920x1080 screenshot with the UI so the
// Cesium and data credits show. Nothing gameplay is in the map (no aircraft, floor or radar).
//
// Variants (one per process):
//   cwt     Cesium World Terrain (ion 1) + Bing aerial imagery (ion 2), as in the game's mission maps
//   google  Google Photorealistic 3D Tiles (ion 2275207) as the PICTURE ONLY: no physics meshes, never sampled, never
//           clipped, credits on screen; the map's Cesium World Terrain actor is removed for this run (runtime only) so its
//           Bing credit does not appear on a Google picture
//
// Flags: -GTWowViews=<json path> (default the file above), -GTWowVariant=cwt|google, -GTWowOut=<dir> (absolute; must be
// under the project's Saved/), -GTWowSites=a,b (subset), -GTWowSSE=<n> (default 4), -GTWowTimeout=<s per view, default 60>,
// -GTWowMaxMinutes=<n> (self-quit watchdog on its own thread, default 120), -GTWowKeepMapSun (do not change the time).
// Stop: the director quits cleanly within about 1 s when <out>/STOP exists (written by the run script's guard).
// Resume: a view whose PNG and sidecar JSON already exist in the output folder is skipped.
// The ion token is never read or logged here (the GroundTruth module puts it in memory at start).

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "HAL/ThreadSafeBool.h"
#include "GTWowReviewDirector.generated.h"

class ACameraActor;
class ACesium3DTileset;
class ACesiumGeoreference;
class ACesiumSunSky;
struct FCesium3DTilesetLoadFailureDetails;
struct FCesiumRasterOverlayLoadFailureDetails;

DECLARE_LOG_CATEGORY_EXTERN(LogGTWow, Log, All);

struct FGTWowView
{
	FString SiteId;
	FString SiteName;
	FString ViewId;
	FVector Origin = FVector::ZeroVector;     // lon, lat, ellipsoidal height of the site anchor
	FVector CameraLLH = FVector::ZeroVector;
	FVector TargetLLH = FVector::ZeroVector;
	double FovDeg = 65.0;
	double HeadingDeg = 0.0;
	double GroundM = 0.0;                     // ellipsoidal ground under the eye (eye height minus height above ground)
	int32 Year = 2026, Month = 6, Day = 21;
	double UtcHours = 12.0;
	bool bHasSun = false;
	double Ev = NAN;                          // optional fixed exposure (EV100) for this view; NaN = use -GTWowEV or auto
};

UCLASS(NotPlaceable, Transient)
class GROUNDTRUTH_API AGTWowReviewDirector : public AActor
{
	GENERATED_BODY()

public:
	AGTWowReviewDirector();
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;
	virtual void Tick(float DeltaSeconds) override;

private:
	enum class EPhase : uint8 { Boot, NextView, WaitTiles, Measure, Capture, Done };

	bool LoadViews(FString& OutError);
	void BootWorld();
	void SpawnGoogle();
	void SpawnStars();
	void ApplyView(const FGTWowView& View);
	bool TilesSettled() const;
	float VisibleProgress() const;
	FVector LlhToWorld(const FVector& LonLatHeight) const;
	FString PngPath(const FGTWowView& View) const;
	FString SidecarPath(const FGTWowView& View) const;
	void WriteSidecar();
	void OnTilesetFailure(const FCesium3DTilesetLoadFailureDetails& Details);
	void OnOverlayFailure(const FCesiumRasterOverlayLoadFailureDetails& Details);
	void Finish(const FString& Error);

	// Settings
	FString Variant = TEXT("cwt");
	FString ViewsFile;
	FString OutDir;
	TArray<FString> SiteFilter;
	double Sse = 4.0;
	double TimeoutSeconds = 60.0;
	double MaxMinutes = 120.0;
	bool bKeepMapSun = false;
	// Globe-picker space spike flags: -GTWowNoFog (hide the height fog), -GTWowEV=<ev100> (fixed exposure),
	// -GTWowStars (emissive star shell that follows the camera), -GTWowStarNits=<emissive> (star brightness).
	bool bNoFog = false;
	bool bStars = false;
	double ForceEv = NAN;
	double StarNits = 15000.0;
	// Atmosphere tuning (CesiumSunSky properties): -GTWowAtmGroundKm=<CircumscribedGroundHeight>, -GTWowAP=<aerial perspective scale>,
	// -GTWowAtmH=<atmosphere height km>, -GTWowMie=<Mie scattering scale>.
	double AtmGroundKm = NAN, AerialScale = NAN, AtmHeightKm = NAN, MieScale = NAN;

	TArray<FGTWowView> Views;

	UPROPERTY() TObjectPtr<ACesiumGeoreference> Georeference;
	UPROPERTY() TObjectPtr<ACesium3DTileset> Terrain;
	UPROPERTY() TObjectPtr<ACesium3DTileset> Google;
	UPROPERTY() TObjectPtr<ACesiumSunSky> SunSky;
	UPROPERTY() TObjectPtr<ACameraActor> Camera;
	UPROPERTY() TObjectPtr<AActor> Fog;
	UPROPERTY() TObjectPtr<AActor> StarShell;

	EPhase Phase = EPhase::Boot;
	double PhaseTime = 0.0;
	double SettledFor = 0.0;
	double StopCheck = 0.0;
	int32 ViewIndex = -1;
	FString CurrentSite;
	int32 CaptureFrames = 0;
	int32 Captured = 0, Skipped = 0;
	TArray<double> FrameMs, GpuMs;
	bool bSettled = false;
	double WaitSeconds = 0.0;
	float ProgressAtCapture = 0.0f;
	TArray<FString> ViewFailures;   // load failures seen while this view was waiting (type and HTTP status only)
	TArray<FString> AllFailures;
	TArray<FString> Warnings;
	FDelegateHandle TilesetFailureHandle, OverlayFailureHandle;
	TSharedPtr<FThreadSafeBool, ESPMode::ThreadSafe> WatchdogStop;
};
