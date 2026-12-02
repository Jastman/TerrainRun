"""Procedural hero landmarks for the OSM look (TR-01 GLASS CANYON): footprints and heights come from the SAME OpenStreetMap
extract the radar floor was baked from, so a landmark is exactly where, and as tall as, the raster says.

  python3 -B Tools/osm_landmarks/gen_landmarks.py [--mission real_lantern_manhattan] [--out DIR]

Writes into Content/GroundTruthData/OsmLandmarks/ (override with --out):
  <mission>_landmarks.glb      one mesh, header-mesh-origin tangent frame (same frame as the floor GLB): ENU -> glTF (east, up, -north) m
  <mission>_landmark_mask.png  8-bit mask over the terrain box (white = a landmark stands here, dilated ~1.2 m); the OSM facade material
                               reads it with the world XY to hide the OSM building under each landmark
  <mission>_landmarks.json     what was built (counts, ids, bounds, mask mapping)

Selection: building footprints with height >= --street-min-h within --street-radius of the route (the street canyon walls), plus the
skyline (height >= --sky-min-h within --sky-radius of the origin: the WTC complex and the other 250 m+ towers). building:part
footprints with a height are used as is; a plain outline is dropped when a part with a height lies inside it (the rasterizer's rule).
Top = ground (mean of the ground raster at the footprint) + OSM height, exactly the radar-floor convention.

Per building: walls, a roof deck 1 m below the parapet (a real parapet), and for tall buildings a set-back mechanical crown in the top 6 % that
stays INSIDE the OSM height. Vertex data: COLOR_0 = (building hash, glass fraction, landmark flag 255, 255); TEXCOORD_0.x = metres below the
roof / 1000 (the material reads parapet and crown zones from it; v unused). No third-party model, no download.
"""
import argparse
import gzip
import hashlib
import json
import math
import os
import struct
import sys

import numpy as np
from PIL import Image, ImageDraw

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, os.path.join(ROOT, "Scripts"))
sys.path.insert(0, os.path.join(ROOT, "Tools", "radar_floor"))
import world_geo as geo  # noqa: E402
import osm_buildings_floor as obf  # noqa: E402

PARAPET_M = 1.0
SINK_M = 2.0            # walls start this far below the footprint's lowest ground so a slope never shows a gap
MASK_PX = 2048
MASK_DILATE_M = 1.2


def point_in_ring(x, y, ring):
    inside = False
    n = len(ring)
    for i in range(n):
        x1, y1 = ring[i]
        x2, y2 = ring[(i + 1) % n]
        if (y1 > y) != (y2 > y) and x < (x2 - x1) * (y - y1) / (y2 - y1) + x1:
            inside = not inside
    return inside


def area2(ring):
    return sum(ring[i][0] * ring[(i + 1) % len(ring)][1] - ring[(i + 1) % len(ring)][0] * ring[i][1] for i in range(len(ring)))


def clean_ring(ring):
    out = []
    for p in ring:
        if not out or math.hypot(p[0] - out[-1][0], p[1] - out[-1][1]) > 0.05:
            out.append(p)
    if len(out) > 1 and math.hypot(out[0][0] - out[-1][0], out[0][1] - out[-1][1]) < 0.05:
        out.pop()
    return out


def triangulate_ccd(ring):
    """Ear clipping of a simple CCW polygon. Returns index triples; a degenerate ring falls back to a fan."""
    idx = list(range(len(ring)))
    tris = []
    guard = 0
    while len(idx) > 3 and guard < 10000:
        guard += 1
        clipped = False
        for k in range(len(idx)):
            a, b, c = idx[k - 1], idx[k], idx[(k + 1) % len(idx)]
            ax, ay, bx, by, cx, cy = ring[a] + ring[b] + ring[c]
            if (bx - ax) * (cy - ay) - (by - ay) * (cx - ax) <= 1e-9:
                continue
            ok = True
            for j in idx:
                if j in (a, b, c):
                    continue
                px, py = ring[j]
                d1 = (bx - ax) * (py - ay) - (by - ay) * (px - ax)
                d2 = (cx - bx) * (py - by) - (cy - by) * (px - bx)
                d3 = (ax - cx) * (py - cy) - (ay - cy) * (px - cx)
                if d1 >= -1e-9 and d2 >= -1e-9 and d3 >= -1e-9:
                    ok = False
                    break
            if ok:
                tris.append((a, b, c))
                idx.pop(k)
                clipped = True
                break
        if not clipped:
            break
    if len(idx) >= 3:
        for k in range(1, len(idx) - 1):
            tris.append((idx[0], idx[k], idx[k + 1]))
    return tris


class Mesh:
    def __init__(self):
        self.pos, self.nor, self.col, self.uv, self.idx = [], [], [], [], []

    def quad(self, p0, p1, p2, p3, n, col, d_top):   # CCW seen from outside; d_top = metres below the roof for the four corners
        base = len(self.pos)
        for p, d in zip((p0, p1, p2, p3), d_top):
            self.pos.append(p)
            self.nor.append(n)
            self.col.append(col)
            self.uv.append((d / 1000.0, 0.0))
        self.idx += [base, base + 1, base + 2, base, base + 2, base + 3]

    def cap(self, ring, z, col):
        base = len(self.pos)
        for x, y in ring:
            self.pos.append((x, y, z))
            self.nor.append((0.0, 0.0, 1.0))
            self.col.append(col)
            self.uv.append((0.0, 0.0))
        for a, b, c in triangulate_ccd(ring):
            self.idx += [base + a, base + b, base + c]


def extrude(mesh, ring, z0, z1, roof_z, col, deck_drop=PARAPET_M):
    """Walls from z0 to z1 plus a roof deck at z1 - deck_drop. d_top measured from roof_z."""
    n = len(ring)
    for i in range(n):
        (x1, y1), (x2, y2) = ring[i], ring[(i + 1) % n]
        dx, dy = x2 - x1, y2 - y1
        length = math.hypot(dx, dy)
        if length < 0.05:
            continue
        nrm = (dy / length, -dx / length, 0.0)
        mesh.quad((x1, y1, z0), (x2, y2, z0), (x2, y2, z1), (x1, y1, z1), nrm, col, (roof_z - z0, roof_z - z0, roof_z - z1, roof_z - z1))
    mesh.cap(ring, z1 - deck_drop, col)


def build_building(mesh, ring_enu, ground_up, height, col):
    ring = clean_ring(ring_enu)
    if len(ring) < 3 or abs(area2(ring)) < 20.0:
        return False
    if area2(ring) < 0:
        ring = ring[::-1]
    z0, top = ground_up - SINK_M, ground_up + height
    crown = height >= 120.0 and abs(area2(ring)) / 2.0 > 250.0
    if crown:
        shoulder = top - 0.06 * height
        extrude(mesh, ring, z0, shoulder, top, col)
        cx = sum(p[0] for p in ring) / len(ring)
        cy = sum(p[1] for p in ring) / len(ring)
        inner = [(cx + 0.6 * (x - cx), cy + 0.6 * (y - cy)) for x, y in ring]
        if all(point_in_ring(x, y, ring) for x, y in inner):
            extrude(mesh, inner, shoulder, top, top, col, deck_drop=0.6)
        else:
            extrude(mesh, ring, shoulder, top, top, col)
    else:
        extrude(mesh, ring, z0, top, top, col)
    return True


def write_glb(path, mesh, name, note):
    # ENU (e, n, u) -> glTF (e, u, -n)
    pos = np.array([(e, u, -n) for e, n, u in mesh.pos], dtype="<f4")
    nor = np.array([(e, u, -n) for e, n, u in mesh.nor], dtype="<f4")
    col = np.array(mesh.col, dtype=np.uint8)
    uv = np.array(mesh.uv, dtype="<f4")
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
        "asset": {"version": "2.0", "generator": "groundtruth osm_landmarks", "copyright": note},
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


def main(argv=None):
    ap = argparse.ArgumentParser()
    ap.add_argument("--mission", default="real_lantern_manhattan")
    ap.add_argument("--out", default=os.path.join(ROOT, "Content", "GroundTruthData", "OsmLandmarks"))
    ap.add_argument("--street-min-h", type=float, default=60.0)
    ap.add_argument("--street-radius", type=float, default=140.0)
    ap.add_argument("--sky-min-h", type=float, default=250.0)
    ap.add_argument("--sky-radius", type=float, default=900.0)
    a = ap.parse_args(argv)

    doc = json.load(open(os.path.join(ROOT, "Config", "missions.json")))
    m = [x for x in doc["missions"] if x["mission_id"] == a.mission][0]
    fl = m["floor"]
    o = fl["header_mesh_origin"]
    frame = geo.EnuFrame(o["lat"], o["lon"], o["height_m"])
    ground = geo.HeightGrid.from_file(os.path.join(ROOT, fl["dir"], fl["ground_raster"]))
    route = [tuple(p[:2]) for p in m["route_enu_m"]]
    osm = json.load(gzip.open(os.path.join(ROOT, "Content", "GroundTruthData", "RadarFloor", "real", "manhattan_osm_buildings.json.gz")))

    def to_enu(ring):
        return [frame.llh_to_enu(lat, lon, o["height_m"])[:2] for lon, lat in ring]

    feats = []
    for f in osm["features"]:
        tags = f["tags"]
        h, src = obf.feature_height(tags, 3.3)
        if h is None or not f["rings"]:
            continue
        ring = to_enu(f["rings"][0])
        feats.append({"id": f["id"], "ring": ring, "h": h, "part": "building:part" in tags, "name": tags.get("name"), "lonlat": f["rings"][0]})

    def route_dist(c):
        return min(math.hypot(c[0] - r[0], c[1] - r[1]) for r in route)

    parts = [f for f in feats if f["part"]]
    chosen = []
    for f in feats:
        c = (sum(p[0] for p in f["ring"]) / len(f["ring"]), sum(p[1] for p in f["ring"]) / len(f["ring"]))
        street = f["h"] >= a.street_min_h and route_dist(c) <= a.street_radius
        sky = f["h"] >= a.sky_min_h and math.hypot(*c) <= a.sky_radius
        if not (street or sky):
            continue
        if not f["part"] and any(point_in_ring(*(sum(p[0] for p in q["ring"]) / len(q["ring"]), sum(p[1] for p in q["ring"]) / len(q["ring"])), f["ring"])
                                 for q in parts if q["h"] > 0):
            continue   # a part with a height replaces its outline
        f["centre"] = c
        chosen.append(f)

    mesh = Mesh()
    built, skipped = [], 0
    for f in chosen:
        zs = [ground.sample(lon, lat) for lon, lat in f["lonlat"]]
        zs = [z for z in zs if z is not None]
        if not zs:
            skipped += 1
            continue
        g_mean = sum(zs) / len(zs)
        # frame-up of the ground (curvature drop included) at the centroid
        up = geo.frame_up_m(g_mean, f["centre"][0], f["centre"][1], o["height_m"])
        hsh = int(hashlib.sha1(f["id"].encode()).hexdigest()[:2], 16)
        glass = 0.9 if f["h"] >= 180 else (0.45 if f["h"] >= 100 else 0.2)
        glass = min(1.0, max(0.0, glass + ((hsh % 21) - 10) / 50.0))
        col = (hsh, int(round(glass * 255)), 255, 255)
        if build_building(mesh, f["ring"], up, f["h"], col):
            built.append(f)
        else:
            skipped += 1

    os.makedirs(a.out, exist_ok=True)
    note = "Footprints and heights: (c) OpenStreetMap contributors (ODbL 1.0); procedural geometry by groundtruth osm_landmarks"
    glb = os.path.join(a.out, "%s_landmarks.glb" % a.mission)
    write_glb(glb, mesh, "SM_OsmLandmarks_" + a.mission, note)

    half = m["terrain_box"]["size_m"] / 2.0
    size = 2.0 * half
    scale = MASK_PX / size
    img = Image.new("L", (MASK_PX, MASK_PX), 0)
    dr = ImageDraw.Draw(img)
    for f in built:
        ring = f["ring"]
        if area2(ring) < 0:
            ring = ring[::-1]
        cx, cy = f["centre"]
        grown = []
        for x, y in ring:      # dilate away from the centroid by MASK_DILATE_M
            d = math.hypot(x - cx, y - cy) or 1.0
            grown.append((x + (x - cx) / d * MASK_DILATE_M, y + (y - cy) / d * MASK_DILATE_M))
        dr.polygon([((x + half) * scale, (half - y) * scale) for x, y in grown], fill=255)
    png = os.path.join(a.out, "%s_landmark_mask.png" % a.mission)
    img.save(png)

    names = sorted({f["name"] for f in built if f["name"]})
    report = {"mission": a.mission, "buildings": len(built), "skipped": skipped, "triangles": len(mesh.idx) // 3, "vertices": len(mesh.pos),
              "street_rule": {"min_h": a.street_min_h, "radius_m": a.street_radius}, "sky_rule": {"min_h": a.sky_min_h, "radius_m": a.sky_radius},
              "mask": {"file": os.path.basename(png), "px": MASK_PX, "half_m": half, "dilate_m": MASK_DILATE_M,
                       "uv": "u = (east + half) / (2 half); v = (half - north) / (2 half); UE world: east = X/100, north = -Y/100"},
              "height_range_m": [min(f["h"] for f in built), max(f["h"] for f in built)], "osm_names": names,
              "ids": [f["id"] for f in built],
              "glb_sha256": hashlib.sha256(open(glb, "rb").read()).hexdigest(), "attribution": "(c) OpenStreetMap contributors (ODbL 1.0)"}
    with open(os.path.join(a.out, "%s_landmarks.json" % a.mission), "w") as fh:
        json.dump(report, fh, indent=1, sort_keys=True)
    print(json.dumps({k: v for k, v in report.items() if k not in ("ids",)}, indent=1))
    return 0


if __name__ == "__main__":
    sys.exit(main())
