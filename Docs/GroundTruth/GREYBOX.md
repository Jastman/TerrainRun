# Ground Truth: Gate 1 greybox (WS5, gt-flow)

Status 2026-11-09. Owner: session gt-flow. The greybox is the thin Unreal shell around the pure flight core (`FLIGHT.md`): it flies one aircraft over one mission, with the baked radar floor, the lock timer and a chase camera, and shows a minimal HUD. All aircraft behaviour is fictional and illustrative; the synthetic radar floor is illustrative and is not a real radar.

**Verification level, read this first.** The plain-C++ parts have tests that were run (section 6). The Unreal-facing C++ was NOT built by UBT and was NOT run in the editor. It was syntax-checked with clang against the real UE 5.8 headers using the compile flags UBT wrote for this module (including `-Werror`, `-Wshadow`, `-Wundef`), with hand-made stand-ins for the UHT `.generated.h` files (section 6). That catches wrong names, signatures and types; it does not catch UHT, link or runtime problems.

## 1. What exists

| Area | Files (under `Unreal/GroundTruth/Source/GroundTruth/`) | Kind |
|---|---|---|
| FOBHGT1 reader, ENU frame, resampling | `Radar/GTHeightGridIO.{h,cpp}` | plain C++, tested |
| Mission loader and a small JSON reader | `Greybox/GTGreyboxMission.h` (header-only) | plain C++, tested |
| Chase camera (ENU frame, no Unreal types) | `Cameras/GTChaseCamera.h` (header-only) | plain C++, tested |
| Flow: Ready, Flying, Ended, restart, timeouts | `Flow/GTGreyboxFlow.h` (header-only) | plain C++, tested |
| Core ENU to Unreal world through the Cesium georeference | `Greybox/GTGeoMapper.{h,cpp}` | Unreal, syntax-checked only |
| Console variables | `Greybox/GTGreyboxSettings.{h,cpp}` | Unreal, syntax-checked only |
| Pawn: input, core, stand-in aircraft, chase camera | `Greybox/GTGreyboxPawn.{h,cpp}` (`AGTGreyboxPawn`) | Unreal, syntax-checked only |
| HUD (canvas text and rectangles) | `Greybox/GTGreyboxHUD.{h,cpp}` (`AGTGreyboxHUD`) | Unreal, syntax-checked only |
| Game mode | `Flow/GTGreyboxGameMode.{h,cpp}` (`AGTGreyboxGameMode`, script path `/Script/GroundTruth.GTGreyboxGameMode`) | Unreal, syntax-checked only |
| Tests | `Source/GroundTruthTests/Test_HeightGridIO.cpp`, `Test_Greybox.cpp` (new files; WS3's runner picks them up by its `*.cpp` glob, no edit to any WS3 file) | plain C++ |

No module dependency or Config change is needed: everything uses modules already in `GroundTruth.Build.cs` (Core, CoreUObject, Engine, InputCore, CesiumRuntime). The mission loader has its own JSON reader, so the `Json` module is not used.

## 2. How to run it

1. Build the editor target as usual (the orchestrator does this). `Config/missions.json` must exist (`Scripts/world_gen_missions.py --write`, WS4); the baked rasters are under `Content/GroundTruthData/RadarFloor/synthetic/`.
2. Open a mission map from WS4 (`/Game/GroundTruth/Maps/GT_Petrel`, see `WORLD.md`) and use the greybox game mode, either as the level's GameMode Override or by URL:
   `UnrealEditor GroundTruth.uproject /Game/GroundTruth/Maps/GT_Petrel?game=/Script/GroundTruth.GTGreyboxGameMode -game` (add `?Aircraft=HALCYON` to pick another aircraft). `-game` or Play in Editor both work; the level needs a `CesiumGeoreference` (WS4's maps have one). In a level that was not built for the mission the greybox moves the georeference origin to the mission anchor for that session (never saved) and logs a warning.
3. The token comes from `CESIUM_ION_TOKEN` as the module already does; the greybox never reads or prints it.

Console variables (set with `-ExecCmds="gt.Aircraft HALCYON"` or in the console; `GTGreyboxSettings.h`):

| Variable | Meaning |
|---|---|
| `gt.Aircraft` | `LANTERN`, `PETREL` (default) or `HALCYON`. MOTH, the spare, has no mission yet. |
| `gt.Mission` | A `mission_id` from `missions.json`; the mission decides the aircraft. |
| `gt.Greybox.Assist` | 1 (default) terrain-hug assist on, 0 off. |
| `gt.Greybox.ReadyTimeout`, `gt.Greybox.EndedTimeout` | Seconds before the Ready screen launches, or a finished run restarts, by itself (0 = wait for a button; the unattended-booth timeouts of WS5 later). |
| `gt.Greybox.SnapGeoreferenceKm` | Move the level's georeference origin to the mission anchor if it is farther than this (default 20). |
| `gt.Greybox.Hud` | 0 hides the HUD. |

Controls (polled directly from the player controller, so no input assets are needed):

| | Fixed wing (PETREL, HALCYON) | Multirotor (LANTERN) |
|---|---|---|
| Gamepad | left stick X banks, left stick Y moves the preferred height above ground, triggers faster and slower, right stick X also banks | left stick moves and strafes, right stick X turns, triggers climb and descend |
| Keyboard | A/D or arrows bank, W/S height, E faster, Q slower | WASD move and strafe, Q/E turn, Space and Shift up and down |
| Both | A button, Space or Enter launches and restarts; 1, 2, 3 or D-pad left and right choose LANTERN, PETREL, HALCYON while not flying | |

Keyboard axes ramp over about a quarter of a second. The core already rate-limits the roll-in (`StickRollInSeconds`), and the fixed-wing guard rails (no hover, strafe, reverse, instant yaw or unrestricted climb) are the core's, not the greybox's.

## 3. HUD

Speed, height above ground, absolute altitude, distance to goal, time against par, ground contacts; the radar margin as **`HiddenMarginM`, positive means hidden** ("HIDDEN +31 m", "SEEN -12 m"), a bar with SEEN on the left and HIDDEN on the right (half range 40 m LANTERN, 100 m PETREL, 300 m HALCYON), exposure time, the lock timer as seconds and a bar (3.0 s ends the run), "NO FLOOR DATA" off the raster. When a run ends, a panel names the outcome (complete, radar lock, out of time), shows exposure, hidden time, flight time, distance, closest call and contacts, and says how to fly again. A permanent footer says the floor, terrain (when synthetic) and aircraft are illustrative. Fonts and layout are canvas defaults at 1080-line scale; WS6 replaces all of it.

## 4. Frame contract (reconciling `FLIGHT.md`, `RADAR_FLOOR.md` and `WORLD.md`)

- Rasters (FOBHGT1) are lon/lat, row 0 = NORTH. `FGTHeightGrid` wants rows running NORTH (`V = (North - OriginNorth) / cell`). `GTHeightGridIO` therefore resamples each raster onto a regular ENU grid in the baked frame F (the floor header's `mesh_origin`), with row 0 at the SOUTH edge. The test `resampled_grid_is_not_mirrored_north_south_on_an_asymmetric_raster` builds a raster with a block at the north-west and a northward gradient and fails (six checks) if the rows are mirrored; mutation-checked.
- Resampling follows the generator's own rule (`rfloor/mission.py::_work_grid`): find the node's lon/lat on the tangent plane, sample, then repeat at the height the terrain really has (`u = ground - h0 - d^2/2R`), so a node's ENU position is the true 3-D one. The floor is positioned by the ground raster, so `floor >= ground` holds at every node (tested). Layout: the largest axis-aligned rectangle of F inside the lon/lat box, inset 1 m, cell = mean of the source's east and north cell (4.9995 m for PETREL's 5 m raster); about 220 ms for PETREL and LANTERN and 150 ms for HALCYON on this Mac.
- The core's Z is absolute ellipsoidal height in the baked datum. Every ENU number in `missions.json` (start, goal, route, radar) is in F.
- **Rehosting.** A synthetic floor is baked at 45 N 7 E and rehosted at the mission's placeholder origin (`floor.anchor`). The greybox loads the rasters with the DATA frame (header `mesh_origin`) and places the aircraft with the WORLD frame (the anchor): lat and lon from `WorldFrame.CoreToLatLon(E, N, Z + offset)`, ellipsoidal height `Z + offset`, `offset = anchor.height_m - header_mesh_origin.height_m`, then `ACesiumGeoreference::TransformLongitudeLatitudeHeightPositionToUnreal` and the georeference actor's transform. Directions (aircraft attitude, camera) go through `ComputeEastSouthUpToUnrealTransformation`, because Unreal's Y points south when georeferenced. A native (real) floor has anchor = header origin and offset 0, and needs no code change.
- **Curvature difference with `WORLD.md`, for gt-world to check.** `WORLD.md` places markers and the PlayerStart at `(east, -north, up) * 100` about the anchor with `up = absolute height - header height`, which is flat. The floor mesh (and this greybox through the georeference) carries `up = H - h0 - d^2/2R`. The two differ by `d^2/2R`: 0.18 m at 1.5 km (PETREL), 2.8 m at 6 km, 7.8 m at 10 km (HALCYON). Harmless for PETREL and LANTERN; for HALCYON the start marker would sit up to a few metres off the floor mesh and the aircraft. The greybox is consistent with the mesh.
- Google 3D Tiles never feed flight: ground and floor are the baked rasters only.

## 5. Findings from running the loaded missions through the core (reported, not fixed)

`Test_Greybox.cpp` loads each mission from the real `Config/missions.json` and flies it with WS3's scripted route follower (`FGTRoutePilot`, terrain-hug assist on, default Lock config). Output of the run (this Mac, clang):

```
LANTERN on synthetic_lantern: LOCKED in 21.6 s (par 65 s), exposed 4.60 s, hidden 17.0 s, contacts 0, flew 283 m of a 694 m route (start AGL 3 m)
PETREL on synthetic_petrel: LOCKED in 3.0 s (par 50 s), exposed 3.00 s, hidden 0.0 s, contacts 0, flew 75 m of a 1503 m route (start AGL 70 m)
HALCYON on synthetic_halcyon: LOCKED in 9.7 s (par 49 s), exposed 3.00 s, hidden 6.7 s, contacts 0, flew 1560 m of a 8001 m route (start AGL 350 m)
```

None of the three baked synthetic missions is completed by the scripted centreline follower. This is not a loader fault: ground heights match the analytic terrain to 0.25 m (PETREL), and the floor values match the generator. Causes seen in a probe (not a committed test): (a) PETREL starts at 70 m above ground where the floor is about 59 m above ground, so it is exposed from tick 0 and locks at 3.0 s before the assist can bring it down (climb limit 6 m/s); starting at 30 m above ground with a 30 m preferred height lasts 18.7 s (5.9 s exposed) and still locks; (b) the routes cross places where the floor touches the ground (in the probe's sampled route points the floor AGL was 0 at points 12, 24 and 28 for LANTERN, 12 for PETREL, and 12, 16 and 36 for HALCYON), so no height hides the aircraft there. These are mission design and tuning questions for WS2 (radar placement, exposure windows), WS4 (start height, route) and WS3 (lock config, decay), not greybox code. The Gate 1 "forgiving success" claim is therefore NOT shown on these baked missions; it was shown only on WS3's own synthetic valleys (`FLIGHT.md`). The committed test asserts only: no fault, no ground contact, margin live; it prints the outcomes above.

## 6. How it was verified (commands and results)

Plain C++ (all 57 tests, the 43 of WS3 plus 14 new, pass with `-Werror -Wall -Wextra -Wshadow -Wundef`):

```
/Users/jake.steinerman/Developer/projects/IITSEC-DroneProtectFOB-Unreal/Unreal/GroundTruth/Source/GroundTruthTests/run_tests.sh
  ...
  57 tests run, 57 passed, 0 failed
run_tests.sh fobhgt | enu | resampled | radar_margin_on | greybox | chase_camera     # my tests by name filter
```

What the new tests cover: parser accepts a hand-built file and refuses bad magic, truncation, trailing bytes, short header, one column, huge dimension, inverted bounds and a NaN sample; the three baked rasters parse with the header numbers of the generator and sample like `fobhgt.Dem.sample`; the ENU frame reproduces the generator's `EnuFrame` numbers (radar site at (420.033, 720.057), round trips over a 10 km box); the resampled ground matches the analytic synthetic terrain (max 0.25 m PETREL, 0.08 m LANTERN, 2.7 m HALCYON, which is the 25 m raster's own error) and the generator's two-pass samples (0.07 m, 0.07 m, 0.41 m); floor is never below ground; the asymmetric north-west raster; the radar margin has the right sign on the resampled floor (`HiddenMarginM` negative while seen); the JSON reader accepts the missions subset and refuses 16 kinds of bad input and over-deep nesting; the loader builds spec, frames and rasters from a fixture and from the real file, refuses a wrong schema, an unknown aircraft or mission, an unreadable raster, and a `floor.dir` that climbs out of the project (before reading anything); chase camera behind and above, lags a turn, widens with speed, clears the ground, handles a hover and a full reversal without NaN, deterministic for all four aircraft; flow phases, lockout and both timeouts.
Mutation checks (deliberate breakages of `GTHeightGridIO.cpp`, each made a test fail, then reverted): rows mirrored north-south in node placement, source row order flipped, latitude and longitude swapped, second placement pass removed (caught at HALCYON, 0.41 m to 0.96 m). Dropping only the curvature term from the placement is not detectable in sample values (it moves a node about 2 mm at 5 km); the frame test covers the convention directly.

Unreal syntax check (not UBT): a script reads the module's own compile response file `Intermediate/Build/Mac/arm64/UnrealEditor/Development/GroundTruth/GTFlightAudio.cpp.o.rsp`, replaces `-c`, `-o` and the source with `-fsyntax-only` and each of my `.cpp` files, adds a directory of stand-in `*.generated.h` files in front, and runs Apple clang from `Engine/Source`. All six Unreal-facing files (`GTGeoMapper`, `GTGreyboxSettings`, `GTGreyboxPawn`, `GTGreyboxHUD`, `GTGreyboxGameMode`, `GTHeightGridIO`) returned rc 0 with those flags; a deliberate bad member call in a seventh file returned rc 1, so the check does detect errors. The script and stand-ins live in the session scratchpad, not in the project.

## 7. Not verified (needs a build or the editor)

- UBT/UHT of the four new `UCLASS` headers and the link; unity-build collisions (internal names carry `GTGB`/`GTHG` prefixes to avoid them).
- Everything at runtime: that the pawn spawns and is possessed, that the camera component is used as the view target, input mapping on a real gamepad, HUD sizes and fonts (`GetLargeFont` at scale 0.3 to 1.6 times the 1080-line unit are guesses), that the stand-in shapes and the `BasicShapeMaterial` `Color` tint render, camera feel, whether keyboard ramp rates feel right.
- Placement on the globe: that `ComputeEastSouthUpToUnrealTransformation` returns an orthonormal-enough matrix (the code normalises), that the aircraft sits on the rendered terrain (the 5-point alignment check of WS4 is the test), and the georeference origin move.
- `Config/missions.json` is read from `FPaths::ProjectConfigDir()` and the rasters from `FPaths::ProjectDir()/Content/GroundTruthData/...` as loose files. That works in the editor and in `-game`. A packaged build does not stage them by default (needs `+DirectoriesToAlwaysStageAsNonUFS` for `GroundTruthData`, and `missions.json` moved under Content or staged); that is WS1's Config, not requested for Gate 1.
- Real Cesium terrain: the greybox needs none (rasters only), but its look against real terrain is untested.
- MOTH has no mission, so selecting it is not offered.

## 8. What this needs from others

- Orchestrator: build the editor target and send me compile or UHT errors; open `GT_Petrel` with the greybox game mode, check the aircraft sits on the terrain, and send results.
- gt-world (WS4): the flat marker formula versus the curved floor mesh (section 4); decide the start height and route so that PETREL is not exposed at tick 0.
- gt-radar (WS2) and gt-flight (WS3): the exposure windows and lock config (section 5).
- Optional WS1 Config: set `GlobalDefaultGameMode=/Script/GroundTruth.GTGreyboxGameMode` for the greybox maps only if the URL option or GameMode Override is not wanted; staging of loose data for packaging.

## 9. Flow snapshot for the UI (added in Wave 3, written first so gt-ui can read it)

`Source/GroundTruth/Flow/GTFlowSnapshot.h` (plain C++, no Unreal types) is the single struct the UI reads: loop state and timers (`EGTFlowState` Wall, Choose, Drop, Brief, Fly, Scan, Debrief, Recap; storyboard v8 timings 5, 7, 8, 12, 47, 8, 20, 15 s), the aircraft cards with finished flags and bars, the mission brief (map extent, route, radar, relay, structures, lens, radar-floor toggle), live flight numbers (`HiddenMarginM`, positive means hidden), scan progress, debrief results and track points, capability entries (a card is shown only where `bRendered`), session id and short code, and the footer text that must stay on screen. `IGTFlowSnapshotSource::GetSnapshot()` is implemented by the flow director (`AGTFlowDirector`, Flow/GTFlowDirector.h, spawned by `AGTGreyboxGameMode`). The UI reads only; the flow reads the gamepad itself. The sections below were extended when the director landed (section 10).

## 10. Wave 3: the booth loop, the placeholder relay compound and the capability log

Status 2026-11-09. Same verification level as the rest: plain-C++ parts tested with real output (73 tests, all pass, `Source/GroundTruthTests/run_tests.sh`); the Unreal-facing C++ was syntax-checked against the real UE 5.8 headers with the module's own compile flags (section 6 method), not built by UBT and not run.

### What was added

| Area | Files (under `Source/GroundTruth/`) | Kind |
|---|---|---|
| UI contract | `Flow/GTFlowSnapshot.h` | plain C++ |
| State machine (Wall, Choose, Drop, Brief, Fly, Scan, Debrief, Recap) | `Flow/GTFlowController.h` | plain C++, tested |
| Capability log (session id, short code, JSON) | `Flow/GTCapabilityLog.h` | plain C++, tested |
| Debrief data from the core's summary and track | `Flow/GTDebriefBuilder.h` | plain C++, tested |
| Placeholder relay compound (data, exposure, lens colours) | `Greybox/GTRelayCompound.h` | plain C++, tested |
| Cinematic cameras (Wall, Drop, Brief, Scan, Debrief top-down) | `Cameras/GTCinematicShots.h` | plain C++, tested |
| Mission list, real-mission pickup, relay, start-height rule | `Greybox/GTGreyboxMission.h` (extended) | plain C++, tested |
| Flow director actor (owns the loop, publishes the snapshot) | `Flow/GTFlowDirector.{h,cpp}` (`AGTFlowDirector`) | Unreal, syntax-checked only |
| Compound actor from engine basic shapes | `Greybox/GTRelayCompoundActor.{h,cpp}` | Unreal, syntax-checked only |
| Pawn external-flow mode, cinematic camera hook, start rule | `Greybox/GTGreyboxPawn.{h,cpp}` (extended) | Unreal, syntax-checked only |
| Developer overlay for every state (until WS6 draws them) | `Greybox/GTGreyboxHUD.{h,cpp}` (extended) | Unreal, syntax-checked only |
| Game mode spawns the director | `Flow/GTGreyboxGameMode.{h,cpp}` (extended; same class name `/Script/GroundTruth.GTGreyboxGameMode`) | Unreal, syntax-checked only |
| Tests | `Test_Flow.cpp`, `Test_CapabilityLog.cpp`, `Test_RelayShots.cpp`, `Test_Greybox.cpp` (extended) | plain C++ |

No Build.cs or Config change is needed (the director uses CesiumRuntime, Engine and Core, all already listed).

### The loop (storyboard v8 timings, all in `FGTFlowConfig`)

| State | Length | Ends by | Notes |
|---|---|---|---|
| Wall | 5 s attract loop | any button (0.4 s guard) | The home state, so it waits for a visitor; `gt.Flow.WallAutoSeconds` > 0 starts a flight by itself for soak tests. "5 s" is read as the attract loop length, not a wait before a press counts (storyboard: "loops until touched"). Starting a flight starts a session (new id, fresh log). |
| Choose | 7 s | A, or auto | Lists only FINISHED aircraft (`gt.Flow.Finished`, default `PETREL`, so by default Choose is skipped). Untouched at 6 s the default (PETREL if finished) starts; touched, the highlighted one starts at 7 s. |
| Drop | 8 s | timer, and the mission being loaded | Loads the mission (a synchronous raster load, about 0.2 s, so expect one hitch at its start). A load failure, or no load within 20 s after the 8 s, returns to the Wall with `ErrorText`. |
| Brief | 12 s | A, or auto-launch at 12 s | Y toggles the radar floor, X cycles the lens (Exposure, Category, Off). The storyboard mock says "auto-launch 0:08" while the timeline says 12 s; 12 s is used, one config value. |
| Fly | until the core ends the run | reaching the goal, lock, time-out, or a 160 s hard cap | Complete goes to the Scan; lock or time-out goes straight to the Debrief (the relay was not reached). |
| Scan | 8 s | timer | The flight clock is STOPPED (`bClockRunning` false, the core is not advanced). A 200 degree arc of the compound at 122, 64 and 30 m (the storyboard's Approach, Arc, Close), structures read one by one, the mast picked from the half way point. |
| Debrief | 20 s | A (after 1.5 s), or timeout | Initials (stick up and down set the letter, left and right move the cursor), replay (shoulders play and rate, triggers scrub), top-down camera, track cyan hidden and red seen. |
| Recap | 15 s | timeout, or any button after 1 s | Capability cards only for what rendered, session code as text. Back to the Wall; the session ends and its capability log is written to `Saved/GroundTruth/CapabilityLog/<code>_<id>.json`. |

Every state has a timeout or a failure exit, so an unattended booth returns to the Wall (test `flow_every_state_times_out_so_an_unattended_booth_returns_to_the_wall`: a visitor who starts and then does nothing is back at the Wall after 81 s through Drop, Brief, Fly, Debrief, Recap; a run that never ends is aborted by the cap and returns after 215 s). Default controls: A, Space or Enter confirm; stick, D-pad, WASD or arrows move.

How to run it: the same as section 2 (game mode `GTGreyboxGameMode` by `?game=` or the level's GameMode Override). `gt.Flow.Enabled` defaults to 1, so the booth loop now runs; set `gt.Flow.Enabled 0` for the bare Gate 1 greybox of sections 2 to 4. `gt.Flow.Overlay 1` (default) draws a plain developer overlay for each state; WS6 should set it to 0 when it draws the real screens from `GTFlowSnapshot`.

### Placeholder relay compound

`GTBuildRelayCompound` lays out four structures at the mission's relay site (`relay.enu_m` in `missions.json`, else the goal), turned along the end of the route: Equipment shed (Shelter, 3.2 m), Supply store (Storage, 3.6 m), Generator (Power, 1.9 m) and Relay mast (Comms, 26 m, with a dish). They are fictional and carry `name`, `category`, `height`, a note and, from the same floor query as the flight, `HiddenMarginM = floor - roof` (positive = hidden) and a seen flag. `GTStructureColor` gives cyan hidden or red seen (Exposure lens), one colour per category (Category lens) or grey (Off). The actor draws them from engine cubes and a cylinder with `BasicShapeMaterial` tints. On the synthetic PETREL mission (printed by `relay_compound_exposure_uses_the_floor_query_with_hidden_positive` on a test floor, and by the headless session test on the real data) the four structures come out hidden.

### Capability log, and why it does not claim Cesium styling

`FGTCapabilityLog` records per session: tiles (rendered when at least one tile was loaded), vector (needs an overlay ready and features on screen for 2 s, always "technology preview"; no vector layer exists yet, so never rendered), splats (never; there is no API that can claim them) and Cesium metadata styling (rendered only when a Cesium style class ran and read a property). **The placeholder compound is coloured by this project's own code, not by a Cesium style class, so it is recorded in a separate `placeholder` block and never makes the styling card appear.** This follows the capability-honesty rule; the brief's "metadata styling (the compound colouring)" is therefore logged, but not as the Cesium capability. When the authored compound and a real style class exist, call `RecordCesiumStyling` and the card appears. Tiles are counted as the visible tile components of the level's `ACesium3DTileset` actors, once a second: a proxy, not a Cesium statistic; bytes streamed are not measured and are never quoted. Session id: 16 hex characters from a splitmix64 of a time-and-cycle seed; short code: 6 characters from a 31-letter alphabet without 0, O, 1, I, L (2000 test sessions gave 2000 distinct codes; a collision is possible in principle). The JSON schema is `groundtruth.capability_log/1`; the upload client is WS15's.

### Real PETREL mission pickup

`GTChooseMissionIdForAircraft` picks, for each aircraft, the first NON-synthetic mission in `Config/missions.json` when there is one (unless `gt.Greybox.PreferSynthetic 1` or `gt.Mission` pins an id), so the real Milford Sound mission is flown as soon as gt-world adds it, without a code change. The loader reads, besides what it did before: `relay.enu_m` and `relay.prewarm.trigger_distance_m`, `terrain_type`, `status`, `route_length_m` and an optional `attribution` string (top level or in `floor`), which the snapshot carries as `Mission.Attribution` so UI can keep the Cesium World Terrain credit on screen. Test `greybox_mission_listing_prefers_a_real_mission_when_missions_json_gains_one` checks the rule on a fixture with a synthetic and a real PETREL. missions.json was not edited. For a native (real) floor the anchor equals the header origin, so the same code applies.

### Findings (reported, not fixed)

- The scripted route follower still locks on the real data. With the greybox's new start rule (below) PETREL on the synthetic mission is locked at 3.8 s: the floor falls from 59 m above ground at the start to about 18 m above ground 60 m further on, which is under the PETREL assist's 20 m minimum height, so no height can hide it there. This is mission design for gt-radar and gt-world (the real Milford mission should start hidden and keep floor-above-ground over the aircraft's minimum height along the hidden stretches), not code.
- New rule, `GTAdjustStartHeight` (cvar `gt.Greybox.StartHidden`, default on): if the mission would start above the radar floor, the pawn lowers the start height to 60 percent of the floor's height above ground (never below the aircraft's minimum assist height) and logs it. Reason: the 3 s lock ends a run faster than a wing can descend (PETREL 6 m/s), so an exposed start was unplayable. PETREL 70 m becomes 35.4 m on the synthetic mission.
- gt-world's `missions.json` still uses `start.agl_m` 70 for PETREL, which is the cause.

### Not verified (needs a build or the editor)

UBT/UHT and the link of the new classes; that the director is spawned and finds the possessed pawn; the camera shots on the globe (the Drop starts at 2,500 km above the start point, an unverified use of the georeference far from the surface); blends between shots; the compound's look and colours; the overlay layout; the gamepad mapping of the loop (A, Y, X, shoulders, triggers, D-pad); that the tile count proxy reads above zero with the Cesium plugin; writing the capability log under `Saved/GroundTruth/CapabilityLog/`; the 0.2 s hitch of loading a mission in the Drop. The compound is a placeholder and its metadata is made up.

### Needs

Orchestrator: build, then send any UHT or compile errors. gt-ui: read `Flow/GTFlowSnapshot.h`; set `gt.Flow.Overlay` to 0 when the real screens are drawn. gt-radar and gt-world: start the real PETREL hidden, and keep the floor above the aircraft's minimum height over hidden stretches. WS15: the capability log JSON and the session id and short code are ready to take.

## 11. Real UI hand-off and the real PETREL mission (Wave 3, second pass)

**UI hand-off.** `AGTFlowDirector::BeginPlay` calls `UGTUISubsystem::ShowFlow(this, FGTUIExtras())` once (not when the UI gallery is running) and `HideUI()` in `EndPlay`. The extras are empty on purpose: the host copies them once, so only constants belong there, and none exist (no leaderboard rows, no vector layers, the compound is not read from a tile, the ecosystem line stays off). The live Drop camera altitude therefore is NOT in the extras; it is `Snapshot.Drop.AltitudeM` (with `Drop.Stage`, `Drop.TilesLoaded`). gt-ui should read it from there, or add an extras update call (re-calling `ShowFlow` would restart its entrance animation). The developer overlay (and the pawn's Fly HUD inside it) is hidden whenever `UGTUISubsystem::IsUIShowing()` is true, so two HUDs never draw; `gt.Flow.OverlayDebug 1` draws it on top for debugging, and `gt.Flow.Overlay 0` still turns it off entirely. `StateSerial` increments by exactly one on every state change (test `flow_state_serial_increments_by_one_on_every_state_change`).

**Real PETREL mission (`real_petrel_milford`, written by gt-radar), headless, real floor and ground.** `GTChooseMissionIdForAircraft` now resolves PETREL to it (the test asserts `synthetic false`). Both runs go through the whole loop (Wall, Drop, Brief, Fly, then Scan only if the goal is reached, Debrief, Recap, Wall) with the real core, the loader, the debrief builder and the capability log; output of `run_tests.sh real_petrel`:

```
stock assist: start height 40.0 m above ground; session through 6 states (no Scan); outcome LOCKED, flight 5.3 s (par 49 s), exposed 3.00 s in 1 seen segments, closest call 0.1 m, facilities 4 hidden 0 seen
low assist (8 m): start height 8.0 m above ground; session through 7 states (with the Scan); outcome COMPLETE, flight 47.4 s (par 49 s), exposed 4.80 s in 2 seen segments, closest call 0.0 m, facilities 4 hidden 0 seen
```

Scripted follower (`FGTRoutePilot`, stick-level, centreline) with the stock PETREL assist (minimum 20 m above ground, preferred 45 m): LOCKED at 5.3 s, in every variant tried (follower height 0, 30 or 40 m; speed 1.0 or 1.2 times cruise; lock decay 0.5, 1.0 or 2.0): the lock decay is not the cause.

Why (route profile read from the baked rasters, floor height above ground along the centreline):

| Arc (m) | 0 | 50 | 100 | 150 | 200 | 250 | 300 | 350 | 400 | 460 | 500 to 1200 |
|---|---|---|---|---|---|---|---|---|---|---|---|
| Floor above ground (m) | 79 | 44 | 0.1 | 0.2 | 18 | 17 | 23 | 23 | 8.7 | 48 | 216 to 231 |

The ground along the route is the water, about 3 m. The aircraft goes from hidden to seen at about arc 70 and stays seen from there. The forced gap (floor equal to ground) at arc 100 to 150 is about 2 s at 25 m/s; after it, over arc 200 to 460, the floor is only 8.7 to 23 m above the water, under PETREL's 20 m assist minimum, so the stock aircraft is seen for roughly 15 s there and the 3 s lock ends the run at 5.3 s, before it is hidden again. The 260 m hidden stretch of gt-radar's profile exists only for an aircraft flying below about 8 m. Beyond arc 500 the floor is 216 m or more above the water and the rest of the route is hidden.

What completes it (probe with PETREL spec overrides; I did not edit WS3's files): lower PETREL's assist profile (`GTAircraft.cpp`, `Assist.MinAglM` and `PreferredAglM`) to 8 m:

| Assist min and preferred (m) | Outcome | Time | Exposed | Peak lock | Contacts | Lowest height above ground |
|---|---|---|---|---|---|---|
| 20 / 20 | LOCKED | 6.3 s | 3.00 s | 3.00 | 0 | 19.9 |
| 8 / 8 | COMPLETE | 47.3 s | 4.79 s (2 segments) | 2.94 of 3.0 | 0 | 5.4 |
| 5 / 5 | COMPLETE | 47.3 s | 4.02 s | 2.65 | 0 | 2.4 |
| 3 / 3 | COMPLETE | 47.5 s | 3.47 s | 2.42 | 1 | 0.9 |

(The same completion with lock decay 0.5 and 1.0, identical numbers: the lock timer falls to zero in the hidden 260 m, 10 s at 0.5 per second, so the decay value does not matter there.) Reading: the mission is winnable only at about 5 to 8 m above the water, and even then the scripted follower ends with 0.06 s of lock margin at 8 m (peak 2.94 s against 3.0 s): a visitor would very likely be locked. So, in order of what I would change, with numbers:

1. Route and radar (gt-radar): raise the floor above ground along arc 200 to 460 from 8.7 to 23 m to at least 40 m (the aircraft holds 20 m and needs margin), for example by moving the radar site or lowering its antenna so the shadow of the ridge covers that stretch deeper; keep the one forced gap at arc 100 to 150 (about 2 s of exposure) and the hidden stretch after it. With the floor 40 m or more above the water over arc 200 to 460, the stock aircraft needs no code change.
2. Aircraft data (WS3, `GTAircraft.cpp`): if the floor stays as it is, PETREL's assist minimum must go to 8 m or lower (5 m gives the best margin, 2.65 s peak lock, no contact in the probe; 3 m touched the water once). This would also change the feel of the hero aircraft for every mission.
3. Lock config (mission data, not WS3 code): `LockSeconds` 4.5 instead of 3.0 gives the 8 m case a 1.5 s margin instead of 0.06 s; it does not rescue the stock case (about 15 s of exposure). The loader now reads an optional `"lock": {"seconds": .., "decay_per_second": ..}` object in a mission (tested), so gt-world can set it per mission without code; missions.json has none today.
Lock decay (0.5 per second) is fine; do not change it.

**Not done, not verified:** the director, UI attach and HUD gating are syntax-checked only (same method as before, rc 0 for `GTFlowDirector.cpp`, `GTGreyboxHUD.cpp`, `GTGreyboxSettings.cpp`, `GTGreyboxPawn.cpp`, `GTGreyboxGameMode.cpp`); nothing was run in the editor, including the standalone flow on `GT_Petrel_Milford`. The scripted follower is a precise stick-level script, not a visitor.

## 12. Is real_petrel_milford_r2 winnable with the stock PETREL assist? (study, 2026-11-09)

All numbers are from the committed test `real_petrel_playability_sweep_with_the_stock_assist_reports_each_line_and_the_lock_margin` (run `run_tests.sh playability`) and from scratch probes with the same core and the real baked rasters. The scripted pilot is the stick-level route follower (`FGTRoutePilot`), so it is a precise pilot; "wander" runs add a seeded lateral wander of 10 m and a speed wander of 10 percent to stand in for a stranger. Stock assist: minimum 20 m above ground, the stick moves the preferred height at 8 m/s, a full stick down holds 20 m. r2 start: 40 m above ground, lock 3.0 s, decay 0.5 per second, par 49 s.

**Route profile, floor above the water (about 3 m ground):** arc 0 to 180 m hidden for 40 m (floor 140 down to 48), then the corridor at arc 195 to 410 with the floor 28.8 to 39.6 m above ground, then the squeeze at arc 411 to 513, then hidden to the pad (floor 216 m or more). Where a pilot is seen at each flying height (floor under the height):

| Flying height above ground | Corridor (arc 195 to 410) | Squeeze: seen over | Length | At cruise 25 m/s |
|---|---|---|---|---|
| 20 m | hidden, margin 8.8 m | arc 424 to 499 | 75 m | 3.0 s |
| 22 m | hidden, margin 6.8 m | arc 421 to 502 | 81 m | 3.2 s |
| 25 m | hidden, margin 3.8 m | arc 415 to 506 | 91 m | 3.6 s |
| 28 m | hidden, margin 0.8 m | arc 411 to 511 | 100 m | 4.0 s |
| 30 m | seen for 5 m near arc 205, otherwise hidden | arc 407 to 513 | 106 m | 4.2 s |
| 35 m | seen in four patches (86 m in all) | arc 396 to 522 | 126 m | 5.0 s |

**What the lock timer does across the forced gap.** There is no hidden window between "the forced gap" and "the unavoidable stretch": the floor is under 20 m continuously from arc 424 to 499, and under 25 m from arc 415 to 506, so for any pilot at 20 to 28 m the lock timer rises without a pause for the whole squeeze and decay (0.5 per second) never gets a chance. It also does not matter between the corridor and the squeeze (the pilot is hidden through the corridor, so the timer is already zero). In the 25 m trace the lock starts at arc 415 (t 16.6 s) and reaches 3.0 s at arc 515, 2.9 s later, which is the squeeze length plus the assist's climb (below).

**Results, stock assist, mission's own lock (3.0 s), real r2 data** (outcome, flight time, exposed, peak lock; closest call is under 0.2 m in every row, no ground contact in any):

| Pilot | 1.0 x cruise | 1.2 x cruise | 1.5 x cruise |
|---|---|---|---|
| Follow at the 40 m start height | LOCKED 10.6 s, 3.00 s, 3.00 | LOCKED 9.8 s | n/a |
| Hug 20 m before arc 190 (lowest 19.9 m) | LOCKED 19.8 s, 3.00, 3.00 | LOCKED 17.2 s | **COMPLETE 32.4 s, 2.94 s exposed, peak 2.94** |
| Hug 22 m (lowest 21.9 m) | LOCKED 19.6 s | n/a | n/a |
| Hug 25 m (lowest 24.8 m) | LOCKED 19.4 s | LOCKED 16.9 s | LOCKED 14.4 s |
| Hug 28 m (lowest 27.8 m) | LOCKED 19.2 s | n/a | n/a |
| Hug 30 m (lowest 29.8 m) | LOCKED 19.1 s, 3.13 s exposed (two segments) | n/a | n/a |
| Dive to 24 m after arc 190 | LOCKED 19.5 s, 5.35 s exposed | n/a | n/a |
| Dive to 24 m after arc 250 | LOCKED 10.6 s (seen in the corridor from arc 196) | n/a | n/a |

The squeeze is longer than the lock time, so at cruise no height wins. The only completion at the mission's 3.0 s lock is the scripted pilot at 1.5 times cruise (38 m/s, the aircraft's maximum) holding 20 m: it wins with 0.06 s of lock to spare. No visitor will do that. The pilots also do not complete at 1.1 to 1.4 times cruise (probe): the assist lifts the aircraft from 20 m to about 29 m across arc 448 to 507 (its look-ahead sees the shore ahead), which lengthens the exposure; narrowing the assist's side probes removed the lift but still locked.

**With a longer lock (per-mission `lock.seconds`, no code change), cruise, hug early:** peak lock and margin below the limit:

| Lock limit | Hug 20 m | Hug 22 m | Hug 25 m | Hug 28 m | Dive to 24 m after arc 190 | Dive after arc 250 |
|---|---|---|---|---|---|---|
| 4.5 s | COMPLETE, peak 3.25 (margin 1.25 s) | 3.52 (0.98) | 3.92 (0.58) | 4.34 (0.16) | COMPLETE, 3.82 (0.68), 6.18 s exposed in two segments | LOCKED at 12.1 s |
| 6.0 s | n/a | n/a | COMPLETE, 3.92 (2.08) | n/a | COMPLETE, 3.82 (2.18) | LOCKED at 19.6 s |

**Forgiveness for a stranger (12 seeded wander runs each, 10 m lateral, 10 percent speed):**

| Lock limit | Hug 22 m | Hug 25 m | Hug 28 m |
|---|---|---|---|
| 3.0 s | 3 of 12 complete | 0 of 12 | 0 of 12 |
| 4.5 s | 10 of 12 (worst peak 4.50) | 10 of 12 | 9 of 12 |
| 6.0 s | 12 of 12 (worst peak 4.66, margin 1.34 s) | 12 of 12 (5.19, 0.81 s) | 12 of 12 (5.68, 0.32 s) |

**A hands-off pilot** (no stick at all; the aircraft holds the start height) with `start.agl_m` changed in the mission data: at the 40 m start the aircraft is seen at the corridor entry (arc 196) and locked at 10.6 s whatever the lock limit (6.0 s locks at 13.6 s); at start 24 m with lock 4.5 s the clean line completes (peak 3.78, margin 0.72 s) and 10 of 12 wander seeds complete; at 5.0 s, 11 of 12; at start 22 m with 5.0 s, 12 of 12 (worst peak 4.65, margin 0.35 s). With the mission's 3.0 s lock: 0 to 3 of 12 at any start height.

**Is it a good game as authored?** The bones are right: a hidden 7 s start that teaches the gauge, a corridor that asks for a decision (come down from 40 m to 28 m or less, which is 1.5 s of stick), and a squeeze as the climax. But as authored it is not winnable by a sensible pilot: the unavoidable squeeze (75 to 106 m, 3.0 to 4.2 s at cruise) is longer than the 3.0 s lock, and the margin of the one winning line is 0.06 s. A visitor with the 40 m start has no clear line at all until they push the stick down. With 3.0 s, no stranger wins; this is a gate to fix before playtest 1.

**What I would change, with numbers (not edited by me):**
1. Mission data (gt-world, no code): `"lock": {"seconds": 5.0, "decay_per_second": 0.5}` and `start.agl_m` 24. Result on the clean line: peak lock 3.78 of 5.0 (margin 1.2 s), 11 of 12 wander runs complete, and a hands-off visitor completes, because the aircraft already holds 24 m through the corridor (hidden margin at least 4.8 m). With 6.0 s the wander runs reach 12 of 12 at 22 to 28 m (smallest margin 0.32 s at 28 m). Cost: the storyboard's "three seconds" copy becomes five; the UI reads `Live.LockSeconds`, so the screen follows the data.
2. Radar (gt-radar), which I prefer for the long run: shorten the contiguous floor-under-26 m stretch from about 100 m (arc 411 to 513) to at most 50 m (2.0 s at cruise) by raising the floor to at least 30 m above ground over arc 411 to 445 and 490 to 513, so only the real gap at arc 445 to 490 remains. With the lock at 3.0 s the squeeze then costs about 2.0 s plus the assist lift (about 0.6 s): margin about 0.4 s. A combination of both (lock 4.0 s, squeeze 50 m) gives about 1.4 s.
3. PETREL assist (WS3), only if wanted: a default hug height of 24 m (the stock preferred height is the start height, so this is the same as item 1's start height), no other change; do not lower the 20 m minimum (it changes the hero aircraft's feel for every mission).

Not verified: all of the above is the scripted pilot on the baked rasters, not a human; the wander runs are a crude stand-in for a stranger; the in-game behaviour (frame hitches, the 0.1 s frame clamp, gamepad dead zones) is untested; r2's data may change.

## 13. Unattended flow run with screenshots (autopilot)

Flags (command line) or console variables (all default off), read in `AGTFlowDirector::BeginPlay`:

| Flag | Variable | Effect |
|---|---|---|
| `-GTFlowShots` | `gt.Flow.Shots 1` | One screenshot per state change after a 1.5 s settle, plus `fly_mid` (half way to the goal), `brief_lens` (after the lens changes) and `scan_end` (0.8 s before the Scan ends), into `Saved/GroundTruth/FlowShots/<UTC stamp>/NN_<name>.png`, with `manifest.json` (schema `groundtruth.flow_shots/1`: stamp, mission id, aircraft id, session code, completed flag, each shot's file, state, serial, state seconds, flight clock and time, and the state log). Taken with `FScreenshotRequest::RequestScreenshot(path, true, false)` (UI included), the method the UI gallery uses, one at a time. A picture whose state has already ended is dropped. |
| `-GTFlowAutopilot` | `gt.Flow.Autopilot 1` | Presses the buttons (Wall at 3.0 s, Choose at 2.5 s, X in the Brief at 3.0 s and A at 6.5 s, stick up in the Debrief at 2.0 s and A at 5.0 s, A in the Recap at 3.5 s) and flies the run with the scripted route follower (`gt.Flow.AutopilotHug` 20 m, `gt.Flow.AutopilotSpeed` 1.5 x cruise, the only line found that completes r2 at its 3.0 s lock; if r2 changes it may lock, which still walks the loop without a Scan). |
| `-GTFlowQuit` | `gt.Flow.Quit 1` | Quits when the first session returns to the Wall (after the last picture and 1 s), after an error, or after 900 s. |

Every state change is logged at Display verbosity as `GTFLOW state A -> B (serial N, elapsed X s, session CODE, mission ID)`; the shots add `GTFLOW shot NN requested: <path> ...` lines, and the run ends with `GTFLOW shots: N pictures in <dir>` and `GTFLOW quitting.`. Expect about 50 s of flow plus the mission load, with about 11 pictures (the Wall picture is taken again at the end).

Launch by hand (the script passes extra arguments to the editor): `/Users/jake.steinerman/Developer/projects/IITSEC-DroneProtectFOB-Unreal/Unreal/GroundTruth/Scripts/world_run_flow.sh GT_Petrel_Milford_R2 -GTFlowShots -GTFlowAutopilot -GTFlowQuit`. Not verified: the screenshots in a running game, the manifest on disk, the quit, and that the scripted run completes in the real game with frame hitches (the core runs at a fixed step, so it should match the test).

## 14. Terrain clearance for every cinematic camera

Bug (Jake, running game): the Wall's attract orbit went into or inside the terrain. Cause: `GTShots::Orbit` was a fixed circle at `0.12 x extent + 60` m above the map centre, with no ground check. Measured on the baked rasters with the old parameters, the lowest camera height above the ground under it over a 160 s revolution: real_petrel_milford_r2 -59.4 m (inside the terrain), synthetic_petrel -299.6 m, synthetic_halcyon -259.6 m, synthetic_lantern +162.4 m.

Fix (`Cameras/GTCinematicShots.h`, plain C++, the director uses it through `GTShots::*Shot(FGTShotContext, ...)`): the ground comes from the mission's baked raster (`IGTGroundQuery`, never Google geometry). `FGTShotClearance`: margin 25 m above the highest ground in a stencil of radius 40 m around the camera (the point and five rings of 16 samples), which covers the 1.7 m RMS and 8.6 m worst-case disagreement between the raster and the rendered terrain.
- Orbits (`OrbitSafe`: Wall, Choose, Recap): the whole circle is sampled (120 points, each with the stencil); the height is raised to clear the highest ground on it, and if that needs more than half the radius the radius shrinks in 85 percent steps down to about 35 percent, else the cheapest circle is used with the full rise. Constant radius and height, so no wobble.
- Timed shots (`BriefSafe`, `ScanSafe`, `DropSafe`): `Cleared` evaluates the shot over the next 3 s of shot time and lifts the camera by the largest rise needed in that window (a sliding maximum of a continuous function), so it rises before a ridge, not at it, and the rise is never below what the current position needs. The camera keeps aiming at its look-at point after rising. `TopDownSafe` (Debrief) is raised above the highest ground in the whole extent.
- Cost: an orbit evaluates up to 8 circles of 120 points of 81 ground samples (about 10 thousand samples for the usual first-circle accept, about 0.3 ms per frame); cache the result per mission if the profiler asks.

Result with the new shots, from `run_tests.sh every_cinematic` (Wall, Choose, Recap orbits at 0.1 s steps over a full revolution, Brief 40 s, Scan from four sides and Drop at 0.05 s steps, Debrief):

```
synthetic_lantern       4560 poses over 9 shots: lowest 25.9 m above the ground under the camera (25.2 m over the highest ground within 20 m), biggest height step 1.7 m per frame; Wall orbit radius 349 m of 349 m asked, 180 m above the map centre
synthetic_petrel        4560 poses ...: lowest 25.9 m (25.0 m), step 2.0 m; Wall radius 838 of 838 m, 673 m above the map centre
synthetic_halcyon       4560 poses ...: lowest 26.7 m (25.5 m), step 2.3 m; Wall radius 3499 of 3499 m, 1544 m above the map centre
real_petrel_milford_r2  4560 poses ...: lowest 25.2 m (25.0 m), step 0.4 m; Wall radius 838 of 838 m, 457 m above the map centre
real_petrel_milford     4560 poses ...: lowest 25.2 m (25.0 m), step 0.4 m; Wall radius 838 of 838 m, 457 m above the map centre
```

Every mission in `Config/missions.json` (the three synthetic and both real ones) is checked; the test asserts at least 25 m above the ground under every pose, at least 15 m above the highest ground on a dense 5 m grid within 20 m (an independent, denser check than the 81-point stencil), no non-finite pose, and no frame-to-frame height jump of 60 m or more. A second test (`an_orbit_beside_a_wall_shrinks_or_rises_and_never_goes_through_it`) builds a 300 m wall across an orbit: lowest clearance 25.0 m, constant radius, unchanged on flat ground, and a path towards the wall is lifted a second before it arrives. The Wall now sits higher (457 m above the map centre on r2 instead of 348 m): that is the cost of clearing the ridges on the circle; tune the height or radius factors in `WallShot` if it looks too high, the clearance holds either way. The Scan's closest pass is now never lower than 25 m above the pad, so "Close 30 m" is a 30 m radius at no less than 25 m up.

The 0.9 s blend between shots (and from the chase camera) now goes through `BlendSafe`: the blended pose is lifted over terrain with a margin that grows from 0 at the first frame (no pop from the low chase camera) to the full 25 m at the end; test `a_blend_between_two_shots_across_a_ridge_is_lifted_over_it_and_starts_and_ends_on_its_poses` (lowest 9.5 m over a 300 m ridge top mid-blend, the exact start and end poses). Mid-blend the margin is only partial by design.

Not verified: how the raised Wall looks on screen, and any of the camera code in the running game (syntax-checked against the UE headers only; the shot maths is plain C++ and tested).

## 15. Mouse, keyboard and quit (the input layer)

Jake: the game window must work with a mouse and must be closable. One action layer now sits between every device and the game: `Flow/GTInputLayer.h` (plain C++, tested), used by the director (loop actions), the pawn (flight sticks), the autopilot and the tests. The UI reports mouse and touch targets through `IGTUIInputSink` (`UI/GTUIInput.h`, gt-ui); `AGTFlowDirector` implements it and `Flow/GTUIInputAdapter.h` turns each target into the same loop input the gamepad gives. Nothing else reads the keyboard for the loop.

**Actions (gamepad, keyboard, pointer):**

| Action | Gamepad | Keyboard | Pointer target |
|---|---|---|---|
| Confirm (wake the Wall, pick, launch, continue) | A | Enter or Space | WallStart, ChooseCard click, PromptA, RecapContinue |
| Move (Choose, initials) | D-pad, left stick | arrows or WASD | ChooseCard hover or click, InitialLetter |
| Lens, radar floor (Brief) | X, Y | X, T | PromptX, PromptY |
| Replay play or pause, rate, scrub (Debrief) | LB, RB, triggers | P, R, Comma and Period | ReplayPlayPause, ReplayRate(1, 2 or 4), ReplayScrub(v) |
| Initials (Debrief) | stick up and down, left and right | Up and Down, Left and Right (or W, S, A, D) | InitialLetter(slot, +1, -1 or 0) |
| Back | B | Esc (in development mode Esc quits instead) | PromptB (no use yet) |
| Quit | staff chord only | Esc (development only), staff chord | QuitHint (development only) |

**Flying (`FGTFlightInputMapper`):** fixed wing: left stick X, A and D or Left and Right bank; left stick Y or Up and Down move the preferred height above ground (terrain hugging); RT and LT, or W and Shift (faster) and S and Ctrl (slower), set the speed (E and Q also work). Multirotor: left stick, WASD or the arrows move and strafe; right stick X or E and Q turn; RT and LT, or Space and Shift (up) and Ctrl (down), climb. Keys ramp over about a quarter second. This replaces the earlier W and S for height on a wing: W and S are speed now, Up and Down are height. Mouse movement and clicks do nothing in Fly (the pawn reads no mouse), and the UI has no targets there.

**Start and Back no longer act in the loop:** Start used to confirm; it and Back are staff-only now, so holding the staff chord never also starts or skips anything. Neither wakes the Wall.

**Cursor:** the director sets the player controller up once: click and mouse-over events on, input mode game and UI with the mouse not locked to the viewport and not hidden during capture. Development: the cursor is always shown. Kiosk: shown for 5 s after the pointer moves or acts, then hidden.

**Quit, two modes (`FGTQuitGuard`):**
- Development (default; `gt.Booth.Kiosk 0`): Esc exits through the engine's orderly path (`FPlatformMisc::RequestExit(false)`, after the session's capability log is written), a click on the UI's "Esc to quit" hint does the same, and the window's own close button works (the engine's, not touched).
- Kiosk (`gt.Booth.Kiosk 1`): Esc, the hint and every pilot control do nothing. Only the staff chord exits, in both modes: gamepad Back and Start held together without a break for 2.0 s, or the keyboard chord Ctrl, Shift and Q held for 2.0 s. A hold that breaks resets the timer; one request per hold. `Snapshot.StaffExitProgress` (0 to 1) is there for a staff-only indicator.
- Selecting kiosk: the console variable `gt.Booth.Kiosk`, or `-GTKiosk`, or this line in `Config/DefaultGame.ini` (gt-skeleton's file; the orchestrator adds it): `[/Script/GroundTruth.GTBooth]` then `bKiosk=True`. `-GTNoKiosk` forces development mode (a safety valve for staff). Not kiosk by default.
- UI flags: `Snapshot.bKioskMode` and `Snapshot.bShowQuitHint` (true only in development), and the director pushes `FGTUIExtras::bShowQuitHint` (same rule) and `bKeyboardActive` (the device last used: keyboard keys down means true, any gamepad control or stick means false) through `UGTUISubsystem::UpdateExtras`.
- The staff chord is the storyboard's hidden trigger. A pilot's gamepad physically has Back and Start; nothing in the game uses either alone, and exiting needs both held together unbroken for 2 s, so it cannot happen by accident. It cannot be made unreachable on the same controller without a second device; if that is wanted, use the keyboard chord only and remove the gamepad one (one line in `FGTQuitGuard`).

**Tests (plain C++, `run_tests.sh input_ quit_ click_through`):** every gamepad action has its keyboard equivalent through the same mapper; Start, Back, Esc, Ctrl and Shift never act or wake the Wall; every UI target gives the right loop input and drives the state machine (a click on card 0 of 3 picks and starts it, a hover only highlights, out-of-range indices are ignored, the Debrief initials, replay rate and scrub are set by clicks); flight keys per aircraft kind, ramps, dead zone and expo; Esc quits in development and never in kiosk (held for ten minutes: nothing); the chord needs 2.0 s unbroken (1.95 s no, 2.0 s yes, a one-frame break resets, one request per hold, 1.5 s plus a break plus 1.5 s no); 2125 combinations of pilot controls (with Esc held and all sticks and triggers at full) for 3 to 5 s in kiosk mode: no exit; Back alone, Start alone, Ctrl+Shift, Shift+Q, Ctrl+Q, Back with A, B, X, Y and so on held for a minute in both modes: no exit; alternating Back and Start never builds the chord.

**Click-through smoke test:** `-GTFlowClickThrough` (or `gt.Flow.ClickThrough 1`; it implies the autopilot) walks the loop through `OnUIPointerHover` and `OnUIPointerClick`, the same two functions the mouse path calls: a click on the Wall, a hover and a click on the default Choose card, the lens and radar-floor pills and Launch in the Brief, an initials letter, the replay rate and the Continue pill in the Debrief, a click on the Recap. Plain-C++ version: `click_through_autopilot_walks_the_whole_loop_with_pointer_actions_only` (9 actions through 7 states with one finished aircraft, 11 through 8 with three).

Run commands (by hand):
- Development window with mouse and keyboard: `.../Scripts/world_run_flow.sh GT_Petrel_Milford_R2` (Esc or the window's close button exits).
- Kiosk rehearsal: `.../Scripts/world_run_flow.sh GT_Petrel_Milford_R2 -GTKiosk` (Esc does nothing; hold gamepad Back and Start, or Ctrl+Shift+Q, for 2 s).
- Click-through smoke test with pictures: `.../Scripts/world_run_flow.sh GT_Petrel_Milford_R2 -GTFlowShots -GTFlowClickThrough -GTFlowQuit`.
(`.../` is `/Users/jake.steinerman/Developer/projects/IITSEC-DroneProtectFOB-Unreal/Unreal/GroundTruth`.)

**Windows and Mac notes.** Relied on, Mac-specific: Unreal on macOS reports the physical Command key as Control and the physical Control key as Command, so the chord accepts Control or Command for "Ctrl", and the physical chord on a Mac is Control+Shift+Q (never Command+Shift+Q: macOS uses it to log out). The close button and Cmd+Q are the OS's. Everything else is engine API (`FPlatformMisc::RequestExit`, `IsInputKeyDown`, `FInputModeGameAndUI`, `FScreenshotRequest`). The Windows path is UNVERIFIED: the gamepad key names (Gamepad_Special_Left is Back and Gamepad_Special_Right is Start on XInput, as on the Mac controller mapping) and that Alt+F4 or the window close in a Windows kiosk is not blocked (kiosk needs a fullscreen window without a title bar; this code does not intercept an OS-level close).

## 16. What the capability log can claim in a real run today, and what the two core capabilities need

**Update 2026-11-28: the log now also claims three more real Cesium capabilities, each from its own recorded evidence, sampled with the tile count: imagery (an active `UCesiumRasterOverlay` on a tileset with tiles on screen), real-world sun and sky (a visible `ACesiumSunSky`) and georeferencing (the default `ACesiumGeoreference` resolved). So a normal flight now lists up to four cards: tiles, imagery, sun and sky, georeference. Not yet verified in the editor.** Original text: in a real run the log could claim exactly one capability, streaming 3D Tiles. The evidence is the count of visible tile components of the level's `ACesium3DTileset` actors, sampled once a second (a proxy; bytes streamed are not measured and are never quoted). The card's window is real: `FirstSeenSeconds` and `LastSeenSeconds` are the recorded session times of the first and last sample with tiles, and `FlightFirstSeconds` and `FlightLastSeconds` (with `bSeenInFlight`) are that window clipped to the flight and converted to the flight clock (0 at launch, ending when the run ends, for example 0:00 to 0:32 for a 32 s flight); they are read from the log, not from sample text (`capability_log_windows_come_from_recorded_times_on_the_session_and_flight_clocks`; the session clock now counts real time, not the clamped frame time). Vector tiles, Gaussian splats and Blueprint metadata styling are all NOT claimable now (not rendered): the Recap lists only tiles. The compound's cyan and red colouring is project code, recorded in a separate `placeholder` block that never makes a card.

**Vector tiles (core; spike V not built) need from the flow and the log:**
- A vector overlay in the mission map: a `UCesiumVectorTilesRasterOverlay` (or the fallback GeoJSON overlay) on the terrain tileset, and the mission data (`missions.json`) naming it per mission, which also turns the Choose card's `bVectorLayersReady` chip true.
- Evidence the director can read each frame: whether the overlay is ready, how many features are drawn (the Drop screen's `Drop.VectorFeatures` and `FGTUIExtras::DropVectorFeatures`), and how many layers. The director calls `FGTCapabilityLog::RecordVectorFrame(dt, ready, featuresOnScreen, layers)` every frame; the card appears after 2 s of features on screen (the rule in the storyboard's log) and is always marked "technology preview". Without a way to count drawn features from the plugin, the director cannot make that call honestly; spike V must say what the plugin exposes.
- The Brief's vector legend and the debrief map layers are UI work from the same data.

**Blueprint metadata styling (core; spike M not built) needs:**
- A facilities tileset per mission carrying structural metadata (name, category, height, `exposure_m` = floor minus roof from the WS2 floor), a `UCesiumFeaturesMetadataComponent` with a style class implementing `ICesium3DTilesStylingProvider`, and the mission data naming the tileset.
- The director replaces the placeholder compound with it: the structures' `FGTStructureInfo` (name, category, height, hidden margin, seen flag) come from the picked tile metadata (`UCesiumMetadataPickingBlueprintLibrary`), the Scan picks the mast from the tile and the card says "read from tile metadata" (`FGTUIExtras::bMetadataFromTiles` true), the Brief's X cycles the lens through `RefreshStyle()`.
- The style class reports to the log: `RecordCesiumStyling(evaluations, structuresStyled, readAProperty)` when it runs and reads a property, `RecordCesiumLensChange()` per lens change and `RecordCesiumPick()` per pick. The card appears only when the style class ran on a tile and read a property. Until then the card is absent and the compound stays a placeholder.
- A way for the style class to call back into the log (an interface the director registers), since the class is a Blueprint-facing object.

I did not start either spike.

## 17. Straight canal for the fixed wing (Corinth Canal idea): feasibility study

Analysis only, `Source/GroundTruthTests/Test_Corridor.cpp` (run `run_tests.sh corridor_feasibility` for the full table of 80 rows). Setup: PETREL spec, 120 Hz fixed step, a straight 1.5 km canal along east, water at 0 m, vertical 80 m walls, no radar, start 30 m above the water at 25 m/s; a breach is the aircraft (0.9 m contact radius) reaching a wall below the wall top, so the free half width is half the canal width minus 0.9 m. Wing span is not modelled (the core's contact is a point with a radius). Pilots: the precise scripted follower; the seeded wander follower of r2 (10 m lateral, +/-10 percent speed, 12 seeds); two stick-level human MODELS (a delayed, noisy proportional-derivative steerer: "attentive" 0.2 s delay and 0.10 stick noise, "casual" 0.35 s delay and 0.30 stick noise). The human models are mine, not measured people; treat them as a stress ladder.

**Completions out of 12 (lateral excursion: mean of the per-run maximum, worst run)** with no assist (the pilot's own altitude hold), at 25 m/s:

| Canal width | Precise | Wander 10 m | Attentive human | Casual human |
|---|---|---|---|---|
| 21 m (free half width 9.6 m) | 12 (0.0 m) | 12 (6.4 m mean, 8.0 worst) | 12 (3.2, 4.1) | **0** (9.6, 9.7: hits the wall every time) |
| 40 m (19.1 m) | 12 | 12 (6.4, 8.0) | 12 (3.2, 4.1) | 12 (14.3, 19.1: touches the limit) |
| 60 m (29.1 m) | 12 | 12 | 12 | 12 (14.3, 19.1) |
| 100 m (49.1 m) | 12 | 12 | 12 | 12 |
| 150 m (74.1 m) | 12 | 12 | 12 | 12 |

**The terrain-hug assist.** The stock assist samples the terrain 25 m to each side, so in a canal narrower than 60 m it sees the walls and lifts the aircraft over the rim (median altitude 110 m at 21 m and 40 m wide): the run completes with no contact, but the aircraft is NOT in the canal. Casual human at 21 m with the stock assist: 5 of 12 (the climb-out is untidy). With the side probes switched off (a profile change, not tested in other widths) the aircraft stays at 30 m and the results equal "no assist": casual 0 of 12 at 21 m, 4 of 12 at 40 m, 12 of 12 from 60 m.

**Realistic widths for casual visitors:** 60 m and wider are safe (12 of 12 for every pilot model, worst excursion of the casual model 19 m on a 29 m half width). 40 m is borderline for a casual pilot (12 of 12 here, but the worst excursion reaches the wall); fine for an attentive one. 21 m is not realistic without help: the wander follower survives (it never swings wider than 8 m), an attentive pilot survives, a casual one hits a wall in every run. The 25 m/s cruise with a 50 m turn radius means a stray 10 degree heading error moves the aircraft 4 m sideways per second; the roll-in takes 0.5 s.

**What a 21 m canal would need: a wall guard.** Tried (`FWallGuard` in the test): it measures the free space to terrain at the aircraft's own altitude on both sides of its track, predicts the lateral position a second ahead from the lateral speed, and blends the bank stick toward a PD centring command (Ky 0.03 per m, Kv 0.20 per m/s). It only edits the bank stick, so the fixed-wing rules are kept (the model's roll-in limit and turn rate still apply; no teleport, no instant yaw, no hover, minimum speed held: 24.9 m/s and up for the human models). Light authority does NOT work: a guard that only engages near the walls, or blends 30 to 50 percent, left the casual model at 0 to 5 of 12 in 21 m, because the stick noise leaks through and the two controllers fight. What worked is a guard that always owns at least 70 percent of the bank stick (rising to all of it near a wall): casual human 12 of 12 at 21 m with the worst excursion 7.8 m (1.8 m of wall clearance; mean RMS 2.4 m), attentive 12 of 12 (worst 2.4 m), wander 12 of 12 (worst 6.0 m). In plain words: at 21 m the pilot is largely on rails (lane keeping), which is a different game from steering through bends. It also needs a "wall" notion in data (terrain above the aircraft's altitude within 40 m sideways). A real implementation belongs in WS3's pilot, with the wing span added to the clearance.

**What a straight corridor does to the masking game and the lock timer.** No bends means the radar either looks along the canal or across it, and both are bad:
- A radar on the canal axis (at an end, or in line) sees the whole run: at 25 m/s a 1.5 km run is 60 s of exposure against a 3.0 s lock (5.0 s on r2): unwinnable at any altitude, since the floor is the water.
- A radar on the rim, offset d from the axis, sees down into a 21 m canal only at a shallow angle: with the antenna 12 m above the 80 m rim, the floor at the canal centreline is 80 - 12 x 10.5 / (d - 10.5) m above the water: 66.7 m at d = 20 m, 76.8 m at 50 m, 78.6 m at 100 m. The whole run at 30 m is hidden by 37 to 49 m: the lock timer never starts, there is no decision to make, and the only way to be seen is to climb out of the canal (about 13 s at the 6 m/s climb limit).
The masking game needs terrain that changes what the radar sees along the route: doglegs or bends, a shoulder or a gap in a wall, a side valley, an unavoidable stretch, a bridge to pass under. A straight canal is a precision-flying game, not a masking game.

## 18. Origin shift: is it needed for HALCYON (8 to 10 km from the origin)?

**Float precision, worked out.** A 32-bit float has 24 significant bits, so its spacing at distance r is 2 to the power (floor(log2 r) - 23). In Unreal's centimetres: 8 km is 800,000 cm, which lies in [2^19, 2^20): spacing 2^-4 cm = 0.0625 cm = 0.6 mm; 10 km is 1,000,000 cm, the same bin: 0.6 mm. In metres: 8 km is 0.49 mm and 10 km 0.98 mm. At 160 m/s and 60 frames per second the aircraft moves 2.7 m per frame, so a millimetre is far below anything visible. Beyond that, UE 5 uses double precision for world positions (large world coordinates), renders camera-relative, and Cesium puts tile vertices relative to each tile's centre with double transforms, so the float resolution of an absolute position is not what limits the picture. The only place the numbers get coarse is the Drop from 2,500 km: a float spacing there is 2^4 = 16 cm, but at that range nothing can show it. No jitter or precision loss is expected at 8 to 10 km.

**How the aircraft is placed (read-only).** `FGTGeoMapper` converts the core's ENU position to latitude, longitude and height with the mission's world frame and calls `ACesiumGeoreference::TransformLongitudeLatitudeHeightPositionToUnreal` and the georeference actor's transform every call (it caches nothing), then `AGTGreyboxPawn::UpdateVisuals` sets the actor transform from that each frame in double precision. The map frame is the tangent plane at the georeference origin, which is the mission origin; the HALCYON box is 10 km square, so the aircraft is at most about 7 km from the origin and the globe falls away from the tangent plane by `d^2 / 2R` (up to 3.8 m at 7 km), which the georeference conversion already includes in the aircraft's, the camera's and the floor mesh's positions. The georeference origin itself already "covers" the large-world question; no rebasing is needed at 8 to 10 km.

**Recommendation: do not attach `UCesiumOriginShiftComponent` now.** Its useful mode here would be `ChangeCesiumGeoreference`, which moves the georeference origin as the pawn flies. That would move every actor that is not anchored to the globe: the placeholder compound parts (placed once in world coordinates), the floor mesh, the markers and the PlayerStart (`WORLD.md` attaches those to a floor actor with a globe anchor, so they would follow, but the compound parts are not anchored), and the pawn itself is positioned by us each frame, so it would fight a component that also moves it. It also needs every `Cesium3DTileset` and every anchored actor to be Movable. The current setup has no precision problem to fix, so the change would add risk for no benefit. Revisit only if a mission is longer than about 20 km from its origin, or a precision artefact is actually seen.

**Patch proposal, only if it is ever needed (not applied; it touches the pawn, which is mine, but also the map actors, which are gt-world's):**
1. `Greybox/GTGreyboxPawn.{h,cpp}`: add `#include "CesiumOriginShiftComponent.h"` and `#include "CesiumGlobeAnchorComponent.h"`; in the constructor create a `UCesiumGlobeAnchorComponent` and a `UCesiumOriginShiftComponent` on the pawn, `OriginShift->SetMode(ECesiumOriginShiftMode::ChangeCesiumGeoreference); OriginShift->SetDistance(300000.0);` (Unreal units: shift when the pawn is 3 km from the origin). Because the pawn's transform is set every frame from `FGTGeoMapper`, also set the pawn's position through the globe anchor (`MoveToLongitudeLatitudeHeight`) instead of `SetActorLocationAndRotation`, or leave the anchor to follow the actor.
2. `Greybox/GTRelayCompoundActor.cpp`: add a `UCesiumGlobeAnchorComponent` to the actor so its parts shift with the origin.
3. Check that `Config` makes the tilesets Movable (the world map scripts, `world_build_map.py`) and that the floor mesh and markers carry globe anchors (they do per `WORLD.md`).
4. No Build.cs change (CesiumRuntime is a dependency). Verify in the editor: no pop when the origin shifts, and `FGTGeoMapper` still places the aircraft on the terrain (it reads the georeference live, so it should).

## 19. Corridor collision and wall-proximity cues (2026-11-09)

What it is: our own corridor data (centreline in ENU metres, a width profile, a wall-height profile; `Docs/GroundTruth/RADAR_FLOOR.md` 15.6) turned into a flight-side model, cues, a close-and-hidden score term, a soft assist and a bounce. Never Google geometry. Until gt-radar's real missions carry a `corridor` block everything is tested on synthetic corridors, and a mission without the block flies exactly as before.

Files (all plain C++, header-only, compiled by the test runner under `-Werror`): `Flight/GTCorridor.h` (model, query, cue tracker, stats, track flags), `Flight/GTWallAssist.h` (assist and the input wrapper), `Greybox/GTGreyboxMission.h` (`GTLoadCorridorBlock`: `centreline_enu_m` or `centreline` with `"frame":"lonlat"`, `stations`, `agl_ref_m`, `assist`; a bad block leaves the mission loading with no corridor and a `CorridorError`), `Flight/GTFlightRun.{h,cpp}` (`SetCorridor`, wall contact, cues each tick). Tests: `Test_WallCorridor.cpp`, `Test_WallAssist.cpp`, `Test_CorridorRaster.cpp`, one in `Test_CapabilityLog.cpp`.

Frame: arc length s along the centreline, LEFT and RIGHT as seen travelling along it. A wall blocks while the aircraft's height above ground is below that wall's height; above it nothing happens.

Cues (seconds of travel at the current speed, with the aircraft's minimum speed as a floor, 6 m/s for a multirotor): warning 2.4, alert 1.2, near miss 0.5; hysteresis 1.25, hold 0.3 s. A near miss counts when the near-miss level was reached and the aircraft then got back to 1.5 s with no contact. The levels go into the track as flags (`GTTrackWallFlags`, bits 4 to 7, no format change) and into `Live.Wall`, `Debrief` and the capability log (`project_corridor`, not a card).

Close-and-hidden: within 1.6 s of travel of a wall while hidden, 100 points per second times a multiplier (1 plus 0.5 per full 2 s of streak, to 3.0), capped at 3000. Display only; the ranking is unchanged. A contact or building lock resets the streak.

Wall contact: the horizontal velocity into the wall comes back at 30%, 15% speed loss, push-out of the penetration plus 0.25 m, no teleport (largest step 0.29 m per tick in the test). A fixed wing is re-initialised wings level and never below 1.05 times its minimum speed; a multirotor keeps its drift. It counts as a contact.

Soft wall assist (`gt.Greybox.WallAssist`, default 1; the pawn wraps the held stick in `FGTWallAssistSource`; the scripted autopilot is not wrapped):
- Fixed wing: bank only (lane keeping). Authority is a standing minimum that falls linearly from 70% at 40 m of width to nothing at 150 m, or a ramp on the predicted lane offset, whichever is more. Speed is never touched, so the minimum airspeed holds.
- Multirotor: a push away from each blocking wall, from the warning distance to the near-miss distance but never starting closer to the middle than 0.6 of that wall's room (a 10 m slot is inside the warning distance everywhere; the push must leave its middle alone), the part of the pilot's stick that heads for the wall faded out as it nears, a wall being approached fast counts as nearer (0.6 s), and a forward-stick limit of clearance / (1.2 s x top speed), never below 30% of the stick.

Measured (synthetic straight corridors, 12 seeds, four pilots: precise follower, wander follower, and stick-level human MODELS of mine, a delayed noisy PD steerer; not measured people):
- PETREL, 21 m canal: casual human 0 of 12 clean (2.4 wall contacts a run) without the assist, 12 of 12 with it; attentive human and precise follower 12 of 12 both ways. At 40 m the assist costs nothing. At 100 m the authority is 0.32; at 150 m and 240 m it is 0 and the results are identical to no assist. Minimum speed 25.0 m/s with the assist (17.7 m/s without, where the bounce slowed the casual pilot).
- LANTERN, slots of 10, 20, 30 m, 500 m: precise, wander and attentive pilots clean 12 of 12 in every slot with the assist; the casual model is 9 of 12 in the 10 m slot (2 of 12 without), 12 of 12 in 20 m and 30 m. The cost is time, by design: the precise pilot takes 117 s, 60 s and 41 s in the 10, 20 and 30 m slots against 36 s with no assist. A 10 m slot at 13 m/s is already 0.4 s from a wall at the centre, so it cannot be flown fast; this conflicts with a par time near the unassisted time, so a LANTERN par over a tight corridor has to be set with the limiter in. The first version of this limiter (clearance over 2.4 s times top speed, scaling the stick) made every slot narrower than about 50 m crawl at 3 m/s and caused a pile of ground strikes in my test pilot; that is fixed. A hands-off multirotor sinks while it strafes, so the test pilots fly with the stock terrain height hold.

Zion Narrows at 2.5 m cells (`Test_CorridorRaster.cpp`, an ideal vertical-wall slot point-sampled onto a 2.5 m grid at 100 phases and 3 angles, sampled back bilinearly): the apparent width minus the true width, at the middle of the wall height, is within one cell (2.5 m, mean -0.1 m) for slots of 6, 10, 20 and 30 m; near the floor (5% of the wall) the slot reads narrower by 2.7 m on average (up to 5 m, two cells), near the rim (95%) wider by 2.5 m on average (up to 4.5 m). No slot of 6 m or more closed at any phase or angle. So the claim is: "width good to about 2.5 m at mid-wall height for 6 to 30 m slots; the apparent slot is narrower low down, which is the safe direction for a corridor that is flown at 10 to 20 m above a 100 m wall; below about 10 m the relative error is 25% or more and it should not be called measured". A synthetic bound on the sampling geometry only: real walls have a batter and ledges, and the real raster is a triangulated mesh, so nothing here is a measurement of Zion. For gt-radar: bake the width profile at the flight height, not at the rim.

Not done and not verified: no Unreal build or run (syntax checked with clang against the engine flags); the real corridor files (the loader accepts them as soon as the blocks exist); the effect in the real cinematic or Cesium views; the autopilot on corridor missions; a measured human at the stick. No Build.cs change.
