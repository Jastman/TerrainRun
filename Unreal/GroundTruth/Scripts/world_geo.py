"""Pure-Python (standard library only) geodesy, FOBHGT1 reading and frame helpers for the Ground Truth world scripts (WS4).

This file never imports `unreal`, so the same code runs in the editor's Python, in plain `python3` and in the unit tests.

Conventions (same as Docs/GroundTruth/RADAR_FLOOR.md):
  * ENU frame F: origin = the floor header's `mesh_origin` (box centre), x east, y north, z up, metres.
  * A point with absolute (ellipsoidal) height H at horizontal distance d from the origin has frame height
    H - H0 - d^2 / (2 R) (the mesh stores the true 3-D point, so its `up` already includes the curvature drop).
  * Unreal with Cesium: X east, Y SOUTH, Z up, centimetres. glTF (x, y, z) = (east, up, -north) is imported by Interchange as
    UE (x, z, y) * 100, which is (east, -north, up) * 100: no rotation is needed for the floor mesh.
  * Heading is degrees clockwise from north. Unreal yaw (positive turns +X toward +Y, i.e. east toward south) is heading - 90.
"""
import array
import math
import struct
import sys

WGS84_A = 6378137.0
WGS84_F = 1.0 / 298.257223563
WGS84_E2 = WGS84_F * (2.0 - WGS84_F)
EARTH_RADIUS_M = 6371000.0

FOBHGT1_MAGIC = b"FOBHGT1\0"
FOBHGT1_HEADER = struct.Struct("<8sIIdddd")
FOBHGT1_MAX_DIM = 16384


# --------------------------------------------------------------------------- geodesy

def llh_to_ecef(lat_deg, lon_deg, h):
    lat, lon = math.radians(lat_deg), math.radians(lon_deg)
    n = WGS84_A / math.sqrt(1.0 - WGS84_E2 * math.sin(lat) ** 2)
    return ((n + h) * math.cos(lat) * math.cos(lon),
            (n + h) * math.cos(lat) * math.sin(lon),
            (n * (1.0 - WGS84_E2) + h) * math.sin(lat))


def ecef_to_llh(x, y, z):
    """Returns (lat_deg, lon_deg, h). Fixed-point iteration, sub-millimetre after 6 passes."""
    lon = math.atan2(y, x)
    r = math.hypot(x, y)
    lat = math.atan2(z, r * (1.0 - WGS84_E2))
    h = 0.0
    for _ in range(8):
        n = WGS84_A / math.sqrt(1.0 - WGS84_E2 * math.sin(lat) ** 2)
        h = r / math.cos(lat) - n
        lat = math.atan2(z, r * (1.0 - WGS84_E2 * n / (n + h)))
    n = WGS84_A / math.sqrt(1.0 - WGS84_E2 * math.sin(lat) ** 2)
    h = r / math.cos(lat) - n
    return math.degrees(lat), math.degrees(lon), h


class EnuFrame:
    """East-North-Up tangent frame at (lat, lon, h); matches Cesium's eastNorthUpToFixedFrame orientation."""

    def __init__(self, lat_deg, lon_deg, h=0.0):
        self.lat, self.lon, self.h = float(lat_deg), float(lon_deg), float(h)
        la, lo = math.radians(self.lat), math.radians(self.lon)
        self.east = (-math.sin(lo), math.cos(lo), 0.0)
        self.north = (-math.sin(la) * math.cos(lo), -math.sin(la) * math.sin(lo), math.cos(la))
        self.up = (math.cos(la) * math.cos(lo), math.cos(la) * math.sin(lo), math.sin(la))
        self.origin_ecef = llh_to_ecef(self.lat, self.lon, self.h)

    def enu_to_ecef(self, e, n, u):
        ox, oy, oz = self.origin_ecef
        return (ox + e * self.east[0] + n * self.north[0] + u * self.up[0],
                oy + e * self.east[1] + n * self.north[1] + u * self.up[1],
                oz + e * self.east[2] + n * self.north[2] + u * self.up[2])

    def enu_to_llh(self, e, n, u=0.0):
        return ecef_to_llh(*self.enu_to_ecef(e, n, u))

    def llh_to_enu(self, lat_deg, lon_deg, h):
        x, y, z = llh_to_ecef(lat_deg, lon_deg, h)
        dx, dy, dz = x - self.origin_ecef[0], y - self.origin_ecef[1], z - self.origin_ecef[2]
        return (dx * self.east[0] + dy * self.east[1] + dz * self.east[2],
                dx * self.north[0] + dy * self.north[1] + dz * self.north[2],
                dx * self.up[0] + dy * self.up[1] + dz * self.up[2])


def curvature_drop_m(distance_m, earth_radius_m=EARTH_RADIUS_M):
    """Drop of the earth below the tangent plane at horizontal distance d (flat earth when the radius is None or inf)."""
    if earth_radius_m is None or not math.isfinite(earth_radius_m):
        return 0.0
    return distance_m * distance_m / (2.0 * earth_radius_m)


def frame_up_m(abs_height_m, east_m, north_m, origin_height_m, earth_radius_m=EARTH_RADIUS_M):
    """Height of an absolute-elevation point above the frame origin's tangent plane (curvature drop included)."""
    return abs_height_m - origin_height_m - curvature_drop_m(math.hypot(east_m, north_m), earth_radius_m)


def abs_height_from_frame_up_m(up_m, east_m, north_m, origin_height_m, earth_radius_m=EARTH_RADIUS_M):
    """Inverse of frame_up_m."""
    return up_m + origin_height_m + curvature_drop_m(math.hypot(east_m, north_m), earth_radius_m)


# --------------------------------------------------------------------------- headings and Unreal axes

def heading_deg_from_vector(d_east, d_north):
    """Degrees clockwise from north, in [0, 360)."""
    return math.degrees(math.atan2(d_east, d_north)) % 360.0


def ue_yaw_deg_from_heading(heading_deg):
    """Unreal yaw in an east-south-up frame for a heading (clockwise from north). East (90) -> 0, north (0) -> -90."""
    h = heading_deg - 90.0
    return (h + 180.0) % 360.0 - 180.0


def enu_to_ue_cm(east_m, north_m, up_m):
    """East-north-up metres to Unreal east-south-up centimetres (the Cesium georeference frame)."""
    return (east_m * 100.0, -north_m * 100.0, up_m * 100.0)


def ue_cm_to_enu(x_cm, y_cm, z_cm):
    return (x_cm / 100.0, -y_cm / 100.0, z_cm / 100.0)


def route_length_m(points):
    return sum(math.hypot(b[0] - a[0], b[1] - a[1]) for a, b in zip(points, points[1:]))


# --------------------------------------------------------------------------- FOBHGT1

class HeightGrid:
    """A FOBHGT1 raster (the format `FFOBHeightGrid` loads): node-registered, row 0 = NORTH, column 0 = WEST."""

    def __init__(self, west, south, east, north, cols, rows, samples):
        if cols < 2 or rows < 2 or len(samples) != cols * rows:
            raise ValueError("invalid FOBHGT1 grid shape")
        self.west, self.south, self.east, self.north = west, south, east, north
        self.cols, self.rows = cols, rows
        self.samples = samples

    @classmethod
    def from_file(cls, path):
        with open(path, "rb") as handle:
            head = handle.read(FOBHGT1_HEADER.size)
            if len(head) != FOBHGT1_HEADER.size:
                raise ValueError("FOBHGT1 file too short: %s" % path)
            magic, cols, rows, west, south, east, north = FOBHGT1_HEADER.unpack(head)
            if magic != FOBHGT1_MAGIC:
                raise ValueError("not a FOBHGT1 file: %s" % path)
            if not (2 <= cols <= FOBHGT1_MAX_DIM and 2 <= rows <= FOBHGT1_MAX_DIM):
                raise ValueError("FOBHGT1 dimensions out of range: %s" % path)
            samples = array.array("f")
            samples.fromfile(handle, cols * rows)
        if sys.byteorder != "little":
            samples.byteswap()
        return cls(west, south, east, north, cols, rows, samples)

    def node_lonlat(self, row, col):
        lon = self.west + col * (self.east - self.west) / (self.cols - 1)
        lat = self.north - row * (self.north - self.south) / (self.rows - 1)
        return lon, lat

    def at(self, row, col):
        return self.samples[row * self.cols + col]

    def sample(self, lon, lat):
        """Bilinear, like `FFOBHeightGrid::Sample`. Returns None outside the bounds or when a corner is not finite."""
        if not (self.west <= lon <= self.east and self.south <= lat <= self.north):
            return None
        u = (lon - self.west) / (self.east - self.west) * (self.cols - 1)
        v = (self.north - lat) / (self.north - self.south) * (self.rows - 1)
        c0 = min(int(u), self.cols - 2)
        r0 = min(int(v), self.rows - 2)
        fu, fv = u - c0, v - r0
        h00, h10 = self.at(r0, c0), self.at(r0, c0 + 1)
        h01, h11 = self.at(r0 + 1, c0), self.at(r0 + 1, c0 + 1)
        if not all(math.isfinite(x) for x in (h00, h10, h01, h11)):
            return None
        return (h00 * (1.0 - fu) + h10 * fu) * (1.0 - fv) + (h01 * (1.0 - fu) + h11 * fu) * fv
