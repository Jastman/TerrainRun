"""Read a built mission floor and answer the gameplay questions (the Python twin of the C++ margin query).

  s = FloorSampler(dir, "synthetic_petrel")
  s.floor_abs(lon, lat)            absolute elevation of the radar shadow boundary (m, ellipsoidal), NaN outside the box
  s.ground_abs(lon, lat)           terrain elevation from the same source
  s.floor_agl(lon, lat)            floor - ground (m): how high above the ground something must be to be seen
                                   (this is the `exposure_m` a facility generator can use; 0 = visible at ground level)
  s.margin(lon, lat, alt_abs)      alt_abs - floor (m): negative = hidden, positive = seen; NaN outside the box

Bilinear on the baked rasters exactly like FFOBHeightGrid::Sample (see fobhgt.Dem.sample). Inputs and outputs are arrays
or scalars. The floor is terrain masking only; apply the radar range (header radar.max_range_m) in game logic.
"""
import json
from pathlib import Path

import numpy as np

from . import fobhgt


class FloorSampler:
    def __init__(self, directory, mission_id):
        d = Path(directory)
        self.header = json.loads((d / ("%s_floor.json" % mission_id)).read_text())
        self.floor = fobhgt.read(d / self.header["rasters"]["floor"]["file"])
        self.ground = fobhgt.read(d / self.header["rasters"]["ground"]["file"])

    def floor_abs(self, lon, lat):
        return self.floor.sample(lon, lat)

    def ground_abs(self, lon, lat):
        return self.ground.sample(lon, lat)

    def floor_agl(self, lon, lat):
        return self.floor.sample(lon, lat) - self.ground.sample(lon, lat)

    def margin(self, lon, lat, alt_abs):
        return np.asarray(alt_abs, float) - self.floor.sample(lon, lat)
