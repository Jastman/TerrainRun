// TERRAIN RUN ARCADE: the Unreal side of the status beacon behind the cabinet's overnight self-update (the rules are Arcade/GTArcadeStatus.h, plain C++ and tested; the contract
// with the launcher is Docs/GroundTruth/ARCADE_RELEASE.md, "Never mid-play").
//
// Opt-in: it exists only when the game is started with -GTArcadeStatus (the arcade launcher passes it). Every other run of the exe writes no status and takes no quit request.
// When on, it
//   - writes <Saved>/arcade_status.json every 10 s and at once on a change (state, seconds since anybody touched the cabinet, UTC time, process id),
//   - looks for <Saved>/arcade_quit.flag once a second, only while nobody is playing (the Wall, or the attract flight the Wall starts by itself),
//   - and, for a request its own state agrees with, leaves through the engine's orderly exit the next time the flow is on the Wall. A touch before that cancels the request.
// It needs no hook in the flow director: it reads the director's public snapshot (IGTFlowSnapshotSource) and counts raw input events before anybody else sees them (it never
// consumes one). -GTArcadeQuitFloor=<seconds> lowers the game's own 120 s idle floor, for tests of the whole cycle only.
// The Cesium ion tokens are never read or logged here.

#pragma once

#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "GTArcadeStatusSubsystem.generated.h"

UCLASS()
class GROUNDTRUTH_API UGTArcadeStatusSubsystem : public UGameInstanceSubsystem
{
	GENERATED_BODY()

public:
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

private:
	/** Every frame, in real time (the core ticker): between two attract flights the Wall lasts one frame, and that frame is where an accepted request ends the game. */
	bool TickBeacon(float DeltaSeconds);
	/** False when the file could not be replaced (a reader had it open at that instant): the caller tries again shortly. */
	bool WriteStatus(bool bExiting);
	void ReadQuitFlag();

	struct FState;
	TSharedPtr<FState> State;
	FTSTicker::FDelegateHandle TickHandle;
};
