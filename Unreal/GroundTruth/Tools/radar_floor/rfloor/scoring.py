"""Candidate scoring: rank (radar site, route) pairs by how well the terrain masks an aircraft's mission.

For a given aircraft (route length, minimum bend radius, assumed terrain-hug AGL; see aircraft_constraints.json) the
scorer
  1. samples the search area into an ENU ground raster,
  2. proposes candidate radar sites (spaced local height maxima) and candidate routes (a deterministic valley-following
     walk whose curvature never exceeds 1 / min_bend_radius),
  3. for each admissible (radar, route) pair computes the terrain-masking floor ALONG the route and marks each route
     sample exposed (aircraft at fly_agl above ground is at or above the floor) or masked,
  4. reports exposed fraction, number of masked runs, a transparent score and the constraint checks.

Score (0..1, higher is better; the weights are a design choice, change them in WEIGHTS):
  0.5 * closeness of exposed fraction to 0.45  +  0.3 * min(masked runs, 3) / 3  +  0.2 * min(masked, exposed runs, 3) / 3
Routes that break the length tolerance, the bend radius, or leave the box score 0.

Everything is deterministic for a fixed seed. Illustrative planning aid only; it does not model a real radar.
"""
import json
import math
import random
from pathlib import Path

import numpy as np

from . import dem_io, geo, mission, synthetic, viewshed

WEIGHTS = {"exposed_closeness": 0.5, "masked_runs": 0.3, "alternation": 0.2}
TARGET_EXPOSED_FRACTION = 0.45
AIRCRAFT_FILE = Path(__file__).resolve().parent.parent / "aircraft_constraints.json"


def load_aircraft(aircraft_id, path=None):
    data = json.loads(Path(path or AIRCRAFT_FILE).read_text())["aircraft"]
    if aircraft_id not in data:
        raise KeyError("Unknown aircraft %r; known: %s" % (aircraft_id, ", ".join(sorted(data))))
    return dict(data[aircraft_id], aircraft_id=aircraft_id)


# ------------------------------------------------------------------------------------------------ small helpers
def box_blur(a, w):
    """Mean over a (2w+1)^2 window with edge replication (integral image)."""
    if w < 1:
        return a.copy()
    p = np.pad(a, w, mode="edge")
    c = np.cumsum(np.cumsum(p, axis=0), axis=1)
    c = np.pad(c, ((1, 0), (1, 0)))
    k = 2 * w + 1
    s = c[k:, k:] - c[:-k, k:] - c[k:, :-k] + c[:-k, :-k]
    return s / (k * k)


def local_max_mask(a, w):
    out = a.copy()
    for dy in range(-w, w + 1):
        for dx in range(-w, w + 1):
            sh = np.full_like(a, -np.inf)
            ys, yd = (slice(max(dy, 0), a.shape[0] + min(dy, 0)), slice(max(-dy, 0), a.shape[0] + min(-dy, 0)))
            xs, xd = (slice(max(dx, 0), a.shape[1] + min(dx, 0)), slice(max(-dx, 0), a.shape[1] + min(-dx, 0)))
            sh[yd, xd] = a[ys, xs]
            out = np.maximum(out, sh)
    return a >= out


def polyline_length(pts):
    return float(np.sum(np.hypot(*np.diff(pts, axis=0).T)))


def min_bend_radius(pts, span_m):
    """Smallest circumradius over triples of route points `span_m` apart (inf for a straight line)."""
    pts = np.asarray(pts, float)
    seg = np.hypot(*np.diff(pts, axis=0).T)
    step = float(seg.mean())
    w = max(1, int(round(span_m / step)))
    if len(pts) < 2 * w + 1:
        return math.inf
    a, b, c = pts[:-2 * w], pts[w:-w], pts[2 * w:]
    la, lb, lc = (np.hypot(*(b - a).T), np.hypot(*(c - b).T), np.hypot(*(c - a).T))
    area2 = np.abs((b[:, 0] - a[:, 0]) * (c[:, 1] - a[:, 1]) - (b[:, 1] - a[:, 1]) * (c[:, 0] - a[:, 0]))
    with np.errstate(divide="ignore", invalid="ignore"):
        r = la * lb * lc / (2.0 * area2)
    r = np.where(area2 < 1e-9, np.inf, r)
    return float(r.min())


def runs(mask):
    """(start, length) of each contiguous True run."""
    out, start = [], None
    for i, v in enumerate(mask):
        if v and start is None:
            start = i
        if not v and start is not None:
            out.append((start, i - start))
            start = None
    if start is not None:
        out.append((start, len(mask) - start))
    return out


# ------------------------------------------------------------------------------------------------ candidates
def propose_radar_sites(grid, route_len, n_sites, margin_m):
    cell = grid.cell
    w = max(2, int(round(max(3 * cell, 0.06 * route_len) / cell)))
    z = grid.z
    lm = local_max_mask(z, w)
    jj, ii = np.nonzero(lm)
    xs = grid.x0 + ii * cell
    ys = grid.y0 + jj * cell
    ok = (xs > grid.x0 + margin_m) & (xs < grid.x0 + (grid.nx - 1) * cell - margin_m) & \
         (ys > grid.y0 + margin_m) & (ys < grid.y0 + (grid.ny - 1) * cell - margin_m)
    cand = sorted(zip(z[jj[ok], ii[ok]], xs[ok], ys[ok]), key=lambda t: (-t[0], t[1], t[2]))
    chosen = []
    spacing = 2.0 * w * cell
    for h, x, y in cand:
        if all(math.hypot(x - cx, y - cy) >= spacing for _, cx, cy in chosen):
            chosen.append((h, x, y))
        if len(chosen) >= n_sites:
            break
    return [(x, y) for _, x, y in chosen]


def walk_route(grid, valley, start, heading, length, step, r_min, margin_m):
    """Constant-curvature lookahead walk that prefers low ground; curvature is limited to 1 / (1.05 r_min)."""
    kmax = 1.0 / (1.05 * max(r_min, 4.0 * step))
    kappas = np.linspace(-kmax, kmax, 9)
    look = max(4.0 * step, min(0.5 * math.pi * max(r_min, 4 * step), length / 5.0))
    nl = max(3, int(round(look / step)))
    sl = np.linspace(0.0, look, nl + 1)[1:]
    n_steps = int(round(length / step))
    x, y, th = start[0], start[1], heading
    pts = [(x, y)]
    xmin, xmax = grid.x0 + margin_m, grid.x0 + (grid.nx - 1) * grid.cell - margin_m
    ymin, ymax = grid.y0 + margin_m, grid.y0 + (grid.ny - 1) * grid.cell - margin_m
    scale = float(np.ptp(valley.z)) + 1.0
    for _ in range(n_steps):
        best, bk = math.inf, 0.0
        for k in kappas:
            if abs(k) < 1e-12:
                ax, ay = x + sl * math.cos(th), y + sl * math.sin(th)
            else:
                ax = x + (np.sin(th + k * sl) - math.sin(th)) / k
                ay = y - (np.cos(th + k * sl) - math.cos(th)) / k
            if ax.min() < xmin or ax.max() > xmax or ay.min() < ymin or ay.max() > ymax:
                continue
            cost = float(valley.sample(ax, ay).mean()) + 0.02 * scale * abs(k) / kmax
            if cost < best:
                best, bk = cost, float(k)
        if not math.isfinite(best):
            return None                                  # boxed in
        if abs(bk) < 1e-12:
            x, y = x + step * math.cos(th), y + step * math.sin(th)
        else:
            x, y = x + (math.sin(th + bk * step) - math.sin(th)) / bk, y - (math.cos(th + bk * step) - math.cos(th)) / bk
        th += bk * step
        pts.append((x, y))
    return np.array(pts)


def propose_routes(grid, length, step, r_min, n_routes, seed, margin_m, valley_scale_m):
    rng = random.Random(seed)
    w = max(1, int(round(valley_scale_m / grid.cell)))
    valley_z = grid.z - box_blur(grid.z, w)
    valley = viewshed.GroundGrid(grid.x0, grid.y0, grid.cell, valley_z)
    thr = np.percentile(valley_z, 12)
    jj, ii = np.nonzero(valley_z <= thr)
    cells = [(grid.x0 + i * grid.cell, grid.y0 + j * grid.cell) for j, i in zip(jj, ii)]
    cells = [c for c in cells if grid.x0 + margin_m < c[0] < grid.x0 + (grid.nx - 1) * grid.cell - margin_m
             and grid.y0 + margin_m < c[1] < grid.y0 + (grid.ny - 1) * grid.cell - margin_m]
    rng.shuffle(cells)
    routes = []
    for start in cells:
        if len(routes) >= n_routes:
            break
        heading = rng.uniform(0, 2 * math.pi)
        # try the dominant direction and its reverse so routes are not all one-way
        r = walk_route(grid, valley, start, heading, length, step, r_min, margin_m)
        if r is not None:
            routes.append(r)
    return routes


# ------------------------------------------------------------------------------------------------ scoring
def score_pair(grid, radar_xy, antenna_h, route, ac, r_eff, max_range=None):
    step = float(ac["route_step_m"])
    ground_r = float(grid.sample(*radar_xy))
    antenna_abs = ground_r + antenna_h
    g = grid.sample(route[:, 0], route[:, 1])
    m, d = viewshed.horizon_slope(grid, radar_xy, antenna_abs, route[:, 0], route[:, 1], r_eff=r_eff)
    floor = viewshed.floor_abs_from_slope(m, d, g, antenna_abs, r_eff=r_eff, clamp_to_ground=True)
    alt = g + float(ac["fly_agl_m"])
    exposed = alt >= floor
    if max_range:
        exposed = exposed & (d <= max_range)
    length = polyline_length(route)
    min_run = max(3, int(round(0.04 * length / step)))
    masked_runs = [r for r in runs(~exposed) if r[1] >= min_run]
    exposed_runs = [r for r in runs(exposed) if r[1] >= min_run]
    frac = float(exposed.mean())
    r_min = float(ac["min_bend_radius_m"])
    span = max(0.25 * r_min, 3.0 * step)
    radius = min_bend_radius(route, span)
    tol = float(ac.get("route_length_tolerance", 0.1))
    checks = {
        "length_ok": abs(length - ac["route_length_m"]) <= tol * ac["route_length_m"],
        "bend_ok": radius >= 0.95 * max(r_min, 0.0),
    }
    s_exp = max(0.0, 1.0 - abs(frac - TARGET_EXPOSED_FRACTION) / TARGET_EXPOSED_FRACTION)
    s_runs = min(len(masked_runs), 3) / 3.0
    s_alt = min(len(masked_runs), len(exposed_runs), 3) / 3.0
    score = (WEIGHTS["exposed_closeness"] * s_exp + WEIGHTS["masked_runs"] * s_runs + WEIGHTS["alternation"] * s_alt)
    if not all(checks.values()):
        score = 0.0
    return {
        "score": round(score, 4), "exposed_fraction": round(frac, 4), "masked_runs": len(masked_runs),
        "exposed_runs": len(exposed_runs),
        "masked_run_lengths_m": [round(r[1] * step, 1) for r in masked_runs],
        "route_length_m": round(length, 1), "min_bend_radius_m": None if math.isinf(radius) else round(radius, 1),
        "checks": checks, "components": {"exposed_closeness": round(s_exp, 3), "masked_runs": round(s_runs, 3),
                                         "alternation": round(s_alt, 3)},
    }


def rank_candidates(grid, ac, frame, r_eff, seed=1, n_routes=60, n_radars=20, top_k=5, max_range=None):
    """Return the top_k (radar, route) candidates as dicts (see score_pair for metrics)."""
    L = float(ac["route_length_m"])
    step = float(ac["route_step_m"])
    margin = max(2.0 * grid.cell, 0.02 * L)
    routes = propose_routes(grid, L, step, float(ac["min_bend_radius_m"]), n_routes, seed, margin,
                            valley_scale_m=max(8.0 * grid.cell, 0.12 * L))
    sites = propose_radar_sites(grid, L, n_radars, margin)
    lo, hi = ac["radar_standoff_m"]
    scored = []
    for ri, route in enumerate(routes):
        mid = route[len(route) // 2]
        for si, site in enumerate(sites):
            dist = math.hypot(site[0] - mid[0], site[1] - mid[1])
            if not (lo <= dist <= hi):
                continue
            res = score_pair(grid, site, float(ac.get("antenna_height_m", 12.0)), route, ac, r_eff, max_range)
            res.update(route_index=ri, site_index=si, standoff_m=round(dist, 1), _route=route, _site=site)
            scored.append(res)
    scored.sort(key=lambda r: (-r["score"], r["route_index"], r["site_index"]))
    picked = []
    for r in scored:
        if r["score"] <= 0:
            break
        mid = r["_route"][len(r["_route"]) // 2]
        if all(math.hypot(mid[0] - p["_route"][len(p["_route"]) // 2][0], mid[1] - p["_route"][len(p["_route"]) // 2][1]) > 0.25 * L
               or math.hypot(r["_site"][0] - p["_site"][0], r["_site"][1] - p["_site"][1]) > 0.25 * L for p in picked):
            picked.append(r)
        if len(picked) >= top_k:
            break
    out = []
    for rank, r in enumerate(picked, 1):
        lat, lon, _ = frame.enu_to_llh(r["_site"][0], r["_site"][1], 0.0)
        rl = frame.enu_to_llh(r["_route"][:, 0], r["_route"][:, 1], 0.0)
        sub = slice(None, None, max(1, len(r["_route"]) // 40))
        item = {k: v for k, v in r.items() if not k.startswith("_")}
        item.update(rank=rank, radar_lat=round(float(lat), 6), radar_lon=round(float(lon), 6),
                    radar_enu_m=[round(float(r["_site"][0]), 1), round(float(r["_site"][1]), 1)],
                    route_lonlat=[[round(float(a), 6), round(float(b), 6)] for b, a in zip(rl[0][sub], rl[1][sub])])
        out.append(item)
    return {"candidates_considered": len(scored), "routes_proposed": len(routes), "radar_sites_proposed": len(sites),
            "top": out}


# ------------------------------------------------------------------------------------------------ CLI glue
def add_cli_args(p):
    p.add_argument("--aircraft", required=True)
    p.add_argument("--constraints", help="aircraft_constraints.json override")
    g = p.add_mutually_exclusive_group(required=True)
    g.add_argument("--dem", help="FOBHGT1 or GeoTIFF terrain raster")
    g.add_argument("--synthetic", choices=sorted(synthetic.KINDS))
    p.add_argument("--center-lat", type=float)
    p.add_argument("--center-lon", type=float)
    p.add_argument("--size", type=float, help="search square side in metres (default: 1.2 x the route length x 2.5)")
    p.add_argument("--cell", type=float, help="search cell (default from the aircraft constraints)")
    p.add_argument("--routes", type=int, default=60)
    p.add_argument("--radars", type=int, default=20)
    p.add_argument("--top", type=int, default=5)
    p.add_argument("--seed", type=int, default=1)


def run_cli(a):
    ac = load_aircraft(a.aircraft, a.constraints)
    cell = a.cell or float(ac["search_cell_m"])
    size = a.size or float(ac.get("recommended_box_m", 2.5 * ac["route_length_m"]))
    r_eff = geo.effective_radius()
    if a.synthetic:
        terr = synthetic.make(a.synthetic)
        dem, frame = synthetic.make_dem(terr, cell, size * 1.25)
        label = synthetic.SYNTHETIC_LABEL
    else:
        if a.center_lat is None or a.center_lon is None:
            raise SystemExit("--center-lat and --center-lon are required with --dem")
        spec = {"kind": "geotiff" if str(a.dem).lower().endswith((".tif", ".tiff")) else "fobhgt1", "path": a.dem}
        dem, _, _, _ = dem_io.load(spec)
        h0 = float(dem.sample(a.center_lon, a.center_lat))
        frame = geo.EnuFrame(a.center_lat, a.center_lon, round(h0, 2))
        label = "Candidate scores for a generic fictional radar; illustrative planning aid."
    half = size / 2.0
    grid = mission._work_grid(dem, frame, (-half, -half, half, half), cell, geo.EARTH_RADIUS_M)
    res = rank_candidates(grid, ac, frame, r_eff, a.seed, a.routes, a.radars, a.top)
    res.update(label=label, aircraft=a.aircraft,
               constraints={k: ac[k] for k in ("route_length_m", "min_bend_radius_m", "fly_agl_m", "radar_standoff_m")},
               search={"size_m": size, "cell_m": cell, "seed": a.seed},
               note="fly_agl_m and radar_standoff_m are ASSUMED placeholders (aircraft_constraints.json)")
    return res
