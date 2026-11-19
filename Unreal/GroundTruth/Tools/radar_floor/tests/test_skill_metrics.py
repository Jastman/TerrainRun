import math
import unittest

import numpy as np

import skill_metrics as SM
import skill_survey as SS
from rfloor import viewshed


def arc(radius, deg, step=1.0, start=(0.0, 0.0), sign=1):
    """Polyline heading north, then turning `deg` degrees right (sign 1) or left (-1) on a circle of `radius`."""
    th = np.radians(np.arange(0, deg + 1e-9, step))
    cx = start[0] + sign * radius
    x = cx - sign * radius * np.cos(th)
    y = start[1] + radius * np.sin(th)
    return np.stack([x, y], axis=1)


class TurnTests(unittest.TestCase):
    def test_straight_line_has_no_turn_bends_or_input(self):
        pts = np.stack([np.zeros(151), np.arange(151) * 10.0], axis=1)
        m = SM.route_metrics(pts, np.full(151, 100.0), 25.0, 20.0, 10.0)
        self.assertLess(m["abs_turn_deg"], 1.0)
        self.assertEqual(m["bends"], 0)
        self.assertEqual(m["input_share"], 0.0)
        self.assertEqual(m["decisions"], 0)

    def test_a_90_degree_arc_reads_90_degrees_and_the_right_bank(self):
        lead = np.stack([np.zeros(31), np.arange(-300, 1, 10.0)], axis=1)
        a = arc(100.0, 90.0)
        tail = np.stack([a[-1, 0] + np.arange(10, 301, 10.0), np.full(30, a[-1, 1])], axis=1)
        pts = np.vstack([lead[:-1], a, tail])
        m = SM.route_metrics(pts, np.zeros(len(pts)), 25.0, 10.0, 5.0)
        self.assertAlmostEqual(m["abs_turn_deg"], 90.0, delta=4.0)
        self.assertEqual(m["bends"], 1)
        b = m["bend_list"][0]
        self.assertAlmostEqual(abs(b["turn_deg"]), 90.0, delta=6.0)
        self.assertAlmostEqual(b["bank_deg"], SM.bank_deg(100.0, 25.0), delta=6.0)   # 32.5 deg
        self.assertEqual(m["bends_over_30deg_bank"], 1)

    def test_alternating_bends_count_as_s_curves(self):
        a = arc(120.0, 60.0, sign=1)
        d = a[-1] - a[-2]
        h = math.atan2(d[0], d[1])
        b = arc(120.0, 120.0, sign=-1)
        # rotate b to start along heading h at a[-1]
        R = np.array([[math.cos(h), math.sin(h)], [-math.sin(h), math.cos(h)]])
        b = (b @ R) + a[-1]
        pts = np.vstack([a, b[1:]])
        m = SM.route_metrics(pts, np.zeros(len(pts)), 25.0, 8.0, 5.0)
        self.assertGreaterEqual(m["s_curves"], 1)
        self.assertEqual({x["dir"] for x in m["bend_list"]}, {"L", "R"})

    def test_bank_and_radius_are_inverse(self):
        self.assertAlmostEqual(SM.bank_deg(SM.radius_for_bank(30.0, 25.0), 25.0), 30.0, places=6)
        self.assertAlmostEqual(SM.radius_for_bank(30.0, 25.0), 110.3, delta=0.2)


class VerticalTests(unittest.TestCase):
    def test_one_height_that_fits_everywhere_needs_no_change(self):
        ch, where, forced = SM.vertical_changes(np.full(50, 20.0), np.full(50, 40.0))
        self.assertEqual((ch, forced), (0, 0))

    def test_disjoint_windows_force_changes(self):
        lo = np.r_[np.full(10, 0.0), np.full(10, 50.0), np.full(10, 0.0)]
        hi = np.r_[np.full(10, 20.0), np.full(10, 80.0), np.full(10, 20.0)]
        ch, where, _ = SM.vertical_changes(lo, hi)
        self.assertEqual(ch, 2)
        self.assertEqual(where, [10, 20])

    def test_default_start_outside_the_window_costs_one_change(self):
        ch, _, _ = SM.vertical_changes(np.full(20, 20.0), np.full(20, 30.0), start=45.0)
        self.assertEqual(ch, 1)

    def test_forced_stations_are_counted_not_changed(self):
        lo = np.full(10, 20.0)
        hi = np.r_[np.full(5, 40.0), np.full(5, 10.0)]
        ch, _, forced = SM.vertical_changes(lo, hi)
        self.assertEqual((ch, forced), (0, 5))


class RealDataTests(unittest.TestCase):
    def test_the_baked_missions_score_low_and_the_racer_courses_load(self):
        snake = SM.mission_metrics("real_petrel_snake", "PETREL")
        self.assertLess(snake["abs_turn_deg_per_km"], 80)
        self.assertEqual(snake["bends_over_30deg_bank"], 0)
        self.assertEqual(snake["vertical_changes_min"], 0)
        racer = SM.racer_metrics()
        self.assertEqual(len(racer), 6)
        self.assertGreater(racer["wash_run/wing"]["bends_over_30deg_bank"], 3)


class SurveyTests(unittest.TestCase):
    def test_valley_depth_reads_a_v_valley_and_not_a_plain(self):
        x = np.arange(-1000, 1001, 10.0)
        X, Y = np.meshgrid(x, x)
        for slope, expect_deep in ((0.3, True), (0.0, False)):
            grid = viewshed.GroundGrid(-1000, -1000, 10.0, 100.0 + slope * np.abs(X))
            pts = np.stack([np.zeros(101), np.arange(-500, 501, 10.0)], axis=1)
            d = SS.valley_depth(grid, pts, SS.VALLEY["PETREL"])
            self.assertEqual(d >= 200.0, expect_deep)

    def test_pattern_prefers_a_quarter_exposed_route_with_hidden_ends(self):
        V = SS.VALLEY["PETREL"]
        good = np.r_[np.full(30, 90.0), np.full(15, 30.0), np.full(30, 90.0)]
        bad = np.full(75, 30.0)
        self.assertGreater(SS.pattern_score(good, V)[0], SS.pattern_score(bad, V)[0])
        self.assertTrue(SS.pattern_score(good, V)[1]["hidden_start"])


class WaterSurfaceTests(unittest.TestCase):
    def test_a_flat_lake_in_a_bowl_has_a_gentle_shore_and_a_lid_is_flagged(self):
        import water_surface_scan as W
        x = np.arange(-100, 101) * 10.0
        X, Y = np.meshgrid(x, x)
        h = 500.0 + 0.15 * np.hypot(X, Y)
        h = np.maximum(h, 600.0)                   # lake surface at 600 m inside a bowl
        r = W.water_check(h, 10.0, 600.0)
        self.assertGreater(r["largest_patch_km2"], 0.5)
        self.assertEqual(r["shore_step_over_30m_share"], 0.0)
        self.assertLess(r["shore_slope_median_deg"], 15.0)
        lid = h.copy()
        lid[(np.abs(X) < 300) & (np.abs(Y) < 300) & (lid > 600.0)] = 640.0
        lid[(np.abs(X) < 300) & (np.abs(Y) < 300)] = 640.0      # a flat plate 40 m above the water touching it
        r2 = W.water_check(lid, 10.0, 600.0)
        self.assertTrue(r2["flat_patches_above_water_near_shore_km2"] or r2["shore_step_over_30m_share"] > 0)


if __name__ == "__main__":
    unittest.main()
