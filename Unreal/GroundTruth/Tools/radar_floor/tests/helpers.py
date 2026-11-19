"""Shared helpers for the radar-floor tests."""
import json
import tempfile
from pathlib import Path

import numpy as np

from rfloor import fobhgt, geo, synthetic

NOMINAL_LAT, NOMINAL_LON = 45.0, 7.0


class WallTerrain(synthetic.SyntheticTerrain):
    """Flat ground at `base` m with a smooth north-south ridge (gaussian across x). SYNTHETIC test terrain."""
    name = "wall"
    box_m = 1200.0

    def __init__(self, base=100.0, crest=50.0, x_wall=200.0, sigma=30.0):
        self.base, self.crest, self.x_wall, self.sigma = base, crest, x_wall, sigma

    def height(self, x, y):
        x, y = np.broadcast_arrays(np.asarray(x, float), np.asarray(y, float))
        return self.base + self.crest * np.exp(-((x - self.x_wall) / self.sigma) ** 2)


class FlatTerrain(synthetic.SyntheticTerrain):
    name = "flat"
    box_m = 1000.0

    def __init__(self, base=100.0):
        self.base = base

    def height(self, x, y):
        x, y = np.broadcast_arrays(np.asarray(x, float), np.asarray(y, float))
        return np.full(x.shape, self.base)


def write_dem_file(terrain, path, cell_m, extent_m):
    dem, frame = synthetic.make_dem(terrain, cell_m, extent_m, NOMINAL_LAT, NOMINAL_LON)
    fobhgt.write(path, dem)
    return dem, frame


def mission_cfg(mid, dem_path, size_m, cell_m, radar_enu, ant_h, earth_radius_m=None, mesh_cell=None, **extra):
    cfg = {"mission_id": mid, "aircraft_id": "TEST", "illustrative": True,
           "terrain": {"kind": "fobhgt1", "path": str(dem_path)},
           "box": {"size_m": size_m, "cell_m": cell_m, "center_lat": NOMINAL_LAT, "center_lon": NOMINAL_LON},
           "radar": {"lat": None, "lon": None, "antenna_height_m": ant_h},
           "curvature": {"earth_radius_m": earth_radius_m, "refraction_k": 0.0},
           "mesh": {"cell_m": mesh_cell or cell_m, "lod_factor": 4, "agl_ref_m": 100}}
    frame = geo.EnuFrame(NOMINAL_LAT, NOMINAL_LON, 0.0)
    lat, lon, _ = frame.enu_to_llh(radar_enu[0], radar_enu[1], 0.0)
    cfg["radar"].update(lat=float(lat), lon=float(lon))
    cfg.update(extra)
    return cfg
