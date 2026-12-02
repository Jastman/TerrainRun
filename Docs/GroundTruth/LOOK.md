# Ground Truth: look (WS7, `gt-look`), first study: Milford water and cliffs

Status 2026-11-09: diagnosis done from the data (offline, run by me, numbers below). The look-check C++ and the material
script are written and syntax-checked but have NOT been built or run in Unreal; no look variant has been seen yet. All
aircraft, radar and floor content stays fictional and illustrative.

Owner: `gt-look`. Files: `Source/GroundTruth/Look/**`, `Scripts/look_*.py`, `Scripts/look_run_check.sh`,
`Content/GroundTruth/Look/**`, `Content/GroundTruth/Materials/**` (written by the material script), this file.

## 1. Diagnosis: what Cesium World Terrain holds at the Milford Sound head

Source: the downloaded raster `Content/GroundTruthData/RadarFloor/real/milford_cwt_8km_10m.fobhgt` (Cesium World Terrain,
level 14, 10 m nodes, WGS84 ellipsoidal; the height probe showed the rendered terrain matches it to 1.69 m RMS).
Command: `python3 -B Scripts/look_terrain_diag.py --report-only`.

| Finding | Number |
|---|---|
| Sea-level cells (<= 4.2 m) | 0.84 km2, values p10 3.11, median 3.71, p90 3.98 m (two clusters, about 3.1 to 3.3 and 3.8 to 3.9 m) |
| The "lid": one flat plateau, flood-filled from cells that drop more than 60 m in one 10 m cell to a sea-level cell | 4.12 km2, 102 to 323 m, median 239 m |
| Slope inside the lid / real terrain in the same 100 to 340 m band | median 7.6 deg / 37.1 deg |
| One-cell (10 m) drops over 100 m | 1,342, of which 1,065 within 30 m of the water mask |
| Isolated spikes (cell more than 40 m from its 3x3 median) | 437, of which 380 within 30 m of the water mask |
| Constant runs typical of a triangulated fill | e.g. `230 230 230 230 262 262 262 262 262 ... 3 3 3 3` along one row |
| North of the lid (where the sound continues east of Mitre Peak) | a zero-curvature (large-triangle) surface at 6 to 25 m, 5.5 km2: water triangulated between shore points, 3 to 20 m too high |

Plain language: the inner Milford Sound in Cesium World Terrain is not water at sea level. About 4 km2 of it is a flat
"lid" at about 240 m with near-vertical walls down to patches of real sea level (about 3.7 m) and spike artifacts along
the seams; further north the sound is a smooth triangulated surface 3 to 20 m above sea level. Bing's water imagery is
draped on both. That is exactly what the pictures show (`SplatSpike/20261109-160342/*01*`, `*05*`; `FlowShots/20261109-173250/05_fly.png`,
`06_fly_mid.png`): the "turquoise cliffs" are the lid's walls with the water imagery stretched down them, the "flat teal
surface" is water imagery on the lid top or the real sea patch, and the spikes are seam cells. It is a terrain data
artifact (most likely a no-data fill over water in the source DEM), not a mesh we introduced: the probe shows the
rendered terrain equals the raster, and the artifact is in the raster. The floor mesh, physics meshes and tile settings
are not involved (the look check confirms it visually with `baseline` against `baseline_floor`, section 3).

Mask picture: `Content/GroundTruth/Look/milford_water_mask.png` (white = water mask, grey = low flat areas left as land,
north is up). It has the shape of a fjord with two valley arms at the head (airport flats to the south-east, a river
valley to the south-west), which is how the head of the sound looks on a map.

### Consequence for the game (gt-radar, orchestrator)

* The r2 radar sits ON the lid: its ground is 238.3 m in the raster, about 3.7 m with the lid removed.
  The hiding corridor and the masking spur of `real_petrel_milford_r2` are formed by the artifact. A visitor would see
  open water (or a cliff) where the game's radar floor assumes a 240 m plateau. This has to be re-baked before the
  location decision means anything.
* Proposal (not used by the game): `Content/GroundTruth/Look/milford_cwt_8km_10m_lidfix_PROPOSAL.fobhgt` (+ `.json`):
  the same raster with the lid, its wall cells and the inferred north water set to 3.71 m. gt-radar can bake a floor
  from it and re-place the radar on a real ridge. Caveat: heights alone cannot prove every lid cell is water; the
  inferred north water is a shape inference; the look-check pictures confirm or correct the mask.
* Flight and floor must keep using Cesium World Terrain or our own data; this correction is our own data derived from it.

## 2. The water mask, clip polygons and curtains (`look_terrain_diag.py`)

Mask = sea-level cells + lid + up to 3 wall cells (slope > 45 deg) around it + inferred north water (low flat fill
components touching the lid, north of 44.640 S) + a 10-cell morphological closing below 340 m, tiny parts dropped,
inner islands filled. Result: 12.2 km2, one polygon of 1,585 vertices (simplified at 6 m, checked: no self-intersection),
2,288 curtain segments (rock walls from 2 m below the water to the height of the unmasked neighbour, tallest 373 m).
Water level 3.71 m ellipsoidal (median of the sea-level cells; never zero). The water plane covers the mask: centre
167.89597 E 44.65393 S, 7,376 m wide (flat tangent plane: up to about 1.5 m high at its far corners).
Shots: six chase-camera positions along the r2 route at arc 37, 244, 488, 733, 977 and 1,185 m, 40 m above the raster
ground, using the greybox PETREL chase offsets (12 m behind, 3.2 m up, looking 18 m ahead, FOV 78), plus two overviews
(south-west at 600 m, east at 450 m). Outputs in `Content/GroundTruth/Look/`: `milford_look.json`,
`milford_water_mask.png`, `milford_slope_mask.png`, the proposal raster.

Tunables: `--sea-max`, `--lid-step`, `--wall-cells`, `--wall-slope`, `--north-water-lat` (90 turns the inference
off), `--close-cells`, `--simplify-m`, `--fractions`, `--flight-agl`. Deterministic; needs numpy (system python3).

## 3. The look check (runtime, `Source/GroundTruth/Look/`)

`UGTLookCheckSubsystem` spawns `AGTLookCheckDirector` when the process has `-GTLookCheck`. The director finds the map's
Cesium World Terrain (tag `gt:tileset:cwt`), sets Maximum Screen Space Error (`-GTLookSSE`, default 2), turns its
credits on, hides the gameplay actors (floor, route markers, radar cone) unless the variant shows the floor, applies the
variant, samples heights at the diagnostic points from the visible Cesium terrain only (never Google), then for each shot
waits until the visible tilesets report 100% for 1.5 s (at least 3 s, timeout 60 s), measures 2 s of frame time (frame,
GPU, game and render thread) and takes a screenshot with the UI (so the credits show). Output:
`Saved/GroundTruth/LookCheck/<variant>/<UTC stamp>/NN_<shot>.png` and `results.json`; log lines start `GTLOOK`, the last
is `GTLOOK RESULT OK|FAIL`. The run script uses `?game=/Script/Engine.GameModeBase`, so no flow, UI or pawn is drawn.

| Variant | What it tests |
|---|---|
| `baseline` | the map as built: Cesium World Terrain + Bing, floor hidden |
| `baseline_floor` | the same with the translucent radar-floor greybox visible (attributes the navy polygon, section 4) |
| `floor_hologram` | the floor with `M_GT_LookFloorHologram` instead of the flat greybox material (this run only) |
| `water_plane_only` | (a) a water surface at 3.71 m alone: expected to vanish under the lid |
| `water` | (a)+(b) water surface, the mask clipped out of Cesium World Terrain (polygon raster overlay, per-pixel clipping), rock curtains on the clipped edges |
| `water_detail` | `water` + (d) a cliff decal: rock colour where the baked slope mask says 35 to 55 deg and steeper |
| `water_bathy` | (c) terrain switched to Cesium World Bathymetry (ion 2426648) + water surface, no clip; the height samples say whether the lid exists there too; a load failure (no token access) is logged as type and HTTP status |
| `google` | (e) Google Photorealistic 3D Tiles (ion 2275207) as the picture only: no physics meshes, no clip, no holes, never sampled, credits on; Cesium World Terrain stays loaded and hidden |

Materials (`Scripts/look_make_materials.py`, full editor, no tiles needed): `M_GT_LookWater` (opaque, dark, glossy,
panning engine water normal), `M_GT_LookRock` (world-projected noise rock, no stretch on vertical faces),
`M_GT_LookCliffDecal` (deferred decal, slope mask texture `T_GT_MilfordSlopeMask` mapped over the raster box by four
scalar parameters the director sets), `M_GT_LookFloorHologram` (unlit translucent two-sided: amber where the floor is
low, cyan where high from the floor's vertex colour, fresnel edge, scan lines every 25 m, depth fade 6 m at the terrain).
Without them the director falls back to flat colours and says so in `warnings`.

Run 1 (orchestrator, 2026-11-09 17:49 to 17:53; baseline, baseline_floor, water, google): every variant finished with RESULT
OK, but every frame was black apart from the credits. The cause was my hide rule. gt-world tags every map actor with
`gt:world` first, including the terrain, the CesiumSunSky, lights, sky, fog and post process. The rule hid every actor
whose first `gt:` tag was not a tileset tag, so it hid the terrain and all the lighting (51 actors). It also meant
`baseline_floor` never showed the floor, so run 1 cannot attribute the navy polygon. Height sampling was not affected:
heights at all 8 points matched the raster within 1 m (lid 247.16, 238.20, 267.89 m).

What changed: the rule now hides only actors carrying `gt:floor` (unless the variant shows the floor), `gt:route`,
`gt:radar`, `gt:goal`, `gt:relay` or `gt:start`, and never a tileset, light or sky actor. If the map has no directional
light, a sun, sky atmosphere and sky light are added. The camera is set with `SetViewTargetWithBlend` and auto-manage is
turned off. Auto exposure adapts at speed 10 within each shot's wait of at least 3 s. Each shot logs the view target,
terrain visibility and load progress, and adds a warning if the view target is not the look camera.

The run-1 frame times are therefore for black frames and mean nothing about the look.

## 4. The dark navy polygon in `06_fly_mid.png`

Most likely the radar-floor greybox mesh seen from below, not terrain shading, water, sky or a tile hole. Reasons: it is
one flat, untextured, unshaded colour (terrain is lit and carries imagery; the lid walls show stretched turquoise and
white imagery, not navy); it has a straight edge running diagonally across the lower left, which a large plane close to
the camera gives; the HUD reads +176 m hidden margin, so the floor is about 176 m ABOVE the aircraft there and the camera
looks through its underside; its jagged top follows the floor's own silhouette; and gt-world's floor material is unlit,
translucent and two-sided with a cool colour where the floor stands high above the ground. Not verified until
`baseline` and `baseline_floor` are compared. Fix: in the booth the floor is not drawn as a big opaque-looking sheet; keep
it for debugging behind a toggle and, when shown, use `M_GT_LookFloorHologram` (faint, fresnel-lit, depth-faded, scan
lines) or show only a band near the aircraft (later WS7 work). The material swap belongs in gt-world's map builder or a
runtime toggle in gt-flow; I only prove it in the look check.

## 5. Not verified

Everything in Unreal: the build of `Source/GroundTruth/Look` (syntax-checked only: `clang++ -fsyntax-only` with the
module's UBT response file and stand-in `.generated.h` files, rc 0; a deliberate wrong member gave rc 1), UHT, linking,
that the polygon overlay clips the map's tileset material (it needs the `Clipping` layer of the default material), that
DBuffer decals land on Cesium tiles, the material script's graph (written against UE 5.8 headers; enum and property
names checked by header, not run), Bathymetry access with the project token, Google coverage at Milford, frame-time cost
of each variant, and whether the mask matches the imagery's water edge. The mask's north-water part and the lid's
"is water" reading are inferences from heights.

## 6. How to run (orchestrator)

```
S=/Users/jake.steinerman/Developer/projects/IITSEC-DroneProtectFOB-Unreal/Unreal/GroundTruth/Scripts
python3 -B "$S/look_terrain_diag.py"                 # data (already written; re-run is deterministic)
# build GroundTruthEditor (new folder Source/GroundTruth/Look; no Build.cs change needed)
UE="/Users/Shared/Epic Games/UE_5.8"; PROJ="$S/../GroundTruth.uproject"
"$UE/Engine/Binaries/Mac/UnrealEditor.app/Contents/MacOS/UnrealEditor" "$PROJ" -unattended -nosplash -stdout -FullStdOutLogOutput \
    -ExecutePythonScript="$S/look_make_materials.py"            # expect [GT-LOOK] RESULT OK
"$S/look_run_check.sh"                                          # all variants, about 2 to 4 minutes each
"$S/look_run_check.sh" baseline baseline_floor                  # the navy-polygon question only
GT_LOOK_SSE=8 "$S/look_run_check.sh" water                      # the flying game's detail setting
```

## 7. Hedge sites: Big Sur and Nā Pali against Milford (terrain data only, 2026-11-09)

Rasters: the orchestrator's downloads `bigsur_cwt_8km_10m.fobhgt` (centre 36.37 N 121.90 W) and `napali_cwt_8km_10m.fobhgt`
(centre 22.17 N 159.65 W). Both use the same method as Milford: Cesium World Terrain, 8 km box, 10 m cells, WGS84
ellipsoidal heights.

Command (report-only, writes nothing):
`python3 -B Scripts/look_site_survey.py bigsur_cwt_8km_10m.fobhgt napali_cwt_8km_10m.fobhgt milford_cwt_8km_10m.fobhgt`

The sea level is taken from each raster's own ocean, the commonest low value. It is ellipsoidal: about -34 m at Big Sur
and +14 m off Kauai, so "metres above the sea" below are relative to it.

### Is the water clean?

| | Big Sur | Nā Pali | Milford |
|---|---|---|---|
| Sea level, ellipsoidal | -34.26 m | 13.79 m | 3.71 m (real patches); most "water" is fill at 6 to 25 m |
| Sea area in box | 32.4 km2 | 25.4 km2 | 0.84 km2 at sea level, plus 5.5 km2 of fill at the wrong height |
| Water height spread, p5 / p50 / p95 | -35.19 / -34.28 / -33.79 m (1.4 m) | 13.71 / 13.79 / 13.93 m (0.2 m) | 3.62 / 14.19 / 15.57 m (12 m) |
| Lid or plateau over water | none | none | one, 4.12 km2 at a median of 239 m |
| One-cell (10 m) drops of more than 60 m onto sea | 0 | 0 | 597 |
| One-cell drops of more than 100 m anywhere | 0 | 0 | 1,342 |
| Spike cells (more than 40 m off their 3x3 median) | 0 | 1 | 437 |
| Constant-height runs (4 or more equal cells, above sea) | 0 | 5 | 170 |
| Land cells touching the ocean: median / p90 height above sea; share over 60 m | 3.4 / 14.9 m; 0% | 4.3 / 12.2 m; 0% | (the lid's walls) |
| Median slope, real terrain 100 to 340 m above sea | 31.7 deg | 33.1 deg | 37.2 deg, against 7.6 deg on the lid |

- **Big Sur: CLEAN over water.** The ocean is one flat surface (1.4 m spread, in two levels about 1.4 m apart, probably a tile or source seam). The coast rises from the water with no wall, no spikes and no constant runs.
- **Nā Pali: CLEAN over water.** The ocean is flat to 0.2 m. The coast rises from the water. One spike cell and 5 short constant runs are negligible.
- **Milford: NOT clean** (sections 1 and 2).

### Suitability for PETREL (about 1.5 km, open bends, 25 m/s, 20 m minimum assist)

Method: a crude geometry check, not a floor bake. The route is the offshore contour 100 m from land, smoothed over about 170 m and resampled at 25 m, keeping only stretches where every bend radius is at least 100 m. Radar candidates are the highest land cells 300 to 1,500 m and 300 to 700 m from a 1.5 km window in that stretch. Visibility uses straight lines from a 24 m mast to an aircraft 25 m above the water.

| | Big Sur | Nā Pali | Milford (raw raster) |
|---|---|---|---|
| Offshore 100 m contour inside the box | 11.7 km | 10.0 km | 7.0 km, over the badly filled water |
| Longest stretch with all bends at least 100 m | 1,775 m (tightest 110 m) | 5,700 m (tightest 110 m) | 2,050 m (tightest 143 m) |
| 1.5 km candidate route, start / middle / end (lon, lat) | -121.90267 36.34569 / -121.90286 36.35127 / -121.91072 36.35274 | -159.65266 22.17906 / -159.64577 22.18110 / -159.63982 22.18481 | not meaningful until the water is fixed |
| Cells steeper than 45 deg within 200 m of the route, all / land only | 4.7% / 28.9% | 8.3% / 33.2% | 0.3% / 1.1% (the route sits over fill) |
| Far radar candidate | -121.88819 36.35171: 463 m above sea, 1,152 m from the route, 4.7 deg slope (a flat ridge top) | -159.62914 22.17573: 969 m above sea, 1,494 m from the route, 41.9 deg slope (a steep face, not a pad) | (lid-affected) |
| Visibility from the far candidate | 3% exposed, 1 seen/hidden change | 20% exposed, 2 changes | |
| Near radar candidate | -121.89343 36.35153: 373 m above sea, 698 m away | -159.63785 22.17807: 391 m above sea, 698 m away | |
| Visibility from the near candidate | 100% exposed, no changes | 100% exposed, no changes | |

What the numbers say:
- **Both clean sites:** they have a real coastal ridge and a long, smooth over-water line. A ridge radar looking straight down a coast sees the whole offshore route (near candidates, 100% exposed). A far, higher radar is masked almost everywhere at Big Sur (3%). Neither position gives the wanted 20 to 35% exposure with one or two hidden stretches.
- **Where the game would come from:** a headland between the radar and the route, or a route that runs into a cove behind a spur. That is a job for gt-radar's scorer with routes constrained to the water.
- **gt-radar's scorer, run read-only** (`generate.py score --aircraft PETREL --dem ... --center-lat/--center-lon ... --top 3`, the box centre): its top routes run over LAND, not water. At Big Sur the ground is 4 to 88 m above the sea, 45% exposed with 3 masked runs. At Nā Pali it is 162 to 628 m above the sea, 48% exposed with 4 masked runs. Its routes keep its own 50 m bend minimum (52.5 m found). So those numbers show masking exists in both places but are not a PETREL water route.
- **Next step for gt-radar:** a water-constrained route search with bends of at least 100 m.

### Honest comparison

1. **Terrain cleanliness:** Big Sur and Nā Pali are both clean over water: flat ocean at one level, no lid, no walls, no spikes. Milford is not, and its inner sound needs either the clip, water and curtains fix (sections 2 and 3, still being judged on pictures) or another data source.
2. **Shape for PETREL:**
   - Nā Pali has the longer smooth coast (5.7 km of bends at least 100 m) and taller relief (969 m within 1.5 km), but its slopes are steep faces, so a radar pad needs a search.
   - Big Sur's smooth stretch is shorter (1.8 km, still more than a 1.5 km route) and has a flat ridge top at 463 m. It has the best terrain resolution of the three per `LOCATIONS.md`, not checked here.
   - Both are open coasts rather than a fjord, so hiding must come from headlands, not from walls on both sides.
3. **Not checked:**
   - the imagery and Google tiles at either site;
   - canopy;
   - whether the data's coastline matches the imagery's;
   - real floors and exposure (no bake was run, as asked);
   - wow factor, which only pictures can judge.

My view on the data alone: Big Sur or Nā Pali can be built on Cesium World Terrain as is. Milford needs the water fix to look right and a re-bake to play right.

## 8. Wow review (2026-11-09): three hero views per held site, Cesium World Terrain + Bing against Google 3D Tiles

Why: PLAN section 0A, "need to ensure geography gives a wow factor as the backdrop". Jake picks the sites by eye from the
contact sheets. Pictures of the real tiles only: no composite, no retouch, no grading; the only changes from the mission maps
are the sun time and the camera. Nothing fictional is drawn (no aircraft, radar, floor or route).

What it is:

* `Scripts/look_wow_views.py` (offline, numpy): picks three views per site FROM THE RASTERS we hold (no hand-typed positions)
  and writes `Content/GroundTruth/Look/wow_views.json` (site, raster SHA-256, anchor, and per view lon, lat, ellipsoidal eye
  height, height above ground, heading, pitch, look target, FOV 65 deg horizontal, the sun used, the scoring metrics).
  Rule: the eye rides the box's main low line (lowest 25% of the ground: river, valley floor, lake, sea; 50% for the wide
  view) at 50 m, 120 m and 300 m above the highest ground within 60 m; for every 15 deg heading, rays across the lens out to
  4 km score the frame: centre open for at least 600 m (1.2 km wide view), terrain rising above the eye on both sides, the
  centre ray keeps following the low line for 2 km, relief towering ahead. View 2 is at least 1.2 km from view 1 or 60 deg
  apart. Per-site constraints: Milford is picked on the lid-fixed proposal raster (section 1) and the Cesium World Terrain eye
  is lifted on the same line to clear the raw 240 m lid (`height_cwt_m`); Rimrock Lake view 1 on the water (873.5 m), view 2 in
  the upper Tieton canyon below the dam (east of 121.125 W); Kachess Lake views 1 and 2 on the water (669.8 m); Corinth follows
  the canal cut (local depth, not the sea corners). Duplicates skipped: `zion_narrows2` (inside `zion_narrows`), `hells2`
  and `snake` (inside or beside the 12 km Hells Canyon box), `brightangel_gorge` (inside the 8 km Bright Angel box).
* Sun: per view, a 2026 UTC date and time when the sun is behind or beside the view (110 to 170 deg off the heading, target
  135) at the LOWEST elevation from 12 deg up (bands 8-15, 14-19, 18-23, 22-28, 27-33, 32-40 deg) that lights at least 60% of
  the visible ground by a shadow march over the raster. Reason: the first Milford test at 12 deg put the whole sound in the
  mountains' shadow, lit only by blue sky light (a flat blue wash). Many canyon views therefore use 20 to 36 deg; open coasts
  and lakes keep 12 deg. The CesiumSunSky is set to TimeZone 0, no daylight saving, SolarTime = UTC hours (the sidecar
  records the angles it computed; they matched the script to 0.1 deg in the test).
* Map `/Game/GroundTruth/Maps/GT_WowReview` (new, `Scripts/look_make_wow_map.py`, refuses to overwrite): georeference,
  CesiumSunSky, the mission maps' height fog and post process (gt-world helpers), Cesium World Terrain with Bing aerial
  imagery (ion 1 and 2), credits on, no physics meshes, no Google.
* Runtime `-GTWowReview` (`Source/GroundTruth/Look/GTWowReviewDirector.*`, `GTWowReviewSubsystem.*`): per site re-anchors the
  georeference at the valley floor, per view sets the sun, moves the height fog to the ground under the view (as the
  missions have it; without this, terrain below the anchor sat in thick fog), places the camera, waits for 100% load held
  1.5 s (at least 4 s; 6 s after a re-anchor; timeout per view), measures 1 s of frame time and takes a 1920x1080
  screenshot WITH the UI so the Cesium, Bing, Google and data credits show (no HUD exists in this map). Variant `cwt` uses the
  map's tileset at SSE 4; variant `google` removes the map's Cesium World Terrain actor for that run (runtime only, so no Bing
  credit on a Google picture) and spawns Google Photorealistic 3D Tiles (ion 2275207) picture only: no physics meshes, never
  sampled, never clipped, credits on, SSE 4, sibling preloading off, 40 parallel requests. Tileset and imagery load failures
  are logged as type and HTTP status only. A watchdog thread forces the process to quit after `-GTWowMaxMinutes`.
  Resume: a view with its PNG and sidecar JSON present is skipped.
* `Scripts/look_wow_compose.py <folder>`: one `sheet_<site>.png` per site (rows = views; left Cesium World Terrain + Bing,
  right Google; each picture only scaled to 960x540), caption with the site name, wow score and note from `notes.json`,
  per-view camera, sun and load state; `thumb_<site>.png`; `index.html`.

Google load time: with a 60 s timeout Google stalled at 50 to 88% at Milford (missing tiles visible); at 120 s it reached
100% in 43 to 84 s. The run uses 120 s per view (both variants; Cesium World Terrain settles in about 20 to 35 s).

How to run (orchestrator; output is gitignored under `Saved/`):

```
S=/Users/jake.steinerman/Developer/projects/IITSEC-DroneProtectFOB-Unreal/Unreal/GroundTruth/Scripts
python3 -B "$S/look_wow_views.py"                         # views from the rasters (about 45 s)
# once: build GroundTruthEditor, then the map:
"$UE/Engine/Binaries/Mac/UnrealEditor.app/Contents/MacOS/UnrealEditor" "$PROJ" -unattended -nosplash -stdout \
    -ExecutePythonScript="$S/look_make_wow_map.py"        # expect [GT-WORLD] RESULT OK look_make_wow_map
GT_WOW_TIMEOUT=120 "$S/look_run_wow.sh"                   # both variants, all sites, new Saved/GroundTruth/WowReview/<UTC stamp>/
GT_WOW_OUT=<that folder> GT_WOW_TIMEOUT=120 "$S/look_run_wow.sh"   # resume after an interruption
GT_WOW_SITES=milford,bigsur GT_WOW_VARIANTS=google "$S/look_run_wow.sh"
python3 -B "$S/look_wow_compose.py" <folder>              # re-compose after editing <folder>/notes.json
```

### 8.1 Run of 2026-11-09 (folder `Saved/GroundTruth/WowReview/20261109-215638/`, index.html, notes.json)

* Cesium World Terrain + Bing: 54 of 54 views (18 sites), all loaded 100% (8 to 37 s each), no load failures, about 9 to
  23 ms per frame. Google 3D Tiles: 13 of 54 (Milford, Big Sur, Na Pali, Zion main, plus Zion Narrows v1); the run was
  stopped by the orchestrator because the Cesium request cache WAL grew to 10.9 GB (see 8.4). Per site wow scores and notes
  are in `notes.json` and on each sheet.
* Pictures are 1728x972, not 1920x1080 (the window was clamped to the screen); fixed for later runs with `-ForceRes`
  (the Na Pali water check is 1920x1080).
* Cesium-terrain frames are pale and partly blown out (red rock reads cream or grey, snow and sunlit walls clip); the cause
  is the map's auto exposure (+0.3 bias from the mission post process) with large shadowed areas; not corrected (no grading
  allowed in this review). Vertical imagery stretching on every steep cliff (Zion, Black Canyon, Marble) is the 2.5D terrain.
* Google is clearly better wherever it was captured: true colours, 3D trees and real-looking ocean with surf. Load to 100%
  took 43 to 120 s per view (one Milford view stopped at 96% at 120 s).
* Superseded test folders (kept, not deleted): `20261109-213427` (fog and 12 deg sun bug, 1728x972),
  `test-google-*`, `test-google150-*`, `test-fog-*`.

### 8.2 Na Pali water check (2026-11-09, `Saved/GroundTruth/WowReview/napali-water-20261109-224940/`)

Views from `Scripts/look_napali_water_views.py` (`Content/GroundTruth/Look/napali_water_views.json`): the start of the
coastal PETREL line (LOOK 7), 50 m and 120 m above the sea (13.79 m ellipsoidal), along the coast (heading 64) and inland
(heading 154), Cesium World Terrain + Bing, sun 12 deg, 1920x1080.

* Sea share of the frame (rays over the raster): along the coast 43% at 50 m, 39% at 120 m; inland 0%.
* What the sea looks like: a grey-white mottled texture (Bing's sea photo, whitecaps and glint at low resolution, draped on
  the flat terrain), no reflection, no colour depth; the white surf band at the foot of the cliffs looks right. The terrain
  itself is clean (flat sea, no lid, no wall, no spike; LOOK 7). Same class of problem as Milford's draped water, without
  the lid.
* Inland views (into the valleys) look good: fluted green ridges and red earth, some stretching on steep faces.
* Options (no change to Google tiles): (a) Google 3D Tiles as the picture at Na Pali (its sea is blue with surf; picture
  only, flight and floor stay on Cesium terrain); (b) with Cesium terrain, the look check's `water_plane_only` idea: a water
  plane with `M_GT_LookWater` at 13.79 m + about 0.3 m over the sea (no clip or curtains needed, the coast rises from clean
  water); (c) route and camera: fly the valley land inland and use the coast for the opening and the exits, or a chase
  camera pitched up so the sea fills less than about 25% of the frame.

### 8.3 Disk incident and guards (2026-11-09)

While Google streamed, `Unreal/GroundTruth/cesium-request-cache.sqlite-wal` grew to 10.9 GB (about 500 MB per minute) and the
orchestrator stopped the game. Now: every launch in `look_run_wow.sh` and `look_run_check.sh` passes `-FOBDisableRequestCache`
(the patched plugin then keeps no request cache; verified in the log: "Cesium request caching is disabled for this
process"; the WAL stayed at 0 bytes in the next run). `look_run_wow.sh` refuses to launch below 22 GiB free or with the WAL
over 2 GB, checks both every 10 s while the game runs, and then writes `<out>/STOP`; the director quits within about 1 s
and the folder resumes later. A STOP file must be renamed (not deleted) before the next run. No cache file was deleted.
