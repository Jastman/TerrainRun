"""Low-poly instanced street props for the NYC mission (cars, taxi, van, box truck, bus, street trees, street lamp, traffic signal).

  python -B Tools/street_props/gen_props.py [--out DIR] [--no-preview]

Writes, into Content/GroundTruthData/StreetProps/ by default:
  <name>.glb, <name>_lod1.glb   one static mesh per prop (and per car paint colour), LOD1 at about 30 % of the LOD0 triangles
  props_index.json              every file: placement type, colour variant, LOD, triangles, bounds, plus the material convention
  preview.png                   software-rendered contact sheet (3/4 view, Lambert shading of the vertex colours)

Conventions (same as Tools/osm_landmarks/gen_landmarks.py write_glb, which gen_hero.py uses and Scripts/look_osm.py imports):
  * geometry is authored in an ENU frame in metres: +x = east, +y = north, +z = up; written to glTF as (e, u, -n)
  * every prop: origin at ground level in the middle of its footprint, "forward" (car nose, lamp arm, signal mast arm) along +y (north)
  * accessors: POSITION f32 VEC3, NORMAL f32 VEC3, COLOR_0 u8 normalized VEC4, TEXCOORD_0 f32 VEC2 (all zero here), indices u32
  * COLOR_0.rgb = LINEAR albedo (sRGB design colours are converted), COLOR_0.a = roughness (0 mirror .. 1 rough)
  * hard surfaces are flat shaded (unshared vertices, face normals); tree canopies carry smooth normals
Third-party: none (all geometry procedural). Deterministic (fixed seeds).
"""
import argparse
import hashlib
import json
import math
import os
import struct
import sys

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
DEFAULT_OUT = os.path.join(ROOT, "Content", "GroundTruthData", "StreetProps")

BUDGET = {"car": 1500, "bus": 2000, "truck": 2000, "tree": 3000, "lamp": 400, "signal": 600}


# ----------------------------------------------------------------------------------------------------------------- colours
def srgb_to_linear(c):
    c = c / 255.0
    return ((c + 0.055) / 1.055) ** 2.4 if c > 0.04045 else c / 12.92


def C(r, g, b, rough):
    """Design colour in sRGB 0..255 -> (linear r, g, b, roughness)."""
    return (srgb_to_linear(r), srgb_to_linear(g), srgb_to_linear(b), float(rough))


def CL(r, g, b, rough):
    """Colour already in linear 0..1."""
    return (float(r), float(g), float(b), float(rough))


def scale_col(col, k):
    return (min(1.0, col[0] * k), min(1.0, col[1] * k), min(1.0, col[2] * k), col[3])


GLASS = CL(0.028, 0.032, 0.036, 0.05)
GLASS_BUS = CL(0.035, 0.040, 0.045, 0.05)
TYRE = C(28, 28, 30, 0.9)
RIM = C(175, 178, 182, 0.2)
RIM_DARK = C(90, 92, 96, 0.3)
CHROME = C(200, 202, 205, 0.2)
TRIM = C(22, 22, 24, 0.6)
UNDER = C(18, 18, 18, 0.9)
HEADLIGHT = C(225, 228, 230, 0.1)
TAILLIGHT = C(165, 18, 16, 0.2)
AMBER = C(230, 120, 20, 0.2)
PLATE = C(215, 215, 205, 0.6)

PAINTS = {
    "car_sedan": {"white": C(232, 232, 228, 0.35), "black": C(16, 16, 18, 0.35), "silver": C(168, 171, 176, 0.35),
                  "darkblue": C(24, 38, 78, 0.35), "red": C(150, 18, 20, 0.35), "darkgrey": C(58, 60, 64, 0.35)},
    "car_suv": {"black": C(16, 16, 18, 0.35), "white": C(232, 232, 228, 0.35), "grey": C(108, 110, 114, 0.35),
                "darkgreen": C(30, 54, 40, 0.35)},
    "van": {"white": C(235, 235, 232, 0.4), "silver": C(168, 171, 176, 0.35)},
}
TAXI_YELLOW = C(247, 186, 12, 0.35)


# ----------------------------------------------------------------------------------------------------------------- mesh
class Mesh:
    """ENU mesh. Flat triangles get their own three vertices; smooth patches share vertices."""

    def __init__(self):
        self.pos, self.nor, self.col, self.idx = [], [], [], []

    def tri(self, a, b, c, col, inside=None, normal=None):
        a, b, c = np.asarray(a, float), np.asarray(b, float), np.asarray(c, float)
        n = np.cross(b - a, c - a)
        ln = float(np.linalg.norm(n))
        if ln < 1e-10:
            return
        n /= ln
        flip = False
        if inside is not None:
            flip = float(np.dot(n, (a + b + c) / 3.0 - np.asarray(inside, float))) < 0.0
        elif normal is not None:
            flip = float(np.dot(n, np.asarray(normal, float))) < 0.0
        if flip:
            b, c, n = c, b, -n
        base = len(self.pos)
        for p in (a, b, c):
            self.pos.append(tuple(float(v) for v in p))
            self.nor.append(tuple(float(v) for v in n))
            self.col.append(col)
        self.idx += [base, base + 1, base + 2]

    def quad(self, a, b, c, d, col, inside=None, normal=None):
        self.tri(a, b, c, col, inside, normal)
        self.tri(a, c, d, col, inside, normal)

    def poly(self, pts, col, inside=None, normal=None):
        for i in range(1, len(pts) - 1):
            self.tri(pts[0], pts[i], pts[i + 1], col, inside, normal)

    def smooth(self, verts, faces, cols):
        verts = np.asarray(verts, float)
        faces = np.asarray(faces, int)
        fn = np.cross(verts[faces[:, 1]] - verts[faces[:, 0]], verts[faces[:, 2]] - verts[faces[:, 0]])
        vn = np.zeros_like(verts)
        for k in range(3):
            np.add.at(vn, faces[:, k], fn)
        vn /= np.maximum(np.linalg.norm(vn, axis=1, keepdims=True), 1e-12)
        base = len(self.pos)
        for p, n, c in zip(verts, vn, cols):
            self.pos.append(tuple(float(v) for v in p))
            self.nor.append(tuple(float(v) for v in n))
            self.col.append(c)
        self.idx += [int(i) + base for i in faces.reshape(-1)]

    @property
    def ntri(self):
        return len(self.idx) // 3


def box(m, x0, x1, y0, y1, z0, z1, col, skip=(), cols=None):
    """Axis-aligned box. skip: faces to omit among '-x','+x','-y','+y','-z','+z'. cols: per-face colour override."""
    cols = cols or {}
    ctr = ((x0 + x1) / 2, (y0 + y1) / 2, (z0 + z1) / 2)
    P = lambda x, y, z: (x, y, z)  # noqa: E731
    faces = {
        "-x": [P(x0, y0, z0), P(x0, y1, z0), P(x0, y1, z1), P(x0, y0, z1)],
        "+x": [P(x1, y0, z0), P(x1, y1, z0), P(x1, y1, z1), P(x1, y0, z1)],
        "-y": [P(x0, y0, z0), P(x1, y0, z0), P(x1, y0, z1), P(x0, y0, z1)],
        "+y": [P(x0, y1, z0), P(x1, y1, z0), P(x1, y1, z1), P(x0, y1, z1)],
        "-z": [P(x0, y0, z0), P(x1, y0, z0), P(x1, y1, z0), P(x0, y1, z0)],
        "+z": [P(x0, y0, z1), P(x1, y0, z1), P(x1, y1, z1), P(x0, y1, z1)],
    }
    for k, q in faces.items():
        if k in skip:
            continue
        m.quad(*q, cols.get(k, col), inside=ctr)


def frame_for(axis):
    axis = np.asarray(axis, float)
    axis = axis / np.linalg.norm(axis)
    ref = np.array([0.0, 0.0, 1.0]) if abs(axis[2]) < 0.9 else np.array([1.0, 0.0, 0.0])
    u = np.cross(axis, ref)
    u /= np.linalg.norm(u)
    v = np.cross(axis, u)
    return axis, u, v


def cylinder(m, p0, p1, r0, r1, n, col, cap0=False, cap1=True, phase=0.0, face_cols=None):
    """Flat-shaded n-gon frustum from p0 (radius r0) to p1 (radius r1)."""
    p0, p1 = np.asarray(p0, float), np.asarray(p1, float)
    axis, u, v = frame_for(p1 - p0)
    ang = [phase + 2 * math.pi * k / n for k in range(n)]
    ring0 = [p0 + r0 * (math.cos(a) * u + math.sin(a) * v) for a in ang]
    ring1 = [p1 + r1 * (math.cos(a) * u + math.sin(a) * v) for a in ang]
    for k in range(n):
        k2 = (k + 1) % n
        mid = 0.5 * (p0 + p1)
        c = face_cols[k] if face_cols is not None else col
        # inside reference on the local axis at the quad's own height keeps winding right on strongly tapered pieces
        m.quad(ring0[k], ring0[k2], ring1[k2], ring1[k], c, normal=(0.5 * (ring0[k] + ring1[k2]) - mid) -
               np.dot(0.5 * (ring0[k] + ring1[k2]) - mid, axis) * axis)
    if cap0 and r0 > 0:
        m.poly(ring0[::-1], col, normal=-axis)
    if cap1 and r1 > 0:
        m.poly(ring1, col, normal=axis)
    return ring0, ring1


def loft(m, ys, sections, colour_fn, caps=(True, True)):
    """Loft along +y. sections[i] = list of (x, z) forming a closed convex-ish loop (same count every station).
    colour_fn(seg, strip) -> colour. Quads are oriented away from the section centroid."""
    n = len(sections[0])
    for s in range(len(ys) - 1):
        A, B = sections[s], sections[s + 1]
        ca = np.mean(np.asarray(A, float), axis=0)
        cb = np.mean(np.asarray(B, float), axis=0)
        ctr = (0.5 * (ca[0] + cb[0]), 0.5 * (ys[s] + ys[s + 1]), 0.5 * (ca[1] + cb[1]))
        for j in range(n):
            j2 = (j + 1) % n
            p0 = (A[j][0], ys[s], A[j][1])
            p1 = (A[j2][0], ys[s], A[j2][1])
            p2 = (B[j2][0], ys[s + 1], B[j2][1])
            p3 = (B[j][0], ys[s + 1], B[j][1])
            col = colour_fn(s, j)
            if col is None:
                continue
            m.quad(p0, p1, p2, p3, col, inside=ctr)
    for end, sgn in ((0, -1.0), (-1, 1.0)):
        if not caps[0 if end == 0 else 1]:
            continue
        sec = sections[end]
        pts = [(x, ys[end], z) for x, z in sec]
        c = caps[0 if end == 0 else 1]
        col = c if isinstance(c, tuple) else colour_fn(-1 if end == 0 else len(ys) - 1, -1)
        m.poly(pts, col, normal=(0, sgn, 0))


# ----------------------------------------------------------------------------------------------------------------- vehicles
# Car body station table: (y, half-width, z_bottom, z_sill, z_belt, roof half-width, z_roof). Segment kinds between stations:
#   body  - no glass;  ws - windshield (top glass + side quarter glass);  cab - roof + side glass;  bp - B pillar (black trim)
#   rg    - rear glass, body-coloured C pillar;  rgs - rear glass with side glass (SUV / hatch)
STRIPS_LOD0 = ["rocker", "side", "glass", "rail", "top", "rail", "glass", "side", "rocker", "under"]
STRIPS_LOD1 = ["rocker", "side", "glass", "top", "glass", "side", "rocker", "under"]


def car_section(st, lod):
    _, w, zb, zs, zbelt, wr, zr = st
    rail = 0.07 if zr - zbelt > 0.2 else 0.0
    zd = max(zbelt, zr - rail)
    pts_r = [(w - 0.07, zb), (w, zs), (w, zbelt)]
    if lod == 0:
        pts_r += [(wr, zd), (wr - 0.07, zr)]
    else:
        pts_r += [(wr - 0.04, zr)]
    pts_l = [(-x, z) for x, z in reversed(pts_r)]
    return pts_r + pts_l   # closes back from left-bottom to right-bottom (the 'under' strip)


def car_shell(m, stations, kinds, paint, lod, keep=None, rocker=None):
    if lod == 1:
        sel = [0]
        for k in range(1, len(stations) - 1):
            a, b = kinds[k - 1], kinds[k]
            if keep and k in keep:
                sel.append(k)
            elif "bp" in (a, b):
                continue
            elif a != b:
                sel.append(k)
        sel.append(len(stations) - 1)
        new_kinds = []
        for i in range(len(sel) - 1):
            ks = [kinds[t] for t in range(sel[i], sel[i + 1]) if kinds[t] != "bp"]
            new_kinds.append(ks[0] if ks else "cab")
        stations = [stations[k] for k in sel]
        kinds = new_kinds
    strips = STRIPS_LOD0 if lod == 0 else STRIPS_LOD1
    secs = [car_section(st, lod) for st in stations]
    ys = [st[0] for st in stations]
    rock = rocker or paint

    def colour(seg, j):
        if seg < 0 or seg >= len(kinds):
            return paint
        kind, strip = kinds[seg], strips[j]
        if strip == "under":
            return UNDER
        if strip == "rocker":
            return rock
        if strip == "side":
            return paint
        if strip == "glass":
            if kind in ("ws", "cab", "rgs"):
                return GLASS
            if kind == "bp":
                return TRIM
            return paint
        if strip == "rail":
            return paint
        if strip == "top":
            return GLASS if kind in ("ws", "rg", "rgs") else paint
        return paint

    loft(m, ys, secs, colour, caps=(paint, paint))
    return stations


def wheel(m, cx, cy, r, width, side, n, rim_col=RIM, lod=0):
    """Tyre on the x axis; side = +1 (east) or -1 (west); only the outer face is capped (the inner one is never seen)."""
    x_out = cx + side * width / 2
    x_in = cx - side * width / 2
    axis = np.array([side, 0.0, 0.0])
    ang = [math.pi / n + 2 * math.pi * k / n for k in range(n)]
    ring = lambda x, rr: [np.array([x, cy + rr * math.cos(a), r + rr * math.sin(a)]) for a in ang]  # noqa: E731
    out_r, in_r = ring(x_out, r * 0.93), ring(x_in, r * 0.93)
    tread_o, tread_i = ring(x_out - side * 0.03, r), ring(x_in + side * 0.03, r)
    hub = np.array([cx, cy, r])
    for k in range(n):
        k2 = (k + 1) % n
        m.quad(tread_i[k], tread_i[k2], tread_o[k2], tread_o[k], TYRE, inside=hub)
        if lod == 0:
            m.quad(tread_o[k], tread_o[k2], out_r[k2], out_r[k], TYRE, inside=hub - axis * 0.3)
            m.quad(tread_i[k], tread_i[k2], in_r[k2], in_r[k], TYRE, inside=hub + axis * 0.3)
    if lod == 0:
        rim = ring(x_out - side * 0.015, r * 0.62)
        for k in range(n):
            k2 = (k + 1) % n
            m.quad(out_r[k], out_r[k2], rim[k2], rim[k], TYRE, normal=axis)
        cen = np.array([x_out - side * 0.03, cy, r])
        for k in range(n):
            k2 = (k + 1) % n
            m.tri(cen, rim[k], rim[k2], rim_col if k % 2 == 0 else scale_col(rim_col, 0.55), normal=axis)
    else:
        m.poly(tread_o, TYRE, normal=axis)
        m.poly(ring(x_out - side * 0.03 + side * 0.005, r * 0.55), rim_col, normal=axis)


def arch(m, x, cy, r, side, col=UNDER, n=7):
    """Dark half-disc decal just proud of the body side behind each tyre: reads as a wheel arch."""
    pts = [np.array([x, cy, r + 0.02])]
    for k in range(n + 1):
        a = math.pi * k / n
        pts.append(np.array([x, cy + (r + 0.07) * math.cos(a), r + 0.02 + (r + 0.07) * math.sin(a)]))
    pts.append(np.array([x, cy - (r + 0.07), 0.12]))
    pts.append(np.array([x, cy + (r + 0.07), 0.12]))
    nrm = (side, 0, 0)
    for k in range(1, n + 1):
        m.tri(pts[0], pts[k], pts[k + 1], col, normal=nrm)
    m.quad(pts[1], pts[n + 1], pts[n + 2], pts[n + 3], col, normal=nrm)


def mirrors(m, y, z, w, paint):
    for s in (-1, 1):
        x0, x1 = s * (w - 0.02), s * (w + 0.20)
        box(m, min(x0, x1), max(x0, x1), y - 0.06, y + 0.04, z, z + 0.14, paint, skip=("-x" if s > 0 else "+x",),
            cols={"-y": TRIM})


def lights_front(m, y, w, z0, z1, inset=0.08, grille=True, width=0.30, depth=0.12):
    for s in (-1, 1):
        xa, xb = s * (w - inset - width), s * (w - inset)
        box(m, min(xa, xb), max(xa, xb), y - depth, y + 0.012, z0, z1, HEADLIGHT, skip=("-y",))
    if grille:
        gw = w - inset - width - 0.06
        box(m, -gw, gw, y - depth, y + 0.006, z0 - 0.16, z1 - 0.02, TRIM, skip=("-y",))


def lights_rear(m, y, w, z0, z1, inset=0.05, width=0.28, depth=0.10):
    for s in (-1, 1):
        xa, xb = s * (w - inset - width), s * (w - inset)
        box(m, min(xa, xb), max(xa, xb), y - 0.012, y + depth, z0, z1, TAILLIGHT, skip=("+y",))


def plate(m, y, z, front):
    s = 1 if front else -1
    m.quad((-0.26, y + s * 0.015, z), (0.26, y + s * 0.015, z), (0.26, y + s * 0.015, z + 0.15), (-0.26, y + s * 0.015, z + 0.15),
           PLATE, normal=(0, s, 0))


def light_decals(m, yf, yr, w, zf, zr):
    for s in (-1, 1):
        for y, zz, col, sg in ((yf, zf, HEADLIGHT, 1), (yr, zr, TAILLIGHT, -1)):
            xa, xb = s * (w - 0.36), s * (w - 0.08)
            m.quad((min(xa, xb), y + sg * 0.01, zz), (max(xa, xb), y + sg * 0.01, zz), (max(xa, xb), y + sg * 0.01, zz + 0.12),
                   (min(xa, xb), y + sg * 0.01, zz + 0.12), col, normal=(0, sg, 0))


SEDAN = [
    (-2.40, 0.84, 0.32, 0.42, 0.80, 0.74, 0.82),
    (-2.32, 0.90, 0.24, 0.36, 0.95, 0.80, 0.97),
    (-2.05, 0.92, 0.21, 0.33, 1.00, 0.84, 1.03),
    (-1.55, 0.925, 0.20, 0.33, 1.00, 0.80, 1.04),
    (-0.85, 0.925, 0.20, 0.33, 0.98, 0.66, 1.42),
    (-0.10, 0.925, 0.20, 0.33, 0.97, 0.67, 1.45),
    (0.00, 0.925, 0.20, 0.33, 0.97, 0.67, 1.45),
    (0.50, 0.925, 0.20, 0.33, 0.96, 0.68, 1.44),
    (1.25, 0.925, 0.20, 0.33, 0.93, 0.80, 0.96),
    (1.85, 0.915, 0.21, 0.33, 0.87, 0.80, 0.89),
    (2.25, 0.88, 0.24, 0.35, 0.76, 0.74, 0.78),
    (2.40, 0.80, 0.30, 0.40, 0.62, 0.66, 0.64),
]
SEDAN_KINDS = ["body", "body", "body", "rg", "cab", "bp", "cab", "ws", "body", "body", "body"]

SUV = [
    (-2.50, 0.94, 0.36, 0.50, 1.05, 0.86, 1.08),
    (-2.42, 0.98, 0.30, 0.45, 1.12, 0.86, 1.76),
    (-2.20, 1.00, 0.28, 0.42, 1.14, 0.84, 1.79),
    (-0.15, 1.00, 0.28, 0.42, 1.14, 0.84, 1.80),
    (-0.05, 1.00, 0.28, 0.42, 1.14, 0.84, 1.80),
    (0.75, 1.00, 0.28, 0.42, 1.13, 0.84, 1.79),
    (1.40, 1.00, 0.28, 0.42, 1.12, 0.90, 1.16),
    (2.10, 0.99, 0.29, 0.42, 1.07, 0.90, 1.09),
    (2.42, 0.95, 0.32, 0.45, 0.98, 0.86, 1.00),
    (2.50, 0.88, 0.38, 0.48, 0.86, 0.80, 0.88),
]
SUV_KINDS = ["body", "rgs", "cab", "bp", "cab", "ws", "body", "body", "body"]

VAN = [
    (-2.65, 0.98, 0.42, 0.55, 1.10, 0.92, 2.22),
    (-2.55, 1.00, 0.36, 0.50, 1.12, 0.94, 2.30),
    (0.55, 1.00, 0.36, 0.50, 1.12, 0.94, 2.30),
    (0.70, 1.00, 0.36, 0.50, 1.12, 0.94, 2.29),
    (1.25, 1.00, 0.36, 0.50, 1.12, 0.94, 2.24),
    (1.95, 1.00, 0.38, 0.50, 1.12, 0.92, 1.22),
    (2.45, 0.98, 0.40, 0.52, 1.04, 0.88, 1.08),
    (2.65, 0.90, 0.42, 0.55, 0.92, 0.82, 0.95),
]
VAN_KINDS = ["body", "body", "bp", "cab", "ws", "body", "body"]


def build_car(kind, paint, lod, taxi=False):
    m = Mesh()
    if kind == "sedan":
        st, kinds, r, wb, mir = SEDAN, SEDAN_KINDS, 0.33, (1.45, -1.38), (1.18, 0.93)
        rocker = None
    else:
        st, kinds, r, wb, mir = SUV, SUV_KINDS, 0.38, (1.52, -1.45), (1.30, 1.10)
        rocker = TRIM
    car_shell(m, st, kinds, paint, lod, keep={9} if kind == "sedan" else {7}, rocker=rocker)
    w = st[3][1]
    yf, yr = st[-1][0], st[0][0]
    n = 14 if lod == 0 else 6
    for cy in wb:
        for s in (-1, 1):
            if lod == 0:
                arch(m, s * (w + 0.006), cy, r, s)
            wheel(m, s * (w - 0.075), cy, r, 0.23, s, n, lod=lod)
    if lod == 0:
        if kind == "sedan":
            lights_front(m, 2.33, 0.86, 0.60, 0.70, inset=0.04, width=0.28)
            lights_rear(m, -2.36, 0.88, 0.80, 0.91, inset=0.03)
            plate(m, 2.40, 0.36, True)
            plate(m, -2.40, 0.50, False)
            box(m, -0.80, 0.80, 2.30, 2.43, 0.28, 0.36, TRIM, skip=("-y", "-z"))
            box(m, -0.84, 0.84, -2.44, -2.32, 0.30, 0.40, TRIM, skip=("+y", "-z"))
        else:
            lights_front(m, 2.44, 0.93, 0.82, 0.94, inset=0.04, width=0.30)
            lights_rear(m, -2.47, 0.97, 1.05, 1.30, inset=0.03, width=0.16)
            plate(m, 2.50, 0.50, True)
            plate(m, -2.50, 0.62, False)
            box(m, -0.90, 0.90, 2.40, 2.54, 0.32, 0.46, TRIM, skip=("-y", "-z"))
            box(m, -0.94, 0.94, -2.55, -2.42, 0.34, 0.48, TRIM, skip=("+y", "-z"))
            # roof rails
            for s in (-1, 1):
                box(m, s * 0.70 - 0.03, s * 0.70 + 0.03, -1.9, 0.6, 1.80, 1.85, TRIM, skip=("-z",))
        mirrors(m, mir[0], mir[1], w, paint)
    else:
        if kind == "sedan":
            light_decals(m, 2.36, -2.37, 0.86, 0.60, 0.80)
        else:
            light_decals(m, 2.46, -2.47, 0.93, 0.82, 1.08)
    if taxi:
        top = st[5][6]
        # roof sign: dark base + white lit sign box, long axis across the car
        if lod == 0:
            box(m, -0.38, 0.38, -0.40, -0.12, top, top + 0.06, TRIM, skip=("-z",))
            box(m, -0.34, 0.34, -0.36, -0.16, top + 0.06, top + 0.33, C(238, 236, 225, 0.3), skip=("-z",),
                cols={"+y": C(250, 240, 210, 0.2), "-y": C(250, 240, 210, 0.2)})
            # dark checker band along the doors (NYC taxi read without any text or logo)
            for s in (-1, 1):
                x = s * (w + 0.004)
                for k in range(10):
                    y0 = -1.0 + 0.2 * k
                    col = TRIM if k % 2 == 0 else TAXI_YELLOW
                    m.quad((x, y0, 0.52), (x, y0 + 0.2, 0.52), (x, y0 + 0.2, 0.58), (x, y0, 0.58), col, normal=(s, 0, 0))
        else:
            box(m, -0.36, 0.36, -0.38, -0.14, top, top + 0.33, C(238, 236, 225, 0.3), skip=("-z",))
    return m


def build_van(paint, lod):
    m = Mesh()
    car_shell(m, VAN, VAN_KINDS, paint, lod, keep={5}, rocker=TRIM)
    w = 1.0
    n = 14 if lod == 0 else 6
    for cy in (1.75, -1.75):
        for s in (-1, 1):
            if lod == 0:
                arch(m, s * (w + 0.006), cy, 0.36, s)
            wheel(m, s * (w - 0.075), cy, 0.36, 0.23, s, n, rim_col=RIM_DARK, lod=lod)
    if lod == 0:
        lights_front(m, 2.55, 0.95, 0.82, 0.96, inset=0.03, width=0.28)
        lights_rear(m, -2.62, 0.99, 0.80, 1.40, inset=0.02, width=0.12)
        plate(m, 2.65, 0.48, True)
        plate(m, -2.65, 0.60, False)
        box(m, -0.95, 0.95, 2.52, 2.70, 0.38, 0.56, TRIM, skip=("-y", "-z"))
        box(m, -0.98, 0.98, -2.70, -2.55, 0.38, 0.54, TRIM, skip=("+y", "-z"))
        # rear door split and sliding-door rail (+x curb side)
        m.quad((-0.01, -2.656, 0.6), (0.01, -2.656, 0.6), (0.01, -2.656, 2.1), (-0.01, -2.656, 2.1), TRIM, normal=(0, -1, 0))
        m.quad((-0.88, -2.656, 1.35), (0.88, -2.656, 1.35), (0.88, -2.656, 1.95), (-0.88, -2.656, 1.95), GLASS, normal=(0, -1, 0))
        m.quad((1.004, -0.9, 1.95), (1.004, 0.5, 1.95), (1.004, 0.5, 2.0), (1.004, -0.9, 2.0), TRIM, normal=(1, 0, 0))
        mirrors(m, 1.55, 1.25, w, TRIM)
    else:
        light_decals(m, 2.58, -2.66, 0.95, 0.82, 0.90)
    return m


def build_box_truck(lod):
    m = Mesh()
    white = C(236, 236, 232, 0.45)
    cab_col = C(232, 232, 228, 0.35)
    # cab (front 2.8 m) as a short-hood loft
    cab = [
        (1.10, 1.08, 0.70, 0.85, 1.55, 1.02, 2.70),
        (2.75, 1.10, 0.70, 0.85, 1.55, 1.02, 2.70),
        (3.30, 1.10, 0.70, 0.85, 1.50, 1.02, 1.60),
        (3.85, 1.08, 0.72, 0.85, 1.35, 0.98, 1.40),
        (4.00, 1.00, 0.74, 0.88, 1.15, 0.92, 1.20),
    ]
    car_shell(m, cab, ["cab", "ws", "body", "body"], cab_col, lod, keep={3}, rocker=TRIM)
    # cargo box
    bx0, bx1, by0, by1, bz0, bz1 = -1.25, 1.25, -4.0, 1.0, 0.95, 3.6
    box(m, bx0, bx1, by0, by1, bz0, bz1, white, cols={"-z": UNDER})
    if lod == 0:
        # roll-up door frame and slats on the back
        for k in range(6):
            z = 1.15 + 0.38 * k
            m.quad((-1.1, by0 - 0.004, z), (1.1, by0 - 0.004, z), (1.1, by0 - 0.004, z + 0.03), (-1.1, by0 - 0.004, z + 0.03),
                   C(150, 150, 148, 0.5), normal=(0, -1, 0))
        box(m, -1.27, 1.27, -4.06, -3.98, 0.95, 1.12, TRIM)
        box(m, -1.27, 1.27, -4.06, -3.98, 3.48, 3.62, TRIM, skip=("-z",))
        # side rub rail
        for s in (-1, 1):
            x = s * 1.254
            m.quad((x, by0, 1.05), (x, by1, 1.05), (x, by1, 1.18), (x, by0, 1.18), C(120, 122, 125, 0.4), normal=(s, 0, 0))
        # rear bumper and lights
        box(m, -1.10, 1.10, -4.15, -3.95, 0.48, 0.62, TRIM)
        lights_rear(m, -4.07, 1.22, 1.00, 1.08, inset=0.02, width=0.18, depth=0.06)
        lights_front(m, 3.96, 0.98, 0.90, 1.02, inset=0.03, width=0.26)
        box(m, -1.05, 1.05, 3.92, 4.10, 0.55, 0.78, TRIM, skip=("-y",))
        mirrors(m, 3.10, 1.65, 1.10, TRIM)
    else:
        light_decals(m, 3.98, -4.0, 1.0, 0.92, 1.0)
    # chassis rails
    box(m, -0.55, 0.55, -4.0, 3.9, 0.55, 0.95, UNDER, skip=("+z",))
    n = 14 if lod == 0 else 6
    r = 0.50
    for s in (-1, 1):
        wheel(m, s * 1.00, 2.90, r, 0.28, s, n, rim_col=RIM, lod=lod)
        wheel(m, s * 0.98, -2.55, r, 0.28, s, n, rim_col=RIM, lod=lod)      # dual rear: outer
        if lod == 0:
            wheel(m, s * 0.70, -2.55, r, 0.26, s, 8, rim_col=RIM_DARK, lod=1)   # inner dual, barely visible
            arch(m, s * 1.106, 2.90, r, s)
    return m


def build_bus(lod):
    m = Mesh()
    body = C(226, 228, 230, 0.35)
    stripe = C(25, 70, 160, 0.35)
    L, W = 12.2, 1.30
    zb, zs, zbelt, zwin, zr = 0.32, 0.50, 1.15, 2.55, 3.20
    yb, yf = -L / 2, L / 2

    def sec(w, zb_, zbelt_, zwin_, zr_):
        if lod == 0:
            r = [(w - 0.05, zb_), (w, zs), (w, zbelt_), (w, zwin_), (w - 0.06, zr_ - 0.12), (w - 0.22, zr_)]
        else:
            r = [(w - 0.05, zb_), (w, zbelt_), (w, zwin_), (w - 0.18, zr_)]
        return r + [(-x, z) for x, z in reversed(r)]

    strips = ["rocker", "side", "glass", "cant", "roofedge", "top", "roofedge", "cant", "glass", "side", "rocker", "under"] if lod == 0 \
        else ["side", "glass", "roofedge", "top", "roofedge", "glass", "side", "under"]
    side_of = ["R"] * 5 + ["T"] + ["L"] * 5 + ["U"] if lod == 0 else ["R"] * 3 + ["T"] + ["L"] * 3 + ["U"]
    # stations: intervals (y0, y1, kind) from the back to the front; window bays separated by pillars; doors on the +x curb side
    front_door = (yf - 1.55, yf - 0.35)
    mid_door = (-0.2, 1.1)

    def bays(a, b):
        nb = max(1, round((b - a) / 1.45))
        step = (b - a) / nb
        out = []
        for k in range(nb):
            out += [(a + k * step, a + k * step + 0.12, "pillar"), (a + k * step + 0.12, a + (k + 1) * step, "win")]
        return out
    if lod == 0:
        iv = [(yb, yb + 0.12, "end"), (yb + 0.12, yb + 0.9, "panel")] + bays(yb + 0.9, mid_door[0]) + [(mid_door[0], mid_door[1], "door")] \
            + bays(mid_door[1], front_door[0]) + [(front_door[0], front_door[1], "door"), (yf - 0.35, yf - 0.12, "fws"), (yf - 0.12, yf, "fws2")]
    else:
        iv = [(yb, yb + 0.9, "panel"), (yb + 0.9, yf - 0.35, "win"), (yf - 0.35, yf, "fws")]
    ys = [yb] + [b for _, b, _ in iv]
    kinds = [k for _, _, k in iv]
    secs = []
    for y in ys:
        if y > yf - 0.4:
            t = (y - (yf - 0.35)) / 0.35 if y > yf - 0.35 else 0.0
            secs.append(sec(W - 0.06 * t, zb + 0.06 * t, zbelt - 0.05 * t, zwin + 0.15 * t, zr - 0.10 * t))
        elif y < yb + 0.13:
            t = (yb + 0.12 - y) / 0.12
            secs.append(sec(W - 0.06 * t, zb + 0.06 * t, zbelt, zwin, zr - 0.06 * t))
        else:
            secs.append(sec(W, zb, zbelt, zwin, zr))

    def colour(seg, j):
        if seg < 0 or seg >= len(kinds):
            return body
        k, strip, side = kinds[seg], strips[j], side_of[j]
        if strip == "under":
            return UNDER
        if strip == "rocker":
            return TRIM
        if strip == "side":
            if k == "door" and side == "R":
                return GLASS_BUS
            return stripe if lod == 1 else body
        if strip == "glass":
            if k in ("win", "fws", "fws2") or (k == "door" and side == "R") or (k == "door" and side == "L"):
                return GLASS_BUS
            return body
        if strip == "cant":
            return TRIM if k in ("fws", "fws2") else body
        return body

    loft(m, ys, secs, colour, caps=(body, body))
    if lod == 0:
        # blue stripe band along both sides (generic livery, no lettering)
        for s in (-1, 1):
            x = s * (W + 0.004)
            segs = [(ys[i], ys[i + 1]) for i in range(len(kinds)) if not (kinds[i] == "door" and s > 0)]
            for a, b in segs:
                m.quad((x, a, 0.85), (x, b, 0.85), (x, b, 1.05), (x, a, 1.05), stripe, normal=(s, 0, 0))
        # front: big windshield, destination sign, headlights, bumper
        y = yf + 0.004
        m.quad((-1.18, y, 1.05), (1.18, y, 1.05), (1.18, y, 2.70), (-1.18, y, 2.70), GLASS_BUS, normal=(0, 1, 0))
        m.quad((-1.0, y, 2.78), (1.0, y, 2.78), (1.0, y, 3.02), (-1.0, y, 3.02), C(25, 22, 18, 0.2), normal=(0, 1, 0))
        m.quad((-0.6, y + 0.002, 2.84), (0.6, y + 0.002, 2.84), (0.6, y + 0.002, 2.96), (-0.6, y + 0.002, 2.96), AMBER, normal=(0, 1, 0))
        lights_front(m, yf, 1.24, 0.62, 0.78, inset=0.04, width=0.30, grille=False, depth=0.05)
        box(m, -1.26, 1.26, yf - 0.05, yf + 0.14, 0.30, 0.55, TRIM, skip=("-y",))
        # rear: small window, tail lights, bumper
        y = yb - 0.004
        m.quad((-0.9, y, 2.2), (0.9, y, 2.2), (0.9, y, 2.75), (-0.9, y, 2.75), GLASS_BUS, normal=(0, -1, 0))
        m.quad((-1.0, y, 1.0), (1.0, y, 1.0), (1.0, y, 1.9), (-1.0, y, 1.9), C(180, 182, 184, 0.5), normal=(0, -1, 0))
        lights_rear(m, yb - 0.01, 1.24, 0.70, 1.20, inset=0.04, width=0.14, depth=0.04)
        box(m, -1.26, 1.26, yb - 0.14, yb + 0.05, 0.30, 0.55, TRIM, skip=("+y",))
        # roof HVAC pod
        box(m, -0.8, 0.8, -3.0, 1.5, zr - 0.02, zr + 0.22, C(205, 207, 210, 0.4), skip=("-z",))
        mirrors(m, yf - 0.1, 2.35, W, TRIM)
    else:
        y = yf + 0.004
        m.quad((-1.18, y, 1.05), (1.18, y, 1.05), (1.18, y, 2.95), (-1.18, y, 2.95), GLASS_BUS, normal=(0, 1, 0))
        light_decals(m, yf, yb, 1.24, 0.62, 0.9)
    n = 14 if lod == 0 else 6
    for cy in (yf - 2.45, yb + 3.05):
        for s in (-1, 1):
            wheel(m, s * (W - 0.11), cy, 0.50, 0.30, s, n, rim_col=RIM, lod=lod)
            if lod == 0:
                arch(m, s * (W + 0.006), cy, 0.50, s)
    return m


# ----------------------------------------------------------------------------------------------------------------- trees
_ICO = {}


def icosphere(sub):
    if sub in _ICO:
        return _ICO[sub]
    t = (1 + 5 ** 0.5) / 2
    v = [(-1, t, 0), (1, t, 0), (-1, -t, 0), (1, -t, 0), (0, -1, t), (0, 1, t), (0, -1, -t), (0, 1, -t),
         (t, 0, -1), (t, 0, 1), (-t, 0, -1), (-t, 0, 1)]
    v = [np.array(p, float) / np.linalg.norm(p) for p in v]
    f = [(0, 11, 5), (0, 5, 1), (0, 1, 7), (0, 7, 10), (0, 10, 11), (1, 5, 9), (5, 11, 4), (11, 10, 2), (10, 7, 6), (7, 1, 8),
         (3, 9, 4), (3, 4, 2), (3, 2, 6), (3, 6, 8), (3, 8, 9), (4, 9, 5), (2, 4, 11), (6, 2, 10), (8, 6, 7), (9, 8, 1)]
    for _ in range(sub):
        cache, nf = {}, []

        def mid(a, b):
            key = (min(a, b), max(a, b))
            if key not in cache:
                p = v[a] + v[b]
                v.append(p / np.linalg.norm(p))
                cache[key] = len(v) - 1
            return cache[key]
        for a, b, c in f:
            ab, bc, ca = mid(a, b), mid(b, c), mid(c, a)
            nf += [(a, ab, ca), (b, bc, ab), (c, ca, bc), (ab, bc, ca)]
        f = nf
    _ICO[sub] = (np.array(v), np.array(f))
    return _ICO[sub]


class Noise:
    def __init__(self, rng, k=6, f=(0.6, 2.2)):
        self.d = rng.normal(size=(k, 3))
        self.d /= np.linalg.norm(self.d, axis=1, keepdims=True)
        self.f = rng.uniform(f[0], f[1], size=k)
        self.ph = rng.uniform(0, 2 * math.pi, size=k)

    def __call__(self, p):
        p = np.atleast_2d(p)
        return np.sin(p @ self.d.T * self.f + self.ph).mean(axis=1) * 1.6


TREES = {
    # height, fork height, trunk radius, limbs, canopy blob layout seed, colours (sRGB) and the canopy shape
    "tree_plane": {"seed": 11, "fork": 2.7, "r": 0.175, "limbs": 4, "bark": [(128, 124, 100), (178, 170, 140), (100, 98, 80)],
                   "leaf": (72, 102, 44), "leaf2": (96, 120, 52), "blobs": 7, "small": 5, "spread": 2.3, "rb": (1.9, 2.6), "zc": (5.0, 8.4),
                   "amp": 0.16},
    "tree_locust": {"seed": 23, "fork": 2.4, "r": 0.16, "limbs": 5, "bark": [(62, 54, 46), (74, 64, 54)],
                    "leaf": (118, 146, 56), "leaf2": (150, 168, 70), "blobs": 6, "small": 8, "spread": 2.6, "rb": (1.5, 2.1), "zc": (5.4, 8.8),
                    "amp": 0.26},
    "tree_park": {"seed": 37, "fork": 3.0, "r": 0.19, "limbs": 3, "bark": [(84, 76, 66), (70, 64, 56)],
                  "leaf": (44, 78, 34), "leaf2": (60, 94, 40), "blobs": 7, "small": 4, "spread": 2.1, "rb": (2.0, 2.7), "zc": (5.2, 8.6),
                  "amp": 0.14},
}


def build_tree(name, lod):
    P = TREES[name]
    rng = np.random.default_rng(P["seed"])
    m = Mesh()
    bark = [C(*b, 0.95) for b in P["bark"]]
    # tree pit: dark soil square with a low granite edge
    soil, edge = C(52, 40, 30, 0.95), C(128, 126, 120, 0.8)
    h = 0.75
    m.quad((-h, -h, 0.02), (h, -h, 0.02), (h, h, 0.02), (-h, h, 0.02), soil, normal=(0, 0, 1))
    e = 0.08
    for x0, x1, y0, y1 in ((-h - e, h + e, -h - e, -h), (-h - e, h + e, h, h + e), (-h - e, -h, -h, h), (h, h + e, -h, h)):
        box(m, x0, x1, y0, y1, 0.0, 0.06, edge, skip=("-z",) if lod == 0 else ("-z", "-x", "+x", "-y", "+y"))
    # canopy blob centres (deterministic jitter), biased into a crown 3..11 m
    # big blobs (subdiv 2) plus small satellite clumps (subdiv 1) that break the silhouette; both LODs draw the same random
    # numbers so the LOD1 crown has the same shape (big blobs at subdiv 1, clumps at subdiv 0)
    blobs, small = [], []
    nb, ns = P["blobs"], P["small"]
    zc0, zc1 = P["zc"]
    for k in range(nb):
        if k == 0:
            c = np.array([0.0, 0.0, zc1])
            rb = P["rb"][1]
        else:
            a = 2 * math.pi * (k / (nb - 1)) + rng.uniform(-0.35, 0.35)
            rr = P["spread"] * rng.uniform(0.75, 1.05)
            c = np.array([rr * math.cos(a), rr * math.sin(a), rng.uniform(zc0, zc1 - 1.2)])
            rb = rng.uniform(*P["rb"])
        blobs.append((c, rb, 2 if lod == 0 else 1, P["amp"]))
    for k in range(ns):
        a = 2 * math.pi * (k + 0.5) / ns + rng.uniform(-0.3, 0.3)
        rr = P["spread"] * rng.uniform(1.15, 1.45)
        c = np.array([rr * math.cos(a), rr * math.sin(a), rng.uniform(zc0 - 0.4, zc1 - 0.6)])
        small.append((c, rng.uniform(0.85, 1.3), 1 if lod == 0 else 0, P["amp"] * 1.6))
    if lod == 1:
        blobs = [(c, r * 1.06, s_, a_) for c, r, s_, a_ in blobs]
    # trunk with a root flare and forks into limbs aimed at the blob centres
    fork = P["fork"]
    nside = 8 if lod == 0 else 5
    face_cols = [bark[int(rng.integers(len(bark)))] for _ in range(nside)]
    cylinder(m, (0, 0, 0), (0, 0, 0.35), P["r"] * 1.35, P["r"], nside, bark[0], cap1=False, face_cols=face_cols)
    lean = rng.normal(scale=0.08, size=2)
    top = np.array([lean[0], lean[1], fork])
    face_cols = [bark[int(rng.integers(len(bark)))] for _ in range(nside)]
    cylinder(m, (0, 0, 0.35), top, P["r"], P["r"] * 0.82, nside, bark[0], cap1=False, face_cols=face_cols)
    order = sorted(range(1, len(blobs)), key=lambda i: math.atan2(blobs[i][0][1], blobs[i][0][0]))
    blobs = blobs + small
    targets = [blobs[order[int(round(t))]][0] for t in np.linspace(0, len(order) - 1, P["limbs"], endpoint=False)]
    targets.append(blobs[0][0])
    ln = 6 if lod == 0 else 4
    for t in targets:
        t = np.asarray(t, float)
        mid = top + 0.45 * (t - top) + np.array([0, 0, 0.6])
        mid[:2] = top[:2] + 0.6 * (t[:2] - top[:2])
        end = top + 0.85 * (t - top)
        r0 = P["r"] * 0.62
        fc = [bark[int(rng.integers(len(bark)))] for _ in range(ln)]
        cylinder(m, top - np.array([0, 0, 0.15]), mid, r0, r0 * 0.6, ln, bark[0], cap1=False, face_cols=fc)
        if lod == 0:
            cylinder(m, mid, end, r0 * 0.6, r0 * 0.25, ln, bark[0], cap1=True, face_cols=fc)
    # canopy: displaced, slightly flattened icospheres with smooth normals; darker undersides and interior
    leaf, leaf2 = np.array(C(*P["leaf"], 0.75)[:3]), np.array(C(*P["leaf2"], 0.75)[:3])
    noise = Noise(rng, k=7, f=(0.7, 2.4))
    cnoise = Noise(rng, k=5, f=(0.3, 1.1))
    zlo = min(c[2] - r for c, r, _, _ in blobs)
    zhi = max(c[2] + r for c, r, _, _ in blobs)
    for c, r, sub, amp in blobs:
        v, f = icosphere(sub)
        d = v.copy()
        d[:, 2] = np.where(d[:, 2] < 0, d[:, 2] * 0.72, d[:, 2])
        p0 = c + d * r
        disp = 1.0 + amp * noise(p0)
        p = c + d * r * disp[:, None]
        t = np.clip((p[:, 2] - zlo) / max(zhi - zlo, 1e-6), 0, 1)
        mixk = np.clip(0.5 + 0.5 * cnoise(p), 0, 1)
        base = leaf[None, :] * (1 - mixk[:, None]) + leaf2[None, :] * mixk[:, None]
        under = np.clip(0.5 + 0.5 * v[:, 2], 0, 1)
        radial = np.linalg.norm(p[:, :2], axis=1) / (P["spread"] + P["rb"][1])
        shade = (0.42 + 0.38 * under + 0.20 * t) * (0.80 + 0.25 * np.clip(radial, 0, 1)) * (0.9 + 0.2 * (disp - 1) / amp)
        cols = [(float(a), float(b), float(cc), 0.75) for a, b, cc in np.clip(base * shade[:, None], 0, 1)]
        m.smooth(p, f, cols)
    return m


# ----------------------------------------------------------------------------------------------------------------- street furniture
def build_lamp(lod):
    """NYC cobra-head street light: octagonal galvanised pole, upswept arm reaching north, cobra head with a warm lens."""
    m = Mesh()
    metal = C(138, 142, 140, 0.45)
    dark = C(80, 84, 84, 0.5)
    n = 8 if lod == 0 else 4
    ph = math.pi / n
    cylinder(m, (0, 0, 0), (0, 0, 0.55), 0.22, 0.19, n, dark, cap1=True, phase=ph)
    if lod == 0:
        cylinder(m, (0, 0, 0.55), (0, 0, 0.75), 0.19, 0.13, n, dark, cap1=False, phase=ph)
    cylinder(m, (0, 0, 0.75 if lod == 0 else 0.55), (0, 0, 8.6), 0.12, 0.075, n, metal, cap1=True, phase=ph)
    # arm: upswept curve from the pole top to the head (north = +y)
    pts = [(0, 0.0, 8.0), (0, 0.55, 8.55), (0, 1.3, 8.88), (0, 2.1, 9.02), (0, 2.55, 9.05)] if lod == 0 else \
        [(0, 0.0, 8.0), (0, 1.0, 8.8), (0, 2.55, 9.05)]
    an = 6 if lod == 0 else 4
    for a, b in zip(pts[:-1], pts[1:]):
        cylinder(m, a, b, 0.055, 0.05, an, metal, cap1=False)
    # cobra head: loft along +y with a flattened hexagonal section, widest a little ahead of the arm
    if lod == 0:
        ys = [2.45, 2.62, 2.95, 3.25, 3.36]
        sec = lambda w, zt, zb: [(w, 9.0 + zb), (w * 1.05, 9.0 + (zt + zb) * 0.5), (w * 0.6, 9.0 + zt),  # noqa: E731
                                 (-w * 0.6, 9.0 + zt), (-w * 1.05, 9.0 + (zt + zb) * 0.5), (-w, 9.0 + zb)]
        secs = [sec(0.07, 0.11, -0.02), sec(0.17, 0.16, -0.07), sec(0.23, 0.17, -0.10), sec(0.20, 0.14, -0.09), sec(0.11, 0.08, -0.05)]
        lens_strip = 5
    else:
        ys = [2.45, 2.95, 3.36]
        sec = lambda w, zt, zb: [(w, 9.0 + zb), (0, 9.0 + zt), (-w, 9.0 + zb)]  # noqa: E731
        secs = [sec(0.07, 0.11, -0.02), sec(0.23, 0.17, -0.10), sec(0.11, 0.08, -0.05)]
        lens_strip = 2
    lens = C(255, 222, 160, 0.1)
    loft(m, ys, secs, lambda s, j: lens if (j == lens_strip and 0 < s < len(ys) - 2) or (j == lens_strip and lod == 1 and s >= 0)
         else metal, caps=(metal, metal))
    if lod == 0:
        # refractor bowl just below the lens strip
        y0, y1 = 2.70, 3.20
        m.quad((-0.17, y0, 8.905), (0.17, y0, 8.905), (0.17, y1, 8.905), (-0.17, y1, 8.905), lens, normal=(0, 0, -1))
        # small photocell on top
        box(m, -0.035, 0.035, 2.70, 2.77, 9.16, 9.22, dark, skip=("-z",))
    return m


def build_signal(lod):
    """NYC-style mast-arm traffic signal: pole at the origin, mast arm over the road to the north (+y), two 3-lens heads
    hanging from the arm facing -x (west, toward eastbound traffic), a pedestrian head on the pole and a blank street-name sign."""
    m = Mesh()
    pole_col = C(118, 122, 120, 0.5)
    house = C(36, 40, 32, 0.6)
    n = 10 if lod == 0 else 5
    cylinder(m, (0, 0, 0), (0, 0, 0.6), 0.24, 0.20, n, C(90, 92, 92, 0.6), cap1=True)
    cylinder(m, (0, 0, 0.6), (0, 0, 6.6), 0.14, 0.11, n, pole_col, cap1=True)
    cylinder(m, (0, 0, 6.6), (0, 0, 6.75), 0.06, 0.03, 4, pole_col, cap1=True) if lod == 0 else None
    an = 6 if lod == 0 else 4
    arm0, arm1 = np.array([0, 0.0, 6.05]), np.array([0, 6.4, 6.25])
    cylinder(m, arm0, arm1, 0.10, 0.06, an, pole_col, cap1=True)
    if lod == 0:
        cylinder(m, (0, 0, 6.55), (0, 1.8, 6.17), 0.03, 0.03, 4, pole_col, cap1=False)   # tie rod
    lens_cols = [C(200, 30, 20, 0.1), C(225, 150, 20, 0.1), C(30, 170, 90, 0.1)]
    for yh in (3.4, 5.9):
        zt = 6.05 + 0.2 * yh / 6.4
        x0, x1 = -0.16, 0.16
        z1 = zt - 0.08
        z0 = z1 - 1.05
        box(m, x0, x1, yh - 0.17, yh + 0.17, z0, z1, house)
        if lod == 0:
            cylinder(m, (0, yh, zt - 0.10), (0, yh, z1), 0.03, 0.03, 4, pole_col, cap1=False)
            # backplate
            m.quad((x1 + 0.01, yh - 0.32, z0 - 0.12), (x1 + 0.01, yh + 0.32, z0 - 0.12), (x1 + 0.01, yh + 0.32, z1 + 0.12),
                   (x1 + 0.01, yh - 0.32, z1 + 0.12), house, normal=(1, 0, 0))
            m.quad((x1 + 0.01, yh - 0.32, z0 - 0.12), (x1 + 0.01, yh + 0.32, z0 - 0.12), (x1 + 0.01, yh + 0.32, z1 + 0.12),
                   (x1 + 0.01, yh - 0.32, z1 + 0.12), house, normal=(-1, 0, 0))
        for k, lc in enumerate(lens_cols):
            zc = z1 - 0.18 - k * 0.345
            ln = 8 if lod == 0 else 4
            ring = [np.array([x0 - 0.005, yh + 0.12 * math.cos(2 * math.pi * i / ln), zc + 0.12 * math.sin(2 * math.pi * i / ln)])
                    for i in range(ln)]
            m.poly(ring, lc, normal=(-1, 0, 0))
            if lod == 0:   # visor (open hood above each lens)
                box(m, x0 - 0.20, x0, yh - 0.14, yh + 0.14, zc + 0.12, zc + 0.15, house)
                for s in (-1, 1):
                    m.quad((x0 - 0.20, yh + s * 0.14, zc + 0.12), (x0, yh + s * 0.14, zc + 0.12), (x0, yh + s * 0.14, zc - 0.02),
                           (x0 - 0.20, yh + s * 0.14, zc + 0.04), house, normal=(0, s, 0))
    # pedestrian signal head on the pole facing west and the street-name sign (blank green, both faces) on the arm
    box(m, -0.50, -0.14, -0.20, 0.20, 2.75, 3.20, house)
    if lod == 0:
        m.quad((-0.505, -0.15, 2.82), (-0.505, 0.15, 2.82), (-0.505, 0.15, 3.12), (-0.505, -0.15, 3.12), C(60, 52, 40, 0.1),
               normal=(-1, 0, 0))
    sign = C(20, 96, 60, 0.4)
    box(m, -0.012, 0.012, 1.0, 2.8, 5.62, 5.95, sign, cols={"-z": pole_col, "+z": pole_col})
    if lod == 0:
        for s in (-1, 1):
            x = s * 0.0125
            m.quad((x, 1.05, 5.65), (x, 2.75, 5.65), (x, 2.75, 5.665), (x, 1.05, 5.665), C(235, 235, 230, 0.4), normal=(s, 0, 0))
            m.quad((x, 1.05, 5.905), (x, 2.75, 5.905), (x, 2.75, 5.92), (x, 1.05, 5.92), C(235, 235, 230, 0.4), normal=(s, 0, 0))
        cylinder(m, (0, 1.3, 5.95), (0, 1.3, 6.15), 0.015, 0.015, 4, pole_col, cap1=False)
        cylinder(m, (0, 2.5, 5.95), (0, 2.5, 6.19), 0.015, 0.015, 4, pole_col, cap1=False)
    return m


# ----------------------------------------------------------------------------------------------------------------- glb
def write_glb(path, mesh, name, note):
    """Same buffer/accessor layout and ENU -> glTF mapping as Tools/osm_landmarks/gen_landmarks.py write_glb."""
    pos = np.array([(e, u, -n) for e, n, u in mesh.pos], dtype="<f4")
    nor = np.array([(e, u, -n) for e, n, u in mesh.nor], dtype="<f4")
    col = np.clip(np.round(np.array(mesh.col, float) * 255.0), 0, 255).astype(np.uint8)
    uv = np.zeros((len(pos), 2), dtype="<f4")
    idx = np.array(mesh.idx, dtype="<u4")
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
        "asset": {"version": "2.0", "generator": "groundtruth street_props", "copyright": note},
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


# ----------------------------------------------------------------------------------------------------------------- preview
def render(mesh, size, view=(1.0, 1.35, 0.75), ss=2):
    """Tiny z-buffered orthographic rasterizer; flat Lambert on the vertex colours; returns an sRGB uint8 image."""
    S = size * ss
    P = np.array(mesh.pos, float)
    N = np.array(mesh.nor, float)
    Cc = np.array(mesh.col, float)
    I = np.array(mesh.idx, int).reshape(-1, 3)
    v = np.asarray(view, float)
    v /= np.linalg.norm(v)
    r = np.cross(np.array([0, 0, 1.0]), v)
    r /= np.linalg.norm(r)
    u = np.cross(v, r)
    sx, sy, dz = P @ r, P @ u, P @ v
    span = max(np.ptp(sx), np.ptp(sy)) * 1.08
    cx, cy = 0.5 * (sx.max() + sx.min()), 0.5 * (sy.max() + sy.min())
    X = (sx - cx) / span * S + S / 2
    Y = S / 2 - (sy - cy) / span * S
    bg = np.array([0.33, 0.34, 0.35])
    img = np.ones((S, S, 3)) * bg
    zb = np.full((S, S), -1e9)
    L1 = np.array([0.45, 0.25, 0.86]); L1 /= np.linalg.norm(L1)
    L2 = np.array([-0.6, 0.5, 0.3]); L2 /= np.linalg.norm(L2)
    # ground shadow-ish disc under the prop
    fn = N[I].mean(axis=1)
    fn /= np.maximum(np.linalg.norm(fn, axis=1, keepdims=True), 1e-9)
    col = Cc[I].mean(axis=1)
    alb, rough = col[:, :3], col[:, 3]
    nl = np.clip(fn @ L1, 0, 1)[:, None]
    fill = np.clip(fn @ L2, 0, 1)[:, None]
    refl = (1 - rough)[:, None] ** 2 * (0.10 + 0.25 * (1 - np.abs(fn @ v))[:, None]) * np.array([0.55, 0.62, 0.72])
    shade = alb * (0.22 + 0.95 * nl + 0.25 * fill) + refl
    for t in range(len(I)):
        a, b, c = I[t]
        xs = np.array([X[a], X[b], X[c]]); ys = np.array([Y[a], Y[b], Y[c]]); zs = np.array([dz[a], dz[b], dz[c]])
        x0, x1 = max(int(xs.min()), 0), min(int(xs.max()) + 1, S - 1)
        y0, y1 = max(int(ys.min()), 0), min(int(ys.max()) + 1, S - 1)
        if x1 < x0 or y1 < y0:
            continue
        den = (ys[1] - ys[2]) * (xs[0] - xs[2]) + (xs[2] - xs[1]) * (ys[0] - ys[2])
        if abs(den) < 1e-9:
            continue
        gx, gy = np.meshgrid(np.arange(x0, x1 + 1) + 0.5, np.arange(y0, y1 + 1) + 0.5)
        w0 = ((ys[1] - ys[2]) * (gx - xs[2]) + (xs[2] - xs[1]) * (gy - ys[2])) / den
        w1 = ((ys[2] - ys[0]) * (gx - xs[2]) + (xs[0] - xs[2]) * (gy - ys[2])) / den
        w2 = 1 - w0 - w1
        msk = (w0 >= -1e-4) & (w1 >= -1e-4) & (w2 >= -1e-4)
        if not msk.any():
            continue
        z = w0 * zs[0] + w1 * zs[1] + w2 * zs[2]
        sub = zb[y0:y1 + 1, x0:x1 + 1]
        upd = msk & (z > sub)
        sub[upd] = z[upd]
        img[y0:y1 + 1, x0:x1 + 1][upd] = shade[t]
    img = np.clip(img, 0, 1)
    srgb = np.where(img <= 0.0031308, img * 12.92, 1.055 * img ** (1 / 2.4) - 0.055)
    from PIL import Image
    im = Image.fromarray((srgb * 255 + 0.5).astype(np.uint8))
    return im.resize((size, size), Image.LANCZOS), span


def contact_sheet(items, path, tile=300, cols=6):
    from PIL import Image, ImageDraw
    rows = (len(items) + cols - 1) // cols
    sheet = Image.new("RGB", (cols * tile, rows * (tile + 34)), (70, 72, 74))
    dr = ImageDraw.Draw(sheet)
    for k, (label, mesh) in enumerate(items):
        im, span = render(mesh, tile)
        x, y = (k % cols) * tile, (k // cols) * (tile + 34)
        sheet.paste(im, (x, y))
        p = np.array(mesh.pos)
        ext = p.max(0) - p.min(0)
        dr.text((x + 6, y + tile + 3), label, fill=(240, 240, 240))
        dr.text((x + 6, y + tile + 18), "%d tris  %.1fx%.1fx%.1f m (EWxNSxH)" % (mesh.ntri, ext[0], ext[1], ext[2]), fill=(190, 190, 190))
    sheet.save(path)


# ----------------------------------------------------------------------------------------------------------------- main
def catalogue():
    """(file stem, placement type, colour variant, budget key, builder(lod))"""
    out = []
    for v, paint in PAINTS["car_sedan"].items():
        out.append(("car_sedan_" + v, "car_sedan", v, "car", lambda lod, p=paint: build_car("sedan", p, lod)))
    for v, paint in PAINTS["car_suv"].items():
        out.append(("car_suv_" + v, "car_suv", v, "car", lambda lod, p=paint: build_car("suv", p, lod)))
    out.append(("taxi", "taxi", "yellow", "car", lambda lod: build_car("sedan", TAXI_YELLOW, lod, taxi=True)))
    for v, paint in PAINTS["van"].items():
        out.append(("van_" + v, "van", v, "car", lambda lod, p=paint: build_van(p, lod)))
    out.append(("box_truck", "box_truck", "white", "truck", build_box_truck))
    out.append(("bus", "bus", "white_blue", "bus", build_bus))
    for t in ("tree_plane", "tree_locust", "tree_park"):
        out.append((t, t, None, "tree", lambda lod, t=t: build_tree(t, lod)))
    out.append(("street_lamp", "street_lamp", None, "lamp", build_lamp))
    out.append(("traffic_signal", "traffic_signal", None, "signal", build_signal))
    return out


def main(argv=None):
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default=DEFAULT_OUT)
    ap.add_argument("--no-preview", action="store_true")
    a = ap.parse_args(argv)
    os.makedirs(a.out, exist_ok=True)
    note = "Procedural low-poly street props by groundtruth street_props/gen_props.py (no third-party content)"
    files, by_type, preview, problems = [], {}, [], []
    for stem, ptype, variant, bkey, fn in catalogue():
        tri0 = None
        for lod in (0, 1):
            mesh = fn(lod)
            name = stem if lod == 0 else stem + "_lod1"
            path = os.path.join(a.out, name + ".glb")
            write_glb(path, mesh, "SM_StreetProp_" + name, note)
            p = np.array(mesh.pos)
            lo, hi = p.min(0), p.max(0)
            if lod == 0:
                tri0 = mesh.ntri
                if mesh.ntri > BUDGET[bkey]:
                    problems.append("%s: %d triangles > budget %d" % (name, mesh.ntri, BUDGET[bkey]))
            files.append({
                "file": name + ".glb", "placement_type": ptype, "variant": variant, "lod": lod, "triangles": mesh.ntri,
                "vertices": len(mesh.pos), "lod1_ratio": round(mesh.ntri / tri0, 3) if lod == 1 else None,
                "bounds_enu_m": {"min": [round(float(x), 3) for x in lo], "max": [round(float(x), 3) for x in hi]},
                "size_m": {"east_west": round(float(hi[0] - lo[0]), 3), "north_south": round(float(hi[1] - lo[1]), 3),
                           "height": round(float(hi[2] - lo[2]), 3)},
                "sha256": hashlib.sha256(open(path, "rb").read()).hexdigest(),
            })
            entry = by_type.setdefault(ptype, {"lod0": [], "lod1": []})
            entry["lod%d" % lod].append(name + ".glb")
            if lod == 0:
                preview.append((stem, mesh))
            elif ptype in ("car_sedan", "car_suv", "van") and variant not in ("white", "black"):
                pass
            elif ptype not in ("car_sedan", "car_suv", "van") or variant == "white":
                preview.append((stem + "_lod1", mesh))
    index = {
        "generator": "Tools/street_props/gen_props.py",
        "units": "metres",
        "axes": "authored in ENU (+x east, +y north, +z up), written to glTF as (east, up, -north) exactly like "
                "Tools/osm_landmarks/gen_landmarks.py write_glb (imported by Scripts/look_osm.py)",
        "origin": "ground level (z = 0), centre of the footprint",
        "forward": "+y ENU (north): car/bus/truck nose, lamp arm reach, signal mast arm reach. Signal heads face -x (west).",
        "material_convention": {
            "COLOR_0.rgb": "linear albedo (sRGB design colours converted to linear before 8-bit quantisation)",
            "COLOR_0.a": "roughness (0 = mirror, 1 = rough)",
            "one_material_per_mesh": True,
            "roughness_reference": {"car_paint": 0.35, "glass": 0.05, "tyres": 0.9, "chrome_trim": 0.2, "bark": 0.95, "leaves": 0.75,
                                    "lamp_lens": 0.1},
            "normals": "flat (per-face) on hard surfaces, smooth on tree canopies; do not recompute normals on import",
        },
        "budgets_lod0": BUDGET,
        "types": by_type,
        "files": files,
    }
    with open(os.path.join(a.out, "props_index.json"), "w") as fh:
        json.dump(index, fh, indent=1)
    if not a.no_preview:
        contact_sheet(preview, os.path.join(a.out, "preview.png"))
    for f in files:
        print("%-28s %-15s %-10s lod%d %5d tris  %5.2f x %5.2f x %5.2f m" % (
            f["file"], f["placement_type"], f["variant"] or "-", f["lod"], f["triangles"],
            f["size_m"]["east_west"], f["size_m"]["north_south"], f["size_m"]["height"]))
    for p in problems:
        print("BUDGET:", p)
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
