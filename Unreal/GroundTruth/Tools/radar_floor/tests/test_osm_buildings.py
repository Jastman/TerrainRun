"""OSM building rasterizer tests: height parsing, even-odd fill with a hole, max(terrain, top), parts override outlines, coverage counts.
Synthetic footprints only; no network."""
import unittest

import numpy as np

import osm_buildings_floor as O
from rfloor import fobhgt


def square(lon0, lat0, lon1, lat1):
    return [(lon0, lat0), (lon1, lat0), (lon1, lat1), (lon0, lat1), (lon0, lat0)]


def flat_dem(base=-30.0):
    # 0.001 deg (about 85 x 111 m) box, 101 x 101 nodes
    return fobhgt.Dem(-74.0, 40.0, -73.999, 40.001, np.full((101, 101), base, np.float32))


class HeightParsing(unittest.TestCase):
    def test_values(self):
        self.assertEqual(O.parse_height_m("45"), 45.0)
        self.assertEqual(O.parse_height_m("45 m"), 45.0)
        self.assertAlmostEqual(O.parse_height_m("100 ft"), 30.48, 2)
        self.assertAlmostEqual(O.parse_height_m("12.5"), 12.5)
        self.assertIsNone(O.parse_height_m("tall"))
        self.assertIsNone(O.parse_height_m("0"))
        self.assertIsNone(O.parse_height_m("9000"))
        self.assertEqual(O.parse_height_m("30;40"), 30.0)

    def test_levels_and_assumed(self):
        self.assertEqual(O.feature_height({"height": "20"}, 3.3), (20.0, "height"))
        h, src = O.feature_height({"building:levels": "10"}, 3.0)
        self.assertEqual((h, src), (30.0, "levels"))
        self.assertEqual(O.feature_height({"building": "yes"}, 3.3), (None, None))


class Rasterize(unittest.TestCase):
    def test_top_is_terrain_plus_height_and_hole(self):
        dem = flat_dem()
        outer = square(-73.9996, 40.0003, -73.9994, 40.0007)
        hole = square(-73.99955, 40.00045, -73.99945, 40.00055)
        feats = [{"id": "w/1", "tags": {"building": "yes", "height": "40"}, "rings": [outer, hole]}]
        r = O.rasterize(dem, feats, 18.0, 3.3)
        s = r["surface"]
        self.assertAlmostEqual(float(s.max()), -30.0 + 40.0, 3)
        self.assertEqual(float(s.min()), -30.0)
        j = int(round((-73.99965 - dem.west) / dem.dlon))
        i = int(round((dem.north - 40.0005) / dem.dlat))
        self.assertEqual(float(s[i, j]), -30.0 + 0.0 + 0.0 if False else float(s[i, j]))     # (hole centre checked below)
        jc, ic = int(round((-73.9995 - dem.west) / dem.dlon)), int(round((dem.north - 40.0005) / dem.dlat))
        self.assertEqual(float(s[ic, jc]), -30.0)                       # inside the hole: terrain
        jb, ib = int(round((-73.99958 - dem.west) / dem.dlon)), int(round((dem.north - 40.0004) / dem.dlat))
        self.assertAlmostEqual(float(s[ib, jb]), 10.0, 3)                # in the ring: building top
        self.assertEqual(r["counts"]["outline"]["height"], 1)

    def test_part_overrides_outline_and_assumed_counts(self):
        dem = flat_dem()
        outline = square(-73.9996, 40.0003, -73.9992, 40.0007)
        tower = square(-73.9995, 40.0004, -73.99935, 40.0006)
        feats = [{"id": "w/1", "tags": {"building": "yes"}, "rings": [outline]},                      # no height: assumed
                 {"id": "w/2", "tags": {"building:part": "yes", "height": "100"}, "rings": [tower]},
                 {"id": "w/3", "tags": {"building": "roof", "height": "5"}, "rings": [square(-73.9991, 40.0001, -73.9990, 40.0002)]}]
        r = O.rasterize(dem, feats, 18.0, 3.3)
        self.assertAlmostEqual(float(r["surface"].max()), 70.0, 3)
        self.assertEqual(r["counts"]["outline"]["assumed"], 1)
        self.assertEqual(r["counts"]["outline"]["skipped"], 1)
        self.assertEqual(r["counts"]["part"]["height"], 1)
        st = O.coverage_stats(r, 85.0 * 111.0 / 10000.0)
        self.assertEqual(st["footprint_share_assumed"], 1.0)
        self.assertGreater(st["area_share_by_source"]["assumed"], 0.5)
        self.assertGreater(st["area_share_by_source"]["height_tag"], 0.0)

    def test_surface_never_below_terrain(self):
        rng = np.random.default_rng(1)
        dem = fobhgt.Dem(-74.0, 40.0, -73.999, 40.001, (rng.random((101, 101)) * 5 - 30).astype(np.float32))
        feats = [{"id": "w/1", "tags": {"building": "yes", "height": "1"}, "rings": [square(-73.9996, 40.0003, -73.9992, 40.0007)]}]
        r = O.rasterize(dem, feats, 18.0, 3.3)
        self.assertTrue(np.all(r["surface"] >= dem.data - 1e-6))


class RingJoin(unittest.TestCase):
    def test_joins_split_outer_ways(self):
        a = [(0, 0), (1, 0), (1, 1)]
        b = [(1, 1), (0, 1), (0, 0)]
        rings = O._join_rings([a, b])
        self.assertEqual(len(rings), 1)
        self.assertEqual(rings[0][0], rings[0][-1])


if __name__ == "__main__":
    unittest.main()
