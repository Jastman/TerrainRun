#!/usr/bin/env python3
"""Rank held terrain rasters for the VALLEY RUN (terrain masking along a winding valley, a radar on a ridge), by skill
content and masking suitability rather than corridor width.

  python3 -B skill_survey.py --out survey.json                       # all held rasters, all aircraft that fit the box
  python3 -B skill_survey.py --raster <file.fobhgt> --aircraft PETREL --out one.json

Per raster and aircraft (deterministic):
 1. Valley-floor flow lines (trench_assess.raw_lines), smoothed per aircraft.
 2. Every window of the mission length along every line (stride 1/6 of the length) that the aircraft can fly (tightest
    radius at least the aircraft's radius at about 45 deg bank) gets the skill_metrics turn and elevation numbers and a
    WINDING score = abs turn / 90 deg + bends needing over 15 deg bank + S-curves + min(relief / (5 % of length), 2).
 3. The best 3 non-overlapping windows get a radar search: ridge or bench cells at least `site_above_m` above the route,
    within the stand-off ring, a coarse grid, two antenna heights. For each site the radar floor along the route gives
    exposure at the nominal height; the pattern wanted is 20 to 35 % exposed, hidden start and finish, at least one
    hidden-to-exposed transition, little forced exposure (floor under the assist minimum). The best site is re-tested
    with four moves of half a grid step (robustness).
 4. Crests to clear: spur cuts across the inside of a bend on the same line (chord at least 120 m, saving at least 25 %
    of the along-line distance, crest 5 m or more above the flight line, climbable at the aircraft's grade) and saddle
    hops to another valley line (crest above both ends, climbable; counted as distinct lines reachable). These are where the route can cross a ridge.
Everything is ILLUSTRATIVE design analysis of Cesium World Terrain rasters; generic fictional aircraft and radar.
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

import skill_metrics as SM  # noqa: E402
import trench_assess as T  # noqa: E402
from rfloor import geo, scoring, trench, viewshed  # noqa: E402

RASTERS = HERE.parents[1] / "Content/GroundTruthData/RadarFloor/real"

# ASSUMED valley-run numbers per aircraft. Speeds and climb limits from Source/GroundTruth/Flight/GTAircraft.cpp; lengths
# from PLAN.md section 1 (about 50 s each); nominal heights from aircraft_constraints.json fly_agl_m.
VALLEY = {
    "LANTERN": dict(length_m=650.0, speed=12.0, sigma=20.0, step=5.0, nominal_agl=20.0, min_agl=5.0, r_fly=15.0,
                    standoff=(100.0, 900.0), site_step=25.0, site_above=30.0, antennas=(8.0, 20.0), grade=0.28,
                    crest_min=8.0, prof_step=10.0, side_reach=300.0, side_rise=30.0),
    "PETREL": dict(length_m=1500.0, speed=25.0, sigma=40.0, step=10.0, nominal_agl=40.0, min_agl=22.0, r_fly=64.0,
                   standoff=(300.0, 2200.0), site_step=60.0, site_above=60.0, antennas=(10.0, 25.0), grade=0.2,
                   crest_min=10.0, prof_step=20.0, side_reach=900.0, side_rise=80.0),
    "HALCYON": dict(length_m=8000.0, speed=160.0, sigma=250.0, step=50.0, nominal_agl=120.0, min_agl=62.0, r_fly=470.0,
                    standoff=(1500.0, 6000.0), site_step=250.0, site_above=200.0, antennas=(15.0, 40.0), grade=0.4,
                    crest_min=40.0, prof_step=100.0, side_reach=4000.0, side_rise=250.0),
}
MAX_SITES = 500


def box_size_m(site):
    g = site["grid"]
    return min(g.nx, g.ny) * g.cell


def winding_score(m, length):
    return (m["abs_turn_deg"] / 90.0 + m["bends_over_15deg_bank"] + m["s_curves"]
            + min(m["ground_relief_m"] / (0.05 * length), 2.0))


def valley_depth(grid, pts, V):
    """Median over stations of min(left rise, right rise): the highest terrain above the route point within side_reach on
    each side, perpendicular to the route. A valley, not a hillside gully or an open plain; NOT a width test."""
    p = SM.resample(pts, V["step"])[0]
    h = SM.heading_profile(pts, V["step"], V["sigma"])[1]
    k = min(len(p), len(h))
    p, h = p[:k:5], h[:k:5]
    nx, ny = np.cos(h), -np.sin(h)                      # right-hand normal of heading (east = sin, north = cos)
    g = grid.sample(p[:, 0], p[:, 1])
    offs = np.linspace(0.1, 1.0, 10) * V["side_reach"]
    rise = []
    for sgn in (1, -1):
        X = p[:, 0, None] + sgn * nx[:, None] * offs[None]
        Y = p[:, 1, None] + sgn * ny[:, None] * offs[None]
        rise.append((grid.sample(X, Y) - g[:, None]).max(axis=1))
    return float(np.median(np.minimum(rise[0], rise[1])))


def window_metrics(pts, grid, V):
    g = grid.sample(pts[:, 0], pts[:, 1])
    m = SM.route_metrics(pts, g, V["speed"], V["sigma"], V["step"])
    m["valley_depth_m"] = round(valley_depth(grid, pts, V), 0)
    return m


def candidate_windows(lines, grid, V, keep=3):
    L = V["length_m"]
    cands = []
    for li, ln in enumerate(lines):
        p, s = SM.resample(ln, V["step"])
        if s[-1] < L:
            continue
        n = int(round(L / V["step"])) + 1
        stride = max(1, n // 6)
        for a in range(0, len(p) - n + 1, stride):
            seg = p[a:a + n]
            m = window_metrics(seg, grid, V)
            if m["tightest_radius_m"] < V["r_fly"] or m["valley_depth_m"] < V["side_rise"]:
                continue
            cands.append((winding_score(m, L), li, a, seg, m))
    cands.sort(key=lambda c: -c[0])
    out = []
    for c in cands:
        if any(o[1] == c[1] and abs(o[2] - c[2]) < 0.5 * len(c[3]) for o in out):
            continue
        out.append(c)
        if len(out) >= keep:
            break
    return out


def floor_agl_along(grid, site_xy, ant, pts):
    g = grid.sample(pts[:, 0], pts[:, 1])
    a = float(grid.sample(*site_xy)) + ant
    m, d = viewshed.horizon_slope(grid, site_xy, a, pts[:, 0], pts[:, 1], r_eff=geo.EARTH_RADIUS_M)
    return viewshed.floor_abs_from_slope(m, d, g, a, r_eff=geo.EARTH_RADIUS_M) - g


def pattern_score(f, V):
    exp = f < V["nominal_agl"]
    frac = float(exp.mean())
    n = len(f)
    k = max(1, n // 10)
    hidden_start = bool(not exp[:k].any())
    hidden_end = bool(not exp[-k:].any())
    runs = [r for r in scoring.runs(exp) if r[1] >= 2]
    forced = float((f < V["min_agl"]).mean())
    sc = -abs(frac - 0.275) * 4.0 - forced * 6.0 + 0.25 * min(len(runs), 3) + 0.3 * hidden_start + 0.3 * hidden_end
    if not runs:
        sc -= 2.0
    return sc, {"exposed_at_nominal": round(frac, 3), "exposed_runs": len(runs), "hidden_start": hidden_start,
                "hidden_end": hidden_end, "forced_share": round(forced, 3)}


def radar_search(grid, pts, V):
    pr, _ = SM.resample(pts, V["prof_step"])
    g = grid.sample(pr[:, 0], pr[:, 1])
    mid = pr[len(pr) // 2]
    st = V["site_step"]
    xs = np.arange(grid.x0 + 2 * st, grid.x0 + (grid.nx - 1) * grid.cell - 2 * st, st)
    ys = np.arange(grid.y0 + 2 * st, grid.y0 + (grid.ny - 1) * grid.cell - 2 * st, st)
    X, Y = np.meshgrid(xs, ys)
    Z = grid.sample(X, Y)
    dmin = np.min(np.hypot(X[..., None] - pr[None, None, ::4, 0], Y[..., None] - pr[None, None, ::4, 1]), axis=-1)
    dmid = np.hypot(X - mid[0], Y - mid[1])
    ok = (Z >= g.mean() + V["site_above"]) & (dmin >= V["standoff"][0]) & (dmid <= V["standoff"][1])
    sites = list(zip(X[ok], Y[ok]))
    if len(sites) > MAX_SITES:
        sites = sites[:: int(math.ceil(len(sites) / MAX_SITES))]
    best = None
    for sx, sy in sites:
        for ant in V["antennas"]:
            f = floor_agl_along(grid, (sx, sy), ant, pr)
            sc, det = pattern_score(f, V)
            if best is None or sc > best[0]:
                best = (sc, (float(sx), float(sy)), ant, det, f)
    if best is None:
        return {"sites_tested": 0}
    sc, xy, ant, det, f = best
    ok = 0
    for dx, dy in ((0.5, 0), (-0.5, 0), (0, 0.5), (0, -0.5)):
        f2 = floor_agl_along(grid, (xy[0] + dx * st, xy[1] + dy * st), ant, pr)
        ok += 0.12 <= float((f2 < V["nominal_agl"]).mean()) <= 0.45
    ch, _, forced = SM.vertical_changes(np.full(len(f), V["min_agl"]), f - 2.0)
    fit = (0.2 <= det["exposed_at_nominal"] <= 0.35) and det["exposed_runs"] >= 1 and det["forced_share"] <= 0.05
    return {"sites_tested": len(sites), "score": round(sc, 3), "site_enu": [round(xy[0]), round(xy[1])], "antenna_m": ant,
            "site_above_route_m": round(float(grid.sample(*xy)) - float(g.mean()), 0), **det,
            "robust_moves_of_4": ok, "vertical_changes_min": ch, "fits_pattern": bool(fit),
            "floor_agl_every_10pct": [round(float(v), 0) for v in f[:: max(1, len(f) // 10)]]}


def spur_cuts(grid, pts, V, max_out=3):
    """Shortcuts across the inside of a bend on the same route: a crest to clear (and a ridge peek if the radar sees it)."""
    p, s = SM.resample(pts, max(V["step"], 10.0 if V["speed"] < 100 else 50.0))
    g = grid.sample(p[:, 0], p[:, 1])
    fl = SM.smooth(g, 3 * V["step"], s[1] - s[0]) + V["nominal_agl"]
    out = []
    n = len(p)
    for i in range(n):
        for j in range(i + 3, n):
            along = s[j] - s[i]
            if along > 0.6 * V["length_m"]:
                break
            chord = float(np.hypot(*(p[j] - p[i])))
            if chord < 120.0 or along < 1.33 * chord:
                continue
            t = np.linspace(0, 1, max(4, int(chord / 10)))
            cx, cy = p[i, 0] + t * (p[j, 0] - p[i, 0]), p[i, 1] + t * (p[j, 1] - p[i, 1])
            line_alt = fl[i] + t * (fl[j] - fl[i])
            above = grid.sample(cx, cy) - line_alt
            crest = float(above.max())
            if crest < V["crest_min"]:
                continue
            need = crest + 0.5 * V["min_agl"]                  # the flight line already carries the nominal height
            run_in = 0.5 * chord + 3.0 * V["speed"]           # pull-up may start ~3 s before the cut
            if need / run_in > V["grade"]:
                continue
            out.append({"s_from_m": round(float(s[i])), "s_to_m": round(float(s[j])), "chord_m": round(chord),
                        "saving_m": round(along - chord), "crest_above_line_m": round(crest, 1),
                        "grade": round(need / run_in, 3)})
    out.sort(key=lambda c: -c["saving_m"])
    keep = []
    for c in out:
        if all(abs(c["s_from_m"] - k["s_from_m"]) > 100 for k in keep):
            keep.append(c)
        if len(keep) >= max_out:
            break
    return keep, len(out)


def saddle_hops(grid, lines, pts, V, li):
    """Saddle crossings from this route to another valley line: crest above both ends, climbable both ways."""
    p, s = SM.resample(pts, 50.0 if V["speed"] < 100 else 200.0)
    best, reach_lines = None, set()
    reach = (120.0, min(1200.0, 0.4 * V["length_m"]) if V["speed"] < 100 else 3000.0)
    for lj, other in enumerate(lines):
        if lj == li:
            continue
        q, _ = SM.resample(other, 50.0 if V["speed"] < 100 else 200.0)
        D = np.hypot(p[:, None, 0] - q[None, :, 0], p[:, None, 1] - q[None, :, 1])
        ii, jj = np.nonzero((D >= reach[0]) & (D <= reach[1]))
        if ii.size == 0:
            continue
        sel = np.argsort(D[ii, jj])[:60]
        for a, b in zip(ii[sel], jj[sel]):
            chord = D[a, b]
            t = np.linspace(0, 1, max(4, int(chord / 10)))
            cx, cy = p[a, 0] + t * (q[b, 0] - p[a, 0]), p[a, 1] + t * (q[b, 1] - p[a, 1])
            z = grid.sample(cx, cy)
            za, zb = z[0], z[-1]
            crest = float(z.max())
            prom = crest - max(za, zb)
            if prom < V["crest_min"] * 2:
                continue
            g1 = (crest + V["min_agl"] - za) / max(chord * float(np.argmax(z)) / len(z) + 3.0 * V["speed"], 1.0)
            g2 = (crest - zb) / max(chord * (1 - float(np.argmax(z)) / len(z)), 1.0)
            if g1 > V["grade"] or g2 > 1.0:
                continue
            reach_lines.add(lj)
            cand = {"from_s_m": round(float(s[a])), "to_line": lj, "chord_m": round(float(chord)), "crest_above_route_m": round(crest - za, 0),
                    "climb_grade": round(g1, 3)}
            if best is None or cand["crest_above_route_m"] > best["crest_above_route_m"]:
                best = cand
    return best, len(reach_lines)


def survey_raster(path, aircraft_list):
    site = T.load_site(path)
    grid = site["grid"]
    box = box_size_m(site)
    raw = T.raw_lines(site)
    res = {"raster": Path(path).name, "box_m": round(box), "cell_m": site["cell_m"], "lines": len(raw), "aircraft": {}}
    for ac in aircraft_list:
        V = VALLEY[ac]
        if V["length_m"] > 1.6 * box and ac == "HALCYON":
            res["aircraft"][ac] = {"skip": "box too small for the mission length"}
            continue
        lines = T.smooth_lines(raw, V["sigma"])
        wins = candidate_windows(lines, grid, V)
        out = []
        for sc, li, a, seg, m in wins:
            r = radar_search(grid, seg, V)
            cuts, ncuts = spur_cuts(grid, seg, V)
            hop, nhops = saddle_hops(grid, lines, seg, V, li)
            ll = T.enu_to_lonlat(site, seg)
            sk = ll[:: max(1, len(ll) // 12)]
            if not np.allclose(sk[-1], ll[-1]):
                sk = np.vstack([sk, ll[-1]])
            entry = {"winding_score": round(sc, 2), "side_rise_m": V["side_rise"], "line": li, "start_station": a,
                     "sketch_lonlat": [[round(float(x), 5), round(float(y), 5)] for x, y in sk],
                     "metrics": {k: v for k, v in m.items() if k != "bend_list"},
                     "bank_sequence_deg": [b["bank_deg"] for b in m["bend_list"]],
                     "bend_sequence": [[b["dir"], b["turn_deg"], b["min_radius_m"], b["s0_m"]] for b in m["bend_list"]],
                     "radar": r, "spur_cuts": cuts, "spur_cut_options": ncuts, "saddle_hop_best": hop, "saddle_hop_options": nhops}
            if "site_enu" in r:
                la, lo, _ = site["frame"].enu_to_llh(r["site_enu"][0], r["site_enu"][1], 0.0)
                r["site_lonlat"] = [round(float(lo), 5), round(float(la), 5)]
            out.append(entry)
        res["aircraft"][ac] = {"windows": out}
    return res


def valley_score(e):
    """One number for the ranking: winding + crests + masking fit (not width)."""
    r = e["radar"]
    fit = 0.0
    if "exposed_at_nominal" in r:
        fit = 3.0 * r["fits_pattern"] - 4.0 * abs(r["exposed_at_nominal"] - 0.275) + 0.5 * r["robust_moves_of_4"] / 4 \
            + 0.5 * min(r["exposed_runs"], 3)
    depth = min(e["metrics"]["valley_depth_m"] / (2.0 * e["side_rise_m"]), 2.0)      # masking terrain and backdrop, capped
    return round(e["winding_score"] + min(e["spur_cut_options"], 6) / 3 + min(e["saddle_hop_options"], 6) / 3 + fit + depth, 2)


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--raster", action="append")
    ap.add_argument("--aircraft", default="LANTERN,PETREL,HALCYON")
    ap.add_argument("--out")
    a = ap.parse_args(argv)
    rasters = [Path(r) for r in a.raster] if a.raster else sorted(RASTERS.glob("*.fobhgt"))
    acs = a.aircraft.split(",")
    all_res = []
    for r in rasters:
        try:
            res = survey_raster(r, acs)
        except SystemExit as e:                      # a raster with no usable line
            res = {"raster": r.name, "error": str(e)}
        for ac, v in res.get("aircraft", {}).items():
            for w in v.get("windows", []):
                w["valley_score"] = valley_score(w)
        all_res.append(res)
        print(r.name, "done", file=sys.stderr, flush=True)
        if a.out:
            Path(a.out).write_text(json.dumps(all_res, indent=1, default=float) + "\n")
    if not a.out:
        print(json.dumps(all_res, indent=1, default=float))
    return 0


if __name__ == "__main__":
    sys.exit(main())
