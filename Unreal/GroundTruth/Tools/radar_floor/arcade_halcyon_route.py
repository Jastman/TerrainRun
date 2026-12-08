#!/usr/bin/env python3
"""ARCADE long route for HALCYON at Lauterbrunnen (Terrain Run Arcade, feature 8 "longer missions", 2026-12-07).

  python -B arcade_halcyon_route.py design     # WAYPOINTS -> missions_arcade/real_halcyon_lauterbrunnen.json (prints the numbers)
  python -B arcade_halcyon_route.py bake       # generate.py build of that config into Content/.../RadarFloor/arcade/real_halcyon_lauterbrunnen
  python -B arcade_halcyon_route.py gates      # the gates sidecar (groundtruth.gates/1) from the baked route profile and APPROACH_GATES
  python -B arcade_halcyon_route.py check      # the numbers tests/test_arcade_halcyon.py pins (exit 1 on a problem)
  python -B arcade_halcyon_route.py all        # design, bake, gates, check

The booth mission (missions/real_halcyon_lauterbrunnen.json, its bake under RadarFloor/real/ and its entry in Config/missions.json) is NOT touched:
the arcade set is a second bake config in missions_arcade/ and a second bake under RadarFloor/arcade/, with the same mission_id and file names, which the
arcade mode of Scripts/world_gen_missions.py turns into the arcade mission overlay.

The route is a grand tour that ENDS with the whole booth route (same polyline points, same goal and relay):
  1. from the head of the Saxettal (a hanging valley west of the Lauterbrunnen trough, out of the radar's sight) north down that valley to its mouth
     at Wilderswil;
  2. a right-hand U turn over the Wilderswil plain and up the Luetschine valley to Zweiluetschinen;
  3. east through the Luetschental (the Schwarze Luetschine) and up the terrace north of Grindelwald, then a right-hand U turn over the upper
     Schwarze Luetschine and back down the river to Grindelwald Grund;
  4. one straight climb by Brandegg and Alpiglen under the Eiger north face to the Kleine Scheidegg saddle, arriving on the booth route's own start
     heading;
  5. the booth route: Wengernalp dive, the Wengen hairpin, the trough south to Stechelberg.
Every leg follows a valley floor or an open slope in the direction the jet can fly it (the booth notes: the climb at the Wengen cliff is not flyable,
so the trough is flown once, southbound, as in the booth). No leg comes within 6 km of the goal before the final leg. Only the Grindelwald basin is
crossed twice (the terrace eastbound, the river westbound) and no pass comes within 1.2 km of a gate of another pass. Corners are arcs of the radius
listed with each waypoint (650 m or wider). DESIGN_NOTES below says why each leg lies where it does.

Heights come only from the Cesium World Terrain raster (never Google geometry). The radar is the booth's, unchanged; with radar rules off in the game its
floor only feeds the loader, the autopilot's ceiling and the Brief toggle. ILLUSTRATIVE: generic fictional aircraft and radar.
"""
import argparse
import copy
import csv
import json
import math
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
sys.dont_write_bytecode = True

import numpy as np  # noqa: E402

import trench_assess as T  # noqa: E402
from rfloor import fobhgt, geo, mission  # noqa: E402

MISSION_ID = "real_halcyon_lauterbrunnen"
BOOTH_CFG = HERE / "missions" / (MISSION_ID + ".json")
BOOTH_GATE_PLAN = HERE / "halcyon_gates_lauterbrunnen.json"
ARCADE_CFG = HERE / "missions_arcade" / (MISSION_ID + ".json")
REAL = HERE.parents[1] / "Content" / "GroundTruthData" / "RadarFloor" / "real"
BOOTH_DIR = REAL / MISSION_ID
ARCADE_DIR = HERE.parents[1] / "Content" / "GroundTruthData" / "RadarFloor" / "arcade" / MISSION_ID
RASTER = REAL / "lauterbrunnen_cwt_20000m_20m.fobhgt"

STEP_M = 50.0
# The whole 20.8 km raster less a margin: the route reaches from the Saxettal (west) to the Grindelwald basin (east) and Wilderswil (north), and the booth
# radar sits 7.5 km south of the Kleine Scheidegg. The booth box (14.5 km about 46.555423, 7.931378) cannot hold it, so the frame moves to this centre.
BOX = {"size_m": 20000.0, "cell_m": 30.0, "center_lat": 46.58, "center_lon": 7.94}
# The approach arrives on the back-extension of the booth route's first straight for this distance, so the join at the Kleine Scheidegg has no kink.
JOIN_RUNUP_M = 1300.0
JOIN_RADIUS_M = 900.0
MIN_RADIUS_M = 650.0

# Approach waypoints, picked against the raster (hillshade and spot heights): [lon, lat, corner radius in metres, what is there].
# The first is the start; the corner radius of the first is unused.
WAYPOINTS = [
    [7.8262, 46.6022, 0.0, "Saxettal head bowl under the Schwalmere head wall, flying north; the ground only falls ahead"],
    [7.8265, 46.6200, 1500.0, "Saxettal"],
    [7.8330, 46.6350, 1500.0, "Saxeten"],
    [7.8440, 46.6480, 1200.0, "lower Saxettal"],
    [7.8500, 46.6670, 650.0, "Wilderswil, U turn west corner (the turn comes down the last slope onto the plain)"],
    [7.8680, 46.6670, 650.0, "Wilderswil, U turn east corner"],
    [7.8770, 46.6460, 1200.0, "Luetschine valley"],
    [7.8880, 46.6400, 1500.0, "Luetschine valley"],
    [7.8990, 46.6322, 1200.0, "Zweiluetschinen, on the valley floor (the radar looks down the trough here: a 300 m wide beam, crossed on flat ground)"],
    [7.9140, 46.6326, 1500.0, "Guendlischwand"],
    [7.9300, 46.6362, 1500.0, "Luetschental"],
    [7.9600, 46.6360, 2000.0, "Luetschental"],
    [7.9935, 46.6353, 2000.0, "Burglauenen: on up the terrace north of Grindelwald by its gentlest ramp (the valley floor bends away south-east)"],
    [8.0300, 46.6295, 2500.0, "Grindelwald, the terrace above the village"],
    [8.0658, 46.6397, 650.0, "north-east corner of the Grindelwald loop: the right-hand turn back is over falling ground"],
    [8.0658, 46.6271, 650.0, "upper Schwarze Luetschine, south-east corner of the loop"],
    [8.0400, 46.6190, 2500.0, "Grindelwald Grund, on the river: from here one straight climb by Brandegg and Alpiglen to the Kleine Scheidegg"],
]

# Gates of the approach legs: s_m along the ARCADE route, offset_m left of travel, radius_m, dz_m above the climb/descent envelope of the baked
# terrain-hug height (halcyon_gates.py's rule: never more than MAX_CLIMB_GRADE of climb per metre ahead, never more than 0.5 of descent).
# The booth's own nine gates (halcyon_gates_lauterbrunnen.json) follow, moved along by the approach length.
#
# Where the approach gates stand, and why (found by flying the flow autopilot, FGTRoutePilot with bFlyGates and a 20 m height hint, over each plan):
# the pilot climbs to a gate over its last 4 s and dives back to 20 m above the ground after it, and that dive is the hazard.
#   * HALCYON in a hard bank can neither climb (the climb is cut to a quarter) nor pull out (8.5 g in a 77 degree bank leaves under 1 g upward): a gate
#     at the top of the Wilderswil U turn flew the autopilot into the plain. So no gate inside a 650 m turn or within 900 m before one; the gates beside
#     the two U turns stand where the route straightens, and the two gaps of about 3.1 km are those turns.
#   * A dive that ends where the ground starts to rise (it looks only 2 s ahead) does not pull out in time: a gate 500 to 1,000 m before the spur on the
#     Grindelwald terrace crashed it at cruise. A gate stands either ON a rise (the pilot never dives deep: gates 10, 11 and 14 to 17) or 200 to 400 m
#     before a sharp step, which it then crosses from above (gate 12 before the rib at s 24,700).
#   * None between s 12,000 and 14,200: the radar looks down the trough across Zweiluetschinen there and the pilot keeps under its floor.
# All on the route line, radius 100 m: the long approach is the kind part, the booth leg keeps its own slalom of smaller offset gates.
MAX_CLIMB_GRADE = 0.30
MAX_DESCENT_GRADE = 0.5
APPROACH_GATES = [
    {"s_m": 1500.0, "note": "Saxettal head, after the opening dive"},
    {"s_m": 3050.0, "note": "upper Saxettal"},
    {"s_m": 4600.0, "note": "Saxettal, above Saxeten"},
    {"s_m": 6150.0, "note": "lower Saxettal, well before the U turn"},
    {"s_m": 9300.0, "note": "Wilderswil, out of the U turn"},
    {"s_m": 11800.0, "note": "Luetschine valley, before Zweiluetschinen"},
    {"s_m": 14550.0, "note": "Guendlischwand"},
    {"s_m": 16700.0, "note": "Luetschental"},
    {"s_m": 18700.0, "note": "Luetschental"},
    {"s_m": 20700.0, "note": "Burglauenen, the ramp onto the terrace"},
    {"s_m": 23400.0, "note": "Grindelwald, the terrace above the village"},
    {"s_m": 24450.0, "note": "Grindelwald, before the loop"},
    {"s_m": 27550.0, "note": "upper Schwarze Luetschine, out of the loop"},
    {"s_m": 29900.0, "note": "Grindelwald Grund, the foot of the climb"},
    {"s_m": 32000.0, "note": "Brandegg, the climb"},
    {"s_m": 33800.0, "note": "Alpiglen, under the Eiger north face"},
    {"s_m": 35600.0, "note": "below the Kleine Scheidegg"},
]

# What was done and why: `design` writes these into the config's _design block. Heights and stations are those of the bake of 2026-12-07.
DESIGN_NOTES = [
    "Brief: a 48 to 60 km HALCYON route inside the 20 km Cesium World Terrain raster of the booth mission, through new ground, ending with the whole "
    "booth route and its goal; corners 650 m or wider; nothing within 1.2 km of the goal before the end.",
    "Start: the head of the Saxettal (ground 1,959 m), flying north. It is out of the radar's sight and the ground only falls ahead: 1,330 m down in "
    "8 km to the Wilderswil plain (629 m), on bends of 1,200 m or wider. The start stands on the head wall itself (the first 200 m fall 190 m), so "
    "the bake's min_wall_clearance_m of -44 m is the wall BEHIND the start (bearing 160 to 200, within 150 m); from s 100 on, the highest ground "
    "within 150 m of the line is 12 m or more under the flight line.",
    "Wilderswil: the first right-hand U turn (two 650 m arcs) comes down the last slope onto the plain. HALCYON in a 650 m turn at cruise can barely "
    "climb, so both U turns of the route lie over flat or falling ground.",
    "Zweiluetschinen: the radar (the booth's, unmoved, on the summit south of the valley head) looks down the Lauterbrunnen trough here. Its floor is "
    "at the ground for 150 m of the route (s 13,200 to 13,350) and under 120 m for 350 m. The line crosses that beam on the flat valley floor (704 m): "
    "an earlier line cut the spur east of the village, where the autopilot, which keeps under the floor, was held down into rising ground.",
    "Luetschental and the terrace: east up the Schwarze Luetschine (715 to 974 m in 6 km), then, where the valley floor bends away south-east at "
    "Burglauenen, on up the terrace north of Grindelwald by its gentlest ramp (to 1,348 m). Two ribs remain on it (about 50 m of rise in 120 m at "
    "s 20,800 and s 24,680); the gates are placed for them.",
    "Grindelwald: the second right-hand U turn (650 m) is over ground that falls from 1,348 to 1,150 m into the upper Schwarze Luetschine. An earlier "
    "loop round the basin turned over the rising foot of the Mettenberg and the autopilot flew into it.",
    "The climb: from Grindelwald Grund (1,019 m) ONE straight by Brandegg and Alpiglen under the Eiger north face to the Kleine Scheidegg (2,110 m): "
    "0.16 mean grade, 0.30 over its steepest 500 m of ground at Brandegg (the 120 m line there climbs at up to 0.315 for 250 m; the gates sit on a "
    "0.30 envelope), and no turn to take lift from the climb. A 7 degree bend of 900 m radius, 1,300 m before the "
    "saddle, puts it on the back-extension of the booth route's first straight, so the join has no kink. An approach by Itramen (hard turns over "
    "rising ground) was dropped.",
    "Final leg: the booth polyline itself, point for point (the approach is resampled back from its END in exact 50 m chords, so the booth points keep "
    "the stations they have in the booth bake, moved along by the approach length), with the booth's own nine gates.",
]
GATES_NOTE = (
    "17 gates on the approach (on the route line, radius 100 m, at the bake's flight height lifted to a 0.30 climb / 0.5 descent envelope), then the "
    "booth's own 9 (radius 55 to 130 m, the same places within 1 m). The approach gates were placed by flying the flow autopilot over each plan. It "
    "climbs to a gate over its last 4 s and dives back to 20 m above the ground after it, so: (1) no gate stands in a 650 m turn or within 900 m "
    "before one (the two gaps of about 3.1 km are the U turns); (2) a gate stands ON a rise or 200 to 400 m before a sharp step, never 500 to 1,000 m "
    "before one; (3) none stands between s 12,000 and 14,200, where the pilot keeps under the radar floor. Gate heights are worked out on the game's "
    "own east/north ground raster, because GTLoadGates checks height_abs_m against it."
)
# A private pre-check, NOT the game's harness (Source/GroundTruthTests): a standalone build of the flight core outside the repository, flying
# FGTRoutePilot (bFlyGates, 20 m height hint, the radar floor as ceiling, radar rules on, crash on impact) with the HALCYON of GTAircraft.cpp.
PRECHECK_NOTE = (
    "Private pre-check with a standalone build of the flight core (not the game's test harness), 2026-12-07, this bake and these gates: FGTRoutePilot "
    "flying the gates with a 20 m height hint under the radar floor, HALCYON at its cruise of 165 m/s, crash on impact, completed the mission in 299 s "
    "with 25 of 26 gates, no ground contact and never lower than 15 m above the ground; the missed gate is the booth's own last one (radius 55 m), "
    "which the same pilot also misses in the booth mission. It also completed at 0.8, 0.9, 1.1, 1.25 and 1.5 times cruise (23 gates or more) and "
    "with height hints of 10 to 60 m. The game C++ harness (the arcade_mission tests) did not exist yet when this was written: it has NOT flown "
    "this mission."
)


def _unit(v):
    return v / np.linalg.norm(v)


def fillet(pts, radii):
    """Polyline with corner i (1 .. n-2) replaced by an arc of radii[i]; dense (about 12 m) points. Raises if two arcs overlap on a leg."""
    pts = np.asarray(pts, float)
    out, tangents = [pts[0]], [0.0]
    for i in range(1, len(pts) - 1):
        a, b, c = pts[i - 1], pts[i], pts[i + 1]
        u, v = _unit(b - a), _unit(c - b)
        th = math.acos(max(-1.0, min(1.0, float(u @ v))))
        if th < 1e-4:
            tangents.append(0.0)
            continue
        r = float(radii[i])
        t = r * math.tan(th / 2.0)
        tangents.append(t)
        cross = u[0] * v[1] - u[1] * v[0]
        p1, p2 = b - u * t, b + v * t
        ctr = p1 + np.array([-u[1], u[0]]) * (1.0 if cross > 0 else -1.0) * r
        a0, a1 = math.atan2(*(p1 - ctr)[::-1]), math.atan2(*(p2 - ctr)[::-1])
        da = a1 - a0
        if cross > 0 and da < 0:
            da += 2 * math.pi
        if cross < 0 and da > 0:
            da -= 2 * math.pi
        out.append(p1)
        k = max(8, int(abs(da) * r / 12.0))
        out.extend(ctr + r * np.array([math.cos(a0 + da * j / k), math.sin(a0 + da * j / k)]) for j in range(1, k))
        out.append(p2)
    out.append(pts[-1])
    tangents.append(0.0)
    legs = np.hypot(*np.diff(pts, axis=0).T)
    for i, leg in enumerate(legs):
        if tangents[i] + tangents[i + 1] > leg:
            raise SystemExit("leg %d (%.0f m) is too short for the arcs at its ends (%.0f + %.0f m); move a waypoint or lower a radius"
                             % (i, leg, tangents[i], tangents[i + 1]))
    return np.array(out)


def resample_from_end(dense, step):
    """Points whose CHORDS are exactly `step` metres, walked back from the END (which is kept exactly); the leftover at the start is dropped.
    Exact chords, because the bake's route profile stations are multiples of step_m of chord length: every point is then a station, and the booth
    polyline that follows keeps the stations it has in the booth bake."""
    rev = dense[::-1]
    d = np.concatenate([[0.0], np.cumsum(np.hypot(*np.diff(rev, axis=0).T))])
    fine = np.append(np.arange(0.0, d[-1], 2.0), d[-1])     # 2 m points, so the point before a chord end is always nearer than `step`
    rev = np.stack([np.interp(fine, d, rev[:, 0]), np.interp(fine, d, rev[:, 1])], axis=1)
    out = [rev[0]]
    k = 0
    while True:
        p = out[-1]
        found = None
        while k + 1 < len(rev):                             # the first point of the dense line at chord distance `step` from p
            a, b = rev[k], rev[k + 1]
            if np.hypot(*(b - p)) >= step:
                lo, hi = 0.0, 1.0
                for _ in range(50):
                    mid = 0.5 * (lo + hi)
                    if np.hypot(*(a + (b - a) * mid - p)) < step:
                        lo = mid
                    else:
                        hi = mid
                found = a + (b - a) * hi
                break
            k += 1
        if found is None:
            break
        out.append(found)
    return np.array(out[::-1])


def station_radii(pts, span):
    """Per point, the radius of the circle through points i-span, i, i+span (infinite on a straight and at the ends)."""
    out = np.full(len(pts), np.inf)
    for i in range(span, len(pts) - span):
        a, b, c = pts[i - span], pts[i], pts[i + span]
        ab, bc, ca = np.hypot(*(b - a)), np.hypot(*(c - b)), np.hypot(*(a - c))
        area2 = abs((b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]))
        if area2 > 1e-6:
            out[i] = ab * bc * ca / (2.0 * area2)
    return out


def circumradius(pts, span):
    """Smallest radius of the circles through points i-span, i, i+span."""
    return float(station_radii(pts, span).min())


def build_route():
    """The arcade polyline (lon/lat, the last points being the booth polyline itself) and the numbers of its design."""
    booth = json.loads(BOOTH_CFG.read_text())
    site = T.load_site(RASTER)
    bll = np.asarray(booth["route"]["polyline_lonlat"], float)
    b = T.lonlat_to_enu(site, bll)
    d0 = _unit(b[4] - b[0])                                 # the booth route starts with a straight
    pre = b[0] - d0 * JOIN_RUNUP_M
    way = np.vstack([T.lonlat_to_enu(site, [[w[0], w[1]] for w in WAYPOINTS]), pre, b[0]])
    radii = [w[2] for w in WAYPOINTS] + [JOIN_RADIUS_M, 0.0]
    dense = fillet(way, radii)
    approach = resample_from_end(dense, STEP_M)            # ends exactly on the booth start, 50 m chords
    if not site["grid"].contains(approach[:, 0], approach[:, 1]).all():
        raise SystemExit("the approach leaves the raster")
    all_enu = np.vstack([approach[:-1], b])
    ll = np.vstack([np.round(T.enu_to_lonlat(site, approach[:-1]), 7), bll])   # 7 decimals (1 cm): the 50 m chords survive the rounding
    chord = np.hypot(*np.diff(all_enu, axis=0).T)
    info = {
        "approach_points": int(len(approach) - 1), "booth_points": int(len(bll)),
        "approach_length_m": round(float(chord[:len(approach) - 1].sum()), 1), "length_m": round(float(chord.sum()), 1),
        "min_radius_m": round(circumradius(all_enu, 2), 1),
        "waypoints_enu_site_frame": [[round(float(x), 1), round(float(y), 1)] for x, y in way],
    }
    return booth, site, ll, all_enu, info


def design_config():
    """The bake config (a dict) and the route numbers: the booth config with the arcade polyline, box, start, par time and notes."""
    booth, site, ll, enu, info = build_route()
    goal = enu[-1]
    dist_goal = np.hypot(*(enu - goal).T)
    before = dist_goal[: info["approach_points"]]
    cfg = copy.deepcopy(booth)
    cfg["description"] = ("HALCYON ARCADE grand tour, Lauterbrunnen, Swiss Alps: from its head down the Saxettal to Wilderswil, up the Luetschine valley to "
                          "Zweiluetschinen, east through the Luetschental and over the terrace above Grindelwald, a turn back over the upper Schwarze Luetschine, "
                          "one long climb by Alpiglen under the Eiger north face to the Kleine Scheidegg, then the booth run: the Wengernalp dive, the Wengen "
                          "hairpin and the trough south to Stechelberg. Cesium World Terrain heights; fictional aircraft and radar.")
    cfg["box"] = dict(BOX)
    cfg["route"]["polyline_lonlat"] = [[float(a), float(b)] for a, b in ll]
    cfg["start"] = {"lon": float(ll[0, 0]), "lat": float(ll[0, 1]), "note": WAYPOINTS[0][3]}
    cruise = float(cfg["route"]["cruise_speed_mps"])
    cfg["par_time_s"] = round(info["length_m"] / cruise, 1)
    cfg["_design"] = {
        "mode": "arcade_halcyon_grand_tour",
        "route_length_m": info["length_m"], "approach_length_m": info["approach_length_m"],
        "approach_points": info["approach_points"], "booth_points": info["booth_points"],
        "min_radius_m": info["min_radius_m"], "r_min_design_m": MIN_RADIUS_M,
        "params": {"waypoints_lonlat_radius": [[w[0], w[1], w[2], w[3]] for w in WAYPOINTS], "join_runup_m": JOIN_RUNUP_M, "join_radius_m": JOIN_RADIUS_M,
                   "step_m": STEP_M},
        "closest_approach_to_goal_before_final_leg_m": round(float(before.min()), 1),
        "notes": list(DESIGN_NOTES),
        "gates_note": GATES_NOTE,
        "gates_approach_s_m": [g["s_m"] for g in APPROACH_GATES],
        "pre_check_note": PRECHECK_NOTE,
        "final_leg_note": "the last %d points are the booth polyline itself (missions/%s.json), so the goal, the relay and the final 12.5 km are the booth's" % (
            info["booth_points"], MISSION_ID),
        "radar_note": booth["_design"].get("radar_note", "").rstrip(". ") + ". ARCADE: the radar is unchanged (the new legs lie north of the Maennlichen ridge and behind the Eiger, Moench and Jungfrau wall;"
                      " the radar reaches the route line only where it crosses the mouth of the Lauterbrunnen trough at Zweiluetschinen). The FLOOR is not the"
                      " booth bake's cell for cell: the frame moved, and with it the 30 m work grid at the steep radar site, so over the booth leg in the trough"
                      " this floor is up to 266 m lower than the booth bake's (still 258 m or more above the ground on the route line; the same within 1 m on"
                      " the first 2 km from the saddle).",
        "box_note": "ARCADE: the route needs the whole raster, so the box is 20 km about 46.58, 7.94 (the booth box is 14.5 km about 46.555423, 7.931378) and the frame moves with it",
        "commands": ["cd Unreal/GroundTruth/Tools/radar_floor",
                     "python -B arcade_halcyon_route.py design",
                     "python -B arcade_halcyon_route.py bake",
                     "python -B arcade_halcyon_route.py gates",
                     "python -B arcade_halcyon_route.py check",
                     "python -B -m unittest tests.test_arcade_halcyon"],
        "commands_note": "`all` runs design, bake, gates and check in that order. `bake` is rfloor.mission.build and verify, the same as: python -B generate.py build "
                         "--mission missions_arcade/%s.json --out ../../Content/GroundTruthData/RadarFloor/arcade/%s . `design` writes this file from WAYPOINTS and the "
                         "booth config; `gates` writes %s_gates.json into the bake folder from APPROACH_GATES and halcyon_gates_lauterbrunnen.json." % (
                             MISSION_ID, MISSION_ID, MISSION_ID),
    }
    cfg["arcade"] = {
        "note": "Terrain Run Arcade long mission (ARCADE.md feature 8). Same mission_id, goal and relay as the booth mission; the booth files are untouched. "
                "Written by Tools/radar_floor/arcade_halcyon_route.py.",
        "legs": [{"name": "Saxettal", "to": "Wilderswil", "from_s_m": 0.0},
                 {"name": "Luetschine valley and Luetschental", "to": "Grindelwald", "from_s_m": 9050.0},
                 {"name": "Grindelwald terrace and the turn back", "to": "Grindelwald Grund", "from_s_m": 20700.0},
                 {"name": "Eiger north face climb", "to": "Kleine Scheidegg", "from_s_m": 29350.0},
                 {"name": "booth route", "to": "Stechelberg", "from_s_m": info["approach_length_m"]}],
        "cruise_note": "route.cruise_speed_mps and par_time_s keep the booth's 211 m/s convention; GTAircraft.cpp's HALCYON cruises at 165 m/s (boost 240), "
                       "so the route pilot at cruise needs about length / 165 s",
        "seconds_at_211_mps": round(info["length_m"] / 211.0, 1), "seconds_at_165_mps": round(info["length_m"] / 165.0, 1),
    }
    return cfg, info


def cmd_design(args):
    cfg, info = design_config()
    ARCADE_CFG.parent.mkdir(parents=True, exist_ok=True)
    with open(ARCADE_CFG, "w", newline="\n") as handle:
        handle.write(json.dumps(cfg, indent=1) + "\n")
    print(json.dumps({"wrote": str(ARCADE_CFG), **{k: v for k, v in info.items() if k != "waypoints_enu_site_frame"},
                      "par_s_at_211": cfg["par_time_s"], "seconds_at_165": cfg["arcade"]["seconds_at_165_mps"],
                      "closest_to_goal_before_final_leg_m": cfg["_design"]["closest_approach_to_goal_before_final_leg_m"]}, indent=1))
    if args.preview:
        Path(args.preview).write_text(json.dumps({"route": cfg["route"]["polyline_lonlat"], "way": [[w[0], w[1]] for w in WAYPOINTS]}))
    return 0


def cmd_bake(_args):
    cfg = mission.load_config(ARCADE_CFG)
    t0 = time.time()
    header = mission.build(cfg, ARCADE_DIR, quiet=False)
    print("wrote %s in %.1f s" % (ARCADE_DIR, time.time() - t0))
    problems = mission.verify(ARCADE_DIR, MISSION_ID)
    if problems:
        print("VERIFY FAILED:", problems)
        return 1
    print("verify ok, content_hash", header["content_hash"])
    return 0


# ---------------------------------------------------------------------------------------------------------------------
# Baked data
# ---------------------------------------------------------------------------------------------------------------------

def load_bake(folder=None):
    folder = Path(folder or ARCADE_DIR)
    header = json.loads((folder / (MISSION_ID + "_floor.json")).read_text())
    with open(folder / (MISSION_ID + "_route_profile.csv"), "r") as handle:
        rows = list(csv.DictReader(handle))
    mo = header["mesh_origin"]
    frame = geo.EnuFrame(mo["lat"], mo["lon"], mo["height_m"])
    ground = fobhgt.read(folder / header["files"]["ground"])
    return {"folder": folder, "header": header, "rows": rows, "frame": frame, "ground": ground, "origin": mo}


def core_en(bake, lon, lat):
    """Tangent-plane east and north (the flight core's convention, GTHeightGridIO.h) of the ground point at lon/lat."""
    g = float(bake["ground"].sample(lon, lat))
    e, n, _ = bake["frame"].llh_to_enu(lat, lon, g)
    return float(e), float(n), g


def ground_at_en(bake, e, n):
    """Ground height, lon and lat under the core position (e, n): two passes for the curvature drop."""
    frame, h0, u = bake["frame"], bake["origin"]["height_m"], 0.0
    lat = lon = g = 0.0
    for _ in range(3):
        lat, lon, _h = frame.enu_to_llh(e, n, u)
        g = float(bake["ground"].sample(float(lon), float(lat)))
        u = g - h0 - (e * e + n * n) / (2.0 * geo.EARTH_RADIUS_M)
    return g, float(lon), float(lat)


def core_ground_grid(bake):
    """The flight core's OWN ground raster (GTHeightGridIO.cpp, GTComputeEnuLayout and GTResampleGeoGridToEnu): the baked lon/lat ground resampled to a
    square east/north raster in the mesh frame, float32. The game puts a gate at this raster's ground plus height_agl_m (GTLoadGates) and checks the
    file's height_abs_m against it, so the gate heights are worked out on it (the lon/lat raster differs by a metre or more on steep ground)."""
    if "core_grid" in bake:
        return bake["core_grid"]
    dem, frame, h0 = bake["ground"], bake["frame"], bake["origin"]["height_m"]
    per_lon, per_lat = frame.metres_per_degree()
    cell = 0.5 * ((dem.east - dem.west) / (dem.cols - 1) * per_lon + (dem.north - dem.south) / (dem.rows - 1) * per_lat)

    def corner(lat, lon):
        e, n, _ = frame.llh_to_enu(lat, lon, h0)
        return float(e), float(n)

    sw, se, nw, ne = corner(dem.south, dem.west), corner(dem.south, dem.east), corner(dem.north, dem.west), corner(dem.north, dem.east)
    e_min, e_max = max(sw[0], nw[0]) + 1.0, min(se[0], ne[0]) - 1.0        # GTHGLayoutInsetM
    n_min, n_max = max(sw[1], se[1]) + 1.0, min(nw[1], ne[1]) - 1.0
    cols = int(math.floor((e_max - e_min) / cell + 1.0e-9)) + 1
    rows = int(math.floor((n_max - n_min) / cell + 1.0e-9)) + 1
    east, north = np.meshgrid(e_min + np.arange(cols) * cell, n_min + np.arange(rows) * cell)

    def sample(lat, lon):                                                  # GTHGSampleGeoClamped
        return dem.sample(np.clip(lon, dem.west, dem.east), np.clip(lat, dem.south, dem.north))

    lat, lon, _ = frame.enu_to_llh(east, north, 0.0)                       # pass 1: on the tangent plane
    up = sample(lat, lon) - h0 - (east * east + north * north) / (2.0 * geo.EARTH_RADIUS_M)
    lat, lon, _ = frame.enu_to_llh(east, north, up)                        # pass 2: at the height the terrain has
    bake["core_grid"] = {"e0": e_min, "n0": n_min, "cell": cell, "cols": cols, "rows": rows, "heights": sample(lat, lon).astype(np.float32)}
    return bake["core_grid"]


def core_ground(bake, e, n):
    """Ground height under the core position (e, n) as the game samples it (FGTHeightGrid::Sample: bilinear on the east/north raster)."""
    g = core_ground_grid(bake)
    u, v = (e - g["e0"]) / g["cell"], (n - g["n0"]) / g["cell"]
    if not (0.0 <= u <= g["cols"] - 1 and 0.0 <= v <= g["rows"] - 1):
        raise SystemExit("(%.1f, %.1f) m is outside the ground raster" % (e, n))
    c0, r0 = min(int(u), g["cols"] - 2), min(int(v), g["rows"] - 2)
    fu, fv = u - c0, v - r0
    h = g["heights"]
    h00, h10, h01, h11 = float(h[r0, c0]), float(h[r0, c0 + 1]), float(h[r0 + 1, c0]), float(h[r0 + 1, c0 + 1])
    return (h00 * (1.0 - fu) + h10 * fu) * (1.0 - fv) + (h01 * (1.0 - fu) + h11 * fu) * fv


def envelope(rows):
    """Flight height the gates sit on: the baked terrain-hug height lifted so it never climbs more than MAX_CLIMB_GRADE nor sinks more than
    MAX_DESCENT_GRADE per metre along the route (halcyon_gates.py's envelope)."""
    alt = [float(r["flight_alt_m"]) for r in rows]
    s = [float(r["s_m"]) for r in rows]
    for i in range(len(alt) - 2, -1, -1):
        alt[i] = max(alt[i], alt[i + 1] - MAX_CLIMB_GRADE * (s[i + 1] - s[i]))
    for i in range(1, len(alt)):
        alt[i] = max(alt[i], alt[i - 1] - MAX_DESCENT_GRADE * (s[i] - s[i - 1]))
    return np.array(s), np.array(alt)


def gate_plan(bake):
    """The approach gates, then the booth's own plan moved along by the approach length."""
    cfg = json.loads(ARCADE_CFG.read_text())
    shift = float(cfg["_design"]["approach_length_m"])
    plan = [dict(p, leg="approach") for p in APPROACH_GATES]
    for p in json.loads(BOOTH_GATE_PLAN.read_text())["gates"]:
        q = dict(p, leg="booth")
        q["s_m"] = float(p["s_m"]) + shift
        plan.append(q)
    return plan, shift


def design_gates(bake, plan, default_radius=100.0):
    rows = bake["rows"]
    s_all, alt = envelope(rows)
    pts = [core_en(bake, float(r["lon"]), float(r["lat"])) for r in rows]
    gates = []
    for i, p in enumerate(plan):
        k = int(min(len(rows) - 2, max(1, round(float(p["s_m"]) / STEP_M))))
        e, n, _ = pts[k]
        de, dn = pts[k + 1][0] - pts[k - 1][0], pts[k + 1][1] - pts[k - 1][1]
        norm = math.hypot(de, dn)
        fe, fn = de / norm, dn / norm
        off = float(p.get("offset_m", 0.0))
        radius = float(p.get("radius_m", default_radius))
        lon, lat = float(rows[k]["lon"]), float(rows[k]["lat"])
        if off:
            e, n = e - off * fn, n + off * fe                # left of travel is (-fn, fe) in east/north
            _, lon, lat = ground_at_en(bake, e, n)
        e, n = round(e, 2), round(n, 2)
        ground = round(core_ground(bake, e, n), 2)           # the game's own ground under the written position
        agl = round(float(alt[k]) + float(p.get("dz_m", 0.0)) - ground, 2)
        if agl < radius + 10.0:
            raise SystemExit("gate %d (s=%.0f m, offset %.0f m): only %.1f m above the ground there for a %.0f m radius; move it or raise dz_m" % (
                i + 1, float(p["s_m"]), off, agl, radius))
        gate = {
            "id": i + 1, "s_m": float(s_all[k]), "offset_m": off, "height_agl_m": agl, "radius_m": radius,
            "position_enu_m": [e, n, round(ground + agl - bake["origin"]["height_m"], 2)],
            "forward_unit": [round(fe, 4), round(fn, 4), 0.0],
            "lon": round(lon, 6), "lat": round(lat, 6), "ground_m": ground, "height_abs_m": round(ground + agl, 2),
            "leg": p.get("leg", ""),
        }
        if p.get("note"):
            gate["note"] = p["note"]
        gates.append(gate)
    return gates


def gates_document(bake=None):
    """The gates sidecar (a dict, schema groundtruth.gates/1) of the bake on disk and the gate plan."""
    bake = bake or load_bake()
    plan, shift = gate_plan(bake)
    gates = design_gates(bake, plan)
    return {
        "schema": "groundtruth.gates/1", "mission_id": MISSION_ID, "aircraft_id": "HALCYON", "count": len(gates), "radius_m": 100.0,
        "cruise_speed_mps": 211.0,
        "note": "ARCADE long route. Gates on the baked route line at the flight height (route-profile flight_alt_m, lifted to a %.2f climb-grade envelope); "
                "optional, missing one never ends the run. The last %d are the booth mission's own gates (halcyon_gates_lauterbrunnen.json), %.0f m further "
                "along. Written by Tools/radar_floor/arcade_halcyon_route.py." % (MAX_CLIMB_GRADE, sum(1 for g in gates if g["leg"] == "booth"), shift),
        "pass_test": "A path segment From->To passes a gate (centre C, radius_m R) when the closest approach of the segment to C is within R (3-D, mesh ENU metres). Gates are taken in order.",
        "gates": gates,
    }


def cmd_gates(_args):
    doc = gates_document()
    gates = doc["gates"]
    out = ARCADE_DIR / (MISSION_ID + "_gates.json")
    with open(out, "w", newline="\n") as handle:
        handle.write(json.dumps(doc, indent=1) + "\n")
    print("wrote %s: %d gates (%d approach, %d booth), s_m %s" % (out, len(gates), sum(1 for g in gates if g["leg"] == "approach"),
                                                                  sum(1 for g in gates if g["leg"] == "booth"), [g["s_m"] for g in gates]))
    return 0


# ---------------------------------------------------------------------------------------------------------------------
# Checks (tests/test_arcade_halcyon.py asserts on this report)
# ---------------------------------------------------------------------------------------------------------------------

def report():
    cfg = json.loads(ARCADE_CFG.read_text())
    booth = json.loads(BOOTH_CFG.read_text())
    bake = load_bake()
    header, rows, frame = bake["header"], bake["rows"], bake["frame"]
    ll = np.asarray(cfg["route"]["polyline_lonlat"], float)
    bll = np.asarray(booth["route"]["polyline_lonlat"], float)
    en = np.array([core_en(bake, a, b)[:2] for a, b in ll])
    chord = np.hypot(*np.diff(en, axis=0).T)
    s = np.concatenate([[0.0], np.cumsum(chord)])
    ge, gn, _ = core_en(bake, booth["goal"]["lon"], booth["goal"]["lat"])
    dist_goal = np.hypot(en[:, 0] - ge, en[:, 1] - gn)
    n_app = len(ll) - len(bll)
    s_env, alt = envelope(rows)
    raw = np.array([float(r["flight_alt_m"]) for r in rows])
    ground = np.array([float(r["ground_m"]) for r in rows])
    floor_agl = np.array([float(r["floor_agl_m"]) for r in rows])
    grid = header["grid"]
    m_lon, m_lat = frame.metres_per_degree()
    edge = min((ll[:, 0].min() - grid["west"]) * m_lon, (grid["east"] - ll[:, 0].max()) * m_lon, (ll[:, 1].min() - grid["south"]) * m_lat,
               (grid["north"] - ll[:, 1].max()) * m_lat)
    out = {
        "length_m": round(float(s[-1]), 1), "points": int(len(ll)), "approach_points": int(n_app),
        "approach_length_m": round(float(s[n_app]), 1),
        "end_to_booth_goal_m": round(float(dist_goal[-1]), 2),
        "final_leg_is_booth_polyline": bool(np.array_equal(ll[n_app:], bll)),
        "closest_to_goal_before_final_leg_m": round(float(dist_goal[:n_app].min()), 1),
        "min_radius_m": round(circumradius(en, 2), 1),
        "route_to_box_edge_m": round(float(edge), 1),
        "profile_rows": len(rows), "profile_length_m": float(rows[-1]["s_m"]),
        "raw_hug_max_climb_grade": round(float(np.max(np.diff(raw) / np.diff(s_env))), 3),
        "envelope_max_climb_grade": round(float(np.max(np.diff(alt) / np.diff(s_env))), 3),
        "envelope_max_descent_grade": round(float(np.max(-np.diff(alt) / np.diff(s_env))), 3),
        "ground_m": [round(float(ground.min()), 1), round(float(ground.max()), 1)],
        "floor_agl_min_m": round(float(floor_agl.min()), 1), "route_exposed_fraction_at_120m": round(float(np.mean(floor_agl < 120.0)), 3),
        "header_mission_id": header["mission_id"], "header_box_m": header["grid"]["requested_box_m"], "header_route_length_m": header["route"]["length_m"],
        "config_box_m": cfg["box"]["size_m"], "radar_same_as_booth": cfg["radar"] == booth["radar"],
        "seconds_at_165_mps": round(float(s[-1]) / 165.0, 1), "seconds_at_211_mps": round(float(s[-1]) / 211.0, 1),
    }
    gates_path = bake["folder"] / (MISSION_ID + "_gates.json")
    if gates_path.exists():
        doc = json.loads(gates_path.read_text())
        gs = doc["gates"]
        gpos = np.array([[g["position_enu_m"][0], g["position_enu_m"][1], g["height_abs_m"]] for g in gs])
        gsm = np.array([g["s_m"] for g in gs])
        # the route flown at the envelope height: no pass further than 1.5 km along from a gate may come within 500 m of it
        line = np.column_stack([en[:len(s_env), 0], en[:len(s_env), 1], alt]) if len(s_env) <= len(en) else None
        other = np.inf
        if line is not None:
            for g, sg in zip(gpos, gsm):
                far = np.abs(s_env - sg) > 1500.0
                other = min(other, float(np.min(np.linalg.norm(line[far] - g, axis=1))))
        booth_side = json.loads((BOOTH_DIR / (MISSION_ID + "_gates.json")).read_text())["gates"]
        tail = gs[-len(booth_side):]
        out.update({
            "gates": len(gs), "gates_approach": sum(1 for g in gs if g.get("leg") == "approach"),
            "gates_ordered": bool(np.all(np.diff(gsm) > 0)), "gate_spacing_min_m": round(float(np.min(np.diff(gsm))), 1),
            "gate_spacing_max_m": round(float(np.max(np.diff(gsm))), 1),
            "gate_radius_m": [min(g["radius_m"] for g in gs), max(g["radius_m"] for g in gs)],
            "gate_clear_of_ground_min_m": round(min(g["height_agl_m"] - g["radius_m"] for g in gs), 1),
            "gate_to_other_pass_min_m": round(other, 1),
            "booth_gates_moved_max_m": round(max(math.hypot((a["lon"] - b["lon"]) * m_lon, (a["lat"] - b["lat"]) * m_lat) for a, b in zip(tail, booth_side)), 2),
            "booth_gates_height_change_max_m": round(max(abs(a["height_abs_m"] - b["height_abs_m"]) for a, b in zip(tail, booth_side)), 2),
            "seconds_per_gate_at_165_mps": round(float(s[-1]) / 165.0 / len(gs), 1),
        })
    return out


def problems(rep):
    bad = []
    def need(ok, text):
        if not ok:
            bad.append(text)
    need(48000.0 <= rep["length_m"] <= 60000.0, "length %.0f m is outside 48 to 60 km" % rep["length_m"])
    need(rep["end_to_booth_goal_m"] <= 5.0, "the route ends %.1f m from the booth goal" % rep["end_to_booth_goal_m"])
    need(rep["final_leg_is_booth_polyline"], "the final leg is not the booth polyline")
    need(rep["closest_to_goal_before_final_leg_m"] >= 1200.0, "an early leg passes %.0f m from the goal" % rep["closest_to_goal_before_final_leg_m"])
    need(rep["min_radius_m"] >= 600.0, "a corner of %.0f m radius" % rep["min_radius_m"])
    need(rep["route_to_box_edge_m"] >= 300.0, "the route is %.0f m from the box edge" % rep["route_to_box_edge_m"])
    need(rep["header_mission_id"] == MISSION_ID and abs(rep["header_box_m"] - rep["config_box_m"]) < 1e-6, "the bake header does not match the config")
    need(abs(rep["header_route_length_m"] - rep["length_m"]) < 60.0, "the baked route length differs from the config's")
    need(rep["radar_same_as_booth"], "the radar moved")
    need(rep["envelope_max_climb_grade"] <= MAX_CLIMB_GRADE + 1e-6, "the gate envelope climbs at %.2f" % rep["envelope_max_climb_grade"])
    if "gates" in rep:
        need(20 <= rep["gates"] <= 26, "%d gates (20 to 26 wanted)" % rep["gates"])
        need(rep["gates_ordered"], "gates are not in route order")
        need(rep["gate_radius_m"][0] >= 55.0 and rep["gate_radius_m"][1] <= 130.0, "gate radius outside 55 to 130 m")
        need(rep["gate_clear_of_ground_min_m"] >= 10.0, "a gate ring is within %.1f m of the ground" % rep["gate_clear_of_ground_min_m"])
        need(rep["gate_to_other_pass_min_m"] >= 500.0, "another pass of the route comes within %.0f m of a gate" % rep["gate_to_other_pass_min_m"])
        need(rep["booth_gates_moved_max_m"] <= 5.0, "a booth gate moved %.1f m" % rep["booth_gates_moved_max_m"])
    else:
        bad.append("no gates sidecar")
    return bad


def cmd_check(_args):
    rep = report()
    print(json.dumps(rep, indent=1))
    bad = problems(rep)
    for b in bad:
        print("PROBLEM:", b)
    print("check: %s" % ("FAILED" if bad else "ok"))
    return 1 if bad else 0


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("command", choices=["design", "bake", "gates", "check", "all"])
    ap.add_argument("--preview", default=None, help="design: also write {route, way} lon/lat lists here (for a map overlay)")
    args = ap.parse_args(argv)
    if args.command == "all":
        for step in (cmd_design, cmd_bake, cmd_gates, cmd_check):
            code = step(args)
            if code:
                return code
        return 0
    return {"design": cmd_design, "bake": cmd_bake, "gates": cmd_gates, "check": cmd_check}[args.command](args)


if __name__ == "__main__":
    sys.exit(main())
