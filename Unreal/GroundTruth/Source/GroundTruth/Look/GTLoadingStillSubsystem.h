// Ground Truth - loading-screen stills (WINDOWS-REVIEW 2026-11-29, Jake: "for loading of each mission, have a static high def cinematic render of the
// terrain the player is about to fly, in the background of the loading screen. no ui, in-game objects, etc. just the cesium terrain").
//
// A tool, not part of play. Start the packaged game on a mission map with
//   GroundTruth.exe /Game/GroundTruth/Maps/<map> -GTLoadingStill=<mission_id> -GTLoadingAircraft=<PETREL|LANTERN|HALCYON> -windowed -ResX=1280 -ResY=720
// and this subsystem: loads that mission on the pawn, removes the flow director, hides everything that is not Cesium terrain (aircraft, gates, rings, floor,
// relay compound, markers), puts a cinematic camera behind the mission start looking along the route, tightens the tileset screen-space error, waits until
// every visible tileset reports 100 percent loaded, takes a 3840x2160 HighResShot (no UI, so no HUD and no credits widget) to
// <out>/<mission_id>.png and quits. The loading screen then shows <mission_id>.png from Content/GroundTruthData/UI/Loading/ behind its title and bar.
//
// Optional flags: -GTLoadingOut=<absolute dir> (default Saved/LoadingStills), -GTStillBack=<m behind the start, 420>, -GTStillAgl=<m above the start ground,
// 330>, -GTStillAhead=<m ahead of the start that the camera aims at, 2200>, -GTStillAimUp=<m above ground at the aim point, 0>, -GTStillFov=<deg, 58>,
// -GTStillYaw=<deg added to the heading, 0>, -GTStillSSE=<tileset screen-space error, 2>, -GTStillTimeout=<s, 300>, -GTDumpUnbuilt (also runs
// DumpUnbuiltLightInteractions once the camera is placed, to find what the "LIGHTING NEEDS TO BE REBUILT" overlay is counting).
// The ion token is never read or logged here (the GroundTruth module puts it in memory at start).

#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "GTLoadingStillSubsystem.generated.h"

class ACameraActor;
class AGTGreyboxPawn;

UCLASS()
class GROUNDTRUTH_API UGTLoadingStillSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;

private:
	enum class EStage : uint8 { WaitPawn, Frame, Settle, Shot, Done };

	bool PlaceCamera(AGTGreyboxPawn& Pawn);
	void HideEverythingButTerrain() const;
	float MinTilesetProgress(int32& OutCount) const;
	void Quit(const TCHAR* Why);

	EStage Stage = EStage::WaitPawn;
	double Clock = 0.0;
	double StageClock = 0.0;
	double StableClock = 0.0;
	double HideClock = 0.0;
	bool bLoadRequested = false;
	bool bDumped = false;
	bool bScreenMessagesOff = false;
	FString MissionId;
	FString AircraftName;
	FString OutDir;

	UPROPERTY(Transient)
	TObjectPtr<ACameraActor> Camera;
};
