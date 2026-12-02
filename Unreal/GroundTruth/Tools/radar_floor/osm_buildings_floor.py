#!/usr/bin/env python3
"""Building-masked floor raster: Cesium World Terrain + OpenStreetMap building heights (2026-11-13, TR-01 GLASS CANYON).

  python3 -B osm_buildings_floor.py fetch --west W --south S --east E --north N --out buildings.json.gz [--endpoint URL ...]
  python3 -B osm_buildings_floor.py fetch-streets --west W --south S --east E --north N --out streets.json.gz   (street centrelines for route design only)
  python3 -B osm_buildings_floor.py bake  --terrain real/manhattan_cwt_2.5m.fobhgt --buildings buildings.json.gz --out real/manhattan_surface_2.5m.fobhgt
                                          [--assumed-height-m 18] [--level-height-m 3.3]

`fetch` asks the Overpass API (no token) for building and building:part footprints (ways and multipolygon relations) with their tags and keeps
a compact JSON (rings in lon/lat plus the height tags) so a bake is repeatable offline. Overpass servers are busy: it tries each endpoint
with back-off. `bake` rasterizes the footprints on the terrain grid and writes ONE FOBHGT1 raster, the surface the existing radar-floor
generator (`generate.py build`, terrain kind fobhgt1) treats as "terrain":

    surface = max(terrain, building top);  building top = terrain under the footprint (mean, flat roof) + height above ground.

Vertical datum. Cesium World Terrain heights are WGS84 ELLIPSOIDAL metres (about -33 m geoid separation at New York). OSM `height` is metres
ABOVE GROUND, so each building top is the terrain at its footprint (ellipsoidal) plus that height; the raster stays in the terrain's datum and
nothing about the geoid is assumed beyond that. Heights, in order of trust: `height` tag (m, ft/in understood), `building:levels` times
`--level-height-m` (plus `roof:levels` at half height), else `--assumed-height-m` (ASSUMED; the share of footprints and of footprint area
that use it is printed and written to the sidecar). building:part footprints with a real height override their parent outline cell by cell
(towers on podiums); min_height / overhangs are ignored (a floating part is treated as a full-height block, conservative for masking).
`building=roof`/`no`/`bridge`/`construction` outlines are skipped (canopies, bridges and sites are not walls).

Google Photorealistic 3D Tiles are NOT used here: footprints and heights come from OpenStreetMap only (ODbL; credit
"(c) OpenStreetMap contributors"), terrain from Cesium World Terrain. Everything downstream is ILLUSTRATIVE (generic fictional radar).
Rasterization is a numpy even-odd fill at the grid nodes, deterministic, no network in `bake`.
"""
import argparse
import gzip
import hashlib
import json
import math
import re
import sys
import time
import urllib.error
import urllib.parse
import urllib.request
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
sys.dont_write_bytecode = True

import numpy as np  # noqa: E402

from rfloor import fobhgt  # noqa: E402

ENDPOINTS = ["https://overpass-api.de/api/interpreter", "https://overpass.private.coffee/api/interpreter",
             "https://overpass.kumi.systems/api/interpreter"]
UA = "groundtruth-radar-floor-tool/1.0 (offline authoring, small bbox)"
SKIP_BUILDING = {"roof", "no", "bridge", "construction", "proposed", "ruins", "collapsed"}
OSM_ATTRIBUTION = "© OpenStreetMap contributors (ODbL 1.0, https://www.openstreetmap.org/copyright)"


# ------------------------------------------------------------------ fetch

def overpass_query(west, south, east, north):
    bb = "(%.6f,%.6f,%.6f,%.6f)" % (south, west, north, east)
    return ("[out:json][timeout:150];(way[\"building\"]%s;relation[\"building\"]%s;way[\"building:part\"]%s;relation[\"building:part\"]%s;);out geom tags;"
            % (bb, bb, bb, bb))


def _post(url, query, timeout=170):
    data = urllib.parse.urlencode({"data": query}).encode()
    req = urllib.request.Request(url, data=data, headers={"User-Agent": UA})
    with urllib.request.urlopen(req, timeout=timeout) as resp:
        return resp.read()


def fetch_raw(west, south, east, north, endpoints=None, tries=4, log=print, post=_post, query=None):
    q = query or overpass_query(west, south, east, north)
    last = None
    wait = 8.0
    for attempt in range(tries):
        for ep in endpoints or ENDPOINTS:
            try:
                raw = post(ep, q)
                if raw[:1] == b"{":
                    doc = json.loads(raw)
                    if "elements" in doc:
                        log("overpass ok: %s, %d elements, %d bytes" % (ep, len(doc["elements"]), len(raw)))
                        return doc, ep
                last = "%s: not JSON (%r)" % (ep, raw[:60])
            except (urllib.error.URLError, OSError, ValueError) as exc:
                last = "%s: %s" % (ep, exc)
            log("overpass retry: %s" % last)
        time.sleep(wait)
        wait *= 2
    raise SystemExit("Overpass failed on every endpoint (%s)" % last)


def _join_rings(ways):
    """Join way geometries ([(lon, lat), ...]) into closed rings by matching end points."""
    rings, pool = [], [list(w) for w in ways if len(w) >= 2]
    while pool:
        cur = pool.pop()
        grew = True
        while grew and cur[0] != cur[-1]:
            grew = False
            for i, w in enumerate(pool):
                if w[0] == cur[-1]:
                    cur += w[1:]
                elif w[-1] == cur[-1]:
                    cur += w[::-1][1:]
                elif w[-1] == cur[0]:
                    cur = w[:-1] + cur
                elif w[0] == cur[0]:
                    cur = w[::-1][:-1] + cur
                else:
                    continue
                pool.pop(i)
                grew = True
                break
        if cur[0] == cur[-1] and len(cur) >= 4:
            rings.append(cur)
    return rings


def compact(doc):
    """Overpass JSON -> list of {id, kind, tags, rings:[[(lon,lat)...]]} with only the tags that matter."""
    keep = ("building", "building:part", "height", "building:levels", "roof:levels", "min_height", "name", "layer")
    out = []
    for el in doc["elements"]:
        tags = el.get("tags", {})
        rings = []
        if el["type"] == "way" and el.get("geometry"):
            pts = [(round(g["lon"], 7), round(g["lat"], 7)) for g in el["geometry"]]
            if len(pts) >= 4 and pts[0] == pts[-1]:
                rings.append(pts)
        elif el["type"] == "relation":
            ways = [[(round(g["lon"], 7), round(g["lat"], 7)) for g in m["geometry"]] for m in el.get("members", [])
                    if m.get("geometry") and m.get("role") in ("outer", "inner", "") and m.get("type") == "way"]
            rings = _join_rings(ways)
        if rings:
            out.append({"id": "%s/%d" % (el["type"][0], el["id"]), "tags": {k: tags[k] for k in keep if k in tags}, "rings": rings})
    return out


def cmd_fetch(a):
    doc, ep = fetch_raw(a.west, a.south, a.east, a.north, a.endpoint or None)
    items = compact(doc)
    payload = {"source": "OpenStreetMap via Overpass API", "endpoint": ep, "fetched_utc": time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime()),
               "osm_base": doc.get("osm3s", {}).get("timestamp_osm_base"), "attribution": OSM_ATTRIBUTION,
               "bbox": {"west": a.west, "south": a.south, "east": a.east, "north": a.north}, "features": items}
    Path(a.out).parent.mkdir(parents=True, exist_ok=True)
    with gzip.GzipFile(a.out, "wb", mtime=0) as f:
        f.write(json.dumps(payload, separators=(",", ":"), sort_keys=True).encode())
    print("wrote %s: %d features, %d bytes" % (a.out, len(items), Path(a.out).stat().st_size))
    return 0


def cmd_fetch_streets(a):
    """Street centrelines (drivable and pedestrian streets, no footways or steps) used ONLY to lay out the canyon route; not part of the floor."""
    bb = "(%.6f,%.6f,%.6f,%.6f)" % (a.south, a.west, a.north, a.east)
    q = ("[out:json][timeout:90];way[\"highway\"][\"highway\"!~\"footway|steps|path|cycleway|corridor|elevator|proposed|construction|platform\"]%s;out geom tags;" % bb)
    doc, ep = fetch_raw(0, 0, 0, 0, a.endpoint or None, query=q)
    ways = [{"id": el["id"], "highway": el.get("tags", {}).get("highway"), "name": el.get("tags", {}).get("name"), "nodes": el.get("nodes"),
             "geom": [(round(g["lon"], 7), round(g["lat"], 7)) for g in el.get("geometry", [])]} for el in doc["elements"] if el.get("geometry")]
    payload = {"source": "OpenStreetMap via Overpass API", "endpoint": ep, "fetched_utc": time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime()),
               "attribution": OSM_ATTRIBUTION, "bbox": {"west": a.west, "south": a.south, "east": a.east, "north": a.north}, "ways": ways}
    Path(a.out).parent.mkdir(parents=True, exist_ok=True)
    with gzip.GzipFile(a.out, "wb", mtime=0) as f:
        f.write(json.dumps(payload, separators=(",", ":"), sort_keys=True).encode())
    print("wrote %s: %d ways, %d bytes" % (a.out, len(ways), Path(a.out).stat().st_size))
    return 0


# ------------------------------------------------------------------ heights

_NUM = re.compile(r"^\s*(-?\d+(?:[.,]\d+)?)\s*([a-zA-Z'\"]*)\s*(?:(\d+(?:\.\d+)?)\s*(?:\"|in))?\s*$")


def parse_height_m(text):
    """OSM height value to metres: '45', '45 m', '150 ft', "150'", "12' 6\"". None when unreadable or not positive."""
    if text is None:
        return None
    m = _NUM.match(str(text).split(";")[0])
    if not m:
        return None
    val = float(m.group(1).replace(",", "."))
    unit = m.group(2).lower()
    if unit in ("", "m"):
        pass
    elif unit in ("ft", "feet", "'", "foot"):
        val = val * 0.3048 + (float(m.group(3)) * 0.0254 if m.group(3) else 0.0)
    else:
        return None
    return val if 0.5 <= val <= 600.0 else None


def feature_height(tags, level_height_m):
    """Returns (height_m or None, source) with source in height | levels | None."""
    h = parse_height_m(tags.get("height"))
    if h is not None:
        return h, "height"
    try:
        lv = float(str(tags.get("building:levels", "")).split(";")[0].replace(",", "."))
    except ValueError:
        lv = None
    if lv is not None and 0 < lv <= 150:
        try:
            roof = float(str(tags.get("roof:levels", "0")).split(";")[0])
        except ValueError:
            roof = 0.0
        return lv * level_height_m + 0.5 * level_height_m * max(0.0, min(roof, 3.0)), "levels"
    return None, None


# ------------------------------------------------------------------ rasterize

def _ring_mask(lon, lat, ring, i0, i1, j0, j1):
    """Even-odd fill of one ring at the grid nodes cols j0..j1, rows i0..i1 (inclusive); returns bool [rows, cols]."""
    px = np.array([p[0] for p in ring])
    py = np.array([p[1] for p in ring])
    X, Y = np.meshgrid(lon[j0:j1 + 1], lat[i0:i1 + 1])
    inside = np.zeros(X.shape, bool)
    x1, y1 = px[:-1], py[:-1]
    x2, y2 = px[1:], py[1:]
    for k in range(len(x1)):
        if y1[k] == y2[k]:
            continue
        cond = (y1[k] > Y) != (y2[k] > Y)
        xi = x1[k] + (Y - y1[k]) * (x2[k] - x1[k]) / (y2[k] - y1[k])
        inside ^= cond & (X < xi)
    return inside


def feature_mask(dem, f):
    lon, lat = dem.lon_axis(), dem.lat_axis()
    allp = [p for r in f["rings"] for p in r]
    xs = np.array([p[0] for p in allp])
    ys = np.array([p[1] for p in allp])
    j0 = int(np.searchsorted(lon, xs.min() - 1e-12, side="left"))
    j1 = int(np.searchsorted(lon, xs.max() + 1e-12, side="right")) - 1
    lat_asc = lat[::-1]
    r0 = int(np.searchsorted(lat_asc, ys.min() - 1e-12, side="left"))
    r1 = int(np.searchsorted(lat_asc, ys.max() + 1e-12, side="right")) - 1
    i0, i1 = dem.rows - 1 - r1, dem.rows - 1 - r0
    j0, j1 = max(j0, 0), min(j1, dem.cols - 1)
    i0, i1 = max(i0, 0), min(i1, dem.rows - 1)
    if j1 < j0 or i1 < i0:
        return None
    m = np.zeros((i1 - i0 + 1, j1 - j0 + 1), bool)
    for ring in f["rings"]:
        m ^= _ring_mask(lon, lat, ring, i0, i1, j0, j1)
    return (i0, i1, j0, j1), m


def rasterize(terrain, features, assumed_height_m, level_height_m):
    """Returns dict: surface (float32, absolute m), building (bool), height_agl (float32, 0 outside), source (uint8 per cell: 0 none, 1 height,
    2 levels, 3 assumed), stats."""
    tdata = terrain.data.astype(np.float64)
    top_out = np.full(tdata.shape, np.nan)
    src_out = np.zeros(tdata.shape, np.uint8)
    top_part = np.full(tdata.shape, np.nan)
    src_part = np.zeros(tdata.shape, np.uint8)
    counts = {"outline": {"height": 0, "levels": 0, "assumed": 0, "skipped": 0, "empty": 0}, "part": {"height": 0, "levels": 0, "no_height_ignored": 0, "empty": 0}}
    SRC = {"height": 1, "levels": 2, "assumed": 3}
    for f in features:
        tags = f["tags"]
        is_part = "building:part" in tags and "building" not in tags
        if not is_part and tags.get("building", "yes") in SKIP_BUILDING:
            counts["outline"]["skipped"] += 1
            continue
        h, src = feature_height(tags, level_height_m)
        kind = "part" if is_part else "outline"
        if h is None:
            if is_part:
                counts["part"]["no_height_ignored"] += 1
                continue
            h, src = assumed_height_m, "assumed"
        fm = feature_mask(terrain, f)
        if fm is None or not fm[1].any():
            counts[kind]["empty"] += 1
            continue
        (i0, i1, j0, j1), m = fm
        base = float(tdata[i0:i1 + 1, j0:j1 + 1][m].mean())
        top = base + h
        sl = (slice(i0, i1 + 1), slice(j0, j1 + 1))
        tgt, tsrc = (top_part, src_part) if is_part else (top_out, src_out)
        cur = tgt[sl]
        new = np.where(m, np.where(np.isnan(cur), top, np.maximum(cur, top)), cur)
        csrc = tsrc[sl]
        tsrc[sl] = np.where(m & (np.isnan(cur) | (top >= cur)), SRC[src], csrc)
        tgt[sl] = new
        counts[kind][src] += 1
    use_part = ~np.isnan(top_part)
    top = np.where(use_part, top_part, top_out)
    src = np.where(use_part, src_part, src_out)
    building = ~np.isnan(top)
    surface = np.where(building, np.maximum(tdata, np.where(building, top, tdata)), tdata)
    hag = np.where(building, surface - tdata, 0.0)
    return {"surface": surface.astype(np.float32), "building": building, "height_agl": hag.astype(np.float32), "source": src, "counts": counts}


def coverage_stats(r, cell_area_m2):
    src, b = r["source"], r["building"]
    n = int(b.sum())
    shares = {k: round(float((src == v).sum()) / max(n, 1), 4) for k, v in (("height_tag", 1), ("levels_tag", 2), ("assumed", 3))}
    hag = r["height_agl"][b]
    c = r["counts"]
    nf = c["outline"]["height"] + c["outline"]["levels"] + c["outline"]["assumed"]
    return {"footprints_rasterized": nf,
            "footprints_by_source": {"height_tag": c["outline"]["height"], "levels_tag": c["outline"]["levels"], "assumed": c["outline"]["assumed"]},
            "footprint_share_real_height": round((c["outline"]["height"] + c["outline"]["levels"]) / max(nf, 1), 4),
            "footprint_share_assumed": round(c["outline"]["assumed"] / max(nf, 1), 4),
            "counts_detail": c, "building_cells": n, "building_area_m2": round(n * cell_area_m2),
            "area_share_by_source": shares, "area_share_real_height": round(shares["height_tag"] + shares["levels_tag"], 4),
            "height_agl_m": {"min": round(float(hag.min()), 1), "median": round(float(np.median(hag)), 1), "p90": round(float(np.percentile(hag, 90)), 1),
                             "max": round(float(hag.max()), 1)} if n else None}


def cmd_bake(a):
    terrain = fobhgt.read(a.terrain)
    with gzip.open(a.buildings, "rb") as f:
        bd = json.loads(f.read())
    r = rasterize(terrain, bd["features"], a.assumed_height_m, a.level_height_m)
    m_lat = 111132.0
    m_lon = 111320.0 * math.cos(math.radians((terrain.north + terrain.south) / 2.0))
    cell_e, cell_n = terrain.dlon * m_lon, terrain.dlat * m_lat
    stats = coverage_stats(r, cell_e * cell_n)
    surf = fobhgt.Dem(terrain.west, terrain.south, terrain.east, terrain.north, r["surface"])
    size = fobhgt.write(a.out, surf)
    side = {}
    tside = Path(a.terrain + ".source.json")
    if tside.exists():
        side = json.loads(tside.read_text())
    attrib = list(side.get("attribution", [])) + [{"collapsible": True, "html": "<span>%s</span>" % OSM_ATTRIBUTION}]
    sidecar = {
        "source": "Cesium World Terrain (Cesium ion asset 1, quantized-mesh) with OpenStreetMap building heights (max of terrain and building top)",
        "vertical_datum": "WGS84 ellipsoidal metres: terrain as downloaded; building top = terrain at the footprint (mean) + OSM height above ground",
        "level": side.get("level"), "tiles": side.get("tiles"), "attribution": attrib,
        "note": "Derived raster only. Terrain tiles and OSM data are not kept beyond the compact footprint file. Show the attribution wherever this surface or the floor is shown. "
                "ILLUSTRATIVE: heights of buildings without a height or levels tag are assumed (%.1f m)." % a.assumed_height_m,
        "osm": {"endpoint": bd.get("endpoint"), "fetched_utc": bd.get("fetched_utc"), "osm_base": bd.get("osm_base"), "features_in_file": len(bd["features"]),
                "buildings_file": Path(a.buildings).name, "buildings_file_sha256": hashlib.sha256(Path(a.buildings).read_bytes()).hexdigest()},
        "assumptions": {"assumed_height_m": a.assumed_height_m, "level_height_m": a.level_height_m,
                        "skipped_building_values": sorted(SKIP_BUILDING), "min_height_ignored": True},
        "terrain_raster": Path(a.terrain).name, "terrain_raster_sha256": hashlib.sha256(Path(a.terrain).read_bytes()).hexdigest(),
        "coverage": stats, "grid": {"columns": terrain.cols, "rows": terrain.rows, "cell_m_east": round(cell_e, 3), "cell_m_north": round(cell_n, 3), "bytes": size},
        "sha256": hashlib.sha256(Path(a.out).read_bytes()).hexdigest(),
    }
    Path(a.out + ".source.json").write_text(json.dumps(sidecar, indent=1, sort_keys=True) + "\n")
    print(json.dumps(stats, indent=1))
    print("wrote %s (%d bytes, %d x %d, cell %.2f x %.2f m)" % (a.out, size, terrain.cols, terrain.rows, cell_e, cell_n))
    return 0


def main(argv=None):
    p = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    sub = p.add_subparsers(dest="cmd", required=True)
    f = sub.add_parser("fetch")
    for k in ("west", "south", "east", "north"):
        f.add_argument("--" + k, type=float, required=True)
    f.add_argument("--out", required=True)
    f.add_argument("--endpoint", action="append")
    f.set_defaults(fn=cmd_fetch)
    fs = sub.add_parser("fetch-streets")
    for k in ("west", "south", "east", "north"):
        fs.add_argument("--" + k, type=float, required=True)
    fs.add_argument("--out", required=True)
    fs.add_argument("--endpoint", action="append")
    fs.set_defaults(fn=cmd_fetch_streets)
    b = sub.add_parser("bake")
    b.add_argument("--terrain", required=True)
    b.add_argument("--buildings", required=True)
    b.add_argument("--out", required=True)
    b.add_argument("--assumed-height-m", type=float, default=18.0)
    b.add_argument("--level-height-m", type=float, default=3.3)
    b.set_defaults(fn=cmd_bake)
    a = p.parse_args(argv)
    return a.fn(a)


if __name__ == "__main__":
    sys.exit(main())
