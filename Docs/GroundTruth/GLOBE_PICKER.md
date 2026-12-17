# Globe picker (Choose + Drop merged)

Status 2026-11-13: slice 1 BUILT (globe scene, dive from 16,500 km). Slice 2 BUILT and run (stills reviewed, not hand-played): pins + locked pins + altitude readout in `FGTUIScreenKit::Choose()`, the aircraft card stack replaced by one compact card for the selected aircraft, stars x1.5 count and larger. Still open: ocean black-blob grid / scalloped seams (present in Choose AND later in Drop, so probably not only first-load tiles), Drop screen keeps its own altitude/panels (not merged), motion not judged.
Slice 2 design: pin per MISSION SITE (not per aircraft). Pins come from `Config/missions.json` `origin` lat/lon (+ optional `pin_label`, else `display_name`); a new mission shows with no code change. Unlocked = the mission a finished aircraft flies (ChooseCard target, autopilot unchanged); locked = status "candidate", or an unfinished aircraft's first mission if it has no candidate. Hidden missions are never listed; sites within 30 km merge. Projection: `Look/GTGlobeMath.h` (pure C++, spherical Earth, ~2 px at the limb); the globe view eases to the selected pin (so the dive has no cut); `Globe.Pins` in `FGTFlowSnapshot`. Footer "ILLUSTRATIVE" line removed on Choose/Drop only (Jake's Nov 12 rule). Jake's ask: replace the three stacked aircraft cards with a Cesium globe
that shows mission locations, a smooth zoom on selection with a live altitude readout, realistic atmosphere, earth glow and stars.
Decision (Jake, Nov 13): unfinished missions show as **locked pins**.

## Flow
- Choose and Drop become one scene on one globe. `EGTFlowState::Choose` = orbit view with pins. Selecting an unlocked pin starts the dive;
  the dive ends where `Drop` ends today, then Brief. Locked pins show the mission name and a lock; they do not dive.
- Pins come from `Config/missions.json` (one per mission site) and the lock state from `gt.Flow.Finished` (default `LANTERN,PETREL`).
  HALCYON has no map: locked. Open: LANTERN only has the Zion map (the Waimea and Hells Canyon runs are PETREL); decide whether a pin is
  per mission or per aircraft.
- Replaces `FGTUIScreenKit::Choose()` (`UI/GTUIScreens.cpp` ~:399) and `Drop()` (~:547); `GTShots::DropShot` (2,500,000 m start) is superseded.
  Flow timing lives in `Flow/GTFlowController.h` ~:260-278 and ~:430-452; `Flow/GTFlowDirector.cpp:365` loads the mission.

## Look recipe (what the spike showed)
Render path: `AGTWowReviewDirector` stills, Cesium World Terrain + Bing aerial, CesiumSunSky atmosphere. Frames:
`Saved/GroundTruth/WowReview/20261113-205337/globe/` (run 3). Reviewed by shot-reviewer (stills only; motion not judged).
- **Fog off in space.** The map's ExponentialHeightFog under the camera made space blue and blew out the terminator (run 2). Hidden in run 3.
- **Fixed exposure, no hunting.** Camera min = max brightness = EV100 13, bias 0. Run 3 gave a sane night side and terminator.
  Do not raise EV. Ground views will need their own exposure (blend back to auto or the mission's value on arrival).
- **Stars.** 1,800 emissive spheres on a 200,000 km shell around the camera (`EmissiveMeshMaterial`, emissive 15,000, angular radius
  0.00035 to 0.001 rad, cubic-biased to faint). Read as tiny points, not discs. A bit sparse and dim at mid range: raise to about 1.5x.
- **Limb.** Thin blue rim with a warm (orange to magenta) terminator edge looked right from the stock sky atmosphere at far and mid range.
- Spike flags (director): `-GTWowNoFog -GTWowStars -GTWowStarNits=<n> -GTWowEV=<ev>`, per-view `"ev"` in the views JSON; runner
  `GT_WOW_EXTRA="..."`. Production needs the same three things in the flow map (fog off or faded by altitude, exposure by altitude, a star shell).

## Open problems
Run 4 (`WowReview/20261113-210026`, ship this look): `-GTWowNoFog -GTWowStars -GTWowStarNits=22000 -GTWowEV=13 -GTWowAtmGroundKm=12 -GTWowAP=0.4`.
- **Fixed (from stills):** CesiumSunSky `CircumscribedGroundHeight` 12 km removed the dark blob grid and diagonal seam (Cesium documents this as the cause of
  "dark splotchy artifacts" when zoomed out; default 0 sits below the terrain at Kauai). `AerialPerspectiveViewDistanceScale` 0.4 cut the haze: deep blue ocean,
  readable island chain (c, e), green/red-brown island with surf line at 60 km (f). Limb: thinner, crisp white-blue rim, no gap or halo; terminator good.
  24 km was tried and gave nothing more (added haze in f): keep 12.
1. **Faint quilt on the far ocean** remains in frame a (9,000 km) and a little in c: a soft large-scale checker, left half. Not the atmosphere (12 vs 24 km unchanged).
   Likely low-LOD tile or Bing overlay quilting. Options: start the globe at about 3,000 km instead of 9,000 km, raise detail for the far tiles, or fade the overlay
   to a flat ocean tone far out. Judge on the wall at native resolution first (stills were shrunk).
2. Slightly hard, bright rim line on the far day frames; low-altitude frames (e, f) lose some atmospheric depth at AP 0.4 (consider blending AP 0.4 to about 0.7 on descent).
3. Stars: x1.5 not noticeable in shrunk stills; judge on a real display. Motion (shimmer, tile pop, hand-off to the mission map) unverified.
4. Altitude readout: one real number from the camera height above the ellipsoid, eased with the dive. Not built.

## Plan (one task each, fresh sessions)
1. DONE (spike): grid mostly fixed, haze cut. Remaining: far-ocean quilt (open problem 1).
2. DONE (stills): `Look/GTGlobeScene` actor, `GTShots::GlobeView`, director `UpdateGlobeScene`. Open: ocean grid/seam in flow stills (tile load or real?), re-anchor cut for a different mission.
3. Pins and locked pins in the painter UI, `ChooseCard` targets replaced by pin targets, altitude readout.
4. Hand-off to Brief and the P3 Drop acquisition; wall/touch input check.

## Location list strip + spin-to-city (2026-11-18: built, run once, stills reviewed; motion and real input NOT judged)
Jake's spec: a list strip on Choose, thumbstick moves the highlight, the globe turns slowly and smoothly to that city and its pin pulses. Reaches the locked far-side pins.
- Pure logic `Look/GTGlobePicker.h`: `StepCursor`, `StripFirstRow`, `FSpin` (east-west-only glide, 38 deg/s cap, 1.5 s smoothing: longitude the short way, latitude eased between the two cities, never over a pole; Jake 2026-11-28), `LayoutLabels` (labels avoid markers, labels, the strip, the card, readouts; this replaces the ad hoc flip/stack that let the Waimea marker overlap its label).
- Director (`GTFlowDirector.cpp`): `ApplyChooseListInput` turns stick up/down (and left/right, arrows) into the pin cursor, sets `SelectIndex` for an unlocked row, `bBrowse`, and `bHoldChoose` on a locked row; confirm on a locked row is swallowed and starts a 0.5 s row shake; after 20 s idle on a locked row the cursor returns to the default aircraft. `UpdateGlobeCenter` steers `GlobeSpin` to the cursor pin on Choose.
- Controller: browsing delays the timed start until 8 s after the last browse move (`ChooseBrowseIdleSeconds`); hold blocks it; untouched timing (6 s auto-pick, 7 s touched) is unchanged.
- UI (`UI/GTUIScreens.cpp` `Choose()`): left strip (6 rows, scrolls, "n / N" when longer), lock glyph + LOCKED on locked rows, `ChoosePin` pointer targets (hover highlights, click highlights; unlocked click also flies), pulsing double ring on the cursor pin, locked card with no Fly pill. Unlocked pins keep the `ChooseCard` target so the autopilot click path is unchanged.
- Arcade labels the list **Mission presets**. Each row selects one aircraft at one location, shown together (for example, **LANTERN in New York City**) with its difficulty or unlock requirement as a badge. LANTERN's New York and Zion routes are distinct presets; WREN in Zion shares the route but selects a different aircraft. The two Zion presets share a globe marker.
- Tests: `Source/GroundTruthTests/Test_GlobePicker.cpp` (14, all pass). Not checked: UE compile of the UI/director changes, the look of the strip, motion, real thumbstick.
- Far-side camera fix (Jake, 2026-11-18): the orbit radius is constant on Choose (`GlobeDistanceM` = earth radius + 16.5e6 m), the spin is a great-circle slerp (antipode picks north, or east near the poles), so the camera never goes through the Earth. The Choose pose has `bTangentFrame`: `FGTGeoMapper::TangentFrameToWorld` places it exactly through the Cesium georeference (the old flat `CoreFrameToWorld` put far-side poses in the wrong place: blank globe). `GTGreyboxPawn::GetCameraAltitudeM` is now height above the sphere (it was tangent-plane, so far-side views read negative and the scene fell back to ground mode).
- No altitude readout on Choose; the Drop screen shows it during the dive.
- Pin accuracy: pins are projected through the real camera and Cesium georeference. `GTGlobeMath` uses a sphere; vs the WGS84 ellipsoid the centring error is at most about 0.19 deg (about 4 px at 1920 wide), not corrected.
- Evidence: `Saved/GroundTruth/FlowShots/20261118-170513` (script `Scripts/input_choose_list.txt`; keep the mouse off the window while it runs, stray hover moves the cursor). shot-reviewer: globe visible on all far-side rows, pin near centre with ring over the right region (fjords/Manhattan not resolvable at that scale), no altitude text, constant globe size, strip and locked rows correct, no Waimea label collision.
- Open polish: locked-row highlight and LOCKED text are dimmer than the unlocked one; the Zion label sits at the frame bottom edge mid-spin; dark tile-grid patch over the Pacific near Waimea (ocean grid, untouched); attribution shows twice; Europe views are night side and dark.
- Tests: 243 pass (`Source/GroundTruthTests/run_tests.sh`), incl. constant-radius spin legs, antipodal determinism, pin-at-centre projection.
## Update 2026-11-18 (Drop clean-up; built, captured FlowShots/20261118-200440; not committed)
- Globe dive white flash = the Brief holo prewarm un-hiding its terrain during the Drop; prewarm removed (now a no-op). Final-approach wash = the splat terrain-hole overlay reloading terrain; the hole is now created only once a splat LOD shows (`GTSplatTargetActor`). Run: Drop frames normal, brightness rises smoothly.
- `-GTNoSplatTarget` stays as a diagnostic switch (run without the splat target to tell a Drop wash from the hole overlay); `-GTLogTilesetProgress` logs per-tileset load progress every 5 s (`GTWorldPreload::Sample`, which now ignores hidden tilesets).
- Load gate still times out at 75 s: the real World Terrain plateaus at about 33-47% under the 8 preload views. Proposal (lower target / stall release / Brief view in the preload set) is in the shared notes; `Flow/GTLoadGate.h` not changed.
- Drop -> Brief transition: see BRIEF_HOLO_HANDOFF.md (2026-11-18 update).
- Choose countdown (Jake, 2026-11-28): `ChooseStartSecondsRemaining` / `ChooseStartTotalSeconds` in the snapshot drive the "Mission starts in N s" text and a 10 px bar in the aircraft card in every case (untouched 6 s auto-pick, touched 7 s, browsing: 8 s idle window that refills on each list move). Hidden only while a LOCKED row is highlighted (it never starts by itself).
