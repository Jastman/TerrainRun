import json
import math
import unittest

import numpy as np

from rfloor import geo, mission, scoring, synthetic


def synthetic_grid(kind, cell):
    terr = synthetic.make(kind)
    dem, frame = synthetic.make_dem(terr, cell, terr.box_m * 1.25)
    half = terr.box_m / 2.0
    grid = mission._work_grid(dem, frame, (-half, -half, half, half), cell, geo.EARTH_RADIUS_M)
    return terr, frame, grid


class HelperTests(unittest.TestCase):
    def test_runs(self):
        self.assertEqual(scoring.runs([False, True, True, False, True]), [(1, 2), (4, 1)])
        self.assertEqual(scoring.runs([True, True]), [(0, 2)])
        self.assertEqual(scoring.runs([False, False]), [])

    def test_min_bend_radius(self):
        t = np.linspace(0, math.pi, 200)
        circle = np.stack([500.0 * np.cos(t), 500.0 * np.sin(t)], 1)
        self.assertAlmostEqual(scoring.min_bend_radius(circle, 60.0), 500.0, delta=1.0)
        line = np.stack([np.linspace(0, 1000, 50), np.zeros(50)], 1)
        self.assertTrue(math.isinf(scoring.min_bend_radius(line, 40.0)))
        tight = np.stack([100.0 * np.cos(t), 100.0 * np.sin(t)], 1)
        self.assertAlmostEqual(scoring.min_bend_radius(tight, 30.0), 100.0, delta=1.0)

    def test_aircraft_constraints_file_matches_the_brief(self):
        L, H, P, N = (scoring.load_aircraft(a) for a in ("LANTERN", "HALCYON", "PETREL", "MOTH"))
        self.assertEqual((L["route_length_m"], P["route_length_m"], H["route_length_m"]), (700, 1500, 8000))
        self.assertEqual(H["min_bend_radius_m"], 500)       # wider than about 500 m after the retune (not 1.5 km or 6 km)
        self.assertEqual(L["min_bend_radius_m"], 0)
        self.assertEqual(P["min_bend_radius_m"], 50)
        for ac in (L, H, P, N):
            for key in ("route_step_m", "fly_agl_m", "radar_standoff_m", "search_cell_m", "route_length_tolerance"):
                self.assertIn(key, ac)
        with self.assertRaises(KeyError):
            scoring.load_aircraft("NOPE")


class ScoringOnSyntheticTerrainTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.ac = scoring.load_aircraft("HALCYON")
        cls.terr, cls.frame, cls.grid = synthetic_grid("valley", 100.0)
        cls.res = scoring.rank_candidates(cls.grid, cls.ac, cls.frame, geo.EARTH_RADIUS_M, seed=3, n_routes=20, n_radars=10, top_k=3)

    def test_routes_respect_length_and_bend_radius(self):
        ac = dict(self.ac)
        routes = scoring.propose_routes(self.grid, 8000.0, 50.0, 500.0, 6, 3, 200.0, valley_scale_m=1000.0)
        self.assertGreaterEqual(len(routes), 2)
        for r in routes:
            self.assertAlmostEqual(scoring.polyline_length(r), 8000.0, delta=60.0)
            self.assertGreaterEqual(scoring.min_bend_radius(r, 125.0), 0.95 * 500.0)

    def test_ranking_returns_admissible_ordered_candidates(self):
        top = self.res["top"]
        self.assertGreaterEqual(len(top), 1)
        self.assertEqual([c["rank"] for c in top], list(range(1, len(top) + 1)))
        self.assertEqual([c["score"] for c in top], sorted((c["score"] for c in top), reverse=True))
        for c in top:
            self.assertTrue(all(c["checks"].values()))
            self.assertGreaterEqual(c["min_bend_radius_m"], 0.95 * 500.0)
            self.assertAlmostEqual(c["route_length_m"], 8000.0, delta=800.0)
            self.assertGreaterEqual(c["masked_runs"], 1)
            self.assertGreater(c["exposed_fraction"], 0.0)
            self.assertLess(c["exposed_fraction"], 1.0)

    def test_deterministic(self):
        again = scoring.rank_candidates(self.grid, self.ac, self.frame, geo.EARTH_RADIUS_M, seed=3, n_routes=20, n_radars=10, top_k=3)
        self.assertEqual(json.dumps(self.res, sort_keys=True), json.dumps(again, sort_keys=True))

    def test_an_exposed_site_scores_below_a_masking_site_on_the_same_route(self):
        terr, ac = self.terr, self.ac
        x, y = terr.route(50.0)
        route = np.stack([x, y], 1)
        good = scoring.score_pair(self.grid, terr.radar_enu, terr.antenna_height_m, route, ac, geo.EARTH_RADIUS_M)
        # a radar standing on the valley floor beside the route sees (almost) all of it: fraction near 1, nothing masked
        mid = route[len(route) // 2]
        floor_site = (float(mid[0]), float(mid[1]) + 60.0)
        bad = scoring.score_pair(self.grid, floor_site, terr.antenna_height_m, route, ac, geo.EARTH_RADIUS_M)
        self.assertGreater(good["score"], bad["score"])
        self.assertGreater(bad["exposed_fraction"], good["exposed_fraction"])
        self.assertTrue(good["checks"]["length_ok"] and good["checks"]["bend_ok"])

    def test_a_route_that_breaks_the_bend_limit_scores_zero(self):
        terr = self.terr
        t = np.linspace(0, math.pi, 160)
        tight = np.stack([-1500 + 200.0 * np.cos(t) * 1.0, 200.0 * np.sin(t)], 1)       # 200 m radius, HALCYON needs 500
        r = scoring.score_pair(self.grid, terr.radar_enu, terr.antenna_height_m, tight, self.ac, geo.EARTH_RADIUS_M)
        self.assertFalse(r["checks"]["bend_ok"])
        self.assertEqual(r["score"], 0.0)


class PerAircraftTests(unittest.TestCase):
    def test_lantern_and_petrel_find_candidates_on_their_terrain(self):
        for ac_id, kind, cell in (("LANTERN", "canyon", 4.0), ("PETREL", "fjord", 10.0)):
            ac = scoring.load_aircraft(ac_id)
            terr, frame, grid = synthetic_grid(kind, cell)
            res = scoring.rank_candidates(grid, ac, frame, geo.EARTH_RADIUS_M, seed=1, n_routes=24, n_radars=12, top_k=2)
            self.assertGreaterEqual(len(res["top"]), 1, ac_id)
            self.assertAlmostEqual(res["top"][0]["route_length_m"], ac["route_length_m"], delta=0.1 * ac["route_length_m"])


if __name__ == "__main__":
    unittest.main()
