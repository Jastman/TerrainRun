"""Cesium quantized-mesh 1.0 tiles (the format of Cesium World Terrain): tile maths, decode, encode (tests) and
rasterisation onto a lon/lat grid. Numpy and stdlib only.

Format summary (little endian). Header 88 bytes: centre xyz (3 x float64), min/max height (2 x float32), bounding sphere
centre xyz + radius (4 x float64), horizon occlusion point xyz (3 x float64). Then vertexCount (uint32); u[], v[],
height[] each vertexCount uint16, zig-zag + delta encoded, values 0..32767 across the tile (u west to east, v south to
north, height min to max). Then padding to 2 (or 4 when vertexCount > 65535) bytes, triangleCount (uint32) and
3 * triangleCount indices in high-water-mark encoding; then four edge-index lists (ignored here) and extensions
(ignored). Heights are WGS84 ELLIPSOIDAL metres. Tiling (EPSG:4326, two root tiles): level z has 2^(z+1) columns and
2^z rows, tile (z, x, y) spans 180 / 2^z degrees, x counted from -180 east, y counted from -90 north.
"""
import math
import struct

import numpy as np

HEADER = struct.Struct("<3d2f3dd3d")
assert HEADER.size == 88
QUANT = 32767.0


def tile_width_deg(z):
    return 180.0 / (1 << z)


def tile_bounds(z, x, y):
    w = tile_width_deg(z)
    west, south = -180.0 + x * w, -90.0 + y * w
    return west, south, west + w, south + w


def tiles_for_bbox(z, west, south, east, north):
    """Inclusive (x0, x1, y0, y1) tile ranges that cover the bbox at level z."""
    w = tile_width_deg(z)
    eps = 1e-12
    x0, x1 = int(math.floor((west + 180.0) / w)), int(math.floor((east + 180.0 - eps) / w))
    y0, y1 = int(math.floor((south + 90.0) / w)), int(math.floor((north + 90.0 - eps) / w))
    return max(x0, 0), min(x1, (1 << (z + 1)) - 1), max(y0, 0), min(y1, (1 << z) - 1)


def auto_level(cell_m, samples_per_tile=128.0):
    """Level whose tile width / samples_per_tile is at or below the requested cell (ASSUMED sampling density)."""
    return max(0, int(math.ceil(math.log2(180.0 * 111320.0 / (cell_m * samples_per_tile)))))


def _unzigzag(a):
    a = a.astype(np.int32)
    return (a >> 1) ^ -(a & 1)


def decode(data):
    """Return (u, v, h, tris, min_h, max_h): u, v in 0..32767 ints, h in metres (float64), tris int32 [T, 3]."""
    hdr = HEADER.unpack_from(data, 0)
    min_h, max_h = hdr[3], hdr[4]
    off = HEADER.size
    (vc,) = struct.unpack_from("<I", data, off)
    off += 4
    cols = []
    for _ in range(3):
        cols.append(np.cumsum(_unzigzag(np.frombuffer(data, "<u2", vc, off)).astype(np.int64)))
        off += 2 * vc
    u, v, hq = cols
    isz = 2 if vc <= 65535 else 4
    if off % isz:
        off += isz - off % isz
    (tc,) = struct.unpack_from("<I", data, off)
    off += 4
    codes = np.frombuffer(data, "<u2" if isz == 2 else "<u4", tc * 3, off).astype(np.int64)
    highest = np.concatenate([[0], np.cumsum(codes == 0)[:-1]])
    tris = (highest - codes).reshape(-1, 3)
    if tc and (tris.min() < 0 or tris.max() >= vc):
        raise ValueError("quantized-mesh indices out of range")
    h = min_h + (hq / QUANT) * (max_h - min_h)
    return u, v, h, tris.astype(np.int32), min_h, max_h


def _zigzag(a):
    a = np.asarray(a, dtype=np.int64)
    return ((a << 1) ^ (a >> 63)).astype(np.uint16)


def encode(u, v, h_m, tris, min_h, max_h):
    """Encode a tile (tests and fixtures). Vertices are reordered by first use as the format requires."""
    tris = np.asarray(tris, dtype=np.int64)
    order, seen = [], {}
    for idx in tris.ravel():
        if int(idx) not in seen:
            seen[int(idx)] = len(order)
            order.append(int(idx))
    for i in range(len(u)):                       # keep unused vertices too (appended after the used ones)
        if i not in seen:
            seen[i] = len(order)
            order.append(i)
    remap = np.array([seen[i] for i in range(len(u))])
    u, v, h_m = np.asarray(u)[order], np.asarray(v)[order], np.asarray(h_m)[order]
    hq = np.round((np.asarray(h_m) - min_h) / max(max_h - min_h, 1e-9) * QUANT).astype(np.int64)
    out = bytearray(HEADER.pack(0, 0, 0, min_h, max_h, 0, 0, 0, 1.0, 0, 0, 0))
    out += struct.pack("<I", len(u))
    for arr in (np.asarray(u, np.int64), np.asarray(v, np.int64), hq):
        d = np.diff(np.concatenate([[0], arr]))
        out += _zigzag(d).astype("<u2").tobytes()
    isz = 2 if len(u) <= 65535 else 4
    while len(out) % isz:
        out += b"\0"
    out += struct.pack("<I", len(tris))
    highest, codes = 0, []
    for idx in remap[tris.ravel()]:
        if idx == highest:
            codes.append(0)
            highest += 1
        else:
            codes.append(highest - int(idx))
    out += np.asarray(codes).astype("<u2" if isz == 2 else "<u4").tobytes()
    out += struct.pack("<4I", 0, 0, 0, 0)         # empty west/south/east/north edge lists
    return bytes(out)


def tile_vertices_lonlat(z, x, y, u, v, h):
    west, south, east, north = tile_bounds(z, x, y)
    return west + (u / QUANT) * (east - west), south + (v / QUANT) * (north - south), h


def rasterize(raster, west, south, east, north, lon, lat, h, tris):
    """Fill `raster` [rows, cols] (row 0 = north, node registered over the given bounds) with the mesh surface."""
    rows, cols = raster.shape
    dlon, dlat = (east - west) / (cols - 1), (north - south) / (rows - 1)
    gx = (lon - west) / dlon
    gy = (north - lat) / dlat
    eps = 1e-9
    filled = 0
    for t in tris:
        xs, ys, hs = gx[t], gy[t], h[t]
        c0, c1 = max(int(math.floor(xs.min())), 0), min(int(math.ceil(xs.max())), cols - 1)
        r0, r1 = max(int(math.floor(ys.min())), 0), min(int(math.ceil(ys.max())), rows - 1)
        if c0 > c1 or r0 > r1:
            continue
        det = (ys[1] - ys[2]) * (xs[0] - xs[2]) + (xs[2] - xs[1]) * (ys[0] - ys[2])
        if abs(det) < 1e-18:
            continue
        cc, rr = np.meshgrid(np.arange(c0, c1 + 1), np.arange(r0, r1 + 1))
        w0 = ((ys[1] - ys[2]) * (cc - xs[2]) + (xs[2] - xs[1]) * (rr - ys[2])) / det
        w1 = ((ys[2] - ys[0]) * (cc - xs[2]) + (xs[0] - xs[2]) * (rr - ys[2])) / det
        w2 = 1.0 - w0 - w1
        inside = (w0 >= -eps) & (w1 >= -eps) & (w2 >= -eps)
        if inside.any():
            raster[rr[inside], cc[inside]] = (w0 * hs[0] + w1 * hs[1] + w2 * hs[2])[inside]
            filled += int(inside.sum())
    return filled
