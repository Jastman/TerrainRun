# World load gate, loading screen and launch beat (2026-11-18)

Status: SOURCE DONE, plain-C++ tests 272/272. Smoothing pass (2026-11-18, Jake: "takes long, jumps between statuses") BUILT in UE and run once (2026-11-19, one gated loop Wall to Wall, 140 s, no errors); gallery stills 04d/04e/04f checked by shot-reviewer (bar and percentage agree, steps and words consistent, reveal clean). Motion and timing of the bar and fade NOT judged from stills: Jake's eye needed.

## What it does
- App start and every mission drop wait until the Cesium world is fully loaded before the picture is shown. A loading screen (the app's own look: night, amber, logo pair, drifting contour lines) covers the world meanwhile, then fades out over 1 s.
- Arcade plays the full globe dive on the first player-viewed drop of each game launch. On later Single Player, Free Fly, and Versus Battle drops, Button 1 (A / Enter) skips the rest of the dive once the mission gate confirms streaming readiness and the loading cover is gone. It cannot skip streaming, a timeout/stall fallback, or the launch countdown.
- After the Brief the loop goes Launch (new state, between Brief and Fly): a 2.2 s pre-flight / takeoff beat (camera eases from the Brief view to the chase camera behind the aircraft, four checks tick off), then a 3-2-1, then Fly starts with a MISSION START banner (first 1.8 s of Fly). The aircraft stays on the line until the countdown ends. Confirm is ignored in Launch.

## Where
| Piece | File |
|---|---|
| Gate logic (pure C++, tested) | `Source/GroundTruth/Flow/GTLoadGate.h`, tests `GroundTruthTests/Test_LoadGate.cpp` |
| Controller: Wall and Drop hold while `Host.bWorldReady` is false; Launch state | `Flow/GTFlowController.h`, snapshot structs in `Flow/GTFlowSnapshot.h` (`FGTLoadingState`, `FGTLaunchState`) |
| Sampling Cesium + virtual preload cameras | `World/GTWorldPreload.h/.cpp` |
| Wiring (gate, preload views, Launch camera) | `Flow/GTFlowDirector.cpp` (`UpdateLoadGate`, `BuildPreloadViews`, `ComputeStatePose` Launch case) |
| Screens | `UI/GTUIScreensLoading.cpp` (`Loading`, `Launch`, `MissionStartBanner`); paint switch in `UI/GTUIScreens.cpp` |
| Gallery frames | `04b_launch_preflight`, `04c_launch_count`, `04d_loading_launch`, `04e_loading_mission`, `04f_loading_reveal` |

## Gate rules (`FGTLoadGate`)
Ready only when: at least 1.5 s have passed, every visible active `ACesium3DTileset` reports `GetLoadProgress() >= 99.9` and support items are ready, held stable for 0.9 s. Timeout per reason: 60 s at app launch, 45 s per mission (was 75 s for both); it then starts with what it has and the loading screen says so. Tilesets with `SuspendUpdate` set or hidden (the Brief hologram) do not count. Gate time is real time (step clamp 1 s, was 0.25 s).
Shown bar (decoupled from Cesium's jumpy number): critically damped follower (0.45 s) with a speed limit (0.55 per s, so the same at 4 fps and 60 fps), never backwards, plus a slow time-based creep floor (to 86% over about 30 s) so a long stream never looks stuck. Below 80% while support items are missing, below 94% while loading. When the load is really done (or on timeout) a finishing sweep of 0.35 to 1.3 s carries it to exactly 100%, and only then is the gate ready. The stage never goes backwards.
UI (`GTUIScreensLoading.cpp`): the three steps (Terrain, Buildings, Detail) and the stage words are driven by the shown value in thirds, with crossfades and a continuously filling marker, not by the raw stage. Percentage is the integer floor of the shown value.
Preload: while a mission loads (and through the flight) virtual Cesium cameras sit on the drop path, the start, the chase pose and about every max(450 m, route/8) along the route at 140 m AGL (max 16), so tiles along the route are already refined at launch. They are removed on Wall, Choose and Recap.

## Run 2026-11-19 (this build, `GTFlow-20261119-094721.log`)
Launch gate ready after 15.0 s. Mission gate (real_lantern_zion, 8 preload views) TIMED OUT at 45.5 s with World Terrain at about 43% (creeping about 1 pct per s); the hidden hologram tileset is skipped by the gate, so the slow part is the real world terrain. Open: stream speed under 8 preload views (fewer or staged views, or a different release rule, is Jake's call).
Reveal: loading content (logo, words, bar, steps) now clears in the first 40% of the 1 s reveal and only the backdrop dissolves, so the next screen's title no longer collides with it.

## Measured earlier (other sessions' logs, editor `-game`, about 4 fps while loading)
Launch gate 35 s and 50 s. Mission gate hit the old 75 s cap, held by the hidden Brief hologram tileset (now skipped in `GTWorldPreload.cpp`; effect in the engine NOT verified). Every 5 s the log has `GTLOADPROGRESS <label> (<name>) <pct>% hidden=<0|1>` for tilesets under 99.9% (silence with `-GTQuietTilesetProgress`), and `GTFLOW load gate ready after N s` at the end.

## Flags and QA
- `-GTNoLoadGate` skips the gate (QA scripts that depend on fixed Wall or Drop timing may need it).
- Autopilot and `GTInputScript` know the Launch state; the shot planner has no Launch shots yet.

## Not verified (needs the editor, preflight first)
1. Whether the hidden-tileset skip stops the mission gate hitting its cap (read `GTLOADPROGRESS` lines of one gated run).
2. Whether Cesium can read 100 before tiles are requested (the 1.5 s minimum and the 0.9 s stable window are the guard).
3. Frame cost of up to 16 virtual cameras during flight.
4. How the smoothed bar, stage crossfades, Launch camera blend, countdown and banner look and feel (stills via shot-reviewer, then Jake's eye on motion).
5. The "takeoff" is a camera and HUD beat, not a physical takeoff animation.
6. Why a cold launch streams for 35 to 50 s, and whether fewer or staged preload views would cut it (staging after reveal would relax the "never low-res" promise: Jake's call).
