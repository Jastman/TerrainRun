# Ground Truth: aircraft choice, and the trench-run feel

Added 2026-11-09 by the main session. Input to the orchestrator's next plan revision. Nothing here has been built, launched, copied or committed. `PLAN.md` stays owned by the orchestrator.

## What Jake asked, and what he approved

Jake asked: "does it make sense to allow the user to choose from 1 of the 4 drone aircraft used in the FOB demo? Would be 1 of 4 difficulty levels? Maybe each has its own set of terrain/maps to choose from". After the main session's recommendation he replied "Yes, update both" (the storyboard and the orchestrator). After that he suggested: "maybe do the bigger quadcopter instead of moth, if youre gonna do 3 od the 4". The bigger multirotor in the flight model is LANTERN, so the booth set below uses LANTERN instead of MOTH. Later he added: "this is feelinng like Top Gun Maverick finale trench run, and Star Wars death star trench run, but real and with drones, pretty cool".

Storyboard version 5: https://claude.ai/artifact/67irC3e2Uc5GjDLsauZrvP (offline copy `storyboard/storyboard-v5.html`; it supersedes `storyboard-v4.html`).

## The decision as drawn in the storyboard

- **Not four difficulty levels.** The aircraft differ in kind: control style, speed, turn radius and the terrain they can fly. Ranking them easy to hard invites pilots to pick the hardest and fail, and "easy" invites the opposite. The cards show plain-language bars, a silhouette and the mission length. No labels like easy or hard.
- **One aircraft, one mission.** Choosing the aircraft chooses the mission and the terrain. That is three missions, not twelve aircraft-by-map combinations. Each mission is sized to about 50 seconds.
- **Three aircraft in the booth:** LANTERN, PETREL, HALCYON. LANTERN is the six-rotor, 6 kg survey hex ("Stable camera hex. Heavier, smoother and forgiving around the compound", per its spec text), not a quad. It reads as a survey platform for this audience. MOTH, the handheld quad, is kept as the spare; its authored model (`SM_Drone_FlightQuad`, from `Blender/FOB_Flight_quad.blend`) already exists.
- **Default after 6 seconds: PETREL.** It has the best-tested flight model and is fast enough to feel like a run. LANTERN is the gentler way in. This is a recommendation for Jake to confirm or flip at Gate 1.
- **The screen lists only finished aircraft.** With one finished aircraft the choice screen is skipped. Never show "coming soon".
- **One leaderboard per aircraft**, and the rank on the debrief is per aircraft. The wall shows the best score for each. Search and drop-a-pin stay available to staff, not on the visitor screen.

## The four aircraft, from the existing flight model

Source: `Unreal/DroneProtectFOB/Source/DroneProtectFOB/Apps/FOBApp_DroneFlightModel.h` (`EAirframeId`: HandheldQuad, SurveyHex, SurveyWing, JetUAS) and `FOBApp_DroneFlightModel.cpp` (specs named MOTH, LANTERN, PETREL, HALCYON, about lines 20, 59, 96, 125). The racer variants in the same file use different speeds; the numbers below are the base specs.

| Aircraft | Kind | Speed | Turn rate | Turn radius at cruise (estimate) | Mission length at about 47 s |
|---|---|---|---|---|---|
| MOTH | Multirotor, hovers and strafes | 18 m/s max | 160°/s | About zero | About 0.8 km |
| LANTERN | Multirotor, hovers | 14 m/s max | 80°/s | About zero | About 0.7 km |
| PETREL | Fixed wing | 17 min, 25 cruise, 38 max | 30°/s | About 50 m | About 1.5 km |
| HALCYON | Fixed wing, jet | 90 min, 160 cruise, 215 max | 8°/s | About 1.5 km today (bank-limited); target about 460 m | About 8 km |

Turn radius is the model's own level-turn estimate: the lesser of the commanded turn rate and the bank-limited rate (function near line 286 of the `.cpp`). For HALCYON the bank limit is the binding one, so today's radius is about 1.5 km, not the 1.1 km that cruise speed over the 8°/s command would suggest. Mission length is typical speed times about 47 seconds. Everything is fictional and illustrative; label it that way on screen.

## Terrain pairing, and why each aircraft needs its own

Route length and bend radius differ by about ten times between a quad and the jet, so one terrain cannot serve all.

- **LANTERN, desert canyon:** tight and twisting; a hovering aircraft can pick through it.
- **PETREL, fjord coast:** open bends a few hundred meters wide.
- **HALCYON, alpine valley:** broad, about 8 km long. With the current model the jet cannot follow bends tighter than about 1.5 km; after the retune below (about 460 m) it can follow bends wider than about 500 m.
- The radar floor depends only on the terrain, so the method is shared; the floor, the route, the vector layers and the facilities are authored per mission. The same relay-site scan is reused at the end of each mission, placed at that mission's relay.

## A correction to the earlier storyboard

Storyboard v4 and earlier showed a 6.4 km route flown in about 47 seconds. The mock route is in fact about 8.2 km, measured on the mock world (its smallest bend radius is about 650 m. About 27% of the route bends tighter than the current jet can turn, about 1.5 km at cruise; none of it bends tighter than the retuned jet's target of about 460 m). 8.2 km in 47 s is about 174 m/s, between HALCYON's 160 m/s cruise and 215 m/s maximum. So scenes 3 to 6 are drawn for HALCYON: Brief distance 8.2 km, objective distances 2.7 km and 0.4 km, par 0:50, flight 0:47. A quad would need about six minutes for that route. The glyph in the flight scenes is now a jet.

For MOTH and PETREL the same screens apply over a shorter route; only the distance, par time and map scale change. After the HALCYON retune the mock valley is flyable end to end; real terrain still needs bends wider than about 500 m.

## Build order and cost

- Each aircraft adds flight tuning, prompts and audio, a mission with its own radar floor, vector layers and facilities, a leaderboard, and playtesting. WS3 (flight) is already larger than "reuse" in `PLAN.md`; this makes that more important.
- Decide the hero aircraft at Gate 1 (Wed Nov 11) on feel. PETREL: the wing path is the only one using the tested `FFOBDroneFlight::Advance` model (audit C), and it has the arcade bounce recovery from the earlier batches. LANTERN (or MOTH): the most approachable, but multirotors currently integrate kinematically and the plan already lists a fixed-step rewrite. LANTERN also needs a model pass: its visual is the older prototype mesh `SM_Drone_FriendlyISR` (from `drone_prototypes.json`), not part of the authored flight set (`SM_Drone_FlightQuad`, `FlightWing`, `FlightJet`, with Blender sources). Budget a model and material pass to reach the hero-drone quality bar, or fall back to MOTH if that pass does not fit. Not HALCYON first: it needs the biggest radar floor and gentle bends, and it is the riskiest to tune.
- A second aircraft by Tue Nov 17 if the first is solid. The jet last. It is also the best Cesium stress test, because it streams the world at 160 m/s.
- Keep the mission infrastructure (floor, route, scoring, HUD) parameterized by aircraft from day one, so adding one is data and tuning, not a rewrite.

## Hard constraints that still apply

From the user's standing instructions: never reintroduce fixed-wing hover, strafing, reverse flight, instant yaw or unrestricted vertical climb; keep multirotor hover and strafe; synthetic radar, voxel, detection and aircraft behavior stays labelled illustrative or fictional; Cesium stays central. Any terrain-hugging assist must respect these. Prompts on screen follow the aircraft: LANTERN adds hover and strafe; PETREL and HALCYON bank to turn and never hover.

## Creative north star: the trench run, for real

Jake's framing: it feels like the Top Gun: Maverick finale and the Death Star trench run, but real and with drones. Use it as internal guidance for feel only.

- The valley is the trench. The radar is the threat. Dropping below the ridge to break lock is the pull-up. Seen time is the score.
- Feel checklist: walls close in on both sides; the camera sits low and close behind the aircraft; speed shows in the camera (FOV kick, shake, motion blur where allowed) and in the sound (rotor or turbine pitch, wind, the radar ping rate climbing with exposure) before it shows in a number; a short, tense lock tone; a clean exhale at the relay.
- Speed matters: a quad at 18 m/s creeps; it reads as a run from about 25 m/s up. That is part of why PETREL is the likely hero.
- **Keep it out of anything visitors see.** No film names, no likenesses, no quotes, no music or sound resembling those films. The copy stays about terrain masking and the real capability. Nothing in the booth, the email or the landing page should imply an endorsement or tie-in with either franchise.

## Where Gaussian splats fit (answering Jake's question)

1. **Relay-site scan (core, already specced).** The small recon window in the Brief, the relay scan scene (05C), and the recap card. Same scan at the end of every mission.
2. **A low pass through the site, as the run's payoff (add to 05C).** The aircraft makes one low pass over the captured compound before the camera orbits. Cinematic only: no collision against splats. Collision and picking use the facility proxies. Pre-warm the relay tiles while the aircraft is still about 1 km out (about 6 s at jet cruise) so the detail is ready when it arrives.
3. **Orbit it on the phone (stretch).** The landing page lets the visitor spin the same scan in CesiumJS. This shows one tileset on every screen, with splats. Cesium describes CesiumJS splat support for SPZ-compressed content as experimental, so check before promising it.
4. **A staff capture at the booth (low priority).** Scan something with the Cesium Splat Capture app for the conversation. Processing time is unknown and anyone in frame must consent.
5. **Not for the terrain.** The world stays mesh and imagery. Splats have no collision, are poor at changing light and shadows, and strain streaming at speed. Keep one splat tileset on screen at a time, since splats render through a single Niagara system.

Splat chain, for the build: capture with the Splat Capture app, tile in Cesium ion with hierarchical LOD, load as `ACesium3DTileset`, re-anchor to each mission's relay site, author the facility proxies from the capture's footprint, tune Maximum Screen Space Error between 24 and 64, and turn motion blur, ambient occlusion and depth of field off while it is on screen. See `SHOWCASE_THREAD.md` and `CAPTURE_BRIEF.md`.

## HALCYON retune: fast and agile, F-16 style (Jake, 2026-11-09)

Jake: "halycon jet flight physics needs improvement. it shouldnt have super wide turns. should be a fast moving acrobatic aircraft. not Special 300 level acrobatics, but more than it has now, which feels sluggish and slow. something more akin to an F-16".

Why it feels sluggish: the jet is deliberately heavy ("Fast, heavy, slow to spool; plan turns kilometres ahead", `FOBApp_DroneFlightModel.cpp` about line 125). Five limits stack, and any one of them would hold it back:

| Limit | Today | Effect |
|---|---|---|
| Command turn rate | 8°/s | The command is capped long before the airframe is |
| Bank limit | 60° (`MaxBankRadians` 1.05) | A level turn at 160 m/s then gives only about 6.1°/s at 2 G, a radius of about 1.5 km. This binds even if the command is raised |
| Thrust | Thrust-to-weight 0.6, lag 1.5 s | Slow to build speed and slow to answer the throttle |
| Attitude loop | Stiffness 8, damping 6; `MaxAngularRate` left at the default 1.5 rad/s (about 86°/s) for wings | Roll and pitch are slow to start and capped |
| Climb | `MaxClimbRate` 40 m/s | Pull-ups over ridges feel capped |

Lift is not the problem: with 9 m² of wing and a maximum lift coefficient of 1.2 the model can carry about 6.9 G at 160 m/s. The caps above hold it to 2 G.

Candidate targets, arcade and illustrative. These are worked out from the model's own lift and drag terms, not yet simulated in the engine:

| Parameter | Today | Target | Result at 160 m/s |
|---|---|---|---|
| Bank limit | 60° | 80° (the model's helper clamps at 1.4 rad) | About 5.8 G, 20°/s sustained level turn, radius about 460 m. About 23°/s and 350 m at 140 m/s |
| Command turn rate | 8°/s | About 25°/s | The command stops being the cap |
| Wing area | 9 m² | About 12 m² | Lift coefficient needed in the 80° turn about 0.75, so headroom to 140 m/s and below without stalling |
| Thrust-to-weight | 0.6 | About 1.0 | Drag in the 80° turn is below thrust, so no speed bleed in a sustained turn |
| Thrust lag | 1.5 s | About 0.5 s | Answers the throttle |
| Attitude loop | 8 and 6, rate cap 1.5 rad/s | Stiffer, about 30 and 12; rate cap about 3.5 to 4.4 rad/s | Roll rate about 200 to 250°/s: well past today's, short of the 400°/s class Jake called Special 300 |
| Climb limit | 40 m/s | About 80 m/s, still bounded | Pull-ups read as a jet. Never unrestricted |

For reference, an F-16 sustains roughly 18 to 20°/s in a hard level turn. 20°/s at cruise is about three times today's. Do not tune past that: above about 6 G the lift coefficient limit is reached and the aircraft stalls or bleeds speed, which is the right failure.

Guard rails, from Jake's standing rules: no hover, no strafing, no reverse flight, no instant yaw, no unrestricted vertical climb. It must stay a jet that banks to turn and keeps flying. Label it fictional and illustrative.

Proposed tests for the new fixed-step core (plain C++, no engine):

1. Level turn at cruise: sustained rate between 18 and 26°/s, radius at most 500 m, speed within 10% of cruise after a full 360°.
2. Roll: wings-level to 70° bank in at most 0.5 s, and roll rate under 300°/s.
3. No stall or divergence over a 3 s turn at 6 G at cruise, and recovery from low speed, high bank.
4. Thrust: from minimum speed to cruise in a bounded time, and a throttle step answered within about 0.5 s.
5. Bounded climb: never above the climb limit, no vertical hover.
6. Terrain test: the mock alpine route (smallest bend about 650 m) flown at cruise stays inside the valley without the assist saturating.

Scope: the retune goes into the new `GroundTruth` flight core (WS3), whose pure fixed-step core is already planned. The old `DroneProtectFOB` flight files are in the working tree being edited live by Copilot; nothing there was touched. If Jake also wants the existing FOB demo's HALCYON retuned, that must be agreed with Copilot first.
