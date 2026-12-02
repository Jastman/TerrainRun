# Brief hologram: state and next steps (2026-11-12, Sonnet/medium session)

Not committed. Docs/HANDOFF.md was not touched (it holds other sessions' state); fold this in when rewriting it.

## What exists (built, runs without crashing, PLAY_AUTO full loop exit 0)
- `Source/GroundTruth/Brief/GTBriefHoloActor.{h,cpp}`: second Cesium World Terrain tileset with `M_GT_BriefHoloTerrain`, clipped to a world slab via MPC `MPC_GT_BriefHolo`; dome `M_GT_BriefBackdrop`; skirt, route, gates, markers, coverage, sweep, drone, trail as `UGTCueMeshComponent` meshes. Hides/restores the real world.
- Wiring in `Flow/GTFlowDirector.{h,cpp}` (RebuildBriefHolo/UpdateBriefHolo, Brief camera). Brief card restyle + corner brackets in `UI/GTUIScreens.cpp` `Brief()`.
- `Scripts/brief_make_materials.py` (already run; assets saved under Content/GroundTruth/Materials/).
- Fixes this session: include `Components/SkyAtmosphereComponent.h` (not Engine/SkyAtmosphere.h); self-append `BaseLoop.Add(BaseLoop[0])` crashed in BuildStatic.
- Log (FlowShots/20261112-211156, GTFlow-20261112-211142.log): "built: slab 1795 x 1155 m, route 218 pts / 1527 m, gates 6", "shown (5 actors hidden)", "reveal starts at 0.5 s (terrain load 100%)", "world restored (5)". Fly frame looked normal afterwards (real terrain back).

## shot-reviewer verdict on 03_brief / 04_brief_lens (stills at 1280 px only; animation NOT judged)
Problems to fix, in priority order:
1. Slab runs under the left card; it is also cropped by the right and bottom frame edges. Pull the camera back / shift the look-at further right (GTFlowDirector `ComputeStatePose`, Brief branch: Dist 1.42*Span, look-at shift 0.17*Span).
2. Blue drone and trail NOT seen in either frame (maybe too small, or hidden under the card, or `Tick` loop not drawing). Check `DroneSizeCm`, `BuildDynamic`, cue Boost.
3. Terrain reads as a flat opaque teal fill: no relief or shading. Lower fill opacity, add hill-shade / hypsometric tint in `M_GT_BriefHoloTerrain` (edit `brief_make_materials.py`, re-run).
4. Route ribbon is pale, not orange; gates are small unnumbered white rings; a wide white diagonal streak crosses the slab in 03 (glare or a mesh artefact, find it).
5. The PIP (bottom right) sits on part of the coverage zone.
Not issues: ILLUSTRATIVE footer is the old global footer line (Jake: no such labels; remove only on his word). Brief shows the PETREL/Waimea mission because the autopilot flows that one.

## Process notes
- Build: `Build.sh GroundTruthEditor Mac Development -project=... -waitmutex`; run PIE: `PLAY_AUTO=1 Scripts/play_petrel.sh` (shots in Saved/GroundTruth/FlowShots/<stamp>/, logs in Saved/Logs/GTFlow-*.log). macOS has no `timeout`.
- Next session: Opus/high is justified for look work only if Sonnet fails twice; start with items 1 and 2 (cheap, code-only), view one shrunken frame via shrink_image.sh.

## Update 2026-11-13: fix rounds 1-2 applied, built, materials regenerated, PIE exit 0 (FlowShots/20261113-145344)
Changes: Brief camera Dist 2.55*Span, look-at shift 0.49*Span right / 0.10 down (GTFlowDirector); relay PIP 430x262 (GTUIScreens Brief); drone/route/trail/halo scaled by DroneSizeCm = clamp(Span*0.065, 50..240 m), blue drone; gate min radius 0.55*DroneSizeCm; flatter terrain shading (brief_make_materials.py, re-run OK); orange route + gates.
Reviewer (stills only, animation NOT judged):
- FIXED: slab clear of left card, not cropped (04 right edge ~x1255, tight).
- STILL WRONG: PIP covers slab lower-right (worse in 04); drone only a tiny blue mark at route end in 03, not seen in 04; only ~3-4 of 6 gates readable; terrain reads mostly flat (contours visible, little shading); wide whitish horizontal glare band across slab in 03 (reveal-front/sweep glow, y~290-320).
- Next (code-only, cheap): move PIP off the slab (or hide it in Brief) ; raise DroneSizeCm clamp/factor and gate radius; clamp or fade the reveal-front glow once reveal=1; add gate numbers; more hill-shade weight. Verify the drone loop with 3+ frames at different ShotClock times, not one still.
- Global ILLUSTRATIVE footer / Fly radar panel / Wall line / gallery strings still present (awaiting Jake).

## Update 2026-11-13 (round 3, FlowShots/20261113-153624; I viewed one shrunk 04_brief_lens frame myself)
Changes: drone size Span*0.12 (clamp 90..340 m), drone starts 3 s into its loop so stills show it mid-route with a trail, drone/trail/beacon colours toned (deep blue; bright values bloomed to white), gate min radius 0.8*size, reveal-front glow 3.0->1.5 and sweep band 0.9->0.3, terrain body darker (0.02,0.25,0.34; lit 0.10+1.5*shade), camera look-at down-shift 0.20*Span, relay PIP 360x220 with header "Relay site" + count (no overprint), start marker smaller.
Now: blue drone with trail + beacon readable mid-route, gates large, relay PIP still overlaps the slab's bottom-right corner (front face only), terrain still pale teal (relief mostly via contours), one large white arc left of the slab (not identified; probably start marker or radar ring), ILLUSTRATIVE footer unchanged.
Animation (drone loop motion) still not judged.

## Update 2026-11-13 (rounds 4-5, Top Gun look; built, materials regenerated, PIE exit 0, FlowShots/20261113-215556)
Changes (all uncommitted):
- `brief_make_materials.py`: terrain much darker (body 0.005..0.085 linear, key 0.15 + 1.6*shade^2 + 0.5*rim), contour lines 0.14, sweep band 0.15, dark backdrop. Re-run: RESULT OK.
- `GTBriefHoloActor.cpp/.h`: numbered gates (seven-segment digits, camera-facing, 0.42*DroneSize, gate discs), tapered blue trail, rings clipped to the slab, relay rings now draped on the terrain (a flat ring floated off the slope and showed as the white arc under the slab), relay ring cyan not white, darker skirt.
- `GTFlowDirector.cpp` Brief camera: Dist 2.75*Span, look-at 0.47*Span right / 0.33 down, slow azimuth sway; slab clear of the left card and of the right frame edge in all four frames.
- `GTUIScreens.cpp` Brief: relay window 540x224 at the bottom right, plan area 472x96 (it was 50 px tall, which overprinted the structure labels); it no longer touches the slab.
- New capture option `-GTBriefShotEvery=<s>` (GTFlowShotPlanner.h, GTFlowShots.cpp): extra Brief shots brief_tNNN. Use: `PLAY_AUTO=1 PLAY_EXTRA="-GTBriefShotEvery=2" Scripts/play_petrel.sh`.
Seen in the four Brief stills (03, t002, t004, t006; I viewed a contact sheet myself): dark charcoal slab with readable ridges and bold white contours, blue front skirt, orange route, six numbered orange gates (1 right ... 6 left), red radar coverage, blue drone + beacon + trail moving from gate 1 toward gate 6 between frames (animation judged from stills only; no video).
Still wrong / not verified:
- The drone is a flat blue quad with a beacon line, not a drone silhouette; a faint pale sweep band still crosses the slab left half.
- Gate rings near the slab's front edge show their lower halves below the terrain edge in the first (reveal) frame.
- Terrain top is still lighter than the reference's near-black body in the lens shot; not compared at full size.
- LogCesium "Errors when loading tileset" (8x) appear only after the Brief (Scan->Debrief/Recap, ~83 s+), none during it; cause not investigated, probably the main tilesets restored after the Brief.
- Reference orange is the terrain contour colour; here the route is orange per the legend. Not changed.
- ILLUSTRATIVE footer and the other-session string removals not touched by me.

## Update 2026-11-13 (round 6, closer terrain, valley-sized gates, 3D aircraft; built, PIE exit 0, FlowShots/20261113-235227)
Jake's feedback: gates too big, zoom into the valley, drone should be a 3D holographic aircraft, not a slab floating in black. Changes (uncommitted):
- `GTBriefHoloActor.cpp`: slab crop tighter (`Margin = Max(0.10*Long, 120 m)`); `DroneSizeCm` is now a ~50 m marker unit (`Clamp(Span*0.04, 30..110 m)`); gate radius = `2.2 * real 18 m` (was >=0.8*drone size, ~170 m); gate numbers `0.7*S` tall; new `Aircraft()` helper (translucent fuselage, swept wings, tailplane, fin, glowing edge ribbons, oriented along the 3D flight direction, length `1.15*S`); trail/route/beacon/relay/radar markers rescaled to the smaller unit; coverage fill alpha 0.34/0.20 -> 0.20/0.12; skirt depth 0.10*range+15 m -> 0.05*range+10 m.
- `GTFlowDirector.cpp` Brief camera: `Dist = 2.1*Span` (was 2.75), look-at 0.36*Span right / 0.24 down.
Seen (shrunk frames 05 and 07 and a 3x crop of the aircraft; I viewed them myself): whole slab visible, close-up valley relief with contours, six small orange gates sitting in the valley with readable numbers, translucent blue aircraft with wings/tail/halo and trail moving gate 3 -> gate 5 between frames 05 and 07.
Not verified / still wrong: left ~1/10 of slab (relay end) sits behind the translucent card; right end touches the frame edge in the first frame; aircraft ~30 px, readable only on a crop; cyan skirt band still large; terrain relief is mostly contour-driven; real vertical exaggeration not tried; not viewed on the wall display; LogCesium tileset errors after the Brief (13x, post-Brief) not investigated.

## Update 2026-11-14 (round 7, chase camera, buttons/relay panel/gate numbers removed; built, PIE exit 0, FlowShots/20261114-012025)
- Brief UI: Radar-floor (Y/T) and Lens (X) pills and the bottom-right "Relay site" minimap are removed from `FGTUIScreenKit::Brief()`. LAUNCH stays. `GTFlowController` no longer toggles floor/lens in Brief; `GTFlowAutopilot` no longer presses them; gallery hover target now PromptA. Radar coverage stays drawn (`bRadarFloorVisible` defaults true). T/X mappings in `GTInputLayer`/`GTUIInputAdapter` and `bToggleFloor`/`bCycleLens` still exist, unused in Brief.
- Hologram: gate number glyphs removed (`GateLabelPos` and `DrawStructurePlan` now unused).
- Camera: `AGTBriefHoloActor::GetBriefCamera` gives a focus on the route ahead of the drone and a heading from a long path window; `ComputeStatePose` chases from behind/side (dist 0.46*Span clamped 420-800 m, el 0.52, az offset 0.55 + slow sway), aimed right/down so the drone sits right of the left card. Loop: fly, hold 1.2 s, hidden-drone 3.4 s smoothstep glide back (camera is a pure function of the loop clock).
- Capture: `-GTBriefSeconds=<s>` lengthens the Brief; `PLAY_AUTO=1 PLAY_EXTRA="-GTBriefShotEvery=2 -GTBriefSeconds=24" Scripts/play_petrel.sh`.
- Verified by viewing 1280 px frames (t002, t008, t012-t018): buttons/relay/gate numbers gone, slab fills the view, drone, gates, radar fill readable, follows the route. NOT verified: frame-to-frame smoothness (shots are 2 s apart, no video), the glide-back frame (t014) shows the camera swinging wide past the slab edge while the drone is hidden. Build ran while another session's editor was open (PIE waited for it to exit).

## Update 2026-11-18 (Drop -> Brief glide; built, captured FlowShots/20261118-200440; not committed)
- Brief start is staged: `AGTBriefHoloActor::SetShown(true)` keeps the real world for `kGlideSeconds` (1.8 s; `GTFlowDirector` `BlendLen` uses it) while the camera blends toward the Brief view. The holo tileset stays hidden (it still loads). At glide end `Tick` runs `HideWorld()`, shows the dome and the tileset, then the slab reveal starts when terrain load >= 99% or 3.5 s.
- `SetPrewarm` is a no-op: un-hiding the tileset before reveal drew pale flat quads over the real terrain (run 2 frames 24-25). Gone in run 4.
- Exposure: `SetExposureFast` (AutoExposureSpeedUp/Down 30 on the pawn camera) for 3 s after the Brief ends, so the Launch frame is not white. Run 4: 38_launch luma 117. Fast exposure on entry made bloom/white-wash frames, so it is exit-only.
- Reviewer (stills, 640 px): 24-26 canyon with no slab; then a hard cut (luma ~106 -> 15) and 4 dark frames (dome, faint rings, no terrain) until the hologram appears (~58-75 luma); no full-frame white wash. Motion/flicker NOT judged (stills only).
- Open: soften the cut (fade the world/dome), shorten the dark gap (the holo is only 15-20% loaded at reveal because load is measured over the whole view; add the Brief camera to the preload views), and a small red exposure warning seen at top-left in one run-2 frame (not checked whether dev-only).

## Update 2026-11-19 (dim-swap at the Drop -> Brief cut; built, captured FlowShots/20261119-120203; not committed)
- `AGTBriefHoloActor`: after the 1.8 s glide the camera holds 1.2 s at the Brief pose over the real world (hologram tileset loads unseen); the scene dims to `kFadeDepth` 0.45 over the last `kFadeOutSeconds` 1.0 s (camera fade, UI stays), then `HideWorld()`, dome up, slab already `kRevealStart` 0.7 revealed, fade up over `kFadeInSeconds` 1.0 s. It is a dim-swap, not a blend of two images (a true blend needs a translucent dome material or a frozen frame of the world, i.e. regenerating the materials in the editor). `SetShown(false)` fades the world back in over 1 s; Launch keeps the exit-only fast exposure.
- Stills (`-GTDropShotEvery=0.4 -GTBriefShotEvery=0.25`, ~0.5 s apart, game ~0.8x): luma 95.7, 85.0, 28.5, 64.4, 68, then 67-77; Launch 104 then 95-120. No black frame, no run at luma 15 or below, no white frame, no red text. Log: swap at 3.0 s with hologram terrain 16% loaded.
- shot-reviewer (640 px): reads as a HARD CUT. The 45% dim is not visibly seen before the swap; the swap frame is a near-black dome with the hologram already drawn (not a hybrid); fade-up is smooth; 'Preparing Shaders' label top-left on the swap frame and on the hologram->Launch frame; the hologram->Launch step shows an empty olive card (luma 104, not white) then the real world.
- Spec (no step over about 25) NOT met: -56 then +36 at the swap. Motion/flicker NOT judged.
- Next ideas: check why the camera fade is barely visible in stills, gate the swap on hologram tiles loaded (with a timeout), a brighter dome backdrop, a real blend (translucent dome or frozen world frame), warm shaders earlier, Brief camera as preload view (load-gate-proposal.md item 4).

## Update 2026-11-19 (third attempt: load-gated swap + frozen-frame cross-fade; built, captured FlowShots/20261119-123016; not committed)
- Replaces the camera dim. `GTBriefHoloActor`: after the 1.8 s glide the camera holds at the Brief pose over the real world for `kHoldMinSeconds` 0.4 .. `kHoldMaxSeconds` 4.0 s; the swap fires when the holo tileset `GetLoadProgress()` >= `kSwapProgress` 85, or it stalls (< 0.5% in 1 s after 1.5 s of hold), or the cap. The log line `GTBRIEFHOLO swap at ...` says which (loaded/stalled/cap) and the load %.
- Cross-fade: `BeginFreeze(seconds)` renders the current view (player camera POV, scene only, 1 frame SceneCapture2D FinalColorLDR into a viewport-sized RGBA8 render target), shows it as an `SImage` on the game viewport at Z order 50 (UI is 100), then the world is hidden and the dome shown under it; `TickFreeze` fades its opacity 1 -> 0 (smoothstep) over `kCrossfadeSeconds` 1.4 s. Brief -> Launch freezes the hologram frame and fades it out over the restored world in `kCrossfadeOutSeconds` 1.0 s. The camera fade is gone.
- `FGTFlowDirector::BuildPreloadViews` adds the Brief chase pose (same maths as `ComputeStatePose`, +30 m eye) so both tilesets stream there during the Drop.
- Result (stills ~0.25 s apart): luma 95.3, 94.1, 81.2, 64.5, 59.9, 60.4, 62.0, 64.2, 68.5 (steps -13, -17, -5, then small); no dark run, no white or pale-slab frame; hologram terrain present once the dome is up (shot-reviewer: red radar-floor zones, contours, route, gates). Exit: R-G colour balance moves 30 -> 22 -> 8 -> -13 over 4 stills (a real blend); luma 68.5 -> 102 -> 109 -> 113: +34 at the first Launch still, the same moment the Brief card is removed; capture exposure vs live not isolated.
- Not fixed: real terrain is not loaded at the Brief in this run (haze only from the dive end to Launch; World Terrain 7-17% and holo 6-14% in step, +1% per 5 s on a swap-bound Mac at 11 fps), so the swap fires on 'stalled' at 11%. Real fix is in the load gate (load-gate-proposal.md items 1-3). Hologram colour reads red/orange, not blue (reviewer). Motion and flicker NOT judged.


## Update 2026-11-19 (2D Brief card replaces the hologram dive; built, tests 272/272, stills FlowShots/20261119-140819; not committed)
Jake chose this after three failed hologram transitions. The hologram code is kept, switched off.
- `gt.Flow.BriefHolo` (GTFlowDirector.cpp, default 0): `RebuildBriefHolo` returns early, so `IsBriefHoloBuilt()` is false and every hologram branch (Brief camera, glide blend, freeze, preload view, hidden aircraft) is skipped. `-ini` or console `gt.Flow.BriefHolo=1` re-enables it (needs the materials from `brief_make_materials.py`). No `GTBRIEFHOLO` log lines in the run.
- Brief = `GTShots::BriefShot` pose over the real world + the existing UMG card (`FGTUIScreenKit::Brief`). New: a full-screen Night wash 0.45 alpha, smoothstep in over the first 0.8 s of Brief; `Launch()` fades the same wash out over its first 0.8 s. Mission load gate unchanged, runs behind the card.
- The exit-only fast exposure lives in the holo actor, so it is inactive with the holo off (Launch stills were not white).
- Stills (~0.25 s): Brief luma 94.7, 72.5, 66.5, then flat 67-68 for ~4 s; then 79.8, 113.8, 121.9, 111 (Brief card removed, camera moves to the Launch pre-flight view; +34 step, not a flash). Launch 105.8, Fly 75.6.
- shot-reviewer (640 px): card legible with no clipping (small subtitle/legend text low-contrast, may be hard to read across a booth); world calm and dimmed; no white or black frame; Launch and Fly not blown out. Pale blue-grey haze with no terrain in two Launch pre-flight frames (44, 46): terrain not yet streamed (the known load-gate problem), not caused by this change. First Brief frame (24) still shows the drop-in view through the semi-transparent card.
- Motion and flicker NOT judged (stills only).
