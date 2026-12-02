// Ground Truth - WS14 (gt-splat). Spike S director: one actor that runs the whole splat spike unattended.
// Owned by gt-splat. See Docs/GroundTruth/SPIKE_SPLATS.md for the run commands and what each phase proves.
//
// TEST STAND-IN, NOT FOR BOOTH. The tilesets this spike loads (ion 6136402 primary, 5011045 second) are test-only
// stand-ins: never in a booth screenshot, recap, capability card shown to visitors or provenance entry. Every output
// file and screenshot this actor writes is prefixed and labelled accordingly, and an on-screen watermark is drawn.
//
// Phases (each logged with the prefix "GTSPLAT"):
//  1 Boot      georeference at the relay site (or the level's own, in mission-map mode), Cesium World Terrain plus
//              imagery and a sun if the level has none; optional terrain height sampling and pad-slope check.
//  2 Place     spawn the splat tileset (root Movable), wait for its root tile, re-anchor it to the site with the
//              actor transform (scale, up axis and heading from data); optional terrain hole under the footprint.
//  3 Prewarm   camera parked at the site's pre-warm distance; time to first rendered splat and to load complete.
//  4 Sweep     orbit at the sweep radius; Maximum Screen Space Error stepped through the list; frame time and splat
//              counts per step.
//  5 Descent   orbit from the start radius down to the end radius at each descent SSE; LOD trace every 0.25 s.
//  6 Occlusion fixed camera; a box stand-in for the aircraft passes in front of and behind the scan; a grazing
//              camera with terrain in front; then height fog on; then fog plus a spike-only colour grade (an
//              unbound post-process volume this actor spawns and destroys). Screenshots only (judged by a person).
//  7 Finish    post-effect scope closed and verified restored; results JSON, frame CSV, capability-log event.
//
// The post-effect scope (UGTSplatPostScopeComponent) is open from Prewarm to the end of Occlusion.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Showcase/Splat/GTSplatTypes.h"
#include "GTSplatSpikeDirector.generated.h"

class ACameraActor;
class ACesium3DTileset;
class ACesiumCartographicPolygon;
class ACesiumGeoreference;
class AExponentialHeightFog;
class APostProcessVolume;
class AStaticMeshActor;
class UGTSplatPostScopeComponent;
struct FCesiumSampleHeightResult;
struct FCesium3DTilesetLoadFailureDetails;

// Plain C++ helper types (not reflected).
enum class EGTSplatSpikePhase : uint8
{
	Boot,
	WaitHeight,
	Baseline,
	Place,
	Prewarm,
	Sweep,
	Descent,
	Occlusion,
	Finish,
	Done,
	Failed
};

struct FGTSplatSpikeTilesetEntry
{
	FString Id;
	int64 IonAssetId = 0;
	bool bTestStandIn = true;
	bool bLodHierarchyExpected = false;
	FString Notes;
	FGTSplatSourceAnchor Anchor;
};

struct FGTSplatSpikeRunParams
{
	TArray<double> SseSweep = {64.0, 48.0, 32.0, 24.0, 16.0, 8.0};
	double SweepRadiusM = 128.0;
	double SettleSeconds = 4.0;
	double MeasureSeconds = 6.0;
	TArray<double> DescentSse = {24.0, 16.0};
	double DescentStartM = 128.0;
	double DescentEndM = 30.0;
	double DescentSeconds = 20.0;
	double HoldSeconds = 5.0;
	double OrbitDegPerSecond = 12.0;
	double ElevationDeg = 25.0;
	double PrewarmTimeoutSeconds = 60.0;
	double RootTimeoutSeconds = 60.0;
	int64 TerrainIonAssetId = 1;
	int64 ImageryIonAssetId = 2;
	bool bOcclusionTest = true;
	double OcclusionCameraDistanceM = 80.0;
	double PlayablePercentile95Ms = 33.3;
	double FocusUpM = 0.0; // camera focus height above the anchor; 0 = automatic from the box
	int32 DumpPoints = 20000; // placement-analysis subsample written after load; 0 = off
	bool bAnalyzeOnly = false; // stop after the point dump (placement analysis run)
	bool bBaseline = true; // orbit without splats first, for a frame-time baseline
	double BoothPercentile95Ms = 16.7;
};

struct FGTSplatSpikeFrameSample
{
	double T = 0.0;
	FString Phase;
	double Sse = 0.0;
	double RadiusM = 0.0;
	double FrameMs = 0.0;
	double GameMs = 0.0;
	double RenderMs = 0.0;
	double GpuMs = 0.0;
	FGTSplatFrameStats Stats;
	int64 Resident = -1;
	bool bScreenshotFrame = false; // a screenshot was captured on or just before this frame; excluded from timing
};

struct FGTSplatSpikeStepResult
{
	FString Name;
	double Sse = 0.0;
	double RadiusM = 0.0;
	int32 Frames = 0;
	int32 ExcludedScreenshotFrames = 0;
	double AvgMs = 0.0;
	double P95Ms = 0.0;
	double MaxMs = 0.0;
	double AvgGpuMs = 0.0;
	int64 PeakSplatsRendered = 0;
	int64 PeakResident = -1;
	int32 DeepestRenderedDepth = 0;
	int32 MaxDepthVisited = 0;
	int32 MaxTilesRendered = 0;
};

UCLASS()
class GROUNDTRUTH_API AGTSplatSpikeDirector : public AActor
{
	GENERATED_BODY()

public:
	AGTSplatSpikeDirector();

	/** Spike data file, relative to the project Content folder. Command line: -GTSplatData=<absolute path>. */
	UPROPERTY(EditAnywhere, Category = "GroundTruth|Splat")
	FString DataFile = TEXT("GroundTruth/Showcase/Splat/Data/splat_spike.json");

	/** Tileset entry id in the data file; empty = the entry marked primary. Command line: -GTSplatTileset=<id>. */
	UPROPERTY(EditAnywhere, Category = "GroundTruth|Splat")
	FString TilesetEntryId;

	/** Site id in the data file; empty = the first site. Command line: -GTSplatSite=<id>. */
	UPROPERTY(EditAnywhere, Category = "GroundTruth|Splat")
	FString SiteId;

	/** Quit the process when finished. Command line: -GTSplatQuit. */
	UPROPERTY(EditAnywhere, Category = "GroundTruth|Splat")
	bool bQuitWhenDone = false;

	/** Take labelled screenshots at the key moments. Command line: -GTSplatNoShots turns them off. */
	UPROPERTY(EditAnywhere, Category = "GroundTruth|Splat")
	bool bTakeScreenshots = true;

	UPROPERTY(VisibleAnywhere, Category = "GroundTruth|Splat")
	TObjectPtr<UGTSplatPostScopeComponent> PostScope;

	virtual void BeginPlay() override;
	virtual void Tick(float DeltaSeconds) override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

private:
	// Setup and data.
	bool LoadData(FString& OutError);
	void ParseCommandLine();
	void BootWorld();
	void SpawnSplatTileset();
	void RequestSiteHeight();
	void OnSiteHeightsSampled(ACesium3DTileset* Tileset, const TArray<FCesiumSampleHeightResult>& Results, const TArray<FString>& Warnings);
	void CreateTerrainHole();
	void OnLoadFailure(const FCesium3DTilesetLoadFailureDetails& Details);

	// Per-frame helpers.
	FVector SiteUnreal() const;
	void SiteAxes(FVector& OutEast, FVector& OutSouth, FVector& OutUp) const;
	void PlaceCamera(double DistanceM, double AzimuthDeg, double ElevationDeg, double FocusUpM);
	void RecordFrame(float DeltaSeconds, const FString& PhaseName, double RadiusM);
	FGTSplatSpikeStepResult Summarize(const FString& Name, int32 FirstSample, double Sse, double RadiusM) const;
	void Shot(const FString& Name);
	void DrawWatermark() const;
	void Fail(const FString& Reason);
	void FinishRun();
	FString OutputPath(const FString& FileName) const;
	double FocusUpM() const;

	// Data.
	FGTSplatSpikeTilesetEntry Entry;
	FGTSplatSite Site;
	FGTSplatSpikeRunParams Run;
	TArray<FGTSplatProxy> Proxies;
	bool bAutoBboxProxy = false;
	bool bMissionMapMode = false;

	// World.
	UPROPERTY(Transient) TObjectPtr<ACesiumGeoreference> Georeference;
	UPROPERTY(Transient) TObjectPtr<ACesium3DTileset> Terrain;
	UPROPERTY(Transient) TObjectPtr<ACesium3DTileset> SplatTileset;
	UPROPERTY(Transient) TObjectPtr<ACameraActor> Camera;
	UPROPERTY(Transient) TObjectPtr<ACesiumCartographicPolygon> HolePolygon;
	UPROPERTY(Transient) TObjectPtr<AStaticMeshActor> AircraftStandIn;
	UPROPERTY(Transient) TObjectPtr<AExponentialHeightFog> Fog;
	UPROPERTY(Transient) TObjectPtr<APostProcessVolume> Grade;

	// State.
	EGTSplatSpikePhase Phase = EGTSplatSpikePhase::Boot;
	double RunTime = 0.0;
	double PhaseTime = 0.0;
	double OrbitAzimuthDeg = 0.0;
	int32 StepIndex = 0;
	int32 StepFirstSample = 0;
	bool bStepMeasuring = false;
	int32 SubStep = 0;
	bool bHeightReady = false;
	bool bPlaced = false;
	FTransform AppliedTransform;
	FVector SourceAnchorEcef = FVector::ZeroVector;
	FVector SourceCenterEcef = FVector::ZeroVector;
	FVector SourceHalfExtents = FVector::ZeroVector;
	bool bSourceGeoreferenced = false;
	double PadSlopeMaxDeltaM = -1.0;
	TArray<double> PadHeights;
	double PrewarmStartTime = -1.0;
	double FirstSplatTime = -1.0;
	double LoadCompleteTime = -1.0;
	double RootReadyTime = -1.0;
	double ScopeOpenTime = -1.0;
	double ScopeCloseTime = -1.0;
	bool bScopeRestored = false;
	FString ScopeReport;
	FString ScopeApplied;
	FString FailReason;
	TArray<FString> LoadFailures;
	FDelegateHandle LoadFailureHandle;
	FString RunStamp;
	TArray<FGTSplatSpikeFrameSample> Samples;
	TArray<FGTSplatSpikeStepResult> SweepResults;
	TArray<FGTSplatSpikeStepResult> BaselineResults;
	int32 ScreenshotCooldownFrames = 0;
	FString PointDumpSummary;
	FString PointDumpFile;
	TArray<FGTSplatSpikeStepResult> DescentResults;
	TArray<FString> LodTrace;
	TArray<FString> ShotsTaken;
	TArray<FString> RegistrationLines;
	double NextTraceTime = 0.0;
	int64 PeakSplatsRendered = 0;
	int64 PeakResident = -1;
	int32 DeepestRenderedDepthSeen = 0;
};
