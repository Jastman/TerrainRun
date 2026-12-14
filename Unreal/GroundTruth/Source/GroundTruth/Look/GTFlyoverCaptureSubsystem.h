// TERRAIN RUN ARCADE, loading cutscenes (Docs/GroundTruth/ARCADE_CUTSCENES.md): a tool that renders a place's flyover clip frame by frame. Not part of play.
//
//   TerrainRunARCADE.exe -GTFlyover=matterhorn -dumpmovie -windowed -ResX=1920 -ResY=1080 -NoVSync -GTNoAudio [-GTFlyoverOut=<dir>] [-GTFlyoverFps=30] [-GTFlyoverStep=<n>]
//
// It removes the flow director (no UI, no menus), moves the Cesium georeference to the place, spawns the Google Photorealistic 3D Tiles (picture only, as Free Fly does) and suspends
// every other tileset, puts the sun where the path asks (Arcade/GTArcadeFlyover.h), samples the ground of the picture's own tiles along the track, and then flies the scripted camera:
// every frame the camera is HELD until every tileset reports 100 percent loaded for a few ticks (so there is no pop-in whatever the PC's speed), then one UI-free frame is saved
// (<out>/frames/f_000000.png) and the camera moves on by exactly 1/fps seconds. -GTFlyoverStep=n saves every n-th frame only (a quick preview of the path).
// Needs -dumpmovie (the same reason as Flow/GTWallCapture.h: the per-frame read-back needs the viewport rendered to its own target). The ion token is never read or logged here.

#pragma once

#include "CoreMinimal.h"
#include "Arcade/GTArcadeFlyover.h"
#include "Subsystems/WorldSubsystem.h"
#include "GTFlyoverCaptureSubsystem.generated.h"

class ACameraActor;
class ACesium3DTileset;
class ACesiumGeoreference;
struct FCesiumSampleHeightResult;

UCLASS()
class GROUNDTRUTH_API UGTFlyoverCaptureSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;

private:
	enum class EStage : uint8 { Setup, Sampling, Warm, Shoot, Done };

	bool SetupWorld();
	void RequestGround();
	void OnGround(ACesium3DTileset* Tileset, const TArray<FCesiumSampleHeightResult>& Results, const TArray<FString>& Warnings);
	void RequestSnap();
	void OnSnap(ACesium3DTileset* Tileset, const TArray<FCesiumSampleHeightResult>& Results, const TArray<FString>& Warnings);
	void RequestClear();
	void OnClear(ACesium3DTileset* Tileset, const TArray<FCesiumSampleHeightResult>& Results, const TArray<FString>& Warnings);
	void RequestVerify();
	void OnVerify(ACesium3DTileset* Tileset, const TArray<FCesiumSampleHeightResult>& Results, const TArray<FString>& Warnings);
	void PlaceCamera(double T);
	void HideEverythingButTerrain() const;
	float MinTilesetProgress(int32& OutCount) const;
	void Quit(const TCHAR* Why);

	EStage Stage = EStage::Setup;
	double Clock = 0.0;
	double StageClock = 0.0;
	double StableClock = 0.0;
	double HideClock = 0.0;
	double FrameWait = 0.0;
	int32 StableTicks = 0;
	int32 Frame = 0;
	int32 Saved = 0;
	int32 TotalFrames = 0;
	int32 Step = 1;
	int32 HeldFrames = 0;
	double Fps = 30.0;
	double HoldSecondsTotal = 0.0;
	double WorstHoldSeconds = 0.0;
	bool bGroundRequested = false;
	bool bGroundReady = false;
	bool bVerifyRequested = false;
	bool bVerifyDone = false;
	bool bScreenMessagesOff = false;
	bool bBegun = false;
	bool bPoseApplied = false;
	FString PlaceId;
	FString OutDir;
	GTArcade::Flyover::FSpec Spec;   // a copy of the place's path: street-following paths are adjusted to the tiles at capture time
	TArray<double> Profile;       // ellipsoidal ground along the track (see GTArcadeFlyover.h)

	UPROPERTY(Transient)
	TObjectPtr<ACameraActor> Camera;
	UPROPERTY(Transient)
	TObjectPtr<ACesium3DTileset> Google;
	UPROPERTY(Transient)
	TObjectPtr<ACesiumGeoreference> Geo;
};
