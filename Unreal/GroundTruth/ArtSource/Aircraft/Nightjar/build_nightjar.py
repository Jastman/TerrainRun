"""TERRAIN RUN ARCADE: NIGHTJAR, the fifth aircraft. A fictional uncrewed supersonic high-altitude jet, built procedurally.

Run headless (Blender 5.x; written and run with 5.3):
  "C:\\Program Files\\Blender Foundation\\Blender 5.3\\blender.exe" -b --factory-startup --python build_nightjar.py
  ... --python build_nightjar.py -- --no-export      build and save the .blend only

Writes, beside this file:
  NIGHTJAR.blend                            the scene: SM_Jet_Nightjar (airframe) and SM_Jet_Nightjar_Gear (landing gear, down)
  export/SM_Jet_Nightjar.glb and .fbx       the airframe
  export/SM_Jet_Nightjar_Gear.glb and .fbx  the landing gear (a ground part: shown only while parked)
  nightjar_meshes.json                      per mesh: material slot order, triangles, bounds (m), sockets   (the shape of ../aircraft_meshes.json)
  nightjar_materials.json                   per NEW material slot: the parameters                             (the shape of ../aircraft_materials.json)

Frame and units (the same as ../glb/*.glb): metres, +X nose, +Y port (left), +Z up. The origin is on the centreline, 11 m behind the nose tip.

An ORIGINAL design, drawn from descriptions only (no third-party model, scan or drawing was used or opened): a slender blended body with a chined needle
nose, a small 70 degree delta wing, one wide ventral ramp intake feeding twin rectangular nozzles, two outward-canted fins, matte black with glowing
leading edges. Fictional and illustrative: it is not a real aircraft, carries nothing and has no markings or text.

How it is made (all plain functions of position, so every number below can be changed and the model rebuilt):
  body        one height field: a top and a bottom surface over the planform half_width(x), meeting in a sharp chine / leading edge. The top is a thin
              lens (the wing) plus a spine bump (the fuselage); the bottom is a thin lens plus a shallow belly.
  propulsion  a lofted box under the rear body: a raked intake with a real duct, twin nozzles with glowing throats.
  fins        two lofted biconvex surfaces, canted outward.
  details     panel lines and hatches (thin ribbons laid on the surface by ray casts), elevon and rudder panels, a sensor window, nav lights, a nose probe.
  gear        struts, wheels and doors as their own mesh.
"""
import json
import math
import os
import sys

import bpy
import bmesh
import numpy as np
from mathutils import Vector
from mathutils.bvhtree import BVHTree

HERE = os.path.dirname(os.path.abspath(__file__))
ARGS = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
AIRCRAFT = "NIGHTJAR"
BODY_NAME = "SM_Jet_Nightjar"
GEAR_NAME = "SM_Jet_Nightjar_Gear"
CUT_NAME = "Cut"                         # SM_Jet_Nightjar_Cut: the airframe without its moving surfaces
SURFACE_PREFIX = "SM_Jet_Nightjar_"      # SM_Jet_Nightjar_ElevonIL ... _RudderR

# ---------------------------------------------------------------------------------------------------------------- materials
# The slot names follow the existing aircraft (MI_*): the game binds a slot to the material instance of the same name. "emis_str" is the figure the
# importer multiplies by 9 (Scripts/aircraft_import.py EMISSIVE_GAIN).
SKIN, PANEL, EDGE, SEAM = "MI_Jet_SkinBlack", "MI_Jet_PanelGraphite", "MI_Jet_EdgeCarbon", "MI_Jet_Seam"
WARM, HOT = "MI_Jet_HeatWarm", "MI_Jet_HeatHot"
INTAKE, NOZ_METAL, NOZ_GLOW, NOZ_CORE = "MI_Jet_IntakeDark", "MI_Jet_NozzleMetal", "MI_Jet_NozzleGlow", "MI_Jet_NozzleCore"
GLASS, LED_RED, LED_GREEN, LED_WHITE = "MI_Glass_Dark", "MI_LED_Red", "MI_LED_Green", "MI_LED_White"
STEEL_DARK, STEEL_BARE, RUBBER, GUNMETAL = "MI_Steel_Dark", "MI_Steel_Bare", "MI_Rubber", "MI_Drone_AnoGunmetal"

NEW_MATERIALS = {
    SKIN:      {"base": [0.013, 0.013, 0.015], "rough": 0.56, "metal": 0.0},                 # matte black skin
    PANEL:     {"base": [0.036, 0.037, 0.041], "rough": 0.40, "metal": 0.35},                # control surfaces, the dorsal strip, the exhaust shroud
    EDGE:      {"base": [0.007, 0.007, 0.008], "rough": 0.26, "metal": 0.0, "coat": 0.6},    # leading-edge panels, lips
    SEAM:      {"base": [0.046, 0.047, 0.051], "rough": 0.50, "metal": 0.0},                 # panel lines (lighter than the skin, or they vanish)
    WARM:      {"base": [0.05, 0.008, 0.0], "rough": 0.5, "metal": 0.0, "emis": [1.0, 0.16, 0.02], "emis_str": 1.2},   # heated edge, outer band
    HOT:       {"base": [0.10, 0.03, 0.0], "rough": 0.5, "metal": 0.0, "emis": [1.0, 0.46, 0.10], "emis_str": 4.0},    # heated edge, the edge itself
    INTAKE:    {"base": [0.004, 0.004, 0.004], "rough": 0.9, "metal": 0.0},
    NOZ_METAL: {"base": [0.150, 0.112, 0.085], "rough": 0.38, "metal": 1.0},               # burnt titanium
    NOZ_GLOW:  {"base": [0.08, 0.02, 0.0], "rough": 0.6, "metal": 0.0, "emis": [1.0, 0.33, 0.06], "emis_str": 5.0},
    NOZ_CORE:  {"base": [0.2, 0.1, 0.05], "rough": 0.6, "metal": 0.0, "emis": [1.0, 0.62, 0.28], "emis_str": 9.0},
}
SHARED_MATERIALS = [GLASS, LED_RED, LED_GREEN, LED_WHITE, STEEL_DARK, STEEL_BARE, RUBBER, GUNMETAL]   # already in ../aircraft_materials.json
BODY_SLOTS = [SKIN, PANEL, EDGE, SEAM, WARM, HOT, INTAKE, NOZ_METAL, NOZ_GLOW, NOZ_CORE, GLASS, LED_RED, LED_GREEN, LED_WHITE]
GEAR_SLOTS = [STEEL_DARK, STEEL_BARE, RUBBER, GUNMETAL, PANEL, LED_WHITE]


def shared_material_specs():
    path = os.path.join(HERE, "..", "aircraft_materials.json")
    try:
        with open(path) as f:
            mats = json.load(f)["materials"]
    except Exception:
        mats = {}
    fallback = {"base": [0.2, 0.2, 0.2], "rough": 0.5, "metal": 0.0}
    return {name: mats.get(name, fallback) for name in SHARED_MATERIALS}


def make_material(name, spec):
    m = bpy.data.materials.get(name) or bpy.data.materials.new(name)
    try:
        m.use_nodes = True
    except Exception:
        pass
    bsdf = next(n for n in m.node_tree.nodes if n.type == "BSDF_PRINCIPLED")
    base = list(spec.get("base", [0.5, 0.5, 0.5]))[:3] + [1.0]
    bsdf.inputs["Base Color"].default_value = base
    bsdf.inputs["Roughness"].default_value = float(spec.get("rough", 0.5))
    bsdf.inputs["Metallic"].default_value = float(spec.get("metal", 0.0))
    if spec.get("coat"):
        bsdf.inputs["Coat Weight"].default_value = float(spec["coat"])
        bsdf.inputs["Coat Roughness"].default_value = 0.08
    if spec.get("emis"):
        bsdf.inputs["Emission Color"].default_value = list(spec["emis"])[:3] + [1.0]
        bsdf.inputs["Emission Strength"].default_value = float(spec.get("emis_str", 0.0))
    m.diffuse_color = base
    m.roughness = float(spec.get("rough", 0.5))
    m.metallic = float(spec.get("metal", 0.0))
    return m


# ---------------------------------------------------------------------------------------------------------------- curves
def curve(points):
    """A monotone cubic (PCHIP) through (x, value) points; clamps outside. Returns a function of a number or an array."""
    pts = sorted(points)
    xs = np.array([p[0] for p in pts], float)
    ys = np.array([p[1] for p in pts], float)
    h = np.diff(xs)
    d = np.diff(ys) / h
    m = np.zeros_like(xs)
    m[0], m[-1] = d[0], d[-1]
    for i in range(1, len(xs) - 1):
        if d[i - 1] * d[i] > 0.0:
            w1, w2 = 2.0 * h[i] + h[i - 1], h[i] + 2.0 * h[i - 1]
            m[i] = (w1 + w2) / (w1 / d[i - 1] + w2 / d[i])

    def f(x):
        x = np.asarray(x, float)
        i = np.clip(np.searchsorted(xs, x) - 1, 0, len(xs) - 2)
        t = np.clip((x - xs[i]) / h[i], 0.0, 1.0)
        return ((1 + 2 * t) * (1 - t) ** 2) * ys[i] + (t * (1 - t) ** 2) * h[i] * m[i] + (t * t * (3 - 2 * t)) * ys[i + 1] + (t * t * (t - 1)) * h[i] * m[i + 1]
    return f


def bump(u, p, q):
    """1 at the centre, 0 from |u| = 1 outward, flat-topped for large p; q > 1 makes it leave the edge with no crease."""
    u = np.clip(np.abs(np.asarray(u, float)), 0.0, 1.0)
    return (1.0 - u ** p) ** q


# ---------------------------------------------------------------------------------------------------------------- the body, as functions
X_NOSE, X_AFT = 11.0, -8.7            # nose tip, aft end of the body (the nozzles reach X_EXIT)
X_WING = 1.0                          # the straight leading edge starts here
X_TIP_LE, X_TIP_TE = -6.6, -7.4       # the wing tip chord
X_TE_IN = -8.15                       # inboard end of the wing trailing edge
X_HINGE = -6.95                       # elevon hinge line
W_WING0, W_TIP_LE, W_TIP_TE, W_TE_IN, W_AFT = 1.80, 4.60, 4.48, 1.60, 1.25
HOT_NOSE, WARM_NOSE = 0.14, 0.40      # metres of nose cone that glow
ANHEDRAL, ANHEDRAL_FROM, ANHEDRAL_POW = -0.030, 1.7, 1.6

_w_fore = curve([(11.0, 0.0), (10.9, 0.028), (10.6, 0.085), (10.0, 0.19), (9.0, 0.34), (7.5, 0.54), (6.0, 0.74), (4.5, 0.95), (3.0, 1.22), (2.0, 1.48), (X_WING, W_WING0)])
_zc = curve([(11.0, -0.30), (9.0, -0.25), (6.0, -0.17), (3.0, -0.10), (0.0, -0.06), (-4.0, -0.04), (-8.7, -0.04)])
_hs = curve([(11.0, 0.0), (10.6, 0.085), (10.0, 0.20), (9.0, 0.33), (8.0, 0.45), (6.0, 0.64), (4.0, 0.78), (2.0, 0.87), (0.0, 0.90), (-2.0, 0.86), (-4.0, 0.74),
             (-6.0, 0.55), (-7.5, 0.34), (-8.3, 0.15), (-8.7, 0.0)])
_ws = curve([(11.0, 0.0), (10.0, 0.17), (9.0, 0.29), (8.0, 0.40), (6.0, 0.58), (4.0, 0.72), (2.0, 0.83), (0.0, 0.90), (-2.0, 0.92), (-4.0, 0.86), (-6.0, 0.72),
             (-7.5, 0.52), (-8.7, 0.32)])
_tt = curve([(11.0, 0.0), (10.0, 0.03), (8.0, 0.06), (6.0, 0.08), (3.0, 0.11), (0.0, 0.15), (-3.0, 0.19), (-6.0, 0.20), (-7.4, 0.14), (-8.15, 0.08), (-8.7, 0.0)])
_tb = curve([(11.0, 0.0), (10.0, 0.03), (8.0, 0.05), (6.0, 0.07), (3.0, 0.09), (0.0, 0.11), (-3.0, 0.13), (-6.0, 0.13), (-7.4, 0.10), (-8.15, 0.06), (-8.7, 0.0)])
_db = curve([(11.0, 0.0), (10.6, 0.05), (10.0, 0.10), (9.0, 0.16), (8.0, 0.21), (6.0, 0.27), (4.0, 0.27), (2.0, 0.20), (1.0, 0.15), (0.0, 0.11), (-2.0, 0.08),
             (-8.3, 0.04), (-8.7, 0.0)])


def half_width(x):
    """The planform: half the width of the body at station x (the chine, then the wing leading edge, the tip, the trailing edge)."""
    x = np.asarray(x, float)
    slope = (W_TIP_LE - W_WING0) / (X_WING - X_TIP_LE)
    w = np.where(x >= X_WING, _w_fore(np.clip(x, X_WING, X_NOSE)), W_WING0 + slope * (X_WING - x))
    w = np.where(x < X_TIP_LE, W_TIP_LE + (W_TIP_TE - W_TIP_LE) * (X_TIP_LE - x) / (X_TIP_LE - X_TIP_TE), w)
    w = np.where(x < X_TIP_TE, W_TIP_TE + (W_TE_IN - W_TIP_TE) * (X_TIP_TE - x) / (X_TIP_TE - X_TE_IN), w)
    w = np.where(x < X_TE_IN, W_TE_IN + (W_AFT - W_TE_IN) * (X_TE_IN - x) / (X_TE_IN - X_AFT), w)
    return np.maximum(w, 0.0)


def trailing_edge_x(y):
    """x of the wing trailing edge at span position y (between the tip and the inboard end)."""
    y = abs(y)
    return X_TIP_TE + (X_TE_IN - X_TIP_TE) * (W_TIP_TE - y) / (W_TIP_TE - W_TE_IN)


EDGE_OFFS = [0.30, 0.040, 0.014, 0.0]     # distances in from the edge: the leading-edge panel, the warm band, the hot band, the edge
N_SPINE, N_MID = 12, 16


def edge_scale(w):
    return min(1.0, w / 0.9)              # the bands shrink on the slender nose


def spine_half_width(x, w):
    return float(min(_ws(x), 0.80 * (w - EDGE_OFFS[0] * edge_scale(w))))


def span_points(x):
    """y of the grid columns of the port half at station x: the spine, the wing, then the edge bands."""
    w = float(half_width(x))
    sc = edge_scale(w)
    y_mid_end = w - EDGE_OFFS[0] * sc
    ws = spine_half_width(x, w)
    ys = [ws * k / N_SPINE for k in range(N_SPINE + 1)]
    for k in range(1, N_MID + 1):
        t = k / N_MID
        v = 0.55 * t + 0.45 * 0.5 * (1.0 - math.cos(math.pi * t))
        ys.append(ws + (y_mid_end - ws) * v)
    ys += [w - o * sc for o in EDGE_OFFS[1:]]
    return np.array(ys)


def anhedral(y):
    return ANHEDRAL * np.maximum(0.0, np.abs(y) - ANHEDRAL_FROM) ** ANHEDRAL_POW


def body_z(x, y, top):
    """Height of the top or the bottom surface at (x, y); x a number, y an array."""
    w = float(half_width(x))
    y = np.asarray(y, float)
    s = np.clip(np.abs(y) / max(w, 1.0e-9), 0.0, 1.0)
    ws = max(spine_half_width(x, w), 1.0e-9)
    edge = float(_zc(x)) + anhedral(y)
    if top:
        return edge + float(_tt(x)) * (1.0 - s * s) + float(_hs(x)) * bump(y / ws, 2.2, 1.7)
    wb = max(min(1.15 * ws, 0.95 * (w - EDGE_OFFS[0] * edge_scale(w))), 1.0e-9)
    return edge - float(_tb(x)) * (1.0 - s * s) - float(_db(x)) * bump(y / wb, 2.6, 1.5)


def stations():
    forced = [X_HINGE, X_NOSE - HOT_NOSE, X_NOSE - WARM_NOSE, X_WING, X_TIP_LE, X_TIP_TE, X_TE_IN]
    segs = [X_NOSE - (X_NOSE - 9.6) * np.linspace(0.0, 1.0, 20) ** 1.7, np.linspace(9.6, X_WING, 58), np.linspace(X_WING, X_TIP_LE, 60),
            np.linspace(X_TIP_LE, X_TIP_TE, 9), np.linspace(X_TIP_TE, X_TE_IN, 14), np.linspace(X_TE_IN, X_AFT, 8)]
    xs = [float(v) for v in np.concatenate(segs)]
    xs = [v for v in xs if all(abs(v - f) > 0.012 for f in forced)] + forced
    return np.array(sorted(set(round(v, 5) for v in xs), reverse=True))


# ---------------------------------------------------------------------------------------------------------------- mesh parts
class Part:
    """Vertices, faces and one material name per face. Closed parts are turned outward by their signed volume."""

    def __init__(self, name):
        self.name = name
        self.v = []
        self.f = []
        self.m = []

    def vert(self, p):
        self.v.append((float(p[0]), float(p[1]), float(p[2])))
        return len(self.v) - 1

    def face(self, idx, mat):
        self.f.append(tuple(int(i) for i in idx))
        self.m.append(mat)

    def grid(self, pts, mat, flip=False, wrap=False):
        """pts[i][j] -> quads; mat is a name or a function (i, j) -> name or None (None leaves a hole); wrap closes j."""
        pts = np.asarray(pts, float)
        nu, nv = pts.shape[0], pts.shape[1]
        base = len(self.v)
        self.v.extend(tuple(p) for p in pts.reshape(-1, 3).tolist())
        for i in range(nu - 1):
            for j in range(nv if wrap else nv - 1):
                j2 = (j + 1) % nv
                a, b, c, d = base + i * nv + j, base + (i + 1) * nv + j, base + (i + 1) * nv + j2, base + i * nv + j2
                name = mat(i, j) if callable(mat) else mat
                if name is not None:
                    self.face((a, d, c, b) if flip else (a, b, c, d), name)
        return base

    def fan(self, ring, centre, mat, flip=False):
        c = self.vert(centre)
        n = len(ring)
        for k in range(n):
            a, b = ring[k], ring[(k + 1) % n]
            self.face((c, b, a) if flip else (c, a, b), mat)

    def signed_volume(self):
        v = np.array(self.v)
        total = 0.0
        for f in self.f:
            p0 = v[f[0]]
            for k in range(1, len(f) - 1):
                total += float(np.dot(p0, np.cross(v[f[k]], v[f[k + 1]])))
        return total / 6.0

    def outward(self):
        if self.signed_volume() < 0.0:
            self.f = [tuple(reversed(f)) for f in self.f]
        return self

    def bvh(self):
        return BVHTree.FromPolygons([Vector(p) for p in self.v], self.f, all_triangles=False)


def build_body():
    xs = stations()
    half = np.array([span_points(x) for x in xs])                     # (stations, columns of one half)
    nh = half.shape[1]
    ys = np.concatenate([-half[:, :0:-1], half], axis=1)              # starboard edge .. centre .. port edge
    top = np.zeros(ys.shape + (3,))
    bot = np.zeros(ys.shape + (3,))
    for i, x in enumerate(xs):
        top[i, :, 0] = bot[i, :, 0] = x
        top[i, :, 1] = bot[i, :, 1] = ys[i]
        top[i, :, 2] = body_z(x, ys[i], True)
        bot[i, :, 2] = body_z(x, ys[i], False)
    n_intervals = nh - 1

    def column(j):                                                     # full-width interval -> interval of one half, 0 at the centre
        return j - n_intervals if j >= n_intervals else n_intervals - 1 - j

    def material(i, j, is_top):
        xm = 0.5 * (xs[i] + xs[i + 1])
        c = column(j)
        if xm > X_NOSE - HOT_NOSE:
            return HOT
        if xm > X_NOSE - WARM_NOSE:
            return WARM
        band = c - (N_SPINE + N_MID)                                   # 0 the leading-edge panel, 1 warm, 2 hot; negative inboard
        if band >= 0:
            if xm > X_TIP_LE:
                return (EDGE, WARM, HOT)[band]
            return EDGE if xm > X_TIP_TE else SKIN                     # the tip is capped dark, the trailing edge is plain
        if is_top and c < 4 and -7.3 < xm < 8.3:
            return PANEL                                               # the dorsal strip
        return SKIN

    part = Part("body")
    part.grid(top, lambda i, j: material(i, j, True), flip=True)
    part.grid(bot, lambda i, j: material(i, j, False))
    return part.outward()


# ---------------------------------------------------------------------------------------------------------------- details laid on the body
def resample(points, step):
    out = [np.array(points[0], float)]
    for p in points[1:]:
        p = np.array(p, float)
        a = out[-1]
        n = max(1, int(math.ceil(float(np.linalg.norm(p - a)) / step)))
        for k in range(1, n + 1):
            out.append(a + (p - a) * k / n)
    return out


def cast(tree, x, y, top):
    hit = tree.ray_cast(Vector((x, y, 8.0 if top else -8.0)), Vector((0.0, 0.0, -1.0 if top else 1.0)))
    if hit[0] is None:
        return None
    n = hit[1]
    if (n.z < 0.0) == top:
        n = -n
    return hit[0], n


def ribbon(part, tree, points, top=True, width=0.016, lift=0.004, mat=SEAM, closed=False, step=0.07):
    """A thin strip along a line in plan view, laid on the top or the bottom surface."""
    pts = resample(list(points) + ([points[0]] if closed else []), step)
    n = len(pts)
    rows = []
    for k in range(n):
        a = pts[max(k - 1, 0)] if not closed else pts[(k - 1) % (n - 1)]
        b = pts[min(k + 1, n - 1)] if not closed else pts[(k + 1) % (n - 1)]
        t = b - a
        ln = float(np.linalg.norm(t))
        if ln < 1.0e-9:
            rows.append(None)
            continue
        nx, ny = -t[1] / ln, t[0] / ln
        pair = []
        for sgn in (0.5, -0.5):
            h = cast(tree, pts[k][0] + nx * width * sgn, pts[k][1] + ny * width * sgn, top)
            if h is None:
                pair = None
                break
            pair.append(h[0] + h[1] * lift)
        rows.append(pair)
    up = 1.0 if top else -1.0
    for k in range(n - 1):
        if rows[k] is None or rows[k + 1] is None:
            continue
        a, b, c, d = rows[k][0], rows[k][1], rows[k + 1][1], rows[k + 1][0]
        nrm = (b - a).cross(d - a)
        idx = [part.vert(p) for p in (a, b, c, d)]
        part.face(idx if nrm.z * up > 0.0 else idx[::-1], mat)


def patch(part, tree, fn, nu, nv, top=True, lift=0.006, mat=PANEL):
    """A panel laid on the surface: fn(u, v) -> (x, y) for u, v in 0..1."""
    rows = []
    for i in range(nu + 1):
        row = []
        for j in range(nv + 1):
            x, y = fn(i / nu, j / nv)
            h = cast(tree, x, y, top)
            row.append(None if h is None else h[0] + h[1] * lift)
        rows.append(row)
    up = 1.0 if top else -1.0
    for i in range(nu):
        for j in range(nv):
            q = (rows[i][j], rows[i + 1][j], rows[i + 1][j + 1], rows[i][j + 1])
            if any(p is None for p in q):
                continue
            nrm = (q[1] - q[0]).cross(q[3] - q[0])
            idx = [part.vert(p) for p in q]
            part.face(idx if nrm.z * up > 0.0 else idx[::-1], mat)


def rounded_rect(cx, cy, lx, ly, r=0.07, n=5):
    pts = []
    for qx, qy, a0 in ((1, 1, 0.0), (-1, 1, 0.5 * math.pi), (-1, -1, math.pi), (1, -1, 1.5 * math.pi)):
        for k in range(n + 1):
            a = a0 + 0.5 * math.pi * k / n
            pts.append((cx + qx * (0.5 * lx - r) + r * math.cos(a), cy + qy * (0.5 * ly - r) + r * math.sin(a)))
    return pts


ELEVONS = [(1.86, 3.06), (3.16, 4.30)]     # span of the inboard and the outboard elevon


def build_details(tree):
    part = Part("details")
    inset = EDGE_OFFS[0] + 0.03
    for top in (True, False):
        # frames across the body
        for xf in ((9.3, 7.6, 5.9, 4.2, 2.5, 0.8, -0.9, -2.6, -4.3, -6.0) if top else (9.3, 7.6, 5.9, 4.2, 2.5)):
            w = float(half_width(xf))
            e = w - inset * edge_scale(w)
            ribbon(part, tree, [(xf, -e), (xf, e)], top)
        for side in (1.0, -1.0):
            # chordwise lines on the wing, from the leading-edge panel to the hinge
            for yl in (2.35, 3.30):
                x0 = X_WING - (yl + inset - W_WING0) * (X_WING - X_TIP_LE) / (W_TIP_LE - W_WING0)
                ribbon(part, tree, [(x0, side * yl), (X_HINGE, side * yl)], top)
            # the hinge line and the elevon cuts
            ribbon(part, tree, [(X_HINGE, side * (ELEVONS[0][0] - 0.05)), (X_HINGE, side * (ELEVONS[1][1] + 0.05))], top, width=0.022)
            for yc in (ELEVONS[0][0] - 0.05, 0.5 * (ELEVONS[0][1] + ELEVONS[1][0]), ELEVONS[1][1] + 0.05):
                ribbon(part, tree, [(X_HINGE, side * yc), (trailing_edge_x(yc) + 0.03, side * yc)], top, width=0.022)
            # the elevons themselves: a lighter panel between the hinge and the trailing edge
            for y0, y1 in ELEVONS:
                def elevon(u, v, y0=y0, y1=y1, side=side):
                    y = y0 + (y1 - y0) * u
                    xa, xb = X_HINGE - 0.02, trailing_edge_x(y) + 0.035
                    return xa + (xb - xa) * v, side * y
                patch(part, tree, elevon, 14, 8, top)
        if top:
            # the fuselage / wing junction, and service hatches
            for side in (1.0, -1.0):
                line = []
                for x in np.linspace(8.6, -7.9, 120):
                    w = float(half_width(x))
                    line.append((float(x), side * (spine_half_width(x, w) + 0.035)))
                ribbon(part, tree, line, True, step=0.2)
                ribbon(part, tree, rounded_rect(-4.6, side * 2.85, 0.9, 0.5), True, closed=True, width=0.014)
            ribbon(part, tree, rounded_rect(3.4, 0.0, 1.1, 0.46), True, closed=True, width=0.014)
            ribbon(part, tree, rounded_rect(-1.8, 0.0, 1.4, 0.56), True, closed=True, width=0.014)
        else:
            # gear doors, and the survey sensor window under the nose
            ribbon(part, tree, rounded_rect(4.65, 0.0, 1.5, 0.64, r=0.05), False, closed=True, width=0.014)
            ribbon(part, tree, [(3.9, 0.0), (5.4, 0.0)], False, width=0.012)
            for side in (1.0, -1.0):
                ribbon(part, tree, rounded_rect(-3.45, side * 2.15, 1.7, 1.15, r=0.06), False, closed=True, width=0.014)
            patch(part, tree, lambda u, v: (7.65 + 0.9 * u, -0.2 + 0.4 * v), 10, 6, False, lift=0.005, mat=GLASS)
            ribbon(part, tree, rounded_rect(8.1, 0.0, 1.0, 0.5, r=0.05), False, closed=True, width=0.02, lift=0.007)
    return part


# ---------------------------------------------------------------------------------------------------------------- propulsion
X_EXIT = -9.0            # the module's exit plane
NOZZLE_Y, NOZZLE_A, NOZZLE_B = 0.60, 0.50, 0.265
TRAY_DEPTH = 0.50        # how far the bulkhead behind the nozzles sits inside the exit lip
INTAKE_X, INTAKE_RAKE = 0.30, 1.30                 # the cowl lip, and how far the top of the intake leans forward of it
_na = curve([(INTAKE_X, 1.20), (-0.3, 1.24), (-1.1, 1.29), (-2.1, 1.33), (-3.3, 1.35), (-5.0, 1.35), (-6.6, 1.33), (-7.6, 1.31), (-8.3, 1.28), (X_EXIT, 1.24)])
_nzb = curve([(INTAKE_X, -0.86), (-0.3, -0.92), (-1.1, -0.96), (-2.1, -0.98), (-3.3, -0.98), (-5.0, -0.96), (-6.6, -0.90), (-7.6, -0.82), (-8.3, -0.75), (X_EXIT, -0.70)])
_nzt = curve([(INTAKE_X, -0.03), (-3.3, -0.01), (-6.6, -0.01), (-7.6, 0.00), (-8.3, 0.06), (X_EXIT, 0.10)])
_nrake = curve([(INTAKE_X, INTAKE_RAKE), (-0.3, 1.0), (-1.1, 0.6), (-2.1, 0.22), (-3.3, 0.0), (X_EXIT, 0.0)])
_ntaper = curve([(INTAKE_X, 0.20), (-3.3, 0.17), (-6.2, 0.08), (-7.6, 0.0), (X_EXIT, 0.0)])     # how much narrower the bottom of the module is than its top


def box_ring(x, a, z_top, z_bot, rake=0.0, n=5.0, count=44, y0=0.0, taper=0.0):
    """A rounded box section (a superellipse) at station x; rake leans the top of the ring forward, taper narrows the bottom."""
    zm, b = 0.5 * (z_top + z_bot), 0.5 * (z_top - z_bot)
    ring = []
    for k in range(count):
        th = 2.0 * math.pi * k / count
        c, s = math.cos(th), math.sin(th)
        y = a * math.copysign(abs(c) ** (2.0 / n), c)
        z = b * math.copysign(abs(s) ** (2.0 / n), s)
        ring.append((x + rake * (z + b) / (2.0 * b), y0 + y * (1.0 - taper * (b - z) / (2.0 * b)), zm + z))
    return ring


def loft(part, rings, mats, cap_front=None, cap_back=None):
    """Rings in order, one material per interval; optional fan caps (material names) at the first and the last ring."""
    count = len(rings[0])
    base = part.grid(np.array(rings), lambda i, j: mats[i], wrap=True)
    if cap_front:
        part.fan([base + k for k in range(count)], np.mean(np.array(rings[0]), axis=0), cap_front)
    if cap_back:
        last = base + (len(rings) - 1) * count
        part.fan([last + k for k in range(count)], np.mean(np.array(rings[-1]), axis=0), cap_back, flip=True)


def module_ring(x, shrink=0.0, rake=None, x_shift=0.0):
    r = float(_nrake(x)) if rake is None else rake
    return box_ring(x + x_shift, float(_na(x)) - shrink, float(_nzt(x)) - shrink, float(_nzb(x)) + shrink, r, taper=float(_ntaper(x)))


def build_propulsion():
    parts = []
    # the module: duct end, duct, intake lip, the outer shell, the exit lip, the recessed bulkhead
    module = Part("module")
    rings, mats = [], []
    for depth, shrink in ((1.9, 0.11), (1.2, 0.09), (0.5, 0.06)):
        rings.append(module_ring(INTAKE_X, shrink, INTAKE_RAKE * (1.0 - depth / 1.9), -depth))
        mats.append(INTAKE)
    rings.append(module_ring(INTAKE_X, 0.045))
    mats.append(EDGE)
    shell = sorted(set([round(float(v), 4) for v in np.linspace(INTAKE_X, X_EXIT, 34)] + [-7.6]), reverse=True)
    for k, x in enumerate(shell):
        rings.append(module_ring(x))
        if k < len(shell) - 1:
            mats.append(SKIN if 0.5 * (x + shell[k + 1]) > -7.6 else PANEL)
    mats.append(NOZ_METAL)
    rings.append(module_ring(X_EXIT, 0.05))
    mats.append(NOZ_METAL)
    rings.append(module_ring(X_EXIT, 0.05, x_shift=TRAY_DEPTH))
    loft(module, rings, mats, cap_front=INTAKE, cap_back=INTAKE)
    parts.append(module.outward())

    # the splitter in the intake: a plate on the centreline, raked like the intake
    sp = Part("splitter")
    zt, zb = float(_nzt(INTAKE_X)), float(_nzb(INTAKE_X)) + 0.04
    front_top, front_bot, back, t = INTAKE_X + INTAKE_RAKE - 0.10, INTAKE_X - 0.12, INTAKE_X - 1.7, 0.028
    hexa(sp, [(back, -t, zb), (front_bot, -t, zb), (front_bot, t, zb), (back, t, zb), (back, -t, zt), (front_top, -t, zt), (front_top, t, zt), (back, t, zt)], EDGE)
    parts.append(sp.outward())

    # twin nozzles: a glowing throat, a metal mouth, a shroud that stands a little proud of the bulkhead
    zc_exit = 0.5 * (float(_nzt(X_EXIT)) + float(_nzb(X_EXIT)))
    for side in (1.0, -1.0):
        noz = Part("nozzle")
        y0 = side * NOZZLE_Y

        def ring(x, grow, y0=y0):
            return box_ring(x, NOZZLE_A + grow, zc_exit + NOZZLE_B + grow, zc_exit - NOZZLE_B - grow, n=4.0, count=32, y0=y0)
        # from the core (just aft of the tray's bulkhead) out to the mouth, then back along the outside into the bulkhead
        rings = [ring(X_EXIT + TRAY_DEPTH - 0.03, -0.125), ring(X_EXIT + 0.30, -0.075), ring(X_EXIT + 0.06, -0.05), ring(X_EXIT - 0.10, -0.035),
                 ring(X_EXIT - 0.17, -0.03), ring(X_EXIT - 0.17, 0.0), ring(X_EXIT + TRAY_DEPTH + 0.03, 0.03)]
        loft(noz, rings, [NOZ_GLOW, NOZ_GLOW, NOZ_METAL, NOZ_METAL, NOZ_METAL, NOZ_METAL], cap_front=NOZ_CORE, cap_back=NOZ_METAL)
        parts.append(noz.outward())
    return parts


# ---------------------------------------------------------------------------------------------------------------- fins
FIN_Y, FIN_Z, FIN_CANT, FIN_SPAN = 1.50, -0.05, math.radians(28.0), 2.05
FIN_LE = (-4.30, -7.55)      # x of the leading edge at the root and at the tip
FIN_TE = (-8.00, -8.55)
FIN_THICKNESS = 0.042        # of the chord


FIN_CHORD_PTS = [0.0, 0.02, 0.08, 0.2, 0.35, 0.5, 0.68, 0.70, 0.85, 1.0]
FIN_SPAN_PTS = [0.0, 0.10, 0.115, 0.3, 0.5, 0.7, 0.865, 0.88, 1.0]
RUDDER_T = (0.115, 0.865)    # span of the moving rudder as a fraction of the fin span; its hinge is the chord line at 0.70
RUDDER_XI = 0.70


def fin_point(side, t, xi, sgn):
    span_dir = np.array([0.0, side * math.sin(FIN_CANT), math.cos(FIN_CANT)])
    normal = np.array([0.0, side * math.cos(FIN_CANT), -math.sin(FIN_CANT)])
    le = FIN_LE[0] + (FIN_LE[1] - FIN_LE[0]) * t
    te = FIN_TE[0] + (FIN_TE[1] - FIN_TE[0]) * t
    chord = le - te
    h = sgn * max(0.5 * FIN_THICKNESS * chord, 0.006) * 4.0 * xi * (1.0 - xi)
    return np.array([le - xi * chord, side * FIN_Y, FIN_Z]) + span_dir * (t * FIN_SPAN) + normal * h


def is_rudder_cell(i, j):
    return FIN_SPAN_PTS[i] >= RUDDER_T[0] - 1e-9 and FIN_SPAN_PTS[i + 1] <= RUDDER_T[1] + 1e-9 and j >= 7


def rudder_hinge(side):
    """The rudder hinge line in Blender metres, ordered so that a positive turn is the trailing edge to the pilot's right: from the top of the rudder to its root."""
    top, root = fin_point(side, RUDDER_T[1], RUDDER_XI, 0.0), fin_point(side, RUDDER_T[0], RUDDER_XI, 0.0)
    return top, root


def build_fin(side, split=False):
    """The fin. With split=True: (the fin with the rudder cut out and the cut closed, the rudder as its own closed part)."""
    part = Part("fin")
    rud = Part("rudder")
    span_dir = np.array([0.0, side * math.sin(FIN_CANT), math.cos(FIN_CANT)])
    chord_pts, span_pts = FIN_CHORD_PTS, FIN_SPAN_PTS

    def material(i, j):
        t0, t1, x0, x1 = span_pts[i], span_pts[i + 1], chord_pts[j], chord_pts[j + 1]
        if x1 <= 0.02:
            return WARM if t0 >= 0.10 else EDGE
        if x1 <= 0.08:
            return EDGE
        rudder_span = t0 >= 0.115 and t1 <= 0.865
        if x0 >= 0.68 and x1 <= 0.70:
            return SEAM if 0.10 <= t0 and t1 <= 0.88 else SKIN
        if x0 >= 0.70 and (abs(t0 - 0.10) < 1e-6 or abs(t0 - 0.865) < 1e-6):
            return SEAM
        if x0 >= 0.70 and rudder_span:
            return PANEL
        return SKIN

    # The orientation the closed full fin needs (the original build turned every face outward by the signed volume).
    probe = Part("probe")
    for sgn in (1.0, -1.0):
        probe.grid(np.array([[fin_point(side, t, xi, sgn) for xi in chord_pts] for t in span_pts]), material, flip=sgn > 0.0)
    for t, flip in ((1.0, True), (0.0, False)):
        probe.grid(np.array([[[fin_point(side, t, xi, 1.0) for xi in chord_pts], [fin_point(side, t, xi, -1.0) for xi in chord_pts]]][0]), EDGE if t == 1.0 else SKIN, flip=flip)
    turn = probe.signed_volume() < 0.0

    def mat_fin(i, j):
        return None if (split and is_rudder_cell(i, j)) else material(i, j)

    def mat_rud(i, j):
        return material(i, j) if is_rudder_cell(i, j) else None

    for sgn in (1.0, -1.0):
        pts = np.array([[fin_point(side, t, xi, sgn) for xi in chord_pts] for t in span_pts])
        part.grid(pts, mat_fin, flip=(sgn > 0.0) != turn)
        if split:
            rud.grid(pts, mat_rud, flip=(sgn > 0.0) != turn)
    for t, flip in ((1.0, True), (0.0, False)):
        pts = [[fin_point(side, t, xi, 1.0) for xi in chord_pts], [fin_point(side, t, xi, -1.0) for xi in chord_pts]]
        part.grid(np.array(pts), EDGE if t == 1.0 else SKIN, flip=flip != turn)
    if not split:
        return part
    # close the cut: the inboard and outboard sides and the hinge face, once for the rudder (facing out of it) and once for the fin (facing into the notch)
    xs = [xi for xi in chord_pts if xi >= RUDDER_XI - 1e-9]
    spans = [t for t in span_pts if RUDDER_T[0] - 1e-9 <= t <= RUDDER_T[1] + 1e-9]
    front = np.array([1.0, 0.0, 0.0])               # the hinge face looks forward (+X)
    caps = [([[fin_point(side, RUDDER_T[0], xi, 1.0) for xi in xs], [fin_point(side, RUDDER_T[0], xi, -1.0) for xi in xs]], -span_dir),
            ([[fin_point(side, RUDDER_T[1], xi, 1.0) for xi in xs], [fin_point(side, RUDDER_T[1], xi, -1.0) for xi in xs]], span_dir),
            ([[fin_point(side, t, RUDDER_XI, 1.0) for t in spans], [fin_point(side, t, RUDDER_XI, -1.0) for t in spans]], front)]
    for pts, out in caps:
        for target, sign in ((rud, 1.0), (part, -1.0)):
            arr = np.array(pts)
            n = np.cross(arr[0][1] - arr[0][0], arr[1][0] - arr[0][0])
            target.grid(arr, SKIN, flip=bool(np.dot(n, out * sign) > 0.0))
    return part, rud


# ---------------------------------------------------------------------------------------------------------------- small parts
def tube(part, p0, p1, r0, r1, mat, n=16, caps=True, cap_mat=None):
    p0, p1 = np.array(p0, float), np.array(p1, float)
    axis = p1 - p0
    axis /= np.linalg.norm(axis)
    ref = np.array([0.0, 0.0, 1.0]) if abs(axis[2]) < 0.9 else np.array([1.0, 0.0, 0.0])
    u = np.cross(axis, ref)
    u /= np.linalg.norm(u)
    v = np.cross(axis, u)
    rings = [[tuple(p + (u * math.cos(2 * math.pi * k / n) + v * math.sin(2 * math.pi * k / n)) * r) for k in range(n)] for p, r in ((p0, r0), (p1, r1))]
    loft(part, rings, [mat], cap_front=(cap_mat or mat) if caps else None, cap_back=(cap_mat or mat) if caps else None)


def lathe(part, centre, axis, profile, mat, n=28):
    """profile: (distance along the axis, radius) points of a CLOSED outline; mat is a name or one per profile segment."""
    centre, axis = np.array(centre, float), np.array(axis, float)
    axis /= np.linalg.norm(axis)
    ref = np.array([0.0, 0.0, 1.0]) if abs(axis[2]) < 0.9 else np.array([1.0, 0.0, 0.0])
    u = np.cross(axis, ref)
    u /= np.linalg.norm(u)
    v = np.cross(axis, u)
    prof = list(profile) + [profile[0]]
    rings = [[tuple(centre + axis * s + (u * math.cos(2 * math.pi * k / n) + v * math.sin(2 * math.pi * k / n)) * r) for k in range(n)] for s, r in prof]
    mats = mat if isinstance(mat, list) else [mat] * (len(prof) - 1)
    loft(part, rings, mats)


def ball(part, centre, r, mat, n=10):
    prof = [(-r * math.cos(math.pi * k / n), max(r * math.sin(math.pi * k / n), 1.0e-5)) for k in range(n + 1)]
    lathe(part, centre, (1.0, 0.0, 0.0), prof, mat, n=12)


def hexa(part, corners, mat):
    """Eight corners: the bottom face counter-clockwise seen from above (x0y0, x1y0, x1y1, x0y1), then the top face in the same order."""
    ids = [part.vert(p) for p in corners]
    for q in ((0, 3, 2, 1), (4, 5, 6, 7), (0, 1, 5, 4), (1, 2, 6, 5), (2, 3, 7, 6), (3, 0, 4, 7)):
        part.face([ids[k] for k in q], mat)


def box(part, lo, hi, mat):
    x0, y0, z0 = lo
    x1, y1, z1 = hi
    hexa(part, ((x0, y0, z0), (x1, y0, z0), (x1, y1, z0), (x0, y1, z0), (x0, y0, z1), (x1, y0, z1), (x1, y1, z1), (x0, y1, z1)), mat)


def build_small_parts():
    parts = []
    probe = Part("probe")
    z = float(_zc(X_NOSE))
    tube(probe, (X_NOSE - 0.05, 0.0, z), (X_NOSE + 0.34, 0.0, z), 0.011, 0.006, STEEL_DARK_BODY, n=10)
    tube(probe, (X_NOSE + 0.34, 0.0, z), (X_NOSE + 0.56, 0.0, z), 0.006, 0.0025, STEEL_DARK_BODY, n=10)
    parts.append(probe.outward())
    lights = [((0.5 * (X_TIP_LE + X_TIP_TE), 0.5 * (W_TIP_LE + W_TIP_TE) - 0.01, None), LED_RED), ((0.5 * (X_TIP_LE + X_TIP_TE), -0.5 * (W_TIP_LE + W_TIP_TE) + 0.01, None), LED_GREEN),
              ((X_AFT - 0.01, 0.0, None), LED_WHITE), ((-3.0, 0.0, "top"), LED_RED)]
    for (x, y, where), mat in lights:
        if where == "top":
            zz = float(body_z(x, np.array([y]), True)[0]) + 0.01
        else:
            zz = float(_zc(x)) + float(anhedral(np.array([y]))[0])
        lamp = Part("lamp")
        ball(lamp, (x, y, zz), 0.035, mat)
        parts.append(lamp.outward())
    return parts


STEEL_DARK_BODY = EDGE      # the nose probe uses the glossy edge material (no extra slot on the airframe)


# ---------------------------------------------------------------------------------------------------------------- landing gear
Z_GROUND = -2.00


def wheel(part, centre, r, width, axis=(0.0, 1.0, 0.0)):
    w = 0.5 * width
    tyre = [(-w, 0.60 * r), (-w, 0.88 * r), (-0.8 * w, 0.975 * r), (-0.4 * w, r), (0.4 * w, r), (0.8 * w, 0.975 * r), (w, 0.88 * r), (w, 0.60 * r)]
    lathe(part, centre, axis, tyre, RUBBER)
    hub = [(-0.72 * w, 1.0e-5), (-0.72 * w, 0.30 * r), (-0.55 * w, 0.61 * r), (0.55 * w, 0.61 * r), (0.72 * w, 0.30 * r), (0.72 * w, 1.0e-5)]
    lathe(part, centre, axis, hub, STEEL_BARE, n=20)


def door(part, x0, x1, y_hinge, drop, splay_deg, t=0.012):
    """A gear door hanging open from the belly: hinged along x at y_hinge and splayed outward."""
    def belly(x, y):
        return float(body_z(x, np.array([y]), False)[0]) + 0.02
    side = 1.0 if y_hinge >= 0.0 else -1.0
    a = math.radians(splay_deg)
    dy, dz = side * drop * math.sin(a), -drop * math.cos(a)
    za, zb = belly(x0, y_hinge), belly(x1, y_hinge)
    # a taper at both ends: the free edge is shorter than the hinge
    xa, xb = x0 + 0.10, x1 - 0.10
    lo = [(xa, y_hinge + dy - t, za + dz), (xb, y_hinge + dy - t, zb + dz), (xb, y_hinge + dy + t, zb + dz), (xa, y_hinge + dy + t, za + dz)]
    hi = [(x0, y_hinge - t, za), (x1, y_hinge - t, zb), (x1, y_hinge + t, zb), (x0, y_hinge + t, za)]
    hexa(part, lo + hi, PANEL)


def build_gear():
    parts = []

    def piece(name):
        p = Part(name)
        parts.append(p)
        return p

    # nose gear
    r = 0.27
    axle = np.array([4.60, 0.0, Z_GROUND + r])
    tube(piece("nose_strut"), (4.74, 0.0, -0.40), (4.63, 0.0, -1.32), 0.062, 0.058, STEEL_DARK)
    tube(piece("nose_oleo"), (4.63, 0.0, -1.30), axle + np.array([0.0, 0.0, 0.02]), 0.040, 0.040, STEEL_BARE)
    tube(piece("nose_axle"), axle + np.array([0.0, -0.27, 0.0]), axle + np.array([0.0, 0.27, 0.0]), 0.032, 0.032, GUNMETAL)
    tube(piece("nose_brace"), (5.42, 0.0, -0.40), (4.66, 0.0, -1.22), 0.028, 0.028, STEEL_DARK)
    tube(piece("nose_link_a"), (4.50, 0.0, -1.24), (4.36, 0.0, -1.48), 0.018, 0.018, GUNMETAL, n=8)
    tube(piece("nose_link_b"), (4.36, 0.0, -1.48), (4.57, 0.0, -1.66), 0.018, 0.018, GUNMETAL, n=8)
    for side in (1.0, -1.0):
        wheel(piece("nose_wheel"), axle + np.array([0.0, side * 0.165, 0.0]), r, 0.13)
        door(piece("nose_door"), 3.95, 5.35, side * 0.32, 0.30, 14.0)
    lamp = piece("taxi_light")
    tube(lamp, (4.70, 0.0, -1.05), (4.80, 0.0, -1.05), 0.045, 0.05, GUNMETAL, n=12, cap_mat=LED_WHITE)

    # main gear
    r = 0.38
    for side in (1.0, -1.0):
        axle = np.array([-3.55, side * 2.20, Z_GROUND + r])
        tube(piece("main_strut"), (-3.48, side * 2.06, -0.10), (-3.53, side * 2.17, -1.10), 0.078, 0.072, STEEL_DARK)
        tube(piece("main_oleo"), (-3.53, side * 2.17, -1.08), axle + np.array([0.0, 0.0, 0.03]), 0.052, 0.052, STEEL_BARE)
        tube(piece("main_axle"), axle + np.array([0.0, -0.29, 0.0]), axle + np.array([0.0, 0.29, 0.0]), 0.04, 0.04, GUNMETAL)
        tube(piece("main_side_brace"), (-3.50, side * 1.30, -0.62), (-3.53, side * 2.14, -0.98), 0.03, 0.03, STEEL_DARK)
        tube(piece("main_drag_brace"), (-2.70, side * 2.10, -0.12), (-3.50, side * 2.15, -0.95), 0.03, 0.03, STEEL_DARK)
        tube(piece("main_link_a"), (-3.66, side * 2.17, -1.02), (-3.82, side * 2.18, -1.30), 0.02, 0.02, GUNMETAL, n=8)
        tube(piece("main_link_b"), (-3.82, side * 2.18, -1.30), (-3.60, side * 2.20, -1.50), 0.02, 0.02, GUNMETAL, n=8)
        for off in (0.175, -0.175):
            wheel(piece("main_wheel"), axle + np.array([0.0, off, 0.0]), r, 0.2)
        door(piece("main_door"), -4.25, -2.65, side * 2.70, 0.50, 16.0)
    for p in parts:
        p.outward()
    return parts


# ---------------------------------------------------------------------------------------------------------------- moving surfaces
ELEVON_NAMES = {(1, 0): "ElevonIL", (1, 1): "ElevonOL", (-1, 0): "ElevonIR", (-1, 1): "ElevonOR"}   # (side of Blender y, inboard 0 / outboard 1); L = port
ELEVON_Z_WINDOW = 0.35


def wing_z(x, y):
    return float(_zc(x)) + float(anhedral(np.array([y]))[0])


def bm_to_part(name, bm, names):
    """A Part (vertices, faces, one material name per face) from the faces of bm; names maps a face's material index to its name."""
    part = Part(name)
    index = {}
    for f in bm.faces:
        ids = []
        for v in f.verts:
            if v.index not in index:
                index[v.index] = len(part.v)
                part.v.append((v.co.x, v.co.y, v.co.z))
            ids.append(index[v.index])
        part.f.append(tuple(ids))
        part.m.append(names[f.material_index])
    return part


def split_elevons(src_obj):
    """Cuts the four elevons out of the airframe: bisects the wing at the hinge line and at the elevon edges, takes the faces between (details, panel patches and skin
    alike), and closes each cut with a flat cap on both sides. Returns (the airframe without the elevons, {name: elevon part}, {name: (hinge a, hinge b)} in Blender metres)."""
    me = src_obj.data
    names = [m.name for m in me.materials]
    bm = bmesh.new()
    bm.from_mesh(me)
    bm.verts.ensure_lookup_table()

    def candidate(face, x_max):
        c = face.calc_center_median()
        return c.x < x_max and 1.5 <= abs(c.y) <= 4.8 and abs(c.z - wing_z(c.x, c.y)) < ELEVON_Z_WINDOW

    def bisect(x_max, plane_co, plane_no):
        faces = [f for f in bm.faces if candidate(f, x_max)]
        edges = list({e for f in faces for e in f.edges})
        verts = list({v for f in faces for v in f.verts})
        bmesh.ops.bisect_plane(bm, geom=verts + edges + faces, dist=1.0e-5, plane_co=plane_co, plane_no=plane_no)

    bisect(X_HINGE + 0.6, (X_HINGE, 0.0, 0.0), (1.0, 0.0, 0.0))
    for side in (1.0, -1.0):
        for y0, y1 in ELEVONS:
            for y in (y0, y1):
                bisect(X_HINGE + 0.12, (0.0, side * y, 0.0), (0.0, 1.0, 0.0))
    skin = names.index(SKIN)
    pieces, hinges = {}, {}
    for side in (1.0, -1.0):
        for k, (y0, y1) in enumerate(ELEVONS):
            key = (int(side), k)
            faces = []
            for f in bm.faces:
                c = f.calc_center_median()
                if c.x < X_HINGE - 1.0e-4 and y0 + 1.0e-4 < side * c.y < y1 - 1.0e-4 and abs(c.z - wing_z(c.x, c.y)) < ELEVON_Z_WINDOW:
                    faces.append(f)
            if not faces:
                raise RuntimeError("no faces found for the elevon %s" % (key,))
            # copy the faces out into their own bmesh, then delete them from the airframe
            sub = bmesh.new()
            vmap = {}
            for f in faces:
                vs = []
                for v in f.verts:
                    if v.index not in vmap:
                        vmap[v.index] = sub.verts.new(v.co)
                    vs.append(vmap[v.index])
                nf = sub.faces.new(vs)
                nf.material_index = f.material_index
            bmesh.ops.delete(bm, geom=faces, context="FACES")
            bm.verts.ensure_lookup_table()
            # the cap polygons: the hinge face and the two side faces, from the exact height field (the cut edges lie on it)
            def zt(x, y, top):
                return float(body_z(x, np.array([y]), top)[0])
            ys = np.linspace(y0, y1, 7)
            hinge_poly = [(X_HINGE, side * y, zt(X_HINGE, y, True)) for y in ys] + [(X_HINGE, side * y, zt(X_HINGE, y, False)) for y in ys[::-1]]
            polys = [(hinge_poly, np.array([1.0, 0.0, 0.0]))]
            for y, out in ((y0, -1.0), (y1, 1.0)):
                te = trailing_edge_x(y)
                xs = np.linspace(X_HINGE, te, 6)
                poly = [(float(x), side * y, zt(float(x), y, True)) for x in xs] + [(float(x), side * y, zt(float(x), y, False)) for x in xs[-2::-1]]
                polys.append((poly, np.array([0.0, side * out, 0.0])))
            for poly, out in polys:
                for target, sgn in ((sub, 1.0), (bm, -1.0)):
                    vs = [target.verts.new(p) for p in poly]
                    nf = target.faces.new(vs)
                    nf.material_index = skin
                    nf.normal_update()
                    if np.dot(np.array(nf.normal), out * sgn) < 0.0:
                        nf.normal_flip()
            sub.verts.index_update()
            sub.faces.index_update()
            pieces[ELEVON_NAMES[key]] = bm_to_part(ELEVON_NAMES[key], sub, names)
            sub.free()
            ya, yb = (y1, y0) if side > 0 else (y0, y1)          # a at the lower Unreal Y (Unreal Y is minus Blender Y)
            ya_signed, yb_signed = side * ya, side * yb
            hinges[ELEVON_NAMES[key]] = ((X_HINGE, ya_signed, 0.5 * (zt(X_HINGE, ya, True) + zt(X_HINGE, ya, False))),
                                         (X_HINGE, yb_signed, 0.5 * (zt(X_HINGE, yb, True) + zt(X_HINGE, yb, False))))
    bm.verts.index_update()
    bm.faces.index_update()
    rest = bm_to_part("airframe_cut", bm, names)
    bm.free()
    return rest, pieces, hinges


# ---------------------------------------------------------------------------------------------------------------- Blender objects
def make_object(name, parts, slots, materials, collection):
    verts, faces, names = [], [], []
    for p in parts:
        base = len(verts)
        verts.extend(p.v)
        faces.extend(tuple(base + i for i in f) for f in p.f)
        names.extend(p.m)
    used = [s for s in slots if s in set(names)]
    missing = sorted(set(names) - set(slots))
    if missing:
        raise RuntimeError("%s: material without a slot: %s" % (name, missing))
    me = bpy.data.meshes.new(name)
    me.from_pydata(verts, [], faces)
    for s in used:
        me.materials.append(materials[s])
    index = {s: k for k, s in enumerate(used)}
    me.polygons.foreach_set("material_index", [index[n] for n in names])
    me.update()
    bm = bmesh.new()
    bm.from_mesh(me)
    bmesh.ops.remove_doubles(bm, verts=bm.verts, dist=2.0e-5)
    bmesh.ops.dissolve_degenerate(bm, dist=1.0e-6, edges=bm.edges)
    bmesh.ops.delete(bm, geom=[v for v in bm.verts if not v.link_faces], context="VERTS")     # unused grid points (cells left out as holes)
    bm.to_mesh(me)
    bm.free()
    me.validate()
    me.update()
    obj = bpy.data.objects.new(name, me)
    collection.objects.link(obj)
    return obj, used


def unwrap_and_shade(obj, swatch_slots):
    """Smooth shading with hard creases, and a non-overlapping UV atlas; thin detail strips share one small swatch (their materials are flat colours)."""
    me = obj.data
    me.shade_smooth()
    me.set_sharp_from_angle(angle=math.radians(38.0))
    bpy.context.view_layer.objects.active = obj
    for o in bpy.context.view_layer.objects:
        o.select_set(o is obj)
    swatch = {k for k, m in enumerate(me.materials) if m.name in swatch_slots}
    bpy.ops.object.mode_set(mode="EDIT")
    bm = bmesh.from_edit_mesh(me)
    for f in bm.faces:
        f.select = f.material_index not in swatch
    bmesh.update_edit_mesh(me)
    bpy.ops.uv.smart_project(angle_limit=math.radians(66.0), island_margin=0.002, area_weight=0.0, correct_aspect=True, scale_to_bounds=False)
    bm = bmesh.from_edit_mesh(me)
    uv = bm.loops.layers.uv.verify()
    for f in bm.faces:
        small = f.material_index in swatch
        for k, loop in enumerate(f.loops):
            if small:
                loop[uv].uv = ((0.988, 0.988), (0.998, 0.988), (0.998, 0.998), (0.988, 0.998))[k % 4]
            else:
                loop[uv].uv = (loop[uv].uv[0] * 0.985, loop[uv].uv[1] * 0.985)
    bmesh.update_edit_mesh(me)
    bpy.ops.object.mode_set(mode="OBJECT")


def mesh_stats(obj, slots):
    me = obj.data
    me.calc_loop_triangles()
    co = np.array([v.co[:] for v in me.vertices])
    return {"slots": slots, "tris": len(me.loop_triangles), "verts": len(me.vertices), "bmin": [round(float(v), 4) for v in co.min(axis=0)],
            "bmax": [round(float(v), 4) for v in co.max(axis=0)], "dims": [round(float(v), 4) for v in (co.max(axis=0) - co.min(axis=0))],
            "glass": False, "masked": False}


def export(obj, folder):
    for o in bpy.context.view_layer.objects:
        o.select_set(o is obj)
    bpy.context.view_layer.objects.active = obj
    glb = os.path.join(folder, obj.name + ".glb")
    fbx = os.path.join(folder, obj.name + ".fbx")
    bpy.ops.export_scene.gltf(filepath=glb, export_format="GLB", use_selection=True, export_apply=True, export_yup=True, export_normals=True, export_tangents=False,
                              export_texcoords=True, export_materials="EXPORT", export_cameras=False, export_lights=False, export_animations=False, export_extras=False)
    # Y forward, Z up keeps the Blender frame in the file (+X nose); FBX_SCALE_UNITS writes metres as the file's unit, so the mesh arrives at scale 1.
    bpy.ops.export_scene.fbx(filepath=fbx, use_selection=True, object_types={"MESH"}, global_scale=1.0, apply_unit_scale=True, apply_scale_options="FBX_SCALE_UNITS",
                             axis_forward="Y", axis_up="Z", mesh_smooth_type="EDGE", use_mesh_modifiers=True, bake_anim=False, add_leaf_bones=False, path_mode="AUTO")
    return glb, fbx


def main():
    bpy.ops.wm.read_factory_settings(use_empty=True)
    scene = bpy.context.scene
    scene.unit_settings.system = "METRIC"
    scene.unit_settings.scale_length = 1.0
    collection = bpy.data.collections.new(AIRCRAFT)
    scene.collection.children.link(collection)

    specs = dict(NEW_MATERIALS)
    specs.update(shared_material_specs())
    materials = {name: make_material(name, spec) for name, spec in specs.items()}

    body = build_body()
    tree = body.bvh()
    details, propulsion, small = build_details(tree), build_propulsion(), build_small_parts()
    airframe = [body, details] + propulsion + [build_fin(1.0), build_fin(-1.0)] + small
    body_obj, body_slots = make_object(BODY_NAME, airframe, BODY_SLOTS, materials, collection)
    gear_obj, gear_slots = make_object(GEAR_NAME, build_gear(), GEAR_SLOTS, materials, collection)
    unwrap_and_shade(body_obj, {SEAM, LED_RED, LED_GREEN, LED_WHITE, GLASS})
    # The airframe again with the two rudders and the four elevons cut out (the game shows it with the six moving surfaces; the uncut model above is the fallback).
    fins = [build_fin(1.0, True), build_fin(-1.0, True)]
    rudders = {"RudderL": fins[0][1], "RudderR": fins[1][1]}     # side +1 is port (left)
    pre_obj, _ = make_object("_precut", [body, details] + propulsion + [fins[0][0], fins[1][0]] + small, BODY_SLOTS, materials, collection)
    rest, elevons, elevon_hinges = split_elevons(pre_obj)
    bpy.data.objects.remove(pre_obj)
    surface_parts = {CUT_NAME: rest}
    surface_parts.update(elevons)
    surface_parts.update(rudders)
    surface_objs = {}
    for part_name in sorted(surface_parts):
        obj, used = make_object(SURFACE_PREFIX + part_name if part_name != CUT_NAME else BODY_NAME + "_" + part_name, [surface_parts[part_name]], BODY_SLOTS, materials, collection)
        unwrap_and_shade(obj, {SEAM, LED_RED, LED_GREEN, LED_WHITE, GLASS})
        surface_objs[part_name] = (obj, used)
    unwrap_and_shade(gear_obj, {LED_WHITE})
    for o in (body_obj, gear_obj):
        o["aircraft"] = AIRCRAFT
        o["note"] = "Fictional and illustrative. Built by build_nightjar.py; metres, +X nose, +Y port, +Z up."

    zc_exit = 0.5 * (float(_nzt(X_EXIT)) + float(_nzb(X_EXIT)))
    sockets = {
        "nose": [X_NOSE, 0.0, round(float(_zc(X_NOSE)), 4)],
        "intake": [INTAKE_X + 0.5 * INTAKE_RAKE, 0.0, round(0.5 * (float(_nzt(INTAKE_X)) + float(_nzb(INTAKE_X))), 4)],
        "exhaust_port": [X_EXIT - 0.17, NOZZLE_Y, round(zc_exit, 4)],
        "exhaust_stbd": [X_EXIT - 0.17, -NOZZLE_Y, round(zc_exit, 4)],
        "exhaust": [X_EXIT - 0.17, 0.0, round(zc_exit, 4)],
        "nav_port": [0.5 * (X_TIP_LE + X_TIP_TE), 0.5 * (W_TIP_LE + W_TIP_TE), round(float(_zc(X_TIP_LE)) + float(anhedral(np.array([W_TIP_LE]))[0]), 4)],
        "nav_stbd": [0.5 * (X_TIP_LE + X_TIP_TE), -0.5 * (W_TIP_LE + W_TIP_TE), round(float(_zc(X_TIP_LE)) + float(anhedral(np.array([W_TIP_LE]))[0]), 4)],
        "tail_light": [X_AFT, 0.0, round(float(_zc(X_AFT)), 4)],
        "beacon_top": [-3.0, 0.0, round(float(body_z(-3.0, np.array([0.0]), True)[0]), 4)],
        "ground": [0.0, 0.0, Z_GROUND],
    }
    meshes = {BODY_NAME: mesh_stats(body_obj, body_slots), GEAR_NAME: mesh_stats(gear_obj, gear_slots)}
    for part_name, (obj, used) in surface_objs.items():
        meshes[obj.name] = mesh_stats(obj, used)
    hinges_ue = {}
    for key, (a, b) in elevon_hinges.items():
        hinges_ue[key] = [[round(a[0] * 100.0, 2), round(-a[1] * 100.0, 2), round(a[2] * 100.0, 2)], [round(b[0] * 100.0, 2), round(-b[1] * 100.0, 2), round(b[2] * 100.0, 2)]]
    for side, key in ((1.0, "RudderL"), (-1.0, "RudderR")):
        top, root = rudder_hinge(side)
        hinges_ue[key] = [[round(float(top[0]) * 100.0, 2), round(-float(top[1]) * 100.0, 2), round(float(top[2]) * 100.0, 2)],
                          [round(float(root[0]) * 100.0, 2), round(-float(root[1]) * 100.0, 2), round(float(root[2]) * 100.0, 2)]]
    meshes[BODY_NAME]["surface_hinges_ue_cm"] = hinges_ue
    meshes[BODY_NAME]["sockets"] = sockets
    meshes[GEAR_NAME]["sockets"] = {"ground": [0.0, 0.0, Z_GROUND]}

    with open(os.path.join(HERE, "nightjar_meshes.json"), "w", newline="\n") as f:
        json.dump({"schema": "groundtruth.aircraft_meshes/1", "aircraft": AIRCRAFT, "built_by": "ArtSource/Aircraft/Nightjar/build_nightjar.py", "meshes": meshes},
                  f, indent=1, sort_keys=True)
    out_mats = {}
    for name, spec in NEW_MATERIALS.items():
        out_mats[name] = {"base": spec["base"], "coat": spec.get("coat", 0.0), "emis": spec.get("emis"), "emis_str": spec.get("emis_str", 0.0), "kind": "opaque",
                          "metal": spec["metal"], "nrm": 1.0, "opacity": 1.0, "rough": spec["rough"], "rough_mul": 1.0, "size": 2.0, "tint": [1, 1, 1],
                          "transmission": 0.0, "uv": "m"}
    with open(os.path.join(HERE, "nightjar_materials.json"), "w", newline="\n") as f:
        json.dump({"schema": "groundtruth.aircraft_materials/1", "aircraft": AIRCRAFT, "materials": out_mats}, f, indent=1, sort_keys=True)

    blend = os.path.join(HERE, AIRCRAFT + ".blend")
    bpy.ops.wm.save_as_mainfile(filepath=blend, compress=True)
    report = {"hinges_ue_cm": hinges_ue, "blend": blend, "meshes": {k: {kk: v[kk] for kk in ("tris", "verts", "bmin", "bmax", "dims", "slots")} for k, v in meshes.items()}}
    if "--no-export" not in ARGS:
        folder = os.path.join(HERE, "export")
        os.makedirs(folder, exist_ok=True)
        report["exports"] = [export(body_obj, folder), export(gear_obj, folder)] + [export(o, folder) for o, _ in surface_objs.values()]
    print("NIGHTJAR_BUILD " + json.dumps(report))


main()
