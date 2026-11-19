"""Terrain input: FOBHGT1 grids, GeoTIFF (geographic WGS84, via Pillow when installed) and synthetic terrain."""
import hashlib
import json
import re
from pathlib import Path

import numpy as np

from . import fobhgt, synthetic
from .fobhgt import Dem


def sha256_file(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            h.update(block)
    return h.hexdigest()


def sha256_array(a):
    return hashlib.sha256(np.ascontiguousarray(a, dtype="<f4").tobytes()).hexdigest()


def _geokeys(tags):
    raw = tags.get(34735)
    if not raw:
        return {}
    raw = list(raw)
    out = {}
    for i in range(4, 4 + 4 * int(raw[3]), 4):
        key, loc, count, value = raw[i:i + 4]
        if loc == 0:
            out[int(key)] = int(value)
    return out


def read_geotiff(path, assume_wgs84=False):
    """Read a single-band float GeoTIFF in geographic coordinates (EPSG:4326) as a node-registered Dem.

    Needs Pillow. Refuses projected rasters and anything whose CRS it cannot confirm (pass assume_wgs84=True only if you
    know the raster is lon/lat WGS84). Pixel centres become grid nodes (PixelIsArea tie point is a pixel corner).
    """
    try:
        from PIL import Image
    except ImportError as exc:  # pragma: no cover
        raise RuntimeError("GeoTIFF input needs Pillow (pip install pillow); or convert to FOBHGT1 with gdal_translate "
                           "and read that instead") from exc
    Image.MAX_IMAGE_PIXELS = None
    with Image.open(path) as im:
        tags = im.tag_v2
        scale = tags.get(33550)
        tie = tags.get(33922)
        if not scale or not tie or len(tie) < 6:
            raise ValueError("GeoTIFF has no ModelPixelScale / ModelTiepoint (a transformation matrix is not supported)")
        keys = _geokeys(tags)
        model_type, epsg = keys.get(1024), keys.get(2048)
        if not assume_wgs84 and not (model_type == 2 and epsg == 4326):
            raise ValueError("GeoTIFF is not confirmed EPSG:4326 (model type %r, geographic type %r); refusing" %
                             (model_type, epsg))
        nodata = tags.get(42113)
        arr = np.array(im, dtype=np.float32)
    if arr.ndim != 2:
        raise ValueError("Only single-band GeoTIFF is supported")
    if nodata is not None:
        nd = float(str(nodata).strip("\x00 "))
        if np.any(arr == nd):
            raise ValueError("GeoTIFF contains nodata (%g) samples; fill or crop them first" % nd)
    sx, sy = float(scale[0]), float(scale[1])
    rows, cols = arr.shape
    i, j, _, x, y = (float(v) for v in tie[:5])
    point_registered = keys.get(1025) == 2
    off = 0.0 if point_registered else 0.5
    west = x + (off - i) * sx
    north = y - (off - j) * sy
    return Dem(west, north - (rows - 1) * sy, west + (cols - 1) * sx, north, arr)


def load(spec, base_dir=None):
    """Build a Dem from a mission 'terrain' spec. Returns (dem, info) where info goes into the JSON header."""
    kind = spec["kind"]
    base = Path(base_dir) if base_dir else Path.cwd()
    if kind == "synthetic":
        terr = synthetic.make(spec["type"], spec.get("seed"))
        cell = float(spec.get("dem_cell_m", 5.0))
        extent = float(spec.get("extent_m", terr.box_m * 1.25))
        lat0 = spec.get("origin_lat", terr.nominal_lat)
        lon0 = spec.get("origin_lon", terr.nominal_lon)
        dem, frame = synthetic.make_dem(terr, cell, extent, lat0, lon0)
        info = {"kind": "synthetic", "type": spec["type"], "seed": spec.get("seed"),
                "label": synthetic.SYNTHETIC_LABEL, "dem_cell_m": cell, "extent_m": extent,
                "sha256_float32": sha256_array(dem.data)}
        return dem, info, terr, frame
    path = Path(spec["path"])
    path = path if path.is_absolute() else (base / path)
    if kind == "fobhgt1":
        dem = fobhgt.read(path)
    elif kind == "geotiff":
        dem = read_geotiff(path, assume_wgs84=bool(spec.get("assume_wgs84", False)))
    else:
        raise ValueError("Unknown terrain kind %r" % kind)
    info = {"kind": kind, "file": path.name, "sha256": sha256_file(path), "note": spec.get("note", "")}
    side = Path(str(path) + ".source.json")
    if side.exists():                                   # provenance and attribution written by download_cwt.py travel with us
        meta = json.loads(side.read_text())
        for k in ("source", "vertical_datum", "level", "tiles", "attribution", "note"):
            if k in meta:
                info["source_note" if k == "note" else k] = meta[k]
        info["source_sidecar_sha256"] = sha256_file(side)
    for k in ("source", "attribution", "vertical_datum"):
        if k in spec:
            info[k] = spec[k]
    return dem, info, None, None


def attribution_text(info):
    """Plain-text attribution from a terrain_source info dict (HTML tags stripped; an image-only entry such as the
    Cesium ion logo becomes the words 'Cesium ion'). Empty string when there is none."""
    parts = []
    for item in info.get("attribution") or []:
        html = item.get("html", "") if isinstance(item, dict) else str(item)
        text = re.sub(r"\s+", " ", re.sub(r"<[^>]+>", "", html)).strip()
        if not text and "ion-credit" in html:
            text = "Cesium ion"
        if text:
            parts.append(text)
    return ". ".join(parts)
