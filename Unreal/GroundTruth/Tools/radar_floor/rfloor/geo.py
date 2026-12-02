"""Geodesy helpers for the radar-floor generator (numpy only).

Ideas and the ECEF/ENU maths are adapted from the old project's Tools/tiles/fob_geo.py (copied, not imported).

Conventions
-----------
* Horizontal datum: WGS84 longitude / latitude in degrees.
* Vertical datum: whatever the input terrain uses. Cesium World Terrain and the FOBHGT1 grids are WGS84
  ELLIPSOIDAL metres (not orthometric / sea-level heights). The floor is written in the same datum.
* Local frame: ENU (x east, y north, z up) tangent plane at an origin point.
* Earth curvature: a point at horizontal tangent-plane distance d from the frame origin lies
  d^2 / (2 R_eff) BELOW the tangent plane, R_eff = R / (1 - k). k = 0 (no refraction) by default, R = 6,371,000 m.
  This is 0.04 m at 0.5 km, 0.11 m at 1.5 km, 2.8 m at 6 km, 7.9 m at 10 km.
"""
import math

import numpy as np

WGS84_A = 6378137.0
WGS84_F = 1.0 / 298.257223563
WGS84_E2 = WGS84_F * (2.0 - WGS84_F)
EARTH_RADIUS_M = 6371000.0          # mean radius used for the curvature drop


def effective_radius(earth_radius_m=EARTH_RADIUS_M, refraction_k=0.0):
    """Effective earth radius. None (flat earth) is returned as +inf. k=0.25 would be the usual 4/3-earth model."""
    if earth_radius_m is None:
        return math.inf
    return float(earth_radius_m) / (1.0 - float(refraction_k))


def curvature_drop(d, r_eff=EARTH_RADIUS_M):
    """Drop of the earth surface below the tangent plane at horizontal distance d (metres)."""
    d = np.asarray(d, dtype=np.float64)
    if not math.isfinite(r_eff):
        return np.zeros_like(d)
    return d * d / (2.0 * r_eff)


def llh_to_ecef(lat, lon, h):
    lat, lon = np.radians(np.asarray(lat, float)), np.radians(np.asarray(lon, float))
    h = np.asarray(h, float)
    n = WGS84_A / np.sqrt(1.0 - WGS84_E2 * np.sin(lat) ** 2)
    return np.stack([(n + h) * np.cos(lat) * np.cos(lon),
                     (n + h) * np.cos(lat) * np.sin(lon),
                     (n * (1.0 - WGS84_E2) + h) * np.sin(lat)], axis=-1)


def ecef_to_llh(p):
    """Geodetic lat/lon (deg) and ellipsoidal height from ECEF (fixed-point iteration, sub-mm after 6 passes)."""
    p = np.asarray(p, dtype=np.float64)
    x, y, z = p[..., 0], p[..., 1], p[..., 2]
    lon = np.arctan2(y, x)
    r = np.hypot(x, y)
    lat = np.arctan2(z, r * (1.0 - WGS84_E2))
    for _ in range(6):
        n = WGS84_A / np.sqrt(1.0 - WGS84_E2 * np.sin(lat) ** 2)
        h = r / np.cos(lat) - n
        lat = np.arctan2(z, r * (1.0 - WGS84_E2 * n / (n + h)))
    n = WGS84_A / np.sqrt(1.0 - WGS84_E2 * np.sin(lat) ** 2)
    h = r / np.cos(lat) - n
    return np.degrees(lat), np.degrees(lon), h


class EnuFrame:
    """East-North-Up tangent frame at (lat, lon, h). Matches Cesium's eastNorthUpToFixedFrame orientation."""

    def __init__(self, lat, lon, h=0.0):
        self.lat, self.lon, self.h = float(lat), float(lon), float(h)
        la, lo = math.radians(self.lat), math.radians(self.lon)
        self.east = np.array([-math.sin(lo), math.cos(lo), 0.0])
        self.north = np.array([-math.sin(la) * math.cos(lo), -math.sin(la) * math.sin(lo), math.cos(la)])
        self.up = np.array([math.cos(la) * math.cos(lo), math.cos(la) * math.sin(lo), math.sin(la)])
        self.origin_ecef = llh_to_ecef(self.lat, self.lon, self.h)

    def enu_to_llh(self, e, n, u=0.0):
        e, n, u = np.broadcast_arrays(np.asarray(e, float), np.asarray(n, float), np.asarray(u, float))
        p = (self.origin_ecef + e[..., None] * self.east + n[..., None] * self.north + u[..., None] * self.up)
        return ecef_to_llh(p)

    def llh_to_enu(self, lat, lon, h):
        lat, lon, h = np.broadcast_arrays(np.asarray(lat, float), np.asarray(lon, float), np.asarray(h, float))
        d = llh_to_ecef(lat, lon, h) - self.origin_ecef
        return d @ self.east, d @ self.north, d @ self.up

    def metres_per_degree(self):
        """(metres per degree of longitude, metres per degree of latitude) at the frame origin."""
        lat = math.radians(self.lat)
        s2 = math.sin(lat) ** 2
        n = WGS84_A / math.sqrt(1.0 - WGS84_E2 * s2)
        m = WGS84_A * (1.0 - WGS84_E2) / (1.0 - WGS84_E2 * s2) ** 1.5
        return math.radians(1.0) * n * math.cos(lat), math.radians(1.0) * m
