# Spike S: Gaussian splats with LOD (WS14, gt-splat)

**Label for every artifact of this spike: TEST STAND-IN, NOT FOR BOOTH.** The tilesets used here are test-only stand-ins for internal rendering, placement, terrain-integration and frame-time tests. They never appear in a booth screenshot, recap, capability card shown to visitors, landing page, email or provenance entry. Their real subjects are not named on screen or in visitor-facing text.

Status (2026-11-09): code, data and scripts are written. **Nothing has been compiled or run.** The spike has no pass or fail yet; the result tables below are empty until an approved run.

Scope (Jake's decision of 2026-11-09, relayed by the coordinator): splats are a late stretch layer. The core relay target at every mission is an authored compound of relightable 3D models with a facilities tileset behind it carrying the metadata; a splat scan, if it ships, layers on top and replaces the compound's look while the authored structures stay as invisible proxies. Go or no-go is Fri Nov 13. This spike therefore covers the engine side only: placement and re-anchoring, terrain integration (hole, base height, feathering, depth occlusion with the aircraft in front and behind, fog and grade), frame time on Mac Metal (D3D12 later, script prepared) and the post-effect switches. The test tileset is 6136402. LOD and capture work are out of scope; the LOD parts of the code stay but need no further effort.

## 1. Stand-in tilesets

| Use | ion asset | What it can prove | Facts (and where they come from) |
|---|---|---|---|
| Primary (coordinator, 2026-11-09) | 6136402 | Placement, scale, orientation, terrain integration, frame time, look. **Streamed splats only, never LOD.** | From the main session, read via the ion API: 3D Tiles, Gaussian splat, COMPLETE, 44.8 MB, not georeferenced (`georeferenced: false`, `movable: true`), no root transform, box about 1.2 km x 0.3 km x 2.7 km in its own units (arbitrary scale; real dish about 54 m), 3 tiles: a root with no content and two leaves with geometric error 0. Video-derived, rights unconfirmed, NOT cleared for the booth. My read-only `get_tileset` on it through the ion connector returned 404 on the endpoint, so I could not confirm these myself. |
| Second | 5011045 | LOD refinement (it has a hierarchy). | Read by me through the ion connector (read only): 3DTILES, COMPLETE, 8.5 MB, Jake's July capture (not cleared for the booth). `tileset.json`: not georeferenced, identity root transform, `KHR_gaussian_splatting` with `KHR_gaussian_splatting_compression_spz_2`, REPLACE refinement, content at depth 0 (`tile_0`, geometric error 0.150), depth 1 (`tile_1`, 0.075) and eight leaves at depth 3 (0.0376); the depth-2 nodes have no content. Root box about 3.5 x 1.2 x 4.1 source units. |

I also listed Jake's other COMPLETE 3D Tiles assets matching "splat" (read only): 5058631, 5058843, 5058869 (Ray-Ban captures), 5076254 (object scan), and the video-derived 5098965 and 5099022, which stay excluded. I did not read their `tileset.json`, so I do not know whether any has a deeper hierarchy than 5011045.

LOD facts (from the coordinator): Cesium's May 2026 release notes say ion generates levels of detail only for splats from its photo reconstruction pipeline. 6136402 is an uploaded file and has none (empty root, two leaf tiles, geometric error 0). Never claim LOD, or "5 LODs", unless the loaded tileset really has several levels. Cleaning floaters by export and re-upload probably loses the levels too; untested.

A possible second test pair is not accessible yet: Cesium's Sandcastle comparison uses ion 3667784 (splat) and 3443919 (mesh) of a small power station; both return not found with our token, so someone must add them to the project account. I did not try to read them, and the Sandcastle's default token must not be used. The loader takes any asset id (`-GTSplatAsset=<id>`).

Consequence for the spike's LOD criterion: 6136402 cannot show refinement from about 128 m to 30 m. Only 5011045 can, and only after scaling it up (its geometric errors are tiny in its own units). The director and the summarizer log the deepest level actually rendered and use the wording "LOD refinement" only when a descent ends deeper than it started; otherwise they write "streamed splats".

Credit rule if 6136402 is ever used beyond internal tests (it is not cleared): "Radio Telescope 54, Byurakan, Armenia by ilia1395, CC BY 4.0" plus the licence link in credits and provenance; the ion attribution field is empty. This line is for the provenance record only and must not appear on screen.

## 2. What the plugin source says (Cesium for Unreal 2.31, read only)

Read: `CesiumGltfGaussianSplatComponent.{h,cpp}`, `CesiumGaussianSplatSubsystem.{h,cpp}`, `CesiumGaussianSplatDataInterface.{h,cpp}`, `Shaders/Private/CesiumGaussianSplatCompute.usf`, `CesiumGltfComponent.cpp` (splat loading), public `Cesium3DTileset.h`, `CesiumGeoreference.h`, `CesiumCartographicPolygon.h`, `CesiumPolygonRasterOverlay.h`. Nothing here was run; these are readings, not results.

1. **No graphics-API or platform switch exists in the splat code.** The compute function uses only typed buffers (all allocated `PF_A32B32G32R32F` or `PF_R32_UINT`), no wave intrinsics, no groupshared memory, no platform `#if`. Rendering goes through a GPU Niagara system (`/CesiumForUnreal/GaussianSplatting/GaussianSplatSystem`). Nothing I read rules out Metal, and nothing proves it works: **Mac/Metal is unverified.**
2. **The splat classes are private and not exported** (no `CESIUMRUNTIME_API`). Our module never includes or links them. Statistics come from public paths: cesium-native's view-update result and the glTF of the tiles selected for rendering (`ACesium3DTileset::GetTileset()` is public C++), and the Niagara user parameter `SplatCount` read through `UNiagaraComponent::GetVariableInt`.
3. **`SplatCount` counts every loaded splat tile, including cached tiles that are hidden** (they are registered on load and unregistered on destroy; the shader multiplies by tile visibility and discards). So the director logs two numbers: `splats_rendered` (splats in tiles selected for rendering this frame, from the glTF POSITION accessor counts) and `resident_splats` (the Niagara count, GPU work).
4. **The splat shader works in float world space** (tile matrices are `float4x4` from the component's world transform). Content far from the Unreal origin will lose precision. Keep the georeference origin near the relay site (each mission's origin is near its area; the director puts the origin at the site).
5. **Hiding the tileset actor probably does not hide its splats**: the data interface uses component visibility (`USceneComponent::IsVisible`, which checks the component's `bHiddenInGame` and visible flag), not the actor's hidden flag. To remove a scan, destroy the tileset actor (or set component visibility). Unverified; worth a 10-second check in the first run.
6. **One Niagara system per world renders all splats** (the subsystem keeps one singleton actor). Keep one splat tileset on screen at a time, as PLAN 9.6 says.
7. **The 2.28 standalone fix is present**: `GetPrimaryWorld()` picks the `EWorldType::Game` world when there is no PIE instance, and the singleton actor is not marked as an editor preview actor in game worlds. Standalone and packaged should therefore render; unverified.
8. **The Niagara system asset is loaded by a string path** (`StaticLoadObject`), so the cooker will not find a reference to it. A packaged build needs it cooked explicitly (config request in section 7).
9. While splat buffers are being re-uploaded the subsystem pauses the Niagara system ("prevents incorrect LOD pop-ins"). Expect a short freeze of the splat image, not of the game, during LOD loads. To be observed.
10. Possible inefficiency in the plugin: the spherical-harmonics buffer is allocated at 16 bytes per coefficient but compared against 8 bytes per coefficient, so it may be re-created on every full update. Not our code; mention to Cesium only if frame time shows upload spikes.
11. Moving the tileset with its actor transform is supported by the plugin's math: the glTF components are attached to the actor's root, and view selection uses the inverse of (actor transform x georeference) to bring cameras into the tileset frame, so LOD selection and culling should follow the moved scan. Uniform actor scale also scales geometric error effectively (camera distance is divided by the scale in the tileset frame) and scales splat size (tile scale goes into the shader). To be confirmed by the run.

## 3. What was written

All under the files gt-splat owns.

| File | What |
|---|---|
| `Unreal/GroundTruth/Source/GroundTruth/Showcase/Splat/GTSplatTypes.h` | Log category `LogGTSplat`; `FGTSplatSourceAnchor` (anchor mode, up axis for non-georeferenced tilesets, heading, uniform scale), `FGTSplatSite` (relay site: lon, lat, height, heading, pad-check radius, pre-warm distance, terrain-hole radius, synthetic flag), `FGTSplatProxy`, `FGTSplatFrameStats`. |
| `.../GTSplatLibrary.{h,cpp}` | Blueprint library: `SampleSplatStats` (load progress, tiles loaded and rendered, splat tiles and splats rendered, max depth visited, deepest rendered depth, smallest rendered geometric error, load queues), `GetResidentSplatCount`, `GetResidentSplatBounds`, `ComputeSourceAnchor` (root bounding box, bottom or centre, extents along east, north, up), `ComputeReanchorTransform`, `ApplyRelayAnchor` (one call for gt-world and gt-flow), `EnuMetersToUnreal`. |
| `.../GTSplatPostScopeComponent.{h,cpp}` | The post-effect scope (section 5). |
| `.../GTSplatSpikeDirector.{h,cpp}` | Runs the whole spike unattended and writes the results (section 4). |
| `.../GTSplatSpikeSubsystem.{h,cpp}` | With `-GTSplatSpike` on the command line, spawns the director in any game world, so no level is needed for a standalone run. Does nothing without the flag. |
| `Unreal/GroundTruth/Content/GroundTruth/Showcase/Splat/Data/splat_spike.json` | Stand-in entries, placeholder sites, run parameters, proxies. |
| `.../Scripts/run_splat_spike.sh` | One-command standalone run (preflight, token from the environment or Jake's file, never printed). |
| `.../Scripts/run_splat_spike.ps1` | The same on Windows with `-dx12` (unverified). |
| `.../Scripts/summarize_splat_spike.py` | Prints a run's numbers against the criteria. |
| `.../Scripts/make_splat_spike_level.py` | Creates `/Game/GroundTruth/Showcase/Splat/L_GTSplatSpike` (only needed for a packaged run). |
| `.../Scripts/test_reanchor_math.py`, `test_splat_data.py` | Offline tests (section 8). |

Re-anchoring math: actor transform `M = inverse(SourceFrame) x Scale(k) x Yaw(targetHeading - sourceHeading) x TargetFrame`, where each frame maps a local East-South-Up frame (cm) to Unreal through the georeference's ECEF-to-Unreal matrix. For a georeferenced capture the source frame is the ellipsoid's East-North-Up at the anchor; for a non-georeferenced one (both stand-ins) it is built from the tileset's own axes with the up axis from data. The anchor is the bottom of the root bounding box along up (default), its centre, or an explicit lon, lat, height.

## 4. The spike run (what the director does)

1. **Boot.** Georeference origin at the site; Cesium World Terrain (ion 1) with Bing imagery (ion 2); a sun, sky atmosphere and sky light if the level has none; a camera. If the level already holds a Cesium tileset (a gt-world mission map), it switches to mission-map mode: it uses that world as is and does not move the georeference origin. Optional: samples terrain height at the site and at 8 points on a ring (default 15 m) and logs the largest difference (the "gentle pad" check). Site heights for the booth come from the radar floor's terrain source through `missions.json`; sampling is a spike convenience.
2. **Place.** Spawns the splat tileset with a Movable root, waits for its root tile, applies the re-anchor transform, logs the source box size and placed size, cuts the optional terrain hole, and runs the registration method check (section 6).
3. **Pre-warm.** Camera parked at the site's pre-warm distance (default 1 km). Logs time from spawn to root tile, first splat tile selected, and load complete. The HTTP cache (`cesium-request-cache.sqlite`) is not cleared, so a second run is warm; the log does not know which.
4. **Sweep.** Orbit at 128 m, 25 deg elevation, 12 deg/s; Maximum Screen Space Error 64, 48, 32, 24, 16, 8; 4 s settle and 6 s measured per step: average, 95th percentile and maximum frame time, GPU time, peak splats rendered and resident, deepest rendered depth, tiles rendered.
5. **Descent.** For SSE 24 and then 16: orbit from 128 m down to 30 m over 20 s (geometric), hold 5 s; an LOD trace every 0.25 s.
6. **Occlusion and look.** Fixed camera at 80 m: a 3 m box standing in for the aircraft passes in front of the scan, then behind it; a grazing camera 150 m out at 0.5 deg (terrain in front of the scan where the ground rises); then exponential height fog on; then fog plus a strong spike-only grade (an unbound post-process volume at priority 1000 with saturation 0.5 and a warm tint, spawned and destroyed by the director) to see whether the splat takes the grade like the terrain does. Screenshots only; a person judges them. The final look is WS7's.
7. **Finish.** Closes the post-effect scope and checks the exact restore; writes the results JSON, a per-frame CSV, the LOD trace CSV and a capability-log event; quits with `-GTSplatQuit`.

Screenshots: `TEST_STAND_IN_not_for_booth_<tileset>_<step>.png`, with a red on-screen watermark "TEST STAND-IN - NOT FOR BOOTH" and a yellow stats line in every frame. Outputs: `Unreal/GroundTruth/Saved/GroundTruth/SplatSpike/<UTC stamp>/` (a packaged app writes under its own Saved folder; the log prints the absolute path).

Expected LOD for 5011045 at scale 10, calculated, not measured (camera 70 deg horizontal FOV at 1920x1080, so about 43 deg vertical; screen-space error is about geometric error x 10 x 1370 / distance in pixels; distance is to the nearest point of the tile's box, so real values are higher): root 16 px at 128 m and 69 px at 30 m; depth 1 8 px and 34 px; leaves 17 px at 30 m. So at SSE 24 the rendered depth should go from 0 at 128 m to 3 at 30 m; at SSE 16 from 0 or 1 to 3; in the 128 m sweep depth 0 for SSE 24 to 64 and deeper only at 16 and 8. If the run disagrees, the run wins.

## 5. Post-effect scope (`UGTSplatPostScopeComponent`)

`BeginScope()` / `EndScope()` from the flow (04 Brief recon window, 05C scan), or automatic when `AutoWatchTileset` is set (opens while that tileset renders a splat tile, closes 0.5 s after). One scope at a time per process.

- Console variables set to 0 for the window: `r.MotionBlurQuality`, `r.DepthOfFieldQuality`, `r.AmbientOcclusionLevels`, `r.Lumen.ScreenProbeGather.ShortRangeAO` (all four exist in the UE 5.8.3 source). The list is data on the component.
- Restore: the exact prior string value, at SetByCode priority (the engine's `TGuardConsoleVariable` does the same). If a variable changed during the window (for example a WS17 quality-tier switch), the newer value is kept and the conflict is logged rather than overwritten. Known limit: after restore the variable's "set by" priority is Code even if it was Scalability before; the value is identical.
- Lights: hides every visible directional light except the brightest, and turns off shadow casting on point, spot and rect lights; both restored. "Reduced dynamic shadows" is implemented as that; no shadow console variables are changed (toggling virtual shadow maps at run time would cause a hitch).
- `VerifyRestored()` compares every item with the captured value; the director records the result.
- It touches nothing else: no post-process volume, camera setting or material.

## 6. Facility proxy registration and the terrain hole

Splats carry no feature IDs, so picking and styling use a small proxy tileset registered to the splat (authored by gt-vector's `Tools/facilities` from what this spike outputs).

- **Authoring frame.** Proxies are written in the capture's own frame: East-North-Up at the source anchor, in source units (`proxies` in `splat_spike.json`; `auto_bbox` adds the root bounding box as one proxy). For the real capture, Jake's notes (position and heading of the main face, `CAPTURE_BRIEF.md`) and a look at the scan fix them.
- **Output.** For each proxy the director logs its lon, lat, height, size in metres and heading at the relay site (`placement.registration` in the results). These are the inputs for the proxy tileset.
- **Method check.** Each proxy is placed two ways: through the splat's actor transform, and directly in the site frame with the same scale and heading. The difference (`method_error_cm`) must be about 0; anything else is a frame bug. This proves the method only.
- **Vertical check.** After the descent the director compares the resident splat bounds with the pad height (`min_up_minus_pad_m`, `max_up_minus_pad_m`, horizontal centre offset). Floaters make these loose; they are a sanity check, not a registration error.
- **Not done, waits for the real capture:** measuring the registration error of real proxies against the real scan (needs its footprint), and a point-based measure (share of splats inside each proxy). The glTF positions are reachable through the same public path as the counts, but I did not build that without a scan to test it on.
- **Terrain hole.** `terrain_hole_radius_m` > 0 on a site cuts an octagon in Cesium World Terrain with `UCesiumPolygonRasterOverlay` plus `ACesiumCartographicPolygon` (`ExcludeSelectedTiles` on, which also culls tiles wholly inside), so the scan's own ground fills it. Never applied to Google Photorealistic 3D Tiles. The scan's base sits at the pad height by construction (anchor = box bottom at the site's height; tune with `vertical_offset_source_units`). **Edge feathering**: the one method implemented is overlap: a negative `terrain_hole_radius_m` in [-1, 0) makes the hole that fraction of the placed scan's smaller horizontal half extent (`PETREL_placeholder_hole_auto` uses 0.8), so the scan's own ground extends past the hole edge over the terrain and the soft splat edge does the blending. Whether that reads well, or z-fights with the terrain, is what the screenshots show. Not implemented, options for WS7: ground decals or dressing around the rim, or a scattered ring of ground splats in a re-export. The default site has no hole; `PETREL_placeholder_hole` has a fixed 35 m.

## 7. Run commands (for the orchestrator)

Preflight (same as `BUILD.md`): `df -h /Users/jake.steinerman/Developer`; no UnrealEditor, UnrealBuildTool or dotnet build running; the script refuses if one is.

Build: the editor target as in `BUILD.md` (`Build.sh GroundTruthEditor Mac Development ...`). No Build.cs change is needed (see section 9).

Offline tests (no Unreal):
```
python3 -I /Users/jake.steinerman/Developer/projects/IITSEC-DroneProtectFOB-Unreal/Unreal/GroundTruth/Content/GroundTruth/Showcase/Splat/Scripts/test_reanchor_math.py
python3 -I /Users/jake.steinerman/Developer/projects/IITSEC-DroneProtectFOB-Unreal/Unreal/GroundTruth/Content/GroundTruth/Showcase/Splat/Scripts/test_splat_data.py
python3 -I /Users/jake.steinerman/Developer/projects/IITSEC-DroneProtectFOB-Unreal/Unreal/GroundTruth/Content/GroundTruth/Showcase/Splat/Scripts/summarize_splat_spike.py --self-test
```

Standalone game session (the spike target; not PIE). Each run takes about 3 to 4 minutes and quits by itself:
```
S=/Users/jake.steinerman/Developer/projects/IITSEC-DroneProtectFOB-Unreal/Unreal/GroundTruth/Content/GroundTruth/Showcase/Splat/Scripts
GT_SPLAT_DRY=1 $S/run_splat_spike.sh standin_6136402 PETREL_placeholder          # prints the command only
$S/run_splat_spike.sh standin_6136402 PETREL_placeholder                         # 1. placement, streamed splats, frame time
$S/run_splat_spike.sh standin_6136402 PETREL_placeholder -GTSplatScale=<54/dish size in source units> -GTSplatUp=<axis>   # 2. after reading run 1
$S/run_splat_spike.sh standin_6136402 PETREL_placeholder_hole -GTSplatScale=<k>  # 3. terrain hole
$S/run_splat_spike.sh standin_6136402 PETREL_placeholder_hole_auto -GTSplatScale=<k>   # 4. hole with overlap feathering
$S/run_splat_spike.sh standin_5011045 PETREL_placeholder                         # 5. optional, LOD only (out of scope now)
```

In the editor (for looking around; the spike criterion is the standalone run). Open the editor with the token in its environment (the shell supplies it; nothing is printed), with the flag so the subsystem spawns the director in Play-In-Editor too:
```
CESIUM_ION_TOKEN="$(cat /Users/jake.steinerman/.config/groundtruth/cesium_ion_token)" "/Users/Shared/Epic Games/UE_5.8/Engine/Binaries/Mac/UnrealEditor.app/Contents/MacOS/UnrealEditor" /Users/jake.steinerman/Developer/projects/IITSEC-DroneProtectFOB-Unreal/Unreal/GroundTruth/GroundTruth.uproject -GTSplatSpike -GTSplatTileset=standin_6136402 -GTSplatSite=PETREL_placeholder
```
Then open any empty level (or `L_GTSplatSpike`) and press Play (Selected Viewport). Without `-GTSplatQuit` the run stops after Finish and leaves the scene up for inspection; the outputs are written the same way. Play-In-Editor numbers are not the spike's frame-time evidence (editor overhead).

Windows / D3D12 (prepared, UNVERIFIED, never run): `Scripts/run_splat_spike.ps1 -Project <path to GroundTruth.uproject> [-Tileset standin_6136402] [-Site PETREL_placeholder] [-Extra "-GTSplatScale=<k>"] [-Dry]`. It passes `-dx12`, expects `CESIUM_ION_TOKEN` already set in the user's shell, refuses if an editor or build is running, and prints the `GTSPLAT` lines.
It launches `UnrealEditor GroundTruth.uproject /Engine/Maps/Entry -game -windowed -ResX=1920 -ResY=1080 -NoVSync -ExecCmds="t.MaxFPS 0" -GTSplatSpike -GTSplatTileset=<id> -GTSplatSite=<id> -GTSplatQuit` with its own log under `Saved/Logs/GTSplatSpike-<stamp>.log`, then prints the `GTSPLAT` lines and the summary. Other switches: `-GTSplatSSE=64,24`, `-GTSplatDescentSSE=24`, `-GTSplatNoOcclusion`, `-GTSplatNoShots`, `-GTSplatHeading=`, `-GTSplatAsset=<ion id>`, `-GTSplatLon= -GTSplatLat= [-GTSplatHeight=]`, `-GTSplatData=<json>`. Set `GT_SPLAT_MAP=/Game/GroundTruth/Maps/<mission map>` to run inside a gt-world mission map with its terrain and floor (mission-map mode).

Reading peak splat count, frame time and LOD from the log:
```
grep -E "GTSPLAT (step|RESULT|placed|first splat|load complete|scope|registration|proxy|FAILED)" <log>
```
- `GTSPLAT step sweep_sse<N>` lines: `avg`, `p95`, `max` frame ms, `gpu` ms, `splats_rendered_peak`, `resident_peak`, `deepest_rendered_depth`, `max_depth_visited` per SSE.
- `GTSPLAT step descent_sse<N>_start` and `_end`: depth at 128 m versus 30 m.
- `GTSPLAT RESULT`: peak counts, deepest depth, wording ("LOD refinement" or "streamed splats"), the frame-time flags, post-effect restore.
- Files: `TEST_STAND_IN_not_for_booth_results.json`, `..._frames.csv` (every frame), `..._lod_trace.csv`, `..._capability_event.jsonl`, screenshots.

Optional level (only for a packaged run):
```
"/Users/Shared/Epic Games/UE_5.8/Engine/Binaries/Mac/UnrealEditor-Cmd" /Users/jake.steinerman/Developer/projects/IITSEC-DroneProtectFOB-Unreal/Unreal/GroundTruth/GroundTruth.uproject -ExecutePythonScript="/Users/jake.steinerman/Developer/projects/IITSEC-DroneProtectFOB-Unreal/Unreal/GroundTruth/Content/GroundTruth/Showcase/Splat/Scripts/make_splat_spike_level.py" -unattended -nop4 -nosplash
```
Packaged run (after the config requests below and a package by the orchestrator): `<GroundTruth.app>/Contents/MacOS/GroundTruth /Game/GroundTruth/Showcase/Splat/L_GTSplatSpike -GTSplatSpike -GTSplatAsset=5011045 -GTSplatScale=10 -GTSplatUp=+Y -GTSplatLon=167.9236 -GTSplatLat=-44.6733 -GTSplatQuit -NoVSync -log` with `CESIUM_ION_TOKEN` in the environment. The data JSON is not staged in a package on purpose (so stand-in data never ships); the command line carries everything.

Config requests (WS1 files, orchestrator edits):
1. Packaged builds: `DefaultGame.ini`, `[/Script/UnrealEd.ProjectPackagingSettings]`, `+DirectoriesToAlwaysCook=(Path="/CesiumForUnreal/GaussianSplatting")` (finding 8). Needed for any packaged splat, including the booth.
2. Packaged spike only, and removed before any booth package: `+MapsToCook=(FilePath="/Game/GroundTruth/Showcase/Splat/L_GTSplatSpike")`.

## 8. Verification so far

Run on this Mac, 2026-11-09, no Unreal involved:
- `test_reanchor_math.py`: 20 checks pass, 0 failures (anchor lands on the site, up maps to up with scale, heading maps to heading, no mirroring; non-georeferenced with +Z, +Y, -Y, +X up and a georeferenced San Francisco to pad case). A Python mirror of the C++ formula, checked against an independent model of the georeference. Mutation check: flipping the yaw sign, or using north instead of south in the frames, gives 4 failures each.
- `test_splat_data.py`: all checks pass (labels, stand-ins flagged, excluded video-derived tilesets absent, real subjects not named, ranges).
- `summarize_splat_spike.py --self-test`: pass; `--latest` reports no results (nothing has run).
- `run_splat_spike.sh` with `GT_SPLAT_DRY=1`: syntax check passes and the printed command is as above; the token is not read in dry mode.
- `make_splat_spike_level.py`: Python syntax compiles (`py_compile`, which left a `__pycache__` folder beside the scripts; harmless, safe to delete on Jake's yes); not run in Unreal.
- `run_splat_spike.ps1`: not run (no PowerShell on this Mac).

Not verified (needs the orchestrator's build and run):
- That any of the C++ compiles under UE 5.8.3 (never built). Most likely trouble spots: the cesium-native includes in `GTSplatLibrary.cpp` (`TilesetViewGroup.h`, `TileContent.h`, `BoundingVolume.h`, `CesiumGltf/Model.h`, `ExtensionKhrGaussianSplatting.h`), `FCesiumSampleHeightMostDetailedCallback::CreateUObject`, and `OnCesium3DTilesetLoadFailure.AddUObject`.
- That splats render on Mac/Metal, in standalone or packaged; frame times; the exact post-effect restore; the terrain hole and overlap feathering; depth occlusion against terrain and the aircraft box; fog and grade on the splat; pre-warm timings; LOD (out of scope).
- That the Niagara `SplatCount` parameter can be read with `GetVariableInt` (if not, `resident_splats` logs -1 and `splats_rendered` still works).
- The up axis and scale of both stand-ins (`+Y` is a guess from their thin box axis; a first run shows whether they stand upright).
- That the placeholder site near Milford Sound is flat; the pad check measures it.
- Whether the root bounding box of 6136402 includes floaters far from the dish (then box bottom is too low and the vertical offset must be set).

## 9. Module and build notes

No new module dependency: the code uses CesiumRuntime, Niagara, Json, RenderCore (frame timers), RHI (GPU time, adapter name) and Engine, all already in `GroundTruth.Build.cs`. It includes cesium-native headers from CesiumRuntime's public include path, as anything that includes `Cesium3DTileset.h` already does.

## 10. Results (empty until an approved run)

| Criterion (PLAN 9.5) | Result | Evidence |
|---|---|---|
| Splats render in a standalone session on the Mac with terrain (radar floor and HUD: in mission-map mode once gt-world and gt-flow exist) | not run | |
| LOD visibly refines between about 128 m and 30 m (5011045 only) | not run | |
| Frame time playable at SSE 24 to 64 (p95 at most 33.3 ms; booth target 16.7 ms) | not run | |
| Post effects restored exactly | not run | |
| Re-anchored at the relay site; pad slope; terrain hole and feathering | not run | |
| Depth occlusion (aircraft in front and behind, terrain in front); fog; grade | not run | |

Fallback ladder if splats do not render on this Mac: (a) staff-only recon viewer scene, (b) pre-rendered recon clip in the brief window and the scan, (c) no splat card. The booth scan waits for Jake's new capture (due Wed Nov 11, latest Fri Nov 13); if it is not in ion by Fri Nov 13, the booth falls back to rung (a) or (b) or drops the card. Neither stand-in is an option for the booth.

Capability-log event the run writes (internal evidence only, `booth_eligible` always false; this is never a visitor's recap):
```
{"event":"splat_spike","label":"TEST STAND-IN, NOT FOR BOOTH","test_stand_in":true,"booth_eligible":false,"flight":"spike-<stamp>","caps":{"splats":{"ready":<bool>,"peak":<splats rendered>,"peak_resident":<n>,"deepest_lod":<depth>,"wording":"LOD refinement|streamed splats","window_s":[<open>,<close>]}}}
```

## 11. For later sessions

- gt-world: per mission, store the relay site (lon, lat, pad height from the radar floor's terrain source, heading), the pre-warm distance (from the measured load time, not 1 km by default) and the hole radius in `missions.json`; place the scan with `UGTSplatLibrary::ApplyRelayAnchor` (tileset root Movable before it loads; call again after any georeference origin change).
- gt-flow: open `UGTSplatPostScopeComponent` for the 04 Brief window and the 05C scan; the 05C low pass and orbit are cinematic only (the spike's descent orbit is the reference motion; no collision against splats; picking and collision use the proxies); spawn the relay tileset at the pre-warm trigger and destroy it after the scan (finding 5).
- gt-showcase (WS15): the splat card's peak-count floor comes from these measurements; with 6136402 the card can only say streamed splats, and no stand-in is ever claimed.
- gt-platform (WS17): the same run command is the Metal check; on D3D12 run the director with `-GTSplatSpike` the same way.
