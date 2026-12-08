#!/usr/bin/env python3
"""ARCADE mission of ANTIPODE, the fifth aircraft (the supersonic high-altitude jet unlocked inside a play session), 2026-12-07.

  python -B arcade_nightjar_route.py design     # the route -> missions_arcade/real_nightjar_lauterbrunnen.json (prints the numbers)
  python -B arcade_nightjar_route.py bake       # generate.py build of that config into Content/.../RadarFloor/arcade/real_nightjar_lauterbrunnen
  python -B arcade_nightjar_route.py gates      # the gates sidecar (groundtruth.gates/1) on the designed flight height
  python -B arcade_nightjar_route.py check      # the numbers of the finished mission (exit 1 on a problem)
  python -B arcade_nightjar_route.py all        # design, bake, gates, check

A HIGH route for a FAST aircraft, on the existing Lauterbrunnen / Jungfrau raster (the same raster and box as the arcade HALCYON mission; nothing of
HALCYON's is touched: this mission has its own id, its own bake config in missions_arcade/ and its own bake folder under RadarFloor/arcade/). The id
keeps the site word "lauterbrunnen" on purpose: the look subsystem (Look/GTFlyLookSubsystem.cpp, PickSiteProfile) picks its alpine profile, the one
that keeps the snow from clipping, by that word in the mission id. Visitors see "Jungfrau, Switzerland".
  1. east from above the Saxettal at 3,000 m, over the Lauterbrunnen trough and Wengen, between the Lauberhorn and the Tschuggen;
  2. along the Eiger north wall (the wall on the right, its top 950 m above the aircraft);
  3. a left-hand U turn of 3.7 km radius round the whole Grindelwald basin;
  4. west along the north rim (First, Bussalp, Schynige Platte), climbing;
  5. a left-hand turn of 130 degrees over the mouth of the Lauterbrunnen valley;
  6. the run-in: a 9 km straight over Wengen and the Wengernalp, climbing to thread the Jungfraujoch between the Moench and the Jungfrau;
  7. down the Jungfraufirn to Konkordiaplatz, the head of the Aletsch glacier (goal and relay).

Why this shape: at the jet's cruise speed a level turn at the bank limit has a radius of about 2.3 km, so every corner is an arc of 3.4 km or wider
(about two thirds of the turn the aircraft has). The 20 km box holds two such turns and the straights between them, no more. The whole route is flown
between 3,000 and 3,800 m: above every ridge it crosses, below the four-thousanders it passes.

Heights: FLIGHT_PROFILE is the designed flight height along the route (metres, WGS84 ellipsoidal like the raster). The gates sit ON it, and `design`
proves it clear of the terrain (CLEARANCE_M above the highest ground within LATERAL_M of the line). The baked route profile's flight_alt_m is the usual
illustrative terrain hug (route.agl_m) and is not used by the gates.

Heights come only from the Cesium World Terrain raster (never Google geometry). The radar is the booth HALCYON mission's, unchanged; with radar rules
off in the arcade its floor only feeds the loader and the Brief. ILLUSTRATIVE: generic fictional aircraft and radar.
"""
import argparse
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
from rfloor import fobhgt, geo, mission, route_tools  # noqa: E402

MISSION_ID = "real_nightjar_lauterbrunnen"
AIRCRAFT_ID = "ANTIPODE"
ARCADE_CFG = HERE / "missions_arcade" / (MISSION_ID + ".json")
REAL = HERE.parents[1] / "Content" / "GroundTruthData" / "RadarFloor" / "real"
ARCADE_DIR = HERE.parents[1] / "Content" / "GroundTruthData" / "RadarFloor" / "arcade" / MISSION_ID
RASTER = REAL / "lauterbrunnen_cwt_20000m_20m.fobhgt"

STEP_M = 50.0
BOX = {"size_m": 20000.0, "cell_m": 30.0, "center_lat": 46.58, "center_lon": 7.94}      # the arcade HALCYON box (the whole raster less a margin)
RADAR = {"lat": 46.503737, "lon": 7.937268, "antenna_height_m": 15.0, "max_range_m": None}   # the booth HALCYON radar, unchanged
CRUISE_MPS = 400.0             # the design speed of the route; GTAircraft.cpp owns the aircraft's real cruise speed
PAR_FACTOR = 1.05             # par = the route at the design speed plus 5 percent (the scripted route pilot at cruise needs 0.99 of length / speed)
MIN_RADIUS_M = 3400.0
LATERAL_M = 500.0              # the flight height is proved clear of the highest ground within this distance of the line ...
CLEARANCE_M = 300.0            # ... by at least this much (the pass itself: PASS_CLEARANCE_M over the saddle line)
PASS_CLEARANCE_M = 250.0
PASS_HEIGHT_OVER_CREST_M = 360.0   # the flight height over the lowest point of the crest (the gate ring there clears the ice by 140 m)
GATE_RADIUS_M = 220.0
GOAL_RADIUS_M = 600.0

# Real places (lon, lat). The pass is found on the raster: the lowest point of the crest between the two summits.
JUNGFRAU = (7.9626, 46.5368)
MOENCH = (7.9973, 46.5585)
KONKORDIA = (8.0310, 46.5005)

# The route in the raster's own east/north frame (km about the raster centre, 46.578 N 7.94 E), before the pass is tied in.
START_KM = (-8.60, 1.70)                # above the Saxettal head, flying east
EIGER_LEG_Y_KM = 1.70                   # the first leg: 1.7 km north of the Eiger summit line, the wall on the right (about 1.5 km from the rock at flight height)
UTURN_EAST_KM = 8.40                    # the east end of the U turn (further east the turn crosses the Ostegg ridge of the Eiger with 110 m to spare)
UTURN_RADIUS_M = 3750.0
RIM_LEG_Y_KM = 9.22                     # the north rim leg (the raster ends at 10.4)
RUNIN_HEADING_DEG = 140.0               # the run-in crosses the crest at right angles
RUNIN_TURN_RADIUS_M = 3400.0
PASS_TURN_RADIUS_M = 6000.0             # the small right-hand bend at the pass onto the glacier

# The designed flight height: (distance along the route as a fraction of named points, height). Filled in by flight_profile().
#   start, the Eiger wall, round the basin, the rim, the turn, the run-in, the pass, the glacier.
PROFILE_START_M = 3000.0
PROFILE_UTURN_END_M = 3250.0
PROFILE_RIM_END_M = 3350.0
PROFILE_RUNIN_START_M = 3450.0
PROFILE_GOAL_M = 3250.0
PROFILE_SMOOTH_M = 700.0                # the corners of the height line are rounded over this distance either side

# Gates: spacing along the route, and where none may stand.
GATE_SPACING_M = 3200.0
GATE_FIRST_M = 2600.0
GATE_KEEP_FROM_CROSSING_M = 800.0       # the first leg and the run-in cross above Wengen (at different heights)
GATE_KEEP_FROM_GOAL_M = 1300.0


def _unit(v):
    return v / np.linalg.norm(v)


def fillet(pts, radii):
    """Polyline with corner i (1 .. n-2) replaced by an arc of radii[i]; dense (about 12 m) points. Raises if two arcs overlap on a leg.
    (The same construction as arcade_halcyon_route.py's.)"""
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
        if tangents[i] + tangents[i + 1] > leg + 1e-6:
            raise SystemExit("leg %d (%.0f m) is too short for the arcs at its ends (%.0f + %.0f m); move a waypoint or lower a radius"
                             % (i, leg, tangents[i], tangents[i + 1]))
    return np.array(out)


def resample_from_start(dense, step):
    """Points whose CHORDS are exactly `step` metres, walked from the START (kept exactly); the leftover at the end (under one step) is dropped.
    Exact chords, because the bake's route profile stations are multiples of step_m of chord length: every point is then a station."""
    d = np.concatenate([[0.0], np.cumsum(np.hypot(*np.diff(dense, axis=0).T))])
    fine = np.append(np.arange(0.0, d[-1], 2.0), d[-1])
    line = np.stack([np.interp(fine, d, dense[:, 0]), np.interp(fine, d, dense[:, 1])], axis=1)
    out = [line[0]]
    k = 0
    while True:
        p = out[-1]
        found = None
        while k + 1 < len(line):
            a, b = line[k], line[k + 1]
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
    return np.array(out)


def circumradius(pts, span):
    """Smallest radius of the circles through points i-span, i, i+span."""
    r = np.inf
    for i in range(span, len(pts) - span):
        a, b, c = pts[i - span], pts[i], pts[i + span]
        ab, bc, ca = np.hypot(*(b - a)), np.hypot(*(c - b)), np.hypot(*(a - c))
        area2 = abs((b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]))
        if area2 > 1e-6:
            r = min(r, ab * bc * ca / (2.0 * area2))
    return float(r)


def find_pass(site):
    """The Jungfraujoch on the raster: the lowest point of the crest between the Jungfrau and the Moench. Returns (east, north, height, crest bearing)."""
    a, b = T.lonlat_to_enu(site, [JUNGFRAU, MOENCH])
    along = _unit(b - a)
    across = np.array([-along[1], along[0]])
    best = None
    for f in np.linspace(0.15, 0.85, 141):
        base = a + (b - a) * f
        offs = np.linspace(-700.0, 700.0, 141)
        pts = base[None, :] + offs[:, None] * across[None, :]
        h = site["grid"].sample(pts[:, 0], pts[:, 1])
        k = int(np.argmax(h))
        if best is None or h[k] < best[2]:
            best = (float(pts[k, 0]), float(pts[k, 1]), float(h[k]))
    bearing = math.degrees(math.atan2(along[0], along[1])) % 360.0
    return best[0], best[1], best[2], bearing


def build_route():
    """The polyline (site east/north metres, exact 50 m chords from the start), its lon/lat, and the named distances along it."""
    site = T.load_site(RASTER)
    pe, pn, ph, crest_bearing = find_pass(site)
    konk = T.lonlat_to_enu(site, [KONKORDIA])[0]
    hd = math.radians(RUNIN_HEADING_DEG)
    run = np.array([math.sin(hd), math.cos(hd)])
    p_pass = np.array([pe, pn])
    y1, y2 = EIGER_LEG_Y_KM * 1000.0, RIM_LEG_Y_KM * 1000.0
    xe = UTURN_EAST_KM * 1000.0
    # the corner where the rim leg (flying west along y2) meets the run-in line (through the pass on RUNIN_HEADING_DEG)
    t = (y2 - p_pass[1]) / run[1]
    corner = p_pass + run * t
    way = np.array([
        [START_KM[0] * 1000.0, START_KM[1] * 1000.0],
        [xe, y1],                                   # U turn, south-east corner
        [xe, y2],                                   # U turn, north-east corner
        corner,                                     # the 130 degree turn onto the run-in
        p_pass,                                     # the Jungfraujoch
        konk,                                       # Konkordiaplatz
    ])
    u_r = min(UTURN_RADIUS_M, 0.5 * (y2 - y1) - 5.0)
    radii = [0.0, u_r, u_r, RUNIN_TURN_RADIUS_M, PASS_TURN_RADIUS_M, 0.0]
    dense = fillet(way, radii)
    pts = resample_from_start(dense, STEP_M)
    if not site["grid"].contains(pts[:, 0], pts[:, 1]).all():
        raise SystemExit("the route leaves the raster")
    s = np.arange(len(pts)) * STEP_M
    def s_of(p):
        return float(s[int(np.argmin(np.hypot(pts[:, 0] - p[0], pts[:, 1] - p[1])))])
    # where the first leg and the run-in cross (the run-in line at y1)
    tc = (y1 - p_pass[1]) / run[1]
    cross = p_pass + run * tc
    first_leg = s < (xe - UTURN_RADIUS_M - START_KM[0] * 1000.0)
    k1 = int(np.argmin(np.where(first_leg, np.hypot(pts[:, 0] - cross[0], pts[:, 1] - cross[1]), np.inf)))
    k2 = int(np.argmin(np.where(~first_leg, np.hypot(pts[:, 0] - cross[0], pts[:, 1] - cross[1]), np.inf)))
    named = {
        "uturn_start_m": s_of([xe - u_r, y1]), "uturn_end_m": s_of([xe - u_r, y2]),
        "runin_start_m": s_of(corner + run * RUNIN_TURN_RADIUS_M * math.tan(math.radians(0.5 * (270.0 - RUNIN_HEADING_DEG)))),
        "pass_m": s_of(p_pass), "goal_m": float(s[-1]),
        "crossing_first_m": float(s[k1]), "crossing_runin_m": float(s[k2]),
    }
    named["rim_end_m"] = s_of(corner + np.array([1.0, 0.0]) * RUNIN_TURN_RADIUS_M * math.tan(math.radians(0.5 * (270.0 - RUNIN_HEADING_DEG))))
    ll = np.round(T.enu_to_lonlat(site, pts), 7)
    info = {
        "points": int(len(pts)), "length_m": float(s[-1]), "min_radius_m": round(circumradius(pts, 4), 1),
        "pass": {"east_m": round(pe, 1), "north_m": round(pn, 1), "crest_m": round(ph, 1), "crest_bearing_deg": round(crest_bearing, 1),
                 "lonlat": [float(v) for v in np.round(T.enu_to_lonlat(site, np.array([p_pass]))[0], 6)]},
        "waypoints_enu_site_frame": [[round(float(x), 1), round(float(y), 1)] for x, y in way], "named_m": named,
    }
    return site, pts, ll, s, info


def flight_profile(s, named, pass_crest_m):
    """The designed flight height at the stations s."""
    pass_alt = pass_crest_m + PASS_HEIGHT_OVER_CREST_M
    ctrl = [
        (0.0, PROFILE_START_M),
        (named["uturn_start_m"], PROFILE_START_M),
        (named["uturn_end_m"], PROFILE_UTURN_END_M),
        (named["rim_end_m"], PROFILE_RIM_END_M),
        (named["runin_start_m"], PROFILE_RUNIN_START_M),
        (named["pass_m"] - 900.0, pass_alt),
        (named["pass_m"] + 300.0, pass_alt),
        (named["goal_m"], PROFILE_GOAL_M),
    ]
    raw = np.interp(s, [c[0] for c in ctrl], [c[1] for c in ctrl])
    w = max(1, int(round(PROFILE_SMOOTH_M / STEP_M)))
    pad = np.pad(raw, w, mode="edge")
    kernel = np.ones(2 * w + 1) / (2 * w + 1)
    return np.convolve(pad, kernel, mode="valid"), ctrl


def clearance_report(site, pts, s, alt):
    """Ground on the line, the highest ground within LATERAL_M, and the flight height above both."""
    ground = site["grid"].sample(pts[:, 0], pts[:, 1])
    wall = route_tools.lateral_clearance(site["grid"], pts, LATERAL_M)
    return ground, wall, alt - ground, alt - wall


def cmd_design(args):
    site, pts, ll, s, info = build_route()
    named = info["named_m"]
    alt, ctrl = flight_profile(s, named, info["pass"]["crest_m"])
    ground, wall, agl, clear = clearance_report(site, pts, s, alt)
    grade = np.diff(alt) / STEP_M
    worst = int(np.argmin(clear))
    print("route: %d points, %.1f km, tightest arc %.0f m; pass at %s crest %.0f m (crest bearing %.0f deg)" % (
        info["points"], info["length_m"] / 1000.0, info["min_radius_m"], info["pass"]["lonlat"], info["pass"]["crest_m"], info["pass"]["crest_bearing_deg"]))
    print("named distances (km):", {k: round(v / 1000.0, 2) for k, v in named.items()})
    print("flight height %.0f .. %.0f m, grade %+.3f .. %+.3f, above the line %.0f .. %.0f m, above the highest ground within %.0f m: %.0f m at s=%.1f km" % (
        alt.min(), alt.max(), grade.min(), grade.max(), agl.min(), agl.max(), LATERAL_M, clear[worst], s[worst] / 1000.0))
    print("  s km | flight | ground | wall(%d m) | clear" % LATERAL_M)
    for k in range(0, len(s), 20):
        print("  %5.1f | %6.0f | %6.0f | %6.0f | %5.0f%s" % (s[k] / 1000.0, alt[k], ground[k], wall[k], clear[k], "  <" if clear[k] < CLEARANCE_M else ""))
    cfg = {
        "mission_id": MISSION_ID, "aircraft_id": AIRCRAFT_ID, "illustrative": True,
        "description": ("ANTIPODE ARCADE high run, Jungfrau, Swiss Alps: east at 3,000 m over the Lauterbrunnen trough and Wengen, along the Eiger north wall, a "
                        "wide left turn round the Grindelwald basin, west along the north rim, a second wide left turn over the valley mouth, then the "
                        "run-in over the Wengernalp through the Jungfraujoch between the Moench and the Jungfrau and down the Jungfraufirn to Konkordiaplatz."),
        "terrain": {"kind": "fobhgt1", "path": "../../../Content/GroundTruthData/RadarFloor/real/" + RASTER.name},
        "box": dict(BOX), "radar": dict(RADAR),
        "curvature": {"earth_radius_m": 6371000, "refraction_k": 0.0},
        "mesh": {"cell_m": 60.0, "lod_factor": 4, "agl_ref_m": 200},
        "route": {"polyline_lonlat": [[float(a), float(b)] for a, b in ll], "step_m": STEP_M, "agl_m": 450.0, "cruise_speed_mps": CRUISE_MPS,
                  "lateral_clearance_m": LATERAL_M},
        "start": {"lon": float(ll[0, 0]), "lat": float(ll[0, 1]), "note": "above the head of the Saxettal at %.0f m, flying east" % PROFILE_START_M},
        "goal": {"lon": float(ll[-1, 0]), "lat": float(ll[-1, 1]), "note": "Konkordiaplatz, the head of the Aletsch glacier"},
        "relay": {"lon": float(ll[-1, 0]), "lat": float(ll[-1, 1]), "note": "the relay sits at the route end, on the ice of Konkordiaplatz"},
        "par_time_s": round(PAR_FACTOR * info["length_m"] / CRUISE_MPS, 1),
        "_design": {
            "mode": "arcade_nightjar_high_run", "route_length_m": info["length_m"], "min_radius_m": info["min_radius_m"], "r_min_design_m": MIN_RADIUS_M,
            "pass": info["pass"], "named_m": named, "waypoints_enu_site_frame": info["waypoints_enu_site_frame"],
            "flight_profile_control_m": [[round(a, 1), round(b, 1)] for a, b in ctrl], "flight_profile_smooth_m": PROFILE_SMOOTH_M,
            "flight_height_m": [round(float(alt.min()), 1), round(float(alt.max()), 1)],
            "clearance_over_highest_ground_within_%dm_min_m" % LATERAL_M: round(float(clear.min()), 1),
            "start_height_abs_m": round(float(alt[0]), 1), "start_ground_m": round(float(ground[0]), 1), "start_agl_m": round(float(alt[0] - ground[0]), 1),
            "radar_note": "the booth HALCYON radar, unchanged; the route flies in its view (radar rules are off in the arcade)",
            "commands": ["python -B arcade_nightjar_route.py design", "python -B arcade_nightjar_route.py bake", "python -B arcade_nightjar_route.py gates",
                         "python -B arcade_nightjar_route.py check"],
        },
        "arcade": {"note": "Terrain Run Arcade: the mission of the session-unlock aircraft. Written by Tools/radar_floor/arcade_nightjar_route.py.",
                   "goal_radius_m": GOAL_RADIUS_M, "gate_radius_m": GATE_RADIUS_M},
    }
    ARCADE_CFG.parent.mkdir(parents=True, exist_ok=True)
    with open(ARCADE_CFG, "w", newline="\n") as handle:
        handle.write(json.dumps(cfg, indent=1) + "\n")
    print("wrote", ARCADE_CFG, "par %.1f s (%.2f x the route at %.0f m/s)" % (cfg["par_time_s"], PAR_FACTOR, CRUISE_MPS))
    if args.preview:
        gates = [[float(ll[k, 0]), float(ll[k, 1])] for k in gate_stations(s, named)]
        Path(args.preview).write_text(json.dumps({"route": [[float(a), float(b)] for a, b in ll], "gates": gates,
                                                  "way": [[float(a), float(b)] for a, b in T.enu_to_lonlat(site, np.array(info["waypoints_enu_site_frame"]))]}))
    bad = []
    if clear.min() < min(CLEARANCE_M, PASS_CLEARANCE_M) - 1.0:
        bad.append("the flight height is only %.0f m above the ground near s=%.1f km" % (clear.min(), s[worst] / 1000.0))
    for b in bad:
        print("PROBLEM:", b)
    return 1 if bad else 0


def cmd_bake(_args):
    cfg = mission.load_config(ARCADE_CFG)
    t0 = time.time()
    header = mission.build(cfg, ARCADE_DIR, quiet=False)
    print("wrote %s in %.1f s" % (ARCADE_DIR, time.time() - t0))
    problems_found = mission.verify(ARCADE_DIR, MISSION_ID)
    if problems_found:
        print("VERIFY FAILED:", problems_found)
        return 1
    print("verify ok, content_hash", header["content_hash"])
    return 0


# ---------------------------------------------------------------------------------------------------------------------
# Baked data (the same reading of the bake as arcade_halcyon_route.py: the gates must sit on the GAME's ground raster)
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


def core_ground_grid(bake):
    """The flight core's OWN ground raster (GTHeightGridIO.cpp, GTComputeEnuLayout and GTResampleGeoGridToEnu): the baked lon/lat ground resampled to a
    square east/north raster in the mesh frame, float32. The game puts a gate at this raster's ground plus height_agl_m (GTLoadGates) and checks the
    file's height_abs_m against it."""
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


def gate_stations(s, named):
    """Station indices of the gates: every GATE_SPACING_M from GATE_FIRST_M, one exactly at the pass, none near the crossing above Wengen or the goal."""
    wanted = list(np.arange(GATE_FIRST_M, named["pass_m"] - 0.6 * GATE_SPACING_M, GATE_SPACING_M))
    wanted.append(named["pass_m"])
    wanted.extend(np.arange(named["pass_m"] + GATE_SPACING_M * 0.8, named["goal_m"] - GATE_KEEP_FROM_GOAL_M, GATE_SPACING_M * 0.8))
    out = []
    for w in wanted:
        for c in (named["crossing_first_m"], named["crossing_runin_m"]):
            if abs(w - c) < GATE_KEEP_FROM_CROSSING_M:
                w = c + GATE_KEEP_FROM_CROSSING_M if w >= c else c - GATE_KEEP_FROM_CROSSING_M
        out.append(int(round(w / STEP_M)))
    return sorted(set(k for k in out if 1 <= k <= len(s) - 2))


def cmd_gates(_args):
    cfg = json.loads(ARCADE_CFG.read_text())
    named = cfg["_design"]["named_m"]
    bake = load_bake()
    rows = bake["rows"]
    s = np.array([float(r["s_m"]) for r in rows])
    alt, _ = flight_profile(s, named, cfg["_design"]["pass"]["crest_m"])
    pts = [core_en(bake, float(r["lon"]), float(r["lat"])) for r in rows]
    gates = []
    for i, k in enumerate(gate_stations(s, named)):
        e, n, _ = pts[k]
        de, dn = pts[k + 1][0] - pts[k - 1][0], pts[k + 1][1] - pts[k - 1][1]
        norm = math.hypot(de, dn)
        fe, fn = de / norm, dn / norm
        e, n = round(e, 2), round(n, 2)
        ground = round(core_ground(bake, e, n), 2)
        agl = round(float(alt[k]) - ground, 2)
        if agl < GATE_RADIUS_M + 10.0:
            raise SystemExit("gate %d (s=%.0f m): only %.1f m above the ground there for a %.0f m radius" % (i + 1, s[k], agl, GATE_RADIUS_M))
        gate = {
            "id": i + 1, "s_m": float(s[k]), "offset_m": 0.0, "height_agl_m": agl, "radius_m": GATE_RADIUS_M,
            "position_enu_m": [e, n, round(ground + agl - bake["origin"]["height_m"], 2)],
            "forward_unit": [round(fe, 4), round(fn, 4), 0.0],
            "lon": round(float(rows[k]["lon"]), 6), "lat": round(float(rows[k]["lat"]), 6), "ground_m": ground, "height_abs_m": round(ground + agl, 2),
        }
        if abs(s[k] - named["pass_m"]) < 1.0:
            gate["note"] = "the Jungfraujoch, between the Moench and the Jungfrau"
        gates.append(gate)
    doc = {
        "schema": "groundtruth.gates/1", "mission_id": MISSION_ID, "aircraft_id": AIRCRAFT_ID, "count": len(gates), "radius_m": GATE_RADIUS_M,
        "cruise_speed_mps": CRUISE_MPS,
        "note": "ARCADE high run. Gates on the baked route line at the DESIGNED flight height (arcade_nightjar_route.py FLIGHT_PROFILE: %.0f to %.0f m, "
                "at least %.0f m above the highest ground within %.0f m of the line); optional, missing one never ends the run. "
                "Written by Tools/radar_floor/arcade_nightjar_route.py." % (alt.min(), alt.max(), min(CLEARANCE_M, PASS_CLEARANCE_M), LATERAL_M),
        "pass_test": "A path segment From->To passes a gate (centre C, radius_m R) when the closest approach of the segment to C is within R (3-D, mesh ENU metres). Gates are taken in order.",
        "gates": gates,
    }
    out = ARCADE_DIR / (MISSION_ID + "_gates.json")
    with open(out, "w", newline="\n") as handle:
        handle.write(json.dumps(doc, indent=1) + "\n")
    print("wrote %s: %d gates, s km %s, heights %s" % (out, len(gates), [round(g["s_m"] / 1000.0, 1) for g in gates], [round(g["height_abs_m"]) for g in gates]))
    return 0


def report():
    cfg = json.loads(ARCADE_CFG.read_text())
    named = cfg["_design"]["named_m"]
    bake = load_bake()
    header, rows, frame = bake["header"], bake["rows"], bake["frame"]
    ll = np.asarray(cfg["route"]["polyline_lonlat"], float)
    en = np.array([core_en(bake, a, b)[:2] for a, b in ll])
    chord = np.hypot(*np.diff(en, axis=0).T)
    s = np.concatenate([[0.0], np.cumsum(chord)])
    s_rows = np.array([float(r["s_m"]) for r in rows])
    alt, _ = flight_profile(s_rows, named, cfg["_design"]["pass"]["crest_m"])
    ground = np.array([float(r["ground_m"]) for r in rows])
    grid = header["grid"]
    m_lon, m_lat = frame.metres_per_degree()
    edge = min((ll[:, 0].min() - grid["west"]) * m_lon, (grid["east"] - ll[:, 0].max()) * m_lon, (ll[:, 1].min() - grid["south"]) * m_lat,
               (grid["north"] - ll[:, 1].max()) * m_lat)
    out = {
        "length_m": round(float(s[-1]), 1), "points": int(len(ll)), "min_radius_m": round(circumradius(en, 4), 1), "route_to_box_edge_m": round(float(edge), 1),
        "profile_rows": len(rows), "profile_length_m": float(rows[-1]["s_m"]),
        "flight_height_m": [round(float(alt.min()), 1), round(float(alt.max()), 1)],
        "flight_grade": [round(float(np.min(np.diff(alt) / np.diff(s_rows))), 3), round(float(np.max(np.diff(alt) / np.diff(s_rows))), 3)],
        "flight_above_line_min_m": round(float(np.min(alt - ground)), 1),
        "ground_m": [round(float(ground.min()), 1), round(float(ground.max()), 1)],
        "header_mission_id": header["mission_id"], "header_box_m": header["grid"]["requested_box_m"], "header_route_length_m": header["route"]["length_m"],
        "par_s": cfg["par_time_s"], "seconds_at_340_mps": round(float(s[-1]) / 340.0, 1), "seconds_at_400_mps": round(float(s[-1]) / 400.0, 1),
        "start_agl_m": cfg["_design"]["start_agl_m"],
    }
    gates_path = bake["folder"] / (MISSION_ID + "_gates.json")
    if gates_path.exists():
        gs = json.loads(gates_path.read_text())["gates"]
        gpos = np.array([[g["position_enu_m"][0], g["position_enu_m"][1], g["height_abs_m"]] for g in gs])
        gsm = np.array([g["s_m"] for g in gs])
        line = np.column_stack([en[:len(s_rows), 0], en[:len(s_rows), 1], alt[:len(en)]])
        other = np.inf
        for g, sg in zip(gpos, gsm):
            far = np.abs(s_rows[:len(line)] - sg) > 2500.0
            other = min(other, float(np.min(np.linalg.norm(line[far] - g, axis=1))))
        out.update({
            "gates": len(gs), "gates_ordered": bool(np.all(np.diff(gsm) > 0)), "gate_spacing_m": [round(float(np.min(np.diff(gsm))), 1), round(float(np.max(np.diff(gsm))), 1)],
            "gate_radius_m": [min(g["radius_m"] for g in gs), max(g["radius_m"] for g in gs)],
            "gate_clear_of_ground_min_m": round(min(g["height_agl_m"] - g["radius_m"] for g in gs), 1),
            "gate_height_step_max_m": round(float(np.max(np.abs(np.diff(gpos[:, 2])))), 1),
            "gate_to_other_pass_min_m": round(other, 1),
        })
    return out


def problems(rep):
    bad = []

    def need(ok, text):
        if not ok:
            bad.append(text)

    need(45000.0 <= rep["length_m"] <= 60000.0, "length %.0f m is outside 45 to 60 km" % rep["length_m"])
    need(rep["min_radius_m"] >= MIN_RADIUS_M - 60.0, "a corner of %.0f m radius" % rep["min_radius_m"])
    need(rep["route_to_box_edge_m"] >= 600.0, "the route is %.0f m from the box edge" % rep["route_to_box_edge_m"])
    need(rep["header_mission_id"] == MISSION_ID, "the bake header does not match the config")
    need(abs(rep["header_route_length_m"] - rep["length_m"]) < 60.0, "the baked route length differs from the config's")
    need(rep["flight_above_line_min_m"] >= PASS_CLEARANCE_M, "the flight height is %.0f m above the ground somewhere" % rep["flight_above_line_min_m"])
    need(max(abs(rep["flight_grade"][0]), abs(rep["flight_grade"][1])) <= 0.12, "the flight height changes at a grade of %s" % rep["flight_grade"])
    if "gates" in rep:
        need(12 <= rep["gates"] <= 20, "%d gates (12 to 20 wanted)" % rep["gates"])
        need(rep["gates_ordered"], "gates are not in route order")
        need(rep["gate_clear_of_ground_min_m"] >= 10.0, "a gate ring is within %.1f m of the ground" % rep["gate_clear_of_ground_min_m"])
        need(rep["gate_to_other_pass_min_m"] >= 500.0, "another pass of the route comes within %.0f m of a gate" % rep["gate_to_other_pass_min_m"])
        need(rep["gate_height_step_max_m"] <= 260.0, "two neighbouring gates differ by %.0f m in height" % rep["gate_height_step_max_m"])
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
    ap.add_argument("--preview", default=None, help="design: also write {route, way, gates} lon/lat lists here (for a map overlay)")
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
