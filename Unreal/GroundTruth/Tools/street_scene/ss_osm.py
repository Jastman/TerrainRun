"""OpenStreetMap input for the street scene: one Overpass query, cached gzipped next to the outputs, parsed into ENU features.

Data (c) OpenStreetMap contributors, ODbL 1.0. The cache keeps the attribution string and the Overpass timestamp so later runs
(--offline) reproduce the same scene without the network.
"""
import gzip
import hashlib
import json
import math
import os
import time
import urllib.parse
import urllib.request

import numpy as np

OVERPASS_URL = "https://overpass-api.de/api/interpreter"
USER_AGENT = "terrainrun-osm-tool/1.0"
ATTRIBUTION = "© OpenStreetMap contributors (ODbL 1.0)"
CACHE_NAME = "osm_overpass.json.gz"


def overpass_query(s, w, n, e):
    bb = "%.5f,%.5f,%.5f,%.5f" % (s, w, n, e)
    return ("[out:json][timeout:120];\n(\n"
            "  way[\"highway\"](%(b)s);\n"
            "  way[\"area:highway\"](%(b)s);\n"
            "  way[\"landuse\"](%(b)s);\n"
            "  way[\"leisure\"](%(b)s);\n"
            "  way[\"natural\"](%(b)s);\n"
            "  way[\"place\"](%(b)s);\n"
            "  way[\"man_made\"](%(b)s);\n"
            "  way[\"amenity\"=\"parking\"](%(b)s);\n"
            "  way[\"bridge\"](%(b)s);\n"
            "  way[\"railway\"](%(b)s);\n"
            "  relation[\"landuse\"](%(b)s);\n"
            "  relation[\"leisure\"](%(b)s);\n"
            "  relation[\"place\"](%(b)s);\n"
            "  relation[\"area:highway\"](%(b)s);\n"
            "  relation[\"highway\"=\"pedestrian\"](%(b)s);\n"
            "  relation[\"amenity\"=\"parking\"](%(b)s);\n"
            "  relation[\"man_made\"=\"pier\"](%(b)s);\n"
            "  relation[\"natural\"](%(b)s);\n"
            "  node[\"natural\"=\"tree\"](%(b)s);\n"
            "  node[\"highway\"](%(b)s);\n"
            "  node[\"crossing\"](%(b)s);\n"
            ");\nout body geom;\n") % {"b": bb}


def load_or_fetch(cache_path, bbox_lat_lon, offline):
    """Returns the cached document {attribution, fetched_utc, query, osm3s, elements}. Downloads once when the cache is missing."""
    if os.path.isfile(cache_path):
        with gzip.open(cache_path, "rt", encoding="utf-8") as fh:
            cached = json.load(fh)
        if [round(float(v), 4) for v in cached.get("bbox_s_w_n_e", bbox_lat_lon)] == [round(float(v), 4) for v in bbox_lat_lon]:
            return cached
        print("OSM cache %s is for another box %r; fetching %r" % (cache_path, cached.get("bbox_s_w_n_e"), list(bbox_lat_lon)), flush=True)
    if offline:
        raise SystemExit("--offline: no OSM cache at %s (run once without --offline)" % cache_path)
    s, w, n, e = bbox_lat_lon
    q = overpass_query(s, w, n, e)
    body = urllib.parse.urlencode({"data": q}).encode()
    req = urllib.request.Request(OVERPASS_URL, data=body, headers={"User-Agent": USER_AGENT})
    print("downloading OSM from Overpass ...", flush=True)
    with urllib.request.urlopen(req, timeout=180) as resp:
        raw = json.loads(resp.read().decode("utf-8"))
    doc = {"attribution": ATTRIBUTION, "source": OVERPASS_URL, "fetched_utc": time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime()),
           "bbox_s_w_n_e": [s, w, n, e], "query": q, "osm3s": raw.get("osm3s", {}), "elements": raw.get("elements", [])}
    os.makedirs(os.path.dirname(cache_path), exist_ok=True)
    with gzip.open(cache_path, "wt", encoding="utf-8") as fh:
        json.dump(doc, fh, separators=(",", ":"), sort_keys=True)
    print("cached %d elements -> %s" % (len(doc["elements"]), cache_path), flush=True)
    return doc


def file_sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as fh:
        for chunk in iter(lambda: fh.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


class Osm:
    """Parsed OSM in ENU metres. ways: dict id -> {tags, nodes, xy (N,2)}; nodes: dict id -> {tags, xy}; areas: list of
    {tags, outers: [ring xy], inners: [ring xy], id}."""

    def __init__(self, doc, frame, h_ref):
        self.ways, self.nodes, self.areas = {}, {}, []
        self.node_xy = {}
        to_xy = lambda lat, lon: frame.llh_to_enu(np.asarray(lat), np.asarray(lon), np.full(np.shape(lat), h_ref))
        rels = []
        for el in doc["elements"]:
            t = el["type"]
            if t == "node":
                e, n, _ = to_xy(el["lat"], el["lon"])
                self.nodes[el["id"]] = {"id": el["id"], "tags": el.get("tags", {}), "xy": (float(e), float(n))}
            elif t == "way" and "geometry" in el:
                g = el["geometry"]
                lat = np.array([p["lat"] if p else np.nan for p in g])
                lon = np.array([p["lon"] if p else np.nan for p in g])
                e, n, _ = to_xy(lat, lon)
                xy = np.stack([e, n], 1)
                self.ways[el["id"]] = {"id": el["id"], "tags": el.get("tags", {}), "nodes": el.get("nodes", []), "xy": xy}
                for nid, p in zip(el.get("nodes", []), xy):
                    if np.isfinite(p[0]):
                        self.node_xy[nid] = (float(p[0]), float(p[1]))
            elif t == "relation":
                rels.append(el)
        # closed ways with area tags become areas
        for w in self.ways.values():
            if len(w["nodes"]) >= 4 and w["nodes"][0] == w["nodes"][-1] and np.all(np.isfinite(w["xy"])):
                self.areas.append({"id": "w%d" % w["id"], "tags": w["tags"], "outers": [w["xy"]], "inners": [], "way": w})
        for r in rels:
            tags = r.get("tags", {})
            if tags.get("type") not in ("multipolygon", None):
                continue
            outers, inners = [], []
            for role, lst in (("outer", outers), ("inner", inners)):
                segs = []
                for m in r.get("members", []):
                    if m.get("type") != "way" or m.get("role", "outer") != role or "geometry" not in m:
                        continue
                    g = m["geometry"]
                    lat = np.array([p["lat"] for p in g if p])
                    lon = np.array([p["lon"] for p in g if p])
                    if len(lat) < 2:
                        continue
                    e, n, _ = to_xy(lat, lon)
                    segs.append(np.stack([e, n], 1))
                lst.extend(join_rings(segs))
            if outers:
                self.areas.append({"id": "r%d" % r["id"], "tags": tags, "outers": outers, "inners": inners, "way": None})
        # node -> ways index (for intersections)
        self.node_ways = {}
        for w in self.ways.values():
            for nid in set(w["nodes"]):
                self.node_ways.setdefault(nid, []).append(w["id"])


def join_rings(segs, tol=0.05):
    """Join open way pieces end to end into closed rings (simple greedy assembler)."""
    segs = [s for s in segs if len(s) >= 2]
    rings = []
    while segs:
        cur = segs.pop(0)
        changed = True
        while changed and np.hypot(*(cur[0] - cur[-1])) > tol:
            changed = False
            for i, s in enumerate(segs):
                if np.hypot(*(cur[-1] - s[0])) <= tol:
                    cur = np.vstack([cur, s[1:]])
                elif np.hypot(*(cur[-1] - s[-1])) <= tol:
                    cur = np.vstack([cur, s[::-1][1:]])
                elif np.hypot(*(cur[0] - s[-1])) <= tol:
                    cur = np.vstack([s, cur[1:]])
                elif np.hypot(*(cur[0] - s[0])) <= tol:
                    cur = np.vstack([s[::-1], cur[1:]])
                else:
                    continue
                segs.pop(i)
                changed = True
                break
        if len(cur) >= 4:
            rings.append(cur)
    return rings


def is_elevated_or_buried(tags):
    """True for things NOT at street level: bridges (the Manhattan Bridge deck and approaches, the FDR viaduct), tunnels, layer != 0."""
    if tags.get("bridge", "no") not in ("no", "") or tags.get("tunnel", "no") not in ("no", "") or tags.get("covered") == "yes":
        return True
    try:
        if int(float(tags.get("layer", "0"))) != 0:
            return True
    except ValueError:
        pass
    if tags.get("location") in ("underground", "overhead", "roof", "rooftop"):
        return True
    return False


def parse_float(v, default=None):
    if v is None:
        return default
    s = str(v).strip().lower().replace(",", ".")
    for unit, k in ((" m", 1.0), ("m", 1.0), (" ft", 0.3048), ("ft", 0.3048), ("'", 0.3048), (" cm", 0.01), ("cm", 0.01)):
        if s.endswith(unit):
            try:
                return float(s[: -len(unit)].strip()) * k
            except ValueError:
                return default
    try:
        return float(s.split(";")[0])
    except ValueError:
        return default
