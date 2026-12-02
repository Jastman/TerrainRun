"""Hand-built hero landmarks for TR-01 GLASS CANYON (Midtown relocation: Manhattan Bridge + Flatiron Building, [Gemini GEM-33]).

  python3 -B Tools/osm_landmarks/gen_hero.py [--mission real_lantern_manhattan] [--out DIR]

Builds BOTH iconic NYC hero structures in one mesh (SM_OsmHero_real_lantern_manhattan) anchored at header_mesh_origin (40.7220, -73.9905):
  1. Flatiron Building (OSM w/264768896, 87 m Beaux-Arts limestone wedge at Madison Square / 23rd St & Broadway).
  2. Manhattan Bridge from OSM (2026-11-30): towers at their OSM footprints (main span about 445 m), 41 m clearance, 37 m truss, side spans,
     approaches, anchorages, 102 m steel towers, 4 main cables and suspenders; drawn as painted steel (vertex colour B = 0, structure mode).

The hero clip mask (<mission>_hero_mask.png, RGB) covers a +-2400 m box (MaskHalfM = 2400.0): R hides the Flatiron and the two Manhattan Bridge tower footprints, G draws the Brooklyn Bridge towers as stone, so
Cesium OSM Buildings hides its untextured block there while surrounding Brooklyn and Manhattan buildings remain intact.
Third-party: none. Footprints and heights (c) OpenStreetMap contributors (ODbL 1.0).
"""
import argparse
import gzip
import hashlib
import json
import math
import os
import sys

import numpy as np
from PIL import Image, ImageDraw

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, os.path.join(ROOT, "Scripts"))
sys.path.insert(0, os.path.join(ROOT, "Tools", "radar_floor"))
sys.path.insert(0, HERE)
import gen_landmarks as GL  # noqa: E402
import world_geo as wgeo  # noqa: E402
from rfloor import fobhgt, geo as rgeo  # noqa: E402

FLATIRON_ID = "w/264768896"
SINK_M = 3.0
FLATIRON_HEIGHT_M = 87.0
MASK_DILATE_M = 2.2
MASK_HALF_M = 2400.0


class HeroMesh(GL.Mesh):
    def tri(self, a, b, c, col, d_tops, outward_from=None):
        """One flat-shaded triangle (ENU). Winding is fixed so the face normal points away from outward_from."""
        a, b, c = np.array(a, float), np.array(b, float), np.array(c, float)
        n = np.cross(b - a, c - a)
        ln = float(np.linalg.norm(n))
        if ln < 1e-9:
            return
        n /= ln
        if outward_from is not None and float(np.dot(n, (a + b + c) / 3.0 - np.array(outward_from, float))) < 0.0:
            b, c = c, b
            d_tops = (d_tops[0], d_tops[2], d_tops[1])
            n = -n
        base = len(self.pos)
        for p, d in zip((a, b, c), d_tops):
            self.pos.append(tuple(float(v) for v in p))
            self.nor.append(tuple(float(v) for v in n))
            self.col.append(col)
            self.uv.append((max(0.0, d) / 1000.0, 0.0))
        self.idx += [base, base + 1, base + 2]


def ensure_ccw(ring):
    area = 0.0
    for i in range(len(ring)):
        x1, y1 = ring[i]
        x2, y2 = ring[(i + 1) % len(ring)]
        area += x1 * y2 - x2 * y1
    return ring if area >= 0.0 else list(reversed(ring))


def scale_ring(ring, center, delta_m):
    cx, cy = center
    out = []
    for x, y in ring:
        vx, vy = x - cx, y - cy
        d = math.hypot(vx, vy) or 1.0
        s = max(0.55, (d + delta_m) / d)
        out.append((cx + vx * s, cy + vy * s))
    return out


def prism_walls(mesh, ring, z0, z1, roof_z, col, axis_pt):
    n = len(ring)
    for i in range(n):
        (x1, y1), (x2, y2) = ring[i], ring[(i + 1) % n]
        a, b, c, d = (x1, y1, z0), (x2, y2, z0), (x2, y2, z1), (x1, y1, z1)
        mesh.tri(a, b, c, col, (roof_z - z0, roof_z - z0, roof_z - z1), (axis_pt[0], axis_pt[1], 0.5 * (z0 + z1)))
        mesh.tri(a, c, d, col, (roof_z - z0, roof_z - z1, roof_z - z1), (axis_pt[0], axis_pt[1], 0.5 * (z0 + z1)))


def cap_polygon(mesh, ring, z, col, up=True):
    base = len(mesh.pos)
    for x, y in ring:
        mesh.pos.append((x, y, z))
        mesh.nor.append((0.0, 0.0, 1.0 if up else -1.0))
        mesh.col.append(col)
        mesh.uv.append((0.0, 0.0))
    tris = GL.triangulate_ccd(ring)
    for a, b, c in tris:
        mesh.idx += [base + a, base + b, base + c] if up else [base + a, base + c, base + b]


def add_box(mesh, cx, cy, z0, z1, hx, hy, ux, uy, vx, vy, col, roof_z):
    ring = [
        (cx - ux * hx - vx * hy, cy - uy * hx - vy * hy),
        (cx + ux * hx - vx * hy, cy + uy * hx - vy * hy),
        (cx + ux * hx + vx * hy, cy + uy * hx + vy * hy),
        (cx - ux * hx + vx * hy, cy - uy * hx + vy * hy),
    ]
    prism_walls(mesh, ring, z0, z1, roof_z, col, (cx, cy))
    cap_polygon(mesh, ring, z1, col, up=True)
    cap_polygon(mesh, ring, z0, col, up=False)


def add_cable_segment(mesh, p0, p1, half_w, col, roof_z):
    dx, dy, dz = p1[0] - p0[0], p1[1] - p0[1], p1[2] - p0[2]
    h = math.hypot(dx, dy) or 1.0
    nx, ny = -dy / h * half_w, dx / h * half_w
    mid = (0.5 * (p0[0] + p1[0]), 0.5 * (p0[1] + p1[1]), 0.5 * (p0[2] + p1[2]))
    a0, a1 = (p0[0] - nx, p0[1] - ny, p0[2]), (p0[0] + nx, p0[1] + ny, p0[2])
    b0, b1 = (p1[0] - nx, p1[1] - ny, p1[2]), (p1[0] + nx, p1[1] + ny, p1[2])
    a2, a3 = (p0[0] - nx, p0[1] - ny, p0[2] + 2 * half_w), (p0[0] + nx, p0[1] + ny, p0[2] + 2 * half_w)
    b2, b3 = (p1[0] - nx, p1[1] - ny, p1[2] + 2 * half_w), (p1[0] + nx, p1[1] + ny, p1[2] + 2 * half_w)
    faces = [
        (a2, a3, b3, b2),
        (a0, b0, b1, a1),
        (a0, a2, b2, b0),
        (a1, b1, b3, a3),
    ]
    for p, q, r, s in faces:
        mesh.tri(p, q, r, col, (roof_z - p[2], roof_z - q[2], roof_z - r[2]), mid)
        mesh.tri(p, r, s, col, (roof_z - p[2], roof_z - r[2], roof_z - s[2]), mid)


def build_flatiron(mesh, osm_doc, frame, terrain, o_height):
    feat = next((f for f in osm_doc["features"] if f["id"] == FLATIRON_ID), None)
    if feat is None:
        raise SystemExit(f"OSM extract lacks {FLATIRON_ID} (Flatiron Building)")
    ring = ensure_ccw([frame.llh_to_enu(lat, lon, o_height)[:2] for lon, lat in feat["rings"][0][:-1]])
    cx = sum(p[0] for p in ring) / len(ring)
    cy = sum(p[1] for p in ring) / len(ring)
    c = (cx, cy)
    lat, lon, _ = frame.enu_to_llh(cx, cy, 0.0)
    g_abs = float(terrain.sample(float(lon), float(lat)))
    g = float(wgeo.frame_up_m(g_abs, cx, cy, o_height))

    hsh = int(hashlib.sha1(b"Flatiron Building").hexdigest()[:2], 16)
    stone_base = (hsh, 10, 255, 0)
    limestone = (hsh, 42, 255, 0)
    attic_col = (hsh, 30, 255, 0)
    cornice_col = (hsh, 5, 255, 0)
    roof = g + FLATIRON_HEIGHT_M

    ring_base = scale_ring(ring, c, 0.8)
    ring_shaft = scale_ring(ring, c, 0.0)
    ring_attic = scale_ring(ring, c, -0.3)
    ring_cornice = scale_ring(ring, c, 1.3)

    # 3 Beaux-Arts tiers + deep projecting limestone cornice
    prism_walls(mesh, ring_base, g - SINK_M, g + 18.0, roof, stone_base, c)
    cap_polygon(mesh, ring_base, g + 18.0, cornice_col, up=True)
    prism_walls(mesh, ring_shaft, g + 18.0, g + 73.0, roof, limestone, c)
    cap_polygon(mesh, ring_shaft, g + 73.0, cornice_col, up=True)
    prism_walls(mesh, ring_attic, g + 73.0, g + 84.5, roof, attic_col, c)
    prism_walls(mesh, ring_cornice, g + 84.5, roof, roof, cornice_col, c)
    cap_polygon(mesh, ring_cornice, g + 84.5, cornice_col, up=False)
    cap_polygon(mesh, ring_cornice, roof, cornice_col, up=True)

    return dict(centre=c, ring=ring, ground_abs=g_abs, ground_up=g, height_m=FLATIRON_HEIGHT_M)


MB_TOWER_IDS = ("w/317352033", "w/1255353996")   # Manhattan Bridge towers (Brooklyn, Manhattan): steel, 102 m, colour #8eb4d2 in OSM
BB_TOWER_IDS = ("w/317352708", "w/1255363983")   # Brooklyn Bridge towers: stone, 82.9 m; drawn by Cesium OSM Buildings as window-less stone (mask G)
MB_TOWER_FALLBACK_ENU = ((89.0, -1875.0), (-84.0, -1465.0))
# Structure colour codes for the hero material (vertex colour B = 0 marks a structure; R = 40 * kind): steel 0, cable 1, stone 2, roadway 3.
ST_STEEL, ST_CABLE, ST_STONE, ST_ROAD = (0, 0, 0, 255), (40, 0, 0, 255), (80, 0, 0, 255), (120, 0, 0, 255)


def osm_ring_enu(osm_doc, fid, frame, o_height):
    feat = next((f for f in osm_doc["features"] if f["id"] == fid), None)
    if feat is None:
        return None
    return ensure_ccw([frame.llh_to_enu(lat, lon, o_height)[:2] for lon, lat in feat["rings"][0][:-1]])


def ground_up(frame, terrain, o_height, e, n):
    lat, lon, _ = frame.enu_to_llh(e, n, 0.0)
    return float(wgeo.frame_up_m(float(terrain.sample(float(lon), float(lat))), e, n, o_height))


def build_manhattan_bridge(mesh, osm_doc, frame, terrain, o_height):
    """The Manhattan Bridge from OpenStreetMap (2026-11-30, replaces the GEM-33 version that stood its Manhattan tower on land 180 m off and spanned 691 m):
    the two steel towers at their OSM footprints (main span = their distance, about 445 m; the real bridge's is 448 m), 102 m high (OSM height), a 37 m wide
    stiffening truss with its underside 41 m over the water (OSM height of the bridge ways), side spans of 220 m to the anchorages, approach ramps down to
    the OSM ends of the bridge ways, four main cables and suspenders. Painted steel through the hero material's structure mode (no windows)."""
    centres = []
    for fid, fb in zip(MB_TOWER_IDS, MB_TOWER_FALLBACK_ENU):
        ring = osm_ring_enu(osm_doc, fid, frame, o_height)
        centres.append((sum(p[0] for p in ring) / len(ring), sum(p[1] for p in ring) / len(ring)) if ring else fb)
    (be, bn), (me, mn) = centres
    span = math.hypot(me - be, mn - bn)
    ux, uy = (me - be) / span, (mn - bn) / span        # along the bridge, Brooklyn -> Manhattan
    vx, vy = uy, -ux                                    # transverse
    mid = (0.5 * (be + me), 0.5 * (bn + mn))
    z_w = ground_up(frame, terrain, o_height, mid[0], mid[1])   # the river surface under mid-span
    soffit = z_w + 41.0
    truss_d = 7.4
    deck_top = soffit + truss_d
    tower_top = z_w + 102.0
    side = 220.0
    s_b, s_m = -0.5 * span, 0.5 * span                  # tower stations
    s_ba, s_ma = s_b - side, s_m + side                 # anchorages
    # approach ends: the OSM bridge ways end about 430 m beyond the anchorages (Brooklyn: Flatbush Ave Ext; Manhattan: Canal St / Bowery)
    s_be, s_me = s_ba - 430.0, s_ma + 420.0
    roof_ref = tower_top + 6.0

    def pt(s, t):
        return (mid[0] + ux * s + vx * t, mid[1] + uy * s + vy * t)

    def deck_z(s):
        if s_ba <= s <= s_ma:
            return soffit + 1.2 * (1.0 - (2.0 * s / (s_ma - s_ba)) ** 2)        # slight camber
        if s < s_ba:
            g = ground_up(frame, terrain, o_height, *pt(s_be, 0.0)) + 2.0
            f = (s - s_be) / (s_ba - s_be)
            return g + (soffit - g) * (f ** 1.25)
        g = ground_up(frame, terrain, o_height, *pt(s_me, 0.0)) + 2.0
        f = (s_me - s) / (s_me - s_ma)
        return g + (soffit - g) * (f ** 1.25)

    def box_s(s0, s1, t, hw, z0, z1, col):
        c = pt(0.5 * (s0 + s1), t)
        add_box(mesh, c[0], c[1], z0, z1, 0.5 * abs(s1 - s0), hw, ux, uy, vx, vy, col, roof_ref)

    # 1. Stiffening truss over main and side spans: four truss lines (chords, posts, diagonals), the upper roadway and the lower deck.
    panel = 7.6
    trusses = (-16.5, -5.5, 5.5, 16.5)
    n_pan = int((s_ma - s_ba) / panel)
    for k in range(n_pan):
        a = s_ba + k * panel
        b = a + panel
        za, zb = deck_z(a), deck_z(b)
        z0 = min(za, zb)
        for t in trusses:
            box_s(a, b, t, 0.45, z0, z0 + 0.9, ST_STEEL)                                   # bottom chord
            box_s(a, b, t, 0.45, z0 + truss_d - 0.9, z0 + truss_d, ST_STEEL)               # top chord
            box_s(a - 0.3, a + 0.3, t, 0.35, z0 + 0.9, z0 + truss_d - 0.9, ST_STEEL)       # post
            # diagonal: a thin slanted member from the bottom of one post to the top of the next
            p0 = pt(a, t) + (z0 + 0.9,) if k % 2 == 0 else pt(a, t) + (z0 + truss_d - 0.9,)
            p1 = pt(b, t) + (z0 + truss_d - 0.9,) if k % 2 == 0 else pt(b, t) + (z0 + 0.9,)
            add_cable_segment(mesh, p0, p1, 0.22, ST_STEEL, roof_ref)
        box_s(a, b, 0.0, 18.3, z0 + truss_d, z0 + truss_d + 0.35, ST_ROAD)                # upper roadway slab
        box_s(a, b, 0.0, 17.0, z0 + 0.9, z0 + 1.25, ST_ROAD)                              # lower deck
        if k % 4 == 0:                                                                     # floor beams / sway frames
            box_s(a - 0.4, a + 0.4, 0.0, 17.2, z0 + 0.9, z0 + 2.2, ST_STEEL)
            box_s(a - 0.4, a + 0.4, 0.0, 17.2, z0 + truss_d - 1.4, z0 + truss_d, ST_STEEL)

    # 2. Approach viaducts (plate girders on steel bents) from the anchorages down to the OSM ends.
    for s0, s1, step in ((s_be, s_ba, 1.0), (s_ma, s_me, 1.0)):
        n_seg = int(abs(s1 - s0) / 12.0)
        for k in range(n_seg):
            a = s0 + k * (s1 - s0) / n_seg
            b = s0 + (k + 1) * (s1 - s0) / n_seg
            za, zb = deck_z(a), deck_z(b)
            z0 = min(za, zb)
            box_s(a, b, 0.0, 17.0, z0, z0 + 2.4, ST_STEEL)
            box_s(a, b, 0.0, 17.6, z0 + 2.4, z0 + 2.8, ST_ROAD)
            if k % 3 == 0 and z0 > ground_up(frame, terrain, o_height, *pt(a, 0.0)) + 5.0:
                for t in (-14.0, 0.0, 14.0):
                    c = pt(a, t)
                    add_box(mesh, c[0], c[1], ground_up(frame, terrain, o_height, *c) - 1.0, z0, 0.6, 0.6, ux, uy, vx, vy, ST_STEEL, roof_ref)

    # 3. Anchorages: massive granite blocks where the cables come down.
    for s_a, sgn in ((s_ba, -1.0), (s_ma, 1.0)):
        c = pt(s_a + sgn * 30.0, 0.0)
        g = ground_up(frame, terrain, o_height, *c)
        add_box(mesh, c[0], c[1], g - 2.0, soffit + 6.0, 34.0, 26.0, ux, uy, vx, vy, ST_STONE, roof_ref)
        add_box(mesh, c[0], c[1], soffit + 6.0, soffit + 9.0, 30.0, 23.0, ux, uy, vx, vy, ST_STONE, roof_ref)

    # 4. Towers: two legs of paired columns, cross struts, an arched top portal and finials.
    for s_t in (s_b, s_m):
        for sg in (-1.0, 1.0):
            for dt in (-4.5, 4.5):
                t = sg * 14.0 + dt
                c = pt(s_t, t)
                add_box(mesh, c[0], c[1], z_w - 4.0, tower_top - 10.0, 3.2, 2.2, ux, uy, vx, vy, ST_STEEL, roof_ref)
            c = pt(s_t, sg * 14.0)
            add_box(mesh, c[0], c[1], tower_top - 10.0, tower_top, 3.6, 7.0, ux, uy, vx, vy, ST_STEEL, roof_ref)      # saddle housing
            add_box(mesh, c[0], c[1], tower_top, tower_top + 2.5, 2.4, 2.4, ux, uy, vx, vy, ST_STEEL, roof_ref)       # finial
            # lattice between the paired columns of a leg
            for zz in np.arange(z_w + 6.0, tower_top - 12.0, 9.0):
                add_box(mesh, c[0], c[1], zz, zz + 0.9, 2.6, 4.6, ux, uy, vx, vy, ST_STEEL, roof_ref)
        c = pt(s_t, 0.0)
        for z0, z1 in ((soffit - 2.0, soffit + 1.0), (z_w + 72.0, z_w + 75.0)):
            add_box(mesh, c[0], c[1], z0, z1, 2.4, 18.5, ux, uy, vx, vy, ST_STEEL, roof_ref)
        # arched portal between the legs at the top
        n_arc = 10
        for k in range(n_arc):
            a0, a1 = math.pi * k / n_arc, math.pi * (k + 1) / n_arc
            t0, t1 = -9.5 * math.cos(a0), -9.5 * math.cos(a1)
            z0 = tower_top - 14.0 + 7.0 * math.sin(a0)
            z1 = tower_top - 14.0 + 7.0 * math.sin(a1)
            for ds in (-2.0, 2.0):
                p0 = pt(s_t + ds, t0) + (z0,)
                p1 = pt(s_t + ds, t1) + (z1,)
                add_cable_segment(mesh, p0, p1, 0.8, ST_STEEL, roof_ref)
        box_s(s_t - 2.6, s_t + 2.6, 0.0, 10.0, tower_top - 6.0, tower_top - 3.0, ST_STEEL)

    # 5. Four main cables: anchorage -> saddle -> parabola over the main span -> saddle -> anchorage; suspenders every 7.6 m.
    sag_low = deck_top + 2.5
    def cable_z(s):
        if s < s_b:
            f = (s - s_ba) / (s_b - s_ba)
            return (soffit + 8.0) + (tower_top - 4.0 - (soffit + 8.0)) * f - 6.0 * math.sin(math.pi * f)
        if s > s_m:
            f = (s_ma - s) / (s_ma - s_m)
            return (soffit + 8.0) + (tower_top - 4.0 - (soffit + 8.0)) * f - 6.0 * math.sin(math.pi * f)
        q = s / (0.5 * span)
        return sag_low + (tower_top - 4.0 - sag_low) * q * q
    s_vals = np.linspace(s_ba, s_ma, 60)
    for t in (-18.5, -9.5, 9.5, 18.5):
        for a, b in zip(s_vals[:-1], s_vals[1:]):
            add_cable_segment(mesh, pt(float(a), t) + (cable_z(float(a)),), pt(float(b), t) + (cable_z(float(b)),), 0.55, ST_CABLE, roof_ref)
        for hs in np.arange(s_ba + 7.6, s_ma - 7.6, 7.6):
            if abs(hs - s_b) < 6.0 or abs(hs - s_m) < 6.0:
                continue
            cz = cable_z(float(hs))
            dz = deck_z(float(hs)) + truss_d
            if cz > dz + 1.0:
                c = pt(float(hs), t)
                add_box(mesh, c[0], c[1], dz, cz, 0.12, 0.12, ux, uy, vx, vy, ST_CABLE, roof_ref)

    return dict(mid_enu=mid, brk_tower=(be, bn), mn_tower=(me, mn), main_span_m=span, water_up=z_w, deck_soffit_up=soffit, tower_top_up=tower_top)


OMS_PARTS = (("w/611246737", 258.0, 235), ("w/641104358", 44.8, 120))   # One Manhattan Square tower part (72 levels) and its 14-level east wing: OSM id, height, glass share (VC.g)


def concave_walls(mesh, ring, z0, z1, roof_z, col):
    """Walls of a CCW footprint that may be concave (zigzag towers): each face is oriented by its own edge's outward normal, not by an axis point."""
    n = len(ring)
    for i in range(n):
        (x1, y1), (x2, y2) = ring[i], ring[(i + 1) % n]
        ex, ey = x2 - x1, y2 - y1
        le = math.hypot(ex, ey)
        if le < 1e-6:
            continue
        inside = (0.5 * (x1 + x2) + ey / le * -1.0, 0.5 * (y1 + y2) - ex / le * -1.0)   # 1 m inside: left of the edge for a CCW ring
        a, b, c, d = (x1, y1, z0), (x2, y2, z0), (x2, y2, z1), (x1, y1, z1)
        mid = (inside[0], inside[1], 0.5 * (z0 + z1))
        mesh.tri(a, b, c, col, (roof_z - z0, roof_z - z0, roof_z - z1), mid)
        mesh.tri(a, c, d, col, (roof_z - z0, roof_z - z1, roof_z - z1), mid)


def build_one_manhattan_square(mesh, osm_doc, frame, terrain, o_height):
    """One Manhattan Square (2026-11-30): Glass Canyon's scan target. Cesium OSM Buildings does not draw it (no tower at the Acquire aim in the packaged stills),
    so the hero carries it from our OSM extract: the 258 m stepped glass tower part and its 44.8 m east wing, on the ground under each footprint."""
    rings = []
    hsh = int(hashlib.sha1(b"One Manhattan Square").hexdigest()[:2], 16)
    for fid, height, glass in OMS_PARTS:
        ring = osm_ring_enu(osm_doc, fid, frame, o_height)
        if not ring:
            print("WARNING: OSM extract lacks %s (One Manhattan Square part)" % fid)
            continue
        cx = sum(p[0] for p in ring) / len(ring)
        cy = sum(p[1] for p in ring) / len(ring)
        g = ground_up(frame, terrain, o_height, cx, cy)
        top = g + height
        col = (hsh, glass, 255, 0)
        concave_walls(mesh, ring, g - SINK_M, top, top, col)
        cap_polygon(mesh, ring, top, (hsh, 5, 255, 0), up=True)
        rings.append(ring)
    return rings


def write_mask(path, rings, half, px, dilate, stone_rings=()):
    """RGB clip mask over +-half m (2026-11-30): R = hide the Cesium OSM Buildings geometry (a hero mesh stands there), G = draw it as window-less stone."""
    img = Image.new("RGB", (px, px), (0, 0, 0))
    dr = ImageDraw.Draw(img)
    scale = px / (2.0 * half)

    def grown(ring):
        cx = sum(q[0] for q in ring) / len(ring)
        cy = sum(q[1] for q in ring) / len(ring)
        out = []
        for x, y in ring:
            d = math.hypot(x - cx, y - cy) or 1.0
            out.append((x + (x - cx) / d * dilate, y + (y - cy) / d * dilate))
        return [((x + half) * scale, (half - y) * scale) for x, y in out]

    for ring in stone_rings:
        dr.polygon(grown(ring), fill=(0, 255, 0))
    for ring in rings:
        dr.polygon(grown(ring), fill=(255, 0, 0))
    img.save(path)


def main(argv=None):
    ap = argparse.ArgumentParser()
    ap.add_argument("--mission", default="real_lantern_manhattan")
    ap.add_argument("--out", default=os.path.join(ROOT, "Content", "GroundTruthData", "OsmLandmarks"))
    a = ap.parse_args(argv)

    real = os.path.join(ROOT, "Content", "GroundTruthData", "RadarFloor", "real")
    fl_hdr = json.load(open(os.path.join(real, a.mission, f"{a.mission}_floor.json")))
    o = fl_hdr["mesh_origin"]
    frame = rgeo.EnuFrame(o["lat"], o["lon"], o["height_m"])
    osm = json.load(gzip.open(os.path.join(real, "nyc_midtown_buildings.json.gz")))
    terrain = fobhgt.read(os.path.join(real, "nyc_midtown_cwt_4800m_5m.fobhgt"))

    mesh = HeroMesh()
    fl = build_flatiron(mesh, osm, frame, terrain, o["height_m"])
    br = build_manhattan_bridge(mesh, osm, frame, terrain, o["height_m"])
    oms = build_one_manhattan_square(mesh, osm, frame, terrain, o["height_m"])

    os.makedirs(a.out, exist_ok=True)
    glb = os.path.join(a.out, f"{a.mission}_hero.glb")
    GL.write_glb(glb, mesh, "SM_OsmHero_" + a.mission, "Footprints and heights: (c) OpenStreetMap contributors (ODbL 1.0); procedural geometry by groundtruth gen_hero")

    png = os.path.join(a.out, f"{a.mission}_hero_mask.png")
    hide = [fl["ring"]] + [r for r in (osm_ring_enu(osm, fid, frame, o["height_m"]) for fid in MB_TOWER_IDS) if r]
    hide += oms
    stone = [r for r in (osm_ring_enu(osm, fid, frame, o["height_m"]) for fid in BB_TOWER_IDS) if r]
    write_mask(png, hide, MASK_HALF_M, GL.MASK_PX, MASK_DILATE_M, stone_rings=stone)

    pos = np.array(mesh.pos)
    report = {
        "mission": a.mission,
        "building": "Flatiron Building (OSM way 264768896) + Manhattan Bridge",
        "centre_enu_m": [round(fl["centre"][0], 2), round(fl["centre"][1], 2)],
        "flatiron_height_m": FLATIRON_HEIGHT_M,
        "flatiron_ground_abs_m": round(fl["ground_abs"], 2),
        "flatiron_ground_up_m": round(fl["ground_up"], 3),
        "bridge_main_span_center_enu_m": [round(br["mid_enu"][0], 2), round(br["mid_enu"][1], 2)],
        "bridge_towers_enu_m": [[round(v, 2) for v in br["brk_tower"]], [round(v, 2) for v in br["mn_tower"]]],
        "bridge_main_span_m": round(br["main_span_m"], 1),
        "mask_hidden_osm_ids": [FLATIRON_ID] + list(MB_TOWER_IDS) + [p[0] for p in OMS_PARTS], "mask_stone_osm_ids": list(BB_TOWER_IDS),
        "one_manhattan_square_parts": len(oms),
        "bridge_soffit_up_m": round(br["deck_soffit_up"], 2),
        "triangles": len(mesh.idx) // 3,
        "vertices": len(mesh.pos),
        "bounds_enu_m": [[round(float(v), 2) for v in pos.min(0)], [round(float(v), 2) for v in pos.max(0)]],
        "mask": {"file": os.path.basename(png), "px": GL.MASK_PX, "half_m": MASK_HALF_M, "dilate_m": MASK_DILATE_M},
        "glb_sha256": hashlib.sha256(open(glb, "rb").read()).hexdigest(),
        "attribution": "(c) OpenStreetMap contributors (ODbL 1.0)",
    }
    with open(os.path.join(a.out, f"{a.mission}_hero.json"), "w") as fh:
        json.dump(report, fh, indent=1, sort_keys=True)
    print(json.dumps(report, indent=1))
    return 0


if __name__ == "__main__":
    sys.exit(main())
