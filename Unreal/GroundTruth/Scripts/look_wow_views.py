#!/usr/bin/env python3
"""Ground Truth WS7 (gt-look): choose the WOW REVIEW hero views from the held terrain rasters (Docs/GroundTruth/LOOK.md s.8).

Offline, no Unreal, no network, no token. Reads the Cesium World Terrain rasters we already hold (FOBHGT1, WGS84 ellipsoidal
metres) and, per site, picks three camera views from the DATA (no hand-typed positions):

  view 1  low   (default 50 m above ground)  along the valley floor, ridges framing both sides
  view 2  mid   (default 120 m)               the same rule, at least 1.2 km from view 1 or a heading 60 deg apart
  view 3  wide  (default 300 m)               the line with the most visible relief ahead

Scoring per candidate cell and heading (every 15 deg): rays at -30..+30 deg across a 65 deg horizontal lens, sampled every
30 m out to 4 km (only inside the raster box). A view scores when (a) the centre of the frame is open (ground stays below the
eye for at least 700 m), (b) terrain rises above the eye on both sides (min of left and right elevation angles; a coast gets
partial credit from the larger side), (c) the camera sits on a low line (valley depth against the 1.5 km mean) and the
centre ray keeps following low ground, (d) relief towers above the eye ahead. The camera height is the highest ground within
60 m plus the height above ground, so the eye is never inside a hill.

Light: per view, a UTC date and time in 2026 when the sun is 8 to 15 deg high (target 12) and behind or beside the view
(sun bearing 110 to 160 deg off the heading, target 135), from the NOAA solar position equations. Evening preferred on ties.

Milford: views are chosen on the lid-fixed PROPOSAL raster (Content/GroundTruth/Look/..._lidfix_PROPOSAL.fobhgt, sea at
3.71 m) because Google shows the real water; the Cesium World Terrain variant flies the same line and heading but its eye is
lifted to clear the raw raster's 240 m lid (height_cwt_m), and the sheet says so.

  python3 -B Scripts/look_wow_views.py                    # writes Content/GroundTruth/Look/wow_views.json
  python3 -B Scripts/look_wow_views.py --sites milford,bigsur --out /tmp/x.json
"""
import argparse
import datetime as dt
import json
import math
import os
import sys

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
PROJ = os.path.dirname(HERE)
sys.path.insert(0, HERE)
import look_terrain_diag as L  # noqa: E402

RD = os.path.join(PROJ, "Content", "GroundTruthData", "RadarFloor", "real")
LOOKDIR = os.path.join(PROJ, "Content", "GroundTruth", "Look")

# One raster per place (widest sensible box). Duplicates skipped: zion_narrows2 (2 km subset of zion_narrows), hells2 and
# snake (inside or beside the 12 km Hells Canyon box; the Snake mission's river reach is inside it), brightangel_gorge
# (inside the 8 km Bright Angel box).
SITES = [
    ("milford", "Milford Sound, Fiordland NZ", "milford_cwt_8km_10m.fobhgt"),
    ("bigsur", "Big Sur coast, California", "bigsur_cwt_8km_10m.fobhgt"),
    ("napali", "Na Pali coast, Kauai", "napali_cwt_8km_10m.fobhgt"),
    ("zion_main", "Zion Canyon (main), Utah", "zion_main_cwt_4000m_5m.fobhgt"),
    ("zion_narrows", "Zion Narrows and slot canyons, Utah", "zion_narrows_cwt_4000m_5m.fobhgt"),
    ("blackcanyon", "Black Canyon of the Gunnison, Colorado", "blackcanyon_cwt_8000m_10m.fobhgt"),
    ("horseshoe", "Horseshoe Bend, Glen Canyon, Arizona", "horseshoe_cwt_8000m_10m.fobhgt"),
    ("yosemite", "Yosemite Valley, California", "yosemite_cwt_8000m_10m.fobhgt"),
    ("havasu", "Havasu Canyon, Grand Canyon, Arizona", "havasu_cwt_8000m_10m.fobhgt"),
    ("brightangel", "Bright Angel Canyon and gorge, Grand Canyon", "brightangel_cwt_8000m_10m.fobhgt"),
    ("hells", "Hells Canyon, Snake River, Idaho and Oregon", "hellscanyon_cwt_12000m_10m.fobhgt"),
    ("marble", "Marble Canyon, Colorado River, Arizona", "marblecanyon_cwt_12000m_10m.fobhgt"),
    ("waimea", "Waimea Canyon, Kauai", "waimea_cwt_12000m_10m.fobhgt"),
    ("verdon", "Gorges du Verdon, France", "verdon_cwt_6000m_20m.fobhgt"),
    ("corinth", "Corinth Canal, Greece", "corinth_cwt_3000m_20m.fobhgt"),
    ("petra", "Petra, the Siq and Wadi Musa, Jordan", "petra_siq_cwt_6000m_20m.fobhgt"),
    ("rimrock", "Rimrock Lake", "rimrock_cwt_12000m_10m.fobhgt"),
    ("kachess", "Kachess Lake", "kachess_cwt_12000m_10m.fobhgt"),
]
# Reservoir sites (water levels from the rasters, measured by the coordinator 2026-11-09): view 1 on the water; at Rimrock
# view 2 in the upper Tieton river canyon below the dam (the east end of the box); the scorer still picks the spot and heading.
CONSTRAINTS = {
    # lakes: look ALONG the water (a higher weight on following the low line)
    "rimrock": {1: {"hmin": 871.5, "hmax": 876.5, "follow_weight": 40.0}, 2: {"lon_min": -121.125, "hmax": 871.0}},
    "kachess": {1: {"hmin": 668.0, "hmax": 672.5, "follow_weight": 40.0}, 2: {"hmin": 668.0, "hmax": 672.5, "follow_weight": 40.0}},
    # Corinth: the canal is about 25 m wide, near the 20 m cell size; follow the cut (local depth), not the sea corners
    "corinth": {1: {"low": "depth", "follow_weight": 40.0}, 2: {"low": "depth", "follow_weight": 40.0}, 3: {"low": "depth", "follow_weight": 30.0}},
}
MILFORD_FIX = os.path.join(LOOKDIR, "milford_cwt_8km_10m_lidfix_PROPOSAL.fobhgt")

FOV_H = 65.0
RAY_OFFSETS = np.array([-30.0, -20.0, -10.0, 0.0, 10.0, 20.0, 30.0])
HEADINGS = np.arange(0.0, 360.0, 15.0)
STEP_M = 30.0
MAX_RANGE_M = 4000.0


# ----------------------------------------------------------------------------------------------- raster helpers

def box_mean(a, r):
    """Mean over a (2r+1)^2 window, edges by clamping (cumulative sums)."""
    p = np.pad(a, r, mode="edge")
    c = p.cumsum(0).cumsum(1)
    c = np.pad(c, ((1, 0), (1, 0)))
    n = 2 * r + 1
    s = c[n:, n:] - c[:-n, n:] - c[n:, :-n] + c[:-n, :-n]
    return s / (n * n)


def box_max(a, r):
    p = np.pad(a, r, mode="edge")
    out = np.full(a.shape, -np.inf)
    for dy in range(2 * r + 1):
        for dx in range(2 * r + 1):
            out = np.maximum(out, p[dy:dy + a.shape[0], dx:dx + a.shape[1]])
    return out


class Grid:
    def __init__(self, path, target_cell_m=20.0):
        r = L.read_fobhgt(path)
        self.west, self.south, self.east, self.north = r["west"], r["south"], r["east"], r["north"]
        h = r["h"]
        lat0 = 0.5 * (self.south + self.north)
        self.mlat = 111132.954 - 559.822 * math.cos(2 * math.radians(lat0))
        self.mlon = 111412.84 * math.cos(math.radians(lat0))
        cell_x = (self.east - self.west) / (r["cols"] - 1) * self.mlon
        stride = max(1, int(round(target_cell_m / cell_x)))
        self.native_cell_m = cell_x
        self.h = h[::stride, ::stride].copy()
        self.rows, self.cols = self.h.shape
        self.dx = (self.east - self.west) / (r["cols"] - 1) * stride * self.mlon
        self.dy = (self.north - self.south) / (r["rows"] - 1) * stride * self.mlat
        self.width_m = (self.cols - 1) * self.dx
        self.height_m = (self.rows - 1) * self.dy
        self.sha256 = r["sha256"]

    # local metric frame: x east from the west edge, y north from the south edge
    def sample(self, x, y):
        """Bilinear sample; NaN outside the box."""
        c = x / self.dx
        rr = (self.height_m - y) / self.dy
        ok = (c >= 0) & (c <= self.cols - 1) & (rr >= 0) & (rr <= self.rows - 1)
        c = np.clip(c, 0, self.cols - 1.001)
        rr = np.clip(rr, 0, self.rows - 1.001)
        c0 = np.floor(c).astype(int)
        r0 = np.floor(rr).astype(int)
        fc = c - c0
        fr = rr - r0
        h = self.h
        v = (h[r0, c0] * (1 - fc) * (1 - fr) + h[r0, c0 + 1] * fc * (1 - fr) + h[r0 + 1, c0] * (1 - fc) * fr + h[r0 + 1, c0 + 1] * fc * fr)
        return np.where(ok, v, np.nan)

    def to_lonlat(self, x, y):
        return self.west + x / self.mlon, self.south + y / self.mlat


# ----------------------------------------------------------------------------------------------- view scoring

def lowness_field(g, field=None):
    """0 at the box's highest ground, 1 at its lowest (percentile rank): the main valley, river, lake or sea is the low line.
    With `field` (e.g. minus the local valley depth) the rank is of that instead."""
    flat = (g.h if field is None else field).ravel()
    order = np.argsort(flat, kind="stable")
    rank = np.empty(flat.size)
    rank[order] = np.arange(flat.size)
    return 1.0 - (rank / max(1, flat.size - 1)).reshape(g.h.shape)


def score_views(g, agl, wide=False, ground_for_eye=None, constraint=None):
    """Returns a list of dicts (score, x, y, heading, ...) for the top candidates, highest first."""
    depth_r = max(2, int(round(750.0 / g.dx)))
    valley_depth = box_mean(g.h, depth_r) - g.h                 # > 0 on low lines
    eye_r = max(1, int(round(60.0 / g.dx)))
    eye_ground = box_max(g.h if ground_for_eye is None else ground_for_eye, eye_r)
    # candidates: a subsampled lattice, inside the box by 500 m
    step = max(1, int(round(120.0 / g.dx)))
    rr, cc = np.mgrid[0:g.rows:step, 0:g.cols:step]
    rr = rr.ravel()
    cc = cc.ravel()
    x = cc * g.dx
    y = g.height_m - rr * g.dy
    m = min(500.0, 0.12 * min(g.width_m, g.height_m))
    inside = (x > m) & (x < g.width_m - m) & (y > m) & (y < g.height_m - m)
    need = min(1500.0, 0.45 * min(g.width_m, g.height_m))   # metres of our own data ahead (smaller boxes: Corinth)
    rr, cc, x, y = rr[inside], cc[inside], x[inside], y[inside]
    vd = valley_depth[rr, cc]
    cons = constraint or {}
    low = lowness_field(g, -valley_depth if cons.get("low") == "depth" else None)
    fw = cons.get("follow_weight", 14.0)
    lw = low[rr, cc]
    # the camera rides the main low line: the lowest 25% of the box (valley floor, river, lake, sea), 50% for the wide view
    keep = lw >= (0.5 if wide else 0.75)
    if constraint:
        gh = g.h[rr, cc]
        if "hmin" in constraint:
            keep &= gh >= constraint["hmin"]
        if "hmax" in constraint:
            keep &= gh <= constraint["hmax"]
        if "lon_min" in constraint:
            keep &= (g.west + x / g.mlon) >= constraint["lon_min"]
    rr, cc, x, y, vd, lw = rr[keep], cc[keep], x[keep], y[keep], vd[keep], lw[keep]
    eye = eye_ground[rr, cc] + agl
    dists = np.arange(STEP_M * 2, MAX_RANGE_M + 1, STEP_M)    # from 60 m
    results = []
    for hd in HEADINGS:
        angles = []
        open_dist = None
        follow = None
        above = np.full(x.shape, -1e9)
        valid_len = None
        for off in RAY_OFFSETS:
            b = math.radians(hd + off)
            px = x[:, None] + np.sin(b) * dists[None, :]
            py = y[:, None] + np.cos(b) * dists[None, :]
            gz = g.sample(px, py)
            elev = np.degrees(np.arctan2(gz - eye[:, None], dists[None, :]))
            elev = np.where(np.isnan(elev), -90.0, elev)
            angles.append(elev.max(axis=1))
            above = np.maximum(above, np.nanmax(np.where(np.isnan(gz), -1e9, gz), axis=1) - eye)
            if off == 0.0:
                n_in = np.sum(~np.isnan(gz), axis=1)
                valid_len = n_in * STEP_M
                blocked = (gz > eye[:, None] - 10.0)
                first = np.where(blocked.any(axis=1), blocked.argmax(axis=1), len(dists))
                open_dist = np.where(first < len(dists), dists[np.minimum(first, len(dists) - 1)], MAX_RANGE_M)
                n = min(len(dists), int(2000 / STEP_M))
                follow = np.nanmean(box_mean_sample(g, low, px[:, :n], py[:, :n]), axis=1)   # keeps following the low line
        angles = np.array(angles)                                # (7, N)
        left = angles[:2].max(axis=0)                             # -30, -20
        right = angles[-2:].max(axis=0)                           # +20, +30
        frame_min = np.minimum(left, right)
        frame_max = np.maximum(left, right)
        open_ok = np.clip((open_dist - 700.0) / 800.0, 0, 1)
        if not wide:
            s = (1.0 * np.clip(frame_min, -6, 22) + 0.35 * np.clip(frame_max, 0, 30) + 6.0 * open_ok
                 + fw * follow + 6.0 * lw + 0.004 * np.clip(above, 0, 900))
        else:
            s = (0.6 * np.clip(frame_min, -10, 15) + 0.2 * np.clip(frame_max, 0, 20) + 6.0 * open_ok
                 + (fw - 4.0) * follow + 3.0 * lw + 0.008 * np.clip(above, -300, 900) + 0.001 * np.clip(open_dist, 0, 4000))
        s = np.where(valid_len >= need, s, -1e9)
        s = np.where(open_dist >= min(need, 1200.0 if wide else 600.0), s, -1e9)   # never a picture of a wall
        for i in np.argsort(-s)[:40]:
            if s[i] < -1e8:
                break
            results.append({"score": float(s[i]), "x": float(x[i]), "y": float(y[i]), "heading": float(hd),
                            "eye_m": float(eye[i]), "ground_m": float(g.h[rr[i], cc[i]]), "frame_left_deg": float(left[i]),
                            "frame_right_deg": float(right[i]), "open_m": float(open_dist[i]), "valley_depth_m": float(vd[i]),
                            "follow_lowness": float(follow[i]), "relief_above_eye_m": float(above[i])})
    results.sort(key=lambda r: -r["score"])
    return results


def box_mean_sample(g, field, px, py):
    c = np.clip(px / g.dx, 0, g.cols - 1).round().astype(int)
    r = np.clip((g.height_m - py) / g.dy, 0, g.rows - 1).round().astype(int)
    v = field[r, c]
    outside = (px < 0) | (px > g.width_m) | (py < 0) | (py > g.height_m)
    return np.where(outside, np.nan, v)


def pick_distinct(cands, taken, min_sep_m=1200.0, min_turn_deg=60.0):
    for c in cands:
        ok = True
        for t in taken:
            d = math.hypot(c["x"] - t["x"], c["y"] - t["y"])
            turn = abs((c["heading"] - t["heading"] + 180) % 360 - 180)
            if d < min_sep_m and turn < min_turn_deg:
                ok = False
                break
        if ok:
            return c
    return None


# ----------------------------------------------------------------------------------------------- sun (NOAA)

def sun_position(lat, lon, when):
    """Elevation (deg, refraction ignored) and azimuth (deg clockwise from north); `when` arrays of UTC datetimes as
    fractional days since 2000-01-01 12:00 UTC (J2000)."""
    n = when
    L0 = np.radians((280.460 + 0.9856474 * n) % 360)
    g = np.radians((357.528 + 0.9856003 * n) % 360)
    lam = L0 + np.radians(1.915) * np.sin(g) + np.radians(0.020) * np.sin(2 * g)
    eps = np.radians(23.439 - 0.0000004 * n)
    ra = np.arctan2(np.cos(eps) * np.sin(lam), np.cos(lam))
    dec = np.arcsin(np.sin(eps) * np.sin(lam))
    gmst = (18.697374558 + 24.06570982441908 * n) % 24
    lst = np.radians((gmst * 15 + lon) % 360)
    ha = lst - ra
    la = math.radians(lat)
    el = np.arcsin(np.sin(la) * np.sin(dec) + np.cos(la) * np.cos(dec) * np.cos(ha))
    az = np.arctan2(-np.sin(ha), np.tan(dec) * np.cos(la) - np.sin(la) * np.cos(ha))
    return np.degrees(el), np.degrees(az) % 360


def choose_sun(lat, lon, heading, target_el=12.0, target_rel=135.0, el_lo=8.0, el_hi=15.0):
    base = dt.datetime(2026, 1, 1, tzinfo=dt.timezone.utc)
    j2000 = dt.datetime(2000, 1, 1, 12, tzinfo=dt.timezone.utc)
    days = np.arange(0, 365, 3)
    mins = np.arange(0, 1440, 3)
    D, M = np.meshgrid(days, mins, indexing="ij")
    n = (base - j2000).total_seconds() / 86400.0 + D + M / 1440.0
    el, az = sun_position(lat, lon, n)
    rel = (az - heading + 180) % 360 - 180                       # sun bearing off the view heading
    local_h = (M / 60.0 + lon / 15.0) % 24
    evening = local_h > 12
    cost = np.abs(el - target_el) / 3.0 + np.abs(np.abs(rel) - target_rel) / 15.0 + np.where(evening, 0.0, 0.15)
    cost = np.where((el >= el_lo) & (el <= el_hi) & (np.abs(rel) >= 100) & (np.abs(rel) <= 170), cost, cost + 100)
    i = np.unravel_index(np.argmin(cost), cost.shape)
    when = base + dt.timedelta(days=int(D[i]), minutes=int(M[i]))
    return {"utc": when.strftime("%Y-%m-%dT%H:%M:00Z"), "year": when.year, "month": when.month, "day": when.day,
            "utc_hours": round(when.hour + when.minute / 60.0, 4), "elevation_deg": round(float(el[i]), 1),
            "azimuth_deg": round(float(az[i]), 1), "bearing_off_heading_deg": round(float(rel[i]), 1),
            "local_solar_hour": round(float(local_h[i]), 2), "within_target": bool(cost[i] < 100)}


def lit_fraction(g, c, sun_el, sun_az):
    """Share of the visible ground in the frame (rays across the lens, first terrain hit or samples 300 m to 3 km) that the
    sun reaches, marching toward the sun over our raster (outside the box counts as unoccluded)."""
    pts = []
    for off in np.linspace(-30, 30, 13):
        b = math.radians(c["heading"] + off)
        for d in np.arange(300.0, 3001.0, 150.0):
            x, y = c["x"] + math.sin(b) * d, c["y"] + math.cos(b) * d
            z = float(g.sample(np.array([x]), np.array([y]))[0])
            if math.isnan(z):
                break
            pts.append((x, y, z))
            if z > c["eye_m"] - d * math.tan(math.radians(5)):   # roughly the first hit on this ray
                break
    if not pts:
        return 1.0
    P = np.array(pts)
    a = math.radians(sun_az)
    t = math.tan(math.radians(sun_el))
    steps = np.arange(30.0, 6001.0, 30.0)
    sx = P[:, 0:1] + math.sin(a) * steps[None, :]
    sy = P[:, 1:2] + math.cos(a) * steps[None, :]
    gz = g.sample(sx, sy)
    ray = P[:, 2:3] + 2.0 + t * steps[None, :]
    shadow = np.nanmax(np.where(np.isnan(gz), -1e9, gz - ray), axis=1) > 0
    return float(1.0 - shadow.mean())


def choose_lit_sun(g, c, lat, lon):
    """Lowest sun (from 12 deg up) behind or beside the view that lights at least 60% of the visible ground: a 12 deg sun
    puts a deep fjord or canyon floor in shadow, lit only by the blue sky (seen in the first Milford test)."""
    best = None
    for lo, hi, tgt in ((8, 15, 12), (14, 19, 16.5), (18, 23, 20.5), (22, 28, 25), (27, 33, 30), (32, 40, 36)):
        s = choose_sun(lat, lon, c["heading"], tgt, 135.0, lo, hi)
        s["lit_fraction"] = round(lit_fraction(g, c, s["elevation_deg"], s["azimuth_deg"]), 2)
        if best is None or s["lit_fraction"] > best["lit_fraction"] + 0.05:
            best = s
        if s["lit_fraction"] >= 0.6 and s["within_target"]:
            return s
    best["note"] = "no sun up to 40 deg lights 60% of the view; the most-lit one is used"
    return best


# ----------------------------------------------------------------------------------------------- main

def make_view(g, c, agl, vid, kind, lat_center, raw=None, raw_eye_r=None):
    lon, lat = g.to_lonlat(c["x"], c["y"])
    # look target: the centre ray at 2 km (or the open distance) at ground + half the height above ground
    d = float(min(2000.0, max(600.0, c["open_m"])))
    b = math.radians(c["heading"])
    tx, ty = c["x"] + math.sin(b) * d, c["y"] + math.cos(b) * d
    tg = float(g.sample(np.array([tx]), np.array([ty]))[0])
    if math.isnan(tg):
        tg = c["ground_m"]
    t_h = tg + 0.5 * agl
    pitch = math.degrees(math.atan2(t_h - c["eye_m"], d))
    pitch = max(-14.0, min(2.0, pitch))
    t_h = c["eye_m"] + math.tan(math.radians(pitch)) * d
    tlon, tlat = g.to_lonlat(tx, ty)
    v = {"id": vid, "kind": kind, "agl_m": agl, "lon": round(lon, 7), "lat": round(lat, 7), "height_m": round(c["eye_m"], 1),
         "heading_deg": c["heading"], "pitch_deg": round(pitch, 1), "fov_deg": FOV_H,
         "target": [round(tlon, 7), round(tlat, 7), round(t_h, 1)],
         "ground_m": round(c["ground_m"], 1),
         "metrics": {k: round(c[k], 1) for k in ("score", "frame_left_deg", "frame_right_deg", "open_m", "valley_depth_m",
                                                  "relief_above_eye_m")}, "follow_lowness": round(c["follow_lowness"], 2)}
    if raw is not None:
        # Milford: the Cesium World Terrain variant must clear the raw raster's lid on the same line
        offs = [(dx, dy) for dx in (-60, -30, 0, 30, 60) for dy in (-60, -30, 0, 30, 60)]
        eye_raw = float(np.nanmax(raw.sample(np.array([c["x"] + o[0] for o in offs]), np.array([c["y"] + o[1] for o in offs]))))
        v["height_cwt_m"] = round(max(c["eye_m"], eye_raw + agl), 1)
        v["target_cwt"] = [v["target"][0], v["target"][1], round(v["target"][2] + (v["height_cwt_m"] - v["height_m"]), 1)]
    v["sun"] = choose_lit_sun(g, c, lat, lon)
    return v


def main(argv=None):
    ap = argparse.ArgumentParser()
    ap.add_argument("--sites", default="")
    ap.add_argument("--out", default=os.path.join(LOOKDIR, "wow_views.json"))
    ap.add_argument("--agl", default="50,120,300")
    a = ap.parse_args(argv)
    agls = [float(s) for s in a.agl.split(",")]
    want = set(s for s in a.sites.split(",") if s)
    out = {"schema": "groundtruth.wowreview/1", "generated_utc": dt.datetime.now(dt.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ"),
           "generator": "Scripts/look_wow_views.py", "fov_deg": FOV_H, "resolution": [1920, 1080],
           "heights": "WGS84 ellipsoidal metres (as the rasters and Cesium LLH)", "sites": []}
    for sid, name, raster in SITES:
        if want and sid not in want:
            continue
        path = os.path.join(RD, raster)
        if not os.path.isfile(path):
            print("skip %s: %s missing" % (sid, raster))
            continue
        src = json.load(open(path + ".source.json"))
        raw = None
        pick_path = path
        note = ""
        if sid == "milford" and os.path.isfile(MILFORD_FIX):
            pick_path = MILFORD_FIX
            raw = Grid(path)
            note = ("views chosen on the lid-fixed proposal raster (sea 3.71 m); the Cesium World Terrain eye is lifted to clear "
                    "the raw 240 m lid on the same line")
        g = Grid(pick_path)
        views = []
        cons = CONSTRAINTS.get(sid, {})
        c1 = score_views(g, agls[0], constraint=cons.get(1))
        v1 = pick_distinct(c1, [])
        c2 = score_views(g, agls[1], constraint=cons.get(2))
        v2 = pick_distinct(c2, [v1] if v1 else [])
        c3 = score_views(g, agls[2], wide=True, constraint=cons.get(3))
        v3 = pick_distinct(c3, [c for c in (v1, v2) if c], min_sep_m=1500.0)
        for i, (c, agl, kind) in enumerate(((v1, agls[0], "low"), (v2, agls[1], "mid"), (v3, agls[2], "wide")), start=1):
            if c is None:
                print("  %s: no view %d found" % (sid, i))
                continue
            views.append(make_view(g, c, agl, "v%d_%s_%dm" % (i, kind, agl), kind, 0.5 * (g.south + g.north), raw=raw))
        lon_c = 0.5 * (g.west + g.east)
        lat_c = 0.5 * (g.south + g.north)
        site = {"id": sid, "name": name, "raster": raster, "raster_sha256": g.sha256, "pick_raster": os.path.basename(pick_path),
                "level": src.get("level"), "native_cell_m": round(g.native_cell_m, 2),
                "bbox": [g.west, g.south, g.east, g.north], "origin": [round(lon_c, 6), round(lat_c, 6), round(min([v["ground_m"] for v in views] or [float(np.median(g.h))]), 1)],
                "note": note, "views": views}
        out["sites"].append(site)
        print("%-13s %d views: %s" % (sid, len(views), "; ".join("%s hdg %03d eye %.0f m L%.0f R%.0f open %.0f sun %s el %.0f off %+.0f" % (
            v["id"], v["heading_deg"], v["height_m"], v["metrics"]["frame_left_deg"], v["metrics"]["frame_right_deg"], v["metrics"]["open_m"],
            v["sun"]["utc"], v["sun"]["elevation_deg"], v["sun"]["bearing_off_heading_deg"]) for v in views)))
    os.makedirs(os.path.dirname(a.out), exist_ok=True)
    with open(a.out, "w") as f:
        json.dump(out, f, indent=1)
    print("wrote", a.out)


if __name__ == "__main__":
    main()
