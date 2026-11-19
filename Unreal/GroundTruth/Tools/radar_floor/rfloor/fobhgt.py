"""FOBHGT1 height-grid format: the raster that the C++ `FFOBHeightGrid` loads.

Header (48 bytes, little endian), then float32 samples, row-major, ROW 0 = NORTH edge, column 0 = WEST edge:

    offset  size  type     field
    0       8     char[8]  magic "FOBHGT1\\0"
    8       4     uint32   columns (>= 2, <= 16384)
    12      4     uint32   rows    (>= 2, <= 16384)
    16      8     float64  west  longitude (deg, WGS84)
    24      8     float64  south latitude  (deg, WGS84)
    32      8     float64  east  longitude (deg)
    40      8     float64  north latitude  (deg)
    48      4*cols*rows float32 heights in metres (finite; a non-finite sample makes Sample() fail)

Samples are node-registered: column c sits at west + c * (east - west) / (cols - 1); row r at
north - r * (north - south) / (rows - 1). `sample()` below reproduces FFOBHeightGrid::Sample exactly (bilinear,
fails outside the bounds or when any of the four corner samples is non-finite).

Writing is deterministic (no timestamps).
"""
import math
import struct
from pathlib import Path

import numpy as np

MAGIC = b"FOBHGT1\0"
HEADER = struct.Struct("<8sIIdddd")
MAX_DIM = 16384


class Dem:
    """Regular lon/lat height grid, node registered, row 0 = north. data is float32 [rows, cols]."""

    def __init__(self, west, south, east, north, data):
        data = np.asarray(data, dtype=np.float32)
        if data.ndim != 2 or data.shape[0] < 2 or data.shape[1] < 2:
            raise ValueError("DEM needs at least 2 x 2 samples")
        if data.shape[0] > MAX_DIM or data.shape[1] > MAX_DIM:
            raise ValueError("DEM exceeds the FOBHGT1 dimension limit of %d" % MAX_DIM)
        if not (west < east and south < north and -180 <= west and east <= 180 and -90 <= south and north <= 90):
            raise ValueError("Invalid DEM bounds")
        self.west, self.south, self.east, self.north = float(west), float(south), float(east), float(north)
        self.data = data
        self.rows, self.cols = data.shape

    @property
    def dlon(self):
        return (self.east - self.west) / (self.cols - 1)

    @property
    def dlat(self):
        return (self.north - self.south) / (self.rows - 1)

    def lon_axis(self):
        return self.west + np.arange(self.cols) * self.dlon

    def lat_axis(self):
        """Latitude of each ROW (row 0 = north)."""
        return self.north - np.arange(self.rows) * self.dlat

    def sample(self, lon, lat):
        """Bilinear sample at lon/lat arrays; NaN outside the bounds or where a corner is non-finite.
        Mirrors FFOBHeightGrid::Sample (float64 arithmetic, upper corner clamped to the last column/row)."""
        lon, lat = np.broadcast_arrays(np.asarray(lon, float), np.asarray(lat, float))
        inside = (lon >= self.west) & (lon <= self.east) & (lat >= self.south) & (lat <= self.north)
        x = (lon - self.west) / (self.east - self.west) * (self.cols - 1)
        y = (self.north - lat) / (self.north - self.south) * (self.rows - 1)
        x = np.where(inside, x, 0.0)
        y = np.where(inside, y, 0.0)
        x0 = np.floor(x).astype(np.int64)
        y0 = np.floor(y).astype(np.int64)
        x1 = np.minimum(x0 + 1, self.cols - 1)
        y1 = np.minimum(y0 + 1, self.rows - 1)
        d = self.data.astype(np.float64)
        h00, h10, h01, h11 = d[y0, x0], d[y0, x1], d[y1, x0], d[y1, x1]
        tx, ty = x - x0, y - y0
        out = (h00 * (1 - tx) + h10 * tx) * (1 - ty) + (h01 * (1 - tx) + h11 * tx) * ty
        return np.where(inside, out, np.nan)


def write(path, dem):
    """Write a Dem as FOBHGT1. Refuses non-finite samples (the C++ loader would reject the cells)."""
    if not np.all(np.isfinite(dem.data)):
        raise ValueError("FOBHGT1 samples must all be finite")
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    payload = HEADER.pack(MAGIC, dem.cols, dem.rows, dem.west, dem.south, dem.east, dem.north)
    payload += np.ascontiguousarray(dem.data, dtype="<f4").tobytes()
    path.write_bytes(payload)
    return len(payload)


def read(path):
    raw = Path(path).read_bytes()
    if len(raw) < HEADER.size:
        raise ValueError("Invalid FOBHGT1 header")
    magic, cols, rows, west, south, east, north = HEADER.unpack_from(raw)
    if magic != MAGIC or not (2 <= cols <= MAX_DIM and 2 <= rows <= MAX_DIM):
        raise ValueError("Invalid FOBHGT1 header or dimensions")
    if len(raw) != HEADER.size + cols * rows * 4:
        raise ValueError("FOBHGT1 size does not match its dimensions")
    if not all(math.isfinite(v) for v in (west, south, east, north)):
        raise ValueError("FOBHGT1 bounds are not finite")
    data = np.frombuffer(raw, dtype="<f4", offset=HEADER.size).reshape(rows, cols).astype(np.float32)
    return Dem(west, south, east, north, data)
