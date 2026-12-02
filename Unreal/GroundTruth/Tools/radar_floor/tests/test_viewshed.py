import math
import unittest

import numpy as np

from rfloor import geo, legacy, viewshed


def grid_from(f, half, cell):
    n = int(2 * half / cell) + 1
    xs = -half + np.arange(n) * cell
    X, Y = np.meshgrid(xs, xs)
    return viewshed.GroundGrid(-half, -half, cell, f(X, Y))


def wall(x, y, base=100.0, crest=50.0, xw=200.0, sigma=30.0):
    return base + crest * np.exp(-((x - xw) / sigma) ** 2)


class KnownPointTests(unittest.TestCase):
    """Radar at x = -200 (ground 100 m, antenna 5 m); a smooth ridge crest 50 m high at x = +200 (d = 400 m)."""

    def setUp(self):
        self.grid = grid_from(wall, 1200.0, 5.0)
        self.radar = (-200.0, 0.0)
        self.antenna = 105.0

    def _expected_floor(self, d):
        # independent dense 1-D evaluation of the analytic profile
        s = np.arange(0.05, d - 0.05, 0.05)
        g = wall(self.radar[0] + s, 0.0)
        return self.antenna + np.max((g - self.antenna) / s) * d

    def test_masked_point_is_below_the_floor(self):
        x = 600.0                                   # behind the ridge, d = 800 m
        d = x - self.radar[0]
        floor = viewshed.compute_floor(self.grid, self.radar, self.antenna, x, 0.0, wall(x, 0.0), r_eff=math.inf)
        self.assertAlmostEqual(float(floor), self._expected_floor(d), delta=1.0)
        self.assertGreater(float(floor), 190.0)     # about 195 m: well above the 100 m ground behind the ridge
        self.assertFalse(bool(viewshed.is_visible(self.grid, self.radar, self.antenna, x, 0.0, 150.0, r_eff=math.inf)))
        self.assertFalse(bool(viewshed.is_visible(self.grid, self.radar, self.antenna, x, 0.0, 101.0, r_eff=math.inf)))

    def test_exposed_point_is_above_the_floor(self):
        self.assertTrue(bool(viewshed.is_visible(self.grid, self.radar, self.antenna, x := 600.0, 0.0, 250.0, r_eff=math.inf)))
        # in front of the ridge the ground itself is visible: the effective floor is the ground
        floor = viewshed.compute_floor(self.grid, self.radar, self.antenna, 0.0, 0.0, 100.0, r_eff=math.inf)
        self.assertEqual(float(floor), 100.0)
        self.assertTrue(bool(viewshed.is_visible(self.grid, self.radar, self.antenna, 0.0, 0.0, 100.5, r_eff=math.inf)))

    def test_floor_never_below_ground_and_clamp_flag(self):
        tx = np.linspace(-190, 1100, 50)
        ground = wall(tx, 0.0)
        eff = viewshed.compute_floor(self.grid, self.radar, self.antenna, tx, np.zeros_like(tx), ground, r_eff=math.inf)
        raw = viewshed.compute_floor(self.grid, self.radar, self.antenna, tx, np.zeros_like(tx), ground, r_eff=math.inf,
                                     clamp_to_ground=False)
        self.assertTrue(np.all(eff >= ground))
        self.assertTrue(np.all(eff >= raw))

    def test_target_beside_the_ridge_is_exposed(self):
        # the ridge runs north-south and is infinite in y in this grid, so use a short ridge for the lateral case
        def short_wall(x, y):
            return 100.0 + 50.0 * np.exp(-((x - 200.0) / 30.0) ** 2 - (y / 80.0) ** 2)
        g = grid_from(short_wall, 1200.0, 5.0)
        hidden = viewshed.compute_floor(g, self.radar, self.antenna, 600.0, 0.0, 100.0, r_eff=math.inf)
        beside = viewshed.compute_floor(g, self.radar, self.antenna, 600.0, 600.0, 100.0, r_eff=math.inf)
        self.assertGreater(float(hidden), 150.0)
        self.assertEqual(float(beside), 100.0)


class CurvatureTests(unittest.TestCase):
    def test_flat_earth_flat_ground_is_fully_exposed(self):
        g = grid_from(lambda x, y: np.full(x.shape, 0.0), 6000.0, 50.0)
        tx = np.array([500.0, 3000.0, 8000.0 - 2000.0])
        f = viewshed.compute_floor(g, (-5000.0, 0.0), 2.0, tx, np.zeros(3), np.zeros(3), r_eff=math.inf)
        np.testing.assert_array_equal(f, 0.0)

    def test_radar_horizon_on_a_curved_earth(self):
        # a 2 m antenna over flat ground sees the ground out to sqrt(2 R h) = 5.05 km. A target on the ground at
        # 8 km is below the horizon: the analytic floor there is (d - sqrt(2 R h))^2 / (2 R) = 0.683 m above ground.
        g = grid_from(lambda x, y: np.full(x.shape, 0.0), 6500.0, 25.0)
        R = geo.EARTH_RADIUS_M
        d = 8000.0
        expect = (d - math.sqrt(2 * R * 2.0)) ** 2 / (2 * R)
        f = viewshed.compute_floor(g, (-6000.0, 0.0), 2.0, np.array([2000.0]), np.zeros(1), np.zeros(1), r_eff=R, step_m=5.0)
        self.assertAlmostEqual(float(f[0]), expect, delta=0.03)
        self.assertGreater(float(f[0]), 0.5)
        # inside the horizon the ground is visible, with curvature too
        near = viewshed.compute_floor(g, (-6000.0, 0.0), 2.0, np.array([-2000.0]), np.zeros(1), np.zeros(1), r_eff=R)
        self.assertEqual(float(near[0]), 0.0)

    def test_refraction_extends_the_horizon(self):
        g = grid_from(lambda x, y: np.full(x.shape, 0.0), 6500.0, 25.0)
        R = geo.EARTH_RADIUS_M
        args = (g, (-6000.0, 0.0), 2.0, np.array([2000.0]), np.zeros(1), np.zeros(1))
        plain = float(viewshed.compute_floor(*args, r_eff=R, step_m=5.0)[0])
        refracted = float(viewshed.compute_floor(*args, r_eff=geo.effective_radius(R, 0.25), step_m=5.0)[0])
        self.assertLess(refracted, plain)

    def test_curvature_raises_a_ridge_shadow_by_d_times_d_minus_s_over_2R(self):
        # radar at x = -5000 (antenna 5 m over 0 m ground), ridge crest 30 m at x = 0 (s = 5 km), target at x = +5000
        # (d = 10 km). Flat earth: floor = 5 + (30 - 5) / 5000 * 10000 = 55 m. Curved earth: the ridge top drops
        # s^2/2R in the tangent frame and the floor is lifted d^2/2R on the way back, so the net change is
        # d (d - s) / 2R = 3.92 m.
        def ridge(x, y):
            return 30.0 * np.exp(-(x / 40.0) ** 2)
        g = grid_from(ridge, 5600.0, 10.0)
        args = (g, (-5000.0, 0.0), 5.0, np.array([5000.0]), np.zeros(1), np.zeros(1))
        flat = float(viewshed.compute_floor(*args, r_eff=math.inf, step_m=2.0)[0])
        curved = float(viewshed.compute_floor(*args, r_eff=geo.EARTH_RADIUS_M, step_m=2.0)[0])
        R = geo.EARTH_RADIUS_M
        self.assertAlmostEqual(flat, 55.0, delta=1.5)
        self.assertAlmostEqual(curved - flat, 10000.0 * 5000.0 / (2 * R), delta=0.3)


class DeterminismAndGapsTests(unittest.TestCase):
    def test_deterministic_and_chunk_independent(self):
        def f(x, y):
            return 100 + 40 * np.sin(x / 90.0) * np.cos(y / 130.0) + 0.02 * x
        g = grid_from(f, 800.0, 10.0)
        X, Y = np.meshgrid(np.arange(-700, 700, 17.0), np.arange(-700, 700, 17.0))
        a = viewshed.horizon_slope(g, (-300.0, 120.0), 130.0, X, Y)[0]
        b = viewshed.horizon_slope(g, (-300.0, 120.0), 130.0, X, Y)[0]
        c = viewshed.horizon_slope(g, (-300.0, 120.0), 130.0, X, Y, budget=20_000)[0]      # tiny chunks
        np.testing.assert_array_equal(a, b)
        np.testing.assert_array_equal(a, c)

    def test_ray_step_converges(self):
        def f(x, y):
            return 100 + 40 * np.sin(x / 90.0) * np.cos(y / 130.0)
        g = grid_from(f, 800.0, 10.0)
        X, Y = np.meshgrid(np.arange(-700, 700, 23.0), np.arange(-700, 700, 23.0))
        gr = g.sample(X, Y)
        a = viewshed.compute_floor(g, (-300.0, 120.0), 130.0, X, Y, gr, r_eff=math.inf, step_m=5.0)
        b = viewshed.compute_floor(g, (-300.0, 120.0), 130.0, X, Y, gr, r_eff=math.inf, step_m=1.25)
        self.assertLess(float(np.abs(a - b).max()), 1.0)

    def test_every_cell_gets_a_value_where_the_old_azimuth_sweep_leaves_holes(self):
        # 10 m cells, 5.5 km range: the old 1440-azimuth sweep has about 24 m arc spacing at the edge
        g = grid_from(lambda x, y: 20.0 * np.sin(x / 400.0) * np.cos(y / 500.0), 5500.0, 10.0)
        old = legacy.radial_sweep_agl(g, (0.0, 0.0), 18.0, 5400.0)
        X, Y = np.meshgrid(g.x0 + np.arange(g.nx) * g.cell, g.y0 + np.arange(g.ny) * g.cell)
        within = np.hypot(X, Y) <= 5400.0
        holes_old = int(np.isnan(old[within]).sum())
        sub = within & (((np.arange(g.nx)[None, :] + np.arange(g.ny)[:, None]) % 7) == 0)        # a thinned subset keeps it fast
        m, d = viewshed.horizon_slope(g, (0.0, 0.0), 18.0, X[sub], Y[sub])
        self.assertGreater(holes_old, 1000)             # the old method leaves thousands of untouched cells
        self.assertTrue(np.all(np.isfinite(d)))
        self.assertEqual(int(np.isnan(m).sum()), 0)     # ours has a value (a slope or -inf = unobstructed) for every cell


if __name__ == "__main__":
    unittest.main()
