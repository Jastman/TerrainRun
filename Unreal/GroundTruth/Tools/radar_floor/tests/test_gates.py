"""Gates (schema groundtruth.gates/1): the pass test, the aircraft limits, and gate generation and spacing on synthetic terrain.
Everything is ILLUSTRATIVE and synthetic here: a sinuous route over made-up ground with a made-up radar floor."""
import json
import math
import re
import unittest
from pathlib import Path

import numpy as np

from rfloor import gates, geo

HERE = Path(__file__).resolve().parent.parent
GT_AIRCRAFT_CPP = HERE.parent.parent / "Source" / "GroundTruth" / "Flight" / "GTAircraft.cpp"


def synthetic_route(length=1500.0, step=10.0, amp=130.0, wave=800.0):
    s = np.arange(0.0, length + 1e-9, step)
    xy = np.stack([amp * np.sin(s / wave * 2 * math.pi), s], axis=1)
    return s, xy


def ground_fn(xy):
    xy = np.asarray(xy, float)
    return 300.0 + 28.0 * np.sin(xy[..., 1] / 230.0) + 0.02 * xy[..., 0] + 14.0 * np.exp(-((xy[..., 1] - 700.0) / 90.0) ** 2)


def floor_fn(xy):
    """Radar floor above the ground: high (hidden) at both ends, a low saddle at 560 to 900 m and 1150 to 1250 m."""
    xy = np.asarray(xy, float)
    y = xy[..., 1]
    agl = 90.0 - 52.0 * np.exp(-((y - 730.0) / 120.0) ** 2) - 40.0 * np.exp(-((y - 1200.0) / 60.0) ** 2) + 0.05 * np.abs(xy[..., 0])
    return ground_fn(xy) + agl


def make_design(count=None):
    s, xy = synthetic_route()
    rt = gates.RouteLine(s, xy, ground_fn(xy))
    limits = gates.flight_limits("PETREL", 28.0)
    res = gates.design_gates(rt, ground_fn, floor_fn, limits, count=count)
    return rt, limits, res


class TestLimits(unittest.TestCase):
    def test_limits_match_the_aircraft_source_read_only(self):
        lim = gates.flight_limits("PETREL")
        self.assertEqual(lim["speed_mps"], 28.0)
        self.assertAlmostEqual(lim["max_bank_deg"], math.degrees(0.85), delta=0.1)
        self.assertGreater(lim["design_min_radius_m"], lim["min_radius_m"])
        # radius at 28 m/s: v^2 / (g tan bank) = 70.2 m at the 48.7 deg limit
        self.assertAlmostEqual(lim["min_radius_m"], 784.0 / (9.81 * math.tan(0.85)), delta=0.2)
        if GT_AIRCRAFT_CPP.exists():
            text = GT_AIRCRAFT_CPP.read_text()
            petrel = text[text.index("FGTAircraftSpec MakePetrel()"):text.index("FGTAircraftSpec MakeHalcyonLegacy()")]
            self.assertAlmostEqual(float(re.search(r"MaxBankRadians = ([0-9.]+)", petrel).group(1)), 0.85)
            self.assertEqual(float(re.search(r"TurnRateDegPerSec = ([0-9.]+)", petrel).group(1)), lim["max_turn_rate_dps"])
            self.assertEqual(float(re.search(r"MaxClimbMps = ([0-9.]+)", petrel).group(1)), lim["max_climb_mps"])
            self.assertEqual(float(re.search(r"MinAglM = ([0-9.]+)", petrel).group(1)), lim["assist_min_agl_m"])

    def test_no_limits_for_an_aircraft_without_them(self):
        with self.assertRaises(KeyError):
            gates.flight_limits("MOTH")  # LANTERN got its flight_limits on 2026-11-18; MOTH (spare) still has none


class TestPassTest(unittest.TestCase):
    """The old project's SegmentPassesGate cases, plus the closest-approach clamp."""

    def test_old_project_cases(self):
        self.assertTrue(gates.segment_passes_gate([-500, 0, 0], [500, 0, 0], [0, 3, 0], 4.0))        # a fast segment passes
        self.assertFalse(gates.segment_passes_gate([-500, 0, 0], [500, 0, 0], [0, 5, 0], 4.0))       # a wide one misses

    def test_closest_approach_is_clamped_to_the_segment(self):
        self.assertFalse(gates.segment_passes_gate([0, 0, 0], [10, 0, 0], [40, 0, 0], 18.0))         # beyond the end
        self.assertTrue(gates.segment_passes_gate([0, 0, 0], [30, 0, 0], [40, 0, 0], 18.0))          # end within 18 m
        self.assertTrue(gates.segment_passes_gate([5, 5, 5], [5, 5, 5], [5, 5, 20], 18.0))           # a zero-length segment
        self.assertFalse(gates.segment_passes_gate([0, 0, 0], [100, 0, 0], [50, 0, 19.0], 18.0))     # 3-D: above the sphere

    def test_path_passes_gates_in_order(self):
        g = [{"position_enu_m": [0, 100, 0], "radius_m": 18.0}, {"position_enu_m": [0, 300, 0], "radius_m": 18.0}]
        line = np.array([[0, 0, 0], [0, 200, 0], [0, 400, 0.0]])
        self.assertEqual(gates.path_passes_gates(line, g), [0, 1])
        self.assertEqual(gates.path_passes_gates(line + [30, 0, 0], g), [])


class TestGateGeneration(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.rt, cls.limits, cls.res = make_design()
        cls.frame = geo.EnuFrame(45.0, 7.0, 300.0)
        cls.doc = gates.build_document("synthetic_gates", "PETREL", cls.frame, cls.rt, cls.res, ground_fn, floor_fn, cls.limits)

    def test_count_and_spacing(self):
        g = self.doc["gates"]
        self.assertTrue(5 <= len(g) <= 7)
        s = [x["s_m"] for x in g]
        self.assertGreaterEqual(s[0], 120.0 - 1e-6)
        self.assertLessEqual(s[-1], self.rt.length - 90.0 + 1e-6)
        for a, b in zip(s[:-1], s[1:]):
            self.assertGreaterEqual(b - a, 150.0 - 1e-6)
            self.assertLessEqual(b - a, 300.0 + 1e-6)
        self.assertEqual([x["id"] for x in g], list(range(1, len(g) + 1)))
        self.assertEqual(gates.validate_document(self.doc, self.limits), [])

    def test_every_gate_is_hidden_by_four_metres(self):
        for x in self.doc["gates"]:
            xy = np.array([[x["position_enu_m"][0], x["position_enu_m"][1]]])
            self.assertGreaterEqual(x["hidden_margin_m"], 4.0)
            # independent check against the synthetic floor at the gate's own horizontal position (design frame)
            self.assertGreaterEqual(float(floor_fn(xy)[0]) - (float(ground_fn(xy)[0]) + x["height_agl_m"]), 4.0 - 0.05)
            self.assertEqual(x["radius_m"], 18.0)
            self.assertGreaterEqual(x["height_agl_m"], self.limits["assist_min_agl_m"])

    def test_line_through_gates_respects_the_aircraft_limits(self):
        line = self.doc["line"]
        self.assertLessEqual(line["bank_max_deg"], self.limits["design_bank_deg"] + 0.2)
        self.assertLessEqual(line["turn_rate_max_dps"], self.limits["max_turn_rate_dps"])
        self.assertLessEqual(line["climb_rate_max_mps"], self.limits["max_climb_mps"])
        self.assertGreaterEqual(line["agl_min_m"], self.limits["assist_min_agl_m"])
        self.assertEqual(line["exposed_samples"], 0)                      # the best line stays hidden
        for g in self.doc["gates"]:
            self.assertLessEqual(g["bank_to_next_deg"], self.limits["design_bank_deg"] + 0.2)

    def test_the_best_line_passes_its_gates_and_a_shifted_one_does_not(self):
        summ = gates.line_summary(self.res["chain"], self.res["tangents"], ground_fn, floor_fn, self.limits)
        design = summ["line_points_enu_design"]
        # gates carry the true 3-D mesh position (up includes curvature); compare in the design frame
        centres = []
        for c in self.res["picked"]:
            centres.append([c["xy"][0], c["xy"][1], c["ground"] + c["height"]])
        gl = [{"position_enu_m": c, "radius_m": 18.0} for c in centres]
        self.assertEqual(gates.path_passes_gates(design, gl), list(range(len(gl))))
        self.assertEqual(gates.path_passes_gates(design + [45.0, 0, 0], gl), [])

    def test_gates_vary_in_offset_and_height_and_the_line_has_crests_and_drops(self):
        g = self.doc["gates"]
        offs = [x["offset_m"] for x in g]
        hs = [x["height_agl_m"] for x in g]
        self.assertGreaterEqual(max(offs) - min(offs), 20.0)
        self.assertGreaterEqual(max(hs) - min(hs), 8.0)
        alt = [x["height_abs_m"] for x in g]
        steps = np.diff(alt)
        self.assertTrue((steps > 0).any() and (steps < 0).any())          # at least one climb and one drop between gates

    def test_schema_fields_and_positions(self):
        d = self.doc
        self.assertEqual(d["schema"], "groundtruth.gates/1")
        for x in d["gates"]:
            for key in ("id", "s_m", "offset_m", "height_agl_m", "radius_m", "position_enu_m", "forward_unit"):
                self.assertIn(key, x)
            self.assertEqual(len(x["position_enu_m"]), 3)
            self.assertAlmostEqual(float(np.linalg.norm(x["forward_unit"])), 1.0, delta=1e-3)
            # position is the true point in the mesh frame: converting back gives the stated lon/lat and absolute height
            lat, lon, h = self.frame.enu_to_llh(*x["position_enu_m"])
            self.assertAlmostEqual(float(lon), x["lon"], places=5)
            self.assertAlmostEqual(float(lat), x["lat"], places=5)
            self.assertAlmostEqual(float(h), x["height_abs_m"], delta=0.05)
        self.assertIn("SegmentPassesGate", d["pass_test"])
        json.dumps(d)

    def test_offset_sign_is_right_of_travel(self):
        for x in self.doc["gates"]:
            i = int(round(x["s_m"] / 10.0))
            centre = self.rt.xy[i]
            right = self.rt.right(x["s_m"])
            xy = self.res["picked"][x["id"] - 1]["xy"]
            self.assertAlmostEqual(float(np.dot(xy - self.rt.at(x["s_m"]), right)), x["offset_m"], delta=0.2)
            self.assertLess(abs(float(np.hypot(*(centre - self.rt.at(x["s_m"]))))), 10.5)

    def test_deterministic_and_spec_round_trip(self):
        _, _, again = make_design()
        self.assertEqual([c["offset"] for c in again["picked"]], [c["offset"] for c in self.res["picked"]])
        self.assertEqual(again["s_m"], self.res["s_m"])
        spec = gates.spec_from_result(self.res, self.limits)
        back = gates.result_from_spec(self.rt, spec, ground_fn, floor_fn, self.limits)
        for a, b in zip(back["picked"], self.res["picked"]):
            self.assertAlmostEqual(float(np.hypot(*(a["xy"] - b["xy"]))), 0.0, delta=0.05)
            self.assertAlmostEqual(a["height"], b["height"], delta=0.06)
        doc2 = gates.build_document("synthetic_gates", "PETREL", self.frame, self.rt, back, ground_fn, floor_fn, self.limits)
        self.assertEqual([g["position_enu_m"] for g in doc2["gates"]], [g["position_enu_m"] for g in self.doc["gates"]])

    def test_five_six_and_seven_gate_designs(self):
        for n in (5, 6, 7):
            try:
                _, _, res = make_design(count=n)
            except ValueError:
                continue                                                  # a count may not fit this route; the default count did
            self.assertEqual(len(res["picked"]), n)
            s = res["s_m"]
            self.assertTrue(all(150.0 - 1e-6 <= b - a <= 300.0 + 1e-6 for a, b in zip(s[:-1], s[1:])))

    def test_an_impossible_route_is_refused(self):
        s, xy = synthetic_route()
        rt = gates.RouteLine(s, xy, ground_fn(xy))
        always_exposed = lambda p: ground_fn(p) + 15.0                    # the floor 15 m above ground: nothing can hide at 22 m
        with self.assertRaises(ValueError):
            gates.design_gates(rt, ground_fn, always_exposed, self.limits)
        short = gates.RouteLine(s[:40], xy[:40], ground_fn(xy[:40]))     # 390 m: no 5 gates at 150 m or more
        with self.assertRaises(ValueError):
            gates.design_gates(short, ground_fn, floor_fn, self.limits)


class TestSlalom(unittest.TestCase):
    """The slalom option (2026-11-10): gates alternate left and right of the centreline, offsets up to a fraction of the half corridor width on their
    side, each still hidden by 4 m or more and the line still reachable."""

    def corridor(self):
        # a straight corridor 100 m half width both sides at every level (the synthetic route is a gentle S, so offsets are relative to it)
        s = [float(v) for v in np.arange(0.0, 1500.0 + 1e-9, 10.0)]
        lv = [{"agl_m": a, "half_left_m": [100.0] * len(s), "half_right_m": [100.0] * len(s)} for a in (20.0, 40.0, 80.0)]
        return {"stations": {"s_m": s}, "levels": lv}

    def test_synthetic_route_alternates_and_stays_inside_the_fraction(self):
        s, xy = synthetic_route()
        rt = gates.RouteLine(s, xy, ground_fn(xy))
        limits = gates.flight_limits("PETREL", 28.0)
        half = gates.corridor_half_fn(self.corridor())
        res = gates.design_gates(rt, ground_fn, floor_fn, limits, count=6, offsets_m=gates.offsets_for_slalom(),
                                 slalom={"fraction": 0.6, "half_fn": half, "min_offset_m": 10.0, "max_bank_deg": 40.0})
        offs = [c["offset"] for c in res["picked"]]
        self.assertTrue(all(a * b < 0 for a, b in zip(offs[:-1], offs[1:])), offs)           # left, right, left ...
        self.assertTrue(all(10.0 <= abs(o) <= 0.6 * 100.0 + 1e-9 for o in offs), offs)
        for c in res["picked"]:
            self.assertGreaterEqual(c["floor_agl"] - c["height"], gates.HIDE_MARGIN_M - 1e-6)   # hidden by at least 4 m
        doc_lim = limits
        chain, tang = res["chain"], res["tangents"]
        summ = gates.line_summary(chain, tang, ground_fn, floor_fn, doc_lim)
        self.assertLessEqual(summ["bank_max_deg"], 40.0 + 0.3)                                # reachable inside the slalom's own bank limit
        self.assertLessEqual(summ["turn_rate_max_dps"], limits["max_turn_rate_dps"])

    def test_waimea_sidecar_is_a_slalom_inside_the_walls_and_hidden(self):
        base = HERE.parent.parent / "Content" / "GroundTruthData" / "RadarFloor" / "real" / "vr_petrel_kauai_waimea"
        gpath, cpath = base / "vr_petrel_kauai_waimea_gates.json", base / "vr_petrel_kauai_waimea_corridor.json"
        if not gpath.exists() or not cpath.exists():
            self.skipTest("the Waimea bake is absent")
        doc = json.loads(gpath.read_text())
        half = gates.corridor_half_fn(json.loads(cpath.read_text()))
        offs = [g["offset_m"] for g in doc["gates"]]
        self.assertTrue(all(a * b < 0 for a, b in zip(offs[:-1], offs[1:])), offs)           # alternating sides
        self.assertGreaterEqual(sum(abs(o) for o in offs) / len(offs), 20.0)                  # a real swing, not a nudge
        for g in doc["gates"]:
            side = 1.0 if g["offset_m"] > 0 else -1.0
            self.assertLessEqual(abs(g["offset_m"]), 0.6 * half(g["s_m"], side, g["height_agl_m"]) + 1e-6, "gate %d" % g["id"])
            self.assertGreaterEqual(g["hidden_margin_m"], gates.HIDE_MARGIN_M - 1e-6)
        lim = gates.flight_limits("PETREL", 28.0)
        self.assertEqual(gates.validate_document(doc, lim), [])
        self.assertLessEqual(doc["line"]["bank_max_deg"], lim["design_bank_deg"])


if __name__ == "__main__":
    unittest.main()
