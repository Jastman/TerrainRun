#!/usr/bin/env python3
"""Download Cesium World Terrain (Cesium ion asset 1) for ONE mission box and bake it to a FOBHGT1 grid.

DRY RUN BY DEFAULT. Without --apply this script reads no token, opens no network connection and writes nothing: it
prints the box, the tile level, the tile count and an ESTIMATE of the download size. The estimate is an assumption
(tiles of 10 to 100 kB gzip-compressed), not a measurement; the real size is known only while downloading, so --apply
also enforces a hard cap (--max-mb) and aborts if the running total exceeds it.

  dry run : python3 download_cwt.py --center-lat 37.74 --center-lon -119.59 --size-m 10000 --cell-m 25 --out dem/valley.fobhgt
  download: the same line plus --apply        (only when the orchestrator says so; locations are not chosen yet)

Token (--apply only): environment variable CESIUM_ION_TOKEN, else the file named by --token-file (default
~/.config/groundtruth/cesium_ion_token, the authoring token saved outside the repo). It is read at run time, sent only
as an HTTP Authorization header to Cesium, and never printed, logged or written to any file (error text is scrubbed).

Output: <out> (FOBHGT1, WGS84 ELLIPSOIDAL metres, node registered, row 0 = north) and <out>.source.json (asset id, level,
tile count, bytes, attribution text from the ion endpoint, sha256). The attribution must be shown wherever the
derived floor or terrain is shown (WS12). Quantized-mesh heights are the same data Cesium for Unreal renders at that
level; the rendered level can still differ (screen-space-error), so spot-check at about 5 points (WS4).
"""
import argparse
import gzip
import hashlib
import json
import math
import os
import sys
import urllib.error
import urllib.request
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))

import numpy as np  # noqa: E402

from rfloor import fobhgt, geo, quantized_mesh as qm  # noqa: E402

ION_ENDPOINT = "https://api.cesium.com/v1/assets/1/endpoint"
ASSET_ID = 1
DEFAULT_TOKEN_FILE = "~/.config/groundtruth/cesium_ion_token"
EST_KB_PER_TILE = (10.0, 100.0)          # ASSUMPTION, unverified
ACCEPT = "application/vnd.quantized-mesh,application/octet-stream;q=0.9"


class DownloadError(RuntimeError):
    pass


def get_token(token_file=None, environ=None):
    """Read the token at run time. Returns the string; never log it."""
    environ = os.environ if environ is None else environ
    tok = environ.get("CESIUM_ION_TOKEN", "").strip()
    if tok:
        return tok
    path = Path(os.path.expanduser(token_file or DEFAULT_TOKEN_FILE))
    try:
        tok = path.read_text().strip()
    except OSError as exc:
        raise DownloadError("No token: set CESIUM_ION_TOKEN or provide a readable --token-file") from exc
    if not tok:
        raise DownloadError("The token file is empty")
    return tok


def plan(center_lat, center_lon, size_m, cell_m, margin_m=None, level=None, samples_per_tile=128.0):
    """Pure computation (no token, no network): bounding box, level, tiles, output grid, estimate."""
    frame = geo.EnuFrame(center_lat, center_lon, 0.0)
    m_lon, m_lat = frame.metres_per_degree()
    margin = max(5.0 * cell_m, 0.02 * size_m) if margin_m is None else float(margin_m)
    half = size_m / 2.0 + margin
    south, north = center_lat - half / m_lat, center_lat + half / m_lat
    lat_eq = south if abs(south) < abs(north) else north
    m_lon_eq = geo.EnuFrame(lat_eq, center_lon, 0.0).metres_per_degree()[0]
    west, east = center_lon - half / m_lon_eq, center_lon + half / m_lon_eq
    # grid wide enough for the widest edge; node count from the requested cell
    cols = int(math.ceil((east - west) * m_lon_eq / cell_m)) + 1
    rows = int(math.ceil((north - south) * m_lat / cell_m)) + 1
    z = qm.auto_level(cell_m, samples_per_tile) if level is None else int(level)
    x0, x1, y0, y1 = qm.tiles_for_bbox(z, west, south, east, north)
    n_tiles = (x1 - x0 + 1) * (y1 - y0 + 1)
    return {
        "bbox": {"west": west, "south": south, "east": east, "north": north},
        "margin_m": margin, "level": z, "level_is_automatic": level is None,
        "tile_range": {"x": [x0, x1], "y": [y0, y1]}, "tile_count": n_tiles,
        "output_grid": {"columns": cols, "rows": rows, "bytes": 48 + cols * rows * 4},
        "estimated_download_mb": [round(n_tiles * EST_KB_PER_TILE[0] / 1024.0, 2),
                                  round(n_tiles * EST_KB_PER_TILE[1] / 1024.0, 2)],
        "estimate_note": "ASSUMPTION (10 to 100 kB per tile), not measured; --max-mb is the enforced cap",
    }


def _urlopen_fetch(url, headers):
    req = urllib.request.Request(url, headers=headers)
    with urllib.request.urlopen(req, timeout=60) as resp:
        return resp.read()


def _gunzip(raw):
    """Bodies may arrive gzip-compressed (urllib does not decompress). Detect by the gzip magic bytes."""
    return gzip.decompress(raw) if raw[:2] == b"\x1f\x8b" else raw


def _scrub(text, secrets):
    for s in secrets:
        if s:
            text = text.replace(s, "***")
    return text


def run_apply(p, out_path, token, max_mb, fetch=_urlopen_fetch, log=print):
    """Download the planned tiles through `fetch(url, headers) -> bytes` and bake the FOBHGT1 grid."""
    secrets = [token]
    try:
        total = 0
        limit = max_mb * 1024 * 1024
        raw = fetch(ION_ENDPOINT, {"Authorization": "Bearer " + token})
        total += len(raw)
        ep = json.loads(_gunzip(raw))
        base, access = ep["url"].rstrip("/"), ep["accessToken"]
        secrets.append(access)
        auth = {"Authorization": "Bearer " + access, "Accept": ACCEPT}
        raw = fetch(base + "/layer.json", {"Authorization": "Bearer " + access})
        total += len(raw)
        layer = json.loads(_gunzip(raw))
        if layer.get("projection", "EPSG:4326") != "EPSG:4326" or layer.get("scheme", "tms") != "tms":
            raise DownloadError("Unsupported terrain layer (projection %r, scheme %r); expected EPSG:4326 and tms"
                                % (layer.get("projection"), layer.get("scheme")))
        max_zoom = int(layer.get("maxzoom", p["level"]))
        if p["level"] > max_zoom:
            raise DownloadError("Level %d is deeper than this terrain's maxzoom %d; use --level %d or a coarser cell"
                                % (p["level"], max_zoom, max_zoom))
        template = layer["tiles"][0]
        version = layer.get("version", "1.0.0")
        avail = layer.get("available")           # optional per-level ranges [{startX,endX,startY,endY}, ...]
        x0a, x1a = p["tile_range"]["x"]
        y0a, y1a = p["tile_range"]["y"]
        if avail and p["level"] < len(avail):
            ranges = avail[p["level"]]
            missing = [(x, y) for y in range(y0a, y1a + 1) for x in range(x0a, x1a + 1)
                       if not any(r["startX"] <= x <= r["endX"] and r["startY"] <= y <= r["endY"] for r in ranges)]
            if missing:
                raise DownloadError("%d of %d planned tiles are not listed as available at level %d in layer.json"
                                    % (len(missing), p["tile_count"], p["level"]))
        est_hi = p["estimated_download_mb"][1]
        log("plan: level %d, %d tiles, estimated %s MB (assumption), cap %.1f MB"
            % (p["level"], p["tile_count"], p["estimated_download_mb"], max_mb))
        if est_hi > max_mb:
            raise DownloadError("Estimated size up to %.1f MB exceeds --max-mb %.1f; raise the cap or shrink the box"
                                % (est_hi, max_mb))
        g = p["output_grid"]
        b = p["bbox"]
        raster = np.full((g["rows"], g["columns"]), np.nan, dtype=np.float64)
        x0, x1 = p["tile_range"]["x"]
        y0, y1 = p["tile_range"]["y"]
        for y in range(y0, y1 + 1):
            for x in range(x0, x1 + 1):
                rel = template.replace("{z}", str(p["level"])).replace("{x}", str(x)).replace("{y}", str(y)) \
                              .replace("{version}", str(version))
                raw = fetch(base + "/" + rel, auth)
                total += len(raw)                  # bytes actually received (compressed), counted against the cap
                if total > limit:
                    raise DownloadError("Downloaded more than --max-mb %.1f MB; aborting" % max_mb)
                raw = _gunzip(raw)
                u, v, hh, tris, _, _ = qm.decode(raw)
                lon, lat, hh = qm.tile_vertices_lonlat(p["level"], x, y, u.astype(float), v.astype(float), hh)
                qm.rasterize(raster, b["west"], b["south"], b["east"], b["north"], lon, lat, hh, tris)
        missing = int(np.isnan(raster).sum())
        if missing:
            raise DownloadError("%d grid cells were not covered by any tile; the level may not exist everywhere in the "
                                "box (check layer.json availability) or the box straddles missing tiles" % missing)
        dem = fobhgt.Dem(b["west"], b["south"], b["east"], b["north"], raster.astype(np.float32))
        fobhgt.write(out_path, dem)
        sha = hashlib.sha256(Path(out_path).read_bytes()).hexdigest()
        src = {
            "source": "Cesium World Terrain (Cesium ion asset %d), quantized-mesh" % ASSET_ID,
            "vertical_datum": "WGS84 ellipsoidal metres (quantized-mesh heights)",
            "level": p["level"], "tiles": p["tile_count"], "downloaded_bytes": total,
            "bbox": b, "grid": g, "sha256": sha,
            "attribution": ep.get("attributions", []),
            "note": "Derived raster only; tiles are not kept. Show the attribution wherever this terrain or the floor is shown.",
        }
        Path(str(out_path) + ".source.json").write_text(json.dumps(src, indent=1, sort_keys=True) + "\n")
        log("wrote %s (%d bytes downloaded)" % (out_path, total))
        return src
    except (urllib.error.URLError, KeyError, ValueError, OSError, EOFError) as exc:
        raise DownloadError(_scrub("%s: %s" % (type(exc).__name__, exc), secrets)) from None


def main(argv=None, fetch=_urlopen_fetch, environ=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--center-lat", type=float, required=True)
    ap.add_argument("--center-lon", type=float, required=True)
    ap.add_argument("--size-m", type=float, required=True)
    ap.add_argument("--cell-m", type=float, required=True)
    ap.add_argument("--margin-m", type=float)
    ap.add_argument("--level", type=int, help="quantized-mesh level (default chosen from the cell size)")
    ap.add_argument("--out", required=True, help="output .fobhgt path")
    ap.add_argument("--max-mb", type=float, default=50.0)
    ap.add_argument("--token-file")
    ap.add_argument("--apply", action="store_true", help="really download (needs the token); default is a dry run")
    a = ap.parse_args(argv)
    p = plan(a.center_lat, a.center_lon, a.size_m, a.cell_m, a.margin_m, a.level)
    print(json.dumps(p, indent=1))
    if not a.apply:
        print("DRY RUN: no token read, no network, nothing written. Add --apply to download.")
        return 0
    try:
        token = get_token(a.token_file, environ)
        run_apply(p, a.out, token, a.max_mb, fetch=fetch)
    except DownloadError as exc:
        print("ERROR: %s" % exc, file=sys.stderr)
        return 2
    return 0


if __name__ == "__main__":
    sys.exit(main())
