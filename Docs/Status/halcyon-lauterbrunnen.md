# HALCYON -> Lauterbrunnen (2026-11-28)

- Mission id `real_halcyon_lauterbrunnen` (replaces `real_halcyon_wadirum`). Shell map in missions.json: `GT_Halcyon_WadiRum` (editor runs only; the packaged build snaps the georeference).
- Route: 12.5 km downhill, Kleine Scheidegg saddle (2,110 m) -> Wengernalp -> Wengen -> hairpin into trough -> Staubbach -> Stechelberg (goal + relay + telescope splat). Par 59.2 s. 7 gates (s 1500..11000).
- Radar: hand-set 81 m off the 3,751 m summit south of the valley head (46.503737, 7.937268). valley()'s site above Wengen locked every pilot at 14 s; the summit cell itself saw most of the route. Box 14.5 km, centre nudged ~6 m so the schema's 0.6 m ground check passes.
- Headless scripted pilots: 120 m AGL COMPLETE 76.8 s, 0 contacts, 0 exposure; stock height-hold LOCKED ~24 s, 0 contacts.
- Clouds: new optional `lighting.clouds_bottom_km` / `clouds_height_km` (schema, parser, GTFlyLookSubsystem). Auto cloud mode follows the mission.
- Files touched: Tools/radar_floor/{halcyon_mission.py,halcyon_gates.py,missions/real_halcyon_lauterbrunnen.json}, Content/GroundTruthData/RadarFloor/real/real_halcyon_lauterbrunnen/*, Config/{missions.json,splat_targets.json,DefaultGame.ini}, Scripts/{world_gen_missions.py,world_missions_schema.py,input_choose_list.txt,world_run_flow.sh}, Source GTGreyboxMission.h, GTGreyboxPawn.cpp, GTFlyLookSubsystem.*, GTGreyboxSettings.cpp, Test_RealMissions.cpp, Docs (BUILD.md -map list, SPLAT_TARGET, LOCATIONS, WALL_LOOP, RADAR_FLOOR, HANDOFF, INDEX), Tools/terrainrun/overlay/windows/Update-And-Build.ps1 (-map list).
- Not done: nothing committed; old wadirum floor folder still on disk; world_test_world.py stale expectations (26 fails, predate this); in-engine look unverified.
- 2026-11-28 late: Jake flew it, "mostly great" but gate 2->3 needs more nose-down. Cause: GTFlightRun.cpp bScaleVerticalByBank cut the dive command too (80 deg bank: 14.5 m/s sink of 80). Fix: bank scales climbs only (~line 166). New test halcyon_5c in Test_Halcyon.cpp (59 m/s sink in a hard turn). C++ 290/294 (same 4 old fails). Scripted Lauterbrunnen pilots unchanged. Gates data unchanged.

## 2026-11-28 splat finale
- Packaged finales showed placeholder boxes: sandboxed app cannot read ~/.config token file. booth_launch_mac.sh / booth_launch_win.ps1 now pass GT_SPLAT_ION_TOKEN. Packaged HALCYON run: LOD0..3 spawned, LOD3 shown at 82 m, no 401 (log only). Jake to fly and look.
- Packaged autopilot crash at 35.8 s (E-2144 N5003, after the gate 3->4 hairpin): QA pilot at 1.5x only; cruise clears. GTRoutePilot now holds cruise into turns >60 deg within 6 s; new test passes; not packaged yet.

## 2026-11-29 (Windows PC): splat finale and the grey at the end fixed
- **The telescope splat was missing at the finale** (a flat blue disc with ghost boxes): wrong anchor mode in `splat_targets.json` for georeferenced assets. Fixed; the dish now draws. Hole 45 -> 29 m so no see-through ring.
- **Grey haze in the last kilometres**: the map's baked height fog (twice as dense every 200 m down) sits at world Z 0 = the 2,197 m saddle after the georeference snap, so the valley floor 1,235 m lower was in fog about 60 times denser than authored. New `lighting.fog_ref_height_m` (962.36) moves the fog to the goal's ground; `r.Fog 0` had shown the same frame crisp. Also the terrain hole is cut at mission load now: it used to be cut about 1.5 km before the goal, and the terrain reload left the last seconds and the Acquire on coarse tiles (a flat grey-green wash).
- Checked with packaged autopilot stills and `Test_RealMissions` (MSVC build). Details: `WINDOWS_FIXES.md` round 6 (S1 to S4).
