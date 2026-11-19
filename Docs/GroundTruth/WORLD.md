# Ground Truth: world and missions (WS4, `gt-world`)

Status 2026-11-09 (section 15 added later the same day: the two locked real missions): scripts, `Config/missions.json` and a schema are written and unit-tested with plain `python3` and a FAKE `unreal` module. The author cannot run Unreal; the orchestrator ran the first two editor runs (section 11): the PETREL map built (`RESULT OK`), and the alignment check exited immediately because of a missing keep-alive flag, now fixed and not yet re-run. Section 9 lists what is and is not verified. Everything is SYNTHETIC and ILLUSTRATIVE: fictional terrain floor, generic fictional radar, placeholder locations; no real place has been chosen.

Owner: `gt-world`. Files: `Unreal/GroundTruth/Config/missions.json`, `Unreal/GroundTruth/Scripts/world_*.py`, `Unreal/GroundTruth/Content/GroundTruth/Maps/**` (written by the scripts when the orchestrator runs them), this file.

## 1. Files

| File | What |
|---|---|
| `Config/missions.json` | One entry per aircraft (LANTERN, PETREL, HALCYON), all `synthetic: true`. Generated, not hand-edited. Section 2. |
| `Scripts/world_gen_missions.py` | Regenerates `missions.json` from the baked floor headers and the synthetic routes (`--check`, `--write`, `--print`). The `MISSIONS` table in it is where a location, par time or relay trigger changes. |
| `Scripts/world_missions_schema.py` | The schema (`SCHEMA`, JSON Schema draft 2020-12 subset), a small validator that runs without `jsonschema`, and the consistency checks (ids, header and hash agreement, points inside the box, ground heights against the raster, synthetic labelling, no credential-shaped value). `python3 -B world_missions_schema.py` validates the shipped file. |
| `Scripts/world_geo.py` | Standard-library geodesy, ENU and Unreal axis helpers, FOBHGT1 reader. No `unreal` import. |
| `Scripts/world_common.py` | Editor helpers (spawn, Cesium actors, materials, floor import, markers). Imports `unreal`. |
| `Scripts/world_build_map.py` | Builds one map per mission (editor). `--plan` runs without an editor. |
| `Scripts/world_check_alignment.py` | The 5-point alignment check (editor). `--plan` runs without an editor. |
| `Scripts/world_test_world.py`, `world_test_fake_unreal.py` | 51 unit tests (plus 12 for the probe) and the fake editor module. |

## 2. `missions.json`

Top level: `schema` (`groundtruth.missions/1`), `label`, `frame` (the conventions below, as text), `defaults` (map folder, optional game mode class, terrain and imagery asset ids, the Google rule), `missions[]`. Per mission:

| Field | Meaning |
|---|---|
| `mission_id`, `aircraft_id`, `name`, `status` (`placeholder`), `synthetic`, `label` | Identity. `label` repeats SYNTHETIC ILLUSTRATIVE; the validator refuses a synthetic mission without both words. |
| `map`, `map_google_variant` | `/Game/GroundTruth/Maps/GT_<Aircraft>` and `..._Google`. |
| `origin` | `lat`, `lon`, `height_m`, `confirmed` (false), notes. This is the `CesiumGeoreference` origin AND the horizontal position of the floor anchor. PETREL: Milford Sound about 44.67 S 167.93 E, as asked, unconfirmed. LANTERN (Zion Canyon) and HALCYON (Yosemite Valley) use the first choices of `LOCATIONS.md`, also unconfirmed; the brief only named PETREL's, so these two are my choice of placeholder and can change in one table. |
| `terrain_box` | `size_m`, `floor_cell_m`, `mesh_cell_m`, `lod1_cell_m` (copied from the floor header). |
| `floor` | Folder and file names under `Content/GroundTruthData/RadarFloor/synthetic/<id>/`, the floor `content_hash`, `earth_radius_m`, `header_mesh_origin` (lat, lon, height of the baked frame origin), `anchor` (where that origin sits in the world, `placement: rehosted`), floor min and max height. |
| `radar`, `start`, `goal`, `relay` | `enu_m` = [east, north] in the baked frame, `ground_abs_m` sampled from the baked ground raster (checked to 0.6 m by the validator), plus: radar antenna height, absolute antenna height and range (metadata only); start heading (clockwise from north) and `agl_m` (mirrors `StartAglM` in `GTAircraft.cpp`); goal radius (placeholder); relay `prewarm.trigger_distance_m` (6 s at cruise, NOT measured, `measured: false`). |
| `route_enu_m`, `route_length_m` | The synthetic valley centreline from `Tools/radar_floor/rfloor/synthetic.py` (about 694 m, 1503 m, 8001 m), start to goal. |
| `par_seconds`, `run_limit_s`, `leaderboard_id` | Par is a placeholder taken from the scripted runs in `FLIGHT.md` (LANTERN 65, PETREL 50, HALCYON 49 s). Leaderboard ids are `gt-<aircraft>-synthetic` so no synthetic run lands on a real board. |
| `picture` | `cesium_world_terrain_imagery` for all three; Google off. `imagery_source` `bing_aerial` (section 3). |
| `lighting` | Time zone, solar time 16.0, date 15 Oct 2026: a low afternoon sun so relief reads. Not an art-direction pick (WS7). |
| `alignment_check` | Tolerance 1 m, 5 points, `expected_to_match_rendered_terrain: false` for synthetic ground. |

### Frame contract (for `gt-flow` and anyone reading the floor)

* The baked rasters and meshes live in an ENU frame F at the floor header's `mesh_origin` (box centre): x east, y north, z up, metres; heights are WGS84 ellipsoidal. A point at height H and horizontal distance d has frame up = `H - mesh_origin.height_m - d^2/(2R)`.
* The synthetic floor is REHOSTED: translated so F's origin sits at `floor.anchor` (the placeholder origin, at `anchor.height_m`). The flight core's local ENU metres and absolute heights stay in the BAKED frame. To place something in the world: ENU about the anchor, east-south-up, with `world height = anchor.height_m + (absolute height - header_mesh_origin.height_m)` (curvature cancels). The map does this for you: the floor actor carries a Cesium globe anchor at the anchor, snapped to east-south-up, and every marker and the PlayerStart are attached to it with relative location `(east, -north, up) * 100` cm and yaw `heading - 90`.
* For a REAL floor (baked from Cesium World Terrain), `anchor` equals `header_mesh_origin` (`placement: native`) and the rendered terrain and the raster share one datum; the 5-point check then has a verdict (section 6).
* Heads-up for `gt-flow` (not mine to fix): `FOBHGT1` row 0 is the NORTH edge, but `FGTHeightGrid::Sample` in `Flight/GTQueries.h` computes `V = (NorthM - OriginNorthM) / CellSizeM`, so rows must run toward +north there. `GTHeightGridIO` has to flip the rows (or the grid needs a signed cell size); a unit test on the synthetic files will show it.

## 3. Picks and rules (recorded decisions)

* Terrain: Cesium World Terrain, ion asset 1, Maximum Screen Space Error 8 (the plugin default is 16; the floor was baked at a fixed cell, so a finer rendered level is closer to it; tunable), physics meshes ON (the alignment check traces them; flight does not use them).
* Imagery: **Bing Maps Aerial, ion asset 2**, as the default; Sentinel-2 (asset 3954) is one data change away (`picture.imagery_source`). Reason, a design judgement and NOT checked at any mission location: the flight is at 3 to 350 m above ground, and Sentinel-2 is a 10 m product, so it will look soft close to the ground; Bing aerial is the sharper picture in most places and is what the old project already uses. Costs: I believe Bing's terms limit caching and offline use (not checked), which would make it unsuitable for the layer that keeps working in the "Go dark" scene (Sentinel-2 or a self-hosted layer would be), and its coverage and quality at Milford, Zion and Yosemite is unseen. Credits are shown on screen for both tileset and overlay.
* Google Photorealistic 3D Tiles (ion asset 2275207): absent from the default maps. `--variant google` writes a second map (`..._Google`) where the Google tileset is the picture and Cesium World Terrain stays loaded but hidden as the truth; the Google tileset has physics meshes OFF and is tagged `gt:tileset:google-picture-only`, and the build fails if any Google tileset has physics meshes or lacks the tag. Nothing here ever traces, samples or caches Google geometry; the alignment check only touches the actor tagged `gt:tileset:cwt` and the floor. An absent layer (rather than an off one) is deliberate: as far as I can tell from `Cesium3DTileset.cpp` a tileset actor starts loading its root tileset when it is created, even if hidden or suspended, which would contact Google (not tested). Whether Google may be colour-graded stays open (decision q); no grading is applied.
* Credential: no script reads or stores the ion token. Tilesets and overlays keep their own token field EMPTY, so they use the default ion server credential that `GroundTruth.cpp` fills in memory from `CESIUM_ION_TOKEN` (or `Config/Private/cesium_ion_token.txt`). The build scans each saved map for a JWT-shaped string (ASCII or UTF-16) and fails if it finds one; the schema check refuses any key named like a credential and any JWT or bearer-shaped value in `missions.json`; a unit test asserts no script reads an environment variable other than `GT_WORLD_ARGS`.

## 4. What a built map contains

`GT_<Aircraft>` (and `_Google`): `CesiumGeoreference` (tag `DEFAULT_GEOREFERENCE`) at the mission origin; `CesiumSunSky` (falls back to a directional light, sky atmosphere and sky light if it will not spawn); height fog; an unbound post process volume; `Cesium World Terrain` (tag `gt:tileset:cwt`, ion asset 1, with a `CesiumIonRasterOverlay` for imagery unless the Google variant); the translucent unlit `RadarFloor_<mission>` (tag `gt:floor`, mesh imported from the baked LOD0 GLB, material `M_GT_FloorGreybox`, no collision, no shadow; the coarse LOD1 GLB is also imported and merged as LOD 1 if the editor allows); greybox markers (radar cone, route spheres, start sphere, goal and relay cylinders; tags `gt:radar`, `gt:route`, `gt:start`, `gt:goal`, `gt:relay`; no collision); a `PlayerStart` at the route start (tags `gt:start`, `gt:aircraft:<id>`, `gt:mission:<id>`). World settings: world bounds checks off; default game mode set to `defaults.game_mode_class` if that class loads (it belongs to `gt-flow` and may not exist yet; otherwise a note is logged). Assets: `/Game/GroundTruth/Maps/GT_*`, `/Game/GroundTruth/Maps/Floors/<mission_id>/SM_RadarFloor_LOD0` and `..._LOD1_Source`, `/Game/GroundTruth/Maps/Materials/M_GT_FloorGreybox`, `M_GT_MarkerUnlit` and `MI_GT_Marker_*`. Expect well under 50 MB in total (HALCYON's LOD0 GLB is 8.3 MB). Check `df -h` first as always.

Floor colour: vertex colour R (floor height above ground / 100 m) lerps warm (exposed down to the ground) to cool (deep shadow). WS7 replaces the material.

## 5. How to run (the orchestrator runs these; none has been run)

Plain Python, no editor, safe any time:

```
S=/Users/jake.steinerman/Developer/projects/IITSEC-DroneProtectFOB-Unreal/Unreal/GroundTruth/Scripts
cd "$S"
python3 -B world_missions_schema.py                       # validate Config/missions.json with file hashes
python3 -B world_gen_missions.py --check                  # the file equals the generator output
python3 -B -m unittest world_test_world -v                # 51 tests, about 0.6 s (add world_test_probe: 12 more)
python3 -B world_build_map.py --all --plan                # what would be built
python3 -B world_check_alignment.py --mission synthetic_petrel --plan    # the five check points
```

In the editor. Before each run: no other UnrealEditor or UnrealBuildTool running (PLAN rule 4), `df -h`, the module built (`BUILD.md` section 6), the editor must have no unsaved changes (the script refuses otherwise). Use the FULL editor, not `UnrealEditor-Cmd` and not `-nullrhi`: tile streaming, material compilation and the traces need a renderer. Arguments go through the environment variable `GT_WORLD_ARGS` (certain), or after the script path inside the quotes (UNVERIFIED that 5.8 passes them to `sys.argv`; the scripts accept both).

```
UE="/Users/Shared/Epic Games/UE_5.8"
PROJ=/Users/jake.steinerman/Developer/projects/IITSEC-DroneProtectFOB-Unreal/Unreal/GroundTruth/GroundTruth.uproject
S=/Users/jake.steinerman/Developer/projects/IITSEC-DroneProtectFOB-Unreal/Unreal/GroundTruth/Scripts

# 1. Build the hero map (PETREL first). The credential comes from the user's own shell; nothing prints it.
GT_WORLD_ARGS="--mission synthetic_petrel" \
CESIUM_ION_TOKEN="$(cat /Users/jake.steinerman/.config/groundtruth/cesium_ion_token)" \
"$UE/Engine/Binaries/Mac/UnrealEditor.app/Contents/MacOS/UnrealEditor" "$PROJ" -unattended -nosplash -stdout -FullStdOutLogOutput \
    -ExecutePythonScript="$S/world_build_map.py"

# 2. Check alignment. Tick-driven: the script sets the PythonScriptPlugin keep-alive flag so the editor is not closed when the script returns, then
#    waits for tiles per point (up to --timeout, default 90 s each; allow up to about 10 minutes, usually far less) and quits by itself with --quit.
#    Keep the editor window in the foreground; macOS may throttle a background editor and stall the tile streaming.
GT_WORLD_ARGS="--mission synthetic_petrel --quit" CESIUM_ION_TOKEN="$(cat /Users/jake.steinerman/.config/groundtruth/cesium_ion_token)" \
"$UE/Engine/Binaries/Mac/UnrealEditor.app/Contents/MacOS/UnrealEditor" "$PROJ" -unattended -nosplash -stdout -FullStdOutLogOutput \
    -ExecutePythonScript="$S/world_check_alignment.py"
```

Other builds: `--aircraft LANTERN`, `--all`, `--variant google` (the Google picture variant, only when Jake wants to look at it), `--replace` (overwrite an existing map: builds a temporary `_Build_<mission>_<time>` map, saves it over the old one, and DELETES that temporary map), `--replace-assets` (DELETES and re-imports the script's own floor mesh assets; needed when they already exist). Without those flags the script refuses to overwrite, and there is no other deletion. `--no-hash` skips hashing the baked files. With `-ExecutePythonScript` the PythonScriptPlugin closes the editor itself on the tick after a script returns (`EditorPythonExecuter.cpp`, read in UE 5.8.3), so the synchronous build needs no `--quit` (accepted, redundant); add `--keep-open` to build to keep the editor open instead. The alignment script is latent: it sets the keep-alive flag (`unreal.EditorPythonScripting.set_keep_python_script_alive(True)`) first and clears it, or quits, when it finishes or fails; `--quit` closes the editor at the end, otherwise it stays open. The process exit code is 0 either way, so do not trust it; grep the log for `RESULT` and `DONE`.

What to expect in the log (all lines start `[GT-WORLD]`): `building synthetic_petrel -> /Game/GroundTruth/Maps/GT_Petrel`, `floor mesh imported: {...}` with the measured extents, a line per warning about any optional property that did not take (read these), then `RESULT OK build_synthetic_petrel_default (<path>)` and `DONE ALL OK`. The result file is `Unreal/GroundTruth/Saved/GroundTruth/world/build_<mission>_<variant>.json` (the `Saved` folder is gitignored): the map path and size, tag counts (floor 1, terrain 1, Google 0 or 1, radar 1, goal 1, relay 1, start 2 (marker plus PlayerStart), route = route points), the mesh axis report, the game mode result and the imagery asset id. A failure writes `build_failed.json` and logs `ERROR` lines with a traceback; send them to me.

## 6. The 5-point alignment check

Points: five asymmetric node positions of the baked floor mesh (fractions 0.50/0.50, 0.68/0.36, 0.31/0.42, 0.37/0.77, 0.82/0.71 of the grid, snapped to the mesh node lattice so mesh and raster agree exactly), computed from the baked header by `pick_points` (`--plan` prints them). The script opens the built map, moves the editor camera over each point, waits until the Cesium World Terrain reports load progress 100 for 2 s AND a downward trace actually hits it (retried once a second, up to `--timeout`, default 90 s; two probes in a row without a hit end the terrain stage with a recorded error and the floor stage still runs), and traces straight down with `SystemLibrary.line_trace_single` on the Visibility channel:

* A. Ground raster against the RENDERED terrain: the first blocking hit, accepted only if it is on the `gt:tileset:cwt` actor (the floor actor is in the ignore list), converted to ellipsoidal height by the georeference. `ground_diff_m = rendered - expected` where expected = the raster height placed through the anchor. The plan's acceptance is within 1 m at 5 points, which only means something for a native, real floor. For a synthetic floor the verdict reads `NOT APPLICABLE` and the numbers are for information (they tell how far the fictional ground sits from the real terrain).
* B. Floor raster against the PLACED floor mesh: only the floor component's collision ENABLED state is switched to QueryOnly (its responses already block everything), the terrain actor is ignored so the first blocking hit is the floor, then the state is restored (and never saved). Meaningful for synthetic floors too: it checks the anchor, scale, axes and curvature handling of the placement. Verdict PASS when all five are within the tolerance (1 m; expected differences are centimetres because the points sit on mesh nodes).
* C. Origin probe: rendered terrain height at the origin, suggested as `origin.height_m` (and `floor.anchor.height_m`, one value) so the synthetic floor's own ground at the box centre sits on the terrain. The placeholder heights (1260, 0, 1210 m) are from memory and rough; expect the first map to show the floor floating or buried by tens of metres until this suggestion is applied (send me the result file and I update the table).

Result file `alignment_<mission>.json`, plus a summary in the log. The level is left DIRTY (restored, unsaved): use one mission per run and quit afterwards. Log lines to expect: `alignment check for ...`, `check is running on editor ticks ...`, then the three summary lines and `RESULT OK|FAIL alignment_<mission>`.

The result file is written even when a stage fails: `errors` (stage, message, last traceback lines) and `diagnostics` (the first raw trace outcomes: blocking or not, which actor, the field names) are kept next to whatever was measured, so one run is enough to debug.

Method limit: traces use Cesium's physics meshes at whatever tile level has loaded; with `--timeout` too short or a background editor they can read a coarser level, which shows as a larger difference, not an error. A tileset height query (`SampleHeightMostDetailed`) would be more exact but is a C++-only API in this plugin version (not a UFUNCTION), so it is not used.

## 7. Per-mission notes

* LANTERN: synthetic canyon, 1 km box at 2 m cells, route 694 m, par placeholder 65 s. `FLIGHT.md` found 0.7 km in 47 s needs 14.9 m/s on a 14 m/s aircraft; the par here is the 69 s scripted run, not 47 s.
* PETREL: 2.4 km box at 5 m cells, route 1503 m; `FLIGHT.md` measured 58 s at cruise, so par 50 s asks for about 1.2 times cruise.
* HALCYON: 10 km box at 25 m cells (320,000-triangle LOD0), route 8001 m, start 350 m above ground (the model's default), par 49 s (measured 48.8 s). The relay trigger is 960 m (6 s at 160 m/s), not measured.

## 8. When real locations exist

Bake the real floor (`gt-radar`, `download_cwt.py` after the orchestrator's go), then change the `MISSIONS` table in `world_gen_missions.py`: folder under `RadarFloor/` instead of `synthetic/`, `origin` = the floor header's `mesh_origin`, `anchor.placement: native`, `synthetic: false`, `origin.confirmed: true`, a real route and relay site (the generator takes its route from the synthetic terrain classes today and will need a route source: a GeoJSON or hand-picked list), and `alignment_check.expected_to_match_rendered_terrain: true`. The schema already refuses a non-synthetic mission that is not confirmed and a rehosted real floor. Maps do not change.

## 9. Verified and not verified

Verified by running it (outputs in the report that accompanied this file; 48 tests after the second-run fixes): `world_missions_schema.py` (OK, 3 missions, hashes checked), `world_gen_missions.py --check` (matches), `world_test_world.py` (48 tests pass; 11 deliberate breakages each made the suite fail: yaw sign, north sign, curvature, Google physics meshes, credential scan, hash check, token field, synthetic label, expected-height formula, import-scale guard, floor collision), `--plan` of both entry scripts (needs no `unreal`). The pure geodesy matches `Tools/radar_floor/rfloor/geo.py` to 1e-9 degrees on 50 random points.

NOT verified, because nothing ran in an editor:

* Every `unreal` call. The fake module proves control flow only. Patterns taken from the old project's scripts (`fob_import.py`, `reimport_chairs.py`, read only) are the most likely to work: `new_level`, `save_map`, spawning, `SubobjectDataSubsystem` components, Interchange `AssetImportTask`, material editing, tileset and overlay properties. Newer or less certain: the Cesium globe anchor calls, `CesiumSunSky` properties and `update_sun`, `set_lod_from_static_mesh`, `get_bounding_box`, `vertex_color_import_option`, the shading model property, `register_slate_post_tick_callback` ticking under `-ExecutePythonScript`, `line_trace_multi` return shape and `HitResult` accessors, `quit_editor`, `set_level_viewport_camera_info`, argument passing through `-ExecutePythonScript`.
* That Interchange imports the GLB as UE (east, -north, up) centimetres. This follows from the old project's verified Blender-to-Unreal mapping (glTF (x, y, z) imports as UE (x, z, y) times 100) and from `RADAR_FLOOR.md` section 5 (glTF = east, up, -north), but it is derived, not seen. The build checks the imported extents against the header and refuses a wrong scale or up axis with the measured numbers; it cannot see an east-west mirror, which the alignment check's asymmetric points can.
* That vertex colours import, that the LOD merge works, that the translucent unlit material looks right, and that Cesium physics meshes are hit by a Visibility trace in the editor world.
* Streaming and imagery at any mission location (Bing or Sentinel-2 coverage and quality at Milford, Zion, Yosemite), whether Cesium World Terrain covers Milford at the quality `LOCATIONS.md` quotes, and tile load times (the relay pre-warm distances are untested guesses).
* The Google variant. It has never been opened.
* Windows. The scripts use only portable Python, but nothing was run there.

## 10. Needs

* The orchestrator to run section 5 (PETREL first) and send me the log, `build_*.json` and `alignment_*.json`; I then fix API mistakes and set the placeholder heights.
* `gt-flow`: confirm the game mode class path for `defaults.game_mode_class` (currently `/Script/GroundTruth.GTGreyboxGameMode`, a guess), and read the frame contract and the row-order heads-up in section 2.
* WS1 (through the orchestrator), only if the run shows a need: nothing is requested now. Optional later: `GameDefaultMap` and `EditorStartupMap` in `DefaultEngine.ini` once `GT_Petrel` exists. Separate observation: `Config/DefaultEngine.ini` carries an `AndroidFileServerRuntimeSettings` block with `bAllowNetworkConnection=True` and a `SecurityToken` value copied from the old project; it is not the ion credential and not mine, but WS1 may want to drop it.

## 11. First editor run (orchestrator, 2026-11-09) and what changed

* Build, PETREL: `RESULT OK`, `DONE ALL OK`. Imported floor extents 240025 x 240041 x 88754 cm against 240000 x 240000 x about 88773 expected, which supports the derived axis and scale mapping (up is Z, centimetres; the extra 25 to 41 cm are the node-grid inscribing). It does not show an east-west mirror; the alignment check does.
* Alignment: the editor exited 0.3 s after the script started. Cause (read in the engine source and visible in the log as `Cmd: QUIT_EDITOR` at the next tick): `FExecuterTickable` in `EditorPythonExecuter.cpp` requests `QUIT_EDITOR` on the tick after a script returns unless `UEditorPythonScriptingLibrary::GetKeepPythonScriptAlive()` is true. Fix: `world_common.keep_python_alive(True)` first thing in `world_check_alignment.py`, cleared by `quit_editor()` or on failure. The map load in the log shows the first generator step did run. Whether tile streaming, the traces and the rest of the coroutine work is still untested.
* `LogJson: Error: Json Value of type 'Object' used as a 'String'` (twice, once per GLB): the GLB's `asset.extras` holds a nested object (`mesh_origin`), and Interchange's glTF reader seems to expect string values there. It is written by `Tools/radar_floor` (gt-radar's file), is logged right before the import completes and did not stop the import, and the extras carry nothing the map needs. Treated as harmless noise; the fix, if wanted, is flattening `asset.extras` in the GLB writer (not mine). The two `Possible LOD pattern mismatch` and `no materials assigned` import warnings are also expected: the mesh names do not follow `LODxx_Name` (LOD 1 is merged by the script) and the material is assigned by the script.
* `CesiumSunSky` `georeference` is deprecated: no longer set (the sun sky finds the default georeference).
* The log showed Nanite enabled on `SM_RadarFloor_LOD0` despite the pipeline flag (`Invalid material ... Nanite static mesh`, and a MapCheck warning about the Nanite usage flag on the floor material). The script now turns Nanite off explicitly on both imported meshes and after the LOD merge, and records `nanite_enabled` in the build result. The existing `GT_Petrel` map and meshes need `--replace --replace-assets` once to pick this up (those flags delete and re-import the script's own assets and its temporary map).
* A PIE warning said the PlayerStart's static capsule could not attach to the movable floor component. The PlayerStart root is now movable. Until rebuilt, the PlayerStart is not attached at runtime; it happens to sit where intended only because the anchor height equals the origin height.
* The game mode warning stays until gt-flow's class exists.

### Second run (alignment, 2026-11-09 16:00) and the API audit

* Result: the keep-alive fix worked; the editor stayed up and the first terrain trace executed (a `DeprecationWarning` shows `TraceTypeQuery.TRACE_TYPE_QUERY1` is deprecated in favour of `TraceTypeQuery.ECC_VISIBILITY`), then `unreal.CollisionResponse.ECR_BLOCK` raised `AttributeError`. `CollisionResponse` is a struct; the enum is `CollisionResponseType` (`UENUM(meta=(ScriptName="CollisionResponseType"))` in `EngineTypes.h`). The collision-response switching is gone entirely (see below), so that name is no longer used.
* No Python stub exists: `Unreal/GroundTruth/Intermediate/PythonStub/unreal.py` is not there (nor in any project folder; stubs are only written when the PythonScriptPlugin `bDeveloperMode` setting is on). I therefore audited against the 5.8.3 engine headers and the PythonScriptPlugin source (`PyGenUtil.cpp` naming and export rules, `PyWrapperStruct.cpp`, `PyWrapperEnum.cpp`, `EditorPythonExecuter.cpp`), plus the two editor logs, which show that the whole build path ran without a Python error or an optional-property warning (the only warnings were the game mode class and the deprecated sun-sky `georeference`, both handled).
* Mismatches found and fixed in `world_check_alignment.py`: (1) `CollisionResponse.ECR_BLOCK` (above); (2) the HitResult accessors: `FHitResult` exports no properties to Python (its `UPROPERTY()`s have no Blueprint flags); only `to_dict()` and `to_tuple()` exist, built from `GameplayStatics.BreakHitResult` (keys `blocking_hit`, `impact_point`, `hit_actor`, ...), so hits are read with `to_dict()`; (3) `get_load_progress()` would not exist: `PyGenUtil.IsScriptExposedFunction` skips BlueprintGetter functions, so `LoadProgress` is read as the property `load_progress`; (4) `line_trace_multi` returns hits only up to the first blocking one, so a floor above the terrain would hide it: now `line_trace_single` with the other actor in `actors_to_ignore`; (5) the deprecated `TRACE_TYPE_QUERY1` replaced by `ECC_VISIBILITY` (with a by-profile fallback if the enum entry is ever missing: the header marks every `TraceTypeQuery` entry `UMETA(Hidden)`, which the plugin does not export, yet the runtime still offered `ECC_VISIBILITY`); (6) the collision-response calls (`set_collision_response_to_channel`) are not needed, since a static mesh component already blocks all channels and only `set_collision_enabled` is toggled.
* Verified by header, name by name: `CollisionEnabled.NO_COLLISION/QUERY_ONLY` (namespace `ECollisionEnabled::Type`), `CollisionChannel.ECC_VISIBILITY`, `DrawDebugTrace.NONE`, `AttachmentRule.KEEP_RELATIVE`, `PrimitiveComponent.set/get_collision_enabled`, `SystemLibrary.line_trace_single` (param order: world, start, end, trace_channel, trace_complex, actors_to_ignore, draw_debug_type, ignore_self), `SystemLibrary.quit_editor`, `Actor.set_actor_relative_location/rotation(vec, sweep, teleport)`, `Actor.attach_to_actor(parent, socket, loc_rule, rot_rule, scale_rule, weld)`, `GameplayStatics` lookups, `CesiumGeoreference.transform_*` (BlueprintPure), `UnrealEditorSubsystem.set_level_viewport_camera_info(location, rotation)`, `LevelEditorSubsystem.new_level/load_level`, `EditorPythonScripting.set_keep_python_script_alive`, `Rotator(roll, pitch, yaw)` (MakeRotator order).
* Tests: the fake `unreal` now has STRICT enums (an unknown entry raises like the real one did) with each table tagged as run-verified or header-verified, a test that scans the scripts for every `unreal.<Enum>.<ENTRY>` and fails on any name not in the table, a test that the old bad names are gone, and the alignment flow tests use `line_trace_single`, `to_dict()` hits, and the ignore lists.
* Still untested in an editor: whether the first blocking hit lands on the tile physics mesh, tile load readiness through `load_progress`, `to_dict()` key names on a real HitResult (the result file records them in `diagnostics`), and the floor mesh trace.

## 12. Terrain height probe: does the raster match what Cesium renders?

Why: in the editor with `-unattended` the Cesium tiles never streamed (load progress 0% for 90 s), while in a standalone game run (`-game`) they streamed within seconds (gt-splat's spike director, which samples terrain height with `ACesium3DTileset::SampleHeightMostDetailed`). So the check that needs real tiles runs in game mode, as C++. First question it answers: gt-radar's Milford raster (`Content/GroundTruthData/RadarFloor/real/milford_cwt_8km_10m.fobhgt`, WGS84 ellipsoidal, row 0 north) looks wrong (190 to 260 m "rough land" where the sound should be, 1.4 percent of cells under 5 m).

Files (new, mine): `Source/GroundTruth/World/GTHeightProbeActor.{h,cpp}`, `GTHeightProbeSubsystem.{h,cpp}`, `Scripts/world_make_probe_points.py`, `Scripts/world_run_height_probe.sh`, `Scripts/world_test_probe.py`. No `Build.cs` change is needed (Core, Engine, Json, CesiumRuntime are already dependencies; the raster reader is `Radar/GTHeightGridIO` in the same module). The editor target must be BUILT once after these sources were added (BUILD.md section 6); the run script refuses to start while the module binary is older than the World sources.

What the probe does: with `-GTHeightProbe=<points.json>` a world subsystem spawns `AGTHeightProbeActor`, which reads the points (`{"points":[{"id","lon","lat"}]}` or a bare array, 1 to 2000), optionally a FOBHGT1 raster (`-GTHeightProbeRaster=`), puts the default georeference at the mean point, spawns Cesium World Terrain (ion asset 1, own token field untouched so it uses the in-memory server credential from `GroundTruth.cpp`; the actor never reads or logs it), requests ONE `SampleHeightMostDetailed` for all points (the callback fires when the needed tiles are in: that is the "tiles ready" wait), writes the results JSON (per point: `sampled`, `sampled_height_m`, and `raster_m` and `diff_m` when a raster is given; plus a summary with mean and maximum absolute difference), then quits with exit code 0 (all sampled) or 3. It logs `GTHEIGHTPROBE` lines (progress every 5 s with the tile load progress; load failures as type and HTTP status only, never messages, which can contain URLs). Other flags: `-GTHeightProbeOut=`, `-GTHeightProbeTimeout=<s>` (default 180), `-GTHeightProbeKeepOpen`.

Run (orchestrator; nothing running in Unreal, no builds in progress; the script checks both):

```
S=/Users/jake.steinerman/Developer/projects/IITSEC-DroneProtectFOB-Unreal/Unreal/GroundTruth/Scripts
"$S/world_run_height_probe.sh"                              # default: Milford point list and Milford raster
GT_PROBE_DRY=1 GT_PROBE_SKIP_BUILD_CHECK=1 "$S/world_run_height_probe.sh"      # print the command only
"$S/world_run_height_probe.sh" my_points.json other.fobhgt -GTHeightProbeKeepOpen
```

It makes the point list (about 88 points: an 8 x 8 grid across the 8 km box, the airport 167.9236/-44.6733, the sound corridor points (167.89, -44.655) and (167.86, -44.635), Mitre Peak 167.8564/-44.6725, and 20 points equally spaced along the PETREL route of `Tools/radar_floor/missions/real_petrel_milford.json`), launches the game (640 x 360 window, `/Engine/Maps/Entry`), reads the token from `CESIUM_ION_TOKEN` or Jake's file into the process environment only, prints the `GTHEIGHTPROBE` log lines and runs the summariser. The summariser (`world_make_probe_points.py summarize --results <json> --raster <fobhgt>`) prints mean, RMS, maximum, median and the worst 10 points, then re-samples the raster under these hypotheses and says which, if any, explains the differences: north-south mirror, east-west mirror, both (180 degrees), a per-tile north-south or east-west flip inside each level-14 terrain tile (0.010986 degrees: the quantized-mesh rows inside a tile run south-first, which is where a downloader slip would repeat every tile), and a best horizontal shift up to 300 m. It also notes a constant offset (vertical datum).

Verified: 12 plain-Python tests (`python3 -B -m unittest world_test_probe`) cover the point list on the real raster and mission, equal route spacing, and the summariser on fabricated results whose difference to the raster is a known mirror, per-tile flip, 60 m shift, or 30 m offset. The two `.cpp` files and their headers pass `clang -fsyntax-only` with the module's own UBT flags (rc 0; a deliberate wrong member name returned rc 1). NOT verified: that the C++ builds under UBT (UHT and link were not run; the `.generated.h` files were stand-ins), that it runs, that `-game` streams in this setup, the real JSON key names written by the C++ (the summariser and the C++ were written against each other on paper; a test feeds the summariser a document of the documented shape), and the `GetDefaultGeoreference` plus `SampleHeightMostDetailed` behaviour with no camera (gt-splat's run is the evidence that it works). Read-only observation from the raster alone, not a conclusion: at the named points it holds 13.9 m (airport), 201 m and 1282 m (the two sound corridor points) and 1236 m (Mitre Peak); mirroring the lookup north-south, east-west or both does not give water values (about 0 to 5 m) at the corridor points, so a plain global mirror is unlikely to be the whole story. The probe will say.

## 13. The real Milford mission (`real_petrel_milford`, status `real_first_pass`)

Context: the height probe (section 12) ran in a standalone game, 2.1 s, 88 of 88 points sampled, and showed the Milford raster MATCHES what Cesium renders: Cesium minus raster mean -0.30 m, RMS 1.69 m, median 0.00 m, max 8.64 m (a steep point at the raster's north edge); the mirror, per-tile flip and shift hypotheses were all much worse. So the roughly 200 m values in the sound corridor are what the rendered terrain really has, and there is no decoding bug.

What `Config/missions.json` now holds for it (generated by `world_gen_missions.py`, `REAL_MISSIONS` table; the three synthetic missions are unchanged):

| Field | Value and source |
|---|---|
| ids | `mission_id` `real_petrel_milford`, aircraft PETREL, `synthetic` false, status `real_first_pass`, map `/Game/GroundTruth/Maps/GT_Petrel_Milford` (Google variant `..._Google`), leaderboard `gt-petrel-milford-first-pass` |
| label | "REAL TERRAIN, FICTIONAL MISSION ... radar, floor, route and aircraft behaviour are fictional and ILLUSTRATIVE". The validator requires FICTIONAL and ILLUSTRATIVE on a real mission |
| floor | `Content/GroundTruthData/RadarFloor/real/real_petrel_milford/` files and content hash `43e16d6e...` from gt-radar's header; 2.4 km box, 5 m floor cells, 10 m mesh; NATIVE placement: `anchor` = `header_mesh_origin` (-44.676917, 167.909081, 103.36 m), no rehosting, so raster heights, rendered terrain and the world share one datum |
| origin | lat/lon = the header origin (box centre), `height_m` 103.8, `confirmed` false: Milford is Jake's first choice (LOCATIONS.md decision f, partly made) but the location review is not finished. The validator now allows an unconfirmed REAL mission only with status `real_first_pass` or `candidate`, and `chosen` needs `confirmed` true |
| origin height, derivation | raster ground at the origin 103.36 m, plus the median (rendered minus raster) over the 39 probe points within 2.5 km of the origin, +0.47 m, = 103.83 m, written 103.8 (probe results `Saved/GroundTruth/height_probe_20261109-163708.json`). The origin is on a slope and was not itself a probe point. It only sets the georeference frame: the floor mesh and all heights use the baked absolute heights. A test checks the number against the raster and the recorded correction |
| route, start, goal, relay | route = gt-radar's `polyline_lonlat` (124 points at 10 m, 1221 m) converted to ENU about the header origin; start (-181.6, -669.9) heading 77.3 deg, 40 m above ground (the greybox lowers it if it would begin exposed); goal and relay (525.1, -690.0) on the flat shore pad, goal radius 40 m (placeholder); ground heights sampled from the ground raster and checked against gt-radar's `mission_points` to 0.2 m by a test |
| radar | from the header: ENU (79.9, 740.0), antenna 12 m, ground 241.5 m, range 2200 m (metadata) |
| par, prewarm | par 49 s (route length over the 25 m/s cruise is 48.8 s; PETREL's scripted runs in `FLIGHT.md` took 46 to 58 s), relay prewarm 150 m (6 s at cruise, NOT measured). Both placeholders |
| attribution | top-level `attribution` string = the header's credit text ("Cesium ion. Data available from the U.S. Geological Survey, ... Land Information New Zealand, ... Geoscience Australia"), which gt-flow's loader carries as `Mission.Attribution`; it must stay on screen wherever this terrain or floor is shown (WS12). `terrain_source` records asset 1, level 14, the raster, its SHA-256 and the probe result |
| picture | Cesium World Terrain plus Bing Maps Aerial imagery (asset 2); Google off. Bing coverage and quality at Milford remain unseen |
| alignment_check | `expected_to_match_rendered_terrain` true, tolerance 3 m (the plan's 1 m is tighter than the 1.7 m RMS the probe found between two terrain levels) |

Schema and validator changes: `status` gained `real_first_pass`; optional `attribution` and `terrain_source`; `aircraft_id` is unique per synthetic or real class (one synthetic and one real PETREL may coexist: the greybox prefers the real one); a real mission needs an attribution, a `terrain_source`, FICTIONAL and ILLUSTRATIVE in its label, native placement and a non-placeholder status. The route markers on a map are capped at 40 (evenly spaced, both ends kept), so the 124-point route does not spawn 124 actors.

### Build the map (editor, no `--replace` flags: a new map name needs no deletion)

Preconditions as in section 5: no other UnrealEditor or build running, `df -h`, the module built (now including `GTGreyboxGameMode`, so the game mode warning of the first build disappears), no unsaved editor changes.

```
UE="/Users/Shared/Epic Games/UE_5.8"
PROJ=/Users/jake.steinerman/Developer/projects/IITSEC-DroneProtectFOB-Unreal/Unreal/GroundTruth/GroundTruth.uproject
S=/Users/jake.steinerman/Developer/projects/IITSEC-DroneProtectFOB-Unreal/Unreal/GroundTruth/Scripts
python3 -B "$S/world_build_map.py" --mission real_petrel_milford --plan       # what will be built (no editor)
GT_WORLD_ARGS="--mission real_petrel_milford" CESIUM_ION_TOKEN="$(cat /Users/jake.steinerman/.config/groundtruth/cesium_ion_token)" \
"$UE/Engine/Binaries/Mac/UnrealEditor.app/Contents/MacOS/UnrealEditor" "$PROJ" -unattended -nosplash -stdout -FullStdOutLogOutput \
    -ExecutePythonScript="$S/world_build_map.py"
```

Expect `[GT-WORLD] RESULT OK build_real_petrel_milford_default` and `DONE ALL OK`, `Saved/GroundTruth/world/build_real_petrel_milford_default.json` (tag counts: floor 1, terrain 1, Google 0, radar 1, goal 1, relay 1, start 2, route 40), new assets `Content/GroundTruth/Maps/GT_Petrel_Milford.umap` and `.../Floors/real_petrel_milford/SM_RadarFloor_LOD0` and `..._LOD1_Source`. The floor material and the marker materials already exist from the first build and are reused. The editor closes by itself after the script. Do NOT use `--aircraft PETREL` for this: it selects every PETREL mission and would build the synthetic map too (which then needs `--replace`).

### Launch the flow game on it

```
S=/Users/jake.steinerman/Developer/projects/IITSEC-DroneProtectFOB-Unreal/Unreal/GroundTruth/Scripts
"$S/world_run_flow.sh"                         # GT_Petrel_Milford, mission real_petrel_milford, 1920x1080 windowed
GT_FLOW_DRY=1 "$S/world_run_flow.sh"           # print the command only
GT_FLOW_EXEC="gt.Flow.WallAutoSeconds 5" "$S/world_run_flow.sh"
"$S/world_run_flow.sh" GT_Petrel               # the synthetic PETREL map, pinned to synthetic_petrel
```

It runs `UnrealEditor GroundTruth.uproject "/Game/GroundTruth/Maps/GT_Petrel_Milford?game=/Script/GroundTruth.GTGreyboxGameMode" -game -windowed -ResX=1920 -ResY=1080 -log -abslog=<Saved/Logs/GTFlow-stamp.log> -NoVSync -ExecCmds="gt.Mission real_petrel_milford"`, with the token read from `CESIUM_ION_TOKEN` or Jake's file into the process environment only. It refuses to start (exit 2) while an UnrealEditor, UnrealBuildTool or dotnet build is running, when the map file does not exist, when the module binary is older than the C++ sources, or when `Config/missions.json` does not validate. The pin matters: without it the greybox prefers the first REAL mission for an aircraft, which on `GT_Petrel` would put the real floor on the synthetic map. After the run it prints the `Greybox:`, `GTFlow`, `LogGroundTruth` and `LogCesium` warning and error lines. Controls are in `GREYBOX.md`.

Unverified: all of the above in an editor and in `-game` (nothing was run); the floor mesh import of the new GLBs (the Interchange extras warning is expected unless gt-radar flattened them); that the Milford GLB extents pass the build's axis check (they should: same writer, 2400 m box, floor 3 to 926 m); Bing imagery at Milford; the greybox's behaviour on the real data (start height lowering, the route in a masked stretch from 0 to 60 m); that `?game=` plus the `gt.Mission` command-line pin reach the pawn before it loads (`GREYBOX.md` documents both separately); and `world_check_alignment.py` against the real map, which streams only in game mode (the editor did not stream), so its ground check is not usable until that script runs as a game-mode probe like section 12.

## 14. Radar revision 2 (`real_petrel_milford_r2`) replaces the first Milford mission

gt-radar moved only the radar (-44.666569, 167.908827, 24 m mast; ENU about (-20.1, 1150.0) from the mesh origin) because gt-flow found the first mission unwinnable (the stock PETREL locks after 5.3 s). The box, route, start, goal, relay and mesh origin are identical, so r2 shares the origin, its probe-derived height (103.8 m, section 13) and the attribution. Baked files: `Content/GroundTruthData/RadarFloor/real/real_petrel_milford_r2/`, content hash `a4593a09e026...`.

`Config/missions.json` now lists, in this order: the three synthetic missions, `real_petrel_milford_r2`, then `real_petrel_milford`. Order matters because gt-flow's loader flies the FIRST non-synthetic mission for an aircraft, so PETREL now flies r2 (a test mirrors that rule on the file). r2: status `real_first_pass`, `origin.confirmed` false, map `/Game/GroundTruth/Maps/GT_Petrel_Milford_R2` (Google variant `..._R2_Google`), leaderboard `gt-petrel-milford-r2-first-pass`; the first mission stays for comparison, renamed "superseded", with a `revision_note` on both (new optional schema field). The validator now allows several real missions per aircraft (revisions) and still allows one synthetic mission per aircraft. A test checks that r2 differs from the first mission only in the radar, the floor hash, the ids and the notes.

Build the new map (new name, so no `--replace` flags and no deletion; the editor closes itself afterwards):

```
UE="/Users/Shared/Epic Games/UE_5.8"
PROJ=/Users/jake.steinerman/Developer/projects/IITSEC-DroneProtectFOB-Unreal/Unreal/GroundTruth/GroundTruth.uproject
S=/Users/jake.steinerman/Developer/projects/IITSEC-DroneProtectFOB-Unreal/Unreal/GroundTruth/Scripts
GT_WORLD_ARGS="--mission real_petrel_milford_r2" CESIUM_ION_TOKEN="$(cat /Users/jake.steinerman/.config/groundtruth/cesium_ion_token)" \
"$UE/Engine/Binaries/Mac/UnrealEditor.app/Contents/MacOS/UnrealEditor" "$PROJ" -unattended -nosplash -stdout -FullStdOutLogOutput \
    -ExecutePythonScript="$S/world_build_map.py"
```

Expect `RESULT OK build_real_petrel_milford_r2_default`, tag counts floor 1, terrain 1, Google 0, radar 1, goal 1, relay 1, start 2, route 40, and the floor assets under `/Game/GroundTruth/Maps/Floors/real_petrel_milford_r2/`. Launch with `Scripts/world_run_flow.sh`, which now defaults to `GT_Petrel_Milford_R2` and pins `gt.Mission real_petrel_milford_r2` (`world_run_flow.sh GT_Petrel_Milford` still opens revision 1, pinned to its own mission). Unverified: everything in an editor; whether the new floor GLB imports like the first one.

### r2 tuning in mission data (2026-11-09, orchestrator's decision from gt-flow's study, `GREYBOX.md` sections 12 to 14)

`real_petrel_milford_r2` was not winnable at the 3.0 s lock (the forced gap and the unavoidable stretch form one contiguous squeeze of 75 to 100 m, 3.0 to 4.0 s at cruise). Fixed in data, no code: r2 now has `"lock": {"seconds": 5.0, "decay_per_second": 0.5}` (a new optional mission object the schema validates: seconds above 0 and at most 30, decay 0 to 10; gt-flow's loader already reads it) and `start.agl_m` 24 (was 40), so with no stick the aircraft holds about 24 m and is hidden through the corridor by about 4.8 m. Study numbers recorded in r2's `revision_note`: the clean line peaks at 3.78 s of the 5.0 s lock (margin 1.2 s); a seeded wandering pilot completes 11 of 12 runs at 5.0 s; with the old 3.0 s lock 0 to 3 of 12 complete at any start height. Cost: the storyboard's "three seconds" copy becomes five (the UI reads the live lock seconds). The first mission (`real_petrel_milford`) and the synthetic ones are unchanged and have no `lock`. The generator takes both from the r2 spec (`lock`, `start_agl_m`, `start_agl_note`); r2 needs a map rebuild only for the start marker height (the greybox reads `missions.json` at run time).

## 15. The two locked real missions: real_petrel_snake and real_lantern_zion (gt-world, 2026-11-09)

What changed, in short: `Config/missions.json` now lists `real_petrel_snake` (PETREL, Hells Canyon, Snake River) and `real_lantern_zion` (LANTERN, slot canyon near the Zion Narrows) first, then the synthetic ones, `real_petrel_milford_r2`, `real_petrel_milford` and `real_petrel_hells`. The last three are `hidden: true` (superseded; kept in the file and in the repo). Both new maps are built and were flown end to end by the autopilot in a standalone game with screenshots. Everything stays illustrative: the radar, floor, route and aircraft are fictional; Google 3D Tiles are not used (the maps contain only Cesium World Terrain plus Bing aerial imagery).

### 15.1 What is in `missions.json` for them (generated by `world_gen_missions.py`, `LOCKED_MISSIONS`)

| | real_petrel_snake | real_lantern_zion |
|---|---|---|
| Aircraft, map | PETREL, `/Game/GroundTruth/Maps/GT_Petrel_Snake` | LANTERN, `/Game/GroundTruth/Maps/GT_Lantern_Zion` |
| Floor and corridor | `Content/GroundTruthData/RadarFloor/real/real_petrel_snake/`, floor header hash from gt-radar, `floor.corridor_file` `real_petrel_snake_corridor.json` | `.../real_lantern_zion/`, `real_lantern_zion_corridor.json` |
| Origin (Cesium georeference) and floor anchor | native placement: the floor header's `mesh_origin`, 45.2891 N, 116.664864 W, 719.54 m; `origin.confirmed` false | native: 37.297463 N, 112.932416 W, 1858.06 m; `origin.confirmed` false |
| Terrain | Cesium World Terrain, ion asset 1 (`terrain_source`, level 15, raster `snake_cwt_5000m_5m.fobhgt` with its SHA-256); imagery Bing aerial (asset 2) | asset 1, level 15, `zion_narrows_cwt_4000m_5m.fobhgt` |
| Route | 1250 m, 126 points, flying south; par 50.0 s | 605 m, 122 points; par 50.4 s |
| Start height | `start.agl_m` 22 | `start.agl_m` 9 |
| Lock | `lock {seconds 4.0, decay_per_second 0.5}` (gt-radar's proposal, `lock_proposal` in the floor header) | same numbers |
| Relay | route end at river level (no flat dry land; gt-radar's note is kept), prewarm 150 m (6 s at 25 m/s, not measured) | route end in the slot, prewarm 72 m (6 s at 12 m/s, not measured), goal radius 25 m |
| Corridor level | `floor.corridor_level_agl_m` 20 (flight level the width is read at) | 9 |
| Names | `display_name` "Hells Canyon" | `display_name` "Zion slot canyon" |

Honest notes: the Zion mission is NOT the Virgin River Narrows but a tributary slot canyon near it (RADAR_FLOOR.md 17.3); the radar `max_range_m` is absent for both (gt-radar chose none and nothing is invented), so any screen that prints "radar range" shows 0.0 km (the Brief does today; UI owner); the placeholder relay compound sits on the river (Snake) and on a sloping ledge (Zion).

Schema additions (all optional, validated, tested): mission `hidden` (only `true`), `hidden_note` (required with it), `display_name`; `floor.corridor_file` (a plain `.json` name) and `floor.corridor_level_agl_m` (they go together; the checker verifies the file exists, matches the header's `files.corridor` and its SHA-256, is `groundtruth.corridor/1` for this mission and has that level); `radar.max_range_m` may be absent; `terrain_source.verified_against_rendered_terrain` carries the probe numbers (15.5). The generator's real-mission builder was generalised (lock, start height, par, notes from the spec or the gt-radar header); the two Milford entries are unchanged except for `hidden`.

### 15.2 Hidden missions and mission choice (C++, `Greybox/GTGreyboxMission.h`)

* `GTListGreyboxMissions(text, out, error, bIncludeHidden = false)` leaves a `hidden` mission out, so the Choose screen and the aircraft cards never see it. `FGTMissionListing::bHidden` is set when hidden ones are included.
* `GTChooseMissionIdForAircraft(list, aircraft, bPreferReal)`: prefer real is the first real mission in file order (now `real_petrel_snake` and `real_lantern_zion`); prefer synthetic is now the first SYNTHETIC mission (it used to be "the first in the file", which would now be a real one). `gt.Flow.PreferSynthetic` therefore still gives the synthetic missions.
* `GTLoadGreyboxMission` with an exact `mission_id` still loads a hidden mission (the old Milford maps and Hells run by id).
* Python: `world_build_map.py --all` and `--aircraft` skip hidden missions; `--mission <id>` can still name one.

### 15.3 The corridor glue (it was missing)

`GTLoadCorridorBlock` only read an inline `corridor` block that no mission had; gt-radar's `<id>_corridor.json` (`groundtruth.corridor/1`: parallel station arrays and one entry per flight level) was never loaded, so no real mission had wall cues. Added `GTLoadCorridorFile`: it takes the level whose `agl_m` is nearest `floor.corridor_level_agl_m` (default the start height) and builds the existing `FGTCorridor` from the stations' own `east_m/north_m` and that level's `half_*` and `wall_*` arrays (a null radius stays 0; an open side has wall height 0 so it never blocks), plus the file's `assist` block. `GTLoadGreyboxMission` calls it when the mission has no inline block and `floor.corridor_file` is set; a missing, unparsable or inconsistent file leaves the mission loadable with `bHasCorridor` false and a `CorridorError`; the pawn logs `corridor loaded ... from <file>` or a warning with the reason. `Run.SetCorridor` was already wired, so cues, close-and-hidden, soft assist and bounce, the track flags and the capability log work as before. The game log of both runs shows `Greybox: corridor loaded for ... 1250 m long, width read at 20 m above ground; wall cues and assist are on` (Snake) and `605 m long, width read at 9 m` (Zion).

One width per station is a simplification: the flight model has a single half width, so the height-dependent half widths of the file (20/40/80 m or 3/9/20 m) are reduced to the level nearest the flight height. The Snake's walls are far (smallest half width 70 m at 20 m), so the PETREL assist's authority there is 0 (width over 150 m); Zion's half widths at 9 m are 8 m and up.

Also added: command-line forms of the settings that `-ExecCmds` cannot reach (they run after the first `BeginPlay`, while the settings are read once at start): `-GTMission=<id>`, `-GTFinished=<AIRCRAFT>`, `-GTAutopilotHug=<m>`, `-GTAutopilotSpeed=<fraction>` (`Greybox/GTGreyboxSettings.cpp`). Without `-GTFinished` the flow offers PETREL only, so a LANTERN run would have loaded PETREL.

### 15.4 Scripts

* `Scripts/world_run_flow.sh [mission_id | map_name] [extra args]`: a mission id or a map name from `missions.json` selects the map, the mission pin and the aircraft; the default is `real_petrel_snake`. `GT_FLOW_AUTO=1` adds `-GTFlowShots -GTFlowAutopilot -GTFlowQuit` and, for a mission with a lock block, `-GTAutopilotHug=<start height>` and `-GTAutopilotSpeed=1.0` (the scripted pilot that wins it hidden, see 15.6); `GT_FLOW_HUG=<m>` overrides the height (a higher pilot is seen by the radar). Hidden missions run by id (`world_run_flow.sh real_petrel_milford_r2`). Do not edit this script while it is running: bash reads it incrementally (it broke one run).
* `Scripts/world_run_height_probe.sh` with `GT_PROBE_MISSION=<id>`: the point list is the mission's start, goal, relay, radar, a 6 x 6 grid and 20 route points (`world_make_probe_points.py make --mission-id`), compared with the mission's own ground raster; the results file name carries the id.
* Build a map: `GT_WORLD_ARGS="--mission real_petrel_snake" ... world_build_map.py` as in 13 (a new map name, no `--replace`, nothing deleted). Both builds returned `RESULT OK`, tag counts floor 1, terrain 1, Google 0, radar 1, goal 1, relay 1, start 2, route 40; imported floor extents 160028 x 160037 cm (expected 160000) and 90029 x 90031 cm (expected 90000); Nanite off; no Interchange extras warning.

### 15.5 Height probe at the real missions (standalone game, `-GTHeightProbe`, 60 of 60 points each, 0.9 s)

| Cesium minus baked ground raster | mean | RMS | max | start | goal and relay | radar |
|---|---|---|---|---|---|---|
| real_petrel_snake | -0.03 m | 0.39 m | 1.50 m | -0.05 m | -0.28 m | +0.05 m |
| real_lantern_zion | -0.29 m | 0.85 m | 2.46 m | +0.32 m | -0.76 m | +0.15 m |

No mirror, flip or shift hypothesis helps (best shift 0 m east and north in both). So the raster the flight uses is what Cesium renders, to about a metre, including in the slot. (The Zion raster is the baked 2.5 m ground, itself resampled from the 5 m CWT raster: the slot is a V in the data, so this says the floor and the ground agree with the rendered mesh, not that the real slot is that shape.) Files: `Saved/GroundTruth/height_probe_real_petrel_snake_20261109-210717.json`, `..._real_lantern_zion_20261109-210728.json`.

### 15.6 Headless study (Test_RealMissions.cpp, scripted route follower, corridor attached)

Snake: hug 20 m at 1.0x, 1.5x: COMPLETE (48.4 s, 33.0 s), exposed 0 s, no wall or ground contact, closest wall 38 to 39 m; hug 22 and 25 m complete (25 m is seen 0.8 s at cruise, peak lock 0.43 of 4.0 s); hug 30 m is LOCKED after 4.0 s. Zion (multirotor speed fractions are of its 14 m/s maximum): hug 9 m at 0.8x and 1.0x COMPLETE (65.8 s, 42.8 s), exposed 0 s, no contact, closest wall 6.6 m, one near miss at 1.0x; hug 12 m is seen 2.2 s and completes; hug 15 m and above is LOCKED. So the lock proposals are winnable by a sensible line and punish a high one, as gt-radar designed. These are my scripted pilots, not people.

### 15.7 The autopilot runs in a standalone game (`-GTFlowShots -GTFlowAutopilot -GTFlowQuit`, 1920x1080)

All pictures under `Unreal/GroundTruth/Saved/GroundTruth/FlowShots/` (`manifest.json` in each, `completed` true, 11 pictures):

| Folder | Mission and autopilot | Result |
|---|---|---|
| `20261109-210538` | real_petrel_snake, hug 22 m at 1.0x (the script default) | Fly to Scan to Debrief, hidden throughout |
| `20261109-210050` | real_petrel_snake, hug 20 m at 1.5x (before the command-line flags existed) | Fly to Scan, 33 s, seen 0.0 s |
| `20261109-210747` | real_petrel_snake, hug 26 m | seen 3.7 s in three red stretches, still completes (48 s); the Debrief draws the red segments |
| `20261109-210406` | real_lantern_zion, hug 9 m at 1.0x | Fly to Scan, 42 s, seen 0.0 s, closest call +1 m |
| `20261109-210214` | real_petrel_snake from an interrupted launch (script edited while running); a valid but redundant run | |

What the pictures show (I looked at the Wall, Drop, Brief, Brief lens, Fly, mid-flight, Scan and Debrief pictures of the first Snake run `210050`, the Brief, Fly, mid-flight, Scan and Debrief pictures of the Zion run, the mid-flight picture of `210538` and the Debrief of `210747`; the other pictures exist but I did not open them): tiles stream (Cesium World Terrain with Bing imagery, 48 tiles loaded in the Drop, a river gorge in the Snake flight picture, white-grey slot walls in Zion; no tile pop-in or void inside the corridor seen), the HUD margin reads HIDDEN BY TERRAIN with positive numbers (+140 m at the Snake start, +5 to +15 m in the slot), the Debrief track is cyan where hidden and red where seen, the Scan shows the placeholder compound at the goal, and the flow returned to the Wall and quit by itself each time. NOT seen or NOT verified: a clear picture of the translucent radar floor lying on the terrain (the HUD margin and the probe are the evidence, the floor itself is a faint translucent sheet in the Fly pictures); a black arc along the bottom of the Zion Fly picture (probably the aircraft or its shadow, not identified); the Drop picture at the 1.5 s settle shows a patch of terrain in a white-blue void (the globe has not loaded at that moment; the picture is taken early); the yellow `[VSM] Non-Nanite Marking Job Queue overflow` developer message on screen in some pictures (an engine warning for many non-Nanite meshes in the shadow map, to be switched off in the shipped build); Brief title cut to "RIVER GORGE WITH A GENTLE..." and "SLOT CANYON WITH WALLS..." (the Brief screen uses the long terrain text, not `display_name`; UI owner); the radar range reads 0.0 km. Not run: the Google variant, Windows, a person flying, `-GTKiosk`, the Choose screen with both aircraft offered (the flow offers one aircraft per run here).

### 15.8 Tests and checks (all run)

`Source/GroundTruthTests/run_tests.sh`: 107 tests pass (was 101): new `Test_RealMissions.cpp` (corridor file loader and its bad files, hidden listing, the real file's order and choice, both missions' corridor loaded with start and goal inside it and the ground agreeing to 0.3 m, damaged or missing corridor file, scripted flights); `Test_Flow.cpp` two Milford tests now pin `real_petrel_milford_r2` by id and the pickup check expects `real_petrel_snake`. Python: `world_test_world.py` + `world_test_probe.py` 75 tests pass (new: locked missions, hidden flag and its validation, corridor reference checks, both maps build in the fake editor, mission probe points). `world_missions_schema.py` (with hashes) and `world_gen_missions.py --check` pass. The editor target builds.
