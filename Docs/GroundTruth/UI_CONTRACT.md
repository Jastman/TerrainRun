# Ground Truth: what the UI reads (WS6 contract with WS5, WS10, WS13 and WS15)

Status 2026-11-09, written by gt-ui against `Source/GroundTruth/Flow/GTFlowSnapshot.h` as gt-flow wrote it (about 11.4 KB, dated 11:21). The UI never writes to a snapshot, never reads a gamepad and never talks to the flight core: the flow director owns input, state and numbers, and the UI draws one frame from them. There is no interim struct: `FGTFlowSnapshot` is the view-model. What it lacks is carried by `FGTUIExtras` (declared in `UI/GTUILogic.h`); every extras field is optional and an empty or false field hides its element. Nothing is invented to fill a gap.

## 1. How the UI is driven

```cpp
#include "UI/GTUISubsystem.h"
...
FGTUIExtras Extras;                                   // optional data, see section 3
if (UGTUISubsystem* Ui = GetWorld()->GetSubsystem<UGTUISubsystem>())
{
	Ui->ShowFlow(this /* IGTFlowSnapshotSource, e.g. AGTFlowDirector */, Extras);
}
// later, or in EndPlay:
Ui->HideUI();
```

`ShowFlow` attaches one widget to the game viewport and reads `GetSnapshot()` every frame (the source must outlive the call or `HideUI` must be called first). Changing `Extras` while it runs: call `UGTUISubsystem::UpdateExtras(extras)` (no animation restart); calling `ShowFlow` again re-snaps the animation state. The subsystem exists in game and PIE worlds only, never in a commandlet or a dedicated server, and does nothing unless `ShowFlow` is called or `-GTUIGallery` is on the command line.

Two HUDs must not draw at once: while the UI is shown, set `gt.Greybox.Hud 0` (the developer overlay in `AGTGreyboxHUD`).

## 2. Fields of `FGTFlowSnapshot` the UI reads

Fields a state does not use may hold defaults; the UI checks `State` first.

| Field | Used by | Meaning to the UI |
|---|---|---|
| `State`, `StateSerial` | all | picks the screen; a new serial starts that screen's entrance animation once |
| `StateSeconds`, `StateLimitSeconds` | Drop | which third of the camera move (Orbit, Region, Arrival) is active, and the progress along it |
| `Aircraft[]` (`Id`, `bFinished`, `Name`, `ClassText`, `HandlingText`, `TerrainText`, `MissionLengthM`, `ParSeconds`, `ControlBar`, `SpeedBar`, `bIsDefault`, `bTerrainReady`, `bVectorLayersReady`, `bFacilitiesReady`, `bRelayReady`) | Choose, Brief | one card per entry with `bFinished` true; an unfinished entry is never drawn and the cards reflow (the flow should send only finished ones anyway; there is no "coming soon" state). `bVectorLayersReady` false means no chip and no legend line. `ControlBar` and `SpeedBar` are 0 to 1, drawn as 10 segments. The UI labels `ControlBar` AGILITY, because gt-flow fills it with how nimble the aircraft feels (`GTFDControlBar`: LANTERN 0.85, PETREL 0.55, HALCYON 0.80), not how forgiving it is; the storyboard's 4, 3, 2 of 5 "forgiving" ranking was dropped because it ranks aircraft as easy or hard. `SpeedBar` is log(1 + max speed) / log(216) from the same director |
| `SelectedIndex` | Choose | highlighted card; the frame glides when it changes |
| `AutoPickSecondsRemaining` | Choose | countdown text and bar while >= 0 (the bar assumes the 6 s of the storyboard); negative hides both |
| `Mission.bValid`, `AircraftName`, `MissionName` (only as a fallback), `ObjectiveText` | Drop, Brief, Fly, Debrief, Recap | titles and the objective sentence. The Brief and Drop title is a short visitor-facing name: the terrain type of the aircraft's card (`TerrainText`, for example "Fjord coast"), else the mission name with any "(...)" tag and "AIRCRAFT:" prefix removed; a developer label such as "(REAL TERRAIN)" is never shown. If a mission is real terrain but a fictional mission, say so in `FooterText`; `AircraftName` also resolves the aircraft (gauge range, prompts) once Choose is over |
| `Mission.RouteLengthM`, `ParSeconds`, `RadarMaxRangeM`, `bHasRadar` | Brief, Fly | the three numbers; the radar range reads "--" without a radar |
| `Mission.bSynthetic`, `Label` | Brief | a synthetic mission shows its own label above the numbers |
| `Mission.Attribution` | footer, every screen | the data credit for real terrain: small, low-contrast, wrapped text (up to three lines, shrunk not cut) in a strip above the ILLUSTRATIVE line, which is above the 72 px credit band left to the engine's widget; empty for synthetic missions |
| `Mission.Radar`, `Relay`, `Route`, `Structures`, `MapMin/Max East/North` | Brief, Fly, Scan, Debrief | the relay plan, the mini-map and the debrief map; with no extent set, the extent is taken from the route and the track |
| `Mission.bRadarFloorVisible`, `Lens`, `AutoLaunchSecondsRemaining` | Brief | prompt wording ("Radar floor on or off", "Lens . Exposure"), structure colours, the auto-launch clock |
| `Live.ClockSeconds`, `ParSeconds`, `DistanceToGoalM`, `AglM` (`bAglKnown`), `Position`, `HeadingDegrees`, `Prompts` | Fly | clock, objective distance, height above ground, mini-map arrow. `Live.Prompts` is IGNORED: its long strings overflow the pills, so the UI uses its own short labels and device-aware glyphs |
| `Live.bFloorKnown`, `bSeen`, `HiddenMarginM` | Fly | **positive means hidden**; number, colour, word, gauge side and the red edge |
| `Live.LockTimerSeconds`, `LockSeconds`, `LockFraction` | Fly | the lock banner (shown while seen, or while the timer is still above 0.05 s) |
| `Scan.Progress`, `StructuresRead`, `StructuresTotal`, `bPicked`, `PickedIndex`, `CameraDistanceM`, `Stage`, `ObjectiveClockSeconds` | Scan | sweep bar and count, the picked card (index into `Mission.Structures`), the active camera stage ("Approach", "Arc" or "Close", matched ignoring case) and its distance |
| `Debrief.bValid`, `Outcome`, `FlightSeconds`, `ParSeconds`, `ExposureSeconds`, `bHasClosestCall`, `ClosestCallM`, `SeenSegments`, `FacilitiesHidden`, `FacilitiesSeen`, `Track`, `ReplayTimeSeconds`, `ReplayRate`, `bReplayPlaying`, `Initials`, `InitialsCursor` | Debrief, Recap | the review screen. `ClosestCallM` is shown as a signed margin (positive hidden). `Track` points carry `bSeen` for the colour |
| `Debrief.bRankKnown`, `Rank` | Debrief, Recap | a rank is shown only when `bRankKnown` is true |
| `Capabilities[]` (`Id`, `Name`, `Sentence`, `Detail`, `bRendered`, `bTechnologyPreview`, `FirstSeenSeconds`, `LastSeenSeconds`) | Recap | times: (the window line on each card reads the FLIGHT clock (`FlightFirstSeconds`, `FlightLastSeconds`) when `bSeenInFlight` is true and says "In flight m:ss - m:ss"; without flight fields it falls back to the session clock and says "Session m:ss - m:ss"; both are omitted when zero. The Detail line is shown as sent except that the tiles card's "N tiles loaded at peak" is reworded "N tiles in view at peak" (the flow's count is a proxy: visible tile components, bytes not measured; gt-flow should change its own string to match, then the reword is a no-op): nothing is fixed text, the gallery's "0:00 - 1:27" is sample data; the numbers must be seconds of the visitor's own session or flight clock as gt-flow's log records them, so a 0:32 flight must not carry a 1:27) ; one card per entry with `bRendered`, in order, at most four, renumbered; splat entries are dropped by id (`splat`, `splats`, anything containing "splat") or by name; `Id == "vector"` is always marked "technology preview" |
| `TilesLoadedPeak` | Drop | the tile counter, hidden when 0 |
| `ShortCode` | Recap | the flight code, drawn as text; hidden when empty |
| `ErrorText` | all | drawn as a one-line notice at the top when non-empty |
| `FooterText` | all | the illustrative footer; an empty string falls back to the same words built into the UI |

Fields the UI ignores today: `Mission.MissionId`, `Start`, `Goal`, `AttractSeconds`, `StateSecondsRemaining`, `SessionId`, `Live.Speed`, `AltitudeM`, `ExposureSeconds`, `ContactCount`, `bAssistOn`, `bClockRunning`, the `Aircraft[]` fields `Description`, `MissionId`, `bSelected`, `bHoversAndStrafes`, `MissionName`, and `Debrief.Contacts`, `DistanceFlownM`, `HiddenSeconds`, `ClosestCallTimeSeconds`. The storyboard keeps speed off the Fly screen (speed shows in the camera and the sound first), so a speed number is not drawn.

## 3. What the snapshot does not carry: `FGTUIExtras`

| Field | Needed for | Who supplies it | Without it |
|---|---|---|---|
| `LeaderPages` (title, then rows of aircraft, initials, flight seconds, points) | Wall panel: one top-10 board per mission, rotating | leaderboard (real rows only) | the panel is not drawn |
| `bHasDropCamera`, `DropCameraAltitudeM` | Drop camera altitude readout | gt-flow's Drop camera (`Cameras/GTCinematicShots.h`) | the readout is not drawn; the three stage cards still advance by time |
| `DropVectorFeatures` | Drop "Vector features" counter with "technology preview" | WS13, when vector layers draw | not drawn (there are no vector layers yet) |
| `bMetadataFromTiles` | Scan card label "from tile metadata" instead of "structure data" | set true only when the picked structure really comes from a facilities tileset | the card says "structure data" (true for the placeholder compound) |
| `bShowEcosystemLine` | Wall line "Streaming the same 3D Tiles to Unreal, Unity, CesiumJS" | the orchestrator, after Jake or the Cesium and Bentley teams approve the claim | off |
| `bKeyboardActive` | prompt pills show keys (`A D`, `WASD`, `ENTER`) as the main glyph, the pad button as the small second line | gt-flow, set from the device the visitor last used | pad glyph with the keyboard words underneath |
| `bShowQuitHint` | "ESC TO QUIT" in the top left corner (also a click target, `QuitHint`) | gt-flow, development and windowed mode only | not shown (kiosk) |
| `GalleryHover`, `bGalleryCursor`, `GalleryCursorX/Y`, `GalleryTag`, `bGallerySwatches` | gallery only | the gallery | never set by the game |

## 4. What the UI needs next from the flow

1. Call `ShowFlow` (section 1) and hide the developer overlay.
2. Keep `StateSerial` incrementing on every state change (it is what starts an entrance).
3. `Aircraft[].bIsDefault` on the aircraft that starts after the auto-pick time (PETREL); `AutoPickSecondsRemaining` counting down from 6.
4. `Live.Prompts`: leave empty to use the UI's own table (fixed wing: Steer, Speed, Hug terrain; multirotor: Move and strafe, Turn, Climb and descend, matching the greybox controls); fill exactly three to override the labels (glyphs stay by position).
5. When there is a rank, set `bRankKnown`; until the leaderboard exists keep it false and nothing is shown as a rank.
6. If a capability did not render, leave `bRendered` false: the card disappears and the others renumber. A splat entry is never drawn even if rendered.

## 5. What the UI will not do

No input handling, no menus, no mouse, no pause, no difficulty wording, no "coming soon", no film references, no claim beyond what a field says. No QR image yet: the recap shows `ShortCode` as text (the QR client is WS15's, last; see `UI.md` section 8 for the layout note). No splat card at any time while splats are parked.

## 6. Mouse input (added 2026-11-09, Jake: the windowed game must work with a mouse too)

The interface is `Source/GroundTruth/UI/GTUIInput.h` (plain C++, tested): `EGTUITargetKind`, `FGTUITarget` (Kind, Index, Direction, Value), `IGTUIInputSink` with `OnUIPointerHover(target)` and `OnUIPointerClick(target)`, and `FGTUIHitList`. The header comment says which gamepad action each target equals; gt-flow implements the sink and makes each click do exactly that action. Register the sink with `UGTUISubsystem::SetInputSink(sink)` or the third argument of `ShowFlow`. Coordinates are design pixels (1920 x 1080); the sink never sees pixels, only targets. Layout of the bottom of every screen, the cursor rules (shown on Wall, Choose, Brief, Debrief and Recap; hidden in Drop, Fly and Scan) and the keyboard words are in `UI.md` section 2b. The UI draws its own hover highlight; the sink needs to react to clicks only (hover is for a flow that wants a hovered Choose card to move the selection).

## 7. Notes from gt-flow (WS5), 2026-11-09 (appended by gt-flow at the main session's request)

- **Visitor-facing mission name.** `Mission.DisplayName` is the short name to show (the mission's `display_name`, else its terrain type trimmed: "Fjord head", "Tight desert canyon"). `Mission.MissionName` now holds the same text, so screens that read it show the visitor name. The long developer label ("PETREL: Milford Sound head (real terrain, radar revision 2)") is only in `Mission.DeveloperName`, for logs: never draw it.
- **Capability windows.** Each `FGTCapabilityEntry` has `FirstSeenSeconds` and `LastSeenSeconds` on the SESSION clock and, when `bSeenInFlight`, `FlightFirstSeconds` and `FlightLastSeconds` on the FLIGHT clock (0 at launch, clipped to the flight). They are recorded times, not script values. A card that says "Seen 0:00 to 0:32" over the flight should use the flight pair; one that spans the whole visit should use the session pair.
- **Quit and kiosk.** `Snapshot.bKioskMode`, `Snapshot.bShowQuitHint` (true only in development mode) and `Snapshot.StaffExitProgress` (0 to 1 while the staff chord is held). The director also pushes `FGTUIExtras::bShowQuitHint` and `bKeyboardActive` through `UGTUISubsystem::UpdateExtras`. A click on the `QuitHint` target exits in development mode and does nothing in kiosk mode.
- **Pointer sink.** `AGTFlowDirector` implements `IGTUIInputSink` and is passed to `ShowFlow`. Hover only matters on Choose cards (it moves the selection). `PromptB` does nothing yet. The initials letter target with Direction 0 only moves the cursor.
- **Wall proximity (new, 2026-11-09, corridor missions only).** `Snapshot.Live.Wall` (`FGTWallLive`) carries the cue for the Fly HUD, from the project's own corridor data (never Google geometry). `Wall.bCorridor` false means the mission has no corridor block: draw nothing. Otherwise: `Cue` (None, Warning, Alert, NearMiss; `LeftCue` and `RightCue` per side), `CueSide` (-1 left, +1 right, 0 none) for where to draw it, `LeftClearanceM` / `RightClearanceM` and `LeftSeconds` / `RightSeconds` (valid only where `bLeftWall` / `bRightWall` is true; a wall below the aircraft does not block), `WidthM`, `AssistAuthority` (0 to 1; show nothing under about 0.05), `NearMisses`, `WallContacts`, and the display-only close-and-hidden term `CloseHiddenSeconds` / `ClosePoints` (it does not change the ranking). The cue levels already include hysteresis and a 0.3 s hold, so the UI can draw them directly without flicker. Thresholds, in seconds of travel to the wall: warning 2.4, alert 1.2, near miss 0.5. `Debrief` has `bCorridor`, `WallContacts`, `NearMisses`, `CloseHiddenSeconds`, `BestCloseStreakSeconds`, `ClosePoints`, `MinWallClearanceM`; show them only when `bCorridor`. A wall contact also increments `Live.ContactCount` (a bounce, no teleport). The capability log gets a `project_corridor` block in its JSON, and it never becomes a card. No Build.cs change.
