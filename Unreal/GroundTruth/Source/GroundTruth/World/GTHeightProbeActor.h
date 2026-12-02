// Ground Truth - WS4 (gt-world). Terrain height probe: what does Cesium for Unreal RENDER at these points?
//
// Started by UGTHeightProbeSubsystem when the process has -GTHeightProbe=<points json>. The actor boots a georeference and
// Cesium World Terrain (ion asset 1; the credential is the one GroundTruth.cpp puts in the default ion server in memory, this
// file never reads or logs it), samples the most-detailed terrain height at every point with ACesium3DTileset::
// SampleHeightMostDetailed (the same call gt-splat's spike director uses), optionally compares with a FOBHGT1 raster, writes a
// results JSON and quits. Run it in a standalone game (-game), not the editor: in the editor with -unattended the tiles did not
// stream. Command line:
//   -GTHeightProbe=<abs path>          points file: {"points":[{"id":"a","lon":167.9,"lat":-44.6}, ...]} or a bare array
//   -GTHeightProbeRaster=<abs path>    optional FOBHGT1 raster (row 0 north, WGS84 ellipsoidal): adds raster_m and diff_m per point
//   -GTHeightProbeOut=<abs path>       results file (default <Project>/Saved/GroundTruth/height_probe_<UTC stamp>.json)
//   -GTHeightProbeTimeout=<seconds>    give up waiting for the samples (default 180)
//   -GTHeightProbeKeepOpen             do not quit when finished
// Exit code: 0 = every point sampled, 3 = something failed (timeout, load failure, unsampled points; the results file says which).
// Tileset load failures are logged as type and HTTP status only (messages can contain request URLs).

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Radar/GTHeightGridIO.h"
#include "GTHeightProbeActor.generated.h"

class ACesium3DTileset;
class ACesiumGeoreference;
struct FCesiumSampleHeightResult;
struct FCesium3DTilesetLoadFailureDetails;

struct FGTHeightProbePoint
{
	FString Id;
	double LonDeg = 0.0;
	double LatDeg = 0.0;
	bool bSampled = false;
	double SampledHeightM = 0.0;
	bool bHasRaster = false;
	double RasterHeightM = 0.0;
};

UCLASS()
class GROUNDTRUTH_API AGTHeightProbeActor : public AActor
{
	GENERATED_BODY()

public:
	AGTHeightProbeActor();

	virtual void BeginPlay() override;
	virtual void Tick(float DeltaSeconds) override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

	/** Parses a points file's text. Public and static so it can be checked without a world. False with Error set on a bad file. */
	static bool ParsePoints(const FString& JsonText, TArray<FGTHeightProbePoint>& OutPoints, FString& OutError);

	/** Fills RasterHeightM for every point the raster covers. Returns the number covered. */
	static int32 AttachRaster(const FGTGeoGrid& Grid, TArray<FGTHeightProbePoint>& Points);

	/** The results document (see the header comment of this file). */
	static FString BuildResultsJson(const TArray<FGTHeightProbePoint>& Points, const FString& PointsFile, const FString& RasterFile,
		const FGTGeoGrid* Grid, bool bOk, const FString& FailReason, int32 TilesetFailures, int32 SampleWarnings, double Seconds);

private:
	void OnSampled(ACesium3DTileset* Tileset, const TArray<FCesiumSampleHeightResult>& Results, const TArray<FString>& Warnings);
	void OnLoadFailure(const FCesium3DTilesetLoadFailureDetails& Details);
	void Finish(bool bOk, const FString& FailReason);
	void Fail(const FString& Reason);

	UPROPERTY(Transient) TObjectPtr<ACesiumGeoreference> Georeference;
	UPROPERTY(Transient) TObjectPtr<ACesium3DTileset> Terrain;

	TArray<FGTHeightProbePoint> Points;
	FGTGeoGrid Raster;
	bool bHasRaster = false;
	FString PointsFile;
	FString RasterFile;
	FString OutFile;
	double TimeoutSeconds = 180.0;
	bool bKeepOpen = false;
	bool bRequested = false;
	bool bFinished = false;
	int32 TilesetFailures = 0;
	int32 SampleWarnings = 0;
	double StartSeconds = 0.0;
	double LastProgressLog = 0.0;
	FDelegateHandle LoadFailureHandle;
};
