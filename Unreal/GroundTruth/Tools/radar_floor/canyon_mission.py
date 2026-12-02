#!/usr/bin/env python3
"""LANTERN street-canyon mission search on a building-masked surface raster (2026-11-13, TR-01 GLASS CANYON).

  python3 -B osm_buildings_floor.py fetch / fetch-streets / bake          # data (see that file)
  python3 -B canyon_mission.py design --surface <surface.fobhgt> --terrain <cwt.fobhgt> --streets <streets.json.gz> --mission-id real_lantern_manhattan
                                      --out missions/real_lantern_manhattan.json [--walks 4000]
  python3 -B generate.py build --mission missions/real_lantern_manhattan.json
  python3 -B canyon_mission.py report --mission-id real_lantern_manhattan        # numbers recomputed from the BAKED outputs

Method (deterministic, seeded). Routes follow OpenStreetMap street centrelines: a random walk on the street graph (no node revisited, no U-turn, a
bias towards turning) is cut at 580 to 660 m, re-centred between the building walls of the raster, and smoothed to a rounded path (a multirotor
hovers and strafes, so any radius works; the design floor is 12 m, i.e. 57 deg/s of yaw at the 12 m/s cruise, under LANTERN's 80 deg/s). A route
must keep 3.5 m from every building cell and stay on land. For each surviving route radar sites are tried (street cells with 8 and 16 m masts, and
rooftops with 5 m masts; 40 to 900 m away) and the route is scored on the floor-above-ground profile: hidden start (60 m) and finish (80 m) at the
nominal height, 20 to 35 percent exposed in 1 to 3 stretches, little of it forced (floor within 4 m of the street, which no pilot can avoid), and
survival of an 8 m move of the radar in 8 directions.
Every number is ASSUMED and ILLUSTRATIVE (generic fictional radar and aircraft); heights are Cesium World Terrain plus OpenStreetMap building
heights, never Google tiles.
"""
import argparse
import gzip
import json
import math
import sys
import time
from pathlib import Path

import numpy as np

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
sys.dont_write_bytecode = True
import design_mission as D  # noqa: E402
import make_mission as MM  # noqa: E402
import trench_assess as T  # noqa: E402
from rfloor import fobhgt, geo, scoring  # noqa: E402

REAL = HERE.parents[1] / "Content/GroundTruthData/RadarFloor/real"

C = dict(length_m=(580.0, 660.0), step_m=5.0, cruise_mps=12.0, nominal_agl_m=20.0, hide_floor_m=20.0, start_hidden_m=60.0, end_hidden_m=80.0,
         exposure=(0.20, 0.35), stretches=(1, 3), min_stretch_m=35.0, merge_gap_m=20.0, forced_floor_m=4.0, forced_max_frac=0.18,
         clear_min_m=3.5, r_min_m=12.0, standoff_m=(40.0, 900.0), site_step_m=20.0, antennas_street=(8.0, 16.0), antenna_roof=5.0, robust_move_m=8.0,
         robust_min=0.5, inner_m=600.0, enclosed_min=0.6, centroid_max_m=420.0, water_below_m=-34.0, building_above_m=1.0, box_m=1500.0, cell_m=2.5)
HIGHWAYS = {"primary", "secondary", "tertiary", "residential", "unclassified", "pedestrian", "living_street", "trunk", "primary_link",
            "secondary_link", "tertiary_link", "road"}


# ------------------------------------------------------------------ surface and street data

def load_world(surface, terrain):
    ss = T.load_site(str(surface), cell_m=C["cell_m"])
    st = T.load_site(str(terrain), cell_m=C["cell_m"])
    gs, gt = ss["grid"], st["grid"]
    hag = gs.z - gt.z
    return {"site": ss, "frame": ss["frame"], "gs": gs, "gt": gt, "hag": hag, "bld": hag > C["building_above_m"], "water": gt.z < C["water_below_m"]}


def dist_to(mask, rmax_cells, cell):
    """Distance (m) to the nearest True cell, capped at rmax_cells * cell (offset scan, numpy only)."""
    d = np.full(mask.shape, rmax_cells * cell, np.float32)
    ny, nx = mask.shape
    for dy in range(-rmax_cells, rmax_cells + 1):
        for dx in range(-rmax_cells, rmax_cells + 1):
            r = math.hypot(dx, dy) * cell
            if r > rmax_cells * cell or r == 0:
                continue
            ys, ye = max(0, -dy), min(ny, ny - dy)
            xs, xe = max(0, -dx), min(nx, nx - dx)
            src = mask[ys + dy:ye + dy, xs + dx:xe + dx]
            sub = d[ys:ye, xs:xe]
            np.minimum(sub, np.where(src, np.float32(r), np.float32(rmax_cells * cell)), out=sub)
    d[mask] = 0.0
    return d


class Cells:
    """Nearest-cell lookups on the ENU grid (x0, y0, cell)."""

    def __init__(self, grid, arr):
        self.g, self.a = grid, arr

    def at(self, x, y):
        i = np.clip(np.rint((np.asarray(y) - self.g.y0) / self.g.cell).astype(int), 0, self.a.shape[0] - 1)
        j = np.clip(np.rint((np.asarray(x) - self.g.x0) / self.g.cell).astype(int), 0, self.a.shape[1] - 1)
        return self.a[i, j]


def load_streets(path, frame):
    with gzip.open(path, "rb") as f:
        doc = json.loads(f.read())
    nodes, adj = {}, {}
    for w in doc["ways"]:
        if w.get("highway") not in HIGHWAYS or len(w["geom"]) < 2:
            continue
        ll = np.array(w["geom"])
        e, n, _ = frame.llh_to_enu(ll[:, 1], ll[:, 0], frame.h)
        pts = np.stack([e, n], axis=1)
        ids = [tuple(g) for g in w["geom"]]                      # a node is its (lon, lat) as OSM wrote it: ways sharing a node share the pair
        for k in range(len(ids) - 1):
            a, b = ids[k], ids[k + 1]
            if a == b:
                continue
            nodes[a], nodes[b] = pts[k], pts[k + 1]
            adj.setdefault(a, set()).add(b)
            adj.setdefault(b, set()).add(a)
    return nodes, adj


# ------------------------------------------------------------------ route generation

def heading(v):
    return math.atan2(v[0], v[1])


def turn_deg(h0, h1):
    return abs((math.degrees(h1 - h0) + 180.0) % 360.0 - 180.0)


def walk(nodes, adj, rng, start, target_len):
    path = [start]
    length = 0.0
    prev = None
    cur = start
    while length < target_len:
        opts = [n for n in adj[cur] if n != prev and n not in path]
        if prev is not None:
            h_in = heading(nodes[cur] - nodes[prev])
            opts = [n for n in opts if turn_deg(h_in, heading(nodes[n] - nodes[cur])) < 110.0]
        if not opts:
            return None
        if prev is not None:
            w = np.array([1.0 + 2.0 * (turn_deg(h_in, heading(nodes[n] - nodes[cur])) > 30.0) for n in opts])
        else:
            w = np.ones(len(opts))
        nxt = opts[int(rng.choice(len(opts), p=w / w.sum()))]
        length += float(np.hypot(*(nodes[nxt] - nodes[cur])))
        path.append(nxt)
        prev, cur = cur, nxt
    return np.array([nodes[n] for n in path])


def target_path(nodes, adj, target_keys, rng, length_range, sigma=0.35, limit=900.0, inner_m=700.0):
    """Target mode (Glass Canyon): one candidate route as a shortest path on the street graph with randomly perturbed edge lengths. A target-side node is
    picked at random, a start node at street distance length_range from it, and the path start -> target is returned (None when no start node exists)."""
    import heapq
    noise = {}

    def weight(u, v):
        k = (u, v) if u < v else (v, u)
        if k not in noise:
            noise[k] = math.exp(rng.normal(0.0, sigma))
        return float(np.hypot(*(nodes[u] - nodes[v]))) * noise[k]

    target = target_keys[int(rng.integers(len(target_keys)))]
    dist, prev, pq = {target: 0.0}, {}, [(0.0, 0, target)]
    n = 1
    while pq:
        d, _, u = heapq.heappop(pq)
        if d > dist.get(u, 1.0e18):
            continue
        if d > limit:
            break
        for v in adj[u]:
            nd = d + weight(u, v)
            if nd < dist.get(v, 1.0e18):
                dist[v] = nd
                prev[v] = u
                heapq.heappush(pq, (nd, n, v))
                n += 1
    starts = [k for k, d in dist.items() if length_range[0] <= d <= length_range[1] and abs(nodes[k][0]) < inner_m and abs(nodes[k][1]) < inner_m]
    if not starts:
        return None
    path = [starts[int(rng.integers(len(starts)))]]
    while path[-1] != target:
        path.append(prev[path[-1]])
    return np.array([nodes[k] for k in path])


def resample(poly, step):
    seg = np.hypot(*np.diff(poly, axis=0).T)
    s = np.concatenate([[0.0], np.cumsum(seg)])
    t = np.arange(0.0, s[-1] + 1e-9, step)
    return np.stack([np.interp(t, s, poly[:, 0]), np.interp(t, s, poly[:, 1])], axis=1)


def cut(poly, length):
    seg = np.hypot(*np.diff(poly, axis=0).T)
    s = np.concatenate([[0.0], np.cumsum(seg)])
    if s[-1] < length:
        return None
    i = int(np.searchsorted(s, length))
    f = (length - s[i - 1]) / max(seg[i - 1], 1e-9)
    end = poly[i - 1] + f * (poly[i] - poly[i - 1])
    return np.vstack([poly[:i], end])


def smooth(pts, sigma_m, step):
    k = int(round(3 * sigma_m / step))
    w = np.exp(-0.5 * (np.arange(-k, k + 1) * step / sigma_m) ** 2)
    w /= w.sum()
    pad = np.vstack([2 * pts[0] - pts[k:0:-1], pts, 2 * pts[-1] - pts[-2:-k - 2:-1]])     # reflect through the end points
    out = np.stack([np.convolve(pad[:, 0], w, mode="valid"), np.convolve(pad[:, 1], w, mode="valid")], axis=1)
    return out


def tangents(pts):
    t = np.gradient(pts, axis=0)
    return t / np.maximum(np.hypot(t[:, 0], t[:, 1]), 1e-9)[:, None]


def recentre(pts, free, max_shift=5.0, reach=14.0):
    """Move each point sideways to the middle of the free span (no building cell) that contains it; bounded and smoothed."""
    t = tangents(pts)
    n = np.stack([-t[:, 1], t[:, 0]], axis=1)
    offs = np.arange(-reach, reach + 0.1, 1.0)
    shift = np.zeros(len(pts))
    for i, (p, nn) in enumerate(zip(pts, n)):
        q = p[None, :] + offs[:, None] * nn[None, :]
        fr = free.at(q[:, 0], q[:, 1])
        c = len(offs) // 2
        if not fr[c]:
            idx = np.nonzero(fr)[0]
            if idx.size == 0:
                continue
            c = int(idx[np.argmin(np.abs(idx - c))])
        lo = c
        while lo > 0 and fr[lo - 1]:
            lo -= 1
        hi = c
        while hi < len(offs) - 1 and fr[hi + 1]:
            hi += 1
        shift[i] = np.clip(0.5 * (offs[lo] + offs[hi]), -max_shift, max_shift)
    k = 5
    shift = np.convolve(np.pad(shift, k, mode="edge"), np.ones(2 * k + 1) / (2 * k + 1), mode="valid")
    return pts + shift[:, None] * n


def shape_route(poly, free, step):
    r = resample(poly, 2.5)
    r = smooth(r, 6.0, 2.5)
    r = recentre(r, free)
    r = smooth(r, 8.0, 2.5)
    return resample(r, step)


def enclosure(pts, hag, reach=20.0, wall_m=15.0):
    """Share of route points with a wall (building of at least wall_m above ground) within `reach` metres on BOTH sides of the heading."""
    t = tangents(pts)
    n = np.stack([-t[:, 1], t[:, 0]], axis=1)
    sides = []
    for sgn in (1.0, -1.0):
        hit = np.zeros(len(pts), bool)
        for r in np.arange(3.0, reach + 0.1, 2.0):
            q = pts + sgn * r * n
            hit |= hag.at(q[:, 0], q[:, 1]) >= wall_m
        sides.append(hit)
    return float((sides[0] & sides[1]).mean())


def bends(pts, step, window_m=30.0, min_deg=35.0):
    """Number of turns: runs where the heading changes by at least `min_deg` within `window_m` (same sign), counted once."""
    h = np.unwrap(np.arctan2(*np.diff(pts, axis=0).T[::-1])[::1])
    h = np.unwrap(np.arctan2(np.diff(pts[:, 0]), np.diff(pts[:, 1])))
    w = max(1, int(round(window_m / step)))
    dh = np.degrees(h[w:] - h[:-w])
    big = np.abs(dh) >= min_deg
    count, signs = 0, []
    for a, b in scoring.runs(big):
        s = np.sign(dh[a:a + b][np.argmax(np.abs(dh[a:a + b]))])
        count += 1
        signs.append(int(s))
    return count, signs


# ------------------------------------------------------------------ pattern

def pattern(f, loose=False):
    step = C["step_m"]
    hide = C["hide_floor_m"] * (0.8 if loose else 1.0)
    sh, eh = int(C["start_hidden_m"] / step), int(C["end_hidden_m"] / step)
    if f[:sh].min() < hide or f[-eh:].min() < hide:
        return None
    low = f < C["hide_floor_m"]
    frac = float(low.mean())
    lo, hi = (0.12, 0.45) if loose else C["exposure"]
    if not lo <= frac <= hi:
        return None
    forced = float((f < C["forced_floor_m"]).mean())
    if forced > C["forced_max_frac"] * (1.6 if loose else 1.0):
        return None
    merged, gap = [], int(C["merge_gap_m"] / step)
    for a, b in scoring.runs(low):
        if merged and a - (merged[-1][0] + merged[-1][1]) < gap:
            merged[-1] = (merged[-1][0], a + b - merged[-1][0])
        else:
            merged.append((a, b))
    if any(b * step < C["min_stretch_m"] * (0.6 if loose else 1.0) for a, b in merged):
        return None
    nlo, nhi = (1, 4) if loose else C["stretches"]
    if not nlo <= len(merged) <= nhi:
        return None
    hidden = f[~low]
    score = (-abs(frac - 0.275) * 4.0 + 0.3 * (len(merged) >= 2) - 2.0 * forced + 0.01 * min(float(np.median(hidden)), 60.0))
    return score, {"exposed_fraction": round(frac, 3), "stretches": len(merged), "stretch_s_m": [[a * step, (a + b) * step] for a, b in merged],
                   "forced_fraction": round(forced, 3), "floor_agl_min_m": round(float(f.min()), 1), "hidden_floor_median_m": round(float(np.median(hidden)), 1)}


def candidate_sites(world, pts, rng):
    gs, hag = world["gs"], world["hag"]
    st = C["site_step_m"]
    cx, cy = pts.mean(axis=0)
    xs = np.arange(cx - C["standoff_m"][1], cx + C["standoff_m"][1] + 1, st)
    ys = np.arange(cy - C["standoff_m"][1], cy + C["standoff_m"][1] + 1, st)
    X, Y = np.meshgrid(xs, ys)
    ok = gs.contains(X, Y) & gs.contains(X + 40, Y + 40) & gs.contains(X - 40, Y - 40)
    X, Y = X[ok], Y[ok]
    wat = Cells(gs, world["water"]).at(X, Y)
    hg = Cells(gs, hag).at(X, Y)
    dmin = np.min(np.hypot(X[:, None] - pts[None, ::6, 0], Y[:, None] - pts[None, ::6, 1]), axis=1)
    keep = ~wat & (dmin >= C["standoff_m"][0]) & (dmin <= C["standoff_m"][1])
    sites = []
    for x, y, h in zip(X[keep], Y[keep], hg[keep]):
        if h > C["building_above_m"]:
            if h >= 8.0:
                sites.append((float(x), float(y), C["antenna_roof"]))
        else:
            for ant in C["antennas_street"]:
                sites.append((float(x), float(y), ant))
    if len(sites) > 2400:
        sites = [sites[i] for i in sorted(rng.choice(len(sites), 2400, replace=False))]
    return sites


def robust_share(grid, site, ant, seg):
    ok = 0
    for a in np.linspace(0, 2 * math.pi, 8, endpoint=False):
        s2 = (site[0] + C["robust_move_m"] * math.cos(a), site[1] + C["robust_move_m"] * math.sin(a))
        f = D.floor_profile(grid, s2, ant, seg, geo.EARTH_RADIUS_M)
        ok += pattern(f, loose=True) is not None
    return ok / 8.0


# ------------------------------------------------------------------ design

def design(args):
    world = load_world(args.surface, args.terrain)
    gs, frame = world["gs"], world["frame"]
    free = Cells(gs, ~world["bld"])
    water = Cells(gs, world["water"])
    edist = Cells(gs, dist_to(world["bld"], 16, gs.cell))
    hagc = Cells(gs, world["hag"])
    nodes, adj = load_streets(args.streets, frame)
    print("street graph: %d nodes" % len(nodes), file=sys.stderr, flush=True)
    end_near = getattr(args, "end_near", None)
    if end_near:
        # Target mode (2026-11-29, Glass Canyon scan target): instead of a random walk, every candidate is a shortest path on the street graph, with
        # randomly perturbed edge lengths for variety, from a street node at about route length away TO a street node near the target, so every route
        # ENDS at the target. Everything downstream (geometry filters, radar site search, scoring) is unchanged.
        tx, ty = end_near
        keys = [k for k, p in nodes.items() if math.hypot(p[0] - tx, p[1] - ty) <= args.end_radius and not water.at(p[0], p[1]) and len(adj[k]) >= 2]
        if not keys:
            raise SystemExit("no street node within %.0f m of the requested end %s" % (args.end_radius, end_near))
        print("target mode: %d street nodes within %.0f m of ENU (%.0f, %.0f)" % (len(keys), args.end_radius, tx, ty), file=sys.stderr, flush=True)
    else:
        keys = [k for k, p in nodes.items() if abs(p[0]) < C["inner_m"] and abs(p[1]) < C["inner_m"] and not water.at(p[0], p[1])]
    centroid_max = args.centroid_max if getattr(args, "centroid_max", None) else C["centroid_max_m"]
    enclosed_min = args.enclosed_min if getattr(args, "enclosed_min", None) is not None else C["enclosed_min"]
    bends_min = args.bends_min if getattr(args, "bends_min", None) is not None else 3
    rng = np.random.default_rng(getattr(args, "seed", None) or 20261113)
    step = C["step_m"]
    good, seen = [], set()
    t0 = time.time()
    for it in range(args.walks):
        if end_near:
            raw = target_path(nodes, adj, keys, rng, (C["length_m"][0] - 40.0, C["length_m"][1] + 40.0))
            if raw is None:
                continue
        else:
            start = keys[int(rng.integers(len(keys)))]
            raw = walk(nodes, adj, rng, start, C["length_m"][1] + 40.0)
            if raw is None:
                continue
            L = float(rng.uniform(*C["length_m"]))
            raw = cut(raw, L)
            if raw is None:
                continue
        seg = shape_route(raw, free, step)
        if len(seg) < 100 or np.abs(seg).max() > C["inner_m"] + 100 or water.at(seg[:, 0], seg[:, 1]).any():
            continue
        length = float(np.sum(np.hypot(*np.diff(seg, axis=0).T)))
        if not C["length_m"][0] - 20 <= length <= C["length_m"][1] + 20:
            continue
        clear = edist.at(seg[:, 0], seg[:, 1])
        if clear.min() < C["clear_min_m"] or np.percentile(clear, 10) < 5.0:
            continue
        rmin = scoring.min_bend_radius(seg, 20.0)
        if rmin < C["r_min_m"]:
            continue
        # no loop back on itself
        d = np.hypot(seg[:, None, 0] - seg[None, :, 0], seg[:, None, 1] - seg[None, :, 1])
        idx = np.abs(np.arange(len(seg))[:, None] - np.arange(len(seg))[None, :])
        if (d[idx > 14] < 25.0).any():
            continue
        nb, signs = bends(seg, step)
        if nb < bends_min:
            continue
        key = (round(seg[0, 0] / 10), round(seg[0, 1] / 10), round(seg[-1, 0] / 10), round(seg[-1, 1] / 10))
        if key in seen:
            continue
        seen.add(key)
        enc = enclosure(seg, hagc)
        if enc < enclosed_min:
            continue
        cen = float(np.hypot(*seg.mean(axis=0)))
        if cen > centroid_max:
            continue
        mixed = len(set(signs)) > 1
        geo_score = (0.1 * min(nb, 6) + 0.3 * mixed + 0.02 * min(float(clear.mean()), 15.0) + 0.01 * min(rmin, 30.0) + 1.0 * enc - 0.001 * cen)
        good.append((geo_score, seg, nb, rmin, float(clear.min()), length))
    print("walks %d: %d geometric candidates (%.0f s)" % (args.walks, len(good), time.time() - t0), file=sys.stderr, flush=True)
    good.sort(key=lambda t: -t[0])
    best = []
    for k, (gsc, seg, nb, rmin, cmin, length) in enumerate(good[:args.routes]):
        sites = candidate_sites(world, seg, rng)
        coarse = seg[::2]
        hits = []
        for (x, y, ant) in sites:
            f = D.floor_profile(gs, (x, y), ant, coarse, geo.EARTH_RADIUS_M)
            if (f[:6] < 14.0).any() or (f[-8:] < 14.0).any():                  # coarse screen: the hidden ends (30 m and 40 m at half the stations)
                continue
            frac = float((f < C["hide_floor_m"]).mean())
            if not 0.12 <= frac <= 0.45:
                continue
            ff = D.floor_profile(gs, (x, y), ant, seg, geo.EARTH_RADIUS_M)
            r = pattern(ff)
            if r:
                hits.append((r[0], (x, y), ant, r[1]))
        hits.sort(key=lambda t: -t[0])
        for sc, st, ant, det in hits[:3]:
            rs = robust_share(gs, st, ant, seg)
            if rs >= C["robust_min"]:
                best.append((sc + 0.8 * rs + gsc, seg, st, ant, det, rs, nb, rmin, cmin, length))
                break
        print("route %d/%d: sites %d, hits %d, kept %d" % (k + 1, min(len(good), args.routes), len(sites), len(hits), len(best)), file=sys.stderr, flush=True)
    if not best:
        raise SystemExit("no route meets the pattern; relax C or widen the search")
    best.sort(key=lambda t: -t[0])
    if end_near:
        # Target mode: write the next best candidates beside the chosen one (<out>.alt1.json ...) so the picture of each can be compared by eye.
        for alt in range(1, min(len(best), 6)):
            a_score, a_seg, a_st, a_ant, a_det, a_rs, a_nb, a_rmin, a_cmin, a_length = best[alt]
            a_cfg = make_config(world, args, a_seg, a_st, a_ant, a_det, a_rs, a_nb, a_rmin, a_cmin, a_length)
            Path(str(args.out) + ".alt%d.json" % alt).write_text(json.dumps(a_cfg, indent=1) + "\n")
            print("alt%d: score %.2f length %.0f m site %s ant %.0f exposed %.3f stretches %s" % (alt, a_score, a_length, [round(a_st[0]), round(a_st[1])], a_ant,
                  a_det["exposed_fraction"], a_det["stretch_s_m"]), file=sys.stderr, flush=True)
    score, seg, st, ant, det, rs, nb, rmin, cmin, length = best[0]
    cfg = make_config(world, args, seg, st, ant, det, rs, nb, rmin, cmin, length)
    Path(args.out).write_text(json.dumps(cfg, indent=1) + "\n")
    print(json.dumps({"mission_id": args.mission_id, "candidates": len(best), "length_m": round(length), "bends": nb, "min_radius_m": round(rmin, 1),
                      "min_clearance_m": round(cmin, 1), "robust_moves_of_8": rs * 8, "pattern": det, "site_enu": [round(st[0]), round(st[1])],
                      "antenna_m": ant, "radar_on_roof": bool(Cells(gs, world['hag']).at(st[0], st[1]) > C["building_above_m"])}, indent=1))
    return 0


def make_config(world, args, seg, st, ant, det, rs, nb, rmin, cmin, length):
    frame, gs = world["frame"], world["gs"]
    site = world["site"]
    ll = T.enu_to_lonlat(site, seg)
    rg = float(gs.sample(*st))
    rla, rlo, _ = frame.enu_to_llh(st[0], st[1], rg - frame.h)
    dem_t = fobhgt.read(args.terrain)
    clat, clon = (dem_t.north + dem_t.south) / 2.0, (dem_t.east + dem_t.west) / 2.0
    origin_h = round(float(dem_t.sample(clon, clat)), 2)       # terrain (not rooftop) height at the box centre
    return {
        "mission_id": args.mission_id, "aircraft_id": "LANTERN", "illustrative": True,
        "description": "LANTERN street-canyon run through Lower Manhattan (Cesium World Terrain + OpenStreetMap building heights, 2.5 m). ILLUSTRATIVE.",
        "terrain": {"kind": "fobhgt1", "path": MM.T_rel_path(args.surface, HERE / "missions" / "x.json")},
        "box": {"size_m": C["box_m"], "cell_m": C["cell_m"], "center_lat": round(float(clat), 6), "center_lon": round(float(clon), 6)},
        "origin_height_m": origin_h,
        "radar": {"lat": round(float(rla), 6), "lon": round(float(rlo), 6), "antenna_height_m": ant, "max_range_m": None},
        "curvature": {"earth_radius_m": 6371000, "refraction_k": 0.0},
        "mesh": {"cell_m": 5.0, "lod_factor": 4, "agl_ref_m": 60},
        "route": {"polyline_lonlat": [[round(float(x), 6), round(float(y), 6)] for x, y in ll], "step_m": C["step_m"], "agl_m": C["nominal_agl_m"],
                  "cruise_speed_mps": C["cruise_mps"], "lateral_clearance_m": 8.0},
        "start": {"lon": round(float(ll[0, 0]), 6), "lat": round(float(ll[0, 1]), 6), "note": "hidden start in the street canyon"},
        "goal": {"lon": round(float(ll[-1, 0]), 6), "lat": round(float(ll[-1, 1]), 6), "note": "end of the route, in the street"},
        "relay": {"lon": round(float(ll[-1, 0]), 6), "lat": round(float(ll[-1, 1]), 6),
                  "note": "street level at the route end; the relay is a marker in the street, check clearance against the picture"},
        "corridor": {"levels_agl_m": [3.0, 9.0, 20.0], "station_m": 5.0, "scan_step_m": 2.5, "reach_m": 120.0, "wall_window_m": 60.0,
                     "assist": {"warn_s": 2.4, "alert_s": 1.2, "near_miss_s": 0.5, "restitution": 0.3, "speed_loss": 0.15}},
        "par_time_s": round(length / C["cruise_mps"], 1),
        "_design": {"mode": "canyon_street_run", "route_length_m": round(length, 1), "site_enu_in_raster_frame": [round(st[0], 1), round(st[1], 1)],
                    "radar_ground_m": round(rg, 1), "pattern": det, "robust_moves_of_8": rs * 8, "bends_35deg_in_30m": nb,
                    "min_radius_m": round(rmin, 1), "min_building_clearance_m": round(cmin, 1)},
    }


def baked_report(mission_id):
    import csv
    d = REAL / mission_id
    rows = list(csv.DictReader(open(d / ("%s_route_profile.csv" % mission_id))))
    step = float(rows[1]["s_m"]) - float(rows[0]["s_m"])
    fl = np.array([float(r["floor_agl_m"]) for r in rows])
    ll = np.array([[float(r["lon"]), float(r["lat"])] for r in rows])
    m_lat = 111132.0
    m_lon = 111320.0 * math.cos(math.radians(ll[:, 1].mean()))
    seg = np.stack([(ll[:, 0] - ll[0, 0]) * m_lon, (ll[:, 1] - ll[0, 1]) * m_lat], axis=1)
    length = float(np.sum(np.hypot(*np.diff(seg, axis=0).T)))
    low = fl < C["nominal_agl_m"]
    nb, _ = bends(seg, step)
    hdr = json.loads((d / ("%s_floor.json" % mission_id)).read_text())
    ground = fobhgt.read(d / ("%s_ground.fobhgt" % mission_id))
    bld = np.array([float(r["wall_clearance_m"]) for r in rows])
    return {"length_m": round(length), "par_s_at_12mps": round(length / C["cruise_mps"], 1), "bends_35deg_in_30m": nb,
            "min_radius_m": round(scoring.min_bend_radius(seg, 20.0), 1), "exposed_fraction_at_20m": round(float(low.mean()), 3),
            "stretches_ge_30m": [(a * step, (a + b) * step) for a, b in scoring.runs(low) if b * step >= 30.0],
            "forced_fraction_floor_under_4m": round(float((fl < C["forced_floor_m"]).mean()), 3), "floor_agl_min_m": round(float(fl.min()), 1),
            "floor_agl_median_hidden_m": round(float(np.median(fl[~low])), 1) if (~low).any() else None,
            "wall_clearance_min_m_vs_highest_within_8m": round(float(bld.min()), 1), "grid": hdr["grid"]["columns"],
            "ground_m_range": [round(float(ground.data.min()), 1), round(float(ground.data.max()), 1)]}


def main(argv=None):
    p = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    sub = p.add_subparsers(dest="cmd", required=True)
    d = sub.add_parser("design")
    d.add_argument("--surface", required=True)
    d.add_argument("--terrain", required=True)
    d.add_argument("--streets", required=True)
    d.add_argument("--mission-id", required=True)
    d.add_argument("--out", required=True)
    d.add_argument("--walks", type=int, default=4000)
    d.add_argument("--routes", type=int, default=40)
    d.add_argument("--end-near", type=float, nargs=2, metavar=("EAST_M", "NORTH_M"), default=None,
                   help="target mode: every route ENDS at a street node near this point (ENU metres in the raster frame)")
    d.add_argument("--end-radius", type=float, default=80.0, help="target mode: how far from --end-near the end node may be (m)")
    d.add_argument("--enclosed-min", type=float, default=None, help="override the minimum enclosure share (default 0.6; wide boulevards need less)")
    d.add_argument("--bends-min", type=int, default=None, help="override the minimum number of 35 degree bends (default 3)")
    d.add_argument("--centroid-max", type=float, default=None, help="override the route-centroid distance limit from the box centre (m)")
    d.add_argument("--seed", type=int, default=None, help="random seed (default 20261113)")
    r = sub.add_parser("report")
    r.add_argument("--mission-id", required=True)
    a = p.parse_args(argv)
    if a.cmd == "design":
        return design(a)
    print(json.dumps(baked_report(a.mission_id), indent=1))
    return 0


if __name__ == "__main__":
    sys.exit(main())
