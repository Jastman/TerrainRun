#!/usr/bin/env python3
"""VALLEY-RUN mission search and mission-config writer (PETREL, about 1.5 km, cruise 28 m/s, par about 53 s).

  python3 -B valley_mission.py design --raster <f.fobhgt> --mission-id vr_petrel_bigsur --out missions/vr_petrel_bigsur.json \\
        [--region LON0 LAT0 LON1 LAT1] [--line corridor.json] [--description "..."]
  python3 -B generate.py build --mission missions/vr_petrel_bigsur.json          # the one-command re-bake of a designed mission
  python3 -B valley_mission.py report --mission-id vr_petrel_bigsur             # numbers from the BAKED outputs

`design` searches, deterministically, a route window along the flow lines (valley floors) of a held raster, a radar site on
a ridge or bench, a flat relay spot, and the gates; it writes the mission config (route polyline, radar, box, the `gates`
block, the lock proposal) and a short search report beside it. Nothing is downloaded and no token is used. The config is
what `generate.py build` bakes, so a re-bake of a designed mission is one command and needs no search.

The pattern (SKILL_CONTENT.md page one and sections 3 to 6), every number ASSUMED and listed in VALLEY:
  route      1500 m (par 53.6 s at 28 m/s), a winding valley line (smoothed D8 flow line), tightest bend needing at most
             46 deg of bank at 28 m/s (the PETREL limit is 48.7 deg, GTAircraft.cpp), 6 to 10 bends of different banks (at least
             one over 30 deg, a spread of at least 15 deg), a crest of at least 10 m on the line, a drop of at least 40 m.
  radar      a ridge or bench at least 60 m above the route, 250 to 2000 m away; the floor is its terrain-masking horizon.
  exposure   20 to 35 percent of the route below the radar floor at the nominal height (40 m above ground), in TWO or THREE
             stretches of at least 40 m, each separated by hidden flying; hidden start (first 100 m) and finish (last 150 m);
             the floor never below 26 m above ground (so the clean line at 22 m has at least 4 m to spare).
  robust     the pattern survives moving the radar 20 m in 8 directions (loosened thresholds) in at least half of them.
  gates      5 to 7, hidden by at least 4 m, spaced 150 to 300 m, reachable at 28 m/s (rfloor/gates.py).
ILLUSTRATIVE: generic fictional aircraft and radar; place names are labels only.
"""
import argparse
import csv
import json
import math
import os
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
sys.dont_write_bytecode = True

import numpy as np  # noqa: E402

import design_mission as D  # noqa: E402
import make_mission as MM  # noqa: E402
import skill_metrics as SM  # noqa: E402
import skill_survey as SS  # noqa: E402
import trench_assess as T  # noqa: E402
from rfloor import gates as GT  # noqa: E402
from rfloor import geo, route_tools, scoring, trench, viewshed  # noqa: E402

REAL = HERE.parents[1] / "Content/GroundTruthData/RadarFloor/real"

VALLEY = dict(
    aircraft="PETREL", length_m=1500.0, step_m=10.0, cruise_mps=28.0, nominal_agl_m=40.0, hide_floor_m=40.0, assist_min_m=20.0,
    clean_hug_m=22.0, floor_min_m=26.0, start_hidden_m=100.0, end_hidden_m=150.0, exposure=(0.20, 0.35), stretches=(2, 3),
    min_stretch_m=40.0, merge_gap_m=60.0, bank_limit_deg=46.0, bank_big_deg=30.0, bank_spread_deg=15.0, bends=(6, 10),
    bank_classes=4, crest_min_m=12.0, crest_max_m=45.0, drop_min_m=40.0, side_rise_m=60.0, line_sigmas=(30.0, 40.0, 50.0), cut_sigma_m=28.0, skill_sigma_m=20.0,
    cut_min_chord_m=100.0, cut_min_saving_m=60.0, cut_max_along_m=900.0, cuts_per_line=20, cut_crest_min_m=12.0,
    standoff_m=(250.0, 2000.0), site_step_m=40.0, site_above_m=60.0, antennas=(5.0, 10.0, 18.0, 25.0), max_sites=600, robust_move_m=20.0,
    robust_min=0.5, windows_per_raster=60, window_stride_m=30.0, forced_max_stations=6, forced_run_max_stations=4, allow_uncut=False, finalists=90, min_half_width_40m=35.0, bends_over_30=1, sea_min_dist_m=0.0,
    pad_radius_m=30.0, pad_relief_m=4.0, pad_max_offset_m=150.0, gate_hide_margin_m=4.5)

HEIGHTS_FOR_SEEN = (22.0, 24.0, 26.0, 28.0, 30.0, 32.0, 35.0, 40.0)


# The search space is the RELAXED set below (so a route that misses one criterion is still found and reported), and the candidates
# are RANKED by how far they miss the STRICT criteria (VALLEY above): a weighted deficit, 0 = every criterion met. The design
# record lists every criterion with its value and whether it was met.
RELAXED = dict(VALLEY, bends=(3, 12), bank_classes=1, bank_spread_deg=0.0, bends_over_30=0, crest_min_m=0.0, crest_max_m=999.0, cut_crest_min_m=8.0,
               allow_uncut=True, forced_max_stations=10, forced_run_max_stations=6, robust_min=0.12, drop_min_m=0.0, stretches=(1, 3),
               exposure=(0.12, 0.45), bank_limit_deg=47.5, min_half_width_40m=22.0)


def skill_deficit(m, S=VALLEY):
    d = max(0, S["bends"][0] - m["bends"]) * 1.0 + max(0, m["bends"] - S["bends"][1]) * 0.5
    d += max(0, S["bank_classes"] - m["bank_classes"]) * 0.5
    d += max(0.0, S["bank_spread_deg"] - m["bank_spread_deg"]) / 5.0 * 0.5
    d += 1.0 if m["bends_over_30deg_bank"] < S["bends_over_30"] else 0.0
    d += max(0.0, m["max_bank_needed_deg"] - S["bank_limit_deg"]) / 1.5
    d += max(0.0, S["crest_min_m"] - m["crest_m"]) / 4.0 + max(0.0, m["crest_m"] - S["crest_max_m"]) / 10.0
    d += max(0.0, S["drop_min_m"] - m["drop_m"]) / 20.0
    return d


def pattern_deficit(det, S=VALLEY):
    k = det["stretches"]
    d = 2.0 * (k < S["stretches"][0]) + 1.0 * max(0, k - S["stretches"][1])
    fr, (lo, hi) = det["exposed_fraction"], S["exposure"]
    d += max(0.0, lo - fr, fr - hi) / 0.05 * 0.5
    d += det["forced_m"] / 10.0 * 0.3
    return d


def extra_deficit(robust, hw40, S=VALLEY):
    return max(0.0, 0.5 - robust) * 2.0 + max(0.0, S["min_half_width_40m"] - hw40) / 10.0 * 0.5


def criteria_list(c, S=VALLEY):
    """Every STRICT criterion with its value and whether it is met, for the design record and the docs."""
    m, det = c["skill"], c["pattern_details"]
    lo, hi = S["exposure"]
    items = [
        ("bends 6 to 10", m["bends"], S["bends"][0] <= m["bends"] <= S["bends"][1]),
        ("bank classes (6 deg bins) at least 4", m["bank_classes"], m["bank_classes"] >= S["bank_classes"]),
        ("bank spread at least 15 deg", round(m["bank_spread_deg"], 1), m["bank_spread_deg"] >= S["bank_spread_deg"]),
        ("a bend over 30 deg of bank", m["bends_over_30deg_bank"], m["bends_over_30deg_bank"] >= S["bends_over_30"]),
        ("every bend within 46 deg of bank at 28 m/s", m["max_bank_needed_deg"], m["max_bank_needed_deg"] <= S["bank_limit_deg"]),
        ("a crest of 12 to 45 m on the main line", m["crest_m"], S["crest_min_m"] <= m["crest_m"] <= S["crest_max_m"]),
        ("a drop of at least 40 m", m["drop_m"], m["drop_m"] >= S["drop_min_m"]),
        ("exposure 20 to 35 percent at 40 m", det["exposed_fraction"], lo <= det["exposed_fraction"] <= hi),
        ("2 or 3 exposed stretches", det["stretches"], S["stretches"][0] <= det["stretches"] <= S["stretches"][1]),
        ("no unavoidable seen stretch over 60 m (floor under 26 m above ground)", det["forced_m"], det["forced_m"] <= S["forced_max_stations"] * S["step_m"]),
        ("radar moves of 20 m keep the pattern in at least half of 8", round(c["robust"] * 8, 0), c["robust"] >= S["robust_min"]),
        ("corridor half width at 40 m at least 35 m", round(c["half_width_40m_min"], 0), c["half_width_40m_min"] >= S["min_half_width_40m"]),
    ]
    return [{"criterion": n, "value": float(v) if isinstance(v, (int, float, np.floating, np.integer)) else v, "met": bool(ok)} for n, v, ok in items]


# ------------------------------------------------------------------------------------------------ pattern
def pattern_eval(f, V, loose=False):
    """Score a floor-above-ground profile f (10 m stations) against the valley pattern; None when it fails.
    Returns (score, details)."""
    step = V["step_m"]
    n = len(f)
    hide = V["hide_floor_m"] * (0.8 if loose else 1.0)
    sh, eh = int(round(V["start_hidden_m"] * (0.7 if loose else 1.0) / step)), int(round(V["end_hidden_m"] * (0.7 if loose else 1.0) / step))
    if f[:sh].min() < hide or f[-eh:].min() < hide:
        return None
    fmin = float(f.min())
    under = f < V["floor_min_m"] * (0.85 if loose else 1.0)             # the clean line at 22 m is seen here whatever the pilot does
    if under.sum() > V["forced_max_stations"] * (2 if loose else 1) or any(b > V["forced_run_max_stations"] * (2 if loose else 1) for a, b in scoring.runs(under)):
        return None
    low = f < V["hide_floor_m"]
    frac = float(low.mean())
    lo, hi = V["exposure"]
    if loose:
        lo, hi = 0.12, 0.45
    if not lo <= frac <= hi:
        return None
    runs = scoring.runs(low)
    merged = []
    gap = int(round(V["merge_gap_m"] / step))
    for a, b in runs:
        if merged and a - (merged[-1][0] + merged[-1][1]) < gap:
            merged[-1] = (merged[-1][0], a + b - merged[-1][0])
        else:
            merged.append((a, b))
    minlen = int(round(V["min_stretch_m"] / step))
    if any(b < (minlen - 1 if loose else minlen) for a, b in merged):
        return None
    k = len(merged)
    nlo, nhi = V["stretches"]
    if loose:
        nlo, nhi = 1, 4
    if not nlo <= k <= nhi:
        return None
    cen = [a + b / 2.0 for a, b in merged]
    spread = (cen[-1] - cen[0]) / n if k > 1 else 0.0
    score = -abs(frac - 0.275) * 4.0 + 0.3 * (k >= 2) + 0.4 * spread + 0.02 * min(fmin - V["floor_min_m"], 12.0) - 0.06 * int(under.sum())
    return score, {"exposed_fraction": round(frac, 3), "stretches": k,
                   "stretch_s_m": [[a * step, (a + b) * step] for a, b in merged], "floor_min_agl_m": round(fmin, 1),
                   "forced_m": int(under.sum()) * step}


def seen_seconds(f, step, speed, heights=HEIGHTS_FOR_SEEN):
    """Seconds seen (and metres) at a constant height above ground: stations where that height reaches the floor."""
    out = {}
    for h in heights:
        n = int((f <= h).sum())
        out[str(int(h))] = {"metres": round(n * step, 0), "seconds": round(n * step / speed, 1)}
    return out


def lock_proposal(f, V):
    """Lock timing and start height from the seen-time profile (a proposal; gt-flow verifies with a headless run):
    start at the clean hug height; the lock time is twice the seen time of a pilot who holds 4 m above the lowest floor,
    kept between 3 and 5 s; decay 0.5 per second as for the earlier missions."""
    fmin = float(f.min())
    h = fmin + 4.0
    t4 = float((f <= h).sum()) * V["step_m"] / V["cruise_mps"]
    sec = min(5.0, max(3.0, round(2.0 * t4 * 2.0) / 2.0))
    return {"seconds": sec, "decay_per_second": 0.5, "start_agl_m": V["clean_hug_m"],
            "seen_s_at_floor_min_plus_4m": round(t4, 1),
            "note": "proposal from the seen-time profile (RADAR_FLOOR.md 18); gt-flow verifies with its headless run"}


# ------------------------------------------------------------------------------------------------ skill
def crest_and_drop(g, step):
    """Smoothed ground along the route: the best crest (prominence = the lower of the rises on both sides within 250 m) and
    the largest fall in the direction of travel."""
    gs = SM.smooth(g, 30.0, step)
    n = len(gs)
    w = int(round(250.0 / step))
    best = (0.0, None)
    for i in range(15, n - 15):
        if gs[i] >= gs[max(0, i - 8):i + 9].max() - 1e-9:
            left = gs[max(0, i - w):i + 1].min()
            right = gs[i:min(n, i + w + 1)].min()
            prom = float(min(gs[i] - left, gs[i] - right))
            if prom > best[0]:
                best = (prom, i * step)
    run_max = np.maximum.accumulate(gs)
    drop = float((run_max - gs).max())
    return {"crest_m": round(best[0], 1), "crest_s_m": best[1], "drop_m": round(drop, 0)}


def skill_of(seg, grid, V):
    g = grid.sample(seg[:, 0], seg[:, 1])
    m = SM.route_metrics(seg, g, V["cruise_mps"], V["skill_sigma_m"], V["step_m"])
    banks = [b["bank_deg"] for b in m["bend_list"]]
    cd = crest_and_drop(g, V["step_m"])
    m.update(cd)
    m["banks"] = banks
    m["bank_classes"] = len({int(b // 6) for b in banks})
    m["bank_spread_deg"] = (max(banks) - min(banks)) if banks else 0.0
    return m


def skill_ok(m, V):
    b = m["bends"]
    return (V["bends"][0] <= b <= V["bends"][1] and m["max_bank_needed_deg"] <= V["bank_limit_deg"]
            and m["bends_over_30deg_bank"] >= V["bends_over_30"] and m["bank_spread_deg"] >= V["bank_spread_deg"]
            and m["bank_classes"] >= V["bank_classes"] and V["crest_min_m"] <= m["crest_m"] <= V["crest_max_m"] and m["drop_m"] >= V["drop_min_m"])


def skill_score(m):
    return (min(m["bends"], 9) * 0.5 + min(m["bank_classes"], 6) * 0.3 + m["s_curves"] * 0.15 + min(m["crest_m"], 30) / 15.0
            + min(m["drop_m"], 120) / 60.0 + min(m["bends_over_30deg_bank"], 4) * 0.3)


# ------------------------------------------------------------------------------------------------ search
def spur_cuts(grid, ln, V):
    """Chords across the inside of a bend of a flow line that run over a spur: (i, j, crest_above_ends) with the chord at least
    cut_min_chord_m long, saving at least cut_min_saving_m of the along-line distance, over ground that rises at least
    cut_crest_min_m above the higher end and is climbable (mean grade to the crest under 0.25). Best separated first."""
    step = V["step_m"]
    g = grid.sample(ln[:, 0], ln[:, 1])
    n = len(ln)
    out = []
    jmax = int(V["cut_max_along_m"] / step)
    for i in range(3, n - 3, 2):
        for j in range(i + 12, min(n - 3, i + jmax)):
            chord = float(np.hypot(*(ln[j] - ln[i])))
            along = (j - i) * step
            if chord < V["cut_min_chord_m"] or along - chord < V["cut_min_saving_m"] or along < 1.25 * chord:
                continue
            tt = np.linspace(0.0, 1.0, max(5, int(chord / 10.0) + 1))
            cx, cy = ln[i, 0] + tt * (ln[j, 0] - ln[i, 0]), ln[i, 1] + tt * (ln[j, 1] - ln[i, 1])
            gz = grid.sample(cx, cy)
            top = max(g[i], g[j])
            crest = float(gz.max() - top)
            if crest < V["cut_crest_min_m"]:
                continue
            k = int(np.argmax(gz))
            if (gz[k] - g[i]) / max(chord * tt[k], 1.0) > 0.25 or (gz[k] - g[j]) / max(chord * (1 - tt[k]), 1.0) > 0.45:
                continue
            out.append((float(along - chord) + 2.0 * crest, i, j, crest))
    out.sort(key=lambda c: -c[0])
    keep = []
    for sc, i, j, crest in out:
        if all(j <= k[1] or i >= k[2] for k in keep) and all(abs(i - k[1]) > 20 for k in keep):
            keep.append((sc, i, j, crest))
        if len(keep) >= V["cuts_per_line"]:
            break
    return keep


def _smoothed_lines(site, V, region):
    """Route variants: every smoothed flow line (valley floor) with one spur cut replaced by its chord (a crest on the line),
    for each smoothing sigma. Returns [(points, tag)]; tag carries the cut's station range so windows must contain it."""
    raw = T.raw_lines(site)
    out = []
    grid = site["grid"]
    step = V["step_m"]
    for sg in V["line_sigmas"]:
        lines = T.smooth_lines(raw, sg)
        for li, ln in enumerate(lines):
            p, _ = route_tools.resample(ln, step)
            if V["allow_uncut"]:
                ok = grid.contains(p[:, 0], p[:, 1])
                if region is not None:
                    ll = T.enu_to_lonlat(site, p)
                    ok &= (ll[:, 0] >= region[0]) & (ll[:, 0] <= region[2]) & (ll[:, 1] >= region[1]) & (ll[:, 1] <= region[3])
                for a0, b0 in scoring.runs(ok):
                    if b0 * step >= V["length_m"]:
                        out.append((p[a0:a0 + b0], {"line": li, "sigma_m": sg, "cut_from_station": None, "cut_to_station": None, "cut_crest_m": 0.0}))
            for sc, i, j, crest in spur_cuts(grid, p, V):
                nchord = max(2, int(round(float(np.hypot(*(p[j] - p[i]))) / step)))
                chord = np.array([p[i] + (p[j] - p[i]) * (k / nchord) for k in range(1, nchord)])
                q = np.vstack([p[:i + 1], chord, p[j:]])
                q = trench.smooth_line(q, V["cut_sigma_m"], step)
                ok = grid.contains(q[:, 0], q[:, 1])
                if region is not None:
                    ll = T.enu_to_lonlat(site, q)
                    ok &= (ll[:, 0] >= region[0]) & (ll[:, 0] <= region[2]) & (ll[:, 1] >= region[1]) & (ll[:, 1] <= region[3])
                for a0, b0 in scoring.runs(ok):
                    if b0 * step >= V["length_m"]:
                        out.append((q[a0:a0 + b0], {"line": li, "sigma_m": sg, "cut_from_station": i - a0, "cut_to_station": i + nchord - a0,
                                                     "cut_s_from_m": i * step, "cut_s_to_m": j * step, "cut_crest_m": round(crest, 1)}))
    return out


def candidate_windows(site, lines, V, keep):
    grid = site["grid"]
    n = int(round(V["length_m"] / V["step_m"])) + 1
    stride = max(1, int(round(V["window_stride_m"] / V["step_m"])))
    cands = []
    ss = SS.VALLEY["PETREL"]
    rmin = SM.radius_for_bank(V["bank_limit_deg"], V["cruise_mps"])
    for li, (ln, tag) in enumerate(lines):
        c0, c1 = tag.get("cut_from_station"), tag.get("cut_to_station")
        for a in range(0, len(ln) - n + 1, stride):
            if c0 is not None and (a > c0 - 15 or a + n < c1 + 15):
                continue
            for rev in (0, 1):
                seg = ln[a:a + n][::-1] if rev else ln[a:a + n]
                m = skill_of(seg, grid, V)
                if m["tightest_radius_m"] < rmin or not skill_ok(m, V):
                    continue
                cands.append([skill_score(m), li, a, rev, seg, m, tag])
    cands.sort(key=lambda c: skill_deficit(c[5]) - 0.05 * c[0])
    out = []
    for c in cands:
        if any(o[1] == c[1] and abs(o[2] - c[2]) * V["step_m"] < 250.0 for o in out):
            continue
        d = SS.valley_depth(grid, c[4], ss)
        if d < V["side_rise_m"]:
            continue
        c[5]["valley_depth_m"] = round(d, 0)
        out.append(c)
        if len(out) >= keep:
            break
    return out


def radar_sites(grid, pts, V):
    g = grid.sample(pts[:, 0], pts[:, 1])
    mid = pts[len(pts) // 2]
    st = V["site_step_m"]
    xs = np.arange(grid.x0 + 2 * st, grid.x0 + (grid.nx - 1) * grid.cell - 2 * st, st)
    ys = np.arange(grid.y0 + 2 * st, grid.y0 + (grid.ny - 1) * grid.cell - 2 * st, st)
    X, Y = np.meshgrid(xs, ys)
    Z = grid.sample(X, Y)
    dmin = np.min(np.hypot(X[..., None] - pts[None, None, ::5, 0], Y[..., None] - pts[None, None, ::5, 1]), axis=-1)
    dmid = np.hypot(X - mid[0], Y - mid[1])
    ring = np.max([grid.sample(X + 100.0 * math.cos(a), Y + 100.0 * math.sin(a)) for a in np.linspace(0, 2 * math.pi, 8, endpoint=False)], axis=0)
    ok = (Z >= g.mean() + V["site_above_m"]) & (dmin >= V["standoff_m"][0]) & (dmid <= V["standoff_m"][1]) & (Z >= ring - 15.0)
    sites = list(zip(X[ok].tolist(), Y[ok].tolist()))
    if len(sites) > V["max_sites"]:
        sites = sites[:: int(math.ceil(len(sites) / V["max_sites"]))]
    return sites


def robust_share(grid, site, ant, seg, V):
    r = V["robust_move_m"]
    ok = 0
    for dx, dy in ((r, 0), (-r, 0), (0, r), (0, -r), (r, r), (-r, -r), (r, -r), (-r, r)):
        f = D.floor_profile(grid, (site[0] + dx, site[1] + dy), ant, seg, geo.EARTH_RADIUS_M)
        ok += pattern_eval(f, V, loose=True) is not None
    return ok / 8.0


class FloorField:
    """The radar floor (absolute elevation) over the bounding box of a route at 5 m, as a GroundGrid for fast bilinear lookups."""

    def __init__(self, grid, site, ant_abs, pts, margin=90.0, cell=5.0):
        x0, x1 = pts[:, 0].min() - margin, pts[:, 0].max() + margin
        y0, y1 = pts[:, 1].min() - margin, pts[:, 1].max() + margin
        x0, y0 = math.floor(x0 / cell) * cell, math.floor(y0 / cell) * cell
        nx, ny = int(math.ceil((x1 - x0) / cell)) + 1, int(math.ceil((y1 - y0) / cell)) + 1
        X, Y = np.meshgrid(x0 + np.arange(nx) * cell, y0 + np.arange(ny) * cell)
        gz = grid.sample(X, Y)
        fl = viewshed.compute_floor(grid, site, ant_abs, X, Y, gz, r_eff=geo.EARTH_RADIUS_M)
        self.field = viewshed.GroundGrid(x0, y0, cell, fl)

    def __call__(self, xy):
        xy = np.asarray(xy, float)
        return self.field.sample(xy[..., 0], xy[..., 1])


class SeaField:
    """Sea cells of a raster (the flat water level, trench.sea_mask) as ENU points of the site frame, for distance queries.
    None level = no sea in the raster."""

    def __init__(self, site, stride=3):
        dem = site["dem"]
        mask, level = trench.sea_mask(dem.data)
        self.level = level
        self.share = float(mask.mean())
        self.pts = np.zeros((0, 2))
        if level is not None:
            rr, cc = np.nonzero(mask[::stride, ::stride])
            lon = dem.west + cc * stride * dem.dlon
            lat = dem.north - rr * stride * dem.dlat
            e, n, _ = site["frame"].llh_to_enu(lat, lon, np.full(lat.shape, level))
            self.pts = np.stack([e, n], axis=1)

    def min_dist(self, xy):
        """Distance from each point to the nearest sea cell (inf when there is no sea)."""
        xy = np.asarray(xy, float)
        if len(self.pts) == 0:
            return np.full(len(xy), np.inf)
        out = np.empty(len(xy))
        for i in range(0, len(xy), 40):
            d = np.hypot(xy[i:i + 40, None, 0] - self.pts[None, :, 0], xy[i:i + 40, None, 1] - self.pts[None, :, 1])
            out[i:i + 40] = d.min(axis=1)
        return out

    def report(self, grid, xy):
        d = self.min_dist(xy)
        g = grid.sample(xy[:, 0], xy[:, 1])
        r = {"sea_level_m": self.level, "sea_share_of_raster": round(self.share, 3), "min_distance_to_sea_m": round(float(d.min()), 0),
             "ground_above_sea_min_m": None if self.level is None else round(float(g.min() - self.level), 0)}
        for x in (100.0, 200.0, 500.0, 1000.0):
            r["share_of_route_within_%dm_of_sea" % x] = round(float((d < x).mean()), 3)
        if self.level is not None:
            r["share_of_route_under_50m_above_sea"] = round(float((g - self.level < 50.0).mean()), 3)
            near = np.flatnonzero(d < 500.0)
            r["route_s_m_within_500m_of_sea"] = [[int(a * 10), int((a + b) * 10)] for a, b in scoring.runs(d < 500.0)]
        return r


def search(raster, region=None, line_override=None, V=RELAXED, top=3, verbose=True):
    site = T.load_site(raster)
    grid = site["grid"]
    if line_override is not None:
        lines = [(route_tools.resample(T.lonlat_to_enu(site, line_override), V["step_m"])[0], {"line": 0, "override": True})]
        lines = [l for l in lines if len(l[0]) * V["step_m"] >= V["length_m"]]
    else:
        lines = _smoothed_lines(site, V, region)
    if verbose:
        print("route variants with a 1.5 km stretch: %d" % len(lines), file=sys.stderr, flush=True)
    wins = candidate_windows(site, lines, V, V["windows_per_raster"] * (4 if V["sea_min_dist_m"] > 0 else 1))
    if verbose:
        print("windows passing the relaxed skill filters: %d" % len(wins), file=sys.stderr, flush=True)
    sea = SeaField(site)
    if V["sea_min_dist_m"] > 0:
        keep = []
        for w in wins:
            if sea.min_dist(w[4]).min() >= V["sea_min_dist_m"]:
                keep.append(w)
        if verbose:
            print("windows at least %.0f m from the sea: %d of %d" % (V["sea_min_dist_m"], len(keep), len(wins)), file=sys.stderr, flush=True)
        wins = keep
    limits = GT.flight_limits("PETREL", V["cruise_mps"])
    r_eff = geo.EARTH_RADIUS_M
    pool = []
    for sc_skill, li, a, rev, seg, m, tag in wins:
        sdef = skill_deficit(m)
        sites = radar_sites(grid, seg, V)
        best = []
        for st in sites:
            for ant in V["antennas"]:
                f = D.floor_profile(grid, st, ant, seg, r_eff)
                r = pattern_eval(f, V)
                if r is not None:
                    best.append((pattern_deficit(r[1]) - 0.2 * r[0], r[0], st, ant, r[1]))
        best.sort(key=lambda t: t[0])
        kept = 0
        seen = set()
        for pk, sc, st, ant, det in best[:80]:
            key = (round(st[0] / 80), round(st[1] / 80), ant)
            if key in seen:
                continue
            seen.add(key)
            pool.append({"window_skill": sc_skill, "pattern": sc, "line": li, "start_station": a, "tag": tag, "reversed": bool(rev), "seg": seg,
                         "site": st, "antenna_m": ant, "pattern_details": det, "skill": m, "pre_deficit": sdef + pattern_deficit(det)})
            kept += 1
            if kept >= 3:
                break
        if verbose:
            print("window %s @%d%s: skill deficit %.1f, %d sites, %d pattern hits" % (tag.get("line"), a, " rev" if rev else "", sdef, len(sites), len(best)),
                  file=sys.stderr, flush=True)
    pool.sort(key=lambda c: c["pre_deficit"] - 0.1 * (c["window_skill"] * 0.4 + c["pattern"]))
    finals = []
    tried = 0
    for c in pool:
        if tried >= V["finalists"] or len(finals) >= 8:
            break
        tried += 1
        rs = robust_share(grid, c["site"], c["antenna_m"], c["seg"], V)
        if rs < V["robust_min"]:
            if verbose:
                print("  finalist rejected: robust %.2f" % rs, file=sys.stderr, flush=True)
            continue
        c["robust"] = rs
        # room to fly: the half width of the corridor (the nearer wall) at 20 m and at 40 m above ground
        hw = {}
        for lv in (20.0, 40.0):
            mc = trench.corridor_metrics(grid, c["seg"], lv, reach_m=400.0, scaled_wall_window_m=150.0, span_m=60.0)
            hw[lv] = float(np.minimum(mc["width_left"], mc["width_right"]).min())
        c["half_width_20m_min"], c["half_width_40m_min"] = hw[20.0], hw[40.0]
        if c["half_width_40m_min"] < V["min_half_width_40m"]:
            if verbose:
                print("  finalist rejected: half width at 40 m %.0f m (20 m: %.0f)" % (hw[40.0], hw[20.0]), file=sys.stderr, flush=True)
            continue
        ant_abs = float(grid.sample(*c["site"])) + c["antenna_m"]
        ground = grid.sample(c["seg"][:, 0], c["seg"][:, 1])
        s = np.arange(len(c["seg"])) * V["step_m"]
        rt = GT.RouteLine(s, c["seg"], ground)
        ff = FloorField(grid, c["site"], ant_abs, c["seg"])
        try:
            res = GT.design_gates(rt, grid_ground_fn(grid), ff, limits, hide_margin_m=V["gate_hide_margin_m"], start_agl_m=V["clean_hug_m"],
                                  hide_floor_m=V["hide_floor_m"])
        except ValueError as e:
            if verbose:
                print("  no gates for a finalist: %s" % e, file=sys.stderr, flush=True)
            if not V.get("no_gates"):
                continue
            res = None          # --no-gates (2026-11-13): gates are optional in the game; such a mission is baked without a gates block
        c["gates"] = GT.spec_from_result(res, limits, hide_margin_m=4.0, start_agl_m=V["clean_hug_m"]) if res is not None else None
        c["gate_result"] = res
        pad = relay_pad(grid, c["seg"], V)
        c["pad"] = pad
        crest_in_exposed = any(a - 60 <= (c["skill"]["crest_s_m"] or -1e9) <= b + 60 for a, b in c["pattern_details"]["stretch_s_m"])
        c["crest_in_exposed"] = bool(crest_in_exposed)
        c["total"] = (c["window_skill"] * 0.4 + c["pattern"] + 1.0 * c["robust"] + 0.4 * (pad is not None) + 0.3 * crest_in_exposed
                      + (0.2 * (res["total"] / 6.0) if res is not None else 0.0))
        c["deficit"] = c["pre_deficit"] + extra_deficit(rs, c["half_width_40m_min"])
        c["criteria"] = criteria_list(c)
        finals.append(c)
        if verbose:
            print("  finalist: deficit %.2f total %.2f robust %.2f bends %d stretches %d gates %d" % (
                c["deficit"], c["total"], rs, c["skill"]["bends"], c["pattern_details"]["stretches"], len(res["picked"]) if res is not None else 0), file=sys.stderr, flush=True)
    finals.sort(key=lambda c: c["deficit"] - 0.1 * c["total"])
    for c in finals:
        c["sea"] = sea.report(grid, c["seg"])
    return finals[:top], site, grid


def grid_ground_fn(grid):
    def f(xy):
        xy = np.asarray(xy, float)
        return grid.sample(xy[..., 0], xy[..., 1])
    return f


def relay_pad(grid, seg, V):
    """Flat spot near the route end for the relay compound: relief at most pad_relief_m within pad_radius_m, within
    pad_max_offset_m of the last stations. Returns (xy, relief, ground, distance) or None."""
    rmap = MM.relief_map(grid, V["pad_radius_m"])
    k = len(seg)
    zl = grid.sample(seg[:, 0], seg[:, 1])
    pad = MM.flat_pad(grid, rmap, seg, range(max(0, k - 12), k), V["pad_relief_m"], float(np.median(zl)), -1e9, V["pad_max_offset_m"], False)
    if pad is None:
        return None
    xy, relief, ground = pad
    d = float(np.hypot(*(np.array(xy) - seg[-1])))
    return {"xy": [float(xy[0]), float(xy[1])], "relief_m": round(relief, 2), "ground_m": round(ground, 1), "distance_from_route_end_m": round(d, 0)}


# ------------------------------------------------------------------------------------------------ config
def make_config(c, site, grid, raster, mission_id, out_path, description, V=VALLEY):
    frame, dem = site["frame"], site["dem"]
    seg = c["seg"]
    ll = T.enu_to_lonlat(site, seg)
    rg = float(grid.sample(*c["site"]))
    rla, rlo, _ = frame.enu_to_llh(c["site"][0], c["site"][1], rg - frame.h)
    f = D.floor_profile(grid, c["site"], c["antenna_m"], seg, geo.EARTH_RADIUS_M)
    standoff = float(np.hypot(*(np.array(c["site"]) - seg[len(seg) // 2])))
    pts_x, pts_y = seg[:, 0], seg[:, 1]
    cols = [pts_x, pts_y]
    cols = [np.append(pts_x, c["site"][0]), np.append(pts_y, c["site"][1])]      # the radar is ALWAYS inside the box (the world schema requires it)
    margin = 200.0
    size = math.ceil((max(cols[0].max() - cols[0].min(), cols[1].max() - cols[1].min()) + 2 * margin) / 100.0) * 100.0
    if size > 4200.0:
        raise SystemExit("route and radar do not fit a 4200 m box (stand-off %.0f m): choose a radar nearer the route" % standoff)
    cx, cy = (cols[0].min() + cols[0].max()) / 2.0, (cols[1].min() + cols[1].max()) / 2.0
    m_lon, m_lat = frame.metres_per_degree()
    avail_x = (dem.east - dem.west) / 2.0 * m_lon - 160.0
    avail_y = (dem.north - dem.south) / 2.0 * m_lat - 160.0
    half = size / 2.0
    if half > min(avail_x, avail_y):
        half = math.floor(min(avail_x, avail_y) / 50.0) * 50.0
        size = 2 * half
    cx = float(np.clip(cx, -avail_x + half, avail_x - half))
    cy = float(np.clip(cy, -avail_y + half, avail_y - half))
    cla, clo, _ = frame.enu_to_llh(cx, cy, float(grid.sample(cx, cy)) - frame.h)
    if abs(c["site"][0] - cx) > size / 2.0 or abs(c["site"][1] - cy) > size / 2.0:
        raise SystemExit("the radar does not fit inside the terrain box inside the raster")
    pad = c.get("pad")
    pad_ll = None
    if pad:
        pl = T.enu_to_lonlat(site, np.array([pad["xy"]]))[0]
        pad_ll = [round(float(pl[0]), 6), round(float(pl[1]), 6)]
    length = float(np.sum(np.hypot(*np.diff(seg, axis=0).T)))
    lp = lock_proposal(f, V)
    cfg = {
        "mission_id": mission_id, "aircraft_id": "PETREL", "illustrative": True, "description": description,
        "terrain": {"kind": "fobhgt1", "path": MM.T_rel_path(raster, Path(out_path))},
        "box": {"size_m": size, "cell_m": 5.0, "center_lat": round(float(cla), 6), "center_lon": round(float(clo), 6)},
        "radar": {"lat": round(float(rla), 6), "lon": round(float(rlo), 6), "antenna_height_m": c["antenna_m"], "max_range_m": None},
        "curvature": {"earth_radius_m": 6371000, "refraction_k": 0.0},
        "mesh": {"cell_m": 10.0, "lod_factor": 4, "agl_ref_m": 100},
        "route": {"polyline_lonlat": [[round(float(x), 6), round(float(y), 6)] for x, y in ll], "step_m": V["step_m"],
                  "agl_m": V["nominal_agl_m"], "cruise_speed_mps": V["cruise_mps"], "lateral_clearance_m": 40.0},
        "start": {"lon": round(float(ll[0, 0]), 6), "lat": round(float(ll[0, 1]), 6), "note": "hidden start"},
        "goal": {"lon": round(float(ll[-1, 0]), 6), "lat": round(float(ll[-1, 1]), 6), "note": "end of the route"},
        "relay": ({"lon": pad_ll[0], "lat": pad_ll[1], "note": "flat spot (relief %.1f m within %.0f m), %.0f m from the route end; a 10 m raster "
                   "cannot show a pad, check the picture" % (pad["relief_m"], V["pad_radius_m"], pad["distance_from_route_end_m"])}
                  if pad else {"lon": round(float(ll[-1, 0]), 6), "lat": round(float(ll[-1, 1]), 6),
                               "note": "no flat spot (relief %.1f m within %.0f m) within %.0f m of the route end in the 10 m data; the relay sits at the "
                                       "route end, place it by hand" % (V["pad_relief_m"], V["pad_radius_m"], V["pad_max_offset_m"])}),
        "corridor": {"levels_agl_m": [20.0, 40.0, 80.0], "station_m": 10.0, "scan_step_m": 5.0, "reach_m": 800.0, "wall_window_m": 400.0,
                     "assist": {"warn_s": 2.4, "alert_s": 1.2, "near_miss_s": 0.5, "restitution": 0.3, "speed_loss": 0.15}},
        "gates": c["gates"],
        "par_time_s": round(length / V["cruise_mps"], 1),
        "lock_proposal": lp,
        "_design": {"mode": "valley_run", "route_length_m": round(length, 1), "window_start_station": c["start_station"], "reversed": c["reversed"],
                    "site_enu_in_raster_frame": [round(c["site"][0], 1), round(c["site"][1], 1)], "radar_ground_m": round(rg, 1),
                    "radar_standoff_m": round(standoff, 0), "pattern": c["pattern_details"], "robust_moves_of_8": c["robust"] * 8,
                    "skill_at_design": {k: c["skill"][k] for k in ("bends", "banks", "max_bank_needed_deg", "tightest_radius_m", "crest_m", "crest_s_m",
                                                                    "drop_m", "s_curves", "abs_turn_deg_per_km")},
                    "sea": c.get("sea"), "half_width_20m_min_m": round(c["half_width_20m_min"], 0), "half_width_40m_min_m": round(c["half_width_40m_min"], 0), "crest_in_exposed_stretch": c["crest_in_exposed"]},
    }
    return cfg


# ------------------------------------------------------------------------------------------------ report from baked outputs
def baked_report(mission_id, directory=None):
    d = Path(directory) if directory else REAL / mission_id
    hdr = json.loads((d / ("%s_floor.json" % mission_id)).read_text())
    cor = json.loads((d / ("%s_corridor.json" % mission_id)).read_text())
    gt = json.loads((d / ("%s_gates.json" % mission_id)).read_text())
    with open(d / ("%s_route_profile.csv" % mission_id)) as f:
        rows = list(csv.DictReader(f))
    st = cor["stations"]
    pts = np.stack([st["east_m"], st["north_m"]], axis=1)
    s_prof = np.array([float(r["s_m"]) for r in rows])
    gp = np.interp(np.array(st["s_m"]), s_prof, np.array([float(r["ground_m"]) for r in rows]))
    fl = np.interp(np.array(st["s_m"]), s_prof, np.array([float(r["floor_agl_m"]) for r in rows]))
    V = VALLEY
    m = SM.route_metrics(pts, gp, V["cruise_mps"], V["skill_sigma_m"], V["step_m"], floor_agl=fl, min_agl=V["assist_min_m"] + 2.0, default_agl=45.0,
                         gates_s=[g["s_m"] for g in gt["gates"]], flown_alt=gp + V["clean_hug_m"])
    cd = crest_and_drop(gp, V["step_m"])
    low = fl < V["hide_floor_m"]
    runs = scoring.runs(low)
    merged = []
    gap = int(round(V["merge_gap_m"] / V["step_m"]))
    for a, b in runs:
        if merged and a - (merged[-1][0] + merged[-1][1]) < gap:
            merged[-1] = (merged[-1][0], a + b - merged[-1][0])
        else:
            merged.append((a, b))
    lim = GT.flight_limits("PETREL", V["cruise_mps"])
    return {
        "mission_id": mission_id, "length_m": hdr["route"]["length_m"], "par_s_at_28": round(hdr["route"]["length_m"] / V["cruise_mps"], 1),
        "bends": m["bends"], "bank_deg_at_28": m["bend_list"] and [b["bank_deg"] for b in m["bend_list"]],
        "tightest_radius_m": m["tightest_radius_m"], "max_bank_deg": m["max_bank_needed_deg"], "bank_limit_deg": lim["max_bank_deg"],
        "abs_turn_deg_per_km": m["abs_turn_deg_per_km"], "s_curves": m["s_curves"],
        "crest_m": cd["crest_m"], "crest_s_m": cd["crest_s_m"], "drop_m": cd["drop_m"],
        "ground_climb_m": m["ground_climb_m"], "ground_drop_m": m["ground_drop_m"],
        "exposed_at_40m": round(float(low.mean()), 3), "stretches": len(merged), "stretch_s_m": [[a * 10, (a + b) * 10] for a, b in merged],
        "floor_min_agl_m": round(float(fl.min()), 1), "margin_to_spare_at_22m": round(float(fl.min()) - 22.0, 1),
        "seen": seen_seconds(fl, V["step_m"], V["cruise_mps"]), "gates": gt["count"], "gate_line": gt["line"],
        "vertical_changes_min": m.get("vertical_changes_min"), "input_share": m["input_share"], "decisions_per_10s": m["decisions_per_10s"],
        "lock_proposal": hdr.get("lock_proposal"), "nominal_agl_m": hdr["route"]["agl_m"],
        "radar": {"lat": hdr["radar"]["lat"], "lon": hdr["radar"]["lon"], "antenna_m": hdr["radar"]["antenna_height_m"],
                  "ground_m": hdr["radar"]["ground_elevation_m"]},
    }


# ------------------------------------------------------------------------------------------------ CLI
def cmd_design(a):
    raster = Path(a.raster)
    region = a.region
    line = T.read_centreline(a.line) if a.line else None
    over = {}
    if a.antennas:
        over["antennas"] = tuple(a.antennas)
    if a.site_step:
        over["site_step_m"] = a.site_step
    if a.max_sites:
        over["max_sites"] = a.max_sites
    if a.sea_min_dist:
        over["sea_min_dist_m"] = a.sea_min_dist
    if a.standoff:
        over["standoff_m"] = tuple(a.standoff)
    if a.windows:
        over["windows_per_raster"] = a.windows
    if a.finalists:
        over["finalists"] = a.finalists
    if a.site_above:
        over["site_above_m"] = a.site_above
    if a.no_gates:
        over["no_gates"] = True
    V = dict(RELAXED, **over)
    finals, site, grid = search(raster, region=region, line_override=line, V=V, top=a.top)
    if not finals:
        print("no candidate passes every filter", file=sys.stderr)
        return 2
    c = finals[a.pick]
    cfg = make_config(c, site, grid, raster, a.mission_id, a.out, a.description or "", V)
    cfg["_design"]["deficit"] = round(c["deficit"], 2)
    cfg["_design"]["criteria"] = c["criteria"]
    cfg["_design"]["criteria_not_met"] = [x["criterion"] for x in c["criteria"] if not x["met"]]
    Path(a.out).write_text(json.dumps(cfg, indent=1) + "\n")
    brief = {"mission_id": a.mission_id, "picked": a.pick,
             "candidates": [{"deficit": round(x["deficit"], 2), "total": round(x["total"], 2), "bends": x["skill"]["bends"], "robust": x["robust"],
                             "not_met": [y["criterion"] for y in x["criteria"] if not y["met"]], "pattern": x["pattern_details"]} for x in finals]}
    print(json.dumps(brief, indent=1))
    return 0


def cmd_report(a):
    print(json.dumps(baked_report(a.mission_id, a.dir), indent=1))
    return 0


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    d = sub.add_parser("design")
    d.add_argument("--raster", required=True)
    d.add_argument("--mission-id", required=True)
    d.add_argument("--out", required=True)
    d.add_argument("--region", nargs=4, type=float, metavar=("LON0", "LAT0", "LON1", "LAT1"))
    d.add_argument("--line")
    d.add_argument("--description")
    d.add_argument("--top", type=int, default=3)
    d.add_argument("--pick", type=int, default=0)
    d.add_argument("--antennas", nargs="+", type=float)
    d.add_argument("--site-step", type=float)
    d.add_argument("--max-sites", type=int)
    d.add_argument("--sea-min-dist", type=float, help="reject windows closer than this to the raster's sea level cells")
    d.add_argument("--standoff", nargs=2, type=float)
    d.add_argument("--windows", type=int)
    d.add_argument("--finalists", type=int)
    d.add_argument("--site-above", type=float)
    d.add_argument("--no-gates", action="store_true", help="keep a finalist whose route has no valid gate line (the mission is then baked without gates)")
    d.set_defaults(fn=cmd_design)
    r = sub.add_parser("report")
    r.add_argument("--mission-id", required=True)
    r.add_argument("--dir")
    r.set_defaults(fn=cmd_report)
    a = ap.parse_args(argv)
    return a.fn(a)


if __name__ == "__main__":
    sys.exit(main())
