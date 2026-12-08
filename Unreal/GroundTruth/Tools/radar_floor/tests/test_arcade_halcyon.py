"""ARCADE long route for HALCYON at Lauterbrunnen (arcade_halcyon_route.py): the bake config missions_arcade/real_halcyon_lauterbrunnen.json, the bake
under Content/GroundTruthData/RadarFloor/arcade/ and its gates sidecar. The waypoints and the gate stations are DESIGN CHOICES recorded in the tool;
these tests pin what the design must keep: the length window, the booth route as the final leg and the booth goal as the end, turns the jet can fly,
gates in route order and clear of the ground, and files on disk that are what the tool writes for this bake. They read the files on disk (no bake is
run) and skip when the raster or the arcade bake is absent. Flyability is NOT tested here: the C++ harness flies the flow autopilot over the mission.
"""
import json
import math
import unittest

import numpy as np

import arcade_halcyon_route as arcade
from rfloor import fobhgt, mission

MID = arcade.MISSION_ID
GATES_FILE = arcade.ARCADE_DIR / (MID + "_gates.json")
PRESENT = all(p.exists() for p in (arcade.RASTER, arcade.ARCADE_CFG, arcade.ARCADE_DIR / (MID + "_floor.json"), GATES_FILE,
                                   arcade.BOOTH_DIR / (MID + "_gates.json")))


@unittest.skipUnless(PRESENT, "Lauterbrunnen raster, the booth bake or the arcade bake not present")
class TestArcadeHalcyon(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.cfg = json.loads(arcade.ARCADE_CFG.read_text())
        cls.booth = json.loads(arcade.BOOTH_CFG.read_text())
        cls.bake = arcade.load_bake()
        cls.header, cls.rows = cls.bake["header"], cls.bake["rows"]
        cls.rep = arcade.report()
        cls.doc = json.loads(GATES_FILE.read_text())
        cls.gates = cls.doc["gates"]
        cls.approach = [g for g in cls.gates if g["leg"] == "approach"]
        cls.ll = np.asarray(cls.cfg["route"]["polyline_lonlat"], float)
        cls.s = np.array([float(r["s_m"]) for r in cls.rows])

    def col(self, key):
        return np.array([float(r[key]) for r in self.rows])

    def test_the_tool_finds_no_problem(self):
        self.assertEqual(arcade.problems(self.rep), [])

    def test_length_is_in_the_arcade_window(self):
        r, cfg = self.rep, self.cfg
        self.assertGreaterEqual(r["length_m"], 48000.0)
        self.assertLessEqual(r["length_m"], 60000.0)
        self.assertAlmostEqual(cfg["par_time_s"], r["length_m"] / cfg["route"]["cruise_speed_mps"], delta=0.06)
        self.assertTrue(3.8 * 60.0 <= cfg["par_time_s"] <= 4.7 * 60.0, cfg["par_time_s"])      # at the 211 m/s of the config
        # every polyline point is a 50 m station of the bake (the gates and the booth leg count on it)
        self.assertEqual(r["profile_rows"], r["points"])
        self.assertAlmostEqual(r["profile_length_m"], r["length_m"], delta=1.0)
        got = np.stack([self.col("lon"), self.col("lat")], axis=1)
        self.assertLess(float(np.abs(got - self.ll).max()), 3e-5)                                # degrees: about 2 m

    def test_ends_with_the_booth_route_at_the_booth_goal(self):
        r, cfg, booth = self.rep, self.cfg, self.booth
        self.assertTrue(r["final_leg_is_booth_polyline"])
        self.assertLessEqual(r["end_to_booth_goal_m"], 5.0)
        for key in ("mission_id", "aircraft_id", "goal", "relay", "radar", "terrain", "curvature", "mesh"):
            self.assertEqual(cfg[key], booth[key], key)
        self.assertEqual({k: v for k, v in cfg["route"].items() if k != "polyline_lonlat"},
                         {k: v for k, v in booth["route"].items() if k != "polyline_lonlat"})
        # the approach is a whole number of 50 m chords, so the booth points keep their booth stations, moved along
        self.assertAlmostEqual(r["approach_length_m"] / arcade.STEP_M, round(r["approach_length_m"] / arcade.STEP_M), delta=0.01)
        self.assertEqual(r["points"] - r["approach_points"], len(booth["route"]["polyline_lonlat"]))
        # nothing comes near the goal before the end
        self.assertGreaterEqual(r["closest_to_goal_before_final_leg_m"], 1200.0)

    def test_start_is_the_first_point_and_out_of_the_radars_sight(self):
        start = self.cfg["start"]
        self.assertEqual([start["lon"], start["lat"]], list(self.ll[0]))
        self.assertGreater(float(self.rows[0]["floor_agl_m"]), 250.0)
        # the ground only falls ahead of the start: no station of the first 2 km is higher than the one before it by more than 2 m
        ground = self.col("ground_m")[self.s <= 2000.0]
        self.assertLess(float(np.diff(ground).max()), 2.0)

    def test_turns_are_arcs_the_jet_can_fly(self):
        self.assertGreaterEqual(min(w[2] for w in arcade.WAYPOINTS[1:]), 650.0)
        self.assertGreaterEqual(arcade.JOIN_RADIUS_M, 650.0)
        self.assertEqual(self.cfg["_design"]["r_min_design_m"], 650.0)
        self.assertGreaterEqual(self.rep["min_radius_m"], 640.0)     # 50 m chords on a 650 m arc measure 644 m over five points
        self.assertGreaterEqual(self.header["route"]["min_bend_radius_m"], 600.0)   # the bake's own measure (the booth bake: 620.9)

    def test_climbs_stay_within_the_jets_grade(self):
        r = self.rep
        self.assertEqual(self.header["route"]["agl_m"], 120.0)       # the booth's design height above the highest ground near the line
        self.assertLessEqual(r["raw_hug_max_climb_grade"], 0.33)     # "about 0.30": the 120 m line at Brandegg, 0.315 for 250 m
        alt = self.col("flight_alt_m")
        self.assertLessEqual(max((alt[i + 10] - alt[i]) / (self.s[i + 10] - self.s[i]) for i in range(len(alt) - 10)), 0.30)
        self.assertLessEqual(r["envelope_max_climb_grade"], arcade.MAX_CLIMB_GRADE + 1e-6)
        self.assertLessEqual(r["envelope_max_descent_grade"], arcade.MAX_DESCENT_GRADE + 1e-6)
        self.assertEqual(arcade.MAX_CLIMB_GRADE, 0.30)

    def test_the_radar_reaches_the_line_only_at_zweiluetschinen(self):
        low = self.s[self.col("floor_agl_m") < 120.0]
        self.assertGreater(len(low), 0)
        self.assertLessEqual(float(low.max() - low.min()), 500.0)    # one short stretch: under 3 s at cruise, inside the 5 s lock
        self.assertTrue(12500.0 <= low.min() and low.max() <= 14000.0, (low.min(), low.max()))
        # and the ground is flat there (the autopilot keeps under the floor: it must not be held down into a rise)
        near = (self.s >= low.min() - 500.0) & (self.s <= low.max() + 500.0)
        ground = self.col("ground_m")[near]
        self.assertLess(float(ground.max() - ground.min()), 25.0)

    def test_config_is_what_the_tool_designs(self):
        cfg, _info = arcade.design_config()
        self.assertEqual(json.loads(json.dumps(cfg)), self.cfg)
        self.assertTrue(self.cfg["arcade"]["note"])
        self.assertIn("python -B arcade_halcyon_route.py bake", self.cfg["_design"]["commands"])
        self.assertEqual(self.cfg["_design"]["gates_approach_s_m"], [g["s_m"] for g in self.approach])

    def test_bake_is_the_bake_of_this_config(self):
        h, cfg = self.header, self.cfg
        self.assertEqual(mission.verify(arcade.ARCADE_DIR, MID), [])
        self.assertEqual((h["mission_id"], h["aircraft_id"]), (cfg["mission_id"], cfg["aircraft_id"]))
        self.assertEqual((h["grid"]["requested_box_m"], h["grid"]["requested_cell_m"]), (cfg["box"]["size_m"], cfg["box"]["cell_m"]))
        self.assertEqual((h["mesh_origin"]["lat"], h["mesh_origin"]["lon"]), (cfg["box"]["center_lat"], cfg["box"]["center_lon"]))
        self.assertEqual((h["radar"]["lat"], h["radar"]["lon"], h["radar"]["antenna_height_m"]),
                         (cfg["radar"]["lat"], cfg["radar"]["lon"], cfg["radar"]["antenna_height_m"]))
        self.assertEqual(h["route"]["cruise_speed_mps"], cfg["route"]["cruise_speed_mps"])
        self.assertAlmostEqual(h["route"]["length_m"], cfg["_design"]["route_length_m"], delta=1.0)
        baked = np.asarray(h["route"]["polyline_lonlat"], float)     # the bake's own 50 m stations, six decimals
        self.assertEqual(baked.shape, self.ll.shape)
        self.assertLess(float(np.abs(baked - self.ll).max()), 3e-5)  # degrees: about 2 m
        for key in ("goal", "relay", "start"):
            self.assertEqual((h["mission_points"][key]["lon"], h["mission_points"][key]["lat"]), (cfg[key]["lon"], cfg[key]["lat"]), key)
        self.assertGreaterEqual(self.rep["route_to_box_edge_m"], 300.0)
        # 20 to 30 m cells, and the box inside the source raster
        self.assertTrue(20.0 <= cfg["box"]["cell_m"] <= 30.0)
        src = fobhgt.read(arcade.RASTER)
        g = h["grid"]
        self.assertTrue(src.west <= g["west"] and g["east"] <= src.east and src.south <= g["south"] and g["north"] <= src.north)

    def test_gates_are_in_route_order_and_clear_of_the_ground(self):
        gs, origin = self.gates, self.bake["origin"]["height_m"]
        self.assertEqual((self.doc["schema"], self.doc["mission_id"], self.doc["aircraft_id"]), ("groundtruth.gates/1", MID, "HALCYON"))
        self.assertEqual(self.doc["count"], len(gs))
        self.assertTrue(20 <= len(gs) <= 26, len(gs))
        self.assertEqual([g["id"] for g in gs], list(range(1, len(gs) + 1)))
        self.assertTrue(all(b["s_m"] > a["s_m"] for a, b in zip(gs, gs[1:])))
        self.assertEqual([g["leg"] for g in gs], ["approach"] * len(self.approach) + ["booth"] * (len(gs) - len(self.approach)))
        for g in gs:
            e, n, up = g["position_enu_m"]
            self.assertTrue(55.0 <= g["radius_m"] <= (100.0 if g["leg"] == "approach" else 130.0), g)
            self.assertGreaterEqual(g["height_agl_m"] - g["radius_m"], 10.0, g)          # the whole ring is above the ground under its centre
            self.assertAlmostEqual(g["height_abs_m"], g["ground_m"] + g["height_agl_m"], delta=0.011)
            self.assertAlmostEqual(up, g["height_abs_m"] - origin, delta=0.011)
            # the ground the GAME finds under the gate (its own east/north raster): GTLoadGates wants height_abs_m within 1 m of that plus height_agl_m
            self.assertAlmostEqual(arcade.core_ground(self.bake, e, n), g["ground_m"], delta=0.02)
            self.assertAlmostEqual(math.hypot(g["forward_unit"][0], g["forward_unit"][1]), 1.0, delta=1e-3)
        # about one gate per 10 to 12 s for the route pilot (GTAircraft.cpp's HALCYON cruises at 165 m/s)
        self.assertTrue(10.0 <= self.rep["seconds_per_gate_at_165_mps"] <= 12.5, self.rep["seconds_per_gate_at_165_mps"])

    def test_gates_sit_on_the_flyable_envelope(self):
        s_env, alt = arcade.envelope(self.rows)
        self.assertTrue(np.all(alt >= self.col("flight_alt_m") - 1e-9))
        for g in self.approach:                                      # on the line, at the envelope height
            k = int(round(g["s_m"] / arcade.STEP_M))
            self.assertEqual(g["offset_m"], 0.0)
            self.assertEqual(s_env[k], g["s_m"])
            self.assertAlmostEqual(g["height_abs_m"], alt[k], delta=0.02)
            self.assertAlmostEqual(g["lon"], self.ll[k][0], delta=3e-5)
            self.assertAlmostEqual(g["lat"], self.ll[k][1], delta=3e-5)

    def test_the_booth_gates_are_kept(self):
        booth_gates = json.loads((arcade.BOOTH_DIR / (MID + "_gates.json")).read_text())["gates"]
        tail = self.gates[len(self.approach):]
        self.assertEqual(len(tail), len(booth_gates))
        for a, b in zip(tail, booth_gates):
            self.assertAlmostEqual(a["s_m"] - b["s_m"], self.rep["approach_length_m"], delta=0.5)
            self.assertEqual((a["radius_m"], a["offset_m"]), (b["radius_m"], b["offset_m"]))
            self.assertAlmostEqual(a["height_abs_m"], b["height_abs_m"], delta=1.0)
        self.assertLessEqual(self.rep["booth_gates_moved_max_m"], 5.0)

    def test_no_other_pass_of_the_route_comes_near_a_gate(self):
        # a gate counts when the aircraft passes within its radius in ANY direction
        self.assertGreaterEqual(self.rep["gate_to_other_pass_min_m"], 500.0)

    def test_approach_gates_keep_the_rules_the_autopilot_set(self):
        """The rules above APPROACH_GATES in the tool: no gate in a hard turn or within 900 m before one, none near where the radar floor comes down,
        and every ring well under the floor (the autopilot flies the gates under the floor as its ceiling)."""
        en = np.array([arcade.core_en(self.bake, a, b)[:2] for a, b in self.ll])
        radii = arcade.station_radii(en, 2)
        tight = self.s[:len(radii)][radii < 800.0]
        low = self.s[self.col("floor_agl_m") < 120.0]
        for g in self.approach:
            k = int(round(g["s_m"] / arcade.STEP_M))
            self.assertGreaterEqual(radii[k], 800.0, g)
            ahead = tight[tight >= g["s_m"]]
            if len(ahead):
                self.assertGreaterEqual(float(ahead.min() - g["s_m"]), 850.0, g)
            self.assertGreaterEqual(float(np.abs(low - g["s_m"]).min()), 1000.0, g)
        floor = fobhgt.read(arcade.ARCADE_DIR / self.header["files"]["floor"])
        for g in self.gates:
            self.assertGreaterEqual(float(floor.sample(g["lon"], g["lat"])) - (g["height_abs_m"] + g["radius_m"]), 100.0, g)

    def test_sidecar_is_what_the_tool_writes(self):
        self.assertEqual(json.loads(json.dumps(arcade.gates_document(self.bake))), self.doc)


if __name__ == "__main__":
    unittest.main()
