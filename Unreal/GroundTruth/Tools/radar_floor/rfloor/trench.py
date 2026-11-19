"""Trench metrics and automatic corridor centrelines (numpy and stdlib only).

Question answered: does this terrain contain a corridor that FEELS like a canyon or trench run for a given aircraft, with
walls close on both sides, bends that matter and a route down a corridor rather than a lap?

All lengths in metres in the ENU frame of a `viewshed.GroundGrid`. Everything is ILLUSTRATIVE design analysis of terrain
data; it models no real aircraft or radar. The flight altitude is an assumed terrain-hug height `agl_m` above the ground
under the centreline, smoothed (mean over `alt_window_m`), not the flight model.

Metric definitions (per station along a centreline, stations every 10 m)
------------------------------------------------------------------------
corridor width      From the centreline, walk left and right (perpendicular to the local heading, every 5 m up to
                    `reach_m`, default 1500 m). The half width on a side is the distance to the first terrain point at or
                    above the flight altitude. Reported: left, right, total = left + right. A side with no such terrain
                    within reach is OPEN (half width = reach, flagged).
wall height         On each side, the highest terrain above the flight altitude within 150 m beyond the wall foot (the first
                    point at or above altitude): `max(ground - altitude)` over [foot, foot + 150 m]. 0 for an open side.
                    A fixed 150 m window under-reads big valleys whose cliffs stand back behind a talus apron (Yosemite,
                    Zion), so a SCALED window (`wallx`: the band's upper width, 150 / 400 / 1200 m) is reported next to it.
enclosure ratio     Mean of the two wall heights divided by the total width (a 200 m wall over a 200 m wide corridor reads 1).
forward blockage    A fan of 9 rays across 60 degrees ahead (heading +-30 degrees, every 7.5 degrees), 500 m long, sampled
                    every 10 m, level at the flight altitude of the station. Blockage = share of rays that meet terrain at
                    or above that altitude before 500 m (0 = open, 1 = every ray blocked). Walls fill the side rays of any
                    narrow corridor, so a straight canyon already reads high; BENDS show in `ahead_clear_m`, the free
                    distance along the heading ray itself (500 m = a straight run, small = a wall ahead).
bend radius         Circumradius of centreline points `span_m` (default 50 m) apart; reported per station (inf = straight).
in band             A station is in band when total width is inside the aircraft's [lo, hi], both walls are at least the
                    aircraft's minimum wall height, and neither side is open. Corridor length = the longest run of in-band
                    stations (gaps of up to 3 stations, 30 m, are bridged).
True corridor       In-band run at least `required_length_m` long AND tightest bend within it at least the aircraft's
                    minimum bend radius (95 percent slack). "Partial" = longest in-band run is at least half of the
                    required length. Otherwise none.

Centreline finders
------------------
flow_lines: priority-flood D8 flow routing on the raster with sea cells and the border as outlets, flow accumulation, and
longest-first tracing of the stream network (streams are valley floors). Water bodies are flat sea-level patches, so the
fjord/ocean itself gets no flow line (assess a given centreline there). Deterministic.
"""
import heapq
import math

import numpy as np

from . import geo, route_tools, scoring, viewshed

STATION_M = 10.0
SCAN_STEP_M = 5.0
WALL_WINDOW_M = 150.0
FAN_DEG = (-30.0, -22.5, -15.0, -7.5, 0.0, 7.5, 15.0, 22.5, 30.0)
FAN_LENGTH_M = 500.0
GAP_BRIDGE_STATIONS = 3


# ------------------------------------------------------------------------------------------------ geometry helpers
def smooth_line(pts, sigma_m, step=STATION_M):
    """Gaussian smoothing of a polyline resampled at `step` (ends kept by edge padding)."""
    pts, _ = route_tools.resample(pts, step)
    w = max(1, int(round(3 * sigma_m / step)))
    k = np.exp(-0.5 * (np.arange(-w, w + 1) * step / sigma_m) ** 2)
    k /= k.sum()
    out = np.stack([np.convolve(np.pad(pts[:, i], w, mode="edge"), k, mode="valid") for i in (0, 1)], axis=1)
    out[0], out[-1] = pts[0], pts[-1]
    return route_tools.resample(out, step)[0]


def headings(pts):
    """Unit tangents (central differences over +-2 stations)."""
    n = len(pts)
    a = pts[np.minimum(np.arange(n) + 2, n - 1)] - pts[np.maximum(np.arange(n) - 2, 0)]
    return a / np.maximum(np.hypot(a[:, 0], a[:, 1]), 1e-9)[:, None]


def local_radius(pts, span_m=50.0, step=STATION_M):
    """Circumradius at each station from points span_m before and after (inf where straight, nan within span of the ends)."""
    w = max(1, int(round(span_m / step)))
    n = len(pts)
    out = np.full(n, np.nan)
    if n < 2 * w + 1:
        return out
    a, b, c = pts[:-2 * w], pts[w:-w], pts[2 * w:]
    la, lb, lc = (np.hypot(*(b - a).T), np.hypot(*(c - b).T), np.hypot(*(c - a).T))
    area2 = np.abs((b[:, 0] - a[:, 0]) * (c[:, 1] - a[:, 1]) - (b[:, 1] - a[:, 1]) * (c[:, 0] - a[:, 0]))
    with np.errstate(divide="ignore", invalid="ignore"):
        r = la * lb * lc / (2.0 * area2)
    out[w:n - w] = np.where(area2 < 1e-9, np.inf, r)
    return out


def runs_bridged(flags, gap=GAP_BRIDGE_STATIONS):
    """(start, length) of True runs, bridging False gaps of up to `gap` stations between True runs."""
    flags = np.asarray(flags, bool).copy()
    rs = scoring.runs(~flags)
    for a, b in rs:
        if b <= gap and a > 0 and a + b < len(flags):
            flags[a:a + b] = True
    return scoring.runs(flags)


# ------------------------------------------------------------------------------------------------ metrics
def corridor_metrics(grid, line, agl_m, reach_m=1500.0, alt_window_m=60.0, smooth_sigma_m=0.0, span_m=50.0,
                     scaled_wall_window_m=None, station_m=STATION_M, scan_step_m=SCAN_STEP_M):
    """Per-station trench metrics along `line` (ENU polyline) at `agl_m` above the local ground. Returns a dict of arrays."""
    pts = route_tools.resample(line, station_m)[0] if smooth_sigma_m <= 0 else smooth_line(line, smooth_sigma_m, station_m)
    n = len(pts)
    ground = grid.sample(pts[:, 0], pts[:, 1])
    w = max(1, int(round(alt_window_m / station_m)))
    alt = route_tools._moving(ground, w, np.mean) + agl_m
    alt = np.maximum(alt, ground + 0.5 * agl_m)          # never closer to the ground than half the assumed height
    t = headings(pts)
    nl = np.stack([-t[:, 1], t[:, 0]], axis=1)             # left normal
    K = int(round(reach_m / scan_step_m))
    d = (np.arange(1, K + 1) * scan_step_m)[None, :]
    wwin = int(round(WALL_WINDOW_M / scan_step_m))
    side = {}
    for name, sgn in (("left", 1.0), ("right", -1.0)):
        g = grid.sample(pts[:, 0, None] + sgn * nl[:, 0, None] * d, pts[:, 1, None] + sgn * nl[:, 1, None] * d)
        exc = g - alt[:, None]
        hit = exc >= 0.0
        first = np.where(hit.any(axis=1), hit.argmax(axis=1), K)
        open_ = ~hit.any(axis=1)
        half = np.where(open_, reach_m, (first + 1) * scan_step_m)
        wall = np.zeros(n)
        wall300 = np.zeros(n)
        wallx = np.zeros(n)
        xwin = int(round((scaled_wall_window_m or WALL_WINDOW_M) / scan_step_m))
        for i in range(n):
            if not open_[i]:
                wall[i] = float(exc[i, first[i]:first[i] + wwin].max())
                wall300[i] = float(exc[i, first[i]:first[i] + 2 * wwin].max())
                wallx[i] = float(exc[i, first[i]:first[i] + xwin].max())
        side[name] = (half, wall, open_, wall300, wallx)
    width = side["left"][0] + side["right"][0]
    wall_l, wall_r = side["left"][1], side["right"][1]
    enclosure = (wall_l + wall_r) / 2.0 / np.maximum(width, 1.0)
    # forward blockage
    ang = np.radians(np.asarray(FAN_DEG))
    hd = np.arctan2(t[:, 1], t[:, 0])
    ds = np.arange(STATION_M, FAN_LENGTH_M + 1e-6, STATION_M)
    blocked = np.zeros(n)
    ahead = np.full(n, FAN_LENGTH_M)
    for a in ang:
        dirx, diry = np.cos(hd + a), np.sin(hd + a)
        g = grid.sample(pts[:, 0, None] + dirx[:, None] * ds[None, :], pts[:, 1, None] + diry[:, None] * ds[None, :])
        hit = g >= alt[:, None]
        blocked += hit.any(axis=1)
        if abs(a) < 1e-9:
            ahead = np.where(hit.any(axis=1), ds[hit.argmax(axis=1)], FAN_LENGTH_M)
    blocked /= len(ang)
    return {
        "pts": pts, "s": np.arange(n) * station_m, "ground": ground, "alt": alt, "width": width,
        "width_left": side["left"][0], "width_right": side["right"][0], "wall_left": wall_l, "wall_right": wall_r,
        "open_left": side["left"][2], "open_right": side["right"][2], "enclosure": enclosure,
        "wall300_left": side["left"][3], "wall300_right": side["right"][3],
        "wallx_left": side["left"][4], "wallx_right": side["right"][4],
        "forward_blockage": blocked, "ahead_clear_m": ahead, "radius": local_radius(pts, span_m, station_m),
    }


def band_flags(m, band):
    lo, hi = band["width_m"]
    wm = band["wall_min_m"]
    key = band.get("wall_key", "wall")                 # "wall" = 150 m window, "wall300" = 300 m window (sensitivity)
    return ((m["width"] >= lo) & (m["width"] <= hi) & (np.minimum(m[key + "_left"], m[key + "_right"]) >= wm)
            & ~m["open_left"] & ~m["open_right"])


def _stats(a):
    a = a[np.isfinite(a)]
    if a.size == 0:
        return {"median": None, "p10": None, "min": None}
    return {"median": round(float(np.median(a)), 1), "p10": round(float(np.percentile(a, 10)), 1), "min": round(float(a.min()), 1)}


def summarize(m, sl=slice(None), band=None):
    """Summary of a station range: width/wall/enclosure/blockage/bend statistics (rounded for reports)."""
    g = lambda k: m[k][sl]
    r = g("radius")
    finite = r[np.isfinite(r)]
    out = {
        "stations": int(len(g("width"))), "length_m": float((len(g("width")) - 1) * STATION_M),
        "width_left_m": _stats(g("width_left")), "width_right_m": _stats(g("width_right")), "width_total_m": _stats(g("width")),
        "wall_height_left_m": _stats(g("wall_left")), "wall_height_right_m": _stats(g("wall_right")),
        "wall_height_300m_window_min_side_m": _stats(np.minimum(g("wall300_left"), g("wall300_right"))),
        "enclosure_ratio": {"median": round(float(np.median(g("enclosure"))), 2), "p10": round(float(np.percentile(g("enclosure"), 10)), 2)},
        "forward_blockage": {"median": round(float(np.median(g("forward_blockage"))), 2), "p90": round(float(np.percentile(g("forward_blockage"), 90)), 2)},
        "ahead_clear_m": {"median": round(float(np.median(g("ahead_clear_m"))), 0), "p10": round(float(np.percentile(g("ahead_clear_m"), 10)), 0)},
        "tightest_bend_radius_m": None if finite.size == 0 else round(float(finite.min()), 1),
        "bend_radius_p10_m": None if finite.size == 0 else round(float(np.percentile(finite, 10)), 1),
        "open_side_share": round(float(np.mean(g("open_left") | g("open_right"))), 2),
    }
    out["wall_height_scaled_window_min_side_m"] = _stats(np.minimum(g("wallx_left"), g("wallx_right")))
    if band is not None:
        sub = {k: v[sl] for k, v in m.items() if isinstance(v, np.ndarray)}
        out["in_band_share"] = round(float(np.mean(band_flags(sub, band))), 2)
        key = band.get("wall_key", "wall")
        lo, hi = band["width_m"]
        out["band_criteria_share"] = {
            "width_in_band": round(float(np.mean((sub["width"] >= lo) & (sub["width"] <= hi))), 2),
            "walls_high_enough": round(float(np.mean(np.minimum(sub[key + "_left"], sub[key + "_right"]) >= band["wall_min_m"])), 2),
            "both_sides_closed": round(float(np.mean(~sub["open_left"] & ~sub["open_right"])), 2)}
    return out


def best_in_band(m, band, required_length_m, min_bend_m):
    """Longest in-band run (gaps bridged) and the verdict. Returns (summary dict, slice or None)."""
    flags = band_flags(m, band)
    rs = runs_bridged(flags)
    if not rs:
        return {"verdict": "none", "in_band_run_m": 0.0, "required_length_m": required_length_m}, None
    a, b = max(rs, key=lambda r: r[1])
    sl = slice(a, a + b)
    run_m = (b - 1) * STATION_M
    rad = m["radius"][sl]
    fin = rad[np.isfinite(rad)]
    tight = float(fin.min()) if fin.size else math.inf
    bend_ok = tight >= 0.95 * min_bend_m
    if run_m >= required_length_m and bend_ok:
        verdict = "TRUE corridor"
    elif run_m >= required_length_m:
        verdict = "length ok, bends too tight"
    elif run_m >= 0.5 * required_length_m:
        verdict = "partial"
    else:
        verdict = "none"
    return {"verdict": verdict, "in_band_run_m": round(run_m, 0), "required_length_m": required_length_m,
            "tightest_bend_in_run_m": None if math.isinf(tight) else round(tight, 1), "start_station": int(a), "stations": int(b)}, sl


def centre_line(grid, line, agl_m, sigma_m, iters=3, reach_m=1500.0):
    """Move a centreline towards the middle between its walls: each pass shifts every station sideways by half the
    difference of the left and right half widths (limited to a quarter of the corridor width), then re-smooths.
    Turns a river line that hugs one side of a wide valley into the valley's medial line. Deterministic."""
    pts = smooth_line(line, sigma_m)
    for _ in range(iters):
        m = corridor_metrics(grid, pts, agl_m, reach_m=reach_m)
        p = m["pts"]
        t = headings(p)
        nl = np.stack([-t[:, 1], t[:, 0]], axis=1)
        wl = np.where(m["open_left"], 0.0, m["width_left"])
        wr = np.where(m["open_right"], 0.0, m["width_right"])
        both = ~(m["open_left"] | m["open_right"])
        shift = np.where(both, 0.5 * (wl - wr), 0.0)
        shift = np.clip(shift, -0.25 * m["width"], 0.25 * m["width"])
        w = max(1, int(round(sigma_m / STATION_M)))                  # smooth the shift itself so it cannot add jitter
        shift = np.convolve(np.pad(shift, w, mode="edge"), np.ones(2 * w + 1) / (2 * w + 1), mode="valid")
        pts = smooth_line(p + nl * shift[:, None], sigma_m)
    return pts


# ------------------------------------------------------------------------------------------------ flow lines
_NB = ((-1, -1), (-1, 0), (-1, 1), (0, -1), (0, 1), (1, -1), (1, 0), (1, 1))


def flow_routing(z, outlet, eps=1e-3):
    """Priority-flood D8 routing. z [rows, cols]; outlet bool mask (sea cells); the border is also an outlet.
    Returns (receiver flat index or -1, pop order list). Depressions are filled with a tiny gradient (eps per cell)."""
    rows, cols = z.shape
    W = cols + 2
    zp = np.full((rows + 2, W), np.inf)
    zp[1:-1, 1:-1] = z
    zf = zp.ravel().copy()
    visited = np.ones((rows + 2, W), bool)
    visited[1:-1, 1:-1] = False
    outlet_p = np.zeros((rows + 2, W), bool)
    outlet_p[1:-1, 1:-1] = outlet
    outlet_p[1, :] = outlet_p[-2, :] = True
    outlet_p[:, 1] = outlet_p[:, -2] = True
    outlet_p[0, :] = outlet_p[-1, :] = outlet_p[:, 0] = outlet_p[:, -1] = False
    visited = visited.ravel()
    recv = np.full(zf.shape, -1, dtype=np.int64)
    heap = []
    oi = np.flatnonzero(outlet_p.ravel())
    for i in oi:
        visited[i] = True
        heap.append((zf[i], int(i)))
    heapq.heapify(heap)
    offs = [dy * W + dx for dy, dx in _NB]
    order = []
    pop, push = heapq.heappop, heapq.heappush
    while heap:
        zc, i = pop(heap)
        order.append(i)
        for o in offs:
            j = i + o
            if not visited[j]:
                visited[j] = True
                recv[j] = i
                zj = zf[j]
                push(heap, (zj if zj > zc else zc + eps, j))
    return recv, order, W


def stream_paths(z, outlet, cell_m, min_acc_cells=300, min_len_m=300.0, eps=1e-3):
    """Longest-first stream paths as lists of (row, col) cells. Deterministic."""
    rows, cols = z.shape
    recv, order, W = flow_routing(z, outlet, eps)
    n = recv.size
    acc = np.ones(n)
    for i in reversed(order):
        r = recv[i]
        if r >= 0:
            acc[r] += acc[i]
    stream = np.zeros(n, bool)
    stream[order] = acc[order] >= min_acc_cells
    inflow = np.zeros(n, int)
    for i in order:
        r = recv[i]
        if r >= 0 and stream[i] and stream[r]:
            inflow[r] += 1
    down = np.zeros(n)
    for i in order:                                       # downstream cells first
        r = recv[i]
        if r >= 0:
            down[i] = down[r] + cell_m * (1.4142 if abs(i - r) not in (1, W) else 1.0)
    heads = [i for i in order if stream[i] and inflow[i] == 0]
    heads.sort(key=lambda i: (-down[i], i))
    marked = np.zeros(n, bool)
    paths = []
    for h in heads:
        path = []
        i = h
        while i >= 0 and stream[i] and not marked[i]:
            marked[i] = True
            path.append(i)
            i = recv[i]
        if i >= 0 and stream[i]:
            path.append(i)                                 # include the junction cell
        if len(path) * cell_m >= min_len_m:
            paths.append([(p // W - 1, p % W - 1) for p in path])
    return paths, acc.reshape(rows + 2, W)[1:-1, 1:-1]


def sea_mask(z, tol=1.0):
    """Sea cells: within `tol` of the most common level among the lowest 20 percent of cells, if that level holds at least
    2 percent of the raster (otherwise an empty mask: no sea in this raster). Returns (mask, level or None)."""
    low = z[z <= np.percentile(z, 20)]
    vals, counts = np.unique(np.round(low, 0), return_counts=True)
    lvl = float(vals[counts.argmax()])
    mask = np.abs(z - lvl) <= tol
    if mask.mean() < 0.02:
        return np.zeros(z.shape, bool), None
    return mask, lvl
