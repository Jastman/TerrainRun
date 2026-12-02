#!/usr/bin/env python3
"""Per-building facade style map for the OSM Buildings material (TR-01 GLASS CANYON, 2026-12-01).

  python -B Tools/osm_landmarks/gen_facade_style.py [--mission real_lantern_manhattan] [--buildings nyc_mid_north_buildings.json.gz] [--half 2048] [--px 4096]

Jake (2026-12-01): "the building textures ... are all nearly identical; need more variety and the buildings looking like the real ones in NYC". The material
used to pick a facade per 35 m cell and per wall lot, so one building changed style from face to face and most read as the same punched-window grid.
This bakes ONE style per OSM building into a top-down RGBA map in the mission frame (row 0 = north, column 0 = west, centred on the frame origin, `--half`
metres each way): A = 1 + 32 * type + seed (type 0..7, seed 0..30; 0 = no building), RGB = the building's wall colour, linear 0..1 (for glass types the
glass tint, for metal piers the metal). The material (Scripts/look_osm.py, StyleOn) samples it 1.5 m inside each wall.

Types (as the shader draws them): 0 brick walk-up, 1 pre-war stone (punched windows), 2 glass curtain wall, 3 ribbon windows, 4 housing brick,
5 white/grey concrete grid, 6 stone or brick piers (Art Deco / pre-war setback towers), 7 dark metal piers (International Style).

The NYC OSM building import carries height, levels, building type, name and building:parts, but no material or colour, so the style is an
ILLUSTRATIVE guess from: named landmarks (table below, from their well-known cladding), building type (church, theatre, apartments ...), height,
and how stepped the building:parts are (three or more setback heights read as a pre-war / Art Deco tower). Footprints (c) OpenStreetMap
contributors (ODbL 1.0).
"""
import argparse
import gzip
import hashlib
import json
import math
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, os.path.join(ROOT, "Tools", "radar_floor"))
sys.dont_write_bytecode = True

import numpy as np  # noqa: E402
from PIL import Image, ImageDraw  # noqa: E402

from rfloor import geo  # noqa: E402

BRICK = [(0.36, 0.15, 0.10), (0.42, 0.21, 0.14), (0.30, 0.14, 0.10), (0.50, 0.34, 0.23), (0.58, 0.47, 0.35), (0.34, 0.20, 0.15), (0.62, 0.60, 0.55)]
STONE = [(0.64, 0.59, 0.49), (0.56, 0.52, 0.45), (0.70, 0.66, 0.58), (0.47, 0.42, 0.36), (0.58, 0.56, 0.53), (0.52, 0.44, 0.38), (0.33, 0.22, 0.17)]
PIER = [(0.64, 0.59, 0.50), (0.70, 0.66, 0.58), (0.58, 0.56, 0.53), (0.60, 0.50, 0.40), (0.66, 0.63, 0.60), (0.52, 0.47, 0.40)]
GLASS = [(0.04, 0.08, 0.13), (0.05, 0.10, 0.09), (0.11, 0.12, 0.13), (0.08, 0.07, 0.05), (0.03, 0.035, 0.04), (0.10, 0.14, 0.18), (0.06, 0.09, 0.11)]
METAL = [(0.11, 0.085, 0.06), (0.035, 0.035, 0.04), (0.40, 0.41, 0.42), (0.20, 0.21, 0.22)]
CONCRETE = [(0.70, 0.69, 0.66), (0.62, 0.60, 0.55), (0.52, 0.52, 0.50), (0.74, 0.73, 0.70)]
RIBBON = [(0.68, 0.68, 0.66), (0.45, 0.46, 0.47), (0.14, 0.14, 0.15), (0.58, 0.55, 0.50)]

# Named landmarks: (lower-case name fragment, type, colour). Cladding from their well-known appearance; the colours are approximate.
LANDMARKS = [
    ("30 rockefeller", 6, (0.62, 0.58, 0.50)), ("comcast building", 6, (0.62, 0.58, 0.50)), ("ge building", 6, (0.62, 0.58, 0.50)),
    ("rockefeller center", 6, (0.62, 0.58, 0.50)), ("international building", 6, (0.62, 0.58, 0.50)), ("radio city", 1, (0.60, 0.56, 0.48)),
    ("empire state", 6, (0.60, 0.56, 0.48)), ("chrysler", 6, (0.64, 0.64, 0.62)), ("seagram", 7, (0.11, 0.085, 0.06)),
    ("lever house", 2, (0.05, 0.11, 0.10)), ("bank of america", 2, (0.10, 0.13, 0.15)), ("one vanderbilt", 2, (0.09, 0.11, 0.13)),
    ("central park tower", 2, (0.08, 0.10, 0.12)), ("432 park", 5, (0.74, 0.73, 0.70)), ("one57", 2, (0.06, 0.10, 0.15)),
    ("111 west 57", 6, (0.70, 0.62, 0.52)), ("steinway", 6, (0.70, 0.62, 0.52)), ("220 central park south", 6, (0.66, 0.62, 0.54)),
    ("53w53", 7, (0.06, 0.06, 0.07)), ("metlife", 5, (0.55, 0.54, 0.52)), ("pan am", 5, (0.55, 0.54, 0.52)),
    ("hearst", 7, (0.40, 0.41, 0.42)), ("new york times building", 3, (0.68, 0.68, 0.66)), ("trump tower", 2, (0.07, 0.06, 0.05)),
    ("grand central", 1, (0.66, 0.62, 0.54)), ("public library", 1, (0.74, 0.72, 0.66)), ("st. patrick", 1, (0.76, 0.74, 0.70)),
    ("carnegie hall", 0, (0.55, 0.38, 0.28)), ("time warner", 2, (0.09, 0.11, 0.13)), ("deutsche bank center", 2, (0.09, 0.11, 0.13)),
    ("hudson yards", 2, (0.10, 0.13, 0.16)), ("the spiral", 2, (0.08, 0.11, 0.13)), ("manhattan west", 2, (0.07, 0.10, 0.12)),
    ("new yorker", 6, (0.55, 0.48, 0.40)), ("macy", 1, (0.52, 0.42, 0.32)), ("penn plaza", 5, (0.56, 0.55, 0.52)),
    ("worldwide plaza", 6, (0.55, 0.42, 0.33)), ("bertelsmann", 2, (0.08, 0.10, 0.12)), ("conde nast", 2, (0.08, 0.10, 0.12)),
    ("4 times square", 2, (0.08, 0.10, 0.12)), ("one bryant park", 2, (0.10, 0.13, 0.15)), ("citigroup center", 5, (0.68, 0.68, 0.66)),
    ("citicorp", 5, (0.68, 0.68, 0.66)), ("waldorf", 6, (0.60, 0.56, 0.48)), ("general electric building", 6, (0.55, 0.35, 0.25)),
    ("sony", 1, (0.56, 0.45, 0.38)), ("590 madison", 6, (0.40, 0.42, 0.40)), ("ibm building", 6, (0.40, 0.42, 0.40)),
    ("cbs building", 7, (0.06, 0.06, 0.06)), ("black rock", 7, (0.06, 0.06, 0.06)), ("museum of modern art", 2, (0.10, 0.12, 0.13)),
    ("plaza hotel", 1, (0.70, 0.68, 0.62)), ("the plaza", 1, (0.70, 0.68, 0.62)), ("park lane", 5, (0.62, 0.60, 0.55)),
]


def h(t):
    for k in ("height",):
        v = t.get(k)
        if v:
            try:
                return float(str(v).split()[0].replace(",", "."))
            except ValueError:
                pass
    lv = t.get("building:levels")
    if lv:
        try:
            return float(lv) * 3.4
        except ValueError:
            pass
    return 18.0


def seed_of(fid):
    return int(hashlib.sha1(str(fid).encode()).hexdigest()[:8], 16)


def pick(lst, s):
    return lst[s % len(lst)]


def choose(fid, tags, height, steps):
    s = seed_of(fid)
    r = (s % 1000) / 1000.0
    name = (tags.get("name") or "").lower()
    for frag, typ, col in LANDMARKS:
        if frag in name:
            return typ, col, "landmark:" + frag
    b = tags.get("building") or tags.get("building:part") or "yes"
    if b in ("church", "cathedral", "synagogue", "chapel", "temple", "mosque"):
        return 1, pick(STONE, s // 7), "religious"
    if b in ("theatre", "museum", "civic", "public", "government", "school", "college", "university"):
        return (1, pick(STONE, s // 7), "civic") if r < 0.7 else (0, pick(BRICK, s // 7), "civic")
    if b in ("apartments", "residential", "dormitory", "house"):
        if height < 25:
            return (0, pick(BRICK, s // 7), "apartments low") if r < 0.75 else (1, pick(STONE, s // 7), "apartments low")
        if height < 60:
            if r < 0.4:
                return 0, pick(BRICK, s // 7), "apartments mid"
            if r < 0.7:
                return 1, pick(STONE, s // 7), "apartments mid"
            return 4, pick(BRICK, s // 7), "apartments mid"
        if r < 0.35:
            return 5, pick(CONCRETE, s // 7), "apartments tower"
        if r < 0.55:
            return 3, pick(RIBBON, s // 7), "apartments tower"
        if r < 0.85:
            return 2, pick(GLASS, s // 7), "apartments tower"
        return 6, pick(PIER, s // 7), "apartments tower"
    if height < 20:
        if r < 0.55:
            return 0, pick(BRICK, s // 7), "low"
        if r < 0.85:
            return 1, pick(STONE, s // 7), "low"
        return 5, pick(CONCRETE, s // 7), "low"
    if height < 60:
        if r < 0.40:
            return 1, pick(STONE, s // 7), "mid"
        if r < 0.62:
            return 0, pick(BRICK, s // 7), "mid"
        if r < 0.80:
            return 6, pick(PIER, s // 7), "mid"
        return 5, pick(CONCRETE, s // 7), "mid"
    if height < 150:
        if steps >= 3:
            return (6, pick(PIER, s // 7), "setback tower") if r < 0.7 else (1, pick(STONE, s // 7), "setback tower")
        if r < 0.35:
            return 2, pick(GLASS, s // 7), "office tower"
        if r < 0.55:
            return 3, pick(RIBBON, s // 7), "office tower"
        if r < 0.70:
            return 7, pick(METAL, s // 7), "office tower"
        if r < 0.85:
            return 5, pick(CONCRETE, s // 7), "office tower"
        return 6, pick(PIER, s // 7), "office tower"
    if steps >= 4:
        return (6, pick(PIER, s // 7), "setback skyscraper") if r < 0.8 else (2, pick(GLASS, s // 7), "setback skyscraper")
    if r < 0.65:
        return 2, pick(GLASS, s // 7), "skyscraper"
    if r < 0.85:
        return 7, pick(METAL, s // 7), "skyscraper"
    return 6, pick(PIER, s // 7), "skyscraper"


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--mission", default="real_lantern_manhattan")
    ap.add_argument("--buildings", default="nyc_mid_north_buildings.json.gz", help="OSM footprints in Content/GroundTruthData/RadarFloor/real")
    ap.add_argument("--half", type=float, default=2048.0, help="half size of the map, metres")
    ap.add_argument("--px", type=int, default=4096)
    ap.add_argument("--out", default=os.path.join(ROOT, "Content", "GroundTruthData", "OsmLandmarks"))
    a = ap.parse_args(argv)
    real = os.path.join(ROOT, "Content", "GroundTruthData", "RadarFloor", "real")
    hdr = json.load(open(os.path.join(real, a.mission, a.mission + "_floor.json")))
    o = hdr["mesh_origin"]
    frame = geo.EnuFrame(o["lat"], o["lon"], o["height_m"])
    doc = json.load(gzip.open(os.path.join(real, a.buildings), "rt", encoding="utf-8"))
    sc = a.px / (2.0 * a.half)

    def to_px(ring):
        r = np.asarray(ring, float)
        e, n, _ = frame.llh_to_enu(r[:, 1], r[:, 0], np.full(len(r), o["height_m"]))
        return [((float(x) + a.half) * sc, (a.half - float(y)) * sc) for x, y in zip(e, n)], float(np.mean(e)), float(np.mean(n))

    outlines, parts = [], []
    for f in doc["features"]:
        t = f.get("tags", {})
        if t.get("building") in ("roof", "construction", "no", "bridge"):
            continue
        rings = f.get("rings") or []
        if not rings or len(rings[0]) < 3:
            continue
        pts, ce, cn = to_px(rings[0])
        if max(abs(ce), abs(cn)) > a.half + 200:
            continue
        rec = {"id": f["id"], "tags": t, "px": pts, "c": (ce, cn), "h": h(t)}
        (parts if "building:part" in t and "building" not in t else outlines).append(rec)

    # outline index map, to give each part its building's style and to count setbacks
    idmap = Image.new("I", (a.px, a.px), 0)
    dr = ImageDraw.Draw(idmap)
    outlines.sort(key=lambda r: r["h"])
    for i, r in enumerate(outlines):
        dr.polygon(r["px"], fill=i + 1)
    ida = np.asarray(idmap)
    heights = {i: {round(r["h"] / 5.0)} for i, r in enumerate(outlines)}
    tallest = {i: r["h"] for i, r in enumerate(outlines)}
    owner = []
    for p in parts:
        x, y = int((p["c"][0] + a.half) * sc), int((a.half - p["c"][1]) * sc)
        k = int(ida[y, x]) - 1 if 0 <= x < a.px and 0 <= y < a.px else -1
        owner.append(k)
        if k >= 0:
            heights[k].add(round(p["h"] / 5.0))
            tallest[k] = max(tallest[k], p["h"])

    img = Image.new("RGBA", (a.px, a.px), (0, 0, 0, 0))
    dr = ImageDraw.Draw(img)
    styles, counts = {}, {}
    for i, r in enumerate(outlines):
        typ, col, why = choose(r["id"], r["tags"], tallest[i], len(heights[i]))
        seed = seed_of(r["id"]) % 31
        rgba = tuple(int(round(max(0.0, min(1.0, c)) * 255)) for c in col) + (1 + 32 * typ + seed,)
        styles[i] = rgba
        counts[why.split(":")[0]] = counts.get(why.split(":")[0], 0) + 1
        counts["type%d" % typ] = counts.get("type%d" % typ, 0) + 1
        dr.polygon(r["px"], fill=rgba)
    for p, k in sorted(zip(parts, owner), key=lambda z: z[0]["h"]):
        if k >= 0:
            dr.polygon(p["px"], fill=styles[k])
        else:
            typ, col, why = choose(p["id"], p["tags"], p["h"], 1)
            rgba = tuple(int(round(c * 255)) for c in col) + (1 + 32 * typ + seed_of(p["id"]) % 31,)
            dr.polygon(p["px"], fill=rgba)
    os.makedirs(a.out, exist_ok=True)
    png = os.path.join(a.out, a.mission + "_facade_style.png")
    img.save(png)
    prev = img.resize((1024, 1024), Image.NEAREST).convert("RGB")
    prev.save(os.path.join(a.out, a.mission + "_facade_style_preview.png"))
    landmarks = sorted({(r["tags"].get("name"), choose(r["id"], r["tags"], tallest[i], len(heights[i]))[2]) for i, r in enumerate(outlines)
                        if choose(r["id"], r["tags"], tallest[i], len(heights[i]))[2].startswith("landmark")})
    report = {"mission": a.mission, "frame": o, "half_m": a.half, "px": a.px, "outlines": len(outlines), "parts": len(parts), "counts": counts,
              "landmarks_matched": [list(x) for x in landmarks], "png": os.path.basename(png),
              "png_sha256": hashlib.sha256(open(png, "rb").read()).hexdigest(),
              "encoding": "A = 1 + 32 * type + seed (0 = none); RGB = linear wall / glass / metal colour; row 0 north, column 0 west, centred on the frame origin",
              "attribution": "(c) OpenStreetMap contributors (ODbL 1.0)", "illustrative": True}
    with open(os.path.join(a.out, a.mission + "_facade_style.json"), "w") as fh:
        json.dump(report, fh, indent=1)
    print(json.dumps({k: v for k, v in report.items() if k != "landmarks_matched"}, indent=1))
    print("landmarks:", len(landmarks), landmarks[:40])
    return 0


if __name__ == "__main__":
    sys.exit(main())
