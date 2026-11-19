#!/usr/bin/env python3
"""Ground Truth WS7 (gt-look): what Cesium World Terrain really holds under the Milford water, and the look-check data.

Offline, no Unreal, no network, no token. Reads the downloaded Cesium World Terrain raster (FOBHGT1, WGS84 ellipsoidal
metres, row 0 north) and Config/missions.json, then:

  1. Diagnoses the terrain: sea-level cells, the "lid" (a cliff-bounded flat plateau at about 240 m where the inner sound
     should be), isolated spikes, near-vertical one-cell drops, and the low flat (zero-curvature) areas.
  2. Builds a WATER MASK = cells at sea level (<= --sea-max, default 4.2 m) plus the lid (flood-filled from cells that drop
     more than 60 m in one 10 m cell to a sea-level cell, through gentle steps only, inside a 100 to 340 m band), dilated a
     few cells into the steep wall cells around it. Low flat areas at 5 to 30 m are NOT put in the mask: from heights alone
     they cannot be told apart from real valley floors (the airport flats look the same), so they wait for the pictures.
  3. Writes, for the runtime look check (Source/GroundTruth/Look):
       Content/GroundTruth/Look/milford_look.json   water level, clip polygons (lon/lat), curtain wall segments, camera
                                                    shots along the PETREL route, diagnostic points
       Content/GroundTruth/Look/milford_slope_mask.png   8-bit slope mask for the cliff detail decal (raster bounds)
       Content/GroundTruth/Look/milford_water_mask.png   8-bit mask picture (255 = water mask), for people
  4. Writes a PROPOSAL for gt-radar (not used by the game): the same raster with the lid set to the water level,
       Content/GroundTruth/Look/milford_cwt_8km_10m_lidfix_PROPOSAL.fobhgt (+ .json with the method and counts).

Needs numpy (present in the system python3; not needed by any Unreal script). Deterministic.

  python3 -B look_terrain_diag.py                 # full report and outputs
  python3 -B look_terrain_diag.py --report-only   # print the diagnosis, write nothing
"""
import argparse
import hashlib
import json
import math
import os
import struct
import sys
import zlib
from collections import deque

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
PROJ = os.path.dirname(HERE)
DEFAULT_RASTER = os.path.join(PROJ, "Content/GroundTruthData/RadarFloor/real/milford_cwt_8km_10m.fobhgt")
DEFAULT_MISSIONS = os.path.join(PROJ, "Config/missions.json")
OUT_DIR = os.path.join(PROJ, "Content/GroundTruth/Look")
R_EARTH = 6371000.0


# ---------------------------------------------------------------- raster IO
def read_fobhgt(path):
    with open(path, "rb") as f:
        b = f.read()
    if b[:8] != b"FOBHGT1\0":
        raise ValueError("not a FOBHGT1 file: %s" % path)
    cols, rows = struct.unpack_from("<II", b, 8)
    west, south, east, north = struct.unpack_from("<dddd", b, 16)
    h = np.frombuffer(b, dtype="<f4", offset=48, count=cols * rows).reshape(rows, cols).astype(np.float64)
    return {"h": h, "cols": cols, "rows": rows, "west": west, "south": south, "east": east, "north": north,
            "sha256": hashlib.sha256(b).hexdigest()}


def write_fobhgt(path, r, h):
    hdr = b"FOBHGT1\0" + struct.pack("<II", r["cols"], r["rows"]) + struct.pack("<dddd", r["west"], r["south"], r["east"], r["north"])
    data = hdr + h.astype("<f4").tobytes()
    with open(path, "wb") as f:
        f.write(data)
    return hashlib.sha256(data).hexdigest()


def write_png_gray(path, img):
    """8-bit grayscale PNG with the standard library (zlib), row 0 at the top."""
    img = np.ascontiguousarray(img.astype(np.uint8))
    rows, cols = img.shape
    raw = b"".join(b"\x00" + img[r].tobytes() for r in range(rows))

    def chunk(tag, data):
        c = struct.pack(">I", len(data)) + tag + data
        return c + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)

    png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", cols, rows, 8, 0, 0, 0, 0))
    png += chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b"")
    with open(path, "wb") as f:
        f.write(png)


# ---------------------------------------------------------------- geometry helpers
class Grid:
    def __init__(self, r):
        self.r = r
        self.dlon = (r["east"] - r["west"]) / (r["cols"] - 1)
        self.dlat = (r["north"] - r["south"]) / (r["rows"] - 1)
        lat0 = 0.5 * (r["north"] + r["south"])
        self.m_per_lon = math.radians(1.0) * R_EARTH * math.cos(math.radians(lat0))
        self.m_per_lat = math.radians(1.0) * R_EARTH
        self.cell_e = self.dlon * self.m_per_lon
        self.cell_n = self.dlat * self.m_per_lat

    def rc(self, lon, lat):
        return (self.r["north"] - lat) / self.dlat, (lon - self.r["west"]) / self.dlon

    def lonlat_of_corner(self, rr, cc):
        """Corner between nodes: node (r, c) owns the cell [r-0.5, r+0.5] x [c-0.5, c+0.5]."""
        return self.r["west"] + (cc - 0.5) * self.dlon, self.r["north"] - (rr - 0.5) * self.dlat

    def sample(self, h, lon, lat):
        fr, fc = self.rc(lon, lat)
        r0 = int(math.floor(fr)); c0 = int(math.floor(fc))
        r0 = min(max(r0, 0), h.shape[0] - 2); c0 = min(max(c0, 0), h.shape[1] - 2)
        tr = fr - r0; tc = fc - c0
        return float((h[r0, c0] * (1 - tc) + h[r0, c0 + 1] * tc) * (1 - tr) + (h[r0 + 1, c0] * (1 - tc) + h[r0 + 1, c0 + 1] * tc) * tr)


class Enu:
    """Spherical tangent-plane frame matching FGTEnuFrame's core convention closely enough for camera placement (cm-level
    over 2 km is not needed here; the shots only need to be on the route)."""

    def __init__(self, lat, lon, h):
        self.lat, self.lon, self.h = lat, lon, h

    def to_lonlat(self, e, n):
        lat = self.lat + math.degrees(n / R_EARTH)
        lon = self.lon + math.degrees(e / (R_EARTH * math.cos(math.radians(self.lat))))
        return lon, lat


def neighbours4(mask):
    out = np.zeros_like(mask)
    out[1:, :] |= mask[:-1, :]; out[:-1, :] |= mask[1:, :]
    out[:, 1:] |= mask[:, :-1]; out[:, :-1] |= mask[:, 1:]
    return out


def components(mask):
    """4-connected labelling without scipy."""
    lab = np.zeros(mask.shape, np.int32)
    sizes = [0]
    rows, cols = mask.shape
    for r0, c0 in zip(*np.nonzero(mask)):
        if lab[r0, c0]:
            continue
        cid = len(sizes)
        q = deque([(r0, c0)]); lab[r0, c0] = cid; n = 0
        while q:
            r, c = q.popleft(); n += 1
            for rr, cc in ((r + 1, c), (r - 1, c), (r, c + 1), (r, c - 1)):
                if 0 <= rr < rows and 0 <= cc < cols and mask[rr, cc] and not lab[rr, cc]:
                    lab[rr, cc] = cid; q.append((rr, cc))
        sizes.append(n)
    return lab, sizes


# ---------------------------------------------------------------- diagnosis
def diagnose(r, args):
    h = r["h"]
    g = Grid(r)
    gy, gx = np.gradient(h, g.cell_n, g.cell_e)
    slope = np.degrees(np.arctan(np.hypot(gx, gy)))

    sea = h <= args.sea_max
    sea_vals = h[sea]
    water_level = float(np.median(sea_vals)) if sea_vals.size else 3.4

    # one-cell drops and spikes
    drop = np.zeros_like(h)
    for axis, shift in ((0, 1), (0, -1), (1, 1), (1, -1)):
        drop = np.maximum(drop, np.abs(h - np.roll(h, shift, axis)))
    drop[0, :] = drop[-1, :] = drop[:, 0] = drop[:, -1] = 0
    pad = np.pad(h, 1, mode="edge")
    stack = np.stack([pad[1 + dr:1 + dr + h.shape[0], 1 + dc:1 + dc + h.shape[1]]
                      for dr in (-1, 0, 1) for dc in (-1, 0, 1) if (dr, dc) != (0, 0)])
    med8 = np.median(stack, axis=0)
    spikes = np.abs(h - med8) > 40.0

    # lid: seeds drop > 60 m in one cell to a sea-level neighbour; flood through gentle steps inside the 100-340 m band
    seed = np.zeros(h.shape, bool)
    for axis, shift in ((0, 1), (0, -1), (1, 1), (1, -1)):
        nb = np.roll(h, shift, axis)
        seed |= (h > 100) & (nb <= 6.0) & (h - nb > 60)
    seed[0, :] = seed[-1, :] = seed[:, 0] = seed[:, -1] = False
    band = (h >= 100) & (h <= 340)
    lid_lab = np.zeros(h.shape, np.int32)
    comps = []
    rows, cols = h.shape
    for r0, c0 in zip(*np.nonzero(seed & band)):
        if lid_lab[r0, c0]:
            continue
        cid = len(comps) + 1
        q = deque([(r0, c0)]); lid_lab[r0, c0] = cid; cells = 0
        while q:
            rr, cc = q.popleft(); cells += 1
            for r2, c2 in ((rr + 1, cc), (rr - 1, cc), (rr, cc + 1), (rr, cc - 1)):
                if 0 <= r2 < rows and 0 <= c2 < cols and not lid_lab[r2, c2] and band[r2, c2] and abs(h[r2, c2] - h[rr, cc]) < args.lid_step:
                    lid_lab[r2, c2] = cid; q.append((r2, c2))
        comps.append(cells)
    lid = np.zeros(h.shape, bool)
    lid_components = []
    for i, n in enumerate(comps):
        if n * g.cell_e * g.cell_n >= args.lid_min_area_m2:
            m = lid_lab == i + 1
            lid |= m
            lid_components.append({"cells": int(n), "area_km2": round(n * g.cell_e * g.cell_n / 1e6, 3),
                                   "height_min_m": round(float(h[m].min()), 1), "height_median_m": round(float(np.median(h[m])), 1),
                                   "height_max_m": round(float(h[m].max()), 1), "slope_median_deg": round(float(np.median(slope[m])), 1)})
    band_other = band & ~lid
    lid_stats = {
        "slope_median_deg_lid": round(float(np.median(slope[lid])), 1) if lid.any() else None,
        "slope_median_deg_same_band_elsewhere": round(float(np.median(slope[band_other])), 1) if band_other.any() else None,
    }

    # dilate the lid into the steep wall cells around it (the triangulated drops), a few cells only
    wall = lid.copy()
    for _ in range(args.wall_cells):
        grow = neighbours4(wall) & ~wall & (slope > args.wall_slope) & (h > water_level + 3.0)
        if not grow.any():
            break
        wall |= grow
    walls_added = int((wall & ~lid).sum())

    mask = sea | wall
    # low flat areas (zero curvature, 4.2 to 30 m): reported, not masked
    d2 = np.zeros_like(h)
    d2[:, 1:-1] += np.abs(h[:, 2:] - 2 * h[:, 1:-1] + h[:, :-2])
    d2[1:-1, :] += np.abs(h[2:, :] - 2 * h[1:-1, :] + h[:-2, :])
    lowflat = (d2 < 0.02) & (h > args.sea_max) & (h < 30.0) & ~mask
    # Inferred water: low flat (zero-curvature, i.e. large-triangle fill) components that touch the lid and lie north of
    # --north-water-lat. In the mask picture these continue the lid strip north, east of Mitre Peak, where the sound runs;
    # the arms to the south-east (airport flats) and south-west (a river valley) are land and stay out. INFERRED from the
    # raster shape, not seen in imagery: the look-check pictures confirm or reject it (--north-water-lat 90 turns it off).
    north_water = np.zeros(h.shape, bool)
    # triangle edges break the zero-curvature cells into one component per triangle: close them first
    lowflat_closed = dilate(lowflat, 1) & (h > args.sea_max) & (h < 30.0) & ~mask
    lab_f, sizes_f = components(lowflat_closed)
    touch = dilate(wall, args.north_touch_cells)
    rows_idx = np.arange(h.shape[0])[:, None] * np.ones((1, h.shape[1]))
    north_row = (r["north"] - args.north_water_lat) / g.dlat
    for i, n in enumerate(sizes_f):
        if not i or n < args.min_component_cells:
            continue
        m = lab_f == i
        if (m & touch).any() and np.median(rows_idx[m]) < north_row:
            north_water |= m
    if north_water.any():
        mask |= north_water
        print("  inferred north water components: %d" % len([1 for i, n in enumerate(sizes_f) if i and (lab_f == i).any() and (north_water & (lab_f == i)).any()]))

    # morphological closing (dilate then erode, --close-cells): seals the thin unmasked ring between the north water and
    # the lid (wall cells beyond the wall dilation) and the ragged fill edges, so the clip polygons are few and clean
    if args.close_cells > 0:
        closed = ~dilate(~dilate(mask, args.close_cells), args.close_cells)
        closing_added = closed & ~mask & (h < 340.0)
        mask |= closing_added
    else:
        closing_added = np.zeros(h.shape, bool)

    # drop tiny components and fill small land islands inside the mask (polygons cannot carry holes here)
    lab, sizes = components(mask)
    keep = np.zeros(len(sizes), bool)
    for i, n in enumerate(sizes):
        if i and n >= args.min_component_cells:
            keep[i] = True
    mask = keep[lab]
    lab_l, sizes_l = components(~mask)
    border = set(np.unique(np.concatenate([lab_l[0, :], lab_l[-1, :], lab_l[:, 0], lab_l[:, -1]])).tolist())
    filled_islands = 0
    filled_cells = 0
    for i, n in enumerate(sizes_l):
        if i and i not in border:
            mask |= lab_l == i
            filled_islands += 1
            filled_cells += n
    lowflat &= ~mask


    cell_km2 = g.cell_e * g.cell_n / 1e6
    report = {
        "cell_m": [round(g.cell_e, 2), round(g.cell_n, 2)],
        "cells_total": int(h.size),
        "sea_level_cells": int(sea.sum()), "sea_level_km2": round(sea.sum() * cell_km2, 3),
        "sea_level_values_m": {"min": round(float(sea_vals.min()), 2), "p10": round(float(np.percentile(sea_vals, 10)), 2),
                               "median": round(water_level, 2), "p90": round(float(np.percentile(sea_vals, 90)), 2)},
        "lid_components": lid_components, "lid_km2": round(lid.sum() * cell_km2, 3), **lid_stats,
        "wall_cells_added_to_mask": walls_added,
        "one_cell_drops_over_40m": int((drop > 40).sum()), "one_cell_drops_over_100m": int((drop > 100).sum()),
        "isolated_spikes_over_40m": int(spikes.sum()),
        "spikes_within_3_cells_of_mask": int((spikes & dilate(mask, 3)).sum()),
        "drops_over_100m_within_3_cells_of_mask": int(((drop > 100) & dilate(mask, 3)).sum()),
        "low_flat_not_masked_km2": round(lowflat.sum() * cell_km2, 3),
        "inferred_north_water_km2": round(north_water.sum() * cell_km2, 3),
        "closing_added_km2": round(closing_added.sum() * cell_km2, 3),
        "mask_km2": round(mask.sum() * cell_km2, 3), "mask_islands_filled": filled_islands, "mask_island_cells_filled": int(filled_cells),
        "water_level_m": round(water_level, 2),
    }
    return {"g": g, "h": h, "slope": slope, "sea": sea, "lid": lid, "north_water": north_water, "mask": mask, "lowflat": lowflat, "spikes": spikes,
            "drop": drop, "water_level": water_level, "report": report}


def dilate(mask, n):
    m = mask.copy()
    for _ in range(n):
        m |= neighbours4(m)
    return m


# ---------------------------------------------------------------- polygons and curtains
def trace_loops(mask):
    """Outer boundary loops of a binary mask along cell edges, mask on the left. Corners are (row, col) of cell corners,
    where cell (r, c) spans corners (r, c) to (r+1, c+1)."""
    rows, cols = mask.shape
    m = np.pad(mask, 1)
    edges = {}
    # directed edges with the mask cell on the left (in (row, col) with row down: walk clockwise in image = CCW on map)
    for r, c in zip(*np.nonzero(mask)):
        R, C = r + 1, c + 1
        if not m[R - 1, C]:
            edges.setdefault((r, c + 1), []).append((r, c))          # top edge, walking west
        if not m[R + 1, C]:
            edges.setdefault((r + 1, c), []).append((r + 1, c + 1))  # bottom edge, walking east
        if not m[R, C - 1]:
            edges.setdefault((r, c), []).append((r + 1, c))          # left edge, walking south
        if not m[R, C + 1]:
            edges.setdefault((r + 1, c + 1), []).append((r, c + 1))  # right edge, walking north
    loops = []
    while edges:
        start = next(iter(edges))
        loop = [start]
        cur = start
        prev_dir = None
        while True:
            outs = edges.get(cur)
            if not outs:
                break
            if len(outs) > 1 and prev_dir is not None:
                # saddle: prefer the left-most turn so loops do not cross
                def turn(nxt):
                    d = (nxt[0] - cur[0], nxt[1] - cur[1])
                    return (prev_dir[0] * d[1] - prev_dir[1] * d[0])
                outs.sort(key=turn)
            nxt = outs.pop(0)
            if not outs:
                del edges[cur]
            prev_dir = (nxt[0] - cur[0], nxt[1] - cur[1])
            cur = nxt
            if cur == start:
                break
            loop.append(cur)
        if len(loop) >= 4:
            loops.append(loop)
    return loops


def signed_area(pts):
    a = 0.0
    for i in range(len(pts)):
        x1, y1 = pts[i]; x2, y2 = pts[(i + 1) % len(pts)]
        a += x1 * y2 - x2 * y1
    return 0.5 * a


def simplify(pts, tol):
    """Douglas-Peucker on a closed loop (metres)."""
    if len(pts) < 8:
        return pts
    def dp(seq):
        if len(seq) < 3:
            return seq
        (x1, y1), (x2, y2) = seq[0], seq[-1]
        dx, dy = x2 - x1, y2 - y1
        L = math.hypot(dx, dy) or 1e-9
        best, bi = -1.0, 0
        for i in range(1, len(seq) - 1):
            d = abs(dy * seq[i][0] - dx * seq[i][1] + x2 * y1 - y2 * x1) / L
            if d > best:
                best, bi = d, i
        if best > tol:
            return dp(seq[:bi + 1])[:-1] + dp(seq[bi:])
        return [seq[0], seq[-1]]
    # split at the point farthest from the first one
    far = max(range(len(pts)), key=lambda i: (pts[i][0] - pts[0][0]) ** 2 + (pts[i][1] - pts[0][1]) ** 2)
    a = dp(pts[:far + 1])
    b = dp(pts[far:] + [pts[0]])
    return a[:-1] + b[:-1]


def polygons_and_curtains(d, args):
    g, h, mask, wl = d["g"], d["h"], d["mask"], d["water_level"]
    loops = trace_loops(mask)
    polys = []
    for loop in loops:
        pts_m = [((c - 0.5) * g.cell_e, -(r - 0.5) * g.cell_n) for r, c in loop]  # east, north metres from the NW node
        area = signed_area(pts_m)
        if abs(area) < args.min_component_cells * g.cell_e * g.cell_n * 0.5:
            continue
        simp = simplify(pts_m, args.simplify_m)
        if len(simp) < 3:
            continue
        lonlat = [[round(g.r["west"] + e / g.m_per_lon, 7), round(g.r["north"] + n / g.m_per_lat, 7)] for e, n in simp]
        polys.append({"points_lonlat": lonlat, "area_km2": round(abs(area) / 1e6, 4), "vertices": len(lonlat)})
    polys.sort(key=lambda p: -p["area_km2"])

    # curtains: mask cell next to a non-mask cell that stands above the water: a wall from the water to that height
    rows, cols = h.shape
    segs = []
    for r, c in zip(*np.nonzero(mask)):
        for dr, dc in ((-1, 0), (1, 0), (0, -1), (0, 1)):
            rr, cc = r + dr, c + dc
            if not (0 <= rr < rows and 0 <= cc < cols) or mask[rr, cc]:
                continue
            top = float(h[rr, cc])
            if top < wl + args.curtain_min_m:
                continue
            # shared edge corners
            if dr == -1: a, b = (r, c), (r, c + 1)
            elif dr == 1: a, b = (r + 1, c), (r + 1, c + 1)
            elif dc == -1: a, b = (r, c), (r + 1, c)
            else: a, b = (r, c + 1), (r + 1, c + 1)
            segs.append((a, b, top))
    # merge collinear neighbours into runs of up to --curtain-run cells
    by_line = {}
    for a, b, top in segs:
        if a[0] == b[0]:
            key = ("h", a[0]); s, e = sorted((a[1], b[1]))
        else:
            key = ("v", a[1]); s, e = sorted((a[0], b[0]))
        by_line.setdefault(key, []).append((s, e, top))
    curtains = []
    for (kind, fixed), items in by_line.items():
        items.sort()
        run = None
        for s, e, top in items:
            if run and s == run[1] and (run[1] - run[0]) < args.curtain_run:
                run = [run[0], e, max(run[2], top)]
            else:
                if run:
                    curtains.append((kind, fixed, run))
                run = [s, e, top]
        if run:
            curtains.append((kind, fixed, run))
    out = []
    for kind, fixed, (s, e, top) in curtains:
        if kind == "h":
            a, b = g.lonlat_of_corner(fixed, s), g.lonlat_of_corner(fixed, e)
        else:
            a, b = g.lonlat_of_corner(s, fixed), g.lonlat_of_corner(e, fixed)
        out.append({"a": [round(a[0], 7), round(a[1], 7)], "b": [round(b[0], 7), round(b[1], 7)], "top_m": round(top, 1)})
    return polys, out


# ---------------------------------------------------------------- shots from the mission
def mission_shots(mission, d, args):
    g, h = d["g"], d["h"]
    o = mission["floor"]["header_mesh_origin"]
    frame = Enu(o["lat"], o["lon"], o["height_m"])
    route = mission["route_enu_m"]
    cum = [0.0]
    for i in range(1, len(route)):
        cum.append(cum[-1] + math.hypot(route[i][0] - route[i - 1][0], route[i][1] - route[i - 1][1]))
    total = cum[-1]

    def at(s):
        s = min(max(s, 0.0), total)
        for i in range(1, len(route)):
            if cum[i] >= s:
                t = (s - cum[i - 1]) / max(cum[i] - cum[i - 1], 1e-9)
                return (route[i - 1][0] + t * (route[i][0] - route[i - 1][0]), route[i - 1][1] + t * (route[i][1] - route[i - 1][1]))
        return tuple(route[-1])

    def ground(e, n):
        lon, lat = frame.to_lonlat(e, n)
        return g.sample(h, lon, lat), lon, lat

    shots = []
    # chase camera of the greybox for PETREL (Cameras/GTChaseCamera.h): 12 m behind, 3.2 m above, looking 18 m ahead.
    for i, f in enumerate(args.fractions):
        s = f * total
        p = at(s); pa = at(s + 30.0); pb = at(s - 30.0)
        de, dn = pa[0] - pb[0], pa[1] - pb[1]
        L = math.hypot(de, dn) or 1.0
        de, dn = de / L, dn / L
        gnd, _, _ = ground(*p)
        z = gnd + args.flight_agl
        cam = (p[0] - de * 12.0, p[1] - dn * 12.0)
        look = (p[0] + de * 18.0, p[1] + dn * 18.0)
        cg, clon, clat = ground(*cam)
        cz = max(z + 3.2, cg + 3.0)
        llon, llat = frame.to_lonlat(*look)
        shots.append({"id": "route_%02d_%03dm" % (i + 1, int(round(s))), "kind": "chase", "arc_m": round(s, 1),
                      "aircraft_ground_m": round(gnd, 2), "aircraft_height_m": round(z, 2),
                      "camera": [round(clon, 7), round(clat, 7), round(cz, 2)], "target": [round(llon, 7), round(llat, 7), round(z, 2)],
                      "heading_deg": round((math.degrees(math.atan2(de, dn)) + 360.0) % 360.0, 1), "fov_deg": 78.0})
    # two overviews of the sound head: from the south-west and from the east, looking at the box centre near water level
    cx, cy = 0.0, 0.0
    tlon, tlat = frame.to_lonlat(cx, cy)
    for sid, (oe, on, oh) in (("overview_sw_600m", (-1500.0, -2200.0, 600.0)), ("overview_e_450m", (1900.0, -300.0, 450.0))):
        clon, clat = frame.to_lonlat(cx + oe, cy + on)
        shots.append({"id": sid, "kind": "overview", "camera": [round(clon, 7), round(clat, 7), oh],
                      "target": [round(tlon, 7), round(tlat, 7), round(d["water_level"] + 60.0, 1)], "fov_deg": 70.0})
    return shots, total, frame


def diag_points(mission, d, frame):
    g, h, lid, mask = d["g"], d["h"], d["lid"], d["mask"]
    pts = []
    def add(pid, lon, lat, note):
        fr, fc = g.rc(lon, lat)
        r, c = int(round(fr)), int(round(fc))
        inside = 0 <= r < h.shape[0] and 0 <= c < h.shape[1]
        pts.append({"id": pid, "lon": round(lon, 7), "lat": round(lat, 7), "raster_m": round(g.sample(h, lon, lat), 2) if inside else None,
                    "in_lid": bool(lid[r, c]) if inside else None, "in_mask": bool(mask[r, c]) if inside else None, "note": note})
    # lid centroid and a few lid cells; sea-level cells; the radar; route start and goal
    rr, cc = np.nonzero(lid)
    if rr.size:
        order = np.argsort(rr * h.shape[1] + cc)
        for k, q in enumerate((0.15, 0.5, 0.85)):
            i = order[int(q * (rr.size - 1))]
            add("lid_%d" % (k + 1), g.r["west"] + cc[i] * g.dlon, g.r["north"] - rr[i] * g.dlat, "inside the lid (about 240 m plateau)")
    sr, sc = np.nonzero(d["sea"])
    if sr.size:
        i = int(sr.size // 2)
        add("sea_level_patch", g.r["west"] + sc[i] * g.dlon, g.r["north"] - sr[i] * g.dlat, "a sea-level cell (<= 4.2 m)")
    rad = mission["radar"]["enu_m"]
    add("radar_site_r2", *frame.to_lonlat(rad[0], rad[1]), "r2 radar ground (gt-radar)")
    for key in ("start", "goal"):
        e, n = mission[key]["enu_m"]
        add("route_" + key, *frame.to_lonlat(e, n), "mission " + key)
    add("airport", 167.9236, -44.6733, "Milford Sound airport (land, about 14 m in the raster)")
    return pts


def los_check(mission, d, frame, corrected):
    """How much of the r2 radar's view runs over the lid: for each route node, the highest terrain point on the line from
    the radar antenna to the node, in the original and the corrected raster (a proxy for which ground masks it)."""
    g = d["g"]
    rad = mission["radar"]
    rlon, rlat = frame.to_lonlat(*rad["enu_m"])
    ant_orig = g.sample(d["h"], rlon, rlat) + rad["antenna_height_m"]
    ant_corr = g.sample(corrected, rlon, rlat) + rad["antenna_height_m"]
    changed = 0
    route = mission["route_enu_m"]
    for e, n in route[::4]:
        lon, lat = frame.to_lonlat(e, n)
        blocked = []
        for hh, ant in ((d["h"], ant_orig), (corrected, ant_corr)):
            tgt = g.sample(hh, lon, lat) + 25.0  # a pilot 25 m above the water
            hit = False
            for k in range(1, 100):
                t = k / 100.0
                plon, plat = rlon + t * (lon - rlon), rlat + t * (lat - rlat)
                if g.sample(hh, plon, plat) > ant + t * (tgt - ant):
                    hit = True; break
            blocked.append(hit)
        if blocked[0] != blocked[1]:
            changed += 1
    return {"radar_ground_original_m": round(ant_orig - rad["antenna_height_m"], 1), "radar_ground_corrected_m": round(ant_corr - rad["antenna_height_m"], 1),
            "route_samples": len(route[::4]), "route_samples_whose_25m_visibility_changes": changed}


def water_plane(d):
    """A plane that covers the whole water mask (plus 400 m): centre lon/lat and width in metres."""
    g, mask = d["g"], d["mask"]
    rr, cc = np.nonzero(mask)
    if rr.size == 0:
        return {"center_lonlat": [0.5 * (g.r["west"] + g.r["east"]), 0.5 * (g.r["south"] + g.r["north"])], "size_m": 3000.0}
    lon0, lon1 = g.r["west"] + cc.min() * g.dlon, g.r["west"] + cc.max() * g.dlon
    lat0, lat1 = g.r["north"] - rr.max() * g.dlat, g.r["north"] - rr.min() * g.dlat
    size = max((lon1 - lon0) * g.m_per_lon, (lat1 - lat0) * g.m_per_lat) + 400.0
    return {"center_lonlat": [round(0.5 * (lon0 + lon1), 7), round(0.5 * (lat0 + lat1), 7)], "size_m": round(size, 1),
            "note": "flat tangent plane; at its far corners it sits up to about 1.5 m above the true sea surface (earth curvature)"}


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--raster", default=DEFAULT_RASTER)
    ap.add_argument("--missions", default=DEFAULT_MISSIONS)
    ap.add_argument("--mission", default="real_petrel_milford_r2")
    ap.add_argument("--out-dir", default=OUT_DIR)
    ap.add_argument("--report-only", action="store_true")
    ap.add_argument("--sea-max", type=float, default=4.2)
    ap.add_argument("--lid-step", type=float, default=5.0)
    ap.add_argument("--lid-min-area-m2", type=float, default=50000.0)
    ap.add_argument("--wall-cells", type=int, default=3)
    ap.add_argument("--wall-slope", type=float, default=45.0)
    ap.add_argument("--min-component-cells", type=int, default=25)
    ap.add_argument("--simplify-m", type=float, default=6.0)
    ap.add_argument("--curtain-min-m", type=float, default=3.0)
    ap.add_argument("--curtain-run", type=int, default=3)
    ap.add_argument("--north-water-lat", type=float, default=-44.640)
    ap.add_argument("--north-touch-cells", type=int, default=12)
    ap.add_argument("--close-cells", type=int, default=10)
    ap.add_argument("--flight-agl", type=float, default=40.0)
    ap.add_argument("--fractions", type=lambda s: [float(x) for x in s.split(",")], default=[0.03, 0.2, 0.4, 0.6, 0.8, 0.97])
    args = ap.parse_args(argv)

    r = read_fobhgt(args.raster)
    with open(args.missions) as f:
        missions = json.load(f)
    mission = next(m for m in missions["missions"] if m["mission_id"] == args.mission)
    d = diagnose(r, args)
    rep = d["report"]
    corrected = d["h"].copy()
    lid_wall = d["mask"] & ~d["sea"]
    corrected[lid_wall] = d["water_level"]
    shots, route_len, frame = mission_shots(mission, d, args)
    points = diag_points(mission, d, frame)
    los = los_check(mission, d, frame, corrected)
    polys, curtains = polygons_and_curtains(d, args)

    print("== Milford raster diagnosis (Cesium World Terrain, level 14, %s) ==" % os.path.relpath(args.raster, PROJ))
    print("raster sha256 %s, %d x %d nodes, cell %.2f x %.2f m" % (r["sha256"][:16], r["cols"], r["rows"], *rep["cell_m"]))
    for k in ("sea_level_cells", "sea_level_km2", "sea_level_values_m", "water_level_m", "lid_km2", "slope_median_deg_lid",
              "slope_median_deg_same_band_elsewhere", "wall_cells_added_to_mask", "one_cell_drops_over_40m", "one_cell_drops_over_100m",
              "drops_over_100m_within_3_cells_of_mask", "isolated_spikes_over_40m", "spikes_within_3_cells_of_mask",
              "low_flat_not_masked_km2", "inferred_north_water_km2", "closing_added_km2", "mask_km2", "mask_islands_filled"):
        print("  %-40s %s" % (k, rep[k]))
    for c in rep["lid_components"]:
        print("  lid component: %s" % c)
    print("  r2 radar and line of sight: %s" % los)
    for p in points:
        print("  point %-16s lon %.5f lat %.5f raster %s m lid=%s mask=%s (%s)" % (p["id"], p["lon"], p["lat"], p["raster_m"], p["in_lid"], p["in_mask"], p["note"]))
    print("  clip polygons %d (vertices %d, largest %.3f km2), curtain segments %d (tallest %.0f m)" % (
        len(polys), sum(p["vertices"] for p in polys), polys[0]["area_km2"] if polys else 0.0, len(curtains),
        max((c["top_m"] for c in curtains), default=0.0)))
    print("  route %.0f m, %d shots" % (route_len, len(shots)))
    if args.report_only:
        return 0

    os.makedirs(args.out_dir, exist_ok=True)
    png_slope = os.path.join(args.out_dir, "milford_slope_mask.png")
    png_mask = os.path.join(args.out_dir, "milford_water_mask.png")
    gy, gx = np.gradient(corrected, d["g"].cell_n, d["g"].cell_e)
    sl = np.degrees(np.arctan(np.hypot(gx, gy)))
    detail = np.clip((sl - 35.0) / 20.0, 0.0, 1.0)
    detail[d["mask"]] = 0.0
    write_png_gray(png_slope, np.round(detail * 255.0))
    write_png_gray(png_mask, np.where(d["mask"], 255, np.where(d["lowflat"], 96, 0)))
    fix_path = os.path.join(args.out_dir, "milford_cwt_8km_10m_lidfix_PROPOSAL.fobhgt")
    fix_sha = write_fobhgt(fix_path, r, corrected)
    with open(fix_path + ".json", "w") as f:
        json.dump({"what": "PROPOSAL for gt-radar, not used by the game: the Cesium World Terrain raster with the cliff-bounded "
                           "plateau ('lid') at the Milford Sound head and its wall cells set to the water level.",
                   "source_raster": os.path.relpath(args.raster, PROJ), "source_sha256": r["sha256"], "sha256": fix_sha,
                   "water_level_m": round(d["water_level"], 3), "cells_changed": int(lid_wall.sum()),
                   "method": "Scripts/look_terrain_diag.py (see Docs/GroundTruth/LOOK.md)", "datum": "WGS84 ellipsoidal metres",
                   "attribution": mission.get("attribution", ""),
                   "caveat": "Heights alone cannot say whether every lid cell is water or a low valley floor; the look-check pictures decide. "
                             "The inferred north water (low flat fill north of the lid, LOOK.md) is set to the water level too; the other "
                             "low flat areas at 5 to 30 m (airport flats, the south-west valley) are not changed."}, f, indent=1)
    look = {
        "schema": "groundtruth.look/1",
        "label": "WS7 look-check data for Milford (REAL TERRAIN, FICTIONAL MISSION). Generated by Scripts/look_terrain_diag.py; do not hand-edit.",
        "mission_id": args.mission,
        "source_raster": {"path": os.path.relpath(args.raster, PROJ), "sha256": r["sha256"],
                          "bounds": {"west": r["west"], "south": r["south"], "east": r["east"], "north": r["north"]}},
        "water_level_m": round(d["water_level"], 3),
        "water_level_basis": "median of the raster's sea-level cells (<= %.1f m ellipsoidal); never zero" % args.sea_max,
        "water_plane": water_plane(d),
        "diagnosis": rep, "radar_line_of_sight": los,
        "clip_polygons": polys,
        "curtains": curtains,
        "slope_mask": {"png": "milford_slope_mask.png", "bounds": {"west": r["west"], "south": r["south"], "east": r["east"], "north": r["north"]},
                       "meaning": "0..255 = smoothstep of slope 35..55 deg on the corrected raster, 0 inside the water mask"},
        "shots": shots, "route_length_m": round(route_len, 1), "flight_agl_m": args.flight_agl,
        "diag_points": points,
        "attribution": mission.get("attribution", ""),
    }
    out = os.path.join(args.out_dir, "milford_look.json")
    with open(out, "w") as f:
        json.dump(look, f, indent=1)
    print("wrote %s (%d bytes), %s, %s, %s" % (os.path.relpath(out, PROJ), os.path.getsize(out), os.path.relpath(png_slope, PROJ),
                                              os.path.relpath(png_mask, PROJ), os.path.relpath(fix_path, PROJ)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
