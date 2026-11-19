#!/usr/bin/env python3
"""Write a mission config (missions/<id>.json) from a chosen corridor line, radar site and antenna height.

  python3 -B make_mission.py --raster <fobhgt> --aircraft PETREL --line corridor.json --site-enu X Y --antenna 8 \\
      --mission-id real_petrel_hells --out missions/real_petrel_hells.json [--site-frame raster]

`--site-enu` is in the ENU frame of the raster centre (the frame design_mission.py prints). The script picks the route
window (both directions) that matches the pattern best with the exposed stretch near the first third, ends the route on a
flat spot (the relay compound), sizes the floor box around route and radar, and writes the config including the corridor
block settings and the per-mission lock proposal. It then needs only `generate.py build --mission <file>`.
Deterministic. All aircraft behaviour and heights are ILLUSTRATIVE and assumed.
"""
import argparse
import json
import math
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
sys.dont_write_bytecode = True

import numpy as np  # noqa: E402

import design_mission as D  # noqa: E402
import trench_assess as T  # noqa: E402
from rfloor import geo, route_tools, viewshed  # noqa: E402

# corridor block settings per aircraft: reference heights above ground, wall window, and the assumed assist numbers
CORRIDOR = {
    "PETREL": dict(levels_agl_m=[20.0, 40.0, 80.0], station_m=10.0, scan_step_m=5.0, reach_m=800.0, wall_window_m=400.0,
                   cruise_mps=25.0, clean_hug_agl_m=22.0, lock=dict(seconds=4.0, decay_per_second=0.5)),
    "LANTERN": dict(levels_agl_m=[3.0, 9.0, 20.0], station_m=5.0, scan_step_m=2.5, reach_m=300.0, wall_window_m=150.0,
                    cruise_mps=12.0, clean_hug_agl_m=9.0, lock=dict(seconds=4.0, decay_per_second=0.5)),
}


def relief_map(grid, radius):
    """Max minus min ground over the disc samples (centre, two rings of 16) at every grid node (edges: NaN)."""
    z = grid.z
    ny, nx = z.shape
    mx = z.copy()
    mn = z.copy()
    ang = np.linspace(0, 2 * np.pi, 16, endpoint=False)
    pad = int(math.ceil(radius / grid.cell)) + 1
    for r in (radius / 2.0, radius):
        for t in ang:
            dx = int(round(r * math.cos(t) / grid.cell))
            dy = int(round(r * math.sin(t) / grid.cell))
            sh = np.full_like(z, np.nan)
            ys0, ys1 = max(0, -dy), min(ny, ny - dy)
            xs0, xs1 = max(0, -dx), min(nx, nx - dx)
            sh[ys0:ys1, xs0:xs1] = z[ys0 + dy:ys1 + dy, xs0 + dx:xs1 + dx]
            mx = np.fmax(mx, sh) if False else np.where(np.isnan(sh), np.nan, np.maximum(mx, sh))
            mn = np.where(np.isnan(sh), np.nan, np.minimum(mn, sh))
    return mx - mn


def flat_pad(grid, rmap, line, end_idx_range, max_relief, water_ref, min_above, max_offset, local_ref=False):
    """Flattest spot within max_offset of the route stations in end_idx_range; returns (xy, relief, ground) or None."""
    best = None
    c = grid.cell
    zline = grid.sample(line[:, 0], line[:, 1])
    for idx in end_idx_range:
        cx, cy = line[idx]
        water_ref = float(zline[idx]) if local_ref else water_ref        # a river slopes: compare with the water at that station
        i0 = int(round((cx - grid.x0) / c))
        j0 = int(round((cy - grid.y0) / c))
        k = int(max_offset / c)
        js = slice(max(0, j0 - k), min(grid.ny, j0 + k + 1))
        is_ = slice(max(0, i0 - k), min(grid.nx, i0 + k + 1))
        sub = rmap[js, is_]
        zs = grid.z[js, is_]
        jj, ii = np.nonzero((sub <= max_relief) & (zs >= water_ref + min_above))
        for j, i in zip(jj, ii):
            x = grid.x0 + (i + is_.start) * c
            y = grid.y0 + (j + js.start) * c
            off = math.hypot(x - cx, y - cy)
            if off > max_offset:
                continue
            key = (float(sub[j, i]) + 0.002 * off, off)
            if best is None or key < best[0]:
                best = (key, (x, y), float(sub[j, i]), float(zs[j, i]))
    return None if best is None else (best[1], best[2], best[3])


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--raster", required=True)
    ap.add_argument("--aircraft", required=True, choices=sorted(D.PATTERN))
    ap.add_argument("--line", required=True)
    ap.add_argument("--site-enu", nargs=2, type=float, required=True)
    ap.add_argument("--antenna", type=float, required=True)
    ap.add_argument("--mission-id", required=True)
    ap.add_argument("--description", default="")
    ap.add_argument("--window-m", type=float, help="length of the corridor window (default: the pattern's mission length)")
    ap.add_argument("--exposed-start-frac", type=float, default=0.30)
    ap.add_argument("--out", required=True)
    ap.add_argument("--box-m", type=float)
    ap.add_argument("--cell-m", type=float, required=True)
    ap.add_argument("--mesh-cell-m", type=float, required=True)
    ap.add_argument("--pad-at-end", action="store_true", help="extend the route to a flat spot near its end")
    ap.add_argument("--pad-radius", type=float)
    ap.add_argument("--pad-relief", type=float)
    ap.add_argument("--local-ref", action="store_true", help="pad height is compared with the route ground at the nearest station (a sloping river)")
    ap.add_argument("--pad-min-above-m", type=float, default=0.0)
    ap.add_argument("--pad-max-offset-m", type=float, default=200.0)
    ap.add_argument("--along-axis-pad", action="store_true", help="LANTERN slot: pad = flat along the axis near the route end")
    a = ap.parse_args(argv)
    pat = dict(D.PATTERN[a.aircraft])
    if a.window_m:
        pat["length_m"] = a.window_m
    cor = CORRIDOR[a.aircraft]
    site = T.load_site(a.raster)
    grid, frame, dem = site["grid"], site["frame"], site["dem"]
    line, s = route_tools.resample(T.lonlat_to_enu(site, T.read_centreline(a.line)), pat["step_m"])
    r_eff = geo.EARTH_RADIUS_M
    f = D.floor_profile(grid, tuple(a.site_enu), a.antenna, line, r_eff)
    n_win = int(round(pat["length_m"] / pat["step_m"])) + 1
    cands = []
    for rev in (0, 1):
        for st in range(0, len(line) - n_win + 1):
            seg = f[st:st + n_win][::-1] if rev else f[st:st + n_win]
            r = D.eval_profile(seg, pat)
            if r is None:
                continue
            frac_pos = r[1]["exposed_run_start_m"] / pat["length_m"]
            cands.append((abs(frac_pos - a.exposed_start_frac) - 0.05 * r[0], st, rev, r))
    cands.sort(key=lambda t: t[0])
    if not cands:
        raise SystemExit("no window of this line matches the pattern for that radar site")
    radius = a.pad_radius or pat["pad_radius_m"]
    relief = a.pad_relief if a.pad_relief is not None else pat["pad_relief_m"]
    rmap = relief_map(grid, radius) if a.pad_at_end else None
    chosen = None
    for key, st, rev, r in cands[:400]:
        seg_pts = line[st:st + n_win][::-1] if rev else line[st:st + n_win]
        if not a.pad_at_end:
            chosen = (st, rev, r, seg_pts, None)
            break
        water_ref = float(np.median(grid.sample(seg_pts[:, 0], seg_pts[:, 1])))
        k = len(seg_pts)
        pad = flat_pad(grid, rmap, seg_pts, range(max(0, k - 8), k), relief, water_ref, a.pad_min_above_m, a.pad_max_offset_m, a.local_ref)
        if pad is not None:
            chosen = (st, rev, r, seg_pts, (pad, water_ref))
            break
    if chosen is None:
        raise SystemExit("no window has a flat spot (relief <= %.1f m within %.0f m) within %.0f m of its end" % (relief, radius, a.pad_max_offset_m))
    st, rev, r, seg_pts, padinfo = chosen
    route = seg_pts
    pad_note = "route end (no separate pad search)"
    pad_xy = route[-1]
    if padinfo is not None:
        pad, water_ref = padinfo
        pad_xy = np.array(pad[0])
        d = pad_xy - route[-1]
        dist_pad = float(np.hypot(*d))
        if dist_pad > 60.0:                      # a longer way to the pad: add a straight leg (a kink the route must then respect)
            nleg = max(1, int(round(dist_pad / pat["step_m"])))
            leg = np.array([route[-1] + d * (i / nleg) for i in range(1, nleg + 1)])
            route = np.vstack([route, leg])
        pad_note = "flat spot (relief %.2f m within %.0f m), %.0f m from the route end (the goal), %.1f m above the route median ground" % (
            pad[1], radius, dist_pad, pad[2] - water_ref)
    elif a.along_axis_pad:
        g = grid.sample(route[:, 0], route[:, 1])
        k = len(route)
        bestp = None
        w = int(round(12.0 / pat["step_m"]))
        for i in range(k - int(40 / pat["step_m"]) - w, k - w):
            var = float(g[i - w:i + w + 1].max() - g[i - w:i + w + 1].min())
            if bestp is None or var < bestp[0] - 1e-9:
                bestp = (var, i)
        route = route[:bestp[1] + 1]
        pad_xy = route[-1]
        pad_note = "slot floor, flat along the axis (variation %.2f m within +-12 m); the raster smooths the slot into a V so the cross-slot floor is not flat" % bestp[0]
    pts, ss = route_tools.resample(route, pat["step_m"])
    ll = T.enu_to_lonlat(site, pts)
    # radar position
    rg = float(grid.sample(*a.site_enu))
    rla, rlo, _ = frame.enu_to_llh(a.site_enu[0], a.site_enu[1], rg - frame.h)
    allx = np.concatenate([pts[:, 0], [a.site_enu[0]]])
    ally = np.concatenate([pts[:, 1], [a.site_enu[1]]])
    margin = 150.0 if a.aircraft == "PETREL" else 60.0
    size = a.box_m or math.ceil((max(allx.max() - allx.min(), ally.max() - ally.min()) + 2 * margin) / 100.0) * 100.0
    cx, cy = (allx.min() + allx.max()) / 2.0, (ally.min() + ally.max()) / 2.0
    # keep the box (plus the ray-march margin) inside the raster: shift it inward, shrink it if it still does not fit
    m_lon, m_lat = frame.metres_per_degree()
    avail_x = (dem.east - dem.west) / 2.0 * m_lon - 70.0
    avail_y = (dem.north - dem.south) / 2.0 * m_lat - 70.0
    half = size / 2.0
    if half > min(avail_x, avail_y):
        half = min(avail_x, avail_y)
        size = math.floor(2 * half / 100.0) * 100.0
        half = size / 2.0
    cx = float(np.clip(cx, -avail_x + half, avail_x - half))
    cy = float(np.clip(cy, -avail_y + half, avail_y - half))
    cla, clo, _ = frame.enu_to_llh(cx, cy, float(grid.sample(cx, cy)) - frame.h)
    length = float(ss[-1])
    cfg = {
        "mission_id": a.mission_id, "aircraft_id": a.aircraft, "illustrative": True,
        "description": a.description,
        "terrain": {"kind": "fobhgt1", "path": T_rel_path(a.raster, Path(a.out))},
        "box": {"size_m": size, "cell_m": a.cell_m, "center_lat": round(float(cla), 6), "center_lon": round(float(clo), 6)},
        "radar": {"lat": round(float(rla), 6), "lon": round(float(rlo), 6), "antenna_height_m": a.antenna,
                  "max_range_m": None},
        "curvature": {"earth_radius_m": 6371000, "refraction_k": 0.0},
        "mesh": {"cell_m": a.mesh_cell_m, "lod_factor": 4, "agl_ref_m": 100 if a.aircraft == "PETREL" else 40},
        "route": {"polyline_lonlat": [[round(float(x), 6), round(float(y), 6)] for x, y in ll], "step_m": pat["step_m"],
                  "agl_m": pat["nominal_agl_m"], "cruise_speed_mps": cor["cruise_mps"],
                  "lateral_clearance_m": 40.0 if a.aircraft == "PETREL" else 8.0},
        "start": {"lon": round(float(ll[0, 0]), 6), "lat": round(float(ll[0, 1]), 6), "note": "hidden start inside the corridor"},
        "goal": {"lon": round(float(ll[-1, 0]), 6), "lat": round(float(ll[-1, 1]), 6), "note": "end of the route, on the relay spot"},
        "relay": {"lon": round(float(T.enu_to_lonlat(site, np.array([pad_xy]))[0, 0]), 6),
                  "lat": round(float(T.enu_to_lonlat(site, np.array([pad_xy]))[0, 1]), 6), "note": pad_note},
        "corridor": {"levels_agl_m": cor["levels_agl_m"], "station_m": cor["station_m"], "scan_step_m": cor["scan_step_m"],
                     "reach_m": cor["reach_m"], "wall_window_m": cor["wall_window_m"],
                     "assist": {"warn_s": 2.4, "alert_s": 1.2, "near_miss_s": 0.5, "restitution": 0.3, "speed_loss": 0.15}},
        "par_time_s": round(length / cor["cruise_mps"], 1),
        "lock_proposal": {"seconds": cor["lock"]["seconds"], "decay_per_second": cor["lock"]["decay_per_second"],
                          "start_agl_m": cor["clean_hug_agl_m"], "note": "proposal; gt-flow verifies with its headless run"},
        "_design": {"window_station": st, "reversed": bool(rev), "details": r[1], "site_enu_in_raster_frame": list(a.site_enu),
                    "radar_ground_m": round(rg, 1), "route_length_m": round(length, 1)},
    }
    Path(a.out).write_text(json.dumps(cfg, indent=1) + "\n")
    print(json.dumps({k: cfg[k] for k in ("mission_id", "box", "radar", "par_time_s", "_design")}, indent=1))
    return 0


def T_rel_path(raster, out):
    import os
    return os.path.relpath(Path(raster).resolve(), Path(out).resolve().parent).replace("\\", "/")


if __name__ == "__main__":
    sys.exit(main())
