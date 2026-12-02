#!/usr/bin/env python3
"""Design a corridor mission: pick a route window, a radar site and antenna height on a real Cesium World Terrain raster.

  python3 -B design_mission.py --raster <file.fobhgt> --aircraft PETREL --out design.json     # search, print the best
  python3 -B design_mission.py ... --write-mission missions/real_petrel_hells.json --mission-id real_petrel_hells

Method (deterministic): take the best TRUE corridor centreline for the aircraft (trench_assess flow lines, centred), compute
the radar floor along the WHOLE line for every candidate radar site (rim or bench cells above the corridor, a few antenna
heights), then slide a route window of the mission length along the line in both directions and score the floor-above-ground
profile against the pattern below. The best candidates are re-checked for robustness: the pattern must survive moving the
radar by a few metres in every direction (a grazing line over one spur is a knife edge and is rejected).

Pattern (lessons of the Milford r2 study, Docs/GroundTruth/GREYBOX.md sections 12 to 14), per aircraft:
  hidden start and finish: floor at least `hide_floor_m` above ground over the first `start_hidden_m` and last `end_hidden_m`;
  ONE exposed stretch: the floor is under `hide_floor_m` over 20 to 35 percent of the route, in one run;
  inside it the unavoidable part (floor under `squeeze_floor_m`, below the aircraft's assist minimum plus a little) is at most
  `max_squeeze_m` long and the forced part (floor within `forced_m` of the ground) at most `max_forced_m`, one stretch;
  the rest of the exposed run (the corridor) has the floor at least `corridor_floor_m` above ground so a pilot who comes down
  to the assist's low band stays hidden.
All heights above ground are ASSUMED design numbers owned by gt-flight; ILLUSTRATIVE generic fictional radar.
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

import trench_assess as T  # noqa: E402
from rfloor import geo, route_tools, scoring, trench, viewshed  # noqa: E402

# Pattern numbers per aircraft (ASSUMED; assist heights from Source/GroundTruth/Flight/GTAircraft.cpp)
PATTERN = {
    "PETREL": dict(length_m=1250.0, step_m=10.0, cruise_mps=25.0, nominal_agl_m=40.0, assist_min_m=20.0, hide_floor_m=40.0,
                   squeeze_floor_m=22.0, forced_m=4.0, max_squeeze_m=50.0, max_forced_m=60.0, corridor_floor_m=26.0,
                   start_hidden_m=150.0, end_hidden_m=200.0, exposure=(0.20, 0.35), standoff_m=(150.0, 1300.0),
                   antennas=(8.0, 12.0, 18.0, 24.0, 32.0), site_step_m=20.0, robust_m=20.0, pad_radius_m=40.0, pad_relief_m=2.5),
    "LANTERN": dict(length_m=600.0, step_m=5.0, cruise_mps=12.0, nominal_agl_m=20.0, assist_min_m=3.0, hide_floor_m=20.0,
                    squeeze_floor_m=7.0, forced_m=2.0, max_squeeze_m=25.0, max_forced_m=15.0, corridor_floor_m=10.0,
                    start_hidden_m=60.0, end_hidden_m=80.0, exposure=(0.20, 0.35), standoff_m=(60.0, 900.0),
                    antennas=(4.0, 8.0, 12.0, 18.0), site_step_m=10.0, robust_m=8.0, pad_radius_m=12.0, pad_relief_m=1.5),
}


def eval_profile(f, pat):
    """Score a floor-above-ground profile f (one value per station) against the pattern; returns (score, details) or None."""
    n = len(f)
    step = pat["step_m"]
    sh, eh = int(pat["start_hidden_m"] / step), int(pat["end_hidden_m"] / step)
    hide = pat["hide_floor_m"]
    if f[:sh].min() < hide or f[-eh:].min() < hide:
        return None
    low = f < hide
    runs = [r for r in scoring.runs(low) if r[1] >= 2]
    if len(runs) != 1:
        return None
    frac = float(low.mean())
    lo, hi = pat["exposure"]
    if not (lo <= frac <= hi):
        return None
    a, b = runs[0]
    seg = f[a:a + b]
    sq = [r for r in scoring.runs(seg < pat["squeeze_floor_m"]) if r[1] >= 1]
    sq_len = sum(r[1] for r in sq) * step
    if sq_len > pat["max_squeeze_m"] or len(sq) > 1:
        return None
    fo = [r for r in scoring.runs(seg < pat["forced_m"]) if r[1] >= 1]
    fo_len = sum(r[1] for r in fo) * step
    if len(fo) > 1 or fo_len > pat["max_forced_m"]:
        return None
    corridor = seg[seg >= pat["squeeze_floor_m"]]
    if corridor.size == 0:
        return None
    # corridor samples that are not on the two ramps into and out of the squeeze: floor at least corridor_floor_m
    mask = np.ones(len(seg), bool)
    for s0, sl in sq:
        mask[max(0, s0 - 4):s0 + sl + 4] = False                 # +-4 stations of ramp
    core = seg[mask]
    corridor_min = float(np.percentile(core, 10)) if core.size else float(corridor.min())
    if corridor_min < pat["corridor_floor_m"]:
        return None
    score = -abs(frac - 0.275) * 4.0 - sq_len / 100.0 + 0.01 * min(corridor_min, 40.0) - 0.2 * len(sq)
    return score, {"exposed_fraction_at_hide": round(frac, 3), "exposed_run_start_m": a * step, "exposed_run_len_m": b * step,
                   "squeeze_len_m": sq_len, "forced_len_m": fo_len, "corridor_floor_p10_m": round(corridor_min, 1),
                   "corridor_floor_median_m": round(float(np.median(core)), 1) if core.size else None}


def loose(pat):
    """The same pattern with wider tolerances, used to test that a radar choice is not a knife edge."""
    p = dict(pat)
    p["exposure"] = (0.12, 0.45)
    p["hide_floor_m"] = 0.8 * pat["hide_floor_m"]
    p["corridor_floor_m"] = 0.75 * pat["corridor_floor_m"]
    p["max_squeeze_m"] = 1.6 * pat["max_squeeze_m"]
    p["max_forced_m"] = 1.6 * pat["max_forced_m"]
    p["start_hidden_m"] = 0.7 * pat["start_hidden_m"]
    p["end_hidden_m"] = 0.7 * pat["end_hidden_m"]
    return p


def floor_profile(grid, site, antenna_h, pts, r_eff):
    g = grid.sample(pts[:, 0], pts[:, 1])
    sg = float(grid.sample(*site))
    a = sg + antenna_h
    m, d = viewshed.horizon_slope(grid, site, a, pts[:, 0], pts[:, 1], r_eff=r_eff)
    fl = viewshed.floor_abs_from_slope(m, d, g, a, r_eff=r_eff)
    return fl - g


def candidate_sites(grid, pts, pat, band_wall):
    g = grid.sample(pts[:, 0], pts[:, 1])
    mid = pts[len(pts) // 2]
    lo, hi = pat["standoff_m"]
    st = pat["site_step_m"]
    xs = np.arange(grid.x0 + 2 * st, grid.x0 + (grid.nx - 1) * grid.cell - 2 * st, st)
    ys = np.arange(grid.y0 + 2 * st, grid.y0 + (grid.ny - 1) * grid.cell - 2 * st, st)
    X, Y = np.meshgrid(xs, ys)
    Z = grid.sample(X, Y)
    d = np.hypot(X - mid[0], Y - mid[1])
    ok = (Z >= g.mean() + band_wall) & (d >= lo) & (d <= hi)
    return [(float(x), float(y)) for x, y in zip(X[ok], Y[ok])]


def windows(n_total, n_win):
    return [(a, a + n_win) for a in range(0, n_total - n_win + 1, 3)]


def search(raster, aircraft, line_override=None, top=6):
    pat = PATTERN[aircraft]
    site = T.load_site(raster)
    grid = site["grid"]
    ac, band, required = T.aircraft_params(aircraft)
    if line_override is None:
        raw = T.raw_lines(site)
        sig = T.SIGMA_M[aircraft]
        lines = [trench.centre_line(grid, l, ac["fly_agl_m"], sig) for l in T.smooth_lines(raw, sig)]
        bx = dict(band, wall_key="wallx")
        m, res, sl, agl, idx = T.best_over_lines(grid, lines, aircraft, None, None, bx)
        if sl is None:
            raise SystemExit("no corridor run found for %s" % aircraft)
        base = m["pts"][sl]
    else:
        base = line_override
    line, s = route_tools.resample(base, pat["step_m"])
    r_eff = geo.EARTH_RADIUS_M
    n_win = int(round(pat["length_m"] / pat["step_m"])) + 1
    if len(line) < n_win:
        raise SystemExit("the corridor (%d m) is shorter than the mission (%d m)" % (s[-1], pat["length_m"]))
    sites = candidate_sites(grid, line, pat, band["wall_min_m"])
    best = []
    wins = windows(len(line), n_win)
    for si, st in enumerate(sites):
        for ant in pat["antennas"]:
            f = floor_profile(grid, st, ant, line, r_eff)
            for (a, b) in wins:
                for rev in (0, 1):
                    seg = f[a:b][::-1] if rev else f[a:b]
                    r = eval_profile(seg, pat)
                    if r is None:
                        continue
                    best.append((r[0], st, ant, a, b, rev, r[1]))
    best.sort(key=lambda t: -t[0])
    # robustness: move the radar in a ring and require the same pattern
    out = []
    seen = set()
    for sc, st, ant, a, b, rev, det in best[:400]:
        key = (round(st[0] / 40), round(st[1] / 40), ant, a // 6, rev)
        if key in seen:
            continue
        seen.add(key)
        ok = 0
        tot = 0
        rr = pat["robust_m"]
        lp = loose(pat)
        for dx, dy in ((rr, 0), (-rr, 0), (0, rr), (0, -rr), (rr, rr), (-rr, -rr), (rr, -rr), (-rr, rr)):
            f = floor_profile(grid, (st[0] + dx, st[1] + dy), ant, line, r_eff)
            seg = f[a:b][::-1] if rev else f[a:b]
            tot += 1
            ok += eval_profile(seg, lp) is not None
        out.append({"score": round(sc + ok / tot, 3), "robust": ok / tot, "site_enu": st, "antenna_m": ant, "window": [a, b],
                    "reversed": bool(rev), "details": det})
        if len(out) >= 40:
            break
    out.sort(key=lambda d: -d["score"])
    res = {"aircraft": aircraft, "raster": str(raster), "pattern": pat, "line_length_m": float(s[-1]), "sites_tested": len(sites),
           "candidates": out[:top]}
    return res, site, line


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--raster", required=True)
    ap.add_argument("--aircraft", required=True, choices=sorted(PATTERN))
    ap.add_argument("--out")
    ap.add_argument("--top", type=int, default=6)
    ap.add_argument("--line", help="JSON with polyline_lonlat: use this centreline instead of the automatically found one")
    a = ap.parse_args(argv)
    override = None
    if a.line:
        site0 = T.load_site(a.raster)
        override = T.lonlat_to_enu(site0, T.read_centreline(a.line))
    res, site, line = search(a.raster, a.aircraft, line_override=override, top=a.top)
    # lon/lat of each candidate's site and route ends for readability
    for c in res["candidates"]:
        la, lo, _ = site["frame"].enu_to_llh(c["site_enu"][0], c["site_enu"][1], float(site["grid"].sample(*c["site_enu"])) - site["frame"].h)
        c["site_lonlat"] = [round(float(lo), 6), round(float(la), 6)]
        w0, w1 = c["window"]
        seg = line[w0:w1][::-1] if c["reversed"] else line[w0:w1]
        ll = T.enu_to_lonlat(site, seg)
        c["route_start_lonlat"], c["route_end_lonlat"] = [round(float(v), 6) for v in ll[0]], [round(float(v), 6) for v in ll[-1]]
    text = json.dumps(res, indent=1, default=float)
    if a.out:
        Path(a.out).write_text(text + "\n")
    print(text)
    return 0


if __name__ == "__main__":
    sys.exit(main())
