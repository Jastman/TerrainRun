#!/usr/bin/env python3
"""HALCYON long-run mission search on a real Cesium World Terrain raster (2026-11-13, TR-03 RED MESA).

  python3 -B halcyon_mission.py design --raster <f.fobhgt> --mission-id real_halcyon_wadirum --out missions/real_halcyon_wadirum.json [--seeds 400]
  python3 -B generate.py build --mission missions/real_halcyon_wadirum.json
  python3 -B halcyon_mission.py report --mission-id real_halcyon_wadirum         # numbers recomputed from the BAKED outputs
  python3 -B halcyon_mission.py valley --raster <f.fobhgt> --mission-id real_halcyon_lauterbrunnen --out missions/real_halcyon_lauterbrunnen.json \
      --waypoints '[[lon, lat], ...]' [--radius 650]                              # hand-routed valley run (2026-11-28, Lauterbrunnen)

Why a separate tool: valley_mission.py is sized for PETREL (1.5 km, 28 m/s, 4.2 km box). HALCYON flies about 24 km at 211 m/s (410 kt, par about
114 s) at about 120 m above ground. The route is NOT a flow line (the 30 m class raster has no valley to follow): it is a smooth snake made by
integrating a sinusoidal curvature, so its smallest radius is a DESIGN number (R_MIN_M) and the widest bends the jet can use are set by the
aircraft, not by the terrain. The search varies start, heading, curvature amplitude, wavelength and phase, picks the radar site on a high point whose
terrain-masking floor gives the exposure pattern (20 to 35 percent of the route below the floor at nominal height, 2 or 3 stretches, hidden start and
finish), and keeps the best route that also survives moving the radar 150 m in 8 directions. Deterministic (seeded).
Every number below is ASSUMED and ILLUSTRATIVE (generic fictional aircraft and radar); heights come from Cesium World Terrain only.
"""
import argparse
import json
import math
import sys
from pathlib import Path

import numpy as np

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import design_mission as D  # noqa: E402
import make_mission as MM  # noqa: E402
import skill_metrics as SM  # noqa: E402
import trench_assess as T  # noqa: E402
from rfloor import geo, scoring  # noqa: E402

REAL = HERE.parents[1] / "Content/GroundTruthData/RadarFloor/real"

H = dict(length_m=24000.0, step_m=50.0, cruise_mps=211.0, nominal_agl_m=120.0, hide_floor_m=120.0, floor_min_m=62.0, start_hidden_m=600.0,
         end_hidden_m=900.0, forced_max_m=900.0, exposure=(0.20, 0.35), stretches=(2, 3), min_stretch_m=500.0, merge_gap_m=800.0, r_min_m=2000.0,
         standoff_m=(1500.0, 7000.0), site_step_m=500.0, site_above_m=150.0, antennas=(15.0, 40.0), robust_move_m=150.0, robust_min=0.5,
         max_sites=140, pad_radius_m=150.0, pad_relief_m=10.0)


def make_route(x0, y0, psi0, k_amp, lam, phi, n, step):
    """Heading psi(s) = psi0 + integral of k_amp * sin(2 pi s / lam + phi) ds; radius never under 1 / k_amp. East = sin(psi), north = cos(psi)."""
    s = np.arange(n) * step
    # integral of sin: -cos; the offset (phi) is subtracted so the heading starts at psi0
    psi = psi0 + k_amp * lam / (2.0 * math.pi) * (math.cos(phi) - np.cos(2.0 * math.pi * s / lam + phi))
    x = x0 + np.concatenate([[0.0], np.cumsum(np.sin(psi[:-1]) * step)])
    y = y0 + np.concatenate([[0.0], np.cumsum(np.cos(psi[:-1]) * step)])
    return np.stack([x, y], axis=1)


def sites_for(grid, pts, V):
    g = grid.sample(pts[:, 0], pts[:, 1])
    st = V["site_step_m"]
    xs = np.arange(grid.x0 + 2 * st, grid.x0 + (grid.nx - 1) * grid.cell - 2 * st, st)
    ys = np.arange(grid.y0 + 2 * st, grid.y0 + (grid.ny - 1) * grid.cell - 2 * st, st)
    X, Y = np.meshgrid(xs, ys)
    Z = grid.sample(X, Y)
    dmin = np.min(np.hypot(X[..., None] - pts[None, None, ::10, 0], Y[..., None] - pts[None, None, ::10, 1]), axis=-1)
    ring = np.max([grid.sample(X + 300.0 * math.cos(a), Y + 300.0 * math.sin(a)) for a in np.linspace(0, 2 * math.pi, 8, endpoint=False)], axis=0)
    ok = (Z >= g.mean() + V["site_above_m"]) & (dmin >= V["standoff_m"][0]) & (dmin <= V["standoff_m"][1]) & (Z >= ring - 20.0)
    sites = list(zip(X[ok].tolist(), Y[ok].tolist()))
    if len(sites) > V["max_sites"]:
        sites = sites[:: int(math.ceil(len(sites) / V["max_sites"]))]
    return sites


def pattern(f, V, loose=False):
    step = V["step_m"]
    hide = V["hide_floor_m"] * (0.8 if loose else 1.0)
    sh, eh = int(V["start_hidden_m"] / step), int(V["end_hidden_m"] / step)
    if f[:sh].min() < hide or f[-eh:].min() < hide:
        return None
    if float((f < V["floor_min_m"] * (0.8 if loose else 1.0)).sum()) * step > V["forced_max_m"] * (1.5 if loose else 1.0):
        return None                          # more than forced_max_m of the route is seen whatever the pilot does (floor under floor_min_m above ground)
    low = f < V["hide_floor_m"]
    frac = float(low.mean())
    lo, hi = (0.12, 0.45) if loose else V["exposure"]
    if not lo <= frac <= hi:
        return None
    merged = []
    gap = int(V["merge_gap_m"] / step)
    for a, b in scoring.runs(low):
        if merged and a - (merged[-1][0] + merged[-1][1]) < gap:
            merged[-1] = (merged[-1][0], a + b - merged[-1][0])
        else:
            merged.append((a, b))
    if any(b * step < V["min_stretch_m"] * (0.7 if loose else 1.0) for a, b in merged):
        return None
    nlo, nhi = (1, 4) if loose else V["stretches"]
    if not nlo <= len(merged) <= nhi:
        return None
    cen = [a + b / 2.0 for a, b in merged]
    spread = (cen[-1] - cen[0]) / len(f) if len(merged) > 1 else 0.0
    score = -abs(frac - 0.275) * 4.0 + 0.3 * (len(merged) >= 2) + 0.4 * spread + 0.002 * min(float(f.min()) - V["floor_min_m"], 40.0)
    return score, {"exposed_fraction": round(frac, 3), "stretches": len(merged), "stretch_s_m": [[a * step, (a + b) * step] for a, b in merged],
                   "floor_min_agl_m": round(float(f.min()), 1), "forced_m": float((f < V["floor_min_m"]).sum()) * step}


def robust_share(grid, site, ant, seg, V):
    ok = 0
    for a in np.linspace(0, 2 * math.pi, 8, endpoint=False):
        s2 = (site[0] + V["robust_move_m"] * math.cos(a), site[1] + V["robust_move_m"] * math.sin(a))
        f = D.floor_profile(grid, s2, ant, seg, geo.EARTH_RADIUS_M)
        ok += pattern(f, V, loose=True) is not None
    return ok / 8.0


def bend_stats(seg, step):
    """Radius along the route from the turning of the heading (finite difference over 3 steps = 150 m), and the bends (runs of one sign)."""
    d = np.diff(seg, axis=0)
    psi = np.unwrap(np.arctan2(d[:, 0], d[:, 1]))
    k = 3
    dpsi = (psi[k:] - psi[:-k]) / (k * step)
    rad = 1.0 / np.maximum(np.abs(dpsi), 1e-9)
    sign = np.sign(dpsi)
    bends, start = [], 0
    for i in range(1, len(sign) + 1):
        if i == len(sign) or (sign[i] != sign[start] and abs(dpsi[i]) > 1e-5):
            seg_dpsi = dpsi[start:i]
            if len(seg_dpsi) > 5 and np.abs(seg_dpsi).max() > 1e-5:
                bends.append((start * step, i * step, float(np.degrees(abs(psi[min(i + k - 1, len(psi) - 1)] - psi[start]))), float(rad[start:i].min())))
            start = i
    return rad, bends


def design(raster, mission_id, out, description, seeds, verbose=True):
    site = T.load_site(raster)
    grid = site["grid"]
    n = int(round(H["length_m"] / H["step_m"])) + 1
    rng = np.random.default_rng(20261113)
    lim = min(abs(grid.x0), abs(grid.y0)) - 2500.0
    best = []
    for it in range(seeds):
        psi0 = rng.uniform(0, 2 * math.pi)
        k_amp = 1.0 / rng.uniform(H["r_min_m"], 3500.0)
        lam = rng.uniform(4000.0, 7500.0)
        phi = rng.uniform(0, 2 * math.pi)
        probe = make_route(0, 0, psi0, k_amp, lam, phi, n, H["step_m"])
        c = (probe.max(axis=0) + probe.min(axis=0)) / 2.0
        ext = (probe.max(axis=0) - probe.min(axis=0))
        if ext.max() > 2 * lim - 2000:
            continue
        shift = rng.uniform(-1, 1, 2) * (lim - ext / 2.0)
        seg = probe - c + shift
        if not grid.contains(seg[:, 0], seg[:, 1]).all():
            continue
        rad, bends = bend_stats(seg, H["step_m"])
        if not 6 <= len(bends) <= 10:
            continue
        sites = sites_for(grid, seg, H)
        hits = []
        for st in sites:
            for ant in H["antennas"]:
                f = D.floor_profile(grid, st, ant, seg, geo.EARTH_RADIUS_M)
                r = pattern(f, H)
                if r:
                    hits.append((r[0], st, ant, r[1]))
        hits.sort(key=lambda t: -t[0])
        for sc, st, ant, det in hits[:3]:
            rs = robust_share(grid, st, ant, seg, H)
            if rs >= H["robust_min"]:
                best.append((sc + 1.0 * rs, seg, st, ant, det, rs, dict(psi0=psi0, k_amp=k_amp, lam=lam, phi=phi), len(bends), float(rad.min())))
                break
        if verbose and (it % 50 == 0):
            print("seed %d: %d routes kept" % (it, len(best)), file=sys.stderr, flush=True)
    if not best:
        raise SystemExit("no route meets the pattern; relax H or enlarge the raster")
    best.sort(key=lambda t: -t[0])
    _, seg, st, ant, det, rs, par, nb, rmin = best[0]
    cfg = make_config(seg, st, ant, det, rs, par, site, grid, raster, mission_id, out, description)
    Path(out).write_text(json.dumps(cfg, indent=1) + "\n")
    print(json.dumps({"mission_id": mission_id, "candidates": len(best), "bends": nb, "min_radius_m": round(rmin), "robust": rs, "pattern": det,
                      "site_enu": [round(st[0]), round(st[1])], "antenna_m": ant, "params": par}, indent=1))
    return 0


def make_config(seg, st, ant, det, rs, par, site, grid, raster, mission_id, out_path, description):
    frame, dem = site["frame"], site["dem"]
    ll = T.enu_to_lonlat(site, seg)
    rg = float(grid.sample(*st))
    rla, rlo, _ = frame.enu_to_llh(st[0], st[1], rg - frame.h)
    cols = [np.append(seg[:, 0], st[0]), np.append(seg[:, 1], st[1])]
    margin = 1500.0
    size = math.ceil((max(np.ptp(cols[0]), np.ptp(cols[1])) + 2 * margin) / 500.0) * 500.0
    m_lon, m_lat = frame.metres_per_degree()
    avail = min((dem.east - dem.west) / 2.0 * m_lon, (dem.north - dem.south) / 2.0 * m_lat) - 400.0
    if size / 2.0 > avail:
        raise SystemExit("box %.0f m does not fit the raster (%.0f m half width)" % (size, avail))
    cx, cy = (cols[0].min() + cols[0].max()) / 2.0, (cols[1].min() + cols[1].max()) / 2.0
    cx = float(np.clip(cx, -avail + size / 2.0, avail - size / 2.0))
    cy = float(np.clip(cy, -avail + size / 2.0, avail - size / 2.0))
    cla, clo, _ = frame.enu_to_llh(cx, cy, float(grid.sample(cx, cy)) - frame.h)
    length = float(np.sum(np.hypot(*np.diff(seg, axis=0).T)))
    f = D.floor_profile(grid, st, ant, seg, geo.EARTH_RADIUS_M)
    return {
        "mission_id": mission_id, "aircraft_id": "HALCYON", "illustrative": True, "description": description,
        "terrain": {"kind": "fobhgt1", "path": MM.T_rel_path(raster, HERE / "missions" / "x.json")},
        "box": {"size_m": size, "cell_m": 30.0, "center_lat": round(float(cla), 6), "center_lon": round(float(clo), 6)},
        "radar": {"lat": round(float(rla), 6), "lon": round(float(rlo), 6), "antenna_height_m": ant, "max_range_m": None},
        "curvature": {"earth_radius_m": 6371000, "refraction_k": 0.0},
        "mesh": {"cell_m": 60.0, "lod_factor": 4, "agl_ref_m": 200},
        "route": {"polyline_lonlat": [[round(float(x), 6), round(float(y), 6)] for x, y in ll], "step_m": H["step_m"],
                  "agl_m": H["nominal_agl_m"], "cruise_speed_mps": H["cruise_mps"], "lateral_clearance_m": 150.0},
        "start": {"lon": round(float(ll[0, 0]), 6), "lat": round(float(ll[0, 1]), 6), "note": "hidden start"},
        "goal": {"lon": round(float(ll[-1, 0]), 6), "lat": round(float(ll[-1, 1]), 6), "note": "end of the route"},
        "relay": {"lon": round(float(ll[-1, 0]), 6), "lat": round(float(ll[-1, 1]), 6),
                  "note": "the relay sits at the route end; the 30 m class raster cannot show a flat spot, place it by hand against the picture"},
        "par_time_s": round(length / H["cruise_mps"], 1),
        "_design": {"mode": "halcyon_long_run", "route_length_m": round(length, 1), "site_enu_in_raster_frame": [round(st[0], 1), round(st[1], 1)],
                    "radar_ground_m": round(rg, 1), "pattern": det, "robust_moves_of_8": rs * 8, "params": par,
                    "floor_agl_min_m": round(float(f.min()), 1), "r_min_design_m": H["r_min_m"]},
    }


def baked_report(mission_id):
    """Numbers recomputed from the BAKED route profile (<id>_route_profile.csv: ground, floor, floor above ground along the route) and the polyline."""
    import csv
    d = REAL / mission_id
    rows = list(csv.DictReader(open(d / ("%s_route_profile.csv" % mission_id))))
    step = float(rows[1]["s_m"]) - float(rows[0]["s_m"])
    g = np.array([float(r["ground_m"]) for r in rows])
    fl = np.array([float(r["floor_agl_m"]) for r in rows])
    ll = np.array([[float(r["lon"]), float(r["lat"])] for r in rows])
    m_lat = 111132.0
    m_lon = 111320.0 * math.cos(math.radians(ll[:, 1].mean()))
    seg = np.stack([(ll[:, 0] - ll[0, 0]) * m_lon, (ll[:, 1] - ll[0, 1]) * m_lat], axis=1)
    rad, bends = bend_stats(seg, step)
    length = float(np.sum(np.hypot(*np.diff(seg, axis=0).T)))
    low = fl < H["nominal_agl_m"]
    stretches = [(a * step, (a + b) * step) for a, b in scoring.runs(low) if b * step >= 100.0]
    return {"length_m": round(length), "par_s": round(length / H["cruise_mps"], 1), "bends": len(bends),
            "min_radius_m": round(float(rad.min())), "median_radius_m": round(float(np.median(rad))),
            "share_radius_under_1500_m": round(float((rad < 1500.0).mean()), 3), "share_radius_under_500_m": round(float((rad < 500.0).mean()), 3),
            "exposed_fraction_at_120m": round(float(low.mean()), 3), "stretches_ge_100m": stretches,
            "floor_agl_min_m": round(float(fl.min()), 1), "forced_m_floor_under_62m": float((fl < H["floor_min_m"]).sum()) * step,
            "ground_min_m": round(float(g.min()), 1), "ground_max_m": round(float(g.max()), 1)}


def fillet_route(pts, radius, step):
    """Polyline (ENU) with every corner replaced by a circular arc of the given radius, resampled every step metres. The arc radius is the
    smallest radius on the route (straight legs between arcs); raises if two arcs would overlap on one leg."""
    pts = np.asarray(pts, float)
    out, tangents = [pts[0]], []
    for i in range(1, len(pts) - 1):
        a, b, c = pts[i - 1], pts[i], pts[i + 1]
        u, v = (b - a) / np.linalg.norm(b - a), (c - b) / np.linalg.norm(c - b)
        th = math.acos(max(-1.0, min(1.0, float(u @ v))))
        if th < 1e-3:
            tangents.append(0.0)
            continue
        t = radius * math.tan(th / 2.0)
        tangents.append(t)
        cross = u[0] * v[1] - u[1] * v[0]
        p1, p2 = b - u * t, b + v * t
        ctr = p1 + np.array([-u[1], u[0]]) * (1.0 if cross > 0 else -1.0) * radius
        a0, a1 = math.atan2(*(p1 - ctr)[::-1]), math.atan2(*(p2 - ctr)[::-1])
        da = a1 - a0
        if cross > 0 and da < 0:
            da += 2 * math.pi
        if cross < 0 and da > 0:
            da -= 2 * math.pi
        out.append(p1)
        k = max(8, int(abs(da) * radius / (step / 4.0)))
        out.extend(ctr + radius * np.array([math.cos(a0 + da * j / k), math.sin(a0 + da * j / k)]) for j in range(1, k))
        out.append(p2)
    out.append(pts[-1])
    legs = np.hypot(*np.diff(pts, axis=0).T)
    t_in, t_out = [0.0] + tangents, tangents + [0.0]
    for i, L in enumerate(legs):
        if t_in[i] + t_out[i] > L:
            raise SystemExit("leg %d (%.0f m) too short for the %.0f m arcs at its ends; move a waypoint or lower --radius" % (i, L, radius))
    out = np.array(out)
    d = np.concatenate([[0.0], np.cumsum(np.hypot(*np.diff(out, axis=0).T))])
    s = np.arange(0.0, d[-1] + 1e-6, step)
    return np.stack([np.interp(s, d, out[:, 0]), np.interp(s, d, out[:, 1])], axis=1)


def valley(raster, mission_id, out, description, waypoints, radius):
    """Hand-routed valley run: lon/lat waypoints (picked against the raster, e.g. down a glacial trough) joined by arcs of one radius. The radar
    site is still chosen by the long-run pattern search (loose), falling back to the site whose exposed share is closest to the target;
    with radar rules off in the booth it only feeds the baked floor."""
    site = T.load_site(raster)
    grid = site["grid"]
    seg = fillet_route(T.lonlat_to_enu(site, waypoints), radius, H["step_m"])
    if not grid.contains(seg[:, 0], seg[:, 1]).all():
        raise SystemExit("route leaves the raster")
    rad, bends = bend_stats(seg, H["step_m"])
    V = dict(H, standoff_m=(1500.0, 6000.0), site_above_m=600.0)
    best = None
    for st in sites_for(grid, seg, V):
        for ant in H["antennas"]:
            f = D.floor_profile(grid, st, ant, seg, geo.EARTH_RADIUS_M)
            r = pattern(f, V, loose=True)
            frac = float((f < H["hide_floor_m"]).mean())
            key = (1, r[0]) if r else (0, -abs(frac - 0.275))
            if best is None or key > best[0]:
                best = (key, st, ant, r[1] if r else {"exposed_fraction": round(frac, 3), "pattern": "fallback"})
    if best is None:
        raise SystemExit("no radar site candidate; widen standoff_m")
    _, st, ant, det = best
    par = {"mode": "valley", "waypoints_lonlat": waypoints, "radius_m": radius}
    cfg = make_config(seg, st, ant, det, 0.0, par, site, grid, raster, mission_id, out, description)
    cfg["_design"]["mode"] = "halcyon_valley_run"
    cfg["_design"]["r_min_design_m"] = radius
    cfg["start"]["note"] = "valley head, flying down the trough"
    cfg["goal"]["note"] = "route end"
    cfg["relay"]["note"] = "the relay sits at the route end"
    Path(out).write_text(json.dumps(cfg, indent=1) + "\n")
    print(json.dumps({"mission_id": mission_id, "length_m": cfg["_design"]["route_length_m"], "par_s": cfg["par_time_s"], "bends": len(bends),
                      "min_radius_m": round(float(rad.min())), "site_enu": [round(st[0]), round(st[1])], "antenna_m": ant, "pattern": det}, indent=1))
    return 0


def main(argv=None):
    p = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    sub = p.add_subparsers(dest="cmd", required=True)
    d = sub.add_parser("design")
    d.add_argument("--raster", required=True)
    d.add_argument("--mission-id", required=True)
    d.add_argument("--out", required=True)
    d.add_argument("--description", default="")
    d.add_argument("--seeds", type=int, default=400)
    v = sub.add_parser("valley", help="hand-routed valley run from lon/lat waypoints")
    v.add_argument("--raster", required=True)
    v.add_argument("--mission-id", required=True)
    v.add_argument("--out", required=True)
    v.add_argument("--description", default="")
    v.add_argument("--waypoints", required=True, help='JSON [[lon, lat], ...] in flying order')
    v.add_argument("--radius", type=float, default=650.0, help="arc radius at every corner, metres (the smallest radius on the route)")
    r = sub.add_parser("report")
    r.add_argument("--mission-id", required=True)
    a = p.parse_args(argv)
    if a.cmd == "valley":
        return valley(Path(a.raster), a.mission_id, a.out, a.description, json.loads(a.waypoints), a.radius)
    if a.cmd == "design":
        return design(Path(a.raster), a.mission_id, a.out, a.description, a.seeds)
    print(json.dumps(baked_report(a.mission_id), indent=1))
    return 0


if __name__ == "__main__":
    sys.exit(main())
