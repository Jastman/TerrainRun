#!/usr/bin/env python3
"""Bake a per-mission Sentinel-2 basemap image for the HUD minimap and the Debrief map (2026-11-12).

Fetches Sentinel-2 imagery (Cesium ion asset 3954) ONCE, resamples it onto the mission's ENU frame (north up, east right) and writes
  Content/GroundTruthData/UI/Maps/<mission_id>.png   the picture
  Content/GroundTruthData/UI/Maps/<mission_id>.json  its exact ENU bounds and the ion attribution text
The game draws it under the coverage tiers; with no image the maps keep the vector-only look.

Dry-run by default (prints the box, fetches nothing). --apply fetches.
Token: env CESIUM_ION_TOKEN, else ~/.config/groundtruth/cesium_ion_token, read at run time only (download_cwt.get_token). It and the
ion access token are never printed, logged or written; error text is scrubbed. Nothing is uploaded.
"""

import argparse
import io
import json
import math
import re
import sys
import xml.etree.ElementTree as ET
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))

import numpy as np  # noqa: E402

from download_cwt import DownloadError, _gunzip, _scrub, _urlopen_fetch, get_token  # noqa: E402
from rfloor import geo  # noqa: E402

PROJECT = HERE.parent.parent
ASSET_ID = 3954
ENDPOINT = "https://api.cesium.com/v1/assets/%d/endpoint" % ASSET_ID
MAX_TILES = 120


def mission_origin(missions_path, mission_id):
    data = json.loads(Path(missions_path).read_text())
    for m in data.get("missions", []):
        if m.get("mission_id") == mission_id:
            o = m["origin"]
            return float(o["lat"]), float(o["lon"]), float(o.get("height_m", 0.0))
    raise DownloadError("mission %r not in %s" % (mission_id, missions_path))


def enu_grid_llh(frame, half_m, px):
    """Lat/lon of every output pixel centre. Row 0 = north edge."""
    step = 2.0 * half_m / px
    e = -half_m + (np.arange(px) + 0.5) * step
    n = half_m - (np.arange(px) + 0.5) * step
    E, N = np.meshgrid(e, n)
    la, lo, _ = frame.enu_to_llh(E, N, np.zeros_like(E))
    return la, lo


def tile_coords(profile, lat, lon, z):
    """Continuous tile coordinates (x, y_from_top) at level z, plus the tile-row count."""
    if profile == "mercator":
        n = 2 ** z
        x = (lon + 180.0) / 360.0 * n
        la = np.radians(lat)
        y = (1.0 - np.log(np.tan(la) + 1.0 / np.cos(la)) / math.pi) / 2.0 * n
        return x, y, n
    cols, rows = 2 ** (z + 1), 2 ** z   # global-geodetic: two tiles at level 0
    return (lon + 180.0) / 360.0 * cols, (90.0 - lat) / 180.0 * rows, rows


def parse_tilemap(xml_bytes):
    root = ET.fromstring(xml_bytes)
    def find(tag):
        for el in root.iter():
            if el.tag.split("}")[-1] == tag:
                return el
        return None
    srs = (find("SRS").text or "").upper() if find("SRS") is not None else ""
    fmt = find("TileFormat")
    sets = find("TileSets")
    prof = (sets.get("profile", "") if sets is not None else "").lower()
    profile = "geodetic" if ("geodetic" in prof or "4326" in srs) else "mercator"
    hrefs = [ts.get("href") for ts in sets] if sets is not None else []
    return {"profile": profile, "ext": fmt.get("extension", "jpg") if fmt is not None else "jpg",
            "size": int(fmt.get("width", 256)) if fmt is not None else 256, "levels": hrefs}


def run_apply(args, fetch=_urlopen_fetch, log=print):
    from PIL import Image

    lat0, lon0, h0 = mission_origin(args.missions, args.mission)
    frame = geo.EnuFrame(lat0, lon0, h0)
    lat, lon = enu_grid_llh(frame, args.half_m, args.px)
    token = get_token(args.token_file)
    secrets = [token]
    try:
        total, limit = 0, args.max_mb * 1024 * 1024
        raw = fetch(ENDPOINT, {"Authorization": "Bearer " + token})
        ep = json.loads(_gunzip(raw))
        if ep.get("type") != "IMAGERY":
            raise DownloadError("ion asset %d is %r, not IMAGERY" % (ASSET_ID, ep.get("type")))
        base, access = ep["url"], ep["accessToken"]
        secrets.append(access)
        base = base if base.endswith("/") else base + "/"
        auth = {"Authorization": "Bearer " + access}
        tm = parse_tilemap(_gunzip(fetch(base + "tilemapresource.xml", auth)))
        max_level = len(tm["levels"]) - 1
        z = max_level if args.level is None else min(args.level, max_level)
        z = min(z, 16)
        x, y, rows = tile_coords(tm["profile"], lat, lon, z)
        x0, x1 = int(np.floor(x.min() - 0.5 / tm["size"])), int(np.floor(x.max() + 0.5 / tm["size"]))
        y0, y1 = int(np.floor(y.min() - 0.5 / tm["size"])), int(np.floor(y.max() + 0.5 / tm["size"]))
        count = (x1 - x0 + 1) * (y1 - y0 + 1)
        log("profile %s, level %d of %d, %d tiles" % (tm["profile"], z, max_level, count))
        if count > MAX_TILES:
            raise DownloadError("%d tiles is over the %d cap; pass a coarser --level" % (count, MAX_TILES))
        S = tm["size"]
        mosaic = np.zeros(((y1 - y0 + 1) * S, (x1 - x0 + 1) * S, 3), np.float32)
        level_href = tm["levels"][z]
        for ty in range(y0, y1 + 1):
            for tx in range(x0, x1 + 1):
                tms_y = rows - 1 - ty
                body = fetch("%s%s/%d/%d.%s" % (base, level_href, tx, tms_y, tm["ext"]), auth)
                total += len(body)
                if total > limit:
                    raise DownloadError("download passed --max-mb %d" % args.max_mb)
                img = Image.open(io.BytesIO(body)).convert("RGB").resize((S, S))
                mosaic[(ty - y0) * S:(ty - y0 + 1) * S, (tx - x0) * S:(tx - x0 + 1) * S] = np.asarray(img, np.float32)
        # Bilinear sample at each output pixel centre.
        gx = (x - x0) * S - 0.5
        gy = (y - y0) * S - 0.5
        ix = np.clip(np.floor(gx).astype(int), 0, mosaic.shape[1] - 2)
        iy = np.clip(np.floor(gy).astype(int), 0, mosaic.shape[0] - 2)
        fx = np.clip(gx - ix, 0.0, 1.0)[..., None]
        fy = np.clip(gy - iy, 0.0, 1.0)[..., None]
        top = mosaic[iy, ix] * (1 - fx) + mosaic[iy, ix + 1] * fx
        bot = mosaic[iy + 1, ix] * (1 - fx) + mosaic[iy + 1, ix + 1] * fx
        out = np.clip(top * (1 - fy) + bot * fy, 0, 255).astype(np.uint8)

        attributions = []
        for a in ep.get("attributions", []):
            text = re.sub(r"<[^>]+>", " ", a.get("html", ""))
            text = re.sub(r"\s+", " ", text).strip()
            if text:
                attributions.append(_scrub(text, secrets))
        out_dir = Path(args.out_dir)
        out_dir.mkdir(parents=True, exist_ok=True)
        png = out_dir / (args.mission + ".png")
        Image.fromarray(out, "RGB").save(png, optimize=True)
        meta = {
            "schema": "groundtruth.basemap/1",
            "mission_id": args.mission,
            "source": "Sentinel-2 via Cesium ion asset %d (baked once, offline)" % ASSET_ID,
            "frame_origin": {"lat": lat0, "lon": lon0, "height_m": h0},
            "min_e": -args.half_m, "max_e": args.half_m, "min_n": -args.half_m, "max_n": args.half_m,
            "px": args.px, "tile_level": z, "profile": tm["profile"],
            # Footer credit (the ion credit verbatim, then the source) and a short on-map tag; the UI shows both while the image is drawn.
            "attribution": "Imagery: " + " ".join(attributions) + " Via Cesium ion.",
            "map_credit": "Sentinel-2 cloudless by EOX \u00b7 Copernicus data 2021 \u00b7 Cesium ion",
            "ion_attributions": attributions,
        }
        (out_dir / (args.mission + ".json")).write_text(json.dumps(meta, indent=1) + "\n")
        log("wrote %s (%d px, %.1f MB fetched) and its .json" % (png.name, args.px, total / 1048576.0))
        return 0
    except DownloadError as exc:
        raise DownloadError(_scrub(str(exc), secrets)) from None
    except Exception as exc:  # noqa: BLE001  scrub anything that might carry a token
        raise DownloadError(_scrub("%s: %s" % (type(exc).__name__, exc), secrets)) from None


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--mission", default="vr_petrel_kauai_waimea")
    ap.add_argument("--missions", default=str(PROJECT / "Config" / "missions.json"))
    ap.add_argument("--half-m", type=float, default=1000.0, help="half side of the ENU square (m)")
    ap.add_argument("--px", type=int, default=1024)
    ap.add_argument("--level", type=int, default=None, help="tile level (default: the deepest the asset offers, max 16)")
    ap.add_argument("--max-mb", type=int, default=20)
    ap.add_argument("--token-file", default=None)
    ap.add_argument("--out-dir", default=str(PROJECT / "Content" / "GroundTruthData" / "UI" / "Maps"))
    ap.add_argument("--apply", action="store_true", help="fetch and write (default: dry run)")
    args = ap.parse_args(argv)
    lat0, lon0, _ = mission_origin(args.missions, args.mission)
    print("mission %s origin %.6f, %.6f; ENU box +-%.0f m; %d px (%.2f m/px); out %s"
          % (args.mission, lat0, lon0, args.half_m, args.px, 2 * args.half_m / args.px, args.out_dir))
    if not args.apply:
        print("dry run: pass --apply to fetch ion asset %d" % ASSET_ID)
        return 0
    try:
        return run_apply(args)
    except DownloadError as exc:
        print("error: %s" % exc, file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main())
