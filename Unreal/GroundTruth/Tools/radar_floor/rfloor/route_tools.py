"""Evaluate a hand-chosen (or scorer-proposed) route against a terrain raster and a radar: resampling, an illustrative
terrain-hug flight altitude, floor, margin, exposed and masked runs, tightest bend, grade and wall clearance.

All lengths in metres in the ENU frame of the ground grid. ILLUSTRATIVE: the flight altitude is an assumed terrain-hug
profile, not the flight model. `agl_m` is an assumption owned by gt-flight.
"""
import math

import numpy as np

from . import geo, scoring, viewshed


def resample(route, step):
    """Resample a polyline at equal arc length `step` (last point kept)."""
    route = np.asarray(route, float)
    seg = np.hypot(*np.diff(route, axis=0).T)
    s = np.concatenate([[0.0], np.cumsum(seg)])
    n = max(2, int(math.floor(s[-1] / step)) + 1)
    t = np.arange(n) * step
    if t[-1] < s[-1] - 0.02 * step:                 # a remainder under 2 percent of a step is dropped (no duplicate end point)
        t = np.append(t, s[-1])
    return np.stack([np.interp(t, s, route[:, 0]), np.interp(t, s, route[:, 1])], axis=1), t


def _moving(a, w, fn):
    pad = np.pad(a, w, mode="edge")
    return np.array([fn(pad[i:i + 2 * w + 1]) for i in range(len(a))])


def flight_altitude(ground, step, agl_m, window_m=100.0):
    """Illustrative terrain-hug altitude: AGL above the highest ground within +-window, then smoothed."""
    w = max(1, int(round(window_m / step)))
    hi = _moving(ground, w, np.max) + agl_m
    return _moving(hi, w, np.mean)


def lateral_clearance(grid, route, lateral_m, n_ring=16):
    """Highest terrain within `lateral_m` of each route point (ring plus centre)."""
    ang = np.linspace(0, 2 * math.pi, n_ring, endpoint=False)
    best = grid.sample(route[:, 0], route[:, 1])
    for r in (0.5 * lateral_m, lateral_m):
        for a in ang:
            best = np.maximum(best, grid.sample(route[:, 0] + r * math.cos(a), route[:, 1] + r * math.sin(a)))
    return best


def profile(grid, route, radar_xy, antenna_h, agl_m, r_eff=geo.EARTH_RADIUS_M, step=10.0, lateral_m=40.0,
            span_m=50.0):
    pts, s = resample(route, step)
    ground = grid.sample(pts[:, 0], pts[:, 1])
    alt = flight_altitude(ground, step, agl_m)
    ant = float(grid.sample(*radar_xy)) + antenna_h
    m, d = viewshed.horizon_slope(grid, radar_xy, ant, pts[:, 0], pts[:, 1], r_eff=r_eff)
    floor = viewshed.floor_abs_from_slope(m, d, ground, ant, r_eff=r_eff)
    margin = alt - floor
    exposed = margin >= 0
    min_run = max(3, int(round(0.04 * s[-1] / step)))
    mr = [r for r in scoring.runs(~exposed) if r[1] >= min_run]
    er = [r for r in scoring.runs(exposed) if r[1] >= min_run]
    wall = lateral_clearance(grid, pts, lateral_m)
    return {
        "points": pts, "s": s, "ground": ground, "alt": alt, "floor": floor, "margin": margin, "exposed": exposed,
        "wall_max": wall, "wall_clearance": alt - wall,
        "length_m": float(s[-1]), "exposed_fraction": float(exposed.mean()),
        "masked_runs": [(int(a) * step, int(b) * step) for a, b in mr],
        "exposed_runs": [(int(a) * step, int(b) * step) for a, b in er],
        "min_bend_radius_m": scoring.min_bend_radius(pts, span_m),
        "max_grade": float(np.max(np.abs(np.diff(alt) / np.diff(s)))),
        "min_wall_clearance_m": float(np.min(alt - wall)),
        "distance_to_radar_m": d,
    }


def ascii_profile(p, rows=14, cols=100):
    """Plain-text profile: terrain (T), floor (F), flight altitude (A); lowercase marks where the aircraft is exposed."""
    s = p["s"]
    idx = np.linspace(0, len(s) - 1, cols).astype(int)
    lo = min(p["ground"].min(), p["alt"].min())
    hi = max(p["floor"][idx].max(), p["alt"].max(), p["ground"].max())
    hi = min(hi, lo + 3 * (p["alt"].max() - lo + 20))
    grid = [[" "] * cols for _ in range(rows)]
    def put(v, ch, c):
        r = rows - 1 - int(round((min(max(v, lo), hi) - lo) / (hi - lo) * (rows - 1)))
        grid[r][c] = ch
    for c, i in enumerate(idx):
        put(p["ground"][i], "T", c)
        put(p["floor"][i], "F", c)
        put(p["alt"][i], "A" if not p["exposed"][i] else "a", c)
    out = ["%7.0f m |" % (hi - r * (hi - lo) / (rows - 1)) + "".join(row) for r, row in enumerate(grid)]
    out.append("          0 m" + " " * (cols - 20) + "%.0f m" % s[-1])
    return "\n".join(out)
