"""Ground Truth WS7 (gt-look): build the generic WOW REVIEW map /Game/GroundTruth/Maps/GT_WowReview (editor Python).

NEW MAP ONLY: refuses if the map already exists (never overwrites). Contents, reusing gt-world's helpers (world_common.py):
CesiumGeoreference (origin Milford; the wow-review director re-anchors it per site at run time), CesiumSunSky, the same
height fog and global post process as the mission maps, and Cesium World Terrain (ion 1) with Bing aerial imagery (ion 2),
credits on screen, no physics meshes (pictures only). No Google tileset (the director spawns it for the google variant), no
floor, no radar, no route, no aircraft. Every Cesium credential field stays empty (the module supplies it in memory).

  UnrealEditor GroundTruth.uproject -unattended -nosplash -stdout -ExecutePythonScript=Scripts/look_make_wow_map.py
Expect "[GT-WORLD] RESULT OK look_make_wow_map".
"""
import os
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
if HERE not in sys.path:
    sys.path.insert(0, HERE)

import unreal  # noqa: E402
import world_common as wc  # noqa: E402

MAP = wc.MAPS_DIR + "/GT_WowReview"


def main():
    started = time.time()
    map_file = wc.asset_to_file(MAP)
    if os.path.exists(map_file):
        wc.write_result("look_make_wow_map", {"ok": True, "note": "exists already; not touched", "map": MAP})
        return
    wc.ensure_clean_editor()
    levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
    if not levels.new_level(MAP, False):
        raise RuntimeError("new_level failed: " + MAP)
    world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_editor_world()
    wc.set_props(world.get_world_settings(), enable_world_bounds_checks=False)
    mission = {"mission_id": "wow_review", "aircraft_id": "none", "synthetic": False,
               "origin": {"lon": 167.9, "lat": -44.66, "height_m": 200.0},
               "lighting": {"time_zone": 0.0, "solar_time": 5.0, "day": 15, "month": 1, "year": 2026, "use_daylight_saving_time": False}}
    georef = wc.make_georeference(mission)
    wc.make_sky(mission, georef)
    wc.make_atmosphere_extras()
    cwt = wc.make_tileset("Cesium World Terrain", 1, wc.T_CWT, georef, 4.0, False, True, ["gt:terrain-truth", "gt:wow-review"])
    wc.add_imagery(cwt, 2)
    problems = wc.verify_google_is_picture_only(world)
    if problems:
        raise RuntimeError("; ".join(problems))
    if not unreal.EditorLoadingAndSavingUtils.save_map(world, MAP):
        raise RuntimeError("save_map failed")
    if wc.scan_saved_file_for_credentials(map_file):
        raise RuntimeError("DANGER: credential-shaped string in the saved map (not shown); do not commit it")
    wc.write_result("look_make_wow_map", {"ok": os.path.isfile(map_file), "map": MAP, "map_file": map_file,
                                          "bytes": os.path.getsize(map_file), "seconds": round(time.time() - started, 1)})


try:
    main()
except Exception as exc:  # noqa: BLE001
    wc.error("look_make_wow_map failed:", exc)
    wc.write_result("look_make_wow_map", {"ok": False, "error": str(exc)})
