#!/usr/bin/env python3
"""TERRAIN RUN ARCADE: the long PETREL route in Waimea Canyon (ARCADE.md feature 8, 2026-12-07).

  python -B arcade_petrel_route.py design    # writes missions_arcade/vr_petrel_kauai_waimea.json
  python -B arcade_petrel_route.py bake      # generate.py build into Content/GroundTruthData/RadarFloor/arcade/vr_petrel_kauai_waimea
  python -B arcade_petrel_route.py gates     # writes the gates sidecar into the bake folder
  python -B arcade_petrel_route.py check     # prints the numbers recomputed from the written files (tests/test_arcade_missions.py checks all four long missions)
  python -B arcade_petrel_route.py all

The booth route (929 m, 33 s) is the last window of one smoothed D8 flow line of the 12 km raster. The arcade route is the WHOLE of that flow line
from its head (4.4 km upstream of the booth start, a steady 7 percent descent between walls 85 to 315 m apart at 40 m), reached by a lead-in along
the canyon rim above the valley head (the crest; the ground beyond it falls 600 m into the main canyon), and then the booth route itself: the same goal, relay and final approach, so the scan finale does not move.
The booth config, bake and Config/missions.json are not touched; the box grows, so the frame moves (the generator converts through lon/lat).
Gates: the booth's own on the final leg, and a slalom on the new legs (one about every 10 s). Every number is ASSUMED and ILLUSTRATIVE.
"""
import argparse
import json
import math
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
sys.dont_write_bytecode = True

import numpy as np  # noqa: E402

import trench_assess as T  # noqa: E402
from rfloor import fobhgt, geo, route_tools, trench  # noqa: E402

MISSION_ID = "vr_petrel_kauai_waimea"
BASE = HERE / "missions" / (MISSION_ID + ".json")
OUT = HERE / "missions_arcade" / (MISSION_ID + ".json")
BAKE = HERE.parents[1] / "Content/GroundTruthData/RadarFloor/arcade" / MISSION_ID
BOOTH_BAKE = HERE.parents[1] / "Content/GroundTruthData/RadarFloor/real" / MISSION_ID

P = dict(cruise_mps=28.0, sigma_m=50.0, blend_stations=5, lead_in_m=2400.0, crest_fan_deg=25, crest_look_m=120.0, crest_swing=0.35, approach_sigma_m=40.0,
         box_margin_m=250.0, cell_m=5.0, gate_radius_m=18.0, gate_first_m=160.0, gate_spacing_m=(250.0, 290.0, 270.0, 310.0), gate_agl_m=(24.0, 30.0, 22.0, 34.0, 26.0),
         gate_offset_m=14.0, gate_wall_margin_m=34.0, gate_tail_m=150.0)


def hermite_blend(p0, t0, p1, t1, step=10.0):
    chord = float(np.hypot(*(p1 - p0)))
    k = max(2, int(round(chord / step)))
    m0, m1 = t0 / np.hypot(*t0) * chord, t1 / np.hypot(*t1) * chord
    out = []
    for i in range(1, k):
        s = i / k
        h00, h10, h01, h11 = 2 * s ** 3 - 3 * s ** 2 + 1, s ** 3 - 2 * s ** 2 + s, -2 * s ** 3 + 3 * s ** 2, s ** 3 - s ** 2
        out.append(h00 * p0 + h10 * m0 + h01 * p1 + h11 * m1)
    return np.array(out)


def radius_at(pts):
    r = np.full(len(pts), np.inf)
    for i in range(1, len(pts) - 1):
        a, b, c = pts[i - 1], pts[i], pts[i + 1]
        ab, bc, ca = np.hypot(*(b - a)), np.hypot(*(c - b)), np.hypot(*(a - c))
        area2 = abs((b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]))
        r[i] = np.inf if area2 < 1e-9 else ab * bc * ca / (2.0 * area2)
    return r


def _site_and_line():
    base = json.loads(BASE.read_text())
    raster = (BASE.parent / base["terrain"]["path"]).resolve()
    site = T.load_site(raster)
    cur, _ = route_tools.resample(T.lonlat_to_enu(site, np.array(base["route"]["polyline_lonlat"], float)), 10.0)
    ln = None
    for cand in T.smooth_lines(T.raw_lines(site), P["sigma_m"]):
        p, _ = route_tools.resample(cand, 10.0)
        if np.min(np.hypot(p[:, 0] - cur[0, 0], p[:, 1] - cur[0, 1])) < 8.0 and np.min(np.hypot(p[:, 0] - cur[40, 0], p[:, 1] - cur[40, 1])) < 8.0:
            ln = p
            break
    if ln is None:
        raise SystemExit("the booth route is not on a flow line of sigma %.0f m" % P["sigma_m"])
    i0 = int(np.argmin(np.hypot(ln[:, 0] - cur[0, 0], ln[:, 1] - cur[0, 1])))
    return base, raster, site, cur, ln, i0


def _lead_in(site, head, tangent):
    """The lead-in: the canyon RIM. The flow line's head sits just under the rim ridge (the ground beyond it falls 600 m into the main canyon), so the
    lead-in is traced from the head backwards along the crest: every 10 m the heading may swing a little, towards the highest ground a look-ahead away.
    Returned in flight order (towards the head), with its ground profile."""
    grid = site["grid"]
    x, y = float(head[0]), float(head[1])
    h = math.atan2(-tangent[0], -tangent[1])                    # uphill, radians clockwise from north
    pts = []
    for _k in range(int(round(P["lead_in_m"] / 10.0))):
        best = None
        for dh in range(-P["crest_fan_deg"], P["crest_fan_deg"] + 1, 5):
            hh = h + math.radians(dh) * P["crest_swing"]
            px, py = x + math.sin(hh) * P["crest_look_m"], y + math.cos(hh) * P["crest_look_m"]
            if not grid.contains(np.array([px]), np.array([py]))[0]:
                continue
            z = float(grid.sample(px, py)) - 0.02 * abs(dh)
            if best is None or z > best[0]:
                best = (z, hh)
        if best is None:
            raise SystemExit("the rim trace left the raster")
        h = best[1]
        x += math.sin(h) * 10.0
        y += math.cos(h) * 10.0
        pts.append((x, y))
    return np.array(pts[::-1])


def build_route():
    base, raster, site, cur, ln, i0 = _site_and_line()
    B = P["blend_stations"]
    lead = _lead_in(site, ln[0], ln[10] - ln[0])
    up = ln[0:i0 - B]
    approach = trench.smooth_line(np.vstack([lead, up]), P["approach_sigma_m"])       # rounds the turn off the rim into the valley head (and the line's 48 m bend)
    approach, _ = route_tools.resample(approach, 10.0)
    join = hermite_blend(approach[-1], approach[-1] - approach[-2], cur[B], cur[B + 1] - cur[B - 1])
    seg, _ = route_tools.resample(np.vstack([approach, join, cur[B:]]), 10.0)
    seg[-1] = cur[-1]                                           # the booth goal, exactly
    grid = site["grid"]
    lead_g = np.array([float(grid.sample(px, py)) for px, py in approach[:len(lead)]])
    lead_grade = (lead_g[6:] - lead_g[:-6]) / 60.0
    info = {"lead_in_points": int(len(lead)), "lead_in_ground_m": [round(float(lead_g[0]), 1), round(float(lead_g.max()), 1), round(float(lead_g[-1]), 1)],
            "lead_in_steepest_grade": round(float(np.abs(lead_grade).max()), 3), "flow_line_stations_upstream": int(i0),
            "approach_tightest_radius_m": round(float(radius_at(approach)[2:-2].min()), 1),
            "booth_points_kept": int(len(cur) - B), "approach_length_m": round(float((len(approach) + len(join)) * 10.0), 1)}
    return base, raster, site, cur, seg, info


def cmd_design(_a):
    base, raster, site, cur, seg, info = build_route()
    grid, frame, dem = site["grid"], site["frame"], site["dem"]
    ll = T.enu_to_lonlat(site, seg)
    radar = T.lonlat_to_enu(site, np.array([[base["radar"]["lon"], base["radar"]["lat"]]]))[0]
    xs, ys = np.append(seg[:, 0], radar[0]), np.append(seg[:, 1], radar[1])
    size = math.ceil((max(xs.max() - xs.min(), ys.max() - ys.min()) + 2 * P["box_margin_m"]) / 100.0) * 100.0
    cx, cy = (xs.min() + xs.max()) / 2.0, (ys.min() + ys.max()) / 2.0
    m_lon, m_lat = frame.metres_per_degree()
    avail_x = (dem.east - dem.west) / 2.0 * m_lon - 160.0
    avail_y = (dem.north - dem.south) / 2.0 * m_lat - 160.0
    half = size / 2.0
    cx = float(np.clip(cx, -avail_x + half, avail_x - half))
    cy = float(np.clip(cy, -avail_y + half, avail_y - half))
    if xs.min() < cx - half + 60.0 or xs.max() > cx + half - 60.0 or ys.min() < cy - half + 60.0 or ys.max() > cy + half - 60.0:
        raise SystemExit("the route and the radar do not fit a %.0f m box inside the raster" % size)
    cla, clo, _ = frame.enu_to_llh(cx, cy, float(grid.sample(cx, cy)) - frame.h)
    length = float(np.sum(np.hypot(*np.diff(seg, axis=0).T)))
    g = np.array([float(grid.sample(x, y)) for x, y in seg])
    rad = radius_at(seg)
    hw = {}
    for lv in (20.0, 40.0):
        mc = trench.corridor_metrics(grid, seg, lv, reach_m=400.0, scaled_wall_window_m=150.0, span_m=60.0)
        hw[lv] = np.minimum(mc["width_left"], mc["width_right"])
    cfg = dict(base)
    cfg["description"] = "TERRAIN RUN ARCADE long route: " + base.get("description", "")
    cfg["box"] = {"size_m": size, "cell_m": P["cell_m"], "center_lat": round(float(cla), 6), "center_lon": round(float(clo), 6)}
    cfg["route"] = dict(base["route"], polyline_lonlat=[[round(float(x), 6), round(float(y), 6)] for x, y in ll])
    cfg["route"]["polyline_lonlat"][-1] = list(base["route"]["polyline_lonlat"][-1])
    cfg["start"] = {"lon": round(float(ll[0, 0]), 6), "lat": round(float(ll[0, 1]), 6), "note": "on the canyon rim north of the valley head (arcade lead-in)"}
    cfg["par_time_s"] = round(length / P["cruise_mps"], 1)
    cfg.pop("gates", None)                                       # the gates come from this tool's own step (the sidecar), not from the bake
    cfg["_design"] = {
        "mode": "arcade_petrel_waimea_whole_valley", "route_length_m": round(length, 1), "params": {k: (list(v) if isinstance(v, tuple) else v) for k, v in P.items()},
        "what": "a lead-in along the canyon rim (the crest above the valley head), the whole smoothed flow line from its head, then the booth route (its first %d stations replaced by the join)" % P["blend_stations"],
        "why": ["the booth route (929 m) is over in 33 s; the arcade wants about four minutes or more",
                "the booth route is the last window of this flow line, and the line has only %d stations upstream of the booth start, so the lead-in adds the rest" % info["flow_line_stations_upstream"],
                "radar rules are off in the arcade build; the radar, its floor and the lock proposal are kept as they are for the loader and the tests"],
        "checks": {"ground_m": [round(float(g.min()), 1), round(float(g.max()), 1)], "ground_start_m": round(float(g[0]), 1), "ground_end_m": round(float(g[-1]), 1),
                   "tightest_radius_m": round(float(rad[2:-2].min()), 1), "half_width_20m_min_m": round(float(hw[20.0].min()), 1),
                   "half_width_40m_min_m": round(float(hw[40.0].min()), 1), "steepest_ground_grade_over_60m": round(float(np.abs(g[6:] - g[:-6]).max() / 60.0), 3)},
        "commands": ["cd Unreal/GroundTruth/Tools/radar_floor", "python -B arcade_petrel_route.py design", "python -B arcade_petrel_route.py bake",
                     "python -B arcade_petrel_route.py gates", "python -B arcade_petrel_route.py check"],
    }
    cfg["_design"].update(info)
    cfg["arcade"] = {"note": "Terrain Run Arcade long mission (ARCADE.md feature 8). Same mission_id, radar, goal and relay as the booth mission, bigger box (the frame moves); "
                             "the booth files are untouched. Written by Tools/radar_floor/arcade_petrel_route.py.",
                     "legs": [{"name": "canyon rim", "to": "the valley head", "from_s_m": 0.0},
                              {"name": "valley run", "to": "the booth start", "from_s_m": round(info["lead_in_points"] * 10.0, 1)},
                              {"name": "booth route", "to": "the relay shelf", "from_s_m": info["approach_length_m"]}],
                     "seconds_at_cruise": round(length / P["cruise_mps"], 1)}
    OUT.parent.mkdir(parents=True, exist_ok=True)
    OUT.write_text(json.dumps(cfg, indent=1) + "\n")
    print("route %.0f m (%.1f s at %.0f m/s), lead-in ground %s, steepest lead-in grade %.3f, approach tightest radius %.0f m; box %.0f m about %.6f, %.6f" % (
        length, length / P["cruise_mps"], P["cruise_mps"], info["lead_in_ground_m"], info["lead_in_steepest_grade"], info["approach_tightest_radius_m"], size, cla, clo))
    print("checks:", json.dumps(cfg["_design"]["checks"]))
    print("wrote", OUT)
    return 0


def cmd_bake(_a):
    BAKE.mkdir(parents=True, exist_ok=True)
    return subprocess.call([sys.executable, "-B", str(HERE / "generate.py"), "build", "--mission", str(OUT), "--out", str(BAKE)], cwd=str(HERE))


def _baked():
    hdr = json.loads((BAKE / (MISSION_ID + "_floor.json")).read_text())
    mo = hdr["mesh_origin"]
    frame = geo.EnuFrame(mo["lat"], mo["lon"], mo["height_m"])
    ground = fobhgt.read(BAKE / hdr["files"]["ground"]) if "files" in hdr else None
    return hdr, frame, ground


def cmd_gates(_a):
    cfg = json.loads(OUT.read_text())
    hdr, frame, _ground = _baked()
    base, raster, site, cur, seg, info = build_route()
    grid = site["grid"]
    s = np.concatenate([[0.0], np.cumsum(np.hypot(*np.diff(seg, axis=0).T))])
    length = float(s[-1])
    approach = float(info["approach_length_m"])
    mc = trench.corridor_metrics(grid, seg, 20.0, reach_m=400.0, scaled_wall_window_m=150.0, span_m=60.0)
    wl, wr = np.asarray(mc["width_left"], float), np.asarray(mc["width_right"], float)

    def at(sm):
        i = int(np.clip(np.searchsorted(s, sm), 1, len(s) - 1))
        t = (sm - s[i - 1]) / max(1e-9, s[i] - s[i - 1])
        p = seg[i - 1] + (seg[i] - seg[i - 1]) * t
        d = seg[min(i + 1, len(seg) - 1)] - seg[max(i - 2, 0)]
        d = d / np.hypot(*d)
        return p, d, i

    def record(gid, sm, offset, agl, xy, fwd, leg):
        gnd = float(grid.sample(xy[0], xy[1]))
        lon, lat = T.enu_to_lonlat(site, np.array([xy]))[0]
        e, n, u = frame.llh_to_enu(float(lat), float(lon), gnd + agl)
        ahead = xy + fwd * 30.0
        slope = (float(grid.sample(ahead[0], ahead[1])) - gnd) / 30.0
        f = np.array([fwd[0], fwd[1], slope])
        f = f / np.linalg.norm(f)
        return {"id": gid, "s_m": round(float(sm), 1), "offset_m": round(float(offset), 1), "height_agl_m": round(float(agl), 1), "radius_m": P["gate_radius_m"],
                "position_enu_m": [round(float(e), 2), round(float(n), 2), round(float(u), 2)], "forward_unit": [round(float(v), 4) for v in f],
                "lon": round(float(lon), 7), "lat": round(float(lat), 7), "ground_m": round(gnd, 2), "height_abs_m": round(gnd + agl, 2), "leg": leg}

    out, sm, k = [], P["gate_first_m"], 0
    while sm < approach - P["gate_tail_m"]:
        p, d, i = at(sm)
        side = 1.0 if k % 2 == 0 else -1.0                      # right of travel first
        room = (wr[i] if side > 0 else wl[i]) - P["gate_wall_margin_m"]
        offset = side * max(0.0, min(P["gate_offset_m"], room))
        normal = np.array([d[1], -d[0]])                        # right-hand normal of the direction of travel
        out.append(record(len(out) + 1, sm, offset, P["gate_agl_m"][k % len(P["gate_agl_m"])], p + normal * offset, d, "approach"))
        sm += P["gate_spacing_m"][k % len(P["gate_spacing_m"])]
        k += 1
    booth = json.loads((BOOTH_BAKE / (MISSION_ID + "_gates.json")).read_text())
    booth_len = float(np.sum(np.hypot(*np.diff(cur, axis=0).T)))
    for g in booth["gates"]:
        xy = T.lonlat_to_enu(site, np.array([[g["lon"], g["lat"]]]))[0]
        sm = length - booth_len + float(g["s_m"])
        _p, d, _i = at(sm)
        rec = record(len(out) + 1, sm, g.get("offset_m", 0.0), g["height_agl_m"], xy, d, "booth")
        rec["radius_m"] = g.get("radius_m", P["gate_radius_m"])
        out.append(rec)
    mo = hdr["mesh_origin"]
    doc = {"schema": "groundtruth.gates/1",
           "label": "ILLUSTRATIVE optional gates on the best line of a generic fictional mission over Cesium World Terrain; not a real site or radar.",
           "mission_id": MISSION_ID, "aircraft_id": "PETREL",
           "frame": {"origin": {"lat": mo["lat"], "lon": mo["lon"], "height_m": mo["height_m"]},
                     "axes": "ENU metres about the origin: east, north, up. Same origin and axes as the floor meshes and the corridor file (the header's mesh_origin)."},
           "count": len(out), "radius_m": P["gate_radius_m"], "cruise_speed_mps": P["cruise_mps"],
           "note": "TERRAIN RUN ARCADE (Tools/radar_floor/arcade_petrel_route.py gates): a slalom on the new legs (offset to the side with room, heights cycling "
                   "22 to 34 m above ground), then the booth mission's own gates at the same lon/lat on the final leg. The game takes each height from its own "
                   "ground raster plus height_agl_m.",
           "gates": out}
    path = BAKE / (MISSION_ID + "_gates.json")
    path.write_text(json.dumps(doc, indent=1) + "\n")
    print("wrote %s: %d gates (%d approach, %d booth), route %.0f m" % (path, len(out), len(out) - len(booth["gates"]), len(booth["gates"]), length))
    return 0


def numbers():
    """The route's facts, recomputed from the written files."""
    cfg = json.loads(OUT.read_text())
    base = json.loads(BASE.read_text())
    hdr, frame, _ground = _baked()
    ll = np.array(cfg["route"]["polyline_lonlat"], float)
    enu = np.array([frame.llh_to_enu(lat, lon, 0.0)[:2] for lon, lat in ll])
    goal = np.array(frame.llh_to_enu(base["goal"]["lat"], base["goal"]["lon"], 0.0)[:2])
    length = float(np.sum(np.hypot(*np.diff(enu, axis=0).T)))
    gates = json.loads((BAKE / (MISSION_ID + "_gates.json")).read_text())["gates"]
    half = cfg["box"]["size_m"] / 2.0
    return {"length_m": length, "end_to_booth_goal_m": float(np.hypot(*(enu[-1] - goal))), "tightest_radius_m": float(radius_at(enu)[2:-2].min()),
            "closest_to_goal_before_final_leg_m": float(np.hypot(enu[:-60, 0] - goal[0], enu[:-60, 1] - goal[1]).min()),
            "inside_box": bool(np.all(np.abs(enu) < half - 50.0)), "gate_count": len(gates), "gate_s_m": [g["s_m"] for g in gates],
            "gate_agl_m": [g["height_agl_m"] for g in gates], "seconds_at_cruise": length / P["cruise_mps"], "box_m": cfg["box"]["size_m"],
            "header_content_hash": hdr.get("content_hash")}


def cmd_check(_a):
    n = numbers()
    print(json.dumps({k: (round(v, 1) if isinstance(v, float) else v) for k, v in n.items() if k not in ("gate_s_m", "gate_agl_m")}, indent=1))
    return 0


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("command", choices=["design", "bake", "gates", "check", "all"])
    a = ap.parse_args(argv)
    steps = {"design": cmd_design, "bake": cmd_bake, "gates": cmd_gates, "check": cmd_check}
    for name in (["design", "bake", "gates", "check"] if a.command == "all" else [a.command]):
        code = steps[name](a)
        if code:
            return code
    return 0


if __name__ == "__main__":
    sys.exit(main())
