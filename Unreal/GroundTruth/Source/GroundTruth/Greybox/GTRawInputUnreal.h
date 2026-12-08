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

/**
 * ARCADE (ARCADE.md feature 2): true while the CABINET input profile is on. On by default in this build (GTArcade::kInputProfile, Arcade/GTArcadeProfile.h);
 * -GTInputProfile=booth turns it off for one run (the booth's keyboard, pad and Esc exactly as before), -GTInputProfile=arcade says the default out loud.
 * While it is on GTFillRawInput
 *   - reads the KEYBOARD only through the key-map table (Arcade/GTArcadeKeyMap.h: the EXPECTED MAME defaults, every row UNVERIFIED until -GTKeyLog has been run on the unit)
 *     into the ArcP1.. / ArcP2.. / ArcAdmin.. controls, so a plain keyboard is a stand-in for the cabinet (arrows = P1's stick, LCtrl = P1 button 1, R F D G = P2's stick ...);
 *   - keeps the gamepad as the development fallback, and a key the table does not use stays what it was in the arcade build: a start press and nothing else;
 *   - sets FGTRawInput::bArcadeProfile, which is what makes the mappers translate the cabinet (Arcade/GTArcadeInputFold.h) and the quit guard ignore Esc.
 * The first call also turns off the engine's own Alt+Enter full-screen toggle for the run: LAlt and Enter are two of the cabinet's buttons.
 * -GTArcadeInputLog (checks only) writes what the per-player mapper (Arcade/GTArcadeInput.h) makes of every frame to the log as GTARCIN lines.
 */
bool GTArcadeCabinetProfileOn();

/** ARCADE: true while the key logger (-GTKeyLog, Arcade/GTArcadeInputKeyLogSubsystem.h) owns the devices. GTFillRawInput then reports nothing held, so the game under it rests. */
bool GTArcadeKeyLogOn();
