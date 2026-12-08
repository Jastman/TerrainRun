// TERRAIN RUN ARCADE: the key logger (ARCADE.md hardware note and task 2: "verify the real key map on the unit first"). The Unreal side of Arcade/GTArcadeInputKeyLog.h.
//
// Opt-in: it exists only when the game is started with -GTKeyLog. Then
//   - it sees every key, mouse button, wheel step, pointer move and analog axis BEFORE the game does and consumes it, so nothing under it reacts (GTFillRawInput also
//     reports nothing held while it is on);
//   - every key going down or up is one GTKEYLOG line in the game log and in <Saved>/arcade_keylog.txt, with Unreal's key name (LeftControl and RightControl, LeftAlt and
//     RightAlt, LeftShift and RightShift are different keys), the Windows virtual key code, the keys held at that moment, and the control the key-map table
//     (Arcade/GTArcadeKeyMap.h) EXPECTS that key to be;
//   - the screen is black and shows only the key names, numbered in the order first pressed, a held key bright; nothing else, and nothing moves when a key goes down;
//   - holding any one key for 3 s ends the session (no key is reserved for leaving, because no key of the cabinet is known yet): the summary and a row by row check of the
//     table are written, and the game exits.
// How to use it: windows\Run-ArcadeKeyLog.ps1 (5 lines at its top).
// It needs no Cesium ion token and never reads one.

#pragma once

#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "GTArcadeInputKeyLogSubsystem.generated.h"

UCLASS()
class GROUNDTRUTH_API UGTArcadeInputKeyLogSubsystem : public UGameInstanceSubsystem
{
	GENERATED_BODY()

public:
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

private:
	/** Every frame, in real time (the core ticker): keeps the screen on top, times the held keys and ends the session. */
	bool TickKeyLog(float DeltaSeconds);
	void WriteReport();

	struct FState;
	TSharedPtr<FState> State;
	FTSTicker::FDelegateHandle TickHandle;
};
