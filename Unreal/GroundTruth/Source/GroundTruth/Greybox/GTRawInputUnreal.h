#pragma once

#include "CoreMinimal.h"

#include "Flow/GTInputLayer.h"

class APlayerController;

/**
 * Fills the input layer's raw device state from the player controller: gamepad (Xbox names: Start is Gamepad_Special_Right, Back is
 * Gamepad_Special_Left), keyboard and analog sticks and triggers. Mouse and touch do not come through here: the UI reports pointer
 * targets through IGTFlowPointerSink.
 *
 * Mac note: Unreal on macOS reports the physical Command key as Control and the physical Control key as Command. Either counts as Ctrl
 * here, so the staff chord is the physical Control key + Shift + Q (do NOT use Command + Shift + Q: macOS itself uses it to log out).
 */
void GTFillRawInput(const APlayerController* Controller, FGTRawInput& OutRaw);

/**
 * An overlay laid over every GTFillRawInput result (2026-11-10): the scripted gamepad pilot (-GTInputScript=, Flow/GTInputScript.h) installs one
 * so its timed buttons, keys and axes reach the flow and the flight through exactly the visitor's path. Empty = none (the default). Game thread.
 */
void GTSetRawInputOverlay(TFunction<void(FGTRawInput&)> Overlay);
