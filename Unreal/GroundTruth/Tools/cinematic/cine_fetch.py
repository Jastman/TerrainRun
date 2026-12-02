"""Fetch the terrain and imagery the Blender cinematics are built on (Jake's go, 2026-12-01: "Fetch 10 m + imagery").

  python cine_fetch.py                 dry run: prints what would be fetched
  python cine_fetch.py --apply [loc..] fetch (all locations, or the ones named), skipping files that already exist

Per location, into Saved/GroundTruth/Cinematic/data/<loc>/:
  core.fobhgt      Cesium World Terrain (ion asset 1), CORE_M square at CORE_CELL m   (download_cwt.py)
  wide.fobhgt      the same, WIDE_M square at WIDE_CELL m, for the far horizon
  core.png/json    Sentinel-2 (ion asset 3954) in the location's ENU frame             (bake_basemap.py)
  wide.png/json
And data/globe.png: a whole-Earth Sentinel-2 mosaic (equirectangular) for the globe shots.

Token: the radar_floor tools read it at run time (CESIUM_ION_TOKEN, else ~/.config/groundtruth/cesium_ion_token); it is never printed,
logged or written. Picture only: nothing here feeds flight, collision or the radar floor.
"""
import argparse
import io
import json
import math
import sys
import types
from pathlib import Path

import numpy as np

HERE = Path(__file__).resolve().parent
RF = HERE.parent / "radar_floor"
sys.path.insert(0, str(RF))
import bake_basemap  # noqa: E402
import download_cwt  # noqa: E402
from download_cwt import DownloadError, _gunzip, _scrub, _urlopen_fetch, get_token  # noqa: E402

REPO = HERE.parents[3]
DATA = REPO / "Saved" / "GroundTruth" / "Cinematic" / "data"

CORE_M, CORE_CELL = 16000.0, 10.0
WIDE_M, WIDE_CELL = 100000.0, 100.0

# name: (lat, lon, note). Mission locations use the mission origin (missions.json) so routes and gates line up.
LOCS = {
    "lauterbrunnen": (46.55542, 7.93138, "HALCYON mission; Jungfrau and Eiger in the box"),
    "waimea":        (22.04796, -159.69991, "PETREL mission, Kauai"),
    "napali":        (22.17000, -159.64000, "Na Pali coast, Kauai"),
    "matterhorn":    (45.97630, 7.65860, "Matterhorn, Zermatt"),
    "everest":       (27.98810, 86.92500, "Everest and Lhotse"),
    "fitzroy":       (-49.27140, -73.04310, "Fitz Roy, Patagonia"),
    "yosemite":      (37.74000, -119.58000, "Yosemite Valley, El Capitan to Half Dome"),
    "grandcanyon":   (36.10000, -112.11000, "Grand Canyon, Bright Angel"),
    "milford":       (-44.67692, 167.90908, "PETREL Milford Sound mission origin"),
    "aurland":       (60.94500, 7.23612, "PETREL Aurlandsfjord mission origin"),
    "zion":          (37.29746, -112.93242, "Zion canyon"),
}


def fetch_dem(name, lat, lon, size, cell, out, apply, max_mb):
    p = download_cwt.plan(lat, lon, size, cell)
    print(f"  {out.name}: level {p['level']}, {p['tile_count']} tiles, grid {p['output_grid']['columns']}x{p['output_grid']['rows']}, est {p['estimated_download_mb']} MB")
    if not apply or out.exists():
        return
    # Cesium World Terrain is not equally deep everywhere: step down a level where the deepest one is not available.
    level = p["level"]
    while True:
        try:
            download_cwt.run_apply(download_cwt.plan(lat, lon, size, cell, level=level), str(out), get_token(), max_mb)
            return
        except DownloadError as exc:
            if "not listed as available" not in str(exc) and "not covered" not in str(exc) or level <= 9:
                raise
            level -= 1
            print(f"  {out.name}: retrying at level {level}", flush=True)


def fetch_img(name, lat, lon, half, px, level, out_dir, stem, apply, max_mb):
    print(f"  {stem}.png: +-{half:.0f} m, {px} px ({2 * half / px:.1f} m/px), level {level}")
    if not apply or (out_dir / f"{stem}.png").exists():
        return
    # bake_basemap names its output after the mission and looks the origin up in missions.json; feed it this location instead.
    bake_basemap.mission_origin = lambda _p, _m: (lat, lon, 0.0)
    args = types.SimpleNamespace(mission=stem, missions="", half_m=half, px=px, level=level, max_mb=max_mb, token_file=None, out_dir=str(out_dir))
    bake_basemap.run_apply(args)


def fetch_globe(out, level, apply):
    """Whole-Earth Sentinel-2 mosaic, equirectangular, from the same ion imagery asset."""
    print(f"  globe.png: level {level}")
    if not apply or out.exists():
        return
    from PIL import Image
    token = get_token()
    secrets = [token]
    try:
        ep = json.loads(_gunzip(_urlopen_fetch(bake_basemap.ENDPOINT, {"Authorization": "Bearer " + token})))
        base, access = ep["url"], ep["accessToken"]
        secrets.append(access)
        base = base if base.endswith("/") else base + "/"
        auth = {"Authorization": "Bearer " + access}
        tm = bake_basemap.parse_tilemap(_gunzip(_urlopen_fetch(base + "tilemapresource.xml", auth)))
        S = tm["size"]
        if tm["profile"] != "geodetic":
            raise DownloadError("globe mosaic expects a geodetic tile profile, got %s" % tm["profile"])
        cols, rows = 2 ** (level + 1), 2 ** level
        img = Image.new("RGB", (cols * S, rows * S))
        total = 0
        for ty in range(rows):
            for tx in range(cols):
                body = _urlopen_fetch("%s%s/%d/%d.%s" % (base, tm["levels"][level], tx, rows - 1 - ty, tm["ext"]), auth)
                total += len(body)
                img.paste(Image.open(io.BytesIO(body)).convert("RGB").resize((S, S)), (tx * S, ty * S))
        img.save(out, optimize=True)
        attributions = [a.get("html", "") for a in ep.get("attributions", [])]
        (out.parent / "globe.json").write_text(json.dumps({"source": "Sentinel-2 via Cesium ion asset 3954", "level": level,
                                                            "px": [cols * S, rows * S], "bytes": total,
                                                            "attribution": [_scrub(a, secrets) for a in attributions]}, indent=1))
        print(f"  wrote globe.png ({cols * S}x{rows * S}, {total / 1048576:.1f} MB fetched)")
    except DownloadError as exc:
        raise DownloadError(_scrub(str(exc), secrets)) from None
    except Exception as exc:  # noqa: BLE001
        raise DownloadError(_scrub("%s: %s" % (type(exc).__name__, exc), secrets)) from None


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("locs", nargs="*")
    ap.add_argument("--apply", action="store_true")
    ap.add_argument("--globe-level", type=int, default=4)
    ap.add_argument("--no-globe", action="store_true")
    a = ap.parse_args()
    names = a.locs or list(LOCS)
    for n in names:
        lat, lon, note = LOCS[n]
        d = DATA / n
        print(f"{n} ({lat}, {lon}): {note}", flush=True)
        if a.apply:
            d.mkdir(parents=True, exist_ok=True)
            (d / "location.json").write_text(json.dumps({"name": n, "lat": lat, "lon": lon, "note": note,
                                                         "core_m": CORE_M, "core_cell_m": CORE_CELL, "wide_m": WIDE_M, "wide_cell_m": WIDE_CELL}, indent=1))
        try:
            fetch_dem(n, lat, lon, CORE_M, CORE_CELL, d / "core.fobhgt", a.apply, 120)
            fetch_dem(n, lat, lon, WIDE_M, WIDE_CELL, d / "wide.fobhgt", a.apply, 60)
            fetch_img(n, lat, lon, CORE_M / 2, 4096, 13, d, "core", a.apply, 40)
            fetch_img(n, lat, lon, WIDE_M / 2, 4096, 10, d, "wide", a.apply, 40)
        except DownloadError as exc:
            print(f"  ERROR {n}: {exc}", flush=True)
    if not a.no_globe and not a.locs:
        try:
            fetch_globe(DATA / "globe.png", a.globe_level, a.apply)
        except DownloadError as exc:
            print(f"  ERROR globe: {exc}", flush=True)


if __name__ == "__main__":
    main()
