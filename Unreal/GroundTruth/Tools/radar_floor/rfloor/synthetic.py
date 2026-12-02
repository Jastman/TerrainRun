"""Synthetic, fictional terrain for tests and the first generator run.

EVERYTHING here is SYNTHETIC and ILLUSTRATIVE. These surfaces are analytic formulas with seeded smooth noise. They are
unrelated to any real place; the nominal lon/lat they are placed at is arbitrary. They stand in for the three terrain
types of the booth missions until the real Cesium World Terrain rasters are downloaded:

  canyon  (LANTERN)   tight sinuous desert-style slot, walls about 100 m, under 1 km across
  fjord   (PETREL)    open water inlet between steep shoulders, open bends of a few hundred metres radius
  valley  (HALCYON)   broad U-shaped alpine-style valley with bends wider than 500 m, about 10 km long

All heights are in metres (treated as WGS84 ellipsoidal when written to a DEM). Determinism: noise uses sinusoids whose
phases come from `random.Random(seed)` (the stdlib Mersenne Twister is stable across Python versions).
"""
import math
import random

import numpy as np

from . import geo
from .fobhgt import Dem

SYNTHETIC_LABEL = ("SYNTHETIC ILLUSTRATIVE TERRAIN: analytic fictional surface, not a real place, "
                   "not measured data, not a real radar or mission.")


def smoothstep(t):
    t = np.clip(t, 0.0, 1.0)
    return t * t * (3.0 - 2.0 * t)


class _Noise:
    """Sum of a few sinusoids with seeded phases and directions: smooth, deterministic, cheap."""

    def __init__(self, seed, amplitude, wavelengths):
        rng = random.Random(seed)
        self.terms = []
        for wl in wavelengths:
            ang = rng.uniform(0, 2 * math.pi)
            self.terms.append((2 * math.pi / wl * math.cos(ang), 2 * math.pi / wl * math.sin(ang),
                               rng.uniform(0, 2 * math.pi)))
        self.amp = amplitude / math.sqrt(max(len(self.terms), 1))

    def __call__(self, x, y):
        out = np.zeros(np.broadcast(x, y).shape)
        for kx, ky, ph in self.terms:
            out = out + np.sin(kx * x + ky * y + ph)
        return self.amp * out


class SyntheticTerrain:
    """Base: subclasses set name, aircraft, box_m, route_x, radar_enu (x, y) and implement height(x, y)."""
    name = "base"
    aircraft = None
    box_m = 1000.0
    route_x = (-350.0, 350.0)
    radar_enu = (0.0, 0.0)
    antenna_height_m = 12.0
    nominal_lat, nominal_lon = 45.0, 7.0   # arbitrary nominal placement for the synthetic DEM

    def height(self, x, y):
        raise NotImplementedError

    def centerline(self, x):
        raise NotImplementedError

    def route(self, spacing_m):
        """Centreline polyline (x, y) along route_x, sampled every `spacing_m` along x."""
        n = max(2, int(round((self.route_x[1] - self.route_x[0]) / spacing_m)) + 1)
        x = np.linspace(self.route_x[0], self.route_x[1], n)
        return x, self.centerline(x)


class Canyon(SyntheticTerrain):
    name, aircraft, box_m = "canyon", "LANTERN", 1000.0
    route_x = (-290.0, 290.0)         # polyline length about 0.7 km
    radar_enu = (100.0, 100.0)        # on the rim, chosen with the candidate scorer
    antenna_height_m = 10.0

    def __init__(self, seed=11):
        self.noise = _Noise(seed, 3.0, (47.0, 83.0, 140.0, 260.0))

    def centerline(self, x):
        x = np.asarray(x, float)
        return 70.0 * np.sin(2 * np.pi * x / 620.0 + 0.4) + 28.0 * np.sin(2 * np.pi * x / 240.0 + 1.7)

    def height(self, x, y):
        x, y = np.broadcast_arrays(np.asarray(x, float), np.asarray(y, float))
        c = self.centerline(x)
        dc = np.abs(y - c)
        half = 20.0 + 6.0 * np.sin(2 * np.pi * x / 410.0 + 0.3)
        depth = 28.0 + 82.0 * smoothstep((x + 300.0) / 350.0)               # shallow in the west, deep in the east
        notch = 1.0 - 0.8 * np.exp(-((x - 170.0) / 40.0) ** 2) * (y > c)   # a low saddle in the north wall
        wall = smoothstep((dc - half) / 24.0)
        floor = 1200.0 + 0.012 * x
        plateau = floor + depth * wall * notch + 0.015 * np.maximum(dc - half, 0.0)
        return plateau + self.noise(x, y) * (0.4 + wall)


class Fjord(SyntheticTerrain):
    name, aircraft, box_m = "fjord", "PETREL", 2400.0
    route_x = (-640.0, 640.0)         # polyline length about 1.5 km
    radar_enu = (420.0, 720.0)        # on the north shoulder, chosen with the candidate scorer
    antenna_height_m = 12.0
    water_m = 12.0

    def __init__(self, seed=23):
        self.noise = _Noise(seed, 6.0, (90.0, 170.0, 310.0, 640.0))

    def centerline(self, x):
        x = np.asarray(x, float)
        return 330.0 * np.sin(2 * np.pi * x / 2600.0 + 0.3) + 60.0 * np.sin(2 * np.pi * x / 900.0 + 0.9)

    def height(self, x, y):
        x, y = np.broadcast_arrays(np.asarray(x, float), np.asarray(y, float))
        c = self.centerline(x)
        dc = np.abs(y - c)
        half = 150.0 + 25.0 * np.sin(2 * np.pi * x / 1100.0)
        shoulder = smoothstep((dc - half) / 260.0)
        peak = 480.0 + 160.0 * smoothstep((dc - half - 200.0) / 700.0)
        # headlands that push into the water and hide parts of the inlet from the shoulders
        headland = (230.0 * np.exp(-((x + 150.0) / 140.0) ** 2 - ((y - (c + 110.0)) / 130.0) ** 2)
                    + 190.0 * np.exp(-((x - 430.0) / 120.0) ** 2 - ((y - (c - 100.0)) / 120.0) ** 2))
        return self.water_m + peak * shoulder + headland + self.noise(x, y) * (0.15 + shoulder)


class Valley(SyntheticTerrain):
    name, aircraft, box_m = "valley", "HALCYON", 10000.0
    route_x = (-4150.0, 3050.0)       # polyline length about 8 km
    radar_enu = (-1500.0, 500.0)      # on a spur above the wall, chosen with the candidate scorer
    antenna_height_m = 18.0

    def __init__(self, seed=37):
        self.noise = _Noise(seed, 18.0, (350.0, 800.0, 1500.0, 3000.0))

    def centerline(self, x):
        x = np.asarray(x, float)
        return 1000.0 * np.sin(2 * np.pi * x / 8500.0 + 0.2) + 220.0 * np.sin(2 * np.pi * x / 3300.0 + 1.0)

    def height(self, x, y):
        x, y = np.broadcast_arrays(np.asarray(x, float), np.asarray(y, float))
        c = self.centerline(x)
        dc = np.abs(y - c)
        half = 620.0 + 120.0 * np.sin(2 * np.pi * x / 4100.0 + 0.5)
        wall = smoothstep((dc - half) / 1150.0)
        floor = 1300.0 + 0.012 * x
        rim = 1150.0 + 350.0 * smoothstep((dc - half - 1150.0) / 2500.0)
        spurs = np.zeros_like(wall)
        for xs, side, amp in ((-2900.0, 1.0, 420.0), (200.0, 1.0, 360.0), (2500.0, -1.0, 400.0), (-1200.0, -1.0, 300.0)):
            on_side = (np.sign(y - c) == side)
            spurs = spurs + amp * np.exp(-((x - xs) / 450.0) ** 2) * smoothstep((dc - half + 150.0) / 500.0) * on_side \
                * (1.0 - smoothstep((dc - half - 1500.0) / 900.0))
        # a ridge top above the north wall where the radar site sits
        spurs = spurs + 160.0 * np.exp(-((x + 900.0) / 500.0) ** 2 - ((y - 1950.0) / 450.0) ** 2)
        return floor + rim * wall + spurs + self.noise(x, y) * (0.2 + wall)


KINDS = {"canyon": Canyon, "fjord": Fjord, "valley": Valley}


def make(kind, seed=None):
    cls = KINDS[kind]
    return cls() if seed is None else cls(seed)


def make_dem(terrain, cell_m, extent_m, origin_lat=None, origin_lon=None, center_enu=(0.0, 0.0)):
    """Rasterise a synthetic terrain onto a lon/lat Dem covering a square of side extent_m centred at the nominal
    origin (+center_enu). Cell size is nominal metres at the origin latitude.

    Returns (dem, frame): frame is the EnuFrame at the nominal origin in which `terrain.height(x, y)` is defined.
    """
    lat0 = terrain.nominal_lat if origin_lat is None else origin_lat
    lon0 = terrain.nominal_lon if origin_lon is None else origin_lon
    frame = geo.EnuFrame(lat0, lon0, 0.0)
    m_lon, m_lat = frame.metres_per_degree()
    half = extent_m / 2.0
    cx, cy = center_enu
    n = int(math.ceil(extent_m / cell_m)) + 1
    west, east = lon0 + (cx - half) / m_lon, lon0 + (cx + half) / m_lon
    south, north = lat0 + (cy - half) / m_lat, lat0 + (cy + half) / m_lat
    # rows: row 0 = north
    lons = np.linspace(west, east, n)
    lats = np.linspace(north, south, n)
    LON, LAT = np.meshgrid(lons, lats)
    e, nn, _ = frame.llh_to_enu(LAT, LON, 0.0)
    z = terrain.height(e, nn)
    return Dem(west, south, east, north, z.astype(np.float32)), frame
