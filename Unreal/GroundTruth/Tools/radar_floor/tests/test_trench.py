import math
import unittest

import numpy as np

from rfloor import scoring, trench, viewshed


def make_grid(f, half=1500.0, cell=10.0):
    n = int(2 * half / cell) + 1
    xs = -half + np.arange(n) * cell
    X, Y = np.meshgrid(xs, xs)
    return viewshed.GroundGrid(-half, -half, cell, f(X, Y))


def straight_canyon(w=60.0, rim=200.0, ramp=20.0):
    """Floor at 0 m for |y| < w, walls rise linearly to `rim` over `ramp` m, plateau beyond. Runs along x."""
    def f(x, y):
        return np.clip((np.abs(y) - w) / ramp, 0.0, 1.0) * rim
    return f


class MetricTests(unittest.TestCase):
    def test_width_wall_and_enclosure_of_a_straight_canyon(self):
        grid = make_grid(straight_canyon(w=60.0, rim=200.0))
        line = np.stack([np.linspace(-1000, 1000, 201), np.zeros(201)], axis=1)
        m = trench.corridor_metrics(grid, line, 20.0, reach_m=800.0)
        mid = slice(20, -20)
        # flight altitude is 20 m: the walls reach 20 m at |y| = 60 + 20 * 20/200 = 62 m
        self.assertAlmostEqual(float(np.median(m["width_left"][mid])), 62.0, delta=6.0)
        self.assertAlmostEqual(float(np.median(m["width_right"][mid])), 62.0, delta=6.0)
        self.assertAlmostEqual(float(np.median(m["width"][mid])), 124.0, delta=10.0)
        self.assertAlmostEqual(float(np.median(m["wall_left"][mid])), 180.0, delta=5.0)   # rim 200 minus altitude 20
        self.assertAlmostEqual(float(np.median(m["enclosure"][mid])), 180.0 / 124.0, delta=0.2)
        self.assertGreater(float(np.median(m["forward_blockage"][mid])), 0.6)           # walls fill the side rays of a narrow corridor
        self.assertEqual(float(np.min(m["ahead_clear_m"][mid])), 500.0)                  # but the way straight ahead is clear
        self.assertTrue(np.all(~m["open_left"][mid]) and np.all(~m["open_right"][mid]))

    def test_open_terrain_is_flagged_open_with_no_wall(self):
        grid = make_grid(lambda x, y: np.zeros_like(x))
        line = np.stack([np.linspace(-500, 500, 101), np.zeros(101)], axis=1)
        m = trench.corridor_metrics(grid, line, 40.0, reach_m=600.0)
        self.assertTrue(np.all(m["open_left"]) and np.all(m["open_right"]))
        self.assertEqual(float(m["wall_left"].max()), 0.0)
        self.assertTrue(np.all(m["width"] >= 1200.0))
        self.assertEqual(float(m["forward_blockage"].max()), 0.0)
        self.assertEqual(float(m["ahead_clear_m"].min()), 500.0)

    def test_forward_blockage_rises_at_a_bend_and_radius_is_measured(self):
        # canyon along x that turns 90 degrees at x = 0 (an L). A radius-150 arc centreline through the turn.
        def f(x, y):
            in_h = (x <= 100) & (np.abs(y) <= 80)
            in_v = (np.abs(x) <= 80) & (y <= 100) & (y >= -1500)
            return np.where(in_h | (in_v & (y <= 80) ), 0.0, 200.0)
        grid = make_grid(f, half=1500.0)
        R = 150.0
        th = np.linspace(0, math.pi / 2, 40)
        arc = np.stack([-R * np.sin(th) * 0 + (R * np.cos(th) - R) * 0, np.zeros(40)], axis=1)   # placeholder, replaced below
        straight_in = np.stack([np.linspace(-1000, -300, 71), np.zeros(71)], axis=1)
        # simple L: along y = 0 from x=-1000 to x=0, then down x = 0 (a sharp corner softened by the grid)
        down = np.stack([np.zeros(71), np.linspace(0, -700, 71)], axis=1)
        line = np.vstack([np.stack([np.linspace(-1000, 0, 101), np.zeros(101)], axis=1), down[1:]])
        m = trench.corridor_metrics(grid, line, 20.0, reach_m=500.0, smooth_sigma_m=60.0)
        approach = m["ahead_clear_m"][20:60]
        corner = m["ahead_clear_m"][95:110]
        self.assertEqual(float(approach.min()), 500.0)
        self.assertLess(float(corner.min()), 250.0)                                 # the wall ahead appears as the turn arrives
        r = m["radius"][np.isfinite(m["radius"])]
        self.assertLess(float(r.min()), 400.0)                                      # the turn is measured as a bend

    def test_local_radius_of_a_circle(self):
        t = np.linspace(0, math.pi, 120)
        pts = np.stack([300.0 * np.cos(t), 300.0 * np.sin(t)], axis=1)
        pts = trench.route_tools.resample(pts, 10.0)[0]
        r = trench.local_radius(pts, 50.0)
        self.assertAlmostEqual(float(np.nanmedian(r)), 300.0, delta=3.0)

    def test_band_run_and_verdict(self):
        grid = make_grid(straight_canyon(w=100.0, rim=300.0))
        line = np.stack([np.linspace(-1200, 1200, 241), np.zeros(241)], axis=1)
        m = trench.corridor_metrics(grid, line, 40.0, reach_m=900.0)
        band = {"width_m": [150, 400], "wall_min_m": 200, "min_bend_radius_m": 100, "required_length_m": 1200}
        res, sl = trench.best_in_band(m, band, 1200, 100)
        self.assertEqual(res["verdict"], "TRUE corridor")
        self.assertGreaterEqual(res["in_band_run_m"], 2000.0)
        narrow = {"width_m": [300, 400], "wall_min_m": 200, "min_bend_radius_m": 100, "required_length_m": 1200}
        res2, sl2 = trench.best_in_band(m, narrow, 1200, 100)
        self.assertEqual(res2["verdict"], "none")
        self.assertIsNone(sl2)
        tall = {"width_m": [150, 400], "wall_min_m": 400, "min_bend_radius_m": 100, "required_length_m": 1200}
        self.assertEqual(trench.best_in_band(m, tall, 1200, 100)[0]["verdict"], "none")

    def test_bridging_short_gaps(self):
        f = np.array([1, 1, 1, 0, 0, 1, 1, 1, 1, 0, 0, 0, 0, 1, 1], bool)
        rs = trench.runs_bridged(f, gap=2)
        self.assertEqual(rs[0], (0, 9))                           # the two-station gap is bridged, the four-station gap is not
        self.assertEqual(rs[1], (13, 2))


class FlowLineTests(unittest.TestCase):
    def test_flow_line_finds_the_valley_axis_and_sea_is_an_outlet(self):
        n = 120
        y, x = np.mgrid[0:n, 0:n].astype(float)
        axis = 60 + 12 * np.sin(y / 14.0)
        z = 3.0 * np.abs(x - axis) + 0.5 * (n - y)                  # V valley draining towards row n-1
        z[-8:, :] = 0.0                                              # sea at the bottom
        sea, level = trench.sea_mask(z)
        self.assertEqual(level, 0.0)
        paths, acc = trench.stream_paths(z, sea, 10.0, min_acc_cells=300, min_len_m=300.0)
        self.assertTrue(len(paths) >= 1)
        longest = max(paths, key=len)
        cols = np.array([c for r, c in longest]); rows = np.array([r for r, c in longest])
        self.assertGreater(len(longest), 60)
        self.assertLess(float(np.median(np.abs(cols - (60 + 12 * np.sin(rows / 14.0))))), 2.0)   # runs along the valley floor

    def test_deterministic(self):
        rng = np.random.default_rng(3)
        z = np.cumsum(np.cumsum(rng.normal(size=(60, 60)), axis=0), axis=1)
        z -= z.min()
        a = trench.stream_paths(z, np.zeros(z.shape, bool), 10.0, min_acc_cells=20, min_len_m=100.0)[0]
        b = trench.stream_paths(z, np.zeros(z.shape, bool), 10.0, min_acc_cells=20, min_len_m=100.0)[0]
        self.assertEqual(a, b)

    def test_sea_mask_none_when_no_flat_low_level(self):
        z = np.linspace(0, 1000, 10000).reshape(100, 100)
        mask, lvl = trench.sea_mask(z)
        self.assertIsNone(lvl)
        self.assertFalse(mask.any())


class CentringTests(unittest.TestCase):
    def test_centre_line_moves_a_one_sided_line_to_the_middle(self):
        grid = make_grid(straight_canyon(w=200.0, rim=300.0, ramp=20.0), half=1500.0)
        off = np.stack([np.linspace(-1000, 1000, 201), np.full(201, 120.0)], axis=1)     # hugging the north wall
        out = trench.centre_line(grid, off, 20.0, sigma_m=40.0, iters=4, reach_m=600.0)
        self.assertLess(float(np.median(np.abs(out[40:-40, 1]))), 15.0)                  # back near the axis y = 0
        self.assertAlmostEqual(float(np.mean(np.abs(trench.corridor_metrics(grid, out, 20.0, reach_m=600.0)["width_left"][40:-40]
                                                  - trench.corridor_metrics(grid, out, 20.0, reach_m=600.0)["width_right"][40:-40]))), 0.0, delta=20.0)


class ConstraintsTests(unittest.TestCase):
    def test_bands_match_the_proposal(self):
        b = {a: scoring.load_aircraft(a)["trench_band"] for a in ("LANTERN", "PETREL", "HALCYON")}
        self.assertEqual(b["LANTERN"]["width_m"], [40, 120]); self.assertEqual(b["LANTERN"]["wall_min_m"], 80)
        self.assertEqual(b["PETREL"]["width_m"], [150, 400]); self.assertEqual(b["PETREL"]["wall_min_m"], 200)
        self.assertEqual(b["PETREL"]["min_bend_radius_m"], 100)
        self.assertEqual(b["HALCYON"]["width_m"], [500, 1200]); self.assertEqual(b["HALCYON"]["min_bend_radius_m"], 500)


if __name__ == "__main__":
    unittest.main()
