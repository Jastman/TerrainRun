"""Generate Unreal/GroundTruth/Config/missions.json (WS4 gt-world) from the baked SYNTHETIC radar-floor headers.

Plain `python3`, never needs Unreal. Reads (never edits) `Content/GroundTruthData/RadarFloor/synthetic/<id>/<id>_floor.json`,
the `.fobhgt` ground rasters, and the synthetic terrain generator in `Tools/radar_floor/rfloor/synthetic.py` (numpy; only the
route centrelines are taken from it, so every mission has a route that follows the synthetic valley).

  python3 -B world_gen_missions.py --check     # regenerate in memory and compare with Config/missions.json (exit 1 on drift)
  python3 -B world_gen_missions.py --write     # (re)write Config/missions.json
  python3 -B world_gen_missions.py --print     # print the document
  python3 -B world_gen_missions.py --arcade --write | --check | --print     # TERRAIN RUN ARCADE: the long missions' overlay file (see ARCADE_MISSIONS below)

The three SYNTHETIC missions are ILLUSTRATIVE: unconfirmed placeholder origins (PETREL near Milford Sound as asked; LANTERN and HALCYON use
the first choices of LOCATIONS.md) over a fictional floor. REAL_MISSIONS adds missions whose floor was baked from real Cesium World
Terrain (the first is real_petrel_milford, status real_first_pass): native placement, route and points from the gt-radar mission file, the
terrain credit as an `attribution` string. The mission, radar and aircraft behaviour stay fictional and illustrative.
"""
import argparse
import json
import os
import re
import sys

sys.dont_write_bytecode = True
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import world_geo as geo  # noqa: E402

PROJECT = os.path.dirname(HERE)                                   # .../Unreal/GroundTruth
CONFIG_PATH = os.path.join(PROJECT, "Config", "missions.json")
RADAR_TOOL = os.path.join(PROJECT, "Tools", "radar_floor")
FLOOR_ROOT_REL = "Content/GroundTruthData/RadarFloor/synthetic"

SYNTH_LABEL = ("SYNTHETIC ILLUSTRATIVE mission: fictional terrain, fictional aircraft behaviour, generic fictional radar, "
               "placeholder location. Not a real place, route, radar or operation.")

# One entry per aircraft. Values marked PLACEHOLDER are tuning knobs or unconfirmed picks, not measurements.
MISSIONS = [
    {
        "aircraft_id": "LANTERN", "mission_id": "synthetic_lantern", "map_name": "GT_Lantern",
        "name": "LANTERN: tight desert canyon (synthetic placeholder)", "terrain_kind": "canyon",
        "terrain_type": "tight desert canyon, walls about 100 m",
        "origin": {"lat": 37.25, "lon": -112.95, "height_m": 1260.0,
                   "place_note": "Zion Canyon, Utah: LOCATIONS.md first choice for LANTERN, NOT confirmed. Approximate coordinates.",
                   "height_note": "PLACEHOLDER from memory (about the canyon floor, orthometric), not looked up; the ellipsoidal height differs by the geoid "
                                  "undulation (tens of metres). Replace with the origin probe of world_check_alignment.py."},
        "route_spacing_m": 20.0, "start_agl_m": 3.0, "goal_radius_m": 25.0, "par_seconds": 65.0, "prewarm_distance_m": 84.0,
        "cruise_mps": 14.0,
        "lighting": {"time_zone": -7.0, "solar_time": 16.0, "day": 15, "month": 10, "year": 2026, "use_daylight_saving_time": False},
    },
    {
        "aircraft_id": "PETREL", "mission_id": "synthetic_petrel", "map_name": "GT_Petrel",
        "name": "PETREL: fjord coast (synthetic placeholder)", "terrain_kind": "fjord",
        "terrain_type": "fjord coast with open bends",
        "origin": {"lat": -44.67, "lon": 167.93, "height_m": 0.0,
                   "place_note": "Milford Sound, Fiordland, New Zealand (about 44.67 S 167.93 E): Jake's first choice for PETREL, placeholder, NOT confirmed "
                                 "(LOCATIONS.md).",
                   "height_note": "PLACEHOLDER 0.0 (about sea level); the ellipsoidal height of sea level there was not looked up. Replace with the origin probe "
                                  "of world_check_alignment.py."},
        "route_spacing_m": 40.0, "start_agl_m": 70.0, "goal_radius_m": 40.0, "par_seconds": 50.0, "prewarm_distance_m": 150.0,
        "cruise_mps": 25.0,
        "lighting": {"time_zone": 12.0, "solar_time": 16.0, "day": 15, "month": 10, "year": 2026, "use_daylight_saving_time": False},
    },
    {
        "aircraft_id": "HALCYON", "mission_id": "synthetic_halcyon", "map_name": "GT_Halcyon",
        "name": "HALCYON: alpine valley (synthetic placeholder)", "terrain_kind": "valley",
        "terrain_type": "alpine valley, bends wider than about 500 m",
        "origin": {"lat": 37.74, "lon": -119.59, "height_m": 1210.0,
                   "place_note": "Yosemite Valley, California: LOCATIONS.md first choice for HALCYON, NOT confirmed (the Cascades lakes are the open alternative). "
                                 "Approximate coordinates.",
                   "height_note": "PLACEHOLDER from memory (about the valley floor, orthometric), not looked up; the ellipsoidal height differs by the geoid "
                                  "undulation (tens of metres). Replace with the origin probe of world_check_alignment.py."},
        "route_spacing_m": 200.0, "start_agl_m": 350.0, "goal_radius_m": 120.0, "par_seconds": 49.0, "prewarm_distance_m": 960.0,
        "cruise_mps": 160.0,
        "lighting": {"time_zone": -8.0, "solar_time": 16.0, "day": 15, "month": 10, "year": 2026, "use_daylight_saving_time": False},
    },
]

REAL_LABEL = ("REAL TERRAIN, FICTIONAL MISSION: heights are Cesium World Terrain (Cesium ion asset 1); the radar, its floor, the route and the aircraft "
              "behaviour are fictional and ILLUSTRATIVE. Not a real radar model, route or operation.")

# Real missions: floor baked by gt-radar from a downloaded Cesium World Terrain raster.
# ORDER MATTERS: gt-flow's loader flies the FIRST non-synthetic mission of an aircraft, so the revision that replaces another goes first.
_MILFORD_BASE = {
    "aircraft_id": "PETREL",
    "terrain_type": "fjord head with open bends (Cesium World Terrain)",
    "source_raster": "Content/GroundTruthData/RadarFloor/real/milford_cwt_8km_10m.fobhgt",
    "origin_confirmed": False,
    "place_note": "Milford Sound, Fiordland, New Zealand: Jake's own first choice for PETREL (LOCATIONS.md decision f, partly made). The origin is the centre of "
                  "the 2.4 km mission box. First pass: the location review is not finished, so it is not marked confirmed.",
    # Derived from the terrain height probe (Scripts/world_run_height_probe.sh, results height_probe_20261109-163708.json, 88 of 88 points
    # sampled): raster ground at the origin 103.36 m plus the median of (rendered - raster) over the 39 probe points within 2.5 km of the
    # origin, +0.47 m, gives 103.83 m, written as 103.8. The origin itself is on a slope and was not a probe point. Whole probe: mean
    # -0.30 m, RMS 1.69 m, median 0.00 m, max 8.64 m. The origin height only sets the georeference frame; the floor is placed by its own anchor.
    # The mesh origin, box, route, start, goal and relay are identical in both revisions, so the origin and its height are shared.
    "origin_height_m": 103.8,
    "height_note": "Derived from the height probe: raster ground at the origin 103.36 m + median (rendered - raster) of the 39 probe points within 2.5 km, +0.47 m = "
                   "103.83 m. Probe over all 88 points: mean -0.30 m, RMS 1.69 m, median 0.00 m, max 8.64 m (a steep point at the raster's north edge). Source: "
                   "Saved/GroundTruth/height_probe_20261109-163708.json. The origin is on a slope and not itself a probe point; it only sets the georeference frame.",
    "start_agl_m": 40.0, "goal_radius_m": 40.0, "par_seconds": 49.0, "prewarm_distance_m": 150.0, "cruise_mps": 25.0,
    "lighting": {"time_zone": 12.0, "solar_time": 16.0, "day": 15, "month": 10, "year": 2026, "use_daylight_saving_time": False},
    # Milford-specific texts (kept here so the other real missions can carry their own).
    "verified_note": "height probe 2026-11-09: 88 of 88 points, mean -0.30 m, RMS 1.69 m, median 0.00 m, max 8.64 m "
                     "(Cesium minus raster); no mirror, per-tile flip or shift explains the differences",
    "relay_note_suffix": " (gt-radar: relief under 2 m within 40 m)",
    "par_note_template": "Route length %(length).0f m at the %(cruise).0f m/s cruise is %(seconds).1f s (gt-radar route profile 48.8 s); PETREL's scripted runs in FLIGHT.md needed 46 to 58 s. "
                         "PLACEHOLDER, tune after playtest 1.",
    "alignment_note": "The height probe measured Cesium minus raster at 88 points: mean -0.30 m, RMS 1.69 m, max 8.64 m (steep edge), so the plan's 1 m "
                      "spot check is too tight for terrain level differences; 3 m is the working tolerance until a tighter source is chosen.",
}

MILFORD_MISSIONS = [
    dict(_MILFORD_BASE,
         mission_id="real_petrel_milford_r2", map_name="GT_Petrel_Milford_R2", floor_name="real_petrel_milford_r2",
         floor_dir="Content/GroundTruthData/RadarFloor/real/real_petrel_milford_r2", mission_file="real_petrel_milford_r2.json",
         name="PETREL: Milford Sound head (real terrain, radar revision 2)",
         hidden=True, hidden_note="superseded by real_petrel_snake (Jake locked Hells Canyon for PETREL on 2026-11-09)",
         leaderboard_id="gt-petrel-milford-r2-first-pass",
         start_agl_m=24.0,
         lock={"seconds": 5.0, "decay_per_second": 0.5},
         start_agl_note="24 m, not the first mission's 40 m: with no stick the aircraft holds its start height, and at 24 m it is hidden through the corridor "
                        "by about 4.8 m (gt-flow playability study, GREYBOX.md sections 12 to 14). The greybox still lowers the start if it would begin exposed.",
         revision_note="Revision 2 of the Milford mission: only the radar moved (to -44.666569, 167.908827, 24 m mast); the box, route, start point, goal, relay and "
                       "mesh origin are identical to real_petrel_milford. It replaces it as the PETREL mission because the stock PETREL locked after 5.3 s on "
                       "revision 1 (gt-flow). Listed first so the greybox's first-real-mission rule picks it. TUNING (mission data, 2026-11-09, the "
                       "orchestrator's decision, from gt-flow's playability study GREYBOX.md sections 12 to 14): r2 was not winnable at the 3.0 s lock, because the forced "
                       "gap and the unavoidable stretch form one contiguous squeeze of 75 to 100 m, 3.0 to 4.0 s at cruise, so no sensible line survives. So r2 now "
                       "sets lock {seconds 5.0, decay_per_second 0.5} (the greybox default is 3.0 s with 0.5 decay) and start.agl_m 24 (was 40). Study numbers: the "
                       "clean line peaks at 3.78 s of the 5.0 s lock (margin 1.2 s); a seeded wandering pilot completes 11 of 12 runs at 5.0 s; a hands-off visitor "
                       "completes because the aircraft already holds 24 m through the corridor (hidden margin at least 4.8 m); with the old 3.0 s lock 0 to 3 of "
                       "12 complete at any start height. Cost: the storyboard's 'three seconds' copy becomes five (the UI reads the live lock seconds). "
                       "The first mission is unchanged."),
    dict(_MILFORD_BASE,
         mission_id="real_petrel_milford", map_name="GT_Petrel_Milford", floor_name="real_petrel_milford",
         floor_dir="Content/GroundTruthData/RadarFloor/real/real_petrel_milford", mission_file="real_petrel_milford.json",
         name="PETREL: Milford Sound head (real terrain, first pass, superseded)",
         hidden=True, hidden_note="superseded by real_petrel_milford_r2 and then by real_petrel_snake",
         leaderboard_id="gt-petrel-milford-first-pass",
         revision_note="First radar placement (-44.670258, 167.910088, 12 m mast). Found unwinnable by gt-flow (the stock PETREL locks after 5.3 s); kept for "
                       "comparison and listed after real_petrel_milford_r2, which the greybox flies instead."),
]

_LOCKED_PLACE_NOTE = ("Jake locked this place on 2026-11-09 (%s). The origin is the centre of the baked mission box (the floor header's mesh_origin). "
                      "Not marked confirmed: the exact reach and the picture at this location have not been reviewed.")
_LOCKED_HEIGHT_NOTE = ("The floor header's mesh_origin height: the Cesium World Terrain raster height at the box centre (WGS84 ellipsoidal). It only sets the georeference "
                       "frame; the floor mesh and every height use the baked absolute heights. Compared with the rendered terrain by the height probe (WORLD.md section 15).")
_PROBE_NOT_RUN = "NOT YET MEASURED when this file was generated: the height probe (WORLD.md section 15) compares the raster with the rendered terrain at the start and goal."
_NEW_ALIGNMENT_NOTE = ("Working tolerance 3 m, as for Milford; the real figure for this raster against the rendered terrain comes from the height probe "
                       "(WORLD.md section 15, run per mission with GT_PROBE_MISSION).")
_NEW_BASE = {
    "origin_confirmed": False, "place_note": "", "origin_height_m": None, "height_note": _LOCKED_HEIGHT_NOTE,
    "verified_note": _PROBE_NOT_RUN, "relay_note_suffix": "", "alignment_note": _NEW_ALIGNMENT_NOTE,
    "lock_from_header": True, "goal_radius_m": 40.0,
    "par_note_template": "gt-radar's par from the route: %(length).0f m at the %(cruise).0f m/s cruise it assumed is %(seconds).1f s. PLACEHOLDER, tune after playtest 1 "
                         "(the scripted runs in GREYBOX.md and WORLD.md section 15 say what the stock aircraft needs).",
}

# Jake's locked missions (2026-11-09), baked by gt-radar from Cesium World Terrain. They come first: the greybox flies the FIRST visible
# non-synthetic mission of an aircraft (GTChooseMissionIdForAircraft), so PETREL flies the Snake River and LANTERN flies Zion.
LOCKED_MISSIONS = [
    dict(_NEW_BASE,
         mission_id="real_petrel_snake", aircraft_id="PETREL", map_name="GT_Petrel_Snake", floor_name="real_petrel_snake",
         hidden=True, hidden_note="variant since 2026-11-09 (PLAN v0.8.4): Jake chose Na Pali for PETREL (vr_petrel_napali); Snake still flies by its exact id "
                                  "(Scripts/play_petrel.sh real_petrel_snake) and carries gt-radar2's gates TEST FIXTURE",
         floor_dir="Content/GroundTruthData/RadarFloor/real/real_petrel_snake", mission_file="real_petrel_snake.json",
         name="PETREL: Snake River, Hells Canyon (real terrain)", display_name="Hells Canyon, Snake River",
         terrain_type="river gorge (Cesium World Terrain)",          # neutral: route claims come from route_facts only
         leaderboard_id="gt-petrel-snake-first-pass",
         verified_note="height probe 2026-11-09 (Saved/GroundTruth/height_probe_real_petrel_snake_20261109-210717.json, standalone game, 60 of 60 points sampled in 0.9 s): "
                       "Cesium minus the baked ground raster mean -0.03 m, RMS 0.39 m, max 1.50 m; at the start -0.05 m, at the goal/relay -0.28 m, at the radar +0.05 m; "
                       "no mirror, per-tile flip or shift explains anything (best shift 0 m)",
         place_note=_LOCKED_PLACE_NOTE % "PETREL in Hells Canyon on the Snake River; the 5 m Cesium World Terrain raster, 1.25 km reach flying south",
         prewarm_distance_m=150.0, cruise_mps=25.0, corridor_level_agl_m=20.0,
         lighting={"time_zone": -8.0, "solar_time": 16.0, "day": 15, "month": 10, "year": 2026, "use_daylight_saving_time": False},
         revision_note="Replaces real_petrel_hells (baked on a tributary gully, not the river). The Snake River reach from gt-radar RADAR_FLOOR.md section 17: "
                       "1250 m, hidden start and finish, one exposed stretch of 310 m, no forced stretch. Lock {4.0 s, 0.5/s} and start height 22 m are gt-radar's "
                       "proposal from the exposure table; the corridor's width is read at the 20 m flight level. There is no flat dry land for the relay, so it "
                       "sits at river level at the route end."),
    dict(_NEW_BASE,
         mission_id="real_lantern_zion", aircraft_id="LANTERN", map_name="GT_Lantern_Zion", floor_name="real_lantern_zion",
         floor_dir="Content/GroundTruthData/RadarFloor/real/real_lantern_zion", mission_file="real_lantern_zion.json",
         name="LANTERN: Zion canyon country, slot canyon (real terrain)", display_name="Zion National Park, Utah",
         terrain_type="slot canyon (Cesium World Terrain)",          # neutral: route claims come from route_facts only
         leaderboard_id="gt-lantern-zion-first-pass", goal_radius_m=25.0,
         verified_note="height probe 2026-11-09 (Saved/GroundTruth/height_probe_real_lantern_zion_20261109-210728.json, standalone game, 60 of 60 points sampled in 0.9 s): "
                       "Cesium minus the baked ground raster mean -0.29 m, RMS 0.85 m, max 2.46 m; at the start +0.32 m, at the goal/relay -0.76 m, at the radar +0.15 m; "
                       "no mirror, per-tile flip or shift explains anything (best shift 0 m)",
         place_note=_LOCKED_PLACE_NOTE % "LANTERN in Zion canyon country; this is a tributary slot canyon near the Narrows (likely Orderville Canyon, unchecked), "
                    "NOT the Virgin River Narrows (RADAR_FLOOR.md 17.3)",
         prewarm_distance_m=60.0, cruise_mps=10.0, corridor_level_agl_m=9.0,
         lighting={"time_zone": -7.0, "solar_time": 16.0, "day": 15, "month": 10, "year": 2026, "use_daylight_saving_time": False},
         revision_note="2026-11-28: route moved out of the slot onto the mesa top south of the castle (Jake: the slot climb was too steep and the start faced a wall); 634 m, nearly level (ground 1963-1998 m, flight grade <= 0.11), start faces north along open mesa, 7 gates weave left/right and alternate 9-21 m AGL, floor >= 60 m above the line. Before that, 2026-11-19: goal and relay moved to the mesa rim (castle splat target there); the route now starts on a bench part way up the slot and climbs to the rim at no more than 0.36 grade, hidden from the radar throughout (RADAR_FLOOR.md section 21). Earlier text: the first LANTERN real mission: a run down a slot canyon near the Zion Narrows, 20 to 50 m wide with 150 to 270 m walls (gt-radar RADAR_FLOOR.md section 16). Lock {4.0 s, 0.5/s} and start height 9 m are gt-radar's proposal; the "
                       "corridor's width is read at the 9 m flight level. The slot is a V in the 5 m data, so nothing under about 10 m wide is claimed."),
] + [
    dict(_NEW_BASE,
         mission_id="real_petrel_hells", aircraft_id="PETREL", map_name="GT_Petrel_Hells", floor_name="real_petrel_hells",
         floor_dir="Content/GroundTruthData/RadarFloor/real/real_petrel_hells", mission_file="real_petrel_hells.json",
         name="PETREL: Hells Canyon gully (real terrain, superseded)", display_name="Hells Canyon gully",
         terrain_type="rugged gully on the canyon rim (Cesium World Terrain)",
         hidden=True, hidden_note="superseded by real_petrel_snake: it was baked on a tributary gully, not on the Snake River",
         leaderboard_id="gt-petrel-hells-first-pass",
         place_note=_LOCKED_PLACE_NOTE % "PETREL in Hells Canyon; this first bake landed on a tributary gully on the Idaho rim, not the river",
         prewarm_distance_m=150.0, cruise_mps=25.0, corridor_level_agl_m=20.0,
         lighting={"time_zone": -8.0, "solar_time": 16.0, "day": 15, "month": 10, "year": 2026, "use_daylight_saving_time": False},
         revision_note="Superseded by real_petrel_snake (RADAR_FLOOR.md section 16.1: the gully is not the river). Kept in missions.json, hidden, so the baked data and "
                       "its map name stay documented; it is not offered to a visitor and no map has been built for it."),
]

# The PETREL valley run (2026-11-09, PLAN v0.8.4: Jake chose Na Pali, Kauai). gt-radar2's bake (RADAR_FLOOR.md section 18) with its gates sidecar;
# listed FIRST so the greybox's first-visible-real-mission rule flies it for PETREL. Lock and start height come from the floor header's lock_proposal.
VALLEY_MISSIONS = [
    dict(_NEW_BASE,
         mission_id="vr_petrel_kauai_waimea", aircraft_id="PETREL", map_name="GT_Petrel_Waimea", floor_name="vr_petrel_kauai_waimea",
         floor_dir="Content/GroundTruthData/RadarFloor/real/vr_petrel_kauai_waimea", mission_file="vr_petrel_kauai_waimea.json",
         name="PETREL: Waimea Canyon valley run, Kauai (real terrain, valley run)", display_name="Waimea Canyon, Kauai",
         terrain_type="canyon valley run (Cesium World Terrain)",     # neutral: route claims come from the measured route_facts, never from this text
         leaderboard_id="gt-petrel-waimea-valley-run",
         place_note=_LOCKED_PLACE_NOTE % "PETREL in Waimea Canyon, Kauai; gt-radar2's valley-run bake that passes all 12 criteria (PLAN v0.8.8)",
         prewarm_distance_m=168.0, cruise_mps=28.0, corridor_level_agl_m=40.0,
         lighting={"time_zone": -10.0, "solar_time": 16.0, "day": 15, "month": 10, "year": 2026, "use_daylight_saving_time": False},
         # Gameplay shaping of the ILLUSTRATIVE floor (2026-11-13, GTFloorShape.h): the loader lowers the floor 10 m, opens two exposed crossings (caps: the floor is pulled down to
         # 36 and 34 m above ground within 70 m of the route between s0 and s1, fading out over 60 m) and keeps every gate 4 m hideable. 2026-11-29: the crossings sit at
         # s 90 to 220 (the start, so a pilot flying high is seen at once) and s 600 to 720 (mid-valley); the route is 850 m longer than when the old second crossing was placed.
         floor_extra={"gates_file": "vr_petrel_kauai_waimea_gates.json",
                      "shape": {"bias_m": -10.0, "min_agl_m": 14.0, "gate_clearance_m": 4.0, "gate_reach_m": 70.0,
                                "caps": [{"s0_m": 90.0, "s1_m": 220.0, "agl_m": 36.0, "half_width_m": 70.0, "ramp_m": 60.0},
                                         {"s0_m": 600.0, "s1_m": 720.0, "agl_m": 34.0, "half_width_m": 70.0, "ramp_m": 60.0}],
                                "note": "Gameplay shaping of the ILLUSTRATIVE floor (2026-11-13): the baked raster is untouched; the loader lowers the floor 10 m and opens two exposed "
                                        "crossings, and keeps every gate 4 m hideable (GTFloorShape.h). Radar floor stays synthetic."}},
         revision_note="gt-radar2 valley-run bake vr_petrel_kauai_waimea (RADAR_FLOOR.md section 18): 1500 m, par 53.6 s at 28 m/s, 6 optional gates "
                       "(groundtruth.gates/1 sidecar; re-offset as a slalom 2026-11-10); passed all 12 strict criteria by gt-radar2's report. Lock and start height are "
                       "gt-radar2's proposal (5.0 s, 0.5/s, 22 m). Route claims on the visitor screens come from the measured route_facts only. "
                       # WINDOWS-FIX 2026-11-29 (Jake: the substation splat had gaps against the terrain; then \"Petrel is too short, at least par 60 seconds\"):
                       "2026-11-29 (Windows PC): re-baked with Tools/radar_floor/waimea_extend.py. The relay moved to a shelf on the south wall of the canyon, "
                       "where the substation scan's own ground fits the terrain (2.5 m RMS; the old route end was 8.8 m RMS), and the route now starts 850 m "
                       "further up the same valley (the same smoothed flow line) so the run is 1,774 m, par 63.4 s, with 6 slalom gates (make_gates.py --slalom). "
                       "The radar is unchanged; its floor leaves the finish 30 to 36 m above ground (hidden for a pilot under 30 m, not at 40 m: the hidden-finish "
                       "criterion is waived and recorded in the mission file). WINDOWS_FIXES.md S5."),
]

# Na Pali: box fix pending, see PLAN v0.8.8. The re-bake put the radar outside the 1.9 km terrain box (a data fault; the schema rule stays), so it is kept
# OUT of missions.json until gt-radar2's bigger-box re-bake lands; then move it back into VALLEY_MISSIONS and regenerate.
PENDING_VALLEY_MISSIONS = [
    dict(_NEW_BASE,
         mission_id="vr_petrel_napali", aircraft_id="PETREL", map_name="GT_Petrel_NaPali", floor_name="vr_petrel_napali",
         floor_dir="Content/GroundTruthData/RadarFloor/real/vr_petrel_napali", mission_file="vr_petrel_napali.json",
         name="PETREL: Na Pali coast valley run, Kauai (real terrain, valley run)", display_name="Na Pali Coast, Kauai",
         terrain_type="coastal valley run (Cesium World Terrain)",     # neutral: route claims come from the measured route_facts, never from this text
         leaderboard_id="gt-petrel-napali-valley-run",
         place_note=_LOCKED_PLACE_NOTE % "PETREL on the Na Pali coast, Kauai; Jake chose it by eye from the wow-review frames (PLAN v0.8.4). The 10 m Cesium "
                    "World Terrain raster, a 1.5 km valley run flying west and down",
         prewarm_distance_m=168.0, cruise_mps=28.0, corridor_level_agl_m=40.0,
         lighting={"time_zone": -10.0, "solar_time": 16.0, "day": 15, "month": 10, "year": 2026, "use_daylight_saving_time": False},
         revision_note="The first valley-run mission (gt-radar2 RADAR_FLOOR.md section 18, bake vr_petrel_napali): 1500 m, 6 bends at 24 to 38 deg of bank at 28 m/s, "
                       "a 27 m crest and 233 m of fall, 6 optional gates (groundtruth.gates/1 sidecar). Known weak points from the bake: exposure only 12 percent at "
                       "40 m and a radar robust to 2 of 8 moves (it barely masks); gt-radar2 may re-bake the radar. Lock and start height are gt-radar2's proposal "
                       "(5.0 s, 0.5/s, 22 m). The relay sits at the route end (no flat spot in the 10 m data)."),
]

# The superseded Hells Canyon gully bake: listed last and hidden.
HIDDEN_LOCKED = LOCKED_MISSIONS[2:]
LOCKED_MISSIONS = LOCKED_MISSIONS[:2]
REAL_MISSIONS = VALLEY_MISSIONS + LOCKED_MISSIONS + MILFORD_MISSIONS + HIDDEN_LOCKED     # the file also lists the synthetic missions between the first two and the rest

# HALCYON's real mission (2026-11-28, Jake: Wadi Rum terrain "too flat and featureless", move it to the Swiss Alps around Lauterbrunnen / Jungfrau).
# Not part of build_document (Config/missions.json carries hand edits): write it with --splice real_halcyon_lauterbrunnen --replace real_halcyon_wadirum.
HALCYON_MISSIONS = [
    dict(_NEW_BASE,
         mission_id="real_halcyon_lauterbrunnen", aircraft_id="HALCYON", map_name="GT_Halcyon_WadiRum",  # shell map (editor runs only; georeference snaps per mission)
         floor_name="real_halcyon_lauterbrunnen",
         floor_dir="Content/GroundTruthData/RadarFloor/real/real_halcyon_lauterbrunnen", mission_file="real_halcyon_lauterbrunnen.json",
         name="HALCYON: Lauterbrunnen valley run (TR-03 EIGER SADDLE, Swiss Alps, real terrain)", display_name="Lauterbrunnen, Switzerland",
         pin_label="Lauterbrunnen, Switzerland", terrain_type="alpine valley run (Cesium World Terrain)",
         place_note="Jake chose the Swiss Alps around Lauterbrunnen / Jungfrau on 2026-11-28. The route is hand-routed off the Kleine Scheidegg saddle under "
                    "the Eiger, Moench and Jungfrau, dives by Wengernalp over Wengen, turns in a hairpin into the glacial trough and runs south past "
                    "the Staubbach falls to Stechelberg under the Breithorn and Jungfrau walls. Flown downhill: the uphill draft "
                    "needed more climb than the jet has at the Wengen cliff. Not marked confirmed: the picture has not been reviewed.",
         start_agl_m=120.0, start_agl_note="Design flight height is 120 m above the highest ground within 100 m; the start sits at that height over the Kleine Scheidegg saddle.",
         goal_radius_m=300.0, relay_note_suffix=" (Stechelberg on the valley floor, about 0.95 km, under the Breithorn / Jungfrau wall).",
         prewarm_distance_m=1266.0, cruise_mps=211.0, leaderboard_id="gt-halcyon-lauterbrunnen", lock={"seconds": 5.0, "decay_per_second": 0.5},
         lock_from_header=False,
         lighting={"time_zone": 1.0, "solar_time": 14.0, "day": 25, "month": 8, "year": 2026, "use_daylight_saving_time": False,
                   "clouds_bottom_km": 3.6, "clouds_height_km": 2.0,
                   # WINDOWS-FIX 2026-11-29: the baked height fog is authored for a level whose origin is near the ground; the georeference snaps to the 2,197 m anchor here, so the
                   # valley floor (the goal's ground, 962.36 m) is 1,235 m under it and the fog was ~60x denser than authored by the end. This moves the fog down to the goal's ground.
                   "fog_ref_height_m": 962.36},
         source_raster="Content/GroundTruthData/RadarFloor/real/lauterbrunnen_cwt_20000m_20m.fobhgt",
         revision_note="Tools/radar_floor/halcyon_mission.py valley (2026-11-28): hand-routed 12.5 km valley run (par 59.2 s at 211 m/s), every corner "
                       "an arc of 650 m radius, start on the Kleine Scheidegg saddle (2,110 m), down to 835 m in the trough, goal and relay at "
                       "Stechelberg. Radar set by hand below the 3,751 m summit south of the valley head (scripted pilots: 120 m above "
                       "the ground completes unseen, the stock height-hold is locked at about 24 s). Gates (halcyon_gates.py) sit on a climb/descent envelope the jet can fly. Clouds: base "
                       "3.6 km, 2 km thick (above the run, round the 4 km peaks). Replaces real_halcyon_wadirum."),
]


def splice(mission_id, replace_id=None):
    """Replace one mission entry of Config/missions.json in place (text splice, the rest of the file untouched)."""
    spec = [m for m in HALCYON_MISSIONS + REAL_MISSIONS if m["mission_id"] == mission_id][0]
    doc = build_real_mission(spec)
    if spec.get("pin_label"):
        doc = dict(list(doc.items())[:5] + [("pin_label", spec["pin_label"])] + list(doc.items())[5:])
    body = "\n".join("  " + line for line in render(doc).rstrip("\n").split("\n"))
    with open(CONFIG_PATH, "r") as handle:
        text = handle.read()
    old = replace_id or mission_id
    head = '  {\n   "mission_id": "%s",' % old
    start = text.find(head)
    if start < 0 or text.find(head, start + 1) >= 0:
        raise SystemExit("entry %s not found exactly once in %s" % (old, CONFIG_PATH))
    end = text.find("\n  }", start) + len("\n  }")
    with open(CONFIG_PATH, "w") as handle:
        handle.write(text[:start] + body + text[end:])
    print("spliced %s over %s in %s" % (mission_id, old, CONFIG_PATH))
    return 0


# Visitor-facing route claims (bends, a crest, a drop, exposed stretches, gates) are made ONLY from measured numbers (each real mission's route_facts,
# measured from its baked route profile) and only above these thresholds (2026-11-09, review: a hand-written "crest and a long drop" was not true for
# the interim route). gt-flow2's loader (GTGreyboxMission.h, GTRouteClaims) reads these from defaults.route_claims.
ROUTE_CLAIMS = {"crest_min_m": 15.0, "drop_min_m": 50.0, "bends_min": 3, "exposed_stretches_min": 1, "gates_min": 1,
                "note": "A claim is shown only when the mission's route_facts measures it at or above the threshold; a fact that is not measured is never claimed."}


def _route_facts(folder, files, mission_file):
    """Measured route facts from the baked route profile (ground and the exposed flag every step along the route) and, for bends, the bake's own
    skill metrics (mission config _design.skill_at_design). Crest: the highest hump of the ground along the route, as the lesser of the rise to it
    and the fall after it. Drop: the largest continuous fall of the ground. Exposed stretches: runs of the profile's exposed flag at least 40 m long."""
    import csv
    name = files.get("route_profile")
    if not name or not os.path.isfile(os.path.join(folder, name)):
        return None
    with open(os.path.join(folder, name), "r") as handle:
        rows = list(csv.DictReader(handle))
    if len(rows) < 3:
        return None
    s = [float(r["s_m"]) for r in rows]
    g = [float(r["ground_m"]) for r in rows]
    exposed = [r.get("exposed", "0") in ("1", "true", "True") for r in rows]
    crest = 0.0
    for j in range(len(g)):
        crest = max(crest, min(g[j] - min(g[:j + 1]), g[j] - min(g[j:])))
    drop, high = 0.0, g[0]
    for v in g:
        high = max(high, v)
        drop = max(drop, high - v)
    stretches, start = 0, None
    for i, e in enumerate(exposed + [False]):
        if e and start is None:
            start = s[i]
        elif not e and start is not None:
            if (s[i - 1] - start) >= 40.0:
                stretches += 1
            start = None
    facts = {"source": name, "crest_m": _round(crest, 1), "drop_m": _round(drop, 1), "exposed_stretches": stretches,
             "exposed_note": "the profile's exposed flag at its assumed flight height (header route.agl_m), stretches of 40 m or more"}
    skill = ((mission_file.get("_design") or {}).get("skill_at_design") or {})
    if "bends" in skill:
        facts["bends"] = int(skill["bends"])
        facts["bends_source"] = "gt-radar2 skill metrics at design (bends needing over 15 deg of bank at the design speed)"
    return facts


DEFAULTS = {
    "map_dir": "/Game/GroundTruth/Maps",
    "game_mode_class": "/Script/GroundTruth.GTGreyboxGameMode",
    "game_mode_note": "Optional. Class owned by gt-flow (WS5); the world script only sets it when the class loads, otherwise it logs a note.",
    "terrain": {
        "name": "Cesium World Terrain", "ion_asset_id": 1, "max_screen_space_error": 8.0, "create_physics_meshes": True,
        "note": "Floor, flight, altitude above ground and collision come from this terrain (baked rasters) and never from Google geometry. "
                "Physics meshes are on so the alignment check can trace the rendered terrain.",
    },
    "imagery": {
        "source": "bing_aerial", "ion_asset_id": 2,
        "alternatives": {"sentinel2": {"ion_asset_id": 3954}},
        "note": "Pick recorded in Docs/GroundTruth/WORLD.md section 3. Not verified at any mission location. Switch with imagery.source.",
    },
    "google_3d_tiles": {
        "ion_asset_id": 2275207, "role": "picture_only", "default_enabled": False,
        "uses_for_floor_flight_altitude_collision": False,
        "note": "Display only: no physics meshes, no tile caching by us, never queried. Absent from the map unless built with --variant google.",
    },
    "credential_source": "The Cesium ion credential is read by the GroundTruth module from the environment at run time and is never stored in this file, "
                         "in a map or in any asset.",
    "route_claims": ROUTE_CLAIMS,
}

FRAME_DOC = {
    "enu": "Local frame F at the floor header's mesh_origin (box centre): x east, y north, z up, metres. enu_m = [east, north].",
    "heights": "ground_abs_m and every absolute height are WGS84 ELLIPSOIDAL metres on the datum of the floor raster.",
    "frame_up": "A point with absolute height H at horizontal distance d from the frame origin has frame up = H - mesh_origin.height_m - d^2 / (2 R) "
                "(R = floor.earth_radius_m); the mesh carries the same convention.",
    "placement": "floor.anchor is where the floor header's mesh_origin sits in the world. world height = anchor.height_m + (absolute height - "
                 "header_mesh_origin.height_m) - curvature drop. For a native floor, anchor equals header_mesh_origin; a synthetic floor is "
                 "REHOSTED (translated to the placeholder origin, horizontally and vertically).",
    "unreal": "Unreal + Cesium georeference: X east, Y south, Z up, centimetres. UE = (east, -north, up) * 100 about the anchor; yaw = heading - 90.",
}


def _round(x, nd=3):
    return round(float(x), nd)


def _load_floor_header(mission_id):
    path = os.path.join(PROJECT, FLOOR_ROOT_REL, mission_id, mission_id + "_floor.json")
    with open(path, "r") as handle:
        return json.load(handle)


def _load_ground(mission_id):
    return geo.HeightGrid.from_file(os.path.join(PROJECT, FLOOR_ROOT_REL, mission_id, mission_id + "_ground.fobhgt"))


def _synthetic_terrain(kind, seed):
    sys.path.insert(0, RADAR_TOOL)
    try:
        from rfloor import synthetic  # noqa: E402
    finally:
        sys.path.remove(RADAR_TOOL)
    return synthetic.make(kind, seed)


def _ground_at(grid, frame, east, north):
    lat, lon, _ = frame.enu_to_llh(east, north, 0.0)
    value = grid.sample(lon, lat)
    if value is None:
        raise ValueError("ground raster has no sample at ENU (%.1f, %.1f)" % (east, north))
    return float(value)


def _radar_block(header, radar_enu):
    """The radar entry. max_range_m is gameplay metadata only; gt-radar's newer floors carry null (no range chosen), and then the key is left out
    (the loader reads a missing range as 0 = unknown) instead of inventing one."""
    block = {"enu_m": [_round(radar_enu[0], 1), _round(radar_enu[1], 1)], "antenna_height_m": header["radar"]["antenna_height_m"],
             "ground_abs_m": header["radar"]["ground_elevation_m"], "antenna_abs_m": header["radar"]["antenna_absolute_m"]}
    if header["radar"].get("max_range_m") is not None:
        block["max_range_m"] = header["radar"]["max_range_m"]
    return block


def build_mission(spec):
    mission_id = spec["mission_id"]
    header = _load_floor_header(mission_id)
    ground = _load_ground(mission_id)
    mo = header["mesh_origin"]
    frame = geo.EnuFrame(mo["lat"], mo["lon"], mo["height_m"])
    with open(os.path.join(RADAR_TOOL, "missions", mission_id + ".json"), "r") as handle:
        seed = json.load(handle)["terrain"]["seed"]
    terrain = _synthetic_terrain(spec["terrain_kind"], seed)
    xs, ys = terrain.route(spec["route_spacing_m"])
    route = [[_round(x, 1), _round(y, 1)] for x, y in zip(xs, ys)]
    length = geo.route_length_m(route)
    heading = geo.heading_deg_from_vector(route[1][0] - route[0][0], route[1][1] - route[0][1])
    start, goal = route[0], route[-1]
    radar_enu = header["radar"]["enu_from_mesh_origin_m"]
    origin = spec["origin"]
    stats = header["stats"]
    lod0, lod1 = header["meshes"]["lod0"], header["meshes"]["lod1"]
    cell = header["grid"]["requested_cell_m"]
    folder = "%s/%s" % (FLOOR_ROOT_REL, mission_id)

    def pt(enu):
        return {"enu_m": [_round(enu[0], 1), _round(enu[1], 1)], "ground_abs_m": _round(_ground_at(ground, frame, enu[0], enu[1]), 2)}

    return {
        "mission_id": mission_id,
        "aircraft_id": spec["aircraft_id"],
        "name": spec["name"],
        "synthetic": True,
        "status": "placeholder",
        "label": SYNTH_LABEL,
        "map": "%s/%s" % (DEFAULTS["map_dir"], spec["map_name"]),
        "map_google_variant": "%s/%s_Google" % (DEFAULTS["map_dir"], spec["map_name"]),
        "terrain_type": spec["terrain_type"],
        "origin": {"lat": origin["lat"], "lon": origin["lon"], "height_m": origin["height_m"], "confirmed": False,
                   "place_note": origin["place_note"], "height_note": origin["height_note"]},
        "terrain_box": {"size_m": header["grid"]["requested_box_m"], "floor_cell_m": cell, "mesh_cell_m": cell * lod0["stride"],
                        "lod1_cell_m": cell * lod1["stride"]},
        "floor": {
            "dir": folder,
            "header": mission_id + "_floor.json",
            "floor_raster": mission_id + "_floor.fobhgt",
            "ground_raster": mission_id + "_ground.fobhgt",
            "mesh_lod0": mission_id + "_floor_lod0.glb",
            "mesh_lod1": mission_id + "_floor_lod1.glb",
            "content_hash": header["content_hash"],
            "earth_radius_m": header["curvature"]["earth_radius_m"],
            "header_mesh_origin": {"lat": mo["lat"], "lon": mo["lon"], "height_m": mo["height_m"]},
            "anchor": {"lat": origin["lat"], "lon": origin["lon"], "height_m": origin["height_m"], "placement": "rehosted"},
            "floor_abs_min_m": stats["floor_abs_m"]["min"], "floor_abs_max_m": stats["floor_abs_m"]["max"],
        },
        "radar": _radar_block(header, radar_enu),
        "start": dict(pt(start), heading_deg=_round(heading, 1), agl_m=spec["start_agl_m"],
                      agl_note="Mirrors the aircraft's StartAglM in Flight/GTAircraft.cpp; the flow code may override it."),
        "goal": dict(pt(goal), radius_m=spec["goal_radius_m"], radius_note="PLACEHOLDER, tune with the aircraft's speed."),
        "route_enu_m": route,
        "route_length_m": _round(length, 1),
        "relay": dict(pt(goal), site_note="SYNTHETIC: placed at the route end. A real mission needs a flat pad found in the location review.",
                      prewarm={"trigger_distance_m": spec["prewarm_distance_m"], "measured": False,
                               "basis": "6 s at the aircraft's cruise speed (%.0f m/s), NOT a measured tile load time; slow aircraft need a larger "
                                        "distance than speed x time once load time is measured." % spec["cruise_mps"]}),
        "par_seconds": spec["par_seconds"],
        "par_note": "PLACEHOLDER from the measured scripted runs in FLIGHT.md (PETREL 58.1 s at cruise, 45.7 s at 1.28x; LANTERN 69.0 s; HALCYON 48.8 s); "
                    "tune after playtest 1.",
        "run_limit_s": 150.0,
        "leaderboard_id": "gt-%s-synthetic" % spec["aircraft_id"].lower(),
        "picture": {"source": "cesium_world_terrain_imagery", "imagery_source": "bing_aerial", "google_3d_tiles": False,
                    "note": "Picture source is chosen in the location review; none is chosen yet."},
        "lighting": spec["lighting"],
        "alignment_check": {"tolerance_m": 1.0, "point_count": 5, "expected_to_match_rendered_terrain": False,
                            "note": "Synthetic ground is fictional, so differences to the rendered Cesium World Terrain are meaningless. The floor-mesh "
                                    "placement check (mesh against raster) is still meaningful. Real floors baked from Cesium World Terrain set this to true."},
    }


def build_real_mission(spec):
    """A mission whose floor was baked from a real Cesium World Terrain raster (native placement). Needs only the baked header, the ground
    raster, the gt-radar mission file (route as lon/lat) and the raster's .source.json credit (already copied into the header)."""
    mission_id = spec["mission_id"]
    folder = os.path.join(PROJECT, spec["floor_dir"])
    name = spec["floor_name"]
    with open(os.path.join(folder, name + "_floor.json"), "r") as handle:
        header = json.load(handle)
    ground = geo.HeightGrid.from_file(os.path.join(folder, name + "_ground.fobhgt"))
    with open(os.path.join(RADAR_TOOL, "missions", spec["mission_file"]), "r") as handle:
        mission_file = json.load(handle)
    mo = header["mesh_origin"]
    frame = geo.EnuFrame(mo["lat"], mo["lon"], mo["height_m"])

    def enu(lon, lat):
        e, n, _u = frame.llh_to_enu(lat, lon, mo["height_m"])
        return [_round(e, 1), _round(n, 1)]
    route = [enu(lon, lat) for lon, lat in mission_file["route"]["polyline_lonlat"]]
    length = geo.route_length_m(route)
    heading = geo.heading_deg_from_vector(route[1][0] - route[0][0], route[1][1] - route[0][1])
    start, goal = route[0], route[-1]
    radar_enu = header["radar"]["enu_from_mesh_origin_m"]
    stats = header["stats"]
    lod0, lod1 = header["meshes"]["lod0"], header["meshes"]["lod1"]
    cell = header["grid"]["requested_cell_m"]
    files = header["files"]

    def pt(enu_pair):
        return {"enu_m": list(enu_pair), "ground_abs_m": _round(_ground_at(ground, frame, enu_pair[0], enu_pair[1]), 2)}

    attribution = header["attribution"]["text"]
    source = header["terrain_source"]
    proposal = header.get("lock_proposal", {})
    start_agl = spec["start_agl_m"] if "start_agl_m" in spec else proposal.get("start_agl_m", 40.0)
    lock = spec.get("lock") or ({"seconds": proposal["seconds"], "decay_per_second": proposal["decay_per_second"]} if spec.get("lock_from_header") else None)
    origin_height = spec["origin_height_m"] if spec.get("origin_height_m") is not None else mo["height_m"]
    par_seconds = spec["par_seconds"] if "par_seconds" in spec else mission_file["par_time_s"]
    raster = spec.get("source_raster") or "Content/GroundTruthData/RadarFloor/real/" + source["file"]
    doc = {
        "mission_id": mission_id,
        "aircraft_id": spec["aircraft_id"],
        "name": spec["name"],
        "synthetic": False,
        "status": spec.get("status", "real_first_pass"),
        "label": REAL_LABEL,
        "map": "%s/%s" % (DEFAULTS["map_dir"], spec["map_name"]),
        "map_google_variant": "%s/%s_Google" % (DEFAULTS["map_dir"], spec["map_name"]),
        "terrain_type": spec["terrain_type"],
        "revision_note": spec["revision_note"],
        "attribution": attribution,
        "terrain_source": {"name": "Cesium World Terrain", "ion_asset_id": 1, "quantized_mesh_level": source.get("level"),
                           "raster": raster, "raster_sha256": source.get("sha256"),
                           "vertical_datum": "WGS84 ellipsoidal metres",
                           "verified_against_rendered_terrain": spec["verified_note"]},
        "origin": {"lat": mo["lat"], "lon": mo["lon"], "height_m": origin_height, "confirmed": spec["origin_confirmed"],
                   "place_note": spec["place_note"], "height_note": spec["height_note"]},
        "terrain_box": {"size_m": header["grid"]["requested_box_m"], "floor_cell_m": cell, "mesh_cell_m": cell * lod0["stride"],
                        "lod1_cell_m": cell * lod1["stride"]},
        "floor": {
            "dir": spec["floor_dir"],
            "header": name + "_floor.json",
            "floor_raster": files["floor"],
            "ground_raster": files["ground"],
            "mesh_lod0": files["mesh_lod0"],
            "mesh_lod1": files["mesh_lod1"],
            "content_hash": header["content_hash"],
            "earth_radius_m": header["curvature"]["earth_radius_m"],
            "header_mesh_origin": {"lat": mo["lat"], "lon": mo["lon"], "height_m": mo["height_m"]},
            "anchor": {"lat": mo["lat"], "lon": mo["lon"], "height_m": mo["height_m"], "placement": "native"},
            "floor_abs_min_m": stats["floor_abs_m"]["min"], "floor_abs_max_m": stats["floor_abs_m"]["max"],
        },
        "radar": _radar_block(header, radar_enu),
        "start": dict(pt(start), heading_deg=_round(heading, 1), agl_m=start_agl,
                      agl_note=spec.get("start_agl_note", "The gt-radar route profile assumes 40 m above the highest ground within 100 m; the greybox lowers the start if it would begin exposed.")),
        "goal": dict(pt(goal), radius_m=spec["goal_radius_m"], radius_note="PLACEHOLDER, tune with the aircraft's speed."),
        "route_enu_m": route,
        "route_length_m": _round(length, 1),
        "relay": dict(pt(goal), site_note=mission_file["relay"]["note"] + spec["relay_note_suffix"],
                      prewarm={"trigger_distance_m": spec["prewarm_distance_m"], "measured": False,
                               "basis": "6 s at the aircraft's cruise speed (%.0f m/s), NOT a measured tile load time." % spec["cruise_mps"]}),
        "par_seconds": par_seconds,
        "par_note": spec.get("par_note") or spec["par_note_template"] % {"length": length, "cruise": spec["cruise_mps"], "seconds": length / spec["cruise_mps"]},
        "run_limit_s": 150.0,
        "leaderboard_id": spec["leaderboard_id"],
        "picture": {"source": "cesium_world_terrain_imagery", "imagery_source": "bing_aerial", "google_3d_tiles": False,
                    "note": "Cesium World Terrain plus Bing Maps Aerial imagery. Google Photorealistic 3D Tiles stay off (picture only, only via --variant google)."},
        "lighting": spec["lighting"],
        "alignment_check": {"tolerance_m": 3.0, "point_count": 5, "expected_to_match_rendered_terrain": True,
                            "note": spec["alignment_note"]},
    }
    if spec.get("floor_extra"):
        doc["floor"].update(spec["floor_extra"])   # WINDOWS-FIX 2026-11-29: floor keys the baked header does not carry (gates_file, shape: GTFloorShape.h), so a regenerated entry keeps them
    if lock:
        doc["lock"] = dict(lock)                   # optional per-mission lock tuning, read by gt-flow's loader (GTGreyboxMission.h)
    if spec.get("hidden"):
        doc["hidden"] = True                       # superseded: not offered, not chosen by aircraft, still loadable by its exact id
        doc["hidden_note"] = spec["hidden_note"]
    if spec.get("display_name"):
        doc["display_name"] = spec["display_name"]
    if files.get("corridor"):
        doc["floor"]["corridor_file"] = files["corridor"]
        doc["floor"]["corridor_level_agl_m"] = spec["corridor_level_agl_m"]
    facts = _route_facts(folder, files, mission_file)
    if facts:
        doc["route_facts"] = facts
    if files.get("gates"):
        # Optional gates (groundtruth.gates/1, RADAR_FLOOR.md 18), read by gt-flow2's loader (GTGreyboxMission.h, GTLoadGates). Without this field
        # the loader still finds the sidecar <floor.dir>/<mission_id>_gates.json.
        doc["floor"]["gates_file"] = files["gates"]
    return doc

# ---------------------------------------------------------------------------------------------------------------------------------------------------------
# TERRAIN RUN ARCADE, longer missions (ARCADE.md feature 8, 2026-12-07).
#
#   python -B world_gen_missions.py --arcade --write     # (re)write Content/GroundTruthData/Arcade/missions_arcade.json
#   python -B world_gen_missions.py --arcade --check     # regenerate in memory and compare (exit 1 on drift)
#   python -B world_gen_missions.py --arcade --print
#
# The arcade flies the booth's places, with the booth's mission ids, goals, relays and scan finales, on routes of 4 to 6 minutes. Config/missions.json is NOT written
# by this mode (it stays the booth's file and it carries hand edits: do not run a plain --write on it). The long missions are their own file, an OVERLAY: at start-up the
# arcade build swaps each entry in for the booth entry with the same mission_id (Source/GroundTruth/Arcade/GTArcadeMissions.h, GTMissionsDocumentHook).
#
# Each entry is the booth's own entry from Config/missions.json (so a booth change is inherited by the next --arcade --write) with the route, start, floor files, frame,
# par, clock and checkpoints of the arcade bake: Content/GroundTruthData/RadarFloor/arcade/<mission_id>/ baked from Tools/radar_floor/missions_arcade/<mission_id>.json by
# Tools/radar_floor/arcade_petrel_route.py, arcade_lantern_routes.py and arcade_halcyon_route.py. The goal and the relay are the booth's own points, carried into the
# arcade bake's frame through lon/lat. A mission whose arcade bake is missing is left out (the booth mission then flies in the arcade too) and named on stderr.
#
# Checkpoints and the countdown clock (Flight/GTMission.h FGTCheckpoint): the route is cut into legs of about ARCADE_CLOCK["leg_s"] at the mission's pace, each cut moved
# to the nearest gate so a ring stands at every checkpoint. The clock starts with factor x the first leg's time at pace plus the grace; each checkpoint adds factor x the
# next leg's time. run_limit_s is the clock plus every bonus: the hard limit, which the flow's Fly cap follows (Arcade/GTArcadeNightjar.h FlyHardCapFor).
ARCADE_PATH = os.path.join(PROJECT, "Content", "GroundTruthData", "Arcade", "missions_arcade.json")
ARCADE_FLOOR_ROOT_REL = "Content/GroundTruthData/RadarFloor/arcade"
ARCADE_CLOCK = {"factor": 1.5, "grace_s": 20.0, "leg_s": 65.0, "last_checkpoint_before_end": 0.08}
# pace_mps: the speed the clock assumes: each aircraft's cruise (LANTERN 10 of its 14 top; PETREL 28; HALCYON 165: its par is at 211, boost). With the 1.5 factor a pilot
# who averages two thirds of cruise still makes every checkpoint. The HUD does not show the clock yet: keep it generous until it does.
# checkpoint_radius_m: plan-view radius of a checkpoint, wide enough for the valley or street it stands in.
ARCADE_MISSIONS = [
    {"mission_id": "real_lantern_manhattan", "pace_mps": 10.0, "checkpoint_radius_m": 60.0, "target_s": 105.0},
    {"mission_id": "real_lantern_zion", "pace_mps": 10.0, "checkpoint_radius_m": 90.0, "target_s": 105.0},
    {"mission_id": "vr_petrel_kauai_waimea", "pace_mps": 28.0, "checkpoint_radius_m": 220.0, "target_s": 110.0},
    {"mission_id": "real_halcyon_lauterbrunnen", "pace_mps": 165.0, "checkpoint_radius_m": 900.0, "target_s": 90.0,
     "start_agl_m": 350.0, "start_agl_note": "Arcade launch clearance above the shortened Grindelwald start, before the terrain rises ahead."},
]
# target_s (2026-12-15, Jake: single-player missions feel too long, the average should be about 2 minutes): the mission is flown from a START CLOSER TO THE FINALE. The bake's route
# stays whole (the floor, the meshes and the corridor are untouched); the overlay drops the first part of it, so the route is the LAST target_s x par speed metres (the par speed is
# the booth mission's: route / par). The new start is half a gate spacing (at least 5 s at pace, at most 80% of the gap) before the first gate that stays; the gates before it are dropped. The finale, the goal and the
# scan are exactly the booth's. The bake's full gate list is kept beside the trimmed one as <mission_id>_gates_full.json (the generator reads it and writes the trimmed <mission_id>_gates.json).
# A mission without target_s is not trimmed.
ARCADE_GATE_FILES = {}   # path -> text, filled by build_arcade_mission, written by --write and compared by --check


def _arcade_arcs(route):
    arcs = [0.0]
    for a, b in zip(route[:-1], route[1:]):
        arcs.append(arcs[-1] + ((b[0] - a[0]) ** 2 + (b[1] - a[1]) ** 2) ** 0.5)
    return arcs


def _arcade_point_at(route, arcs, s):
    s = min(max(s, 0.0), arcs[-1])
    i = 1
    while i < len(arcs) - 1 and arcs[i] < s:
        i += 1
    span = arcs[i] - arcs[i - 1]
    f = (s - arcs[i - 1]) / span if span > 1e-9 else 0.0
    return [_round(route[i - 1][0] + (route[i][0] - route[i - 1][0]) * f, 1), _round(route[i - 1][1] + (route[i][1] - route[i - 1][1]) * f, 1)]


def _arcade_checkpoints(spec, route, gate_arcs, legs_named):
    """Checkpoints (s_m, enu_m, radius_m, bonus_s, gate_index, name) and the start clock. gate_arcs: each gate's s_m in the loader's order (sorted by s_m)."""
    arcs = _arcade_arcs(route)
    length, pace = arcs[-1], spec["pace_mps"]
    legs = max(2, int(round(length / pace / ARCADE_CLOCK["leg_s"])))
    last = length * (1.0 - ARCADE_CLOCK["last_checkpoint_before_end"])
    cuts, used = [], set()
    for k in range(1, legs):
        target = length * k / legs
        best = None
        for i, s in enumerate(gate_arcs):
            if i in used or s >= last or (cuts and s <= cuts[-1][0] + 0.25 * length / legs):
                continue
            if best is None or abs(s - target) < abs(gate_arcs[best] - target):
                best = i
        if best is not None and abs(gate_arcs[best] - target) <= 0.4 * length / legs:
            used.add(best)
            cuts.append((gate_arcs[best], best))
        else:
            cuts.append((target, -1))
    bounds = [0.0] + [c[0] for c in cuts] + [length]
    times = [(bounds[i + 1] - bounds[i]) / pace for i in range(len(bounds) - 1)]
    clock = float(round(ARCADE_CLOCK["factor"] * times[0] + ARCADE_CLOCK["grace_s"]))
    points = []
    for n, (s, gate) in enumerate(cuts):
        name = "Checkpoint %d" % (n + 1)
        for leg in legs_named or []:
            if leg.get("from_s_m") is not None and abs(leg["from_s_m"] - s) <= 0.2 * length / legs and leg.get("name"):
                name = leg["name"]
        points.append({"s_m": _round(s, 1), "enu_m": _arcade_point_at(route, arcs, s), "radius_m": spec["checkpoint_radius_m"],
                       "bonus_s": float(round(ARCADE_CLOCK["factor"] * times[n + 1])), "gate_index": gate, "name": name})
    return points, clock


def build_arcade_mission(spec, booth):
    """One long mission: the booth's entry with the arcade bake's route, frame, floor files, par, clock and checkpoints. None when the bake is not there."""
    import copy
    mission_id = spec["mission_id"]
    folder_rel = "%s/%s" % (ARCADE_FLOOR_ROOT_REL, mission_id)
    folder = os.path.join(PROJECT, folder_rel)
    header_path = os.path.join(folder, mission_id + "_floor.json")
    config_path = os.path.join(RADAR_TOOL, "missions_arcade", mission_id + ".json")
    if not (os.path.isfile(header_path) and os.path.isfile(config_path)):
        return None
    with open(header_path, "r") as handle:
        header = json.load(handle)
    with open(config_path, "r") as handle:
        config = json.load(handle)
    files = header["files"]
    ground = geo.HeightGrid.from_file(os.path.join(folder, files["ground"]))
    mo = header["mesh_origin"]
    frame = geo.EnuFrame(mo["lat"], mo["lon"], mo["height_m"])
    bmo = booth["floor"]["header_mesh_origin"]
    booth_frame = geo.EnuFrame(bmo["lat"], bmo["lon"], bmo["height_m"])
    same_frame = abs(mo["lat"] - bmo["lat"]) < 1e-9 and abs(mo["lon"] - bmo["lon"]) < 1e-9

    def enu(lon, lat):
        e, n, _u = frame.llh_to_enu(lat, lon, mo["height_m"])
        return [_round(e, 1), _round(n, 1)]

    def rehost(pair):
        """A booth point (the booth frame's ENU) in the arcade bake's frame."""
        if same_frame:
            return list(pair)
        lat, lon, _h = booth_frame.enu_to_llh(pair[0], pair[1], 0.0)
        return enu(lon, lat)

    def pt(pair):
        return {"enu_m": list(pair), "ground_abs_m": _round(_ground_at(ground, frame, pair[0], pair[1]), 2)}

    route = [enu(lon, lat) for lon, lat in config["route"]["polyline_lonlat"]]
    goal, relay = rehost(booth["goal"]["enu_m"]), rehost(booth["relay"]["enu_m"])
    miss = ((route[-1][0] - goal[0]) ** 2 + (route[-1][1] - goal[1]) ** 2) ** 0.5
    if miss > 6.0:
        raise SystemExit("%s: the arcade route ends %.1f m from the booth goal (the finale must not move)" % (mission_id, miss))
    route[-1] = list(goal)
    length = geo.route_length_m(route)
    par_speed = booth["route_length_m"] / booth["par_seconds"]
    cut = 0.0
    gates_path = os.path.join(folder, mission_id + "_gates.json")
    gates_full_path = os.path.join(folder, mission_id + "_gates_full.json")
    gates_doc = None
    if os.path.isfile(gates_full_path) or os.path.isfile(gates_path):
        with open(gates_full_path if os.path.isfile(gates_full_path) else gates_path, "r") as handle:
            gates_doc = json.load(handle)
    if spec.get("target_s") and gates_doc and length > spec["target_s"] * par_speed + 1.0:
        s_first = sorted(float(g.get("s_m", 0.0)) for g in gates_doc["gates"])
        want = length - spec["target_s"] * par_speed
        k = next((i for i, s in enumerate(s_first) if s >= want), len(s_first) - 1)
        spacing = s_first[k] - (s_first[k - 1] if k > 0 else 0.0)
        lead = min(max(0.5 * spacing, 60.0, 5.0 * spec["pace_mps"]), max(0.8 * spacing, 60.0))   # at least 5 s at pace before the first ring, never past 80% of the gap
        cut = max(0.0, s_first[k] - lead)
        arcs0 = _arcade_arcs(route)
        route = [_arcade_point_at(route, arcs0, cut)] + [list(p) for p, a in zip(route, arcs0) if a > cut + 1.0]
        length = geo.route_length_m(route)
        kept = []
        for g in sorted(gates_doc["gates"], key=lambda g: float(g.get("s_m", 0.0))):
            if float(g.get("s_m", 0.0)) >= cut:
                kept.append(dict(g, s_m=_round(float(g["s_m"]) - cut, 1), id=len(kept) + 1))
        trimmed = dict(gates_doc, gates=kept, count=len(kept))
        ARCADE_GATE_FILES[gates_path] = render(trimmed)
    heading = geo.heading_deg_from_vector(route[1][0] - route[0][0], route[1][1] - route[0][1])
    lod0, lod1 = header["meshes"]["lod0"], header["meshes"]["lod1"]
    cell = header["grid"]["requested_cell_m"]
    stats = header["stats"]
    source = header["terrain_source"]
    notes = config.get("arcade") or {}

    gates_name = mission_id + "_gates.json"
    gate_arcs = []
    if gates_doc:
        src = json.loads(ARCADE_GATE_FILES[gates_path]) if gates_path in ARCADE_GATE_FILES else gates_doc
        gate_arcs = sorted(float(g.get("s_m", 0.0)) for g in src["gates"])
    legs_named = [dict(l, from_s_m=l["from_s_m"] - cut) for l in (notes.get("legs") or []) if l.get("from_s_m") is not None and l["from_s_m"] - cut >= -1.0 and l.get("name") != "booth route"] if cut > 0.0 else notes.get("legs")
    checkpoints, clock = _arcade_checkpoints(spec, route, gate_arcs, legs_named)

    doc = copy.deepcopy(booth)
    doc["revision_note"] = "TERRAIN RUN ARCADE long mission (Scripts/world_gen_missions.py --arcade): " + notes.get("note", "") + " Booth entry: " + booth.get("revision_note", "")
    doc["terrain_source"] = dict(booth["terrain_source"], raster="Content/GroundTruthData/RadarFloor/real/" + source["file"], raster_sha256=source.get("sha256"),
                                 quantized_mesh_level=source.get("level"))
    doc["origin"] = dict(booth["origin"], lat=mo["lat"], lon=mo["lon"], height_m=booth["origin"]["height_m"] if same_frame else mo["height_m"])
    doc["terrain_box"] = {"size_m": header["grid"]["requested_box_m"], "floor_cell_m": cell, "mesh_cell_m": cell * lod0["stride"], "lod1_cell_m": cell * lod1["stride"]}
    floor = {k: v for k, v in booth["floor"].items() if k not in ("shape", "gates_file", "corridor_file")}   # shape: the booth route's own s positions; not carried
    floor.update({"dir": folder_rel, "header": mission_id + "_floor.json", "floor_raster": files["floor"], "ground_raster": files["ground"],
                  "mesh_lod0": files["mesh_lod0"], "mesh_lod1": files["mesh_lod1"], "content_hash": header["content_hash"],
                  "earth_radius_m": header["curvature"]["earth_radius_m"],
                  "header_mesh_origin": {"lat": mo["lat"], "lon": mo["lon"], "height_m": mo["height_m"]},
                  "anchor": {"lat": mo["lat"], "lon": mo["lon"], "height_m": mo["height_m"], "placement": "native"},
                  "floor_abs_min_m": stats["floor_abs_m"]["min"], "floor_abs_max_m": stats["floor_abs_m"]["max"]})
    if files.get("corridor"):
        floor["corridor_file"] = files["corridor"]
    else:
        floor.pop("corridor_level_agl_m", None)
    if gate_arcs:
        floor["gates_file"] = gates_name
    doc["floor"] = floor
    doc["radar"] = _radar_block(header, header["radar"]["enu_from_mesh_origin_m"])
    doc["start"] = dict(booth["start"], **pt(route[0]))
    doc["start"]["heading_deg"] = _round(heading, 1)
    if notes.get("start_agl_m"):
        doc["start"]["agl_m"] = notes["start_agl_m"]
    if "start_agl_m" in spec:
        doc["start"]["agl_m"] = spec["start_agl_m"]
        doc["start"]["agl_note"] = spec["start_agl_note"]
    doc["goal"] = dict(booth["goal"], **pt(goal))
    doc["relay"] = dict(booth["relay"], **pt(relay))
    doc["route_enu_m"] = route
    doc["route_length_m"] = _round(length, 1)
    doc["par_seconds"] = _round(length / par_speed, 1)
    doc["par_note"] = "ARCADE: route length %.0f m at the booth mission's par speed, %.1f m/s (the booth's %.0f m in %.1f s)." % (
        length, par_speed, booth["route_length_m"], booth["par_seconds"])
    doc["run_limit_s"] = clock + sum(c["bonus_s"] for c in checkpoints)
    facts = _route_facts(folder, files, config)
    if facts:
        doc["route_facts"] = facts
    else:
        doc.pop("route_facts", None)
    doc["arcade"] = {"long_mission": True, "clock_s": clock, "checkpoints": checkpoints, "pace_mps": spec["pace_mps"],
                     "clock_rule": "start clock = %.1f x the first leg at pace + %.0f s; each checkpoint adds %.1f x the next leg at pace; run_limit_s is their sum" % (
                         ARCADE_CLOCK["factor"], ARCADE_CLOCK["grace_s"], ARCADE_CLOCK["factor"]),
                     "seconds_at_pace": _round(length / spec["pace_mps"], 1), "gates": len(gate_arcs), "legs": notes.get("legs"), "trim_start_m": _round(cut, 1),
                     "booth": {"route_length_m": booth["route_length_m"], "par_seconds": booth["par_seconds"], "run_limit_s": booth.get("run_limit_s")},
                     "bake_config": "Tools/radar_floor/missions_arcade/%s.json" % mission_id}
    return doc


def build_arcade_document():
    with open(CONFIG_PATH, "r") as handle:
        booth_missions = {m["mission_id"]: m for m in json.load(handle)["missions"]}
    missions = []
    for spec in ARCADE_MISSIONS:
        booth = booth_missions.get(spec["mission_id"])
        doc = build_arcade_mission(spec, booth) if booth else None
        if doc is None:
            sys.stderr.write("arcade: %s has no arcade bake (or no booth entry); it keeps its booth mission\n" % spec["mission_id"])
            continue
        missions.append(doc)
    return {
        "schema": "groundtruth.missions_arcade/1",
        "label": REAL_LABEL,
        "generated_by": "Scripts/world_gen_missions.py --arcade --write (edit ARCADE_MISSIONS / ARCADE_CLOCK there, or re-bake a route under Tools/radar_floor, then --arcade --write)",
        "note": "TERRAIN RUN ARCADE long missions. An overlay: each entry replaces the entry of Config/missions.json with the same mission_id in the arcade build "
                "(Source/GroundTruth/Arcade/GTArcadeMissions.h). Config/missions.json itself is the booth's and is not changed.",
        "missions": missions,
    }


def build_document():
    return {
        "schema": "groundtruth.missions/1",
        "label": SYNTH_LABEL,
        "generated_by": "Scripts/world_gen_missions.py (edit the MISSIONS table there, then --write)",
        "frame": FRAME_DOC,
        "defaults": DEFAULTS,
        # Order matters (the greybox flies the FIRST visible real mission of an aircraft): the locked missions, the synthetic placeholders, then the
        # older real revisions and the hidden ones.
        "missions": [build_real_mission(m) for m in VALLEY_MISSIONS] + [build_real_mission(m) for m in LOCKED_MISSIONS] + [build_mission(m) for m in MISSIONS]
                    + [build_real_mission(m) for m in MILFORD_MISSIONS] + [build_real_mission(m) for m in HIDDEN_LOCKED],
    }


_NUMBER_LIST = re.compile(r"\[\s*(-?\d[^\[\]{}\"]*?)\s*\]")


def render(doc):
    """Stable JSON, indent 1, with arrays of plain numbers collapsed onto one line (routes stay readable)."""
    text = json.dumps(doc, indent=1, ensure_ascii=True)
    text = _NUMBER_LIST.sub(lambda m: "[" + re.sub(r"\s*\n\s*", " ", m.group(1)) + "]", text)
    return text + "\n"


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    group = parser.add_mutually_exclusive_group(required=True)
    group.add_argument("--check", action="store_true")
    group.add_argument("--write", action="store_true")
    group.add_argument("--print", dest="show", action="store_true")
    group.add_argument("--splice", metavar="MISSION_ID", help="rebuild one real mission (e.g. HALCYON_MISSIONS) and splice it into Config/missions.json")
    parser.add_argument("--replace", metavar="OLD_ID", help="with --splice: the entry to replace (default: the same id)")
    parser.add_argument("--arcade", action="store_true",
                        help="TERRAIN RUN ARCADE: work on Content/GroundTruthData/Arcade/missions_arcade.json (the long missions' overlay) instead of Config/missions.json")
    args = parser.parse_args(argv)
    if args.splice:
        if args.arcade:
            parser.error("--splice edits Config/missions.json; it cannot be combined with --arcade")
        return splice(args.splice, args.replace)
    path = ARCADE_PATH if args.arcade else CONFIG_PATH
    text = render(build_arcade_document() if args.arcade else build_document())
    if args.show:
        sys.stdout.write(text)
        return 0
    if args.write:
        if args.arcade:
            os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "w") as handle:
            handle.write(text)
        print("wrote %s (%d bytes)" % (path, len(text)))
        for gate_path, gate_text in ARCADE_GATE_FILES.items():
            with open(gate_path, "w") as handle:
                handle.write(gate_text)
            print("wrote %s (%d bytes)" % (gate_path, len(gate_text)))
        return 0
    try:
        with open(path, "r") as handle:
            current = handle.read()
    except OSError as error:
        print("cannot read %s: %s" % (path, error))
        return 1
    if current != text:
        print("DRIFT: %s differs from the generator output; run %s--write" % (path, "--arcade " if args.arcade else ""))
        return 1
    for gate_path, gate_text in ARCADE_GATE_FILES.items():
        try:
            with open(gate_path, "r") as handle:
                same = handle.read() == gate_text
        except OSError:
            same = False
        if not same:
            print("DRIFT: %s differs from the generator output; run --arcade --write" % gate_path)
            return 1
    print("OK: %s matches the generator" % path)
    return 0


if __name__ == "__main__":
    sys.exit(main())
