import tempfile
import unittest
from pathlib import Path

import numpy as np

from rfloor import geo, mission, sampler
from .helpers import WallTerrain, mission_cfg, write_dem_file, NOMINAL_LAT, NOMINAL_LON


class SamplerTests(unittest.TestCase):
    def test_margin_sign_and_exposure(self):
        with tempfile.TemporaryDirectory() as td:
            t = Path(td)
            write_dem_file(WallTerrain(), t / "w.fobhgt", 5.0, 1700.0)
            mission.build(mission_cfg("w", t / "w.fobhgt", 1000.0, 10.0, (-200.0, 0.0), 5.0, mesh_cell=20.0), t / "out")
            s = sampler.FloorSampler(t / "out", "w")
            f = geo.EnuFrame(NOMINAL_LAT, NOMINAL_LON, 0.0)
            lat, lon, _ = f.enu_to_llh(np.array([400.0, -100.0, 5000.0]), np.zeros(3), 0.0)
            floor_agl = s.floor_agl(lon, lat)
            self.assertGreater(floor_agl[0], 50.0)               # behind the ridge: must be high to be seen
            self.assertAlmostEqual(float(floor_agl[1]), 0.0, places=3)   # in front of it: visible at ground level
            self.assertTrue(np.isnan(floor_agl[2]))              # outside the box
            m = s.margin(lon, lat, s.ground_abs(lon, lat) + 20.0)
            self.assertLess(float(m[0]), 0.0)                    # hidden
            self.assertGreater(float(m[1]), 0.0)                 # seen


if __name__ == "__main__":
    unittest.main()
