#!/usr/bin/env python3
"""The missions.json entry of ANTIPODE's arcade mission (real_nightjar_lauterbrunnen), built from its bake by world_gen_missions.build_real_mission.

  python -B arcade_gen_nightjar_mission.py --print                 # the entry, to stdout
  python -B arcade_gen_nightjar_mission.py --standalone <path>     # a whole groundtruth.missions/1 document holding only this mission (tools, tests)
  python -B arcade_gen_nightjar_mission.py --append [--config <path>]   # add the entry at the END of Config/missions.json (or of another missions file), or
                                                                   # replace it there (text splice, the rest of the file untouched; the file carries hand edits)

The bake comes from Tools/radar_floor/arcade_nightjar_route.py (design, bake, gates). Run this again after every new bake: the entry carries the bake's
content hash and the route.

ANTIPODE is the fifth aircraft of Terrain Run Arcade: locked until an ACE RUN in the same play session (Source/GroundTruth/Arcade/GTArcadeUnlocks.h).
The entry is an ordinary mission; the lock is the game's, not the file's. It goes LAST in the file so no other aircraft's default mission changes.
"""
import argparse
import json
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.dont_write_bytecode = True

import world_gen_missions as W  # noqa: E402

MISSION_ID = "real_nightjar_lauterbrunnen"
BAKE_CONFIG = os.path.join(W.RADAR_TOOL, "missions_arcade", MISSION_ID + ".json")
# The route is 53 km: 133 s at 400 m/s, 157 s at 340 m/s. The stock limit (150 s) would end a slow run before the pass.
RUN_LIMIT_S = 300.0


def spec():
    with open(BAKE_CONFIG, "r") as handle:
        cfg = json.load(handle)
    design = cfg["_design"]
    cruise = float(cfg["route"]["cruise_speed_mps"])
    return dict(
        W._NEW_BASE,
        mission_id=MISSION_ID, aircraft_id="ANTIPODE", map_name="GT_Halcyon_WadiRum",       # the shell map HALCYON uses (the georeference snaps per mission)
        floor_name=MISSION_ID, floor_dir="Content/GroundTruthData/RadarFloor/arcade/" + MISSION_ID,
        mission_file=os.path.join("..", "missions_arcade", MISSION_ID + ".json"),
        name="ANTIPODE: Jungfrau high run (Swiss Alps, real terrain)", display_name="Jungfrau, Switzerland", pin_label="Jungfrau, Switzerland",
        terrain_type="high alpine run (Cesium World Terrain)",
        place_note="The Lauterbrunnen / Jungfrau raster Jake chose for HALCYON on 2026-11-28, flown high: east over the Lauterbrunnen trough and Wengen, along the "
                   "Eiger north wall, round the Grindelwald basin, west along the north rim, then the run-in over the Wengernalp through the Jungfraujoch "
                   "between the Moench and the Jungfrau and down the Jungfraufirn to Konkordiaplatz. Not marked confirmed: the picture has not been reviewed.",
        start_agl_m=float(design["start_agl_m"]),
        start_agl_note="The route is flown at a designed height (3,000 m at the start, 3,850 m over the pass), not a terrain hug: the start sits at that height, "
                       "%.0f m above the ground under it." % float(design["start_agl_m"]),
        goal_radius_m=float(cfg["arcade"]["goal_radius_m"]),
        relay_note_suffix=" (the head of the Aletsch glacier, about 2,780 m).",
        prewarm_distance_m=round(6.0 * cruise, 0), cruise_mps=cruise, leaderboard_id="gt-nightjar-jungfrau", lock={"seconds": 5.0, "decay_per_second": 0.5},
        par_note="%.1f km at the %.0f m/s design speed plus 5 percent (Tools/radar_floor/arcade_nightjar_route.py PAR_FACTOR): the scripted route pilot at cruise "
                 "needs about 1 percent less than the bare route time. PLACEHOLDER, tune after a playtest." % (float(design["route_length_m"]) / 1000.0, cruise),
        lock_from_header=False,
        # Afternoon light from the south-west; the cloud layer sits above the four-thousanders (the run tops out at 3,850 m); the height fog is referred to
        # the valley floors so the air at flight height is clear (the georeference anchor is the box centre, about 2 km up).
        lighting={"time_zone": 1.0, "solar_time": 16.0, "day": 25, "month": 8, "year": 2026, "use_daylight_saving_time": False,
                  "clouds_bottom_km": 5.2, "clouds_height_km": 1.5, "fog_ref_height_m": 900.0},
        source_raster="Content/GroundTruthData/RadarFloor/real/lauterbrunnen_cwt_20000m_20m.fobhgt",
        revision_note="Tools/radar_floor/arcade_nightjar_route.py (2026-12-07): %.1f km high run for the session-unlock aircraft, every corner an arc of %.0f m "
                      "or wider, flown between %.0f and %.0f m (at least %.0f m above the highest ground within 500 m of the line). Gates on the designed "
                      "flight height. The radar is the booth HALCYON radar, unchanged (radar rules are off in the arcade)." % (
                          float(design["route_length_m"]) / 1000.0, float(design["r_min_design_m"]), design["flight_height_m"][0], design["flight_height_m"][1],
                          float(design["clearance_over_highest_ground_within_500m_min_m"])),
    )


def build(aircraft_id=None):
    s = spec()
    if aircraft_id:
        s["aircraft_id"] = aircraft_id
    doc = W.build_real_mission(s)
    doc = dict(list(doc.items())[:5] + [("pin_label", s["pin_label"])] + list(doc.items())[5:])
    doc["goal"]["radius_note"] = "Wide for a 400 m/s aircraft: the goal is the flat ice of Konkordiaplatz."
    doc["run_limit_s"] = RUN_LIMIT_S
    doc["run_limit_note"] = "Raised from the stock 150 s: the route takes 133 s at 400 m/s and 157 s at 340 m/s."
    return doc


def body_text(doc):
    return "\n".join("  " + line for line in W.render(doc).rstrip("\n").split("\n"))


def append(doc, path=None):
    """Adds the entry after the last mission of Config/missions.json (or of another missions file), or replaces it when it is already there. The file is
    json.dumps(indent=2) text (checked first: every other byte of it stays as it is); its line endings are kept."""
    path = path or W.CONFIG_PATH
    with open(path, "r", newline="", encoding="utf-8") as handle:
        raw = handle.read()
    eol = "\r\n" if "\r\n" in raw else "\n"
    text = raw.replace("\r\n", "\n")
    whole = json.loads(text)
    if json.dumps(whole, indent=2, ensure_ascii=True) + "\n" != text:
        raise SystemExit("%s is no longer in its json.dumps(indent=2) form: a rewrite would reformat it. Add the entry by hand (--print)." % path)
    ids = [m["mission_id"] for m in whole["missions"]]
    if MISSION_ID in ids:
        whole["missions"][ids.index(MISSION_ID)] = doc
        what = "replaced"
    else:
        whole["missions"].append(doc)
        what = "appended"
    out = json.dumps(whole, indent=2, ensure_ascii=True) + "\n"
    with open(path, "w", newline="", encoding="utf-8") as handle:
        handle.write(out.replace("\n", eol))
    print("%s %s in %s (%d missions)" % (what, MISSION_ID, path, len(whole["missions"])))


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    group = parser.add_mutually_exclusive_group(required=True)
    group.add_argument("--print", dest="show", action="store_true")
    group.add_argument("--standalone", metavar="PATH")
    group.add_argument("--append", action="store_true")
    parser.add_argument("--config", default=None, help="--append only: another missions file than Config/missions.json (a copy, an overlay)")
    parser.add_argument("--aircraft-id", default=None, help="--standalone only: write this aircraft id instead of ANTIPODE (a tool that predates the aircraft)")
    args = parser.parse_args(argv)
    if args.append:
        append(build(), args.config)
        return 0
    doc = build(args.aircraft_id if args.standalone else None)
    if args.show:
        sys.stdout.write(W.render(doc))
        return 0
    whole = {"schema": "groundtruth.missions/1", "label": W.REAL_LABEL, "generated_by": "Scripts/arcade_gen_nightjar_mission.py --standalone",
             "frame": W.FRAME_DOC, "defaults": W.DEFAULTS, "missions": [doc]}
    with open(args.standalone, "w", newline="\n") as handle:
        handle.write(W.render(whole))
    print("wrote %s (%s as %s)" % (args.standalone, MISSION_ID, doc["aircraft_id"]))
    return 0


if __name__ == "__main__":
    sys.exit(main())
