"""Street-level ground for TR-01 GLASS CANYON (real_lantern_manhattan): a de-lumped ground mesh, a painted OSM ground texture, the
Cesium clip outline and 3D street-prop placements, for the land near the DUMBO -> Manhattan Bridge -> Two Bridges route.

  python -B Tools/street_scene/build_street_scene.py [--offline] [--mission real_lantern_manhattan] [--out DIR] [--px 0.25]

Writes into Content/GroundTruthData/StreetScene/<mission>/ (see README.md next to this script):
  ground.glb, ground_albedo.png, ground_rough.png, ground_preview.png, props_debug.png, clip.json, props.json, manifest.json,
  osm_overpass.json.gz (the raw OSM cache; --offline reuses it).

Picture only: nothing here is for flight, collision or the radar floor.
Heights: Cesium World Terrain raster (nyc_midtown_cwt_4800m_5m.fobhgt). Map data (c) OpenStreetMap contributors (ODbL 1.0).
"""
import argparse
import gzip
import hashlib
import json
import math
import os
import sys
import time
from collections import deque

import numpy as np
from PIL import Image, ImageDraw, ImageFilter

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, os.path.join(ROOT, "Tools", "radar_floor"))
sys.path.insert(0, HERE)
from rfloor import fobhgt, geo  # noqa: E402
import ss_osm  # noqa: E402
import ss_paint as P  # noqa: E402

# ------------------------------------------------------------------ configuration
FRAME_LAT, FRAME_LON, FRAME_H = 40.722, -73.9905, -22.896     # mission origin / mesh_origin / floor anchor
EXT = dict(e0=-550.0, e1=450.0, n0=-2400.0, n1=-1000.0)         # ENU metres
GRID_M = 4.0                     # mesh grid
LAND_MIN_H = -33.9               # ellipsoidal m; the East River is flat at about -34.36
MIN_LAND_COMPONENT_M2 = 1500.0
BUILDING_DILATE_M = 6.0          # footprint + this = DEM unreliable (follows buildings)
ELEVATED_PAD_M = 4.0             # bridge / viaduct way half width + this = DEM unreliable (follows the deck)
STREET_KEEP_M = 0.5              # on reliable street cells stay within this of the DEM
LIFT_M = 0.15                    # above the de-lumped surface (z-fight margin over Cesium at the clip edge)
SKIRT_M = 2.0
CLIP_INSET_M = 1.0
CLIP_SIMPLIFY_M = 1.5
OSM_BBOX = (40.7000, -73.9980, 40.7140, -73.9845)   # s, w, n, e
CORRIDOR_M = 6.0
CANOPY_R_M = 4.0
ATTRIB_OSM = "© OpenStreetMap contributors (ODbL 1.0)"
ATTRIB_HEIGHTS = "Cesium World Terrain"

DRIVE = {"motorway", "trunk", "primary", "secondary", "tertiary", "unclassified", "residential", "living_street", "service",
         "motorway_link", "trunk_link", "primary_link", "secondary_link", "tertiary_link", "road", "busway"}
STREET = {"primary", "secondary", "tertiary", "unclassified", "residential", "living_street", "trunk"}
PARK_CLASSES = {"primary", "secondary", "tertiary", "unclassified", "residential", "living_street"}
MARK_CLASSES = {"motorway", "trunk", "primary", "secondary", "tertiary", "unclassified", "residential"}
LANE_W, PARK_W = 3.3, 2.4
WIDTH_RANGE = {"motorway": (7, 16), "trunk": (7, 16), "primary": (11, 21), "secondary": (9, 18), "tertiary": (8, 15),
               "unclassified": (6, 12), "residential": (7.5, 12), "living_street": (5, 9), "road": (6, 10), "busway": (4, 8)}
SIDEWALK_W = {"primary": 4.5, "secondary": 4.5, "tertiary": 4.0, "residential": 3.5, "unclassified": 3.0, "living_street": 3.0,
              "trunk": 3.0, "road": 3.0}

PROP_TYPES = {
    "car_sedan": {"length_m": 4.8, "width_m": 1.85, "height_m": 1.45},
    "car_suv": {"length_m": 4.9, "width_m": 1.95, "height_m": 1.75},
    "taxi": {"length_m": 4.9, "width_m": 1.9, "height_m": 1.6, "note": "NYC yellow cab"},
    "van": {"length_m": 5.4, "width_m": 2.0, "height_m": 2.1},
    "box_truck": {"length_m": 8.0, "width_m": 2.5, "height_m": 3.4},
    "bus": {"length_m": 12.2, "width_m": 2.6, "height_m": 3.2},
    "tree_plane": {"height_m": 11.0, "canopy_radius_m": 4.0, "note": "London plane, the default NYC street tree"},
    "tree_locust": {"height_m": 11.0, "canopy_radius_m": 4.0, "note": "honey locust (OSM genus Gleditsia)"},
    "tree_park": {"height_m": 11.0, "canopy_radius_m": 4.0, "note": "generic park tree (procedural fill where OSM has none)"},
    "street_lamp": {"height_m": 9.0, "note": "yaw = the direction the lamp arm points (towards the road)"},
    "traffic_signal": {"height_m": 6.0, "note": "corner pole; yaw = the direction the signal heads face (towards approaching drivers)"},
}


def is_campus(tags):
    """NYCHA-style housing campuses (OSM landuse=residential named '... Houses'): lawns between the towers, not paved lots."""
    return tags.get("landuse") == "residential" and tags.get("name", "").endswith("Houses")


def log(*a):
    print("[street_scene %s]" % time.strftime("%H:%M:%S"), *a, flush=True)


def sha256_file(path):
    return ss_osm.file_sha256(path)


# ------------------------------------------------------------------ geometry helpers

def seg_dist(pts, segs_a, segs_b):
    """Distance from each point (N,2) to the nearest of the segments a->b (M,2). Chunked."""
    pts = np.asarray(pts, float).reshape(-1, 2)
    out = np.full(len(pts), np.inf)
    d = segs_b - segs_a
    dd = np.maximum((d * d).sum(1), 1e-12)
    for i in range(0, len(pts), 4096):
        p = pts[i:i + 4096, None, :]
        t = np.clip(((p - segs_a[None]) * d[None]).sum(2) / dd[None], 0, 1)
        q = segs_a[None] + t[..., None] * d[None]
        out[i:i + 4096] = np.sqrt(((p - q) ** 2).sum(2)).min(1)
    return out


def resample(xy, step):
    """Polyline -> samples every `step` metres: points (M,2), arclength (M,), unit tangent (M,2)."""
    xy = np.asarray(xy, float)
    seg = np.hypot(*(xy[1:] - xy[:-1]).T)
    keep = np.concatenate([[True], seg > 1e-6])
    xy = xy[keep]
    if len(xy) < 2:
        return np.zeros((0, 2)), np.zeros(0), np.zeros((0, 2))
    seg = np.hypot(*(xy[1:] - xy[:-1]).T)
    s = np.concatenate([[0.0], np.cumsum(seg)])
    L = s[-1]
    n = max(2, int(math.ceil(L / step)) + 1)
    ss = np.linspace(0, L, n)
    x = np.interp(ss, s, xy[:, 0])
    y = np.interp(ss, s, xy[:, 1])
    pts = np.stack([x, y], 1)
    # tangent from a +-1 m central difference on the original polyline (smooth at vertices)
    a = np.stack([np.interp(np.maximum(ss - 1.0, 0), s, xy[:, 0]), np.interp(np.maximum(ss - 1.0, 0), s, xy[:, 1])], 1)
    b = np.stack([np.interp(np.minimum(ss + 1.0, L), s, xy[:, 0]), np.interp(np.minimum(ss + 1.0, L), s, xy[:, 1])], 1)
    t = b - a
    t /= np.maximum(np.hypot(t[:, 0], t[:, 1]), 1e-9)[:, None]
    return pts, ss, t


def arclengths(xy):
    seg = np.hypot(*(np.asarray(xy)[1:] - np.asarray(xy)[:-1]).T)
    return np.concatenate([[0.0], np.cumsum(seg)])


def point_at(xy, s_arr, s):
    x = np.interp(s, s_arr, xy[:, 0])
    y = np.interp(s, s_arr, xy[:, 1])
    a = max(0.0, s - 1.0)
    b = min(s_arr[-1], s + 1.0)
    t = np.array([np.interp(b, s_arr, xy[:, 0]) - np.interp(a, s_arr, xy[:, 0]), np.interp(b, s_arr, xy[:, 1]) - np.interp(a, s_arr, xy[:, 1])])
    t /= max(1e-9, math.hypot(*t))
    return np.array([x, y]), t


def right_of(t):
    return np.array([t[1], -t[0]]) if np.ndim(t) == 1 else np.stack([t[:, 1], -t[:, 0]], 1)


def heading_deg(v):
    return math.degrees(math.atan2(v[0], v[1])) % 360.0


def intervals_minus(L, cuts):
    """[0, L] minus the union of (a, b) cuts -> list of (a, b)."""
    cuts = sorted((max(0.0, a), min(L, b)) for a, b in cuts if b > 0 and a < L)
    out, cur = [], 0.0
    for a, b in cuts:
        if a > cur:
            out.append((cur, a))
        cur = max(cur, b)
    if cur < L:
        out.append((cur, L))
    return out


def ring_area(r):
    r = np.asarray(r)
    return 0.5 * float(np.sum(r[:-1, 0] * r[1:, 1] - r[1:, 0] * r[:-1, 1]) + r[-1, 0] * r[0, 1] - r[0, 0] * r[-1, 1])


def dp_simplify(pts, tol):
    """Douglas-Peucker on an open polyline (N,2)."""
    pts = np.asarray(pts)
    if len(pts) < 3:
        return pts
    keep = np.zeros(len(pts), bool)
    keep[0] = keep[-1] = True
    stack = [(0, len(pts) - 1)]
    while stack:
        i, j = stack.pop()
        if j <= i + 1:
            continue
        a, b = pts[i], pts[j]
        d = b - a
        L = math.hypot(*d)
        seg = pts[i + 1:j]
        if L < 1e-9:
            dist = np.hypot(*(seg - a).T)
        else:
            dist = np.abs(d[0] * (seg[:, 1] - a[1]) - d[1] * (seg[:, 0] - a[0])) / L
        k = int(np.argmax(dist))
        if dist[k] > tol:
            keep[i + 1 + k] = True
            stack += [(i, i + 1 + k), (i + 1 + k, j)]
    return pts[keep]


def dp_ring(ring, tol):
    ring = np.asarray(ring)
    # split the closed ring at two far-apart vertices so DP keeps it closed
    k = int(np.argmax(np.hypot(*(ring - ring[0]).T)))
    a = dp_simplify(np.vstack([ring[:k + 1]]), tol)
    b = dp_simplify(np.vstack([ring[k:], ring[:1]]), tol)
    return np.vstack([a[:-1], b[:-1]])


# ------------------------------------------------------------------ ground

def build_ground(frame, dem, bld_rings, canvas_1m, elevated=()):
    """Height grid on mesh nodes (row 0 = north), land mask, de-lumped heights. Returns dict."""
    e = np.arange(EXT["e0"], EXT["e1"] + 1e-6, GRID_M)
    n = np.arange(EXT["n1"], EXT["n0"] - 1e-6, -GRID_M)
    E, N = np.meshgrid(e, n)
    lat, lon, _ = frame.enu_to_llh(E, N, 0.0)
    habs = dem.sample(lon, lat)
    if not np.all(np.isfinite(habs)):
        raise SystemExit("DEM does not cover the street-scene extent")
    # buildings (dilated) at 1 m -> unreliable nodes
    img, dr = canvas_1m.new()
    for r in bld_rings:
        canvas_1m.poly(dr, r)
    bmask = canvas_1m.finish(img) > 0.25
    k = int(round(BUILDING_DILATE_M)) * 2 + 1
    dil = np.asarray(Image.fromarray((bmask * 255).astype(np.uint8)).filter(ImageFilter.MaxFilter(k))) > 0
    # elevated roads / rail (bridge, viaduct, layer > 0): the DEM follows the deck there too
    img, dr = canvas_1m.new()
    for xy, w in elevated:
        canvas_1m.polyline(dr, xy, w + 2 * ELEVATED_PAD_M)
    dil |= canvas_1m.finish(img) > 0.25
    near_bld = canvas_1m.sample(dil, E, N)
    in_bld = canvas_1m.sample(bmask, E, N)
    land = habs >= LAND_MIN_H
    reliable = land & ~near_bld
    # harmonic fill of the unreliable / water nodes from the reliable street nodes
    h = habs.astype(np.float64).copy()
    known = reliable.copy()
    # first a quick masked-average flood so the iteration starts close
    hk = np.where(known, h, 0.0)
    wk = known.astype(np.float64)
    filled = known.copy()
    hf = h.copy()
    for _ in range(400):
        if filled.all():
            break
        s = box3(np.where(filled, hf, 0.0))
        c = box3(filled.astype(np.float64))
        new = (~filled) & (c > 0)
        hf[new] = s[new] / c[new]
        filled |= new
    for _ in range(1500):
        avg = 0.25 * (np.roll(hf, 1, 0) + np.roll(hf, -1, 0) + np.roll(hf, 1, 1) + np.roll(hf, -1, 1))
        avg[0, :], avg[-1, :], avg[:, 0], avg[:, -1] = hf[0, :], hf[-1, :], hf[:, 0], hf[:, -1]
        hf = np.where(known, h, avg)
    # gentle smoothing (about 4 m), then hold open streets within STREET_KEEP_M of the DEM
    hs = hf.copy()
    for _ in range(3):
        hs = box3(hs) / 9.0
    hs = np.where(reliable, habs + np.clip(hs - habs, -STREET_KEEP_M, STREET_KEEP_M), hs)
    hs2 = box3(hs) / 9.0
    hs = np.where(reliable, habs + np.clip(hs2 - habs, -STREET_KEEP_M, STREET_KEEP_M), hs2)
    # absolute -> frame up (exact ENU of the ground point)
    up = frame.llh_to_enu(lat, lon, hs)[2]
    up_dem = frame.llh_to_enu(lat, lon, habs)[2]
    return dict(e=e, n=n, E=E, N=N, lat=lat, lon=lon, habs=habs, hs=hs, up=up + LIFT_M, up_dem=up_dem, land=land,
                reliable=reliable, near_bld=near_bld, in_bld=in_bld)


def box3(a):
    p = np.pad(a, 1, mode="edge")
    return sum(p[1 + dy:p.shape[0] - 1 + dy, 1 + dx:p.shape[1] - 1 + dx] for dy in (-1, 0, 1) for dx in (-1, 0, 1))


def cell_mask_from_land(land):
    cells = land[:-1, :-1] & land[1:, :-1] & land[:-1, 1:] & land[1:, 1:]
    lab, sizes = label4(cells)
    keep = np.zeros_like(cells)
    min_cells = MIN_LAND_COMPONENT_M2 / (GRID_M * GRID_M)
    for i, sz in enumerate(sizes):
        if sz >= min_cells:
            keep |= lab == i + 1
    # fill enclosed holes (not connected to the extent border): they would leave Cesium terrain poking through
    holes, hs = label4(~keep)
    nh = 0
    for i in range(len(hs)):
        m = holes == i + 1
        if not (m[0, :].any() or m[-1, :].any() or m[:, 0].any() or m[:, -1].any()):
            keep |= m
            nh += 1
    return keep, nh


def label4(mask):
    lab = np.zeros(mask.shape, np.int32)
    sizes = []
    H, W = mask.shape
    cur = 0
    for y0, x0 in zip(*np.nonzero(mask)):
        if lab[y0, x0]:
            continue
        cur += 1
        q = deque([(y0, x0)])
        lab[y0, x0] = cur
        cnt = 0
        while q:
            y, x = q.popleft()
            cnt += 1
            for yy, xx in ((y - 1, x), (y + 1, x), (y, x - 1), (y, x + 1)):
                if 0 <= yy < H and 0 <= xx < W and mask[yy, xx] and not lab[yy, xx]:
                    lab[yy, xx] = cur
                    q.append((yy, xx))
        sizes.append(cnt)
    return lab, sizes


def build_mesh(G, cells):
    """Vertices on the used grid nodes + vertical skirts along the outline. Returns pos (ENU), nor, uv, idx, stats."""
    e, n, up = G["e"], G["n"], G["up"]
    rows, cols = up.shape
    W = EXT["e1"] - EXT["e0"]
    H = EXT["n1"] - EXT["n0"]
    used = np.zeros((rows, cols), bool)
    cy, cx = np.nonzero(cells)
    for dy in (0, 1):
        for dx in (0, 1):
            used[cy + dy, cx + dx] = True
    vid = -np.ones((rows, cols), np.int64)
    vy, vx = np.nonzero(used)
    vid[vy, vx] = np.arange(len(vy))
    gy, gx = np.gradient(up, GRID_M)       # gy along rows (south), gx along columns (east)
    dzdn = -gy
    nor = np.stack([-gx, -dzdn, np.ones_like(up)], -1)
    nor /= np.linalg.norm(nor, axis=-1, keepdims=True)
    E, N = G["E"], G["N"]
    pos = np.stack([E[vy, vx], N[vy, vx], up[vy, vx]], 1)
    nrm = nor[vy, vx]
    uv = np.stack([(E[vy, vx] - EXT["e0"]) / W, (EXT["n1"] - N[vy, vx]) / H], 1)
    a = vid[cy, cx]           # NW
    b = vid[cy, cx + 1]       # NE
    c = vid[cy + 1, cx + 1]   # SE
    d = vid[cy + 1, cx]       # SW
    # CCW seen from above (+up): SW, SE, NE, NW ; alternate the diagonal for a less directional look
    alt = ((cy + cx) % 2) == 0
    t1 = np.where(alt[:, None], np.stack([d, c, b], 1), np.stack([d, c, a], 1))
    t2 = np.where(alt[:, None], np.stack([d, b, a], 1), np.stack([c, b, a], 1))
    idx = np.concatenate([t1, t2], 0).reshape(-1)
    pos_l, nor_l, uv_l, idx_l = [pos], [nrm], [uv], [idx]
    nv = len(pos)
    # skirts: every cell edge whose neighbour cell is not in the mesh
    padc = np.pad(cells, 1)
    skirt = 0
    for (dy, dx, n0, n1, out) in (
            (-1, 0, (0, 0), (0, 1), (0.0, 1.0)),    # north edge: NW -> NE, outward +n
            (1, 0, (1, 1), (1, 0), (0.0, -1.0)),    # south edge: SE -> SW
            (0, 1, (0, 1), (1, 1), (1.0, 0.0)),     # east edge: NE -> SE
            (0, -1, (1, 0), (0, 0), (-1.0, 0.0))):  # west edge: SW -> NW
        nb = padc[1 + cy + dy, 1 + cx + dx]
        sel = ~nb
        ys, xs = cy[sel], cx[sel]
        if not len(ys):
            continue
        p0 = np.stack([E[ys + n0[0], xs + n0[1]], N[ys + n0[0], xs + n0[1]], up[ys + n0[0], xs + n0[1]]], 1)
        p1 = np.stack([E[ys + n1[0], xs + n1[1]], N[ys + n1[0], xs + n1[1]], up[ys + n1[0], xs + n1[1]]], 1)
        q0, q1 = p0.copy(), p1.copy()
        q0[:, 2] -= SKIRT_M
        q1[:, 2] -= SKIRT_M
        k = len(ys)
        quad = np.stack([p0, p1, q1, q0], 1).reshape(-1, 3)
        pos_l.append(quad)
        nor_l.append(np.tile(np.array([out[0], out[1], 0.0]), (4 * k, 1)))
        uv_l.append(np.stack([(quad[:, 0] - EXT["e0"]) / W, (EXT["n1"] - quad[:, 1]) / H], 1))
        base = nv + 4 * np.arange(k)
        # orientation: normal of (p0, q0, q1) must point outward
        tri = np.stack([base, base + 3, base + 2, base, base + 2, base + 1], 1)
        v1 = quad[3::4] - quad[0::4]
        v2 = quad[2::4] - quad[0::4]
        fn = np.cross(v1, v2)
        flip = (fn[:, 0] * out[0] + fn[:, 1] * out[1]) < 0
        tri[flip] = tri[flip][:, [0, 2, 1, 3, 5, 4]]
        idx_l.append(tri.reshape(-1))
        nv += 4 * k
        skirt += k
    pos = np.concatenate(pos_l)
    return dict(pos=pos, nor=np.concatenate(nor_l), uv=np.concatenate(uv_l), idx=np.concatenate(idx_l).astype(np.uint32),
                top_tris=2 * len(cy), skirt_quads=skirt)


def write_glb(path, mesh, name, note):
    """Same conventions as Tools/osm_landmarks/gen_landmarks.write_glb (used by gen_hero.py): ENU (e, n, u) -> glTF (e, u, -n)
    metres, attributes POSITION, NORMAL, COLOR_0 (u8 normalized), TEXCOORD_0, uint32 indices, one node at the frame origin."""
    import struct
    p = mesh["pos"]
    pos = np.stack([p[:, 0], p[:, 2], -p[:, 1]], 1).astype("<f4")
    q = mesh["nor"]
    nor = np.stack([q[:, 0], q[:, 2], -q[:, 1]], 1).astype("<f4")
    col = np.full((len(pos), 4), 255, np.uint8)
    uv = mesh["uv"].astype("<f4")
    idx = mesh["idx"].astype("<u4")
    chunks = []

    def add(raw, target):
        while sum(len(c) for c in chunks) % 4:
            chunks.append(b"\0")
        off = sum(len(c) for c in chunks)
        chunks.append(raw)
        return {"buffer": 0, "byteOffset": off, "byteLength": len(raw), "target": target}

    views = [add(pos.tobytes(), 34962), add(nor.tobytes(), 34962), add(col.tobytes(), 34962), add(uv.tobytes(), 34962), add(idx.tobytes(), 34963)]
    blob = b"".join(chunks)
    blob += b"\0" * ((4 - len(blob) % 4) % 4)
    gltf = {
        "asset": {"version": "2.0", "generator": "groundtruth street_scene", "copyright": note},
        "scene": 0, "scenes": [{"nodes": [0]}], "nodes": [{"name": name, "mesh": 0}],
        "meshes": [{"name": name, "primitives": [{"attributes": {"POSITION": 0, "NORMAL": 1, "COLOR_0": 2, "TEXCOORD_0": 3}, "indices": 4, "mode": 4}]}],
        "accessors": [
            {"bufferView": 0, "componentType": 5126, "count": len(pos), "type": "VEC3", "min": [float(v) for v in pos.min(0)], "max": [float(v) for v in pos.max(0)]},
            {"bufferView": 1, "componentType": 5126, "count": len(nor), "type": "VEC3"},
            {"bufferView": 2, "componentType": 5121, "normalized": True, "count": len(col), "type": "VEC4"},
            {"bufferView": 3, "componentType": 5126, "count": len(uv), "type": "VEC2"},
            {"bufferView": 4, "componentType": 5125, "count": int(idx.size), "type": "SCALAR"},
        ],
        "bufferViews": views, "buffers": [{"byteLength": len(blob)}],
    }
    js = json.dumps(gltf, separators=(",", ":"), sort_keys=True).encode()
    js += b" " * ((4 - len(js) % 4) % 4)
    with open(path, "wb") as f:
        f.write(struct.pack("<4sII", b"glTF", 2, 12 + 8 + len(js) + 8 + len(blob)))
        f.write(struct.pack("<I4s", len(js), b"JSON") + js)
        f.write(struct.pack("<I4s", len(blob), b"BIN\0") + blob)


# ------------------------------------------------------------------ clip outline

def trace_boundaries(mask):
    """Closed boundary loops of a boolean raster along pixel edges, interior on the LEFT (CCW in x right / y up?). Returns lists of
    (x, y) corner coordinates in pixel units (x = column, y = row)."""
    m = np.pad(mask, 1)
    c = m[1:-1, 1:-1]
    nxt = {}
    # directed boundary edges; outer loops come out CCW in the east/north frame (x = east, y = -north), holes CW
    for (empty, d0, d1) in ((c & ~m[:-2, 1:-1], (1, 0), (0, 0)),     # top neighbour empty: (x+1,y) -> (x,y)
                            (c & ~m[2:, 1:-1], (0, 1), (1, 1)),      # bottom: (x,y+1) -> (x+1,y+1)
                            (c & ~m[1:-1, :-2], (0, 0), (0, 1)),     # left: (x,y) -> (x,y+1)
                            (c & ~m[1:-1, 2:], (1, 1), (1, 0))):     # right: (x+1,y+1) -> (x+1,y)
        ys, xs = np.nonzero(empty)
        for y, x in zip(ys.tolist(), xs.tolist()):
            nxt.setdefault((x + d0[0], y + d0[1]), []).append((x + d1[0], y + d1[1]))
    loops = []
    while nxt:
        start = next(iter(nxt))
        loop = [start]
        cur = start
        prev_dir = None
        while True:
            outs = nxt.get(cur)
            if not outs:
                break
            if len(outs) > 1 and prev_dir is not None:
                # saddle: take the sharpest turn that keeps components 4-connected
                outs.sort(key=lambda q: turn_rank(prev_dir, (q[0] - cur[0], q[1] - cur[1])))
            q = outs.pop(0)
            if not outs:
                del nxt[cur]
            prev_dir = (q[0] - cur[0], q[1] - cur[1])
            cur = q
            if cur == start:
                break
            loop.append(cur)
        if len(loop) >= 4:
            loops.append(loop)
    return loops


def turn_rank(d0, d1):
    cross = d0[0] * d1[1] - d0[1] * d1[0]
    return -cross   # prefer one consistent turn direction at saddles


def build_clip(frame, cells, G):
    """Outline of the mesh top cells, eroded by inset + simplify tolerance, simplified, as lon/lat rings."""
    res = 0.5
    k = int(round(GRID_M / res))
    fine = np.kron(cells.astype(np.uint8), np.ones((k, k), np.uint8)).astype(bool)
    er = int(math.ceil((CLIP_INSET_M + CLIP_SIMPLIFY_M) / res))
    pad = er + 2   # zero border so the extent edge is eroded too (PIL replicates edges)
    img = Image.fromarray((np.pad(fine, pad) * 255).astype(np.uint8)).filter(ImageFilter.MinFilter(2 * er + 1))
    fine = (np.asarray(img) > 0)[pad:-pad, pad:-pad]
    polys = []
    e0, n1 = EXT["e0"], EXT["n1"]
    loops = trace_boundaries(fine)
    n_holes = 0
    for lp in loops:
        lp = np.array(lp, float)
        enu = np.stack([e0 + lp[:, 0] * res, n1 - lp[:, 1] * res], 1)
        ar = ring_area(enu)
        if ar < 0:
            n_holes += 1
            continue
        if ar < 200.0:
            continue
        tol = CLIP_SIMPLIFY_M
        simp = dp_ring(enu, tol)
        lat, lon, _ = frame.enu_to_llh(simp[:, 0], simp[:, 1], 0.0)
        polys.append({"ring_lonlat": [[round(float(a), 8), round(float(b), 8)] for a, b in zip(lon, lat)],
                      "ring_enu_m": [[round(float(a), 2), round(float(b), 2)] for a, b in simp],
                      "vertices": int(len(simp)), "area_m2": round(abs(ring_area(simp)), 1)})
    return polys


# ------------------------------------------------------------------ roads

def road_model(osm):
    roads = []
    for w in osm.ways.values():
        t = w["tags"]
        hwy = t.get("highway")
        if hwy not in DRIVE or t.get("area") == "yes" or ss_osm.is_elevated_or_buried(t):
            continue
        xy = w["xy"]
        if len(xy) < 2 or not np.all(np.isfinite(xy)):
            continue
        nodes = list(w["nodes"])
        ow = t.get("oneway", "")
        oneway = ow in ("yes", "1", "true") or hwy in ("motorway", "motorway_link") or t.get("junction") == "roundabout"
        if ow == "-1":
            xy, nodes, oneway = xy[::-1].copy(), nodes[::-1], True
        if ow == "no":
            oneway = False
        base = hwy.replace("_link", "") if hwy.endswith("_link") else hwy
        lanes = ss_osm.parse_float(t.get("lanes"))
        if lanes is None or lanes < 1:
            lanes = {"primary": 2 if oneway else 4, "secondary": 2, "tertiary": 1 if oneway else 2, "motorway": 2, "trunk": 2}.get(base, 1 if oneway else 2)
            if hwy.endswith("_link"):
                lanes = 1
        lanes = int(round(lanes))
        pl = pr = 0
        if hwy in PARK_CLASSES:
            pl = pr = 1
            for key in ("parking:both", "parking:lane:both"):
                if t.get(key) in ("no", "no_parking", "no_stopping", "separate", "fire_lane"):
                    pl = pr = 0
            for key, side in (("parking:left", "l"), ("parking:lane:left", "l"), ("parking:right", "r"), ("parking:lane:right", "r")):
                v = t.get(key)
                if v is None:
                    continue
                val = 0 if v in ("no", "no_parking", "no_stopping", "separate", "fire_lane") else 1
                if side == "l":
                    pl = val
                else:
                    pr = val
        cyc = 1.5 if t.get("cycleway") in ("lane", "track") else 0.0
        svc = t.get("service")
        if hwy == "service":
            w_m = {"parking_aisle": 6.0, "driveway": 3.5, "alley": 4.0}.get(svc, 5.0)
        else:
            w_m = lanes * LANE_W + (pl + pr) * PARK_W + cyc
            lo, hi = WIDTH_RANGE.get(base, (4, 20))
            w_m = float(np.clip(w_m, lo, hi))
        wt = ss_osm.parse_float(t.get("width"))
        if wt is not None and 3.0 < wt < 40.0 and hwy != "service":
            w_m = wt
        surf = t.get("surface", "asphalt")
        roads.append(dict(id=w["id"], tags=t, hwy=hwy, base=base, xy=np.asarray(xy, float), nodes=nodes, oneway=oneway, lanes=lanes,
                          pl=pl, pr=pr, w=w_m, hw=0.5 * w_m, sett=surf in ("sett", "cobblestone", "unhewn_cobblestone", "paving_stones"),
                          s=arclengths(xy), sidewalk=SIDEWALK_W.get(base, 0.0) if hwy != "service" and not hwy.endswith("_link") else 0.0,
                          junctions=[]))
    # dual carriageways: a oneway way with an anti-parallel oneway partner close on its left has a median there, not parking
    ones = [r for r in roads if r["oneway"] and r["base"] in PARK_CLASSES]
    for r in ones:
        L = r["s"][-1]
        if L < 10:
            continue
        p, t = point_at(r["xy"], r["s"], 0.5 * L)
        for o in ones:
            if o is r:
                continue
            d = seg_dist(p[None], o["xy"][:-1], o["xy"][1:])[0]
            if d > r["hw"] + o["hw"] + 14.0:
                continue
            ss_ = np.linspace(0, o["s"][-1], max(2, int(o["s"][-1] / 1.0)))
            pts = np.stack([np.interp(ss_, o["s"], o["xy"][:, 0]), np.interp(ss_, o["s"], o["xy"][:, 1])], 1)
            k = int(np.argmin(np.hypot(*(pts - p).T)))
            _, to = point_at(o["xy"], o["s"], ss_[k])
            if float(np.dot(t, to)) < -0.8:
                if float(np.dot(pts[k] - p, right_of(t))) < 0:
                    r["pl"] = 0
                else:
                    r["pr"] = 0
                r["dual"] = True
    # junctions
    at = {}
    for r in roads:
        for k, nid in enumerate(r["nodes"]):
            at.setdefault(nid, []).append((r, k))
    signals = {nid for nid, nd in osm.nodes.items() if nd["tags"].get("highway") == "traffic_signals"}
    stops = {nid for nid, nd in osm.nodes.items() if nd["tags"].get("highway") in ("stop", "give_way")}
    for nid, lst in at.items():
        arms = sum(1 if k in (0, len(r["nodes"]) - 1) else 2 for r, k in lst)
        if arms < 3:
            continue
        for r, k in lst:
            others = [o for o, _ in lst if o is not r]
            if not others:
                continue
            street_o = [o for o in others if o["hwy"] != "service"]
            hw_o = max(o["hw"] for o in others)
            r["junctions"].append(dict(k=k, s=float(r["s"][k]), node=nid, hw_other=hw_o, street=bool(street_o),
                                       signal=nid in signals, stop=nid in stops,
                                       xy=r["xy"][k].copy()))
    return roads, at


# ------------------------------------------------------------------ painting

def paint(cv, osm, roads, bld_rings, G, props_pits, rng, water_frac):
    H, W = cv.H, cv.W
    class Masks(dict):   # stored as uint8 (memory), read back as float32 0..1
        def __getitem__(self, k):
            return dict.__getitem__(self, k).astype(np.float32) * (1.0 / 255.0)
    M = Masks()

    def mk(name, fn):
        img, dr = cv.new()
        fn(dr)
        a = cv.finish(img)
        M[name] = np.clip(a * 255.0 + 0.5, 0, 255).astype(np.uint8)
        log("  mask", name, "%.1f%%" % (100.0 * float(a.mean())))

    def is_area(tags, keys):
        return any(tags.get(k) in v for k, v in keys.items())

    areas = [a for a in osm.areas if not ss_osm.is_elevated_or_buried(a["tags"])]
    GRASS = {"leisure": {"park", "garden", "dog_park", "recreation_ground", "common", "nature_reserve", "schoolyard"},
             "landuse": {"grass", "recreation_ground", "village_green", "meadow", "allotments", "cemetery"},
             "natural": {"grassland", "heath"}}
    WOOD = {"natural": {"wood", "scrub", "tree_row"}, "landuse": {"forest"}}
    ROCK = {"natural": {"bare_rock", "scree", "shingle", "sand", "beach", "shoal"}}
    DIRT = {"landuse": {"construction", "brownfield"}}
    PLAY = {"leisure": {"playground"}}
    TRACK = {"leisure": {"track"}}
    PLAZA = {"highway": {"pedestrian"}, "area:highway": {"footway", "pedestrian", "cycleway", "traffic_island"}, "place": {"square"},
             "leisure": {"outdoor_seating", "fitness_station"}, "amenity": {"marketplace"}}
    PIER = {"man_made": {"pier"}}
    PARKING = {"amenity": {"parking"}}

    def area_mask(keys, extra=None):
        def fn(dr):
            for a in areas:
                if is_area(a["tags"], keys) and (extra is None or extra(a["tags"])):
                    if a["tags"].get("parking") in ("multi-storey", "underground", "rooftop"):
                        continue
                    cv.area(dr, a["outers"], a["inners"])
        return fn

    street_roads = [r for r in roads]

    def sidewalks(scale):
        def fn(dr):
            for r in street_roads:
                if r["sidewalk"] > 0:
                    cv.polyline(dr, r["xy"], r["w"] + 2 * r["sidewalk"] * scale)
            for w in osm.ways.values():
                t = w["tags"]
                if t.get("highway") == "footway" and t.get("footway") in ("sidewalk", "traffic_island") and not ss_osm.is_elevated_or_buried(t):
                    cv.polyline(dr, w["xy"], 2.6)
        return fn

    mk("campus", area_mask({"landuse": {"residential"}}, is_campus))
    mk("sidewalk", sidewalks(1.0))
    mk("sidewalk_edge", lambda dr: [cv.polyline(dr, r["xy"], r["w"] + 2 * min(2.5, r["sidewalk"])) for r in street_roads if r["sidewalk"] > 0])

    def joints(dr):
        for r in street_roads:
            sw = r["sidewalk"]
            if sw <= 0:
                continue
            pts, s, t = resample(r["xy"], 1.5)
            if not len(pts):
                continue
            nrm = right_of(t)
            for side in (1, -1):
                a = pts + side * nrm * (r["hw"] + 0.25)
                b = pts + side * nrm * (r["hw"] + sw)
                for p, q in zip(a, b):
                    cv.thin_line(dr, [p, q], 0.06)
                for off in (r["hw"] + 0.25, r["hw"] + 1.75, r["hw"] + 3.25):
                    if off < r["hw"] + sw - 0.3:
                        cv.thin_line(dr, pts + side * nrm * off, 0.06)
    mk("joints", joints)
    mk("grass", area_mask(GRASS, lambda t: t.get("leisure") != "garden" or True))
    mk("wood", area_mask(WOOD))
    mk("rock", area_mask(ROCK))
    mk("dirt", area_mask(DIRT))
    mk("play", area_mask(PLAY))
    mk("court", area_mask({"leisure": {"pitch"}}, lambda t: t.get("surface", "asphalt") in ("asphalt", "concrete", "paved", "acrylic", "tartan")))
    mk("turf", area_mask({"leisure": {"pitch"}}, lambda t: t.get("surface", "asphalt") not in ("asphalt", "concrete", "paved", "acrylic", "tartan")))
    mk("track", area_mask(TRACK))
    mk("parking", area_mask(PARKING))

    def plaza(dr):
        area_mask(PLAZA)(dr)
        for w in osm.ways.values():
            t = w["tags"]
            if t.get("highway") == "pedestrian" and t.get("area") != "yes" and not ss_osm.is_elevated_or_buried(t):
                cv.polyline(dr, w["xy"], ss_osm.parse_float(t.get("width"), 6.0))
    mk("plaza", plaza)
    mk("pier", lambda dr: (area_mask(PIER)(dr), [cv.polyline(dr, w["xy"], ss_osm.parse_float(w["tags"].get("width"), 8.0))
                                                 for w in osm.ways.values() if w["tags"].get("man_made") == "pier"
                                                 and not (len(w["nodes"]) > 3 and w["nodes"][0] == w["nodes"][-1])]))

    def paths(asphalt):
        def fn(dr):
            for w in osm.ways.values():
                t = w["tags"]
                hwy = t.get("highway")
                if hwy not in ("footway", "path", "cycleway", "bridleway", "track") or ss_osm.is_elevated_or_buried(t):
                    continue
                if t.get("footway") in ("sidewalk", "crossing", "traffic_island") or t.get("cycleway") == "crossing" or t.get("area") == "yes":
                    continue
                surf = t.get("surface", "asphalt" if hwy == "cycleway" else "concrete")
                if (surf == "asphalt") != asphalt:
                    continue
                wd = ss_osm.parse_float(t.get("width"), 2.4 if hwy == "cycleway" else 2.2)
                cv.polyline(dr, w["xy"], min(max(wd, 1.5), 6.0))
        return fn
    mk("path_conc", paths(False))
    mk("path_asph", paths(True))
    mk("curb", lambda dr: [cv.polyline(dr, r["xy"], r["w"] + 0.45) for r in street_roads if r["sidewalk"] > 0])
    mk("road", lambda dr: [cv.polyline(dr, r["xy"], r["w"]) for r in street_roads if not r["sett"]])
    mk("sett", lambda dr: [cv.polyline(dr, r["xy"], r["w"]) for r in street_roads if r["sett"]])

    # markings
    white_dr, yellow_dr = [], []

    def markings(colour):
        def fn(dr):
            for r in street_roads:
                if r["hwy"] not in MARK_CLASSES or r["sett"]:
                    continue
                L = r["s"][-1]
                cuts = [(j["s"] - j["hw_other"] - 5.5, j["s"] + j["hw_other"] + 5.5) for j in r["junctions"] if j["street"]]
                for a, b in intervals_minus(L, cuts):
                    if b - a < 4.0:
                        continue
                    sub_s = np.linspace(a, b, max(2, int((b - a) / 0.5) + 1))
                    pts = np.stack([np.interp(sub_s, r["s"], r["xy"][:, 0]), np.interp(sub_s, r["s"], r["xy"][:, 1])], 1)
                    _, _, t = resample(r["xy"], 0.5)
                    tt = np.stack([np.interp(sub_s, np.linspace(0, L, len(t)), t[:, 0]), np.interp(sub_s, np.linspace(0, L, len(t)), t[:, 1])], 1)
                    tt /= np.maximum(np.hypot(tt[:, 0], tt[:, 1]), 1e-9)[:, None]
                    nrm = right_of(tt)
                    lanes = r["lanes"]
                    travel_w = min(r["w"] - (r["pl"] + r["pr"]) * PARK_W, lanes * 3.6)
                    centre_off = 0.5 * (r["pl"] - r["pr"]) * PARK_W * 0.0
                    lines = []   # (offset, dashed, colour)
                    if r["oneway"]:
                        for kk in range(1, lanes):
                            lines.append((centre_off - travel_w / 2 + kk * travel_w / lanes, True, "w"))
                    else:
                        if lanes >= 2:
                            lines += [(-0.15, False, "y"), (0.15, False, "y")]
                        per = max(1, lanes // 2)
                        for kk in range(1, per):
                            off = kk * (travel_w / 2) / per
                            lines += [(off, True, "w"), (-off, True, "w")]
                    for off, dashed, c in lines:
                        if c != colour:
                            continue
                        lp = pts + nrm * off
                        if dashed:
                            ph = (sub_s % 12.0) < 3.0
                            i = 0
                            while i < len(ph):
                                if ph[i]:
                                    j = i
                                    while j + 1 < len(ph) and ph[j + 1]:
                                        j += 1
                                    if j > i:
                                        cv.thin_line(dr, lp[i:j + 1], 0.16)
                                    i = j + 1
                                else:
                                    i += 1
                        else:
                            cv.thin_line(dr, lp, 0.15)
                if colour == "w":
                    stop_bars(dr, r)
        return fn

    def stop_bars(dr, r):
        if r["base"] not in STREET:
            return
        for j in r["junctions"]:
            if not j["street"]:
                continue
            for side in (-1, 1):
                if r["oneway"] and side == 1:
                    continue     # traffic leaves the junction on this arm
                d = j["hw_other"] + 5.2
                s = j["s"] + side * d
                if s < 0 or s > r["s"][-1]:
                    continue
                p, t = point_at(r["xy"], r["s"], s)
                travel = t if side == -1 else -t
                rt = right_of(travel)
                if r["oneway"]:
                    lo, hi = -r["hw"] + r["pl"] * PARK_W, r["hw"] - r["pr"] * PARK_W
                else:
                    lo, hi = 0.25, r["hw"] - (r["pr"] if side == -1 else r["pl"]) * PARK_W
                if hi - lo < 1.5:
                    continue
                c = p + rt * 0.5 * (lo + hi)
                cv.rect(dr, c, rt, 0.5 * (hi - lo), 0.25)
    mk("mark_w", markings("w"))
    mk("mark_y", markings("y"))

    # crosswalks: OSM crossing ways + crossing nodes + generated at street junctions lacking one
    cross_segs = []
    for w in osm.ways.values():
        t = w["tags"]
        if t.get("footway") == "crossing" or t.get("cycleway") == "crossing" or (t.get("highway") in ("footway", "cycleway", "path") and t.get("crossing")):
            if t.get("crossing") in ("unmarked", "no") or t.get("crossing:markings") == "no" or ss_osm.is_elevated_or_buried(t):
                continue
            for a, b in zip(w["xy"][:-1], w["xy"][1:]):
                cross_segs.append((a, b))
    crossing_way_nodes = set()
    for w in osm.ways.values():
        if w["tags"].get("footway") == "crossing":
            crossing_way_nodes.update(w["nodes"])
    road_of_node = {}
    for r in street_roads:
        for k, nid in enumerate(r["nodes"]):
            road_of_node.setdefault(nid, (r, k))
    zebras = []   # (centre, road tangent, half across)
    for nid, nd in osm.nodes.items():
        t = nd["tags"]
        if t.get("highway") != "crossing" or t.get("crossing") in ("unmarked", "no") or t.get("crossing:markings") == "no":
            continue
        if nid in crossing_way_nodes or nid not in road_of_node:
            continue
        r, k = road_of_node[nid]
        p, tt = point_at(r["xy"], r["s"], r["s"][k])
        zebras.append((p, tt, r["hw"]))
    ca = np.array([a for a, b in cross_segs]) if cross_segs else np.zeros((0, 2))
    cb = np.array([b for a, b in cross_segs]) if cross_segs else np.zeros((0, 2))
    gen = 0
    for r in street_roads:
        if r["base"] not in STREET or r["sett"]:
            continue
        for j in r["junctions"]:
            if not j["street"]:
                continue
            for side in (-1, 1):
                s = j["s"] + side * (j["hw_other"] + 2.8)
                if s < 0 or s > r["s"][-1]:
                    continue
                p, tt = point_at(r["xy"], r["s"], s)
                if len(ca) and seg_dist(p[None], ca, cb)[0] < 9.0:
                    continue
                if zebras and min(math.hypot(*(z[0] - p)) for z in zebras) < 9.0:
                    continue
                zebras.append((p, tt, r["hw"]))
                gen += 1
    log("  crosswalks: %d OSM crossing segments, %d node/generated zebras (%d generated)" % (len(cross_segs), len(zebras), gen))

    def zebra(dr):
        for a, b in cross_segs:
            d = b - a
            L = math.hypot(*d)
            if L < 1.0:
                continue
            dh = d / L
            u = np.array([-dh[1], dh[0]])          # bars run along the road = across the crossing direction
            for s in np.arange(0.3, L + 2.0, 1.2):
                c = a - dh * 1.0 + dh * s
                cv.rect(dr, c, u, 1.7, 0.3)
        for p, tt, hw in zebras:
            nrm = right_of(tt)
            for s in np.arange(-hw + 0.3, hw, 1.2):
                cv.rect(dr, p + nrm * s, tt, 1.7, 0.3)
    mk("zebra", zebra)

    def pits(dr):
        for (x, y, u) in props_pits:
            cv.rect(dr, (x, y), u, 0.65, 0.65)
    mk("pits", pits)

    def bld(dr):
        for r in bld_rings:
            cv.poly(dr, r)
    mk("building", bld)

    # manholes and utility patches (final resolution is enough)
    road_any = np.clip(M["road"] + M["sett"], 0, 1)
    log("compositing")
    rngn = np.random.default_rng(7)
    low = P.fbm(H, W, 240, 3, rngn)        # 60 m
    mid = P.fbm(H, W, 24, 3, rngn)         # 6 m
    fine = P.fbm(H, W, 3, 2, rngn)         # sub-metre
    grain = P.white(H, W, rngn)
    C = P.Compositor(H, W, (0.47, 0.46, 0.44), 0.85)
    # base: lots / yards (mixed concrete)
    C.over(np.ones((H, W), np.float32), P.tint((0.50, 0.485, 0.46), 1 + 0.10 * low + 0.07 * mid + 0.05 * fine + 0.03 * grain), 0.85)
    water = water_frac
    C.over(water, P.tint((0.13, 0.17, 0.19), 1 + 0.05 * mid), 0.1)
    rock = P.mix((0.45, 0.43, 0.40), (0.33, 0.31, 0.29), 0.5 + 0.8 * fine + 0.3 * grain)
    C.over(M["rock"], rock, 0.9)
    C.over(M["dirt"], P.tint((0.47, 0.42, 0.35), 1 + 0.10 * mid + 0.08 * fine + 0.04 * grain), 0.95)
    # sidewalks (concrete flags with joints)
    sw_mod = 1 + 0.035 * low + 0.03 * mid + 0.03 * fine + 0.02 * grain
    stains = np.clip((P.fbm(H, W, 6, 2, rngn) - 0.55) * 3.0, 0, 1) * 0.12
    sw = P.tint((0.69, 0.675, 0.645), sw_mod * (1 - 0.32 * M["joints"]) * (1 - stains))
    # NYCHA campus lawns (worn grass with dirt patches) under the sidewalks and paths
    g1, g2, g3 = (0.25, 0.35, 0.15), (0.35, 0.42, 0.20), (0.48, 0.46, 0.30)
    mid2 = P.fbm(H, W, 40, 3, rngn)
    lawn = P.mix(g1, g2, 0.5 + 1.4 * mid) * (1 + 0.12 * fine + 0.07 * grain)[..., None]
    lawn = P.mix(lawn, np.asarray((0.43, 0.39, 0.31), np.float32) * (1 + 0.1 * fine)[..., None], np.clip((mid2 - 0.32) * 2.5, 0, 0.6))
    C.over(M["campus"], lawn, 0.95)
    del lawn
    C.over(M["sidewalk"], sw, 0.8)
    # vegetation
    grass = P.mix(g1, g2, 0.5 + 1.5 * mid) * (1 + 0.12 * fine + 0.07 * grain)[..., None]
    grass = P.mix(grass, np.asarray((0.22, 0.28, 0.13), np.float32), np.clip((mid2 + 0.1) * 1.5, 0, 0.5))
    grass = grass * (1 - np.clip(low - 0.4, 0, 1)[..., None] * 0.25) + np.clip(low * 0.8 - 0.35, 0, 1)[..., None] * (np.asarray(g3) - grass)
    C.over(M["grass"], grass, 0.95)
    wood = P.mix((0.18, 0.25, 0.11), (0.28, 0.33, 0.16), 0.5 + 1.2 * fine) * (1 + 0.08 * grain)[..., None]
    C.over(M["wood"], wood, 0.95)
    C.over(np.clip(M["sidewalk_edge"] * M["grass"], 0, 1) * (1 - M["building"]), sw, 0.8)
    C.over(M["play"], P.tint((0.30, 0.38, 0.36), 1 + 0.06 * mid + 0.05 * fine + 0.03 * grain), 0.9)
    C.over(M["court"], P.tint((0.34, 0.40, 0.37), 1 + 0.05 * mid + 0.04 * fine + 0.03 * grain), 0.6)
    C.over(M["turf"], P.tint((0.22, 0.44, 0.20), 1 + 0.05 * mid + 0.04 * fine), 0.8)
    C.over(M["track"], P.tint((0.58, 0.29, 0.21), 1 + 0.04 * mid + 0.03 * fine), 0.8)
    # plazas: pavers with a soft 1.2 m grid (antialiased analytically)
    yy, xx = np.mgrid[0:H, 0:W].astype(np.float32)
    gx = np.abs(((xx + 0.5) * cv.px) % 1.2 - 0.6)
    gy = np.abs(((yy + 0.5) * cv.px) % 1.2 - 0.6)
    grid = np.clip(1.0 - (0.6 - np.maximum(gx, gy)) / cv.px, 0, 1)
    del xx, yy, gx, gy
    paver = P.mix((0.60, 0.55, 0.49), (0.66, 0.60, 0.53), 0.5 + mid) * ((1 + 0.06 * fine + 0.04 * grain) * (1 - 0.18 * grid))[..., None]
    C.over(M["plaza"], paver, 0.8)
    C.over(M["path_conc"], P.tint((0.66, 0.645, 0.61), 1 + 0.04 * mid + 0.03 * fine + 0.02 * grain), 0.8)
    asph = lambda b: P.tint(b, 1 + 0.07 * low + 0.06 * mid + 0.05 * fine + 0.035 * grain)
    C.over(M["path_asph"], asph((0.33, 0.33, 0.335)), 0.85)
    C.over(M["parking"] * (1 - M["building"]), asph((0.34, 0.34, 0.345)), 0.85)
    pier = P.tint((0.52, 0.49, 0.45), 1 + 0.05 * mid + 0.05 * fine + 0.04 * grain)
    C.over(M["pier"], pier, 0.85)
    C.over(M["pits"] * M["sidewalk"], P.tint((0.27, 0.21, 0.15), 1 + 0.12 * fine + 0.08 * grain), 1.0)
    # curb (granite / concrete edge) then the roadway
    C.over(M["curb"], P.tint((0.60, 0.59, 0.565), 1 + 0.03 * fine + 0.02 * grain), 0.75)
    patches = utility_patches(cv, street_roads, rngn)
    gutter = np.clip((1.0 - P.blur(road_any, 2.5)) * 2.2, 0, 1) * road_any
    asphalt = asph((0.305, 0.305, 0.31)) * ((1 + 0.10 * patches) * (1 - 0.14 * gutter))[..., None]
    C.over(M["road"], asphalt, 0.9)
    sett = P.tint((0.37, 0.355, 0.335), 1 + 0.05 * low + 0.06 * mid + 0.07 * fine + 0.13 * grain) * (1 - 0.10 * gutter)[..., None]
    C.over(M["sett"], sett, 0.92)
    wear = np.clip(0.80 + 0.35 * fine + 0.15 * mid, 0.4, 1.0)
    C.over(M["mark_y"] * road_any * wear, np.asarray((0.84, 0.66, 0.16), np.float32), 0.6)
    C.over(M["mark_w"] * road_any * wear, np.asarray((0.84, 0.84, 0.81), np.float32), 0.6)
    C.over(M["zebra"] * road_any * wear, np.asarray((0.85, 0.85, 0.82), np.float32), 0.6)
    C.over(M["building"], P.tint((0.23, 0.23, 0.24), 1 + 0.05 * mid), 0.9)
    return C, M


def utility_patches(cv, roads, rng):
    """Utility cuts (lighter or darker rectangles) and manhole covers, signed -1..1 modulation at final resolution."""
    img = Image.new("L", (cv.W, cv.H), 128)
    dr = ImageDraw.Draw(img)
    for r in roads:
        if r["sett"] or r["hwy"] == "service":
            continue
        L = r["s"][-1]
        n_p = rng.poisson(L * r["w"] / 180.0)
        for _ in range(n_p):
            s = rng.uniform(0, L)
            p, t = point_at(r["xy"], r["s"], s)
            off = rng.uniform(-r["hw"] + 0.8, r["hw"] - 0.8)
            c = p + right_of(t) * off
            ang = t if rng.random() < 0.7 else right_of(t)
            hu, hv = rng.uniform(0.6, 3.5), rng.uniform(0.4, 1.4)
            v = np.array([-ang[1], ang[0]])
            ring = [c + ang * hu + v * hv, c - ang * hu + v * hv, c - ang * hu - v * hv, c + ang * hu - v * hv]
            val = int(128 + rng.choice([-1, 1]) * rng.uniform(25, 70))
            dr.polygon([((x - cv.e0) / cv.px, (cv.n1 - y) / cv.px) for x, y in ring], fill=val)
        for s in np.arange(rng.uniform(5, 30), L, rng.uniform(30, 55)):
            p, t = point_at(r["xy"], r["s"], s)
            c = p + right_of(t) * rng.uniform(-0.3 * r["hw"], 0.3 * r["hw"])
            x, y = (c[0] - cv.e0) / cv.px, (cv.n1 - c[1]) / cv.px
            rad = 0.33 / cv.px
            dr.ellipse([x - rad, y - rad, x + rad, y + rad], fill=40)
    a = (np.asarray(img, np.float32) - 128.0) / 128.0
    return P.blur(a, 0.6)


# ------------------------------------------------------------------ props

class Ground:
    def __init__(self, G, cells):
        self.G, self.cells = G, cells

    def z(self, e, n):
        G = self.G
        fx = (np.asarray(e) - EXT["e0"]) / GRID_M
        fy = (EXT["n1"] - np.asarray(n)) / GRID_M
        x0 = np.clip(np.floor(fx).astype(int), 0, len(G["e"]) - 2)
        y0 = np.clip(np.floor(fy).astype(int), 0, len(G["n"]) - 2)
        tx, ty = fx - x0, fy - y0
        u = G["up"]
        return (u[y0, x0] * (1 - tx) + u[y0, x0 + 1] * tx) * (1 - ty) + (u[y0 + 1, x0] * (1 - tx) + u[y0 + 1, x0 + 1] * tx) * ty

    def on_mesh(self, e, n):
        fx = (np.asarray(e) - EXT["e0"]) / GRID_M
        fy = (EXT["n1"] - np.asarray(n)) / GRID_M
        ok = (fx >= 0) & (fy >= 0) & (fx < self.cells.shape[1]) & (fy < self.cells.shape[0])
        x0 = np.clip(fx.astype(int), 0, self.cells.shape[1] - 1)
        y0 = np.clip(fy.astype(int), 0, self.cells.shape[0] - 1)
        return ok & self.cells[y0, x0]


def place_props(osm, roads, route, ground, cv, road_mask, bld_mask, grass_mask, park_free_mask, rng):
    inst = []
    ra, rb = route[:-1], route[1:]
    keep_off = CORRIDOR_M + CANOPY_R_M

    def corridor_ok(p):
        return seg_dist(np.asarray(p)[None], ra, rb)[0] > keep_off

    def free(p, need_land=True):
        e, n = float(p[0]), float(p[1])
        if not (EXT["e0"] < e < EXT["e1"] and EXT["n0"] < n < EXT["n1"]):
            return False
        if need_land and not ground.on_mesh(e, n):
            return False
        return cv.sample(bld_mask, e, n) < 0.3

    def add(tp, p, yaw, scale=1.0):
        inst.append({"type": tp, "e": round(float(p[0]), 2), "n": round(float(p[1]), 2), "z": round(float(ground.z(p[0], p[1])), 3),
                     "yaw_deg": round(float(yaw) % 360.0, 1), "scale": round(float(scale), 3)})

    def car_type(wide):
        x = rng.random()
        if x < 0.12:
            return "taxi"
        if x < 0.22:
            return "van"
        if x < 0.25 + (0.02 if wide else 0.0):
            return "box_truck"
        if x < 0.55:
            return "car_suv"
        return "car_sedan"

    bus_stops = np.array([nd["xy"] for nd in osm.nodes.values() if nd["tags"].get("highway") == "bus_stop"] or np.zeros((0, 2)))
    crossings = {nid for nid, nd in osm.nodes.items() if nd["tags"].get("highway") in ("crossing", "traffic_signals")}
    cars_xy = []

    # parked cars
    for r in roads:
        if r["hwy"] not in PARK_CLASSES or (r["pl"] + r["pr"]) == 0 or r["sett"] and r["w"] < 7.5:
            continue
        L = r["s"][-1]
        cuts = []
        for j in r["junctions"]:
            ex = j["hw_other"] + (7.5 if j["street"] else 1.8)
            cuts.append((j["s"] - ex, j["s"] + ex))
        for k, nid in enumerate(r["nodes"]):
            if nid in crossings:
                cuts.append((r["s"][k] - 6.0, r["s"][k] + 6.0))
        for a, b in intervals_minus(L, cuts):
            for side, has in ((1, r["pr"]), (-1, r["pl"])):
                if not has:
                    continue
                s = a + rng.uniform(2.5, 5.0)
                while s < b - 2.5:
                    if rng.random() < 0.80:
                        p, t = point_at(r["xy"], r["s"], s)
                        c = p + right_of(t) * side * (r["hw"] - 1.15 + rng.uniform(-0.12, 0.12))
                        if len(bus_stops) and np.min(np.hypot(*(bus_stops - c).T)) < 14.0:
                            s += 6.5
                            continue
                        if free(c) and cv.sample(road_mask, c[0], c[1]) > 0.5:
                            yaw = heading_deg(t if (side == 1 or r["oneway"]) else -t) + rng.uniform(-1.5, 1.5)
                            tp = car_type(r["w"] >= 13)
                            add(tp, c, yaw)
                            cars_xy.append(c)
                            s += {"box_truck": 9.5, "van": 7.0}.get(tp, 0.0)
                    s += rng.uniform(6.1, 7.0)
                    if rng.random() < 0.05:
                        s += rng.uniform(6, 20)
    n_parked = len(inst)

    # queues at signals
    for r in roads:
        if r["base"] not in STREET:
            continue
        for j in r["junctions"]:
            if not (j["signal"] and j["street"]):
                continue
            for side in (-1, 1):
                if r["oneway"] and side == 1:
                    continue
                if rng.random() > 0.55:
                    continue
                travel_sign = 1 if side == -1 else -1
                travel_w = max(3.3, r["w"] - (r["pl"] + r["pr"]) * PARK_W)
                if r["oneway"]:
                    nl = max(1, r["lanes"])
                    lane = int(rng.integers(0, nl))
                    off = -travel_w / 2 + (lane + 0.5) * travel_w / nl + 0.5 * (r["pl"] - r["pr"]) * PARK_W
                else:
                    per = max(1, r["lanes"] // 2)
                    off = (travel_w / 2) * (0.5 / per)
                n_q = int(rng.integers(1, 5))
                d0 = j["hw_other"] + 5.2 + 1.2 + 2.4
                for q in range(n_q):
                    s = j["s"] + side * (d0 + q * rng.uniform(6.6, 7.6))
                    if s < 3 or s > r["s"][-1] - 3:
                        break
                    p, t = point_at(r["xy"], r["s"], s)
                    tv = t * travel_sign
                    c = p + right_of(tv) * off
                    if not free(c):
                        break
                    if cars_xy and np.min(np.hypot(*(np.asarray(cars_xy) - c).T)) < 4.5:
                        break
                    add(car_type(r["w"] >= 13), c, heading_deg(tv) + rng.uniform(-1, 1))
                    cars_xy.append(c)
    n_queue = len(inst) - n_parked

    # buses at stops on wide roads (at most 2)
    nb = 0
    for bs in bus_stops[rng.permutation(len(bus_stops))] if len(bus_stops) else []:
        if nb >= 2:
            break
        best = None
        for r in roads:
            if r["base"] not in ("primary", "secondary") or r["w"] < 12:
                continue
            d = seg_dist(bs[None], r["xy"][:-1], r["xy"][1:])[0]
            if d < r["hw"] + 6 and (best is None or d < best[0]):
                best = (d, r)
        if best is None:
            continue
        r = best[1]
        sp = r["s"]
        k = int(np.argmin(np.hypot(*(r["xy"] - bs).T)))
        # project the stop onto the way
        ss_ = np.linspace(0, sp[-1], int(sp[-1] / 0.5) + 2)
        pts = np.stack([np.interp(ss_, sp, r["xy"][:, 0]), np.interp(ss_, sp, r["xy"][:, 1])], 1)
        s0 = ss_[int(np.argmin(np.hypot(*(pts - bs).T)))]
        p, t = point_at(r["xy"], sp, s0)
        side = 1 if np.dot(bs - p, right_of(t)) >= 0 else -1
        tv = t if (side == 1 or r["oneway"]) else -t
        c = p + right_of(t) * side * (r["hw"] - 1.5)
        if free(c) and not (cars_xy and np.min(np.hypot(*(np.asarray(cars_xy) - c).T)) < 7.0):
            add("bus", c, heading_deg(tv))
            cars_xy.append(c)
            nb += 1

    # trees from OSM
    trees = [nd for nd in osm.nodes.values() if nd["tags"].get("natural") == "tree"]
    tree_xy, pits = [], []
    drop = {"road": 0, "building": 0, "corridor": 0, "water/out": 0}
    road_segs_a = np.concatenate([r["xy"][:-1] for r in roads]) if roads else np.zeros((0, 2))
    road_segs_b = np.concatenate([r["xy"][1:] for r in roads]) if roads else np.zeros((0, 2))
    for nd in trees:
        p = np.array(nd["xy"])
        t = nd["tags"]
        if not (EXT["e0"] < p[0] < EXT["e1"] and EXT["n0"] < p[1] < EXT["n1"]) or not ground.on_mesh(p[0], p[1]):
            drop["water/out"] += 1
            continue
        if cv.sample(bld_mask, p[0], p[1]) > 0.3:
            drop["building"] += 1
            continue
        if cv.sample(road_mask, p[0], p[1]) > 0.3:
            drop["road"] += 1
            continue
        if not corridor_ok(p):
            drop["corridor"] += 1
            continue
        h = ss_osm.parse_float(t.get("height"))
        circ = ss_osm.parse_float(t.get("circumference"))
        if h is not None and 2.0 < h < 40.0:
            sc = h / 11.0
        elif circ is not None and 0.1 < circ < 8.0:
            sc = math.sqrt((circ / math.pi) / 0.30)
        else:
            sc = rng.uniform(0.8, 1.2)
        sc = float(np.clip(sc, 0.45, 1.6))
        genus = (t.get("genus") or t.get("species") or "").lower()
        tp = "tree_locust" if "gleditsia" in genus else "tree_plane"
        add(tp, p, rng.uniform(0, 360), sc)
        tree_xy.append(p)
        # tree pit if on a sidewalk (aligned to the nearest road)
        if cv.sample(grass_mask, p[0], p[1]) < 0.3:
            d = road_segs_b - road_segs_a
            dd = np.maximum((d * d).sum(1), 1e-9)
            tt = np.clip(((p - road_segs_a) * d).sum(1) / dd, 0, 1)
            q = road_segs_a + tt[:, None] * d
            i = int(np.argmin(np.hypot(*(q - p).T)))
            u = d[i] / math.sqrt(dd[i])
            pits.append((p[0], p[1], u))
    n_osm_trees = len(tree_xy)

    # sparse fill in parks where OSM has none
    tx = np.array(tree_xy) if tree_xy else np.zeros((0, 2))
    step = 11.0
    nfill = 0
    for n in np.arange(EXT["n0"] + step / 2, EXT["n1"], step):
        for e in np.arange(EXT["e0"] + step / 2, EXT["e1"], step):
            p = np.array([e + rng.uniform(-4, 4), n + rng.uniform(-4, 4)])
            if cv.sample(park_free_mask, p[0], p[1]) < 0.95 or rng.random() > 0.5:
                continue
            if not free(p) or cv.sample(road_mask, p[0], p[1]) > 0.05:
                continue
            if len(tx) and np.min(np.hypot(*(tx - p).T)) < 9.0:
                continue
            if not corridor_ok(p):
                continue
            add("tree_park", p, rng.uniform(0, 360), rng.uniform(0.75, 1.25))
            tx = np.vstack([tx, p])
            nfill += 1

    # street lamps
    lamps = [nd for nd in osm.nodes.values() if nd["tags"].get("highway") == "street_lamp"]
    big = [r for r in roads if r["base"] in STREET or r["base"] in ("primary", "secondary")]
    la_ = np.concatenate([r["xy"][:-1] for r in big])
    lb_ = np.concatenate([r["xy"][1:] for r in big])
    hw_seg = np.concatenate([np.full(len(r["xy"]) - 1, r["hw"]) for r in big])
    nl = 0
    lamp_xy = []
    source = "osm"
    if len(lamps) < 20:
        source = "generated"
        for r in roads:
            if r["base"] not in ("primary", "secondary"):
                continue
            for s in np.arange(10.0, r["s"][-1] - 5, 30.0):
                p, t = point_at(r["xy"], r["s"], s)
                for side in (1, -1):
                    lamps.append({"xy": tuple(p + right_of(t) * side * (r["hw"] + 0.5)), "tags": {}})
    for nd in lamps:
        p = np.array(nd["xy"], float)
        if not (EXT["e0"] < p[0] < EXT["e1"] and EXT["n0"] < p[1] < EXT["n1"]) or not ground.on_mesh(p[0], p[1]):
            continue
        d = lb_ - la_
        dd = np.maximum((d * d).sum(1), 1e-9)
        tt = np.clip(((p - la_) * d).sum(1) / dd, 0, 1)
        q = la_ + tt[:, None] * d
        dist = np.hypot(*(q - p).T)
        i = int(np.argmin(dist))
        to_road = q[i] - p
        if dist[i] > 25.0:
            yaw = rng.uniform(0, 360)
        else:
            if dist[i] < hw_seg[i] + 0.3:          # mapped on the carriageway: move it to the curb line
                out = -to_road / max(1e-6, dist[i]) if dist[i] > 0.05 else right_of(d[i] / math.sqrt(dd[i]))
                p = q[i] + out * (hw_seg[i] + 0.5)
                to_road = q[i] - p
            yaw = heading_deg(to_road)
        if not free(p) or cv.sample(road_mask, p[0], p[1]) > 0.5 or not corridor_ok(p):
            continue
        if lamp_xy and np.min(np.hypot(*(np.asarray(lamp_xy) - p).T)) < 3.0:
            continue
        add("street_lamp", p, yaw)
        lamp_xy.append(p)
        nl += 1

    # traffic signals on the corners
    sig_xy = []
    for r in roads:
        if r["base"] not in STREET:
            continue
        for j in r["junctions"]:
            if not j["signal"]:
                continue
            for side in (-1, 1):
                if r["oneway"] and side == 1:
                    continue
                s = j["s"] + side * (j["hw_other"] + 1.2)
                if s < 0 or s > r["s"][-1]:
                    continue
                p, t = point_at(r["xy"], r["s"], s)
                tv = t if side == -1 else -t
                c = p + right_of(tv) * (r["hw"] + 0.7)
                if not free(c) or cv.sample(road_mask, c[0], c[1]) > 0.5 or not corridor_ok(c):
                    continue
                if sig_xy and np.min(np.hypot(*(np.asarray(sig_xy) - c).T)) < 4.0:
                    continue
                add("traffic_signal", c, heading_deg(-tv))
                sig_xy.append(c)
    stats = dict(parked=n_parked, queued=n_queue, buses=nb, osm_trees=n_osm_trees, osm_tree_drops=drop, park_fill=nfill,
                 lamps=nl, lamp_source=source, signals=len(sig_xy))
    return inst, pits, stats


# ------------------------------------------------------------------ main

def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--mission", default="real_lantern_manhattan")
    ap.add_argument("--out", default=None)
    ap.add_argument("--offline", action="store_true", help="use the cached OSM only (no network)")
    ap.add_argument("--px", type=float, default=0.25, help="texture metres per pixel")
    ap.add_argument("--ss", type=int, default=3, help="supersampling factor for the vector masks")
    ap.add_argument("--seed", type=int, default=20261130)
    ap.add_argument("--extent", type=float, nargs=4, metavar=("E0", "E1", "N0", "N1"), help="ground extent, ENU metres of the mission frame (default: the 2026-11-30 river run)")
    ap.add_argument("--dem", default="nyc_midtown_cwt_4800m_5m.fobhgt", help="terrain raster in RadarFloor/real")
    ap.add_argument("--buildings", default="nyc_midtown_buildings.json.gz", help="OSM building footprints in RadarFloor/real")
    a = ap.parse_args(argv)
    global EXT, OSM_BBOX, FRAME_LAT, FRAME_LON, FRAME_H
    out = a.out or os.path.join(ROOT, "Content", "GroundTruthData", "StreetScene", a.mission)
    os.makedirs(out, exist_ok=True)
    rng = np.random.default_rng(a.seed)

    real = os.path.join(ROOT, "Content", "GroundTruthData", "RadarFloor", "real")
    dem_path = os.path.join(real, a.dem)
    bld_path = os.path.join(real, a.buildings)
    mis_path = os.path.join(ROOT, "Config", "missions.json")
    doc = json.load(open(mis_path, encoding="utf-8"))
    ms = doc["missions"] if isinstance(doc, dict) and "missions" in doc else doc
    mission = next(m for m in (ms if isinstance(ms, list) else ms.values()) if m.get("mission_id") == a.mission)
    o = mission["origin"]
    FRAME_LAT, FRAME_LON, FRAME_H = o["lat"], o["lon"], o["height_m"]   # the frame is the mission's (2026-12-01: was a constant)
    route = np.asarray(mission["route_enu_m"], float)
    frame = geo.EnuFrame(FRAME_LAT, FRAME_LON, FRAME_H)
    if a.extent:
        EXT = dict(e0=a.extent[0], e1=a.extent[1], n0=a.extent[2], n1=a.extent[3])
        (s_lat, w_lon, _), (n_lat, e_lon, _) = frame.enu_to_llh(EXT["e0"] - 150.0, EXT["n0"] - 150.0, 0.0), frame.enu_to_llh(EXT["e1"] + 150.0, EXT["n1"] + 150.0, 0.0)
        OSM_BBOX = (round(float(s_lat), 4), round(float(w_lon), 4), round(float(n_lat), 4), round(float(e_lon), 4))
    dem = fobhgt.read(dem_path)
    log("DEM", dem.cols, "x", dem.rows)

    osm_cache = os.path.join(out, ss_osm.CACHE_NAME)
    osm_doc = ss_osm.load_or_fetch(osm_cache, OSM_BBOX, a.offline)
    osm = ss_osm.Osm(osm_doc, frame, -30.0)
    log("OSM: %d ways, %d nodes, %d areas (cached %s)" % (len(osm.ways), len(osm.nodes), len(osm.areas), osm_doc["fetched_utc"]))

    bdoc = json.load(gzip.open(bld_path, "rt", encoding="utf-8"))
    bld_rings = []
    for f in bdoc["features"]:
        for ring in f["rings"][:1]:
            r = np.asarray(ring, float)
            ee, nn, _ = frame.llh_to_enu(r[:, 1], r[:, 0], np.full(len(r), -30.0))
            if ee.max() < EXT["e0"] - 50 or ee.min() > EXT["e1"] + 50 or nn.max() < EXT["n0"] - 50 or nn.min() > EXT["n1"] + 50:
                continue
            bld_rings.append(np.stack([ee, nn], 1))
    log("buildings in extent:", len(bld_rings))

    # ---- ground
    cv1 = P.Canvas(EXT["e0"], EXT["e1"], EXT["n0"], EXT["n1"], 1.0, 2)
    elevated = []
    for w in osm.ways.values():
        t = w["tags"]
        if not ("highway" in t or "railway" in t) or not ss_osm.is_elevated_or_buried(t) or not np.all(np.isfinite(w["xy"])):
            continue
        if t.get("tunnel", "no") not in ("no", "") or ss_osm.parse_float(t.get("layer"), 0.0) < 0 or t.get("location") == "underground" \
                or t.get("covered") == "yes" or t.get("highway") == "elevator":
            continue
        lanes = ss_osm.parse_float(t.get("lanes"), 2.0)
        wd = ss_osm.parse_float(t.get("width"), None) or (max(1.0, lanes) * 3.5 if "highway" in t and t["highway"] not in ("footway", "cycleway", "path", "steps") else 4.0)
        elevated.append((w["xy"], wd))
    log("elevated ways treated as DEM-unreliable:", len(elevated))
    G = build_ground(frame, dem, bld_rings, cv1, elevated)
    cells, holes_filled = cell_mask_from_land(G["land"])
    d = (G["hs"] - G["habs"])
    log("ground: %d x %d nodes, land cells %d, holes filled %d; de-lump change on building-adjacent land nodes: mean %.2f m, min %.2f, max %.2f; "
        "open streets max |dz| %.2f" % (G["up"].shape[1], G["up"].shape[0], int(cells.sum()), holes_filled,
                                         float(d[G["near_bld"] & G["land"]].mean()), float(d[G["near_bld"] & G["land"]].min()),
                                         float(d[G["near_bld"] & G["land"]].max()), float(np.abs(d[G["reliable"]]).max())))
    mesh = build_mesh(G, cells)
    glb_path = os.path.join(out, "ground.glb")
    write_glb(glb_path, mesh, "SM_StreetGround_" + a.mission,
              "Heights: Cesium World Terrain (de-lumped); outline and texture: %s; procedural by groundtruth street_scene" % ATTRIB_OSM)
    ntri = len(mesh["idx"]) // 3
    log("ground.glb: %d vertices, %d triangles (%d top, %d skirt)" % (len(mesh["pos"]), ntri, mesh["top_tris"], 2 * mesh["skirt_quads"]))

    # ---- clip
    polys = build_clip(frame, cells, G)
    clip = {"mission": a.mission, "frame": {"lat": FRAME_LAT, "lon": FRAME_LON, "height_m": FRAME_H},
            "purpose": "Cesium polygon raster overlay (exclude inside) under ground.glb; rings are [lon, lat] degrees, CCW, not closed",
            "inset_m": CLIP_INSET_M, "simplify_tolerance_m": CLIP_SIMPLIFY_M,
            "note": "each ring is eroded by inset + tolerance before Douglas-Peucker, so it stays at least %.1f m inside the mesh top" % CLIP_INSET_M,
            "polygons": polys, "attribution": [ATTRIB_OSM, ATTRIB_HEIGHTS]}
    with open(os.path.join(out, "clip.json"), "w") as fh:
        json.dump(clip, fh, indent=1)
    log("clip.json: %d polygons, vertices %s" % (len(polys), [p["vertices"] for p in polys]))

    # ---- roads + masks needed by the props
    roads, _ = road_model(osm)
    log("roads at grade: %d ways" % len(roads))
    cv = P.Canvas(EXT["e0"], EXT["e1"], EXT["n0"], EXT["n1"], a.px, a.ss)
    log("texture %d x %d px at %.3f m/px (supersample x%d)" % (cv.W, cv.H, a.px, a.ss))
    cvp = P.Canvas(EXT["e0"], EXT["e1"], EXT["n0"], EXT["n1"], 0.5, 2)
    img, dr = cvp.new()
    for r in roads:
        cvp.polyline(dr, r["xy"], r["w"])
    road_m = cvp.finish(img)
    img, dr = cvp.new()
    for r in bld_rings:
        cvp.poly(dr, r)
    bld_m = cvp.finish(img)
    img, dr = cvp.new()
    for ar in osm.areas:
        t = ar["tags"]
        if t.get("leisure") in ("park", "garden", "recreation_ground", "dog_park") or t.get("landuse") in ("grass", "recreation_ground") \
                or t.get("natural") in ("wood", "scrub", "grassland"):
            cvp.area(dr, ar["outers"], ar["inners"])
    grass_m = cvp.finish(img)
    img, dr = cvp.new()
    for ar in osm.areas:
        t = ar["tags"]
        if t.get("leisure") in ("park", "recreation_ground") or t.get("landuse") in ("grass", "recreation_ground") or t.get("natural") in ("wood", "scrub")                 or is_campus(t):
            cvp.area(dr, ar["outers"], ar["inners"])
    for ar in osm.areas:   # no trees on pitches, playgrounds, plazas, parking
        t = ar["tags"]
        if t.get("leisure") in ("pitch", "playground", "track", "swimming_pool", "sports_centre", "dog_park") or t.get("amenity") == "parking" \
                or t.get("highway") == "pedestrian" or t.get("area:highway") or t.get("place") == "square":
            cvp.area(dr, ar["outers"], [], fill=0)
    for w in osm.ways.values():
        if w["tags"].get("highway") in ("footway", "path", "cycleway", "pedestrian", "steps", "service"):
            cvp.polyline(dr, w["xy"], 5.0, fill=0)
    park_free = cvp.finish(img)
    ground = Ground(G, cells)
    props, pits, pstats = place_props(osm, roads, route, ground, cvp, road_m, bld_m, grass_m, park_free, rng)
    counts = {}
    for p in props:
        counts[p["type"]] = counts.get(p["type"], 0) + 1
    log("props:", counts, pstats)

    # ---- paint
    log("painting masks")
    # DEM water fraction at texture resolution (for the preview only: no mesh there)
    land_img = Image.fromarray((G["land"].astype(np.float32)), mode="F").resize((cv.W, cv.H), Image.BILINEAR)
    water = 1.0 - np.clip(np.asarray(land_img, np.float32), 0, 1)
    C, M = paint(cv, osm, roads, bld_rings, G, pits, rng, water)
    albedo, rough = C.to_images()
    del C, M
    alb_path = os.path.join(out, "ground_albedo.png")
    albedo.save(alb_path, optimize=False, compress_level=6)
    rough.save(os.path.join(out, "ground_rough.png"), compress_level=6)
    prev = albedo.resize((cv.W // 4, cv.H // 4), Image.LANCZOS)
    prev.save(os.path.join(out, "ground_preview.png"))
    # props debug over the preview
    dbg = prev.convert("RGB")
    dd = ImageDraw.Draw(dbg)
    sc = prev.size[0] / (EXT["e1"] - EXT["e0"])
    colours = {"car_sedan": (40, 120, 255), "car_suv": (20, 60, 200), "taxi": (255, 210, 0), "van": (255, 255, 255), "box_truck": (255, 120, 0),
               "bus": (255, 0, 255), "tree_plane": (20, 200, 40), "tree_locust": (150, 255, 60), "tree_park": (0, 120, 0),
               "street_lamp": (255, 60, 60), "traffic_signal": (0, 255, 255)}
    rp = [((x - EXT["e0"]) * sc, (EXT["n1"] - y) * sc) for x, y in route]
    dd.line(rp, fill=(255, 0, 0), width=2)
    for x, y in rp[::4]:
        r_ = (CORRIDOR_M + CANOPY_R_M) * sc
        dd.ellipse([x - r_, y - r_, x + r_, y + r_], outline=(255, 80, 80))
    for p in props:
        x, y = (p["e"] - EXT["e0"]) * sc, (EXT["n1"] - p["n"]) * sc
        c = colours[p["type"]]
        if p["type"].startswith("tree"):
            r_ = 2.0 * sc * p["scale"]
            dd.ellipse([x - r_, y - r_, x + r_, y + r_], outline=c)
        elif p["type"] in ("street_lamp", "traffic_signal"):
            dd.rectangle([x - 1, y - 1, x + 1, y + 1], fill=c)
        else:
            L = PROP_TYPES[p["type"]]["length_m"] * sc * 0.5
            h = math.radians(p["yaw_deg"])
            dd.line([(x - math.sin(h) * L, y + math.cos(h) * L), (x + math.sin(h) * L, y - math.cos(h) * L)], fill=c, width=2)
    dbg.save(os.path.join(out, "props_debug.png"))

    # ---- props.json
    props_doc = {"mission": a.mission,
                 "frame": {"lat": FRAME_LAT, "lon": FRAME_LON, "height_m": FRAME_H, "axes": "e = east m, n = north m, z = up m in the ENU tangent frame at "
                           "the origin (the same up as ground.glb, which includes the +%.2f m lift); place under the same globe anchor" % LIFT_M},
                 "yaw_convention": "compass heading of the prop's front, 0 = north (+n), clockwise positive. Unreal east-south-up yaw for a mesh whose "
                                   "front is +X: yaw_ue = yaw_deg - 90 (Scripts/world_geo.ue_yaw_deg_from_heading)",
                 "attribution": "%s (tree, lamp, signal, road positions); %s (heights)" % (ATTRIB_OSM, ATTRIB_HEIGHTS),
                 "corridor_rule": "no tree, lamp or signal within %.0f m (canopy %.0f m + %.0f m) of route_enu_m" % (CORRIDOR_M + CANOPY_R_M, CANOPY_R_M, CORRIDOR_M),
                 "types": PROP_TYPES, "counts": counts, "instances": props}
    with open(os.path.join(out, "props.json"), "w") as fh:
        json.dump(props_doc, fh, separators=(",", ":"))

    # ---- manifest
    corners = [frame.enu_to_llh(e_, n_, 0.0) for e_, n_ in ((EXT["e0"], EXT["n0"]), (EXT["e1"], EXT["n1"]))]
    files = {}
    for fn in ("ground.glb", "ground_albedo.png", "ground_rough.png", "ground_preview.png", "props_debug.png", "clip.json", "props.json", ss_osm.CACHE_NAME):
        pth = os.path.join(out, fn)
        files[fn] = {"bytes": os.path.getsize(pth), "sha256": sha256_file(pth)}
    pos = mesh["pos"]
    manifest = {
        "mission": a.mission, "generator": "Tools/street_scene/build_street_scene.py", "seed": a.seed,
        "frame": {"lat": FRAME_LAT, "lon": FRAME_LON, "height_m": FRAME_H, "note": "ENU tangent frame; glTF axes (east, up, -north) metres, as gen_hero.py"},
        "extent_enu_m": EXT,
        "extent_lonlat": {"west": float(corners[0][1]), "south": float(corners[0][0]), "east": float(corners[1][1]), "north": float(corners[1][0]),
                          "note": "lon/lat of the ENU corners (the extent is a box in the tangent plane)"},
        "texture": {"albedo": "ground_albedo.png", "roughness": "ground_rough.png", "width_px": cv.W, "height_px": cv.H, "m_per_px": a.px,
                    "supersample": a.ss, "uv": "u = (east - e0) / width, v = (n1 - north) / height (v = 0 at the north edge, glTF convention)",
                    "srgb": {"albedo": True, "roughness": False}},
        "mesh": {"file": "ground.glb", "grid_m": GRID_M, "vertices": int(len(pos)), "triangles": int(ntri), "top_triangles": int(mesh["top_tris"]),
                 "skirt_triangles": int(2 * mesh["skirt_quads"]), "skirt_m": SKIRT_M, "lift_m": LIFT_M, "land_min_height_m": LAND_MIN_H,
                 "land_cells": int(cells.sum()), "holes_filled": holes_filled, "building_dilate_m": BUILDING_DILATE_M, "street_keep_m": STREET_KEEP_M,
                 "bounds_enu_m": [[round(float(v), 2) for v in pos.min(0)], [round(float(v), 2) for v in pos.max(0)]]},
        "clip": {"file": "clip.json", "polygons": len(polys), "vertices": [p["vertices"] for p in polys]},
        "props": {"file": "props.json", "counts": counts, "stats": pstats},
        "inputs": {"dem": {"path": os.path.relpath(dem_path, ROOT).replace("\\", "/"), "sha256": sha256_file(dem_path)},
                   "buildings": {"path": os.path.relpath(bld_path, ROOT).replace("\\", "/"), "sha256": sha256_file(bld_path)},
                   "route_sha256": hashlib.sha256(json.dumps(mission["route_enu_m"]).encode()).hexdigest(),
                   "osm_cache": {"file": ss_osm.CACHE_NAME, "sha256": files[ss_osm.CACHE_NAME]["sha256"], "fetched_utc": osm_doc["fetched_utc"],
                                 "overpass_timestamp_osm_base": osm_doc.get("osm3s", {}).get("timestamp_osm_base"), "bbox_s_w_n_e": osm_doc.get("bbox_s_w_n_e")}},
        "files": files,
        "attribution": [ATTRIB_OSM, ATTRIB_HEIGHTS],
        "picture_only": "Not for flight, collision or the radar floor.",
    }
    with open(os.path.join(out, "manifest.json"), "w") as fh:
        json.dump(manifest, fh, indent=1)
    log("done ->", out)
    return 0


if __name__ == "__main__":
    sys.exit(main())
