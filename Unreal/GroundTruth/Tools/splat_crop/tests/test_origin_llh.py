import math
import os
import sys
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
import origin_llh  # noqa: E402


class OriginLlhTest(unittest.TestCase):
    # East = ECEF y, north = ECEF z, up = ECEF x, origin on the equator at lon 0: a local frame at (lat 0, lon 0).
    M = [0, 1, 0, 0, 0, 0, 1, 0, 1, 0, 0, 0, origin_llh.A, 0, 0, 1]

    def test_up_gives_height(self):
        lon, lat, h = origin_llh.enu_to_llh(self.M, 0, 0, 100)
        self.assertAlmostEqual(lon, 0, places=9)
        self.assertAlmostEqual(lat, 0, places=9)
        self.assertAlmostEqual(h, 100, places=6)

    def test_north_moves_latitude(self):
        _, lat, _ = origin_llh.enu_to_llh(self.M, 0, 1000, 0)
        self.assertGreater(lat, 0)
        self.assertAlmostEqual(lat, math.degrees(1000 / 6335439.0), delta=1e-3)  # meridian radius at the equator


if __name__ == "__main__":
    unittest.main()
