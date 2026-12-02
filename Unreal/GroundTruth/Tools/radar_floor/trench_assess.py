#!/usr/bin/env python3
"""Assess a terrain raster for canyon / trench-run corridors, one command.

  python3 -B trench_assess.py --raster <file.fobhgt> --aircraft PETREL,LANTERN,HALCYON            # find centrelines
  python3 -B trench_assess.py --raster <file.fobhgt> --aircraft PETREL --centreline route.json    # assess a given one
  python3 -B trench_assess.py --raster <file.fobhgt> --aircraft PETREL --radar --json out.json    # add radar tension

--centreline accepts JSON with `polyline_lonlat` (a mission config or header works) or a CSV with lon,lat columns.
Metric definitions, bands and the true-corridor rule are in rfloor/trench.py and Docs/GroundTruth/RADAR_FLOOR.md.
Bands per aircraft are data: aircraft_constraints.json, key `trench_band`. Terrain only (never Google geometry);
illustrative planning aid.
"""
import argparse
import csv
import json
import math
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
sys.dont_write_bytecode = True

import numpy as np  # noqa: E402

from rfloor import defects, fobhgt, geo, mission, route_tools, scoring, trench, viewshed  # noqa: E402

EXPOSURE_AGLS = (10.0, 15.0, 25.0, 40.0)


def load_site(path, cell_m=None, margin_m=None):
    """Load a FOBHGT1 raster into an ENU ground grid (cell = the raster's own cell rounded to 2.5 m unless given).
    Returns dict(dem, frame, grid, sea_level, cell_m, source)."""
    dem = fobhgt.read(path)
    clat, clon = (dem.north + dem.south) / 2.0, (dem.east + dem.west) / 2.0
    frame = geo.EnuFrame(clat, clon, round(float(dem.sample(clon, clat)), 2))
    m_lon, m_lat = frame.metres_per_degree()
    native = 0.5 * (dem.dlon * m_lon + dem.dlat * m_lat)
    if margin_m is None:                                   # 150 m on 8 km and larger rasters, about 2 percent of a small box
        margin_m = min(150.0, max(30.0, 0.02 * (dem.east - dem.west) * m_lon))
    cell_m = cell_m or max(2.5, round(native / 2.5) * 2.5)
    side = Path(str(path) + ".source.json")
    source = json.loads(side.read_text()) if side.exists() else {}
    half_x = (dem.east - dem.west) / 2.0 * m_lon - margin_m
    half_y = (dem.north - dem.south) / 2.0 * m_lat - margin_m
    grid = mission._work_grid(dem, frame, (-half_x, -half_y, half_x, half_y), cell_m, geo.EARTH_RADIUS_M)
    _, level = trench.sea_mask(dem.data)
    return {"dem": dem, "frame": frame, "grid": grid, "sea_level": level, "cell_m": cell_m, "native_cell_m": native,
            "source": source}


def lonlat_to_enu(site, ll):
    ll = np.asarray(ll, float)
    dem = site["dem"]
    ll = np.stack([np.clip(ll[:, 0], dem.west, dem.east), np.clip(ll[:, 1], dem.south, dem.north)], axis=1)   # rounding at the edge
    g = dem.sample(ll[:, 0], ll[:, 1])
    e, n, _ = site["frame"].llh_to_enu(ll[:, 1], ll[:, 0], g)
    return np.stack([e, n], axis=1)


def enu_to_lonlat(site, pts):
    g = site["grid"].sample(pts[:, 0], pts[:, 1])
    la, lo, _ = site["frame"].enu_to_llh(pts[:, 0], pts[:, 1], g - site["frame"].h)
    return np.stack([lo, la], axis=1)


def read_centreline(path):
    p = Path(path)
    if p.suffix.lower() == ".csv":
        with open(p) as f:
            rows = list(csv.DictReader(f))
        return np.array([[float(r["lon"]), float(r["lat"])] for r in rows])
    d = json.loads(p.read_text())
    d = d.get("route", d)
    return np.array(d["polyline_lonlat"], float)


def raw_lines(site, min_area_m2=30000.0, min_len_m=300.0):
    """Unsmoothed flow-line centrelines (ENU) from the raster (streams = valley floors)."""
    dem = site["dem"]
    z = dem.data.astype(np.float64)
    sea, _ = trench.sea_mask(dem.data)
    cell = site["native_cell_m"]
    paths, acc = trench.stream_paths(z, sea, cell, max(20, int(min_area_m2 / cell ** 2)), min_len_m)
    lines = []
    for cells in paths:
        rc = np.array(cells, float)
        lon = dem.west + rc[:, 1] * dem.dlon
        lat = dem.north - rc[:, 0] * dem.dlat
        pts = lonlat_to_enu(site, np.stack([lon, lat], axis=1))
        inside = site["grid"].contains(pts[:, 0], pts[:, 1])         # the ray-march grid is smaller than the raster: clip
        runs = scoring.runs(inside)
        if not runs:
            continue
        a, b = max(runs, key=lambda r: r[1])
        pts = pts[a:a + b]
        if len(pts) >= 5:
            lines.append(pts)
    return lines


def smooth_lines(lines, sigma_m):
    out = [trench.smooth_line(p, sigma_m) for p in lines]
    return [ln for ln in out if len(ln) >= 20]


def aircraft_params(aircraft_id, path=None):
    ac = scoring.load_aircraft(aircraft_id, path)
    band = ac["trench_band"]
    required = band["required_length_m"]
    return ac, band, required


def _window_score(m, band, sl):
    f = trench.band_flags({k: v[sl] for k, v in m.items() if isinstance(v, np.ndarray)}, band)
    return float(f.mean())


def assess_line(grid, line, aircraft_id, agl_m=None, constraints=None, reach_m=None, band_override=None):
    ac, band, required = aircraft_params(aircraft_id, constraints)
    band = band_override or band
    agl = float(ac["fly_agl_m"] if agl_m is None else agl_m)
    reach = reach_m or max(1500.0, 1.6 * band["width_m"][1])
    m = trench.corridor_metrics(grid, line, agl, reach_m=reach, scaled_wall_window_m=max(150.0, band["width_m"][1]))
    res, sl = trench.best_in_band(m, band, required, float(band["min_bend_radius_m"]))
    return m, res, sl, agl


def best_over_lines(grid, lines, aircraft_id, agl_m=None, constraints=None, band_override=None):
    """Assess every line; return the best (metrics, result, slice, agl, line index). Best = longest in-band run, then the
    highest in-band share over a required-length window."""
    ac, band, required = aircraft_params(aircraft_id, constraints)
    band = band_override or band
    best = None
    for i, ln in enumerate(lines):
        m, res, sl, agl = assess_line(grid, ln, aircraft_id, agl_m, constraints, None, band_override)
        key = (res["in_band_run_m"], float(np.mean(trench.band_flags(m, band))))
        if best is None or key > best[0]:
            best = (key, m, res, sl, agl, i)
    return best[1:] if best else None


def near_miss_window(m, band, required):
    """When no in-band run exists: the required-length window with the highest in-band share, then enclosure."""
    n = len(m["width"])
    wn = int(required / trench.STATION_M)
    if n <= wn:
        return slice(0, n)
    flags = trench.band_flags(m, band).astype(float)
    cs = np.concatenate([[0.0], np.cumsum(flags)])
    enc = np.concatenate([[0.0], np.cumsum(m["enclosure"])])
    shares = (cs[wn:] - cs[:-wn]) / wn
    encs = (enc[wn:] - enc[:-wn]) / wn
    k = int(np.lexsort((encs, shares))[-1])
    return slice(k, k + wn)


def lonlat_ends(site, pts):
    ll = enu_to_lonlat(site, pts)
    return {"start": [round(float(ll[0, 0]), 6), round(float(ll[0, 1]), 6)], "end": [round(float(ll[-1, 0]), 6), round(float(ll[-1, 1]), 6)]}


def pick_radar(grid, route, aircraft_id, constraints=None, antenna_m=15.0):
    """Radar site on a rim ridge for the trench tension: hidden when low, seen when high. Returns dict or None."""
    ac, band, required = aircraft_params(aircraft_id, constraints)
    fly = float(ac["fly_agl_m"])
    lo_agl = 0.4 * fly
    pts, s = route_tools.resample(route, trench.STATION_M)
    g = grid.sample(pts[:, 0], pts[:, 1])
    mid = pts[len(pts) // 2]
    sites = scoring.propose_radar_sites(grid, float(s[-1]), 160, max(100.0, 0.02 * float(s[-1])))
    best = None
    for site in sites:
        sg = float(grid.sample(*site))
        dist = math.hypot(site[0] - mid[0], site[1] - mid[1])
        if sg < g.mean() + band["wall_min_m"] or not (200.0 <= dist <= max(1500.0, 0.2 * float(s[-1]))):
            continue
        ant = sg + antenna_m
        m, d = viewshed.horizon_slope(grid, site, ant, pts[:, 0], pts[:, 1])
        agl_f = viewshed.floor_abs_from_slope(m, d, g, ant) - g
        e_hi, e_lo = float(np.mean(agl_f < fly)), float(np.mean(agl_f < lo_agl))
        hidden_runs = [r for r in scoring.runs(agl_f >= fly) if r[1] >= 3]
        score = -abs(e_hi - 0.55) - 2.0 * max(0.0, e_lo - 0.10) + (0.2 if hidden_runs else 0.0)
        if best is None or score > best[0]:
            best = (score, site, sg, dist, agl_f, hidden_runs)
    if best is None:
        return None
    _, site, sg, dist, agl_f, hidden_runs = best
    step = trench.STATION_M
    expo = {("%g" % a): round(float(np.mean(agl_f < a)), 3) for a in sorted(set(EXPOSURE_AGLS) | {fly, lo_agl, 60.0, 120.0, 250.0})}
    return {
        "site_enu": [round(float(site[0]), 1), round(float(site[1]), 1)], "ground_m": round(sg, 1),
        "antenna_height_m": antenna_m, "distance_to_route_middle_m": round(dist), "tension_ceiling_note":
            "exposed = floor above ground is below that flight height", "exposed_fraction_at_agl": expo,
        "hidden_stretches_at_fly_agl_m": [[int(a * step), int(b * step)] for a, b in hidden_runs],
        "ceiling_floor_agl_p10_median_p90_m": [round(float(np.percentile(agl_f, p)), 0) for p in (10, 50, 90)],
        "floor_agl_every_50m": [round(float(v), 1) for v in agl_f[::5]], "fly_agl_m": fly,
    }


SIGMA_M = {"LANTERN": 20.0, "MOTH": 20.0, "PETREL": 70.0, "HALCYON": 150.0}


def slot_resolution(grid, pts, cell_m, probe_agl=5.0):
    """Share of stations whose slot, measured 5 m above the floor, is narrower than 2 cells (not resolved by the raster)."""
    m = trench.corridor_metrics(grid, pts, probe_agl, reach_m=300.0)
    w = m["width"]
    return {"width_5m_above_floor_median_m": round(float(np.median(w)), 1), "below_2_cells_share": round(float(np.mean(w < 2 * cell_m)), 2),
            "two_cells_m": 2 * cell_m}


def run(raster, name, aircraft, centreline=None, radar=False, constraints=None, sigma_m=None, agl_m=None, flagged="", refine=True):
    site = load_site(raster)
    grid = site["grid"]
    cell = site["cell_m"]
    out = {"site": name, "raster": str(raster), "note": flagged, "sea_level_m": site["sea_level"], "cell_m": cell,
           "native_cell_m": round(site["native_cell_m"], 2), "source_level": site["source"].get("level"),
           "attribution_present": bool(site["source"].get("attribution")), "aircraft": {},
           "defects": defects.scan(site["dem"].data, site["cell_m"], site["sea_level"])}
    if centreline is not None:
        raw = [lonlat_to_enu(site, centreline)]
        out["centreline_source"] = "given"
    else:
        raw = raw_lines(site)
        out["centreline_source"] = "flow lines (%d)" % len(raw)
    for ac_id in aircraft:
        if not raw:
            out["aircraft"][ac_id] = {"verdict": "none", "reason": "no centrelines found"}
            continue
        ac, band, required = aircraft_params(ac_id, constraints)
        sig = sigma_m or SIGMA_M.get(ac_id, 40.0)
        lines = smooth_lines(raw, sig) if centreline is None else raw
        if centreline is None and refine:
            fly = float(ac["fly_agl_m"] if agl_m is None else agl_m)
            lines = [trench.centre_line(grid, ln, fly, sig) for ln in lines]
        if not lines:
            out["aircraft"][ac_id] = {"verdict": "none", "reason": "no centrelines long enough"}
            continue
        item = {"fly_agl_m": float(ac["fly_agl_m"] if agl_m is None else agl_m), "band": band}
        for variant, bnd in (("baseline_150m_wall_window", band),
                             ("scaled_wall_window", dict(band, wall_key="wallx"))):
            m, res, sl, agl, idx = best_over_lines(grid, lines, ac_id, agl_m, constraints, bnd)
            if sl is None:
                sl = near_miss_window(m, bnd, required)
                res["window"] = "near miss (best required-length window; no in-band run)"
            v = {"verdict": res["verdict"], "result": res, "candidate_line_index": idx,
                 "stats": trench.summarize(m, sl, bnd), "ends": lonlat_ends(site, m["pts"][sl]),
                 "slot_resolution": slot_resolution(grid, m["pts"][sl], cell),
                 "wall_window_m": 150.0 if variant.startswith("baseline") else max(150.0, band["width_m"][1])}
            if radar:
                v["radar"] = pick_radar(grid, m["pts"][sl], ac_id, constraints)
            item[variant] = v
        item["verdict"] = item["baseline_150m_wall_window"]["verdict"]
        item["verdict_scaled"] = item["scaled_wall_window"]["verdict"]
        out["aircraft"][ac_id] = item
    return out


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--raster", required=True)
    ap.add_argument("--name", default=None)
    ap.add_argument("--aircraft", default="LANTERN,PETREL,HALCYON")
    ap.add_argument("--centreline")
    ap.add_argument("--radar", action="store_true")
    ap.add_argument("--agl", type=float, help="override the aircraft's assumed flight height above ground")
    ap.add_argument("--constraints")
    ap.add_argument("--sigma", type=float, default=None, help="smoothing of found flow lines in metres (default per aircraft)")
    ap.add_argument("--flag", default="")
    ap.add_argument("--no-refine", action="store_true", help="skip moving flow lines to the middle between the walls")
    ap.add_argument("--json")
    a = ap.parse_args(argv)
    cl = read_centreline(a.centreline) if a.centreline else None
    res = run(a.raster, a.name or Path(a.raster).stem, a.aircraft.split(","), cl, a.radar, a.constraints, a.sigma, a.agl, a.flag, not a.no_refine)
    text = json.dumps(res, indent=1)
    if a.json:
        Path(a.json).write_text(text + "\n")
    print(text)
    return 0


if __name__ == "__main__":
    sys.exit(main())
