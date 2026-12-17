# Ground Truth: flight core, radar margin, scoring and tests (WS3, gt-flight)

Status: 2026-11-09. Owner: session gt-flight. Everything here is plain C++ (no Unreal headers) except the copied `Audio/` files. All aircraft behaviour is fictional and illustrative; the synthetic radar floor and the detection model are illustrative and not a real radar. Nothing here was built or run inside Unreal; the tests were built and run with Apple clang 21 (`-std=c++20`), see "How to run" and "Not verified".

## What exists

| Area | Files (under `Unreal/GroundTruth/Source/GroundTruth/`) |
|---|---|
| Math | `Flight/GTMath.h` (`FGTVec3`, `FGTQuat`; formulas mirror Unreal's, so the ported physics keeps its numbers) |
| Flight model | `Flight/GTFlightModel.{h,cpp}` (port of the old `FFOBDroneFlight`, metres, 120 Hz step called by the run core) |
| Aircraft as data | `Flight/GTAircraft.{h,cpp}` (LANTERN, PETREL, HALCYON, MOTH specs; per-aircraft assist profile) |
| Pilot and assist | `Flight/GTPilot.{h,cpp}`, `Flight/GTTerrainAssist.{h,cpp}` |
| Run core | `Flight/GTFlightRun.{h,cpp}`, `Flight/GTMission.h` (mission as data keyed by aircraft id) |
| Queries | `Flight/GTQueries.h` (`IGTGroundQuery`, `IGTFloorQuery`, `FGTHeightGrid` with bilinear sampling and grid adapters) |
| Scripted pilot | `Flight/GTRoutePilot.{h,cpp}` (stick-level route follower; drives the forgiving-success test and the ghost) |
| Radar | `Radar/GTRadar.{h,cpp}` (margin, exposure accumulator, lock timer, closest call) |
| Scoring | `Scoring/GTScoring.{h,cpp}`, `Scoring/GTRunSummary.h`, `Scoring/GTRandom.h` |
| Track and ghost | `Scoring/GTTrack.{h,cpp}` (recorder, lossless binary round trip), `Scoring/GTGhost.{h,cpp}` |
| Audio (copy only) | `Audio/GTFlightSynth.{h,cpp}`, `Audio/GTFlightAudio.{h,cpp}` (renamed copies; WS9 takes over later) |
| Tests | `Source/GroundTruthTests/` (`run_tests.sh`, harness, `GTTestSupport.h` synthetic terrain, six test files) |

`Docs/GroundTruth/FLIGHT.md` (this file) is the only doc. The old project was read only; nothing under `Unreal/DroneProtectFOB` was modified, moved or deleted, and its `Saved/` folder was never read.

## Copy manifest (decision a)

Sources read from the old working tree at copy time (`Unreal/DroneProtectFOB/Source/DroneProtectFOB/Apps/`), SHA-256 of the originals:

| Source | SHA-256 | Used for |
|---|---|---|
| `FOBApp_DroneFlightSynth.h` | `574a9422d26e95dd316c350271111e9330fa6fb4b61efe483a171241d97682e5` | renamed copy `Audio/GTFlightSynth.h` |
| `FOBApp_DroneFlightSynth.cpp` | `0e14a1a69c19368e15fd150789aa99ac4c18e76b840e803b9b51b3a53063756a` | renamed copy `Audio/GTFlightSynth.cpp` |
| `FOBApp_DroneFlightAudio.h` | `fbf4508d2b9a95b418572940cdc74286491ed11c36f04ad240e043bb23bda857` | renamed copy `Audio/GTFlightAudio.h` |
| `FOBApp_DroneFlightAudio.cpp` | `a065c5b44186d05f1d1d5c8fd89457f35d6c952874514fa17b1822be3effa527` | renamed copy `Audio/GTFlightAudio.cpp` |
| `FOBDroneFlight.h` / `.cpp` | `267ef31adf0e398f425f1cbbb064deb0db53fa755fbeb965570283d8bff5f790` / `96c3975af79d7a6ee819d5d31795b025095bea6ee581cef0af76c82de0acbb19` | PORTED (not byte-copied) to `Flight/GTFlightModel.*`: it depends on `FVector`, `FQuat` and `FRotationMatrix`, and the tests must build without Unreal |
| `FOBApp_DroneFlightModel.h` / `.cpp` | `cea4fcc458e78f5983e9ffe37431629ed0bf2787b68bae6408ff68b6e162dc2d` / `2a5a2b35b920c152cb82a22e17fa112a4cbc35b1c6dfc6ebc7ab30e3b6ac15e8` | airframe constants into `Flight/GTAircraft.cpp`; `FPilot` trimmed and changed into `Flight/GTPilot.*`; `RecoverRacerWing` ported into `FGTFlightRun::HandleContact`. Racer course parser NOT carried over (missions are data, WS4) |
| `FOBApp_DroneFlightScoring.h` / `.cpp` | `2f2afb3f525aec8dbdc43acac702009b6282ab8e100f71e4fb93308249edcf79` / `5fc88aef2bdbc088bd8800f0700c618886a0d33a3d2643de6115178e8ce8bd75` | `FFlightRandom` copied into `Scoring/GTRandom.h`; time-bonus and grade bands reused in `GTScoring`. Gate, ring, boost, wind and checkpoint-clock code not carried over (Ground Truth has none of them) |

SHA-256 of the copies written to `Audio/` (after the rename `FOBDroneFlightAudio` to `GTFlightAudio`, `UFOBFlightSynthWave` to `UGTFlightSynthWave`, `FFOBFlightAudio` to `FGTFlightAudio`, `DRONEPROTECTFOB_API` to `GROUNDTRUTH_API`, console variable `fob.Flight.Volume` to `gt.Flight.Volume`, include paths to `Audio/...`):
`GTFlightSynth.h` `9d730ccb...06d5`, `GTFlightSynth.cpp` `c8766fdb...57ea`, `GTFlightAudio.h` `c79b7733...f30e`, `GTFlightAudio.cpp` `fa3e4a12...5559`.

## Conventions

- Metres, seconds, radians. World frame is local ENU, right-handed: X east, Y north, Z up. **Z is absolute elevation**, the datum of the radar floor raster. The editor adapter converts from Unreal's frame (Unreal's Y points south when georeferenced; flip it in the adapter).
- Heading is radians clockwise from north.
- The core steps at a fixed 120 Hz (`FGTFlightRun::StepSeconds`). Stick input is sampled once per tick through `IGTInputSource`; humans return the latest stick state, ghosts return a pure function of sim time. The simulation never reads frame time, so a run is replayable at any frame rate.
- **Radar margin has two sign conventions on purpose.** `FGTRadarSample::MarginM` = aircraft absolute height minus floor height (the brief): positive = above the floor = SEEN. `HiddenMarginM` = floor minus aircraft: positive = hidden, which is the sign of the storyboard gauge ("+31 m hidden", "-50 seen") and of a structure's `exposure_m` (floor minus roof height). WS6 and WS13 should use `HiddenMarginM` for display and for the Exposure lens so they never flip a sign by hand. Exactly on the floor counts as hidden. No floor data (off the raster, or no floor) counts as neither seen nor hidden: it never ends a run.
- Seed and determinism: identical on one platform and build. The physics uses libm (`sin`, `cos`, `exp`, `atan2`), so bits can differ between Mac and Windows; ship a recorded ghost track rather than a seed if a cross-platform ghost matters.

## How the editor uses it (for WS4 to WS6)

1. Implement `IGTGroundQuery` (Cesium World Terrain or the offline raster; never Google 3D Tiles geometry) and `IGTFloorQuery` (the baked floor raster, via `FGTHeightGrid` or your own reader). Both return false where there is no data.
2. Fill an `FGTMissionSpec` per aircraft (start, goal, route, par, `FGTLockConfig`; terrain assist on by default).
3. `FGTFlightRun::Start(...)`, then each frame `Advance(frameSeconds, inputSource)`. Read position, `GetRenderPosition()/GetRenderAttitude()` (interpolated), `GetRadar()` (margin for the gauge), `GetExposure()` (lock fraction, exposure seconds), `GetPhase()/GetOutcome()`, `GetTrack()` and `GetSummary()` for the debrief and the leaderboard.
4. Ranking is per aircraft: `GTCompareRuns` (completed first, then less exposure, then less time). The point value in `GTScoreRun` is DRAFT and for display only; every constant is in `GTScoringConstants`.
5. The lock timer defaults are `LockSeconds` 3.0 and `DecayPerSecond` 0.5 (the brief gave no decay number; 0.5 means brief hides slow the lock but repeated exposure still ends the run). Change them in the mission data.

## Aircraft, as built and as measured

All numbers below are printed by the tests (`./run_tests.sh`), simulation in the ported model at 120 Hz.

### PETREL (hero, built first)

Constants from the old `MakeSurveyWing`: 7 kg, 17 / 25 / 38 m/s, 30 deg/s command, bank limit 0.85 rad, climb limit 6 m/s. One deliberate difference: `bFollowTargetRate = true` (the old survey preset left it off and the old racer turned it on; without it the attitude trails a steady turn and the wing turns two to three times wider than its estimate).

- Full-stick turn at cruise: 25.5 deg/s, radius 56.3 m, 360 degrees in 14.1 s, speed 25.03 to 25.03 m/s, 1.51 G at 48.6 degrees bank. This matches the old estimate (25.6 deg/s, 56 m; AIRCRAFT_CHOICE says "about 50 m").
- Envelope under 120 s of random stick: min speed 16.3 m/s (stall 12.0), never reverse, sideslip at most 6.9 deg, vertical speed at most 5.2 m/s. No instant yaw: heading change in the first 0.1 s after a hard-over stick is 0.02 deg and no tick exceeds 0.214 deg (limit rate 30 deg/s is 0.25 deg/tick). Climb peaks at 5.98 m/s against the 6.0 limit.
- Terrain-hug assist: AGL 40.7 to 50.4 m over rolling terrain (band 20 to 140, preferred 45), zero contacts, zero saturated ticks. A 300 m cliff the wing cannot out-climb makes the assist saturate and report it (732 ticks), the wing bounces once and keeps flying at 24.3 m/s or more, vertical speed stays at the 6.0 limit.
- Forgiving success (scripted stick following the 1.5 km synthetic valley, assist on, preferred AGL 30 m): COMPLETE in 58.1 s at cruise, 1.12 s exposed, no contacts. At 1.28 times cruise (32 m/s) it completes in 45.7 s with 0.86 s exposed. The same run flown at the top of the AGL band (140 m, well above the 60 m mask) is LOCKED after exactly 3.0 s of exposure.
- **Finding:** AIRCRAFT_CHOICE quotes a mission of "about 1.5 km" in 47 s for PETREL. At the 25 m/s cruise, 47 s covers about 1.2 km; 1.5 km needs about 32 m/s average, which is inside the 38 m/s maximum. Pick the mission length or the par accordingly.

### LANTERN (second, on the fixed-step path)

The old racer integrated multirotor velocity kinematically at frame dt. The core now flies LANTERN through the Newton multirotor branch of the model (the branch the old racer never used): velocity command, acceleration limits, tilt, 0.12 s thrust lag, attitude loop 25 and 10. Constants unchanged: 6 kg, 14 m/s max, 80 deg/s yaw, climb limit 4 m/s.

- Determinism: the same sim-time stick schedule at 30 fps, 144 fps, irregular frames and 0.5 s hitches gives a bit-identical position and attitude after 20 s (test `lantern_is_fixed_step_deterministic_at_any_frame_rate`).
- It hovers (drift 0.000 m over 10 s), strafes (13.99 m/s sideways with the nose held) and reverses; random stick never exceeds 10.0 m/s horizontal, 3.1 climb, 3.6 descent.
- **Responsiveness (the brief asked for numbers):** base tune: 0 to 90 percent of 14 m/s in 2.36 s (peak 6.8 m/s^2, 36 deg tilt), stop from full speed in 2.67 s over 19.9 m, nose catches the commanded heading with 0.39 s lag, climb 4.0 m/s. The limit is the 0.7 g lateral acceleration cap, not the thrust lag or attitude loop. **Proposal** (not applied as default; `GTMakeLanternResponsiveSpec()`): lateral limit 0.9 g, velocity response 2.0, attitude 35 and 12, torque 8 N m. Result: 1.85 s to 90 percent (22 percent faster), stop in 2.07 s over 15.7 m, yaw lag 0.33 s, tilt 43 deg. From the sweep that picked it (scratch run, not a committed test): 1.1 g with response 2.0 gives 1.62 s to 90 percent but 50 deg tilt; response alone barely helps (2.6 at 0.7 g gives 2.21 s). All still fictional; MOTH's own tune is 1.2 g. Decide after playtest 1.
- Canyon test (700 m, minimum bend radius 60 m, assist on): COMPLETE in 69.0 s at 85 percent of top speed, 1.77 s exposed, no contacts, never more than 5 m from the centreline.
- **Finding:** 0.7 km in 47 s needs about 14.9 m/s average but the maximum is 14 m/s. A straight line flat out takes 50 s, with bends 60 to 70 s. Either shorten the LANTERN mission to about 0.55 km, give it a longer par, or use the proposed tune plus MOTH-like speed if LANTERN is swapped for MOTH (18 m/s).
- The assist on a 26 degree hill (steeper than the hex can climb at 8 m/s) saturates and says so; clearance held (min AGL 4.6 m against a 3 m minimum).

### HALCYON retune (done in the new core only)

The retune is in `GTAircraft.cpp` (`MakeHalcyon`); the pre-retune constants are kept as `GTMakeHalcyonLegacySpec()` so the tests print before and after.

**Before, measured in the ported model:** the old jet holds **4.12 deg/s** at cruise (radius **2241 m**, 1.6 G at 60 degrees bank, 360 degrees in 87 s). The paper estimate was 6.1 deg/s and 1.5 km; the simulation is worse because the old jet did not set `bFollowTargetRate`, so the attitude lags the turn as the old comments describe.

**Targets that held, with the values adopted** (test numbers in the right column):

| Parameter | Candidate target | Adopted | Result |
|---|---|---|---|
| Bank limit | 80 deg | 80 deg (1.396 rad) | 80.0 deg, 5.74 G sustained |
| Command turn rate | about 25 deg/s | 25 deg/s | stick commands bank, see below |
| Wing area | about 12 m2 | 12 m2 | lift coefficient 0.75 in the turn, angle of attack 0.108 rad against stall onset 0.28 |
| Thrust-to-weight, lag | about 1.0, about 0.5 s | 1.0, 0.5 s | thrust reaches 63 percent of a step after 0.50 s; acceleration at half its peak (6.4 m/s2) after 0.32 s; 90.1 m/s to 95 percent of cruise in 8.4 s |
| Climb limit | about 80 m/s, bounded | 80 m/s | peak 79.9 m/s (needed a model change, below) |
| Attitude loop | about 30 and 12, rate cap 3.5 to 4.4 rad/s | **100 and 22, torque 250000 N m, rate cap 4.0 rad/s (229 deg/s)** | see roll |

**Where the candidate did not hold, and the nearest values that do:**

1. Roll. With the candidate loop (30 and 12) the airframe rolls to 70 degrees in 0.79 s at 147 deg/s peak, over the 0.5 s target. A scan of stiffness, damping, control torque and rate cap found that 100 and 22 with 250000 N m and a 4.0 rad/s cap gives **0.467 s to 70 degrees, 228 deg/s peak roll**, no overshoot, settling at the 80 degree limit. That is inside "roll about 200 to 250 deg/s" and well under 300.
2. The stick roll-in. In the old pilot the turn stick moved a heading target at the command turn rate, so a bank could only build as fast as the target outran the track. For the jet that is 25 deg/s against a 20 deg/s achievable turn, so a full bank took about 6 s to arrive; this, not only the numbers in the table, is a main source of "sluggish". The new pilot makes the turn stick command a bank (through a heading lead), rate-limited by `StickRollInSeconds` (0.25 s for HALCYON, 0.5 s for PETREL). Through the stick, wings level to 70 degrees takes 0.44 s. The aircraft still cannot bank beyond its limit or faster than its own roll response. This changes PETREL's pilot mapping slightly (its model is untouched); the PETREL tests above were run with the new pilot.
3. Climb. The old model hard-codes a 0.35 rad (20 degree) flight-path clamp, so at 160 m/s no `MaxClimbRate` can give more than about 55 m/s of climb; that is what the jet measured with the 80 m/s limit (55.9 m/s). Added model parameter `MaxFlightPathRadians` (default 0.35, so PETREL is unchanged), 0.55 for HALCYON: the jet now peaks at 79.9 m/s, peak pitch 27.4 degrees, minimum speed 159.4 m/s (stall 52.7), never a vertical climb.
4. Six G. The candidate did not enforce one: transients reached 6.9 G in random-stick tests. Added optional model parameters `MaxLoadFactor` (hard cap on the lift the wing produces; 6.0 for HALCYON), `bLiftLimitedBank` (bank limit that shrinks with the lift available at low speed; by hand calculation about 67 degrees at 90 m/s and the full 80 degrees from about 140 m/s, not asserted by a test), and in the run core a vertical-command scale for the jet (`bScaleVerticalByBank`: scale by cos(bank), floored at 0.25, and no climb command near the speed floor).

**The six tests (all pass):**

| # | Test | Result |
|---|---|---|
| 1 | Level turn at cruise 18 to 26 deg/s, radius at most 500 m, speed within 10 percent after 360 degrees | 19.94 deg/s, 462 m, 160.8 to 160.9 m/s (0.1 percent), 18.1 s per 360 degrees. About 4.8 times the old jet's simulated rate |
| 2 | Wings level to 70 degrees in at most 0.5 s, roll under 300 deg/s | 0.467 s, peak 228 deg/s (0.442 s through the stick) |
| 3 | No stall or divergence over a 3 s turn at 6 G; recovery from low speed and high bank | held 7.5 s: peak 5.74 G (cap 6.0), angle of attack 0.108, no stall, speed 159.4 m/s or more, altitude excursion 2.5 m. From 95 m/s at 80 degrees bank with a level command: wings level (0.2 degrees) after 2 s, 2 m altitude lost, speed back to 160 m/s in 12 s |
| 4 | Minimum speed to cruise bounded; throttle step answered in about 0.5 s | 90.1 m/s to 152 m/s (95 percent of cruise) in 8.4 s; thrust 63 percent after 0.50 s |
| 5 | Climb never above the limit, no vertical hover | peak 79.9 m/s (limit 80); never below 159 m/s; peak pitch 27 degrees |
| 6 | Mock alpine route (8200 m, smallest bend 650 m) at cruise stays in the valley, assist not saturated | COMPLETE in 48.8 s (168 m/s average, inside the 160 to 215 m/s the storyboard needs), 0.78 s exposed, 0 contacts, 0 saturated ticks, never more than 56 m from the centreline (rim 1250 m), min AGL 86 m, peak 3.42 G. With a 120 m seeded wander: complete, 105 m off the centreline at most. The same route and pilot with the pre-retune jet leaves the line (446 m off) and is locked after 37.6 s. 54 percent of the route is tighter than the old jet's 1497 m turn radius; none is tighter than the new 461 m |

**Known limit (not fixed, reported):** at the edge of the envelope the jet can slip sideways in abusive combinations. With 120 s of random stick (full bank reversals combined with dives at the 90 m/s speed floor), the peak sideslip is about 40 degrees, a brief partial stall, and it keeps flying (never below the speed floor, never reverse, 6.00 G cap held, no tick turns faster than 20.9 deg/s). A clean full-bank reversal at cruise slips 4.6 degrees at most. If playtest shows a visitor can provoke this, add a low-speed angle-of-attack limiter to the pilot; it needs a decision on how much to protect against slamming the stick. Not done.

## Guard rails (tests)

Fixed wing (PETREL and HALCYON): never below stall speed (and the speed setpoint floors at the minimum speed), forward speed along the nose always positive (no reverse), no sustained sideslip (no strafe), no tick turning faster than the command rate (no instant yaw), vertical speed within the climb limit, no hover. Multirotor (LANTERN): hover, strafe and reverse are allowed and tested, speeds and climb stay within limits. Every one is a test above.

Arcade mission launches use baked ground clearance, not crash immunity. The headless neutral-input check covers the first 5 seconds on each selectable route (including guest aircraft), at both the solo and offset Versus starts, and 15 seconds on both Lauterbrunnen routes. HALCYON's shortened Arcade route starts 350 m above ground; NIGHTJAR (ANTIPODE) keeps its existing launch. Solo crashes still end the run. With instant retry enabled, Start on the crash results restarts from the mission start after a half-second results guard, without a new countdown or tile load.

## How to run

```
/Users/jake.steinerman/Developer/projects/IITSEC-DroneProtectFOB-Unreal/Unreal/GroundTruth/Source/GroundTruthTests/run_tests.sh          # all 43 tests
.../run_tests.sh halcyon      # only tests whose name contains "halcyon"
SAN=1 .../run_tests.sh        # address and undefined-behaviour sanitizers
CXX=g++ .../run_tests.sh      # pick the compiler (on this Mac g++ is also Apple clang)
```
Builds with `-std=c++20 -O2 -Wall -Wextra -Wshadow -Wundef -Werror`. Outputs only to `Source/GroundTruthTests/_build/` (about 224 KB, gitignored by `Source/GroundTruthTests/.gitignore`). The whole run takes about 6 s. No Unreal, no editor, no network.

## Not verified, not done

- **Nothing has been compiled inside Unreal.** An earlier version of `GTMath.h` failed under UE's clang (default member initializers plus a `= FGTVec3()` default argument); that was fixed and every Flight, Radar and Scoring `.cpp` and header now passes `clang++ -std=c++20 -fsyntax-only -Wall -Wextra -Wshadow -Wundef`. It has not been through UBT. The copied `Audio/` files need Unreal (`USoundWaveProcedural`, `CoreMinimal`) and have not been compiled at all.
- The synth, audio wrapper and their cues were copied as-is and are untested here (no standalone test; they were not in scope).
- The synthetic valleys and floors in the tests are made-up analytic shapes, not terrain and not the baked floor. The real FOBHGT1 floor reader is not written (the format is gt-radar's; `FGTHeightGrid` is the container to fill). Real terrain, Cesium sampling latency and coverage holes are untested.
- Playtest feel is untested: the LANTERN and HALCYON numbers come from simulation only. LANTERN's responsiveness proposal and HALCYON's retuned values are for tuning at playtest, not final.
- The scripted route pilot is a precise follower; real visitors are not. The "forgiving success" claim is only that a stick-level scripted input reaches the goal under 3 s of exposure on these synthetic valleys.
- Cross-platform bit-identical ghosts are not claimed (libm).
- MOTH (the spare) is defined and shares the LANTERN path but has no tests of its own.
- Ground-contact recovery (a port of the old wing bounce, and a multirotor settle) is exercised by one PETREL cliff test only.
- Draft items: scoring points and grade, lock decay of 0.5 s per second.

## What this needs from others

- WS1 (gt-skeleton): nothing further; the module include path is `ModuleDirectory`, which these files rely on (`#include "Flight/GTMath.h"`).
- WS2 (gt-radar): the floor raster header spec in `RADAR_FLOOR.md` so a reader can fill `FGTHeightGrid` (the core assumes absolute elevation on the terrain datum, origin of column 0 and row 0, cell size in metres).
- WS4: per-aircraft `FGTMissionSpec` data, and a decision on the LANTERN mission length (budget finding above) and PETREL mission length or par.
- Orchestrator: a UBT build of the module to confirm the Flight, Radar, Scoring and Audio files compile under Unreal.

## 2026-11-09: valley-run skill (gt-flow2): assist modes, PETREL 28 m/s, gates, score lines, an imperfect pilot

Scope: items 3 to 6 of the one-page plan in `SKILL_CONTENT.md` (Jake: the real missions were "a boring straight path, with no skill"). Everything is fictional and illustrative. The tests below prove mechanics (what the numbers do); none of them says a run is fun, and nobody has flown this yet.

### Assist modes (`EGTAssistMode`, `Flight/GTAircraft.h`, `Flight/GTTerrainAssist.*`)
- **Guard** (PETREL's new default): the pilot flies the height. The climb stick moves the wing's altitude hold (as with the assist off). The ground guard acts only when the aircraft is under the assist minimum (PETREL 20 m above ground). It also acts when the aircraft would get there inside the look-ahead at 0.9 of its climb limit, or when its sink rate would carry it there (0.6 s of sink counts as lower). It then asks for a climb back to the minimum plus 2 m, at most the climb limit, and hands back half way there. It stays on while the pilot still pushes down. It only raises the vertical command: the run takes the larger of the pilot's demand and the guard's. It never asks for a descent and never touches heading or throttle, so a fixed wing still cannot hover, reverse, yaw instantly or climb without limit. When it lifts the aircraft, the altitude hold follows, so the hold does not pull the aircraft back down after the hand-back.
- **Hug**: the full terrain hug, as before (an option for staff or a first-timer setting).
- **Off**: no height assist. Ground contacts still bounce, never teleport.
- **Auto** resolves per aircraft (`FGTAssistProfile::DefaultMode`): **PETREL Guard; LANTERN and HALCYON stay on Hug.** Why: their missions have not been re-routed for the valley run. LANTERN's Zion slot drops about 80 m along the run, so a hands-off hex on the guard would hold its altitude while the floor falls away and climb out of cover. HALCYON's retune tests assume the hug and it is not offered. Both can be put on the guard by setting; LANTERN on the guard catches a full descent at 2.8 m against its 3 m minimum (test).
- Setting `gt.Flight.Assist` = Auto (default) | Guard | Hug | Off, or the launch flag `-GTAssist=<mode>`; read when a run starts. `gt.Greybox.Assist 0` still forces Off. Kiosk: no separate default, so Auto applies (PETREL Guard).
- The corridor wall bounce (restitution 0.3, 15 % speed loss, push-out of the penetration plus 0.25 m) and the soft lane-keeping wall assist are unchanged.

### PETREL cruise 28 m/s (data only, `GTAircraft.cpp`)
Cruise went from 25 to 28 m/s; nothing else changed (bank limit 0.85 rad = 48.7 deg, command rate 30 deg/s, climb limit 6 m/s, 17 to 38 m/s). Measured by the tests:
- Full stick at cruise: 22.8 deg/s, radius 70.5 m, 1.51 G at 48.6 deg bank, speed held (28.03 to 28.02 m/s). Level cruise holds 27.99 to 28.03 m/s.
- The tightest-turn arithmetic: a 74 m bend needs 47.2 deg of bank and an 80 m bend 45.0 deg at 28 m/s, under the 48.7 deg limit. At 30 m/s the 74 m bend would need more than the limit. The structural limits are unchanged: at the bank limit the load factor is still 1.51 G (1/cos 48.7 deg; the test prints 1.52 from the rounded value).
- Updated tests that assumed 25 m/s: the spec constants and turn radius (70 m, was 56), level cruise (27 to 29 m/s), and the pace test, which now flies the 1.5 km synthetic valley at cruise (51.8 s, par 53; was 47 s at 1.28 times the old cruise). The Snake "flying high gets locked" case moved from 30 m to 35 m. At 28 m/s and with the pilot flying the height, 30 m is seen for about 50 m, under 2 s against the 4 s lock; 35 m is seen for about 170 m (`RADAR_FLOOR.md` 17.2).
- Speed cue: the chase camera already widens the field of view with speed (PETREL 78 deg plus up to 14 deg at 34 m/s; about 90 deg at cruise). Nothing new was added.

### Gates (`Scoring/GTGates.h`, loader `GTLoadGates` in `Greybox/GTGreyboxMission.h`, rings `Greybox/GTGateRingsActor.*`)
- Data: `groundtruth.gates/1` (RADAR_FLOOR.md 18). The fields are id, s_m, offset_m, height_agl_m, radius_m (default 18) and position_enu_m [e, n, u] in the mesh frame, plus forward_unit (default: along the nearest route segment). The loader takes the first source it finds: an inline mission `"gates"` block, then `floor.gates_file`, then the sidecar `<floor.dir>/<mission_id>_gates.json`. Gate e and n come from position_enu_m. The gate's core height is our ground raster plus height_agl_m, because position_enu_m's u is relative to the mesh origin and includes curvature. On gt-radar2's fixture this differs from the file's own `height_abs_m` by 0.12 m at most. Missing gates are not an error. An invalid block or file is logged (`GatesError`), and the mission flies without gates. `Scripts/world_gen_missions.py` writes `floor.gates_file` when a floor header lists `files.gates` (none does yet), and `world_missions_schema.py` accepts that field. `Config/missions.json` is unchanged (`--check` passes).
- Pass test: a tick's path segment passes a gate when its closest approach to the centre is within the radius (the old `SegmentPassesGate`, ported, 3-D). A fast segment cannot tunnel through. The pass is scored at the closest approach over the whole pass, not at the rim on entry.
- Rules: gates are optional and never change the flight; the same stick with and without gates gives a bit-identical flight. Each gate counts once. Passing gate k closes earlier open gates as missed. Crossing a gate's plane outside its radius but within 3 radii also counts as a miss. Points per pass: 500, plus up to 250 for precision (full within a quarter of the radius, zero at the rim), times the streak multiplier, 1 + 0.5 per gate already in the streak, at most 3. A miss or any tick seen by the radar resets the streak.
- The run core (`FGTFlightRun`) carries the gates in `FGTMissionSpec::Gates` and runs an `FGTGateTracker`. The summary records total, passed, missed, best streak, bullseyes, line points and mean precision. The track format went to version 2, which writes these fields; version 1 tracks still load.
- Rings: one ring of 20 basic-shape cubes per gate, at the gate radius, upright across its forward direction, with no collision and no shadow. The next open gate is bright amber, later open gates dim amber, passed gates cyan, and missed gates are hidden. They are lit by the scene, not emissive. Toggles: `gt.Flight.Gates 0` / `-GTNoGates` (no gates at all), `gt.Flight.GateRings 0` / `-GTNoGateRings` (gates score, no rings).
- The scripted route pilot (`GTRoutePilot`) can fly the gates (`bFlyGates`) and keep under the ceiling it reads from the floor (`Ceiling`, 6 m margin, 5 s look-ahead). With the ground guard or no assist it flies its height with the climb stick. The flow autopilot uses both.

### Arcade power-ups

Fly the aircraft centre through the coloured 9 m sphere. The flight run tests the full 3D segment each physics step against the same sphere the game draws, so a fast crossing counts but a pass above or below it does not.

Placement clears the whole sphere over the mission's baked ground surface, including OSM rooftop heights in Glass Canyon. A pickup can move up by at most 25 m, then tries the gate-gap midpoint if its off-route spot does not fit. It is omitted if neither spot has clearance or the required surface data is missing. The synthetic radar floor is not geometry. Missions omit pickups with Google photogrammetry or unbaked OSM buildings because the bake cannot certify those surfaces. Google tiles remain picture-only. Free Fly has no power-ups.

### Score lines (`Scoring/GTScoring.*`, `Scoring/GTCloseHidden.h`)
`GTScoreRun` now pays, in debrief order:
1. **Completion** 10000.
2. **Line**: the gate points recorded in flight (they depend on order, so they are recorded, not recomputed).
3. **Close and hidden**, every mission (`FGTCloseHiddenTracker`): seconds within 1.6 s of travel of a blocking corridor wall, where there is corridor data, or under the ceiling by at most 1.6 s of full climb (PETREL 9.6 m), while hidden. It pays 100 per second times the streak multiplier, up to 3, capped at 3000 (the corridor term's constants). The streak resets on any lock build-up or contact.
4. **Time against par**: as before, 5000 at par, doubling at 0.7 times par.
5. **Hidden bonus** and the **exposure penalty** (1000 per second seen).

The HUD and results share the same in-flight scoring: gate points plus close-and-hidden points minus exposure. With radar off, only gate points count in flight. An unfinished run keeps that subtotal (floored at zero) but earns no relay, acquisition, time or hidden bonus and no grade. A completed run adds its bonuses before applying the zero floor.

`MaxPoints` is the most a mission can pay: completion, twice the par bonus, the hidden bonus, every gate a bullseye in one streak, and the close cap. The grade is points over `MaxPoints`, with thresholds in data (`GTScoringConstants::GradeFractions` 0.80 / 0.65 / 0.50 / 0.35 for S / A / B / C). **The rank changed:** completed first, then more points, then less exposure, then less time (was completed, exposure, time). All deterministic: two runs of the same inputs give identical summaries and points (test).

### The imperfect pilot (`Test_Skill.cpp`)
A deliberately imperfect pilot model sits next to the perfect autopilot, on a 1.5 km synthetic valley: a 40 m ceiling, a short low-ceiling window, and 6 gates at the ceiling minus 6 m. The model wraps a route pilot and:
- sees the world 0.45 s late, moves the stick through a 0.3 s lag, and adds smooth seeded noise to the turn (0.45) and climb (0.5) stick;
- misjudges the ceiling by 3 m;
- aims at each gate up to 12 m off its centre;
- reads the ceiling only 1 s ahead (the HUD margin) instead of 5 s.

Results (printed by the test, 4 seeds):

| Pilot | Points of 37750 | Grade | Gates | Precision | Seen | Close and hidden |
|---|---|---|---|---|---|---|
| Perfect autopilot | 33252 | S | 6 of 6, streak 6 | 0.97 | 0.00 s | 44.5 s (cap 3000) |
| Imperfect, seeds 3 / 11 / 29 / 47 | 27680 / 26750 / 25885 / 25366 | A | 6 of 6, best streak 3 | 0.81 to 0.94 | 0.72 to 1.50 s | 43 to 47 s (cap 3000) |
| Milder (half the faults) | 33064 on average | | | | | |

The imperfect pilot loses on average 3106 line points (a lower precision, and streaks broken by being seen) and about 1.2 s of exposure per run (a smaller hidden bonus plus the penalty). **It loses nothing on close and hidden in this scene:** both pilots reach the 3000 cap in about 13 s of a 51 s run. The cap and rate are the corridor term's draft constants; if close-and-hidden should separate pilots on a long hidden valley run, raise the cap or lower the rate (one constant each). The test checks the mechanics only: the perfect pilot gets an S, every imperfect seed scores lower and ranks lower, and the milder pilot sits between them.

### Tests
Main suite **121 of 121** (`run_tests.sh`; was 108). New: `Test_Gates.cpp` (3) and `Test_Skill.cpp` (8). The ranking, track, PETREL, valley and Snake tests were updated, and two Snake gate tests were added to `Test_RealMissions.cpp`. The Snake test loads gt-radar2's fixture: 6 gates, all hidden by 4 m or more. The autopilot with the guard, the gates and the ceiling flies the Snake at 1.0 and 1.5 times cruise: COMPLETE, 0.00 s seen, 6 of 6 gates, no contacts. UI suite **35 of 35** (`run_ui_tests.sh`; was 33).

### In-game runs (after the disk hold was lifted)
The editor target built with UBT (`Result: Succeeded`, no warnings in our files). Every run used `-FOBDisableRequestCache`. After each run there was 28 to 31 GiB free and the cache WAL was 0 bytes. `Scripts/play_petrel.sh` refuses to launch under 22 GiB free or with a WAL over 2 GB.

| Run (`PLAY_AUTO=1`, autopilot 22 m, 1.0x) | Pictures (`Unreal/GroundTruth/Saved/GroundTruth/FlowShots/`) | What I saw |
|---|---|---|
| Snake, Guard | `20261109-223945` | Completed in 0:43, 0.0 s seen, 6 of 6 gates, 32,731 S. The amber rings read clearly over the river and the walls. The gate panel showed 0/6, then 3/6 with STREAK X3. The Debrief score cells fit above the initials. No yellow VSM text. |
| Snake, Hug | `20261109-224257` | Log: height assist Hug. 1.0 s seen (two short red stretches on the track), 27,390 A: the modes behave differently. |
| Snake, Off | `20261109-224804` | Log: height assist Off. The third pill reads CLIMB AND DESCEND (fixed after the Guard run, which still showed HUG TERRAIN). |
| **Na Pali** (`vr_petrel_napali`, map `GT_Petrel_NaPali`), Guard | `20261109-225335` | Completed in 0:52 (par 0:53), 0.0 s seen, 6 of 6 gates, 29,339 A. The Brief title is "NA PALI COAST, KAUAI". The rings read against the green slopes; later gates are dim amber and small at a distance. **Close and hidden 0.0 s:** the margin stayed at +45 to +54 m, so the masking asks for no height decision (gt-radar2's bake notes 12 % exposure and a fragile radar). The sea showed only as haze on the horizon; the route never flies low over water. |

### Not verified
No person has flown the guard, the gates or 28 m/s. Whether the rings read against the terrain at dusk has not been checked. The fixture gates sit on the old Snake reach, not a valley run. The cap of the close term is still a draft. LANTERN and HALCYON have no gates. Windows is unchecked.

## 2026-11-10: gamepad playtest fixes (gt-input): control scheme, speed range, camera

Jake flew the Waimea PETREL mission with an Xbox pad (`Scripts/play_petrel.sh`) and said it is not yet playable: (A) any thumbstick touch advanced the screens, (B) he could turn but not climb or descend, (C) the triggers gave no sense of boost or slowing, (F) the camera should be closer. Everything here is fictional and illustrative. The tests prove mechanics; whether it feels right is for Jake at the pad.

### What was wrong
- **(A)** The booth loop woke the Wall and left the Recap on "any input", and a left-stick edge counted as input. The screens show only A (Enter or Space on a keyboard), so a stick touch looked like a confirm.
- **(B)** The mapping was sound: left stick Y does reach the climb command through the same path as steering. But a climb did not read on screen:
  - The wing's altitude hold ramped its target, so 3 s of full stick gave only about 12 m (4 m/s average against the 6 m/s limit).
  - The chase camera rose rigidly with the aircraft, so a climb in a 600 m deep canyon looked like nothing.
  - On the HUD, LS appeared twice (Steer and Climb), which reads as a mapping conflict. Its keyboard words were also stale ("W S" for height, while W was faster).
  - Not proven: what the Mac reports for a real Xbox pad's left stick Y. A once-a-second `GTINPUT pad ...` log line now records it (see "Not verified").
- **(C)** The triggers nudged a speed setpoint that stayed where it was left, with no visible cue except a field-of-view change of about 5 degrees between 21 and 35 m/s.

### Control scheme (`Flow/GTInputLayer.h`, `FGTFlightInputMapper`; the pills in `UI/GTUILogic.cpp` `FlyPrompts`)
| | Gamepad | Keyboard |
|---|---|---|
| Fixed wing (PETREL, HALCYON): steer (bank to turn) | left stick left and right | A D or Left Right |
| climb and descend | left stick up and down (up climbs) | W S or Up Down |
| faster (held) | RT | Shift or E |
| slower (held) | LT | Ctrl or Q |
| right stick | unused (no instant yaw) | |
| Multirotor: move and strafe | left stick | WASD or arrows |
| turn | right stick X | Q E |
| up and down | RT up, LT down | Space or Shift up, Ctrl down |
| boost (LANTERN and WREN) | hold X while moving | hold X while moving |
| Screens: confirm | A | Enter or Space (or a click) |

On the Arcade cabinet, hold **C** while moving to boost; **A/B** still climb and descend. LANTERN targets **22 m/s** normally and **32 m/s** on boost; WREN targets **24/35 m/s**. The shared HUD meter gives four seconds of full boost and, if emptied, locks until it refills (5.5 seconds after a half-second delay, faster while skimming). Boost increases horizontal acceleration and tilt, not the climb command, and spends no energy at neutral movement input. Use it on straights and let off before tight gates. Manhattan and Zion keep their existing pars and clocks, so boost isn't required.

- Sticks: dead zone 0.15 per axis, then rescaled to the full range, then a mild expo (half stick gives about 0.33). Triggers: dead zone 0.06. A stick resting at up to 0.14 and triggers at 0.05 change nothing (test).
- **Screens**: only the confirm button a screen shows moves it on. Wall and Recap: A, Enter, Space or a click. Brief: the same, or its timer. The left stick only steps the Choose highlight and the Debrief initials, where the prompts show the stick. It steps at 0.6 and re-arms under 0.35, so a stick resting near the threshold does not chatter. Mouse movement only highlights.
- **Climb**: while the stick or key is held the wing flies a climb RATE (stick x the 6 m/s limit, smoothed over 0.45 s so a snapped stick does not slip the aircraft). On release the altitude hold keeps the height where it settles. The ground guard still lifts it under 20 m above ground and still overrides a push down there. Nothing exceeds the climb limit.

### Speed range (`FGTAircraftSpec::SlowSpeedMps`, `BoostSpeedMps`, `ThrottleTargetSpeedMps`, `SpeedFraction`)
- The player's triggers are now an absolute throttle (`FGTPilotInput::bAbsoluteThrottle`, set only by the input mapper). Released means cruise; RT held fully means boost; LT held fully means slow. The setpoint slews at the old nudge rate, and the scripted pilots and older tests keep the old nudge semantics.
- PETREL: cruise 28, boost 35 (1.25 x), slow 21 (0.75 x) m/s. The slow end is 4 m/s over the 17 m/s minimum and far over the model's level stall (about 12 m/s), so a held LT never stalls or hovers. HALCYON: 160, 200, 120 m/s (minimum 90).
- Measured (Waimea, guard, through the pad path): RT reaches 30.5 m/s after 1 s and 35.0 after 6 s. Released, it is back to 28.1 after 6 s. LT gives 26.5 after 1 s and 21.0 after 8 s. The lowest speed seen was 21.0 and the highest 35.0.
- Hook points for sound: `FGTFlightRun::GetSpeedFraction()` (0..1 across slow to boost, cruise about 0.5) and `GetThrustFraction()` (0..1 of peak thrust). `AGTGreyboxPawn::GetSpeedFraction()`, `GetThrottleInput()` (-1..1) and `GetThrustFraction()` expose them, and `FGTLiveFlight::SpeedFraction` puts the fraction in the snapshot for a HUD readout.

### Camera (`Cameras/GTChaseCamera.h`)
- Closer: PETREL from 12 m behind and 3.2 m above to 5.5 m and 1.4 m. The authored model (gt-assets) spans 2.39 m, smaller than the 3 m stand-in, so a first try at 7 m still read small in the pictures. HALCYON 34 to 24 m, LANTERN 7 to 4 m (1.4 m model), MOTH 6 to 4.5 m. The aircraft stays at the centre of the view, clear of the HUD panels, as before.
- Speed response over the trigger range: the field of view goes from 76 deg slow to 84 cruise to 92 boost. The camera drops back to 6.7 m at boost and comes in to 4.3 m slow (smoothed over 0.4 s).
- Climbs read: the camera's height follows the aircraft with a 0.4 s lag (never more than 3.5 m). A 6 m/s climb tilts the view about 22 deg up while the aircraft stays centred.

### Scripted gamepad pilot (`Flow/GTInputScript.h`, `-GTInputScript=<file>`)
- A text file of timed pad buttons, keys and axis values, laid over the raw device state in `GTFillRawInput`. It therefore drives the visitor's own path, unlike the autopilot, which replaces the input layer. Lines are `<state> <seconds> <control|axis|shot|quit> [value] [hold]`, and every script must quit.
- Run it with `PLAY_INPUT_SCRIPT=Scripts/input_gamepad_check.txt Scripts/play_petrel.sh`. Pictures go to `Saved/GroundTruth/FlowShots/<stamp>/`, and a `GTINPUT shot` log line records altitude, speed, inputs and FOV at each picture.

### Tests (`Source/GroundTruthTests/Test_GamepadFlight.cpp`, plus updates in `Test_InputLayer.cpp`, `Test_Greybox.cpp`, the UI suite)
- `input_sticks_and_triggers_never_confirm_skip_or_wake_any_screen`: two booth loops in lockstep, one with full stick and trigger sweeps on every frame for 140 s. They stay in identical states, with 0 confirms and 0 wakes.
- `input_only_the_shown_button_advances_a_screen`: every control on the Wall and the Recap; only A, Enter and Space move them on. Stick hysteresis is checked too.
- `gamepad_left_stick_y_climbs_and_descends_on_the_waimea_mission`: 3 s of stick gives +14.6 m up, -14.7 m down and 0.0 m centred. Peak vertical is 6.0 m/s against the 6 m/s limit. Half stick gives +4.6 m. Resting noise changes nothing.
- `keyboard_w_s_and_up_down_climb_and_descend_the_wing_and_the_stick_x_steers`: W, Up, S and Down; the left stick X turns about 20 deg in 1.5 s; the right stick does nothing on a wing.
- `triggers_boost_and_slow_the_wing_inside_its_envelope_and_release_returns_to_cruise`, `chase_camera_is_closer_tilts_with_climbs_and_responds_to_speed`, `input_script_parses_and_drives_the_same_mapper_as_a_pad`.
- Climb change in the core: the existing PETREL and HALCYON envelope tests (random stick: sideslip, speed floor, climb limit) still pass.

### In-game runs (2026-11-10, Waimea, PETREL, guard; pictures read by gt-input)
- **Scripted pad, run 1** (`FlowShots/20261110-003904`):
  - Full stick sweeps on the Wall and a stick push on the Brief changed nothing; the Wall moved on with A.
  - Left stick up for 4 s: altitude 650.2 to 666.5 to 678.0 m. The view tilts up and the radar margin goes from +26 to -6 m (seen). The aircraft was then locked during the descent, so this script flew no speed segment.
  - A second session followed, flown by hand on a real pad: varied stick values in the `GTINPUT pad` log, LY reaching +1.00 and -1.00 and climb input following. Who flew it is not known.
- **Scripted pad, runs 2 and 3** (`FlowShots/20261110-004628`, `20261110-005512`):
  - RT for 4.5 s: 34.7 m/s (fraction 0.98), FOV 91.4.
  - LT for 4.5 s: 21.2 m/s (fraction 0.01), FOV 76.4. The authored PETREL fills about 35 percent of the frame width at the slow distance.
  - Flying the start heading with no steering, the aircraft is seen after about 4 s (the canyon turns) and locked about 10 s in. The scripts therefore prove one speed change per run.
- **Autopilot** (`PLAY_AUTO=1`, `FlowShots/20261110-005304`): COMPLETE, 4 of 7 gates at mid run. The authored model (gt-assets, `SM_Drone_FlightWing`, hooked into the pawn as `AircraftVisual`) sits at the centre of the view, clear of the panels, with the canyon walls readable.
- A crash in the first scripted run was the screenshot writer: two requests one frame apart crashed the Metal readback. `FGTFlowShots` now waits 0.5 s between requests.
- `world_run_flow.sh`'s binary-freshness check died on a SIGPIPE (`xargs ls -t | head -1` under `pipefail`). The runs used `GT_FLOW_SKIP_BUILD_CHECK=1` after a fresh build. Not fixed (not gt-input's script).

### Not verified
- **A real Xbox pad, flown by Jake.** The log has one hand-flown session on this Mac whose LY reached ±1.0, but the climb feel and the trigger feel at the pad are his call.
- **What can still differ on a real Xbox pad on Mac:**
  - The raw HID or GameController mapping: the LY sign (up should read positive; if a pad reads inverted, the `GTINPUT pad` log line shows it) and whether the triggers report 0..1.
  - Resting stick values above the 0.15 dead zone on a worn pad.
  - Trigger dead travel.
  - Bluetooth against USB.
- No invert-climb option exists yet; stick up climbs.
- Speed streaks and wind lines are not built; the speed cue is the FOV and the camera distance only. `FGTLiveFlight::SpeedFraction` is ready for a HUD readout (gt-hud) and the pawn's `GetSpeedFraction`, `GetThrottleInput` and `GetThrustFraction` for the engine sound.

## 2026-11-10: altitude hold, slalom gates, banking, speed feel, crashes (gt-flight3; Jake's Waimea playtest)

### 1. Altitude hold: the cause was the ground guard, not the wing
- **Measured first, on the flight model (Waimea, no assist):** boost, slow, climb or descend for 3 s, then hands off, drifts the height by 0.0 to 0.6 m over the next 10 s (`neutral_input_holds_altitude_after_a_boost_or_slow_release_on_waimea`). There is no pitch bias and no speed-to-lift coupling in the wing model or the pilot's hold: a released trigger or stick holds the altitude and the attitude.
- **The cause of "it just goes up, I'm constantly fighting to push it down":** the GROUND GUARD (`gt.Flight.Assist Guard`, the PETREL default until now). Its hard target is the highest ground in the three probes (track and 25 m each side) over the look-ahead plus the 20 m minimum, so in the canyon it is 22 to 36 m above ground, which is exactly the hidden band (22 to 32 m). A pilot who descends toward the band is lifted again and again and the hold follows the guard up (24 lifts in 25 s of descending, `the_ground_guard_was_the_hidden_save_that_lifted_the_aircraft_in_the_hidden_band`). The log of his flight shows LY pushed to -1.0 over and over.
- **Fix:** PETREL's default assist is now **Off** (the booth and development; `FGTAssistProfile::DefaultMode`). Guard and Hug stay as options (`gt.Flight.Assist`, `Scripts/play_petrel.sh <mission> Guard`). `OpenAirMission` in the tests asks for Guard explicitly where a test is about the guard.

### 2. Slalom gates and more visible bank
- **Gates** (`Tools/radar_floor/make_gates.py --slalom 0.5 --min-offset 15 --max-bank 42 --patch-header --update-config <config>`; `rfloor/gates.py` `slalom=` and `corridor_half_fn`): the gates alternate left and right of the centreline; each offset is at most 0.5 of the half corridor width on its side at the gate's height, the best line through them stays under 42 deg of bank (41.2; the aircraft's limit is 48.7), every gate is hidden by at least 4 m, the 8 m ground clearance and the reachability line are re-checked. Only the Waimea sidecar `vr_petrel_kauai_waimea_gates.json`, the header's gates block (`files_sha256.gates` and `content_hash` follow) and the config's `gates` list changed; a rebuild from the config reproduces both files byte for byte and every other baked file is byte-identical. Stations were redesigned too (the old ones allowed only 10 to 20 m offsets inside the hidden margin): 6 gates (was 7) at s 120, 320, 560, 820, 1100, 1350 m with offsets -20, +15, -30, +35, -40, +35 m (was -10, -20, +10, +30, -20, +10, +30; mean 29 m against 18). 0.6 of the half width was feasible only at 42 deg and flew at 49.8 deg with the autopilot, so 0.5 was kept.
- **Flown bank, Waimea, the route autopilot with gates and the scripted imperfect pilot (seeded wander 8 m, gate aim error 4 m):** before (old gates) autopilot max 35.5 deg, mean |bank| 9.5 deg, 7 of 7 gates; scripted 31.2 deg, 9.9 deg, 7 of 7. After (slalom): autopilot max 47.3 deg, mean 15.1 deg, 5 of 6 gates; scripted max 47.4 deg, mean 15.6 deg, 5 of 6. Both still complete in about 53 s.
- **Drawn bank** (`FGTChaseCameraSettings::VisualRollScale`, `RollFollow`, `GTVisualAttitude`, used by `AGTGreyboxPawn::UpdateVisuals`): PETREL's model and the chase camera roll 1.6 times the flown bank (a 30 deg bank draws as 48, capped at 70) and the camera's up vector follows 0.6 of that (was 0.25), so the horizon tips with the turn; HALCYON 1.3 and 0.5. Presentation only: the flight model, the track and the scoring are untouched; the HUD is on the screen and never rolls; the camera keeps the aircraft at the centre of the view.
- If this is still too straight, say so: the next step would be a re-bake of the route (not done).

### 3. Speed feedback
- PETREL camera FOV 72 slow, 86 cruise, 100 boost (was 76, 84, 92) and the camera pushes in or pulls back 2.4 m (was 1.2).
- Speed streaks (`UI/GTUIFlightFx.cpp`, screen space, 34 lines from 40 percent of the way out, scaled by the speed fraction: nearly off at cruise, full at boost, none below 0.45) and a small speed readout (`28 M/S`) under the height panel.

### 4. Crashes (this OVERRIDES the 2026-11-09 "wall bounce stays, no teleport" rule)
- **Rules** (`FGTMissionSpec::bCrashOnImpact`, the game sets it from `gt.Flight.Crash`, default 1, `-GTNoCrash`): the aircraft's HULL, a sphere of `FGTAircraftSpec::HullRadiusM` (PETREL 1.2 m data; the model is about 2.4 m), hitting the ground raster (centre and four side probes at 0.7 of the radius, so a ridge beside the track counts) or a corridor wall (`GTDetectWallContact` with the hull radius) ends the run: `EGTRunOutcome::Crashed`. A multirotor that touches down under `CrashMinSpeedMps` (LANTERN 5, MOTH 4 m/s) still settles. A fixed wing never hovers: any impact is a crash. Without the flag (older tests, tools, the ghost generator) the old bounce stays, never a teleport.
- **Warning first** (`FGTFlightRun::GetImpactWarning`, 20 Hz): the velocity vector is marched 0.1 s at a time for up to 3 s; when it meets the terrain or a wall inside `ImpactWarnSeconds` (1.5 s) the HUD shows `TERRAIN 1.2 S  CLIMB` (or `WALL ... TURN`) under the clock and a red pulse in the screen margins that grows toward the impact (`FGTLiveFlight::bImpactWarning`, `ImpactSeconds`, `ImpactIntensity`, `bImpactWall`). In a dive test the warning came 1.4 s before the impact. Neutral flight down the whole Waimea route: no crash, no warning (0.0 s).
- **Optional light pull-up** (`gt.Flight.PullUp 1`, `-GTPullUp`, off by default): in the last 0.7 s of the warning of a TERRAIN impact it asks for 0.7 of the climb limit through the guard's path (never for a wall). In the 45 m dive test it delays the crash only (7.9 to 10.3 s): it is a light nudge, not a save.
- **Run, track, score:** the run ends at the crash; the track's last sample is the point of impact (Contact flag, and the WallContact flag for a wall); the track format is unchanged (the new outcome fits the old byte; old tracks load; a crashed track round-trips). Score (`GTScoreRun`): a PARTIAL result, the gate line points and the close-and-hidden points minus the exposure penalty, no relay, no time or hidden bonus, no grade; a finished run always outranks it.
- **Flow:** a crash stays in the Fly view for 1.8 s (`CrashBeatSeconds`: the impact flash and debris from `AGTImpactFxActor`, `CRASHED` across the view, the aircraft hidden), then the Debrief shows CRASHED (red), the track, a cross at the impact, the gates passed and the partial score. **Fly again:** in the Debrief after a crash the confirm button (A) is "Fly again" and goes straight to the Brief of the same aircraft and mission (no Wall, no Choose, no Drop; `FGTFlowEvents::bFlyAgain`, the pawn's `ResetRun`); left alone it times out to the Recap and the Wall as before. The unattended flow autopilot never confirms it (no loop in a soak run).
- **Scripted crash run:** `PLAY_INPUT_SCRIPT=Scripts/input_crash_check.txt Scripts/play_petrel.sh` (a banked turn, then full stick down).

### Tests
Main suite 155 (was 141): `Test_CrashFlight.cpp` is new (altitude hold, the guard measurement, crash on terrain and on a canal wall, no crash when clear, hull forgiveness, multirotor settle, the light pull-up, ghost, flow beat and fly again, drawn bank and camera roll, flown bank on the slalom, the crash script parses). UI suite 40 (was 39). Radar-floor suite 222 (was 220; two slalom tests in `tests/test_gates.py`).

### In-game run (`PLAY_INPUT_SCRIPT=Scripts/input_crash_check.txt Scripts/play_petrel.sh`, Waimea, assist Off, crashes on, editor build `Result: Succeeded`)
Banked turns, then full stick down: `GTCRASH terrain at 10.2 s ... 1.4 m above ground, 28.0 m/s`, the Fly view held, the Debrief read CRASHED (picture read: red head, the track, the cross and IMPACT, partial score 311 from the close line, 0 of 6 gates, no grade, A = "Fly again"), A went Debrief -> Brief with `fly again after a crash: run reset` (no Wall, no Choose, no Drop), and the second flight flew on to the Scan and the Debrief as usual. A banked frame (read): the model and the horizon tilt about 50 deg, the HUD stays level, the aircraft stays clear of every panel. Mission config: `Config/missions.json` needed only the Waimea floor `content_hash` and the gate count in its note (the header's hash follows the gates block).

### Not verified
- The impact flash and the debris as a picture (the crash-beat frame was taken but not read), the proximity warning as a picture, the speed streaks as a picture, the speed readout after its move into a glass box.
- Jake flying it with the pad: whether the warning is early enough, whether 1.2 m is forgiving enough, whether the slalom turns and the drawn bank are "enough turning".
- The impact flash and debris as a picture at 3 m on the booth wall; the frame cost of 34 streak lines.
- The wall assist (soft lane keeping, a bank blend) still runs where the corridor is narrow: it is a quiet save for walls and was left alone.

## 2026-11-28: HALCYON assist removed, climb stick smoothed (halcyon-flight; Jake's packaged playtest)
Jake: "flight physics is very rough", "seems to cap altitude", "seems to enforce minimum height". Answer to the altitude question: "we stopped the whole terrain masking mechanic for now. remove any assists".

### Measured before (headless, `real_halcyon_wadirum`, 120 Hz; scratch tools, not tests)
- Hug, the default then: the cap and the floor were the Hug band (MinAgl 60, MaxAgl 500; full stick topped out at 505 m AGL, full down held about 340 m for 5 s). Hands-off it porpoised over the 8 s lookahead: vertical accel rms 2.7 m/s², 6 sign flips/min, AGL 70 to 139 m.
- Off, old stick: snapping the stick pulled the full 6 G (80 m/s demanded in 0.45 s, capped only by MaxLoadFactor). Release pushed −5.5 G and the hold overshot about 65 m, then sank back. Autopilot at hug 20 m: accel rms 17.7, max 67 m/s², pitch rate max 97 °/s.

### Change (`Flight/`)
- `MakeHalcyon`: `Assist.DefaultMode = Off`. `gt.Flight.Assist Guard|Hug` still works.
- New `FGTAircraftSpec::MaxVerticalAccelMps2`. 0 keeps the old response; HALCYON uses 32.
  - `FGTPilot` (unassisted wing): the vertical command changes at most this much per second.
  - While the stick is held, the hold target is the real stopping height: Vz·|Vz|/(2·0.5a) + Vz·0.45 s.
  - Released, the hold demands at most sqrt(2·0.5a·e) of the lag-led error, so it levels off with a gentle push and does not come back.
  - `FGTFlightRun` applies the same limit after the bank/energy scaling, because rolling hard while climbing used to cut the command as fast as the jet rolls.
- PETREL and LANTERN are unchanged (field 0). LANTERN is still Hug.

### Measured after
- Stick step at 400 m:
  - Onset: 4.3 G peak (was 6.0), pitch rate 12 °/s (was 75), full climb in about 2.5 s.
  - Release: −1.7 G (was −5.5), and it holds without coming back (was a 65 m overshoot).
  - Dive release: +1.5 m/s bounce.
- Wadi Rum autopilot, Off, hug 20: accel rms 12.4, max 36 m/s² (was 17.7 / 67), pitch rate max 28 °/s (was 97), COMPLETE.
- Hands-off: accel rms 0.6 m/s².
- Full stick climbs without a cap (1,730 m AGL in 25 s). Full down from 400 m crashes in 7.3 s.
- New test `halcyon_5b_climb_stick_snap_and_release_is_smooth_and_levels_off_without_coming_back`; `assist_modes_parse_and_resolve_per_aircraft` now expects HALCYON Off.

### Not verified
No editor or packaged run yet, so nobody has felt it. The flow autopilot flies hug 20 m with assist Off and completed headless, minimum AGL 19 m.

## 2026-11-28: LANTERN assist removed too (Jake: "Yes, LANTERN too")
- `MakeLantern` now sets `Assist.DefaultMode = Off`, so all three booth aircraft default to Off. Hug and Guard can still be chosen with `gt.Flight.Assist`, `-GTAssist=` or the mission's `AssistMode`. No mission in missions.json overrides it.
- With Off, the climb stick or triggers command a direct climb rate. The only thing left is the multirotor landing flare in `GTPilot.cpp`: a held descent sets the aircraft down instead of hitting the ground.
- Headless check, flat ground, 10 m start, hands off the climb stick for 30 s:
  - Full forward: holds 9.85 m.
  - Full strafe: holds 9.85 m.
  - Full forward plus full yaw: sinks about 0.22 m/s (9.4 m down to 3.9 m), with no contact. This is the feel risk: a long hands-off pedal turn drifts down.
- Tests that cover the hug now set Hug explicitly: `OpenAirMission(Lantern, ..., true)`, `Test_WallAssist`, and `lantern_hug_still_holds_height_when_set` (renamed from `lantern_and_halcyon_keep_their_hug_default`).
- Not verified: nobody has flown it in the editor or the package.

## 2026-11-28: HALCYON dives in a turn (Jake, Lauterbrunnen gate 2 to 3: "dont let me pitch the halycon down enough")
- `bScaleVerticalByBank` (GTFlightRun.cpp) cut the dive command as well as the climb. At 80 deg bank full nose-down gave 14.5 m/s of sink against an 80 m/s limit, so every descending turn floated high.
- The bank scaling now applies to climbs only. New test `halcyon_5c_full_nose_down_in_a_hard_turn_still_dives`: 59 m/s peak sink in 4 s at 80 deg bank. Other HALCYON tests unchanged. The scripted Lauterbrunnen pilots still complete with 0 contacts.
- Not verified: Jake has not flown the rebuilt package yet.

## 2026-11-29: right stick flies, left stick looks; PETREL pitch authority (Jake's Windows playtest)
Jake: "left thumbstick should rotate camera, right thumbstick should be flight controls" and "petrel feels like i cant pitch down enough, need more control of aircraft, less really no limits in how much i can pitch up and down, of course still within realistic flight physics". Written and measured on the Windows build; the feel at a real pad is NOT verified.

### Control scheme (`Flow/GTInputLayer.h` `FGTFlightInputMapper`; `FGTPilotInput::LookX/LookY`; `Cameras/GTChaseCamera.h`; pills in `UI/GTUILogic.cpp` `FlyPrompts`)
- Fixed wing: RIGHT stick X steers, RIGHT stick Y is pitch (up = climb), RT/LT speed; keyboard unchanged (A D / arrows steer, W S / Up Down pitch, Shift E / Ctrl Q speed).
- Multirotor: RIGHT stick moves and strafes, LB RB (Q E) turn, RT/LT (Space, Ctrl) climb and descend.
- LEFT stick (and the keyboard's J L I K) only LOOKS: `LookX/LookY` swing the chase camera round the aircraft (up to 150 deg yaw, 50 deg pitch, 0.12 s lag) and it springs back in 0.35 s. It never banks or pitches the aircraft (tested). Menus are unchanged: the left stick still steps the lists.
- Tests updated: `Test_InputLayer.cpp`, `Test_GamepadFlight.cpp` (renamed `gamepad_right_stick_y_climbs_and_descends_on_the_waimea_mission`), `Test_CrashFlight.cpp`; scripts `Scripts/input_gamepad_check.txt` (RightY) and the new `Scripts/input_petrel_pitch.txt` (pitch and look measurement through `-GTInputScript`).

### PETREL pitch (`Flight/GTAircraft.cpp` `MakePetrel`, `GTFlightRun.cpp`, `GTFlightModel.*`)
- Full stick now asks 32 m/s up or down (`MaxClimbMps`/`MaxClimbRate` 32, was 6/5). `MaxFlightPathRadians` 0.94 (a SINE limit: about 70 deg of path, was 0.35 = 20 deg). `MaxLoadFactor` 5 (the wing lifts about 5.5 g at cruise).
- Realism rules that bound it: (1) the energy rule: `bScaleVerticalByBank` cuts the climb by cos(bank) and fades it to nothing as the speed falls to the 17 m/s minimum (a dive keeps the full stick); (2) `MaxVerticalAccelMps2` 32 with `bLiftLimitedVerticalAccel`: the vertical command may not change faster than the wing's lift allows (pull-up: 0.7 x (speed/stall)^2 - 1/cos(bank) g, never under 3 m/s^2; push-over: gravity plus a little negative lift, never under 12 m/s^2); (3) `MaxPathLeadRadians` 0.2 (new, `FAirframeParams`): the nose may lead the ACTUAL flight path by only about the angle of attack the wing can use. Without (2) and (3) a dive-to-climb reversal at 20 m/s swung the nose 90 deg in 1.3 s with the path lagging (angle of attack 44 deg, a stall, min speed 10.6 m/s) and a banked pull-up slipped 40 deg sideways.
- The autopilot, the terrain assists and the ceiling-close score term keep the OLD 6 m/s through `FGTAircraftSpec::LegacyClimbMps` / `AssistClimbMps()` (`GTRoutePilot.cpp` saturates its stick at 6/32, `GTTerrainAssist.cpp`, `GTFlightRun.cpp`). PETREL's assist still defaults to Off. Consequence: a guard or light pull-up cannot out-pull a 25 m/s plunge (it plans with 6 m/s); the two tests that dive into them (`ground_guard_catches_a_dive_at_the_minimum_then_hands_back`, `the_light_pull_up_is_off_by_default_and_helps_when_on`) now dive at the old rate (stick -6/32), and `neutral_input_holds_altitude...` uses a partial stick for its two descending cases.
- Measured (unit tests, Waimea start): 3 s of full stick up +48 m, down -36 m (after a 3 s climb), peak vertical 29.8 m/s; 120 s of random stick: min speed 15.8 m/s (stall 12.0, floor 17.0), max sideslip 10.0 deg; level cruise and the full turn unchanged (22.8 deg/s, 70.5 m radius, 1.51 g).
- Changed only for PETREL; HALCYON and LANTERN take the old paths (HALCYON already had `bScaleVerticalByBank` and `MaxVerticalAccelMps2`; the new fields default off).
- Run the plain-C++ tests on Windows with `windows\Run-UnitTests.ps1` (MSVC, outside the repo). 5 of 308 fail and fail the same way with the old PETREL numbers (Test_Flow `real_petrel_milford_*` x3 and `real_petrel_playability_sweep...`, `input_sticks_and_triggers_never_confirm...`): not caused by this change, not investigated (they also load missions whose data changed today).

(Update 2026-11-29 21:25: with the final Waimea data the plain-C++ suite is 305 of 309; the four failures left, Test_Flow `real_petrel_milford_*` x3 and `input_sticks_and_triggers_never_confirm...`, do not load Waimea and fail identically with the old PETREL numbers.)

## 2026-12-02: HALCYON pitch and turn limits removed (Windows; Jake)
See WINDOWS_FIXES.md for cause and measurements. Summary: HALCYON full pitch stick is now a 70 deg flight path at any speed (`StickPathSine` 0.94, model path limit 0.94, vertical response 75 m/s^2, nose lead 0.2 up / 0.6 down by sin^2 bank), and pulling back while banked adds lift (`PullExtraLoadFactor` 6, `PullMaxLoadFactor` 10.5; player path only). The fixed-wing flying stick is mapped circle-to-square (`bSquareFlightStick`) so a pad diagonal gives full bank plus full pull. LANTERN, PETREL, the autopilot (`AssistClimbMps` still 80 for HALCYON) and the scoring are unchanged. Tests: `Test_FlightFreedom.cpp`. Not flown by a person.

## 2026-12-07: HALCYON dives gain speed (Windows; Jake: "i can point the nose down/up further, but the movement/physics of the jet doesnt seem to match")
See WINDOWS_FIXES.md for cause and measurements. Summary: the speed brake no longer holds the commanded speed in a dive. New `FAirframeParams::OverspeedBrakeMps` (0 = the old brake, PETREL and LANTERN unchanged; HALCYON = its 255 m/s top speed): in a dive the speed the brake works against rises by sin(dive angle) x (top speed - commanded speed). Level flight and climbs keep the old hold, so a boost that ends is still pulled back to cruise in seconds (the `boost_whole_run_spam...` guard still passes: HALCYON -8.2 %), and a throttle held below cruise (LT) still brakes a dive. Tests `halcyon_7a` to `7d`. Not flown by a person.
