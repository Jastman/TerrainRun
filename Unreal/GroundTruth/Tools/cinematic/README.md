# Blender cinematics (Wall loop v2, trailer, social cut)

Rendered in Blender 5.3 (Cycles, OptiX) from real data. No engine run, no radar ops beats.

- **Terrain:** Cesium World Terrain (ion asset 1): a 16 km core at 10 m and a 100 km surround at 100 m. Outside the US only
  level 13 exists, about 30 m. Coloured with Sentinel-2 (ion asset 3954). Picture only; nothing here feeds flight,
  collision or the radar floor.
- **Aircraft:** the game's own models (`ArtSource/Aircraft/glb`) with `aircraft_materials.json`. HALCYON uses the
  `make_hero.py` paint. Rotors come from `aircraft_visuals.json`.
- **Mission data:** the mission routes, gates and relay sites come from `Content/GroundTruthData/RadarFloor` and
  `Config/missions.json`.

## Steps

1. `python cine_fetch.py --apply` downloads terrain and imagery into `Saved/GroundTruth/Cinematic/data/<loc>/`, plus
   `globe.png`. Without `--apply` it is a dry run. The token is read by the `radar_floor` tools and never printed.
2. `python cine_map.py <loc> [--mission <id>] [--ce E --cn N --half M]` writes an overhead planning map with a 1 km
   ENU grid, peaks, route and gates. Use it to place cameras and paths.
3. Edit `shots.json`. Each shot has a location, sun (compass azimuth, elevation), seconds, an optional aircraft with a
   path, gates, scan, and a camera.
   - **Paths:** `route` (the mission line), `valley` (auto-traced floor between two rough points), `points`
     (e, n, agl), `circle` (around the relay), `parked` (on a pad).
   - **Cameras:** `chase`, `front`, `side`, `flyby`, `orbit`, `peak` (auto summit arc), `keys` (pan through
     keyframes).
   - **Look:** `relief` adds slope-weighted fractal ridges on coarse DEMs (summits only). Also `exposure`, `rock`,
     `steep`, `sat`.
4. Review and render with `cine_run.py`:
   - `python cine_run.py stills <ids or globs> [--at 0.2,0.5] [--full]` renders stills plus a contact sheet in
     `Saved/GroundTruth/Cinematic/review/`.
   - `python cine_run.py animatic "*"` renders 540p sequences to `shots_preview/<id>.mp4` (about 0.5 s a frame).
   - `python cine_run.py render "*"` renders 1440p sequences to `shots/<id>.mp4` (about 8–15 s a frame at 64
     samples). It is resumable, because existing frames are skipped.
5. Cut with `python ../wall_loop/wall_cut.py edit/cine_edl.json`, or `edit/cine_edl_preview.json --preview` for the
   animatic. Outputs go to `edit/out/` (`wall_loop.mp4`, `trailer.mp4`, `wall_social_15s.mp4`).

One shot: `blender -b --factory-startup --python-exit-code 1 -P cine_render.py -- <id> [--still F] [--preview] [--hide Obj,Obj]`.

## Notes

- Blender 5.3's sky ignores its vector input, so the haze colour is computed from the sun height. Below the horizon the
  world is filled with that colour, and `set_sky_altitude` moves the fill to the camera's real horizon dip.
- The DEM's sea surface follows the geoid, which varies by metres. On coasts the DEM sea is sunk under one ocean mesh
  so only one water surface shows.
- The first render on a new PC compiles OptiX kernels, which takes about 3 minutes.
- Attribution: show the Cesium ion terrain credit and "Sentinel-2 cloudless by EOX, Copernicus data, Cesium ion"
  wherever these videos are shown, as for the game's maps (WS12).
