"""TERRAIN RUN ARCADE, longer missions (ARCADE.md feature 8): the four long missions as the game will read them.

Checks the overlay file Content/GroundTruthData/Arcade/missions_arcade.json (Scripts/world_gen_missions.py --arcade --write) against the booth's
Config/missions.json, the arcade bakes under Content/GroundTruthData/RadarFloor/arcade and the bake configs under Tools/radar_floor/missions_arcade:
same ids and finales, routes of four to six minutes, gates in route order above the ground and inside the rasters, checkpoints at gates with a
clock that adds up, and no drift between the file and its generator. The flying itself is proven in C++ (GroundTruthTests/Test_ArcadeMissions.cpp).
"""
import json
import math
import subprocess
import sys
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
TOOL = HERE.parent
PROJECT = TOOL.parents[1]
sys.path.insert(0, str(TOOL))
sys.dont_write_bytecode = True

from rfloor import fobhgt, geo  # noqa: E402

OVERLAY = PROJECT / "Content/GroundTruthData/Arcade/missions_arcade.json"
BOOTH = PROJECT / "Config/missions.json"
# mission id: (aircraft, shortest and longest route in metres, the speeds a pilot flies it at, slow and fast)
LONG = {
    "real_lantern_manhattan": ("LANTERN", 3000.0, 3400.0, 10.0, 14.0),
    "real_lantern_zion": ("LANTERN", 3000.0, 3400.0, 10.0, 14.0),
    "vr_petrel_kauai_waimea": ("PETREL", 6700.0, 8500.0, 22.0, 34.0),
    "real_halcyon_lauterbrunnen": ("HALCYON", 48000.0, 60000.0, 165.0, 211.0),
}


def _frame(origin):
    return geo.EnuFrame(origin["lat"], origin["lon"], origin["height_m"])


def _lonlat(frame, enu):
    lat, lon, _h = frame.enu_to_llh(enu[0], enu[1], 0.0)
    return lon, lat


def _metres(a, b):
    return math.hypot((a[0] - b[0]) * 111320.0 * math.cos(math.radians(a[1])), (a[1] - b[1]) * 110540.0)


class ArcadeMissions(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.overlay = json.loads(OVERLAY.read_text())
        cls.long = {m["mission_id"]: m for m in cls.overlay["missions"]}
        cls.booth = {m["mission_id"]: m for m in json.loads(BOOTH.read_text())["missions"]}

    def test_the_overlay_lists_exactly_the_four_missions_and_matches_its_generator(self):
        self.assertEqual(self.overlay["schema"], "groundtruth.missions_arcade/1")
        self.assertEqual(sorted(self.long), sorted(LONG))
        done = subprocess.run([sys.executable, "-B", str(PROJECT / "Scripts/world_gen_missions.py"), "--arcade", "--check"], capture_output=True, text=True)
        self.assertEqual(done.returncode, 0, done.stdout + done.stderr)

    def test_each_long_mission_keeps_the_booth_missions_identity_and_finale(self):
        for mid, (aircraft, _lo, _hi, _slow, _fast) in LONG.items():
            long, booth = self.long[mid], self.booth[mid]
            for key in ("aircraft_id", "name", "map", "leaderboard_id", "lighting", "picture", "lock", "display_name"):
                self.assertEqual(long.get(key), booth.get(key), "%s: %s" % (mid, key))
            self.assertEqual(long["aircraft_id"], aircraft)
            self.assertEqual(long["goal"]["radius_m"], booth["goal"]["radius_m"])
            lf, bf = _frame(long["floor"]["header_mesh_origin"]), _frame(booth["floor"]["header_mesh_origin"])
            for key in ("goal", "relay"):
                self.assertLess(_metres(_lonlat(lf, long[key]["enu_m"]), _lonlat(bf, booth[key]["enu_m"])), 1.0, "%s: the %s moved" % (mid, key))
                self.assertLess(abs(long[key]["ground_abs_m"] - booth[key]["ground_abs_m"]), 3.0, "%s: %s ground" % (mid, key))
            self.assertEqual(long["route_enu_m"][-1], long["goal"]["enu_m"])
            self.assertTrue(long["floor"]["dir"].startswith("Content/GroundTruthData/RadarFloor/arcade/"))
            self.assertEqual("corridor_file" in long["floor"], "corridor_file" in booth["floor"])
            self.assertNotIn("shape", long["floor"])

    def test_each_route_is_four_to_six_minutes_long_and_inside_its_rasters(self):
        for mid, (_aircraft, lo, hi, slow, fast) in LONG.items():
            long = self.long[mid]
            route = long["route_enu_m"]
            length = sum(math.hypot(b[0] - a[0], b[1] - a[1]) for a, b in zip(route[:-1], route[1:]))
            self.assertAlmostEqual(length, long["route_length_m"], delta=1.0)
            self.assertTrue(lo <= length <= hi, "%s: %.0f m" % (mid, length))
            self.assertGreaterEqual(length / fast, 215.0, "%s: under 3.6 minutes at %.0f m/s" % (mid, fast))
            self.assertLessEqual(length / slow, 360.0, "%s: over 6 minutes at %.0f m/s" % (mid, slow))
            self.assertGreater(length, 2.9 * self.booth[mid]["route_length_m"])
            half = long["terrain_box"]["size_m"] / 2.0
            self.assertLess(max(max(abs(p[0]), abs(p[1])) for p in route), half - 40.0, "%s: the route leaves the box" % mid)
            folder = PROJECT / long["floor"]["dir"]
            for key in ("header", "floor_raster", "ground_raster"):
                self.assertTrue((folder / long["floor"][key]).is_file(), "%s: %s" % (mid, key))
            header = json.loads((folder / long["floor"]["header"]).read_text())
            self.assertEqual(header["content_hash"], long["floor"]["content_hash"])
            self.assertAlmostEqual(header["mesh_origin"]["lat"], long["floor"]["header_mesh_origin"]["lat"], places=9)

    def test_gates_are_in_route_order_above_the_ground_and_more_than_the_booths(self):
        for mid in LONG:
            long, booth = self.long[mid], self.booth[mid]
            folder = PROJECT / long["floor"]["dir"]
            gates = json.loads((folder / long["floor"]["gates_file"]).read_text())
            self.assertEqual(gates["schema"], "groundtruth.gates/1")
            self.assertEqual(gates["mission_id"], mid)
            listed = gates["gates"]
            self.assertTrue(20 <= len(listed) <= 30, "%s: %d gates" % (mid, len(listed)))
            arcs = [g["s_m"] for g in listed]
            self.assertEqual(arcs, sorted(arcs), "%s: gates out of route order" % mid)
            self.assertGreater(min(b - a for a, b in zip(arcs[:-1], arcs[1:])), 2.0 * max(g["radius_m"] for g in listed) * 0.9, "%s: gates overlap along the route" % mid)
            self.assertLess(arcs[-1], long["route_length_m"])
            ground = fobhgt.read(folder / long["floor"]["ground_raster"])
            frame = _frame(long["floor"]["header_mesh_origin"])
            half = long["terrain_box"]["size_m"] / 2.0
            for g in listed:
                e, n = g["position_enu_m"][0], g["position_enu_m"][1]
                self.assertLess(max(abs(e), abs(n)), half - 20.0, "%s gate %s outside the box" % (mid, g["id"]))
                self.assertGreater(g["height_agl_m"], 4.0)
                lat, lon, _h = frame.enu_to_llh(e, n, 0.0)
                here = float(ground.sample(lon, lat))
                self.assertLess(abs(here + g["height_agl_m"] - g["height_abs_m"]), 2.5, "%s gate %s: its height and the ground raster disagree" % (mid, g["id"]))
            booth_gates = json.loads((PROJECT / booth["floor"]["dir"] / booth["floor"].get("gates_file", mid + "_gates.json")).read_text())["gates"]
            self.assertGreater(len(listed), 2 * len(booth_gates))

    def test_checkpoints_stand_at_gates_and_the_clock_adds_up(self):
        for mid in LONG:
            long = self.long[mid]
            arcade = long["arcade"]
            points = arcade["checkpoints"]
            self.assertGreaterEqual(len(points), 3, mid)
            self.assertAlmostEqual(long["run_limit_s"], arcade["clock_s"] + sum(p["bonus_s"] for p in points), places=6)
            gates = sorted(json.loads((PROJECT / long["floor"]["dir"] / long["floor"]["gates_file"]).read_text())["gates"], key=lambda g: g["s_m"])
            bounds = [0.0] + [p["s_m"] for p in points] + [long["route_length_m"]]
            self.assertEqual(bounds, sorted(bounds))
            pace = arcade["pace_mps"]
            for i, p in enumerate(points):
                gate = gates[p["gate_index"]]
                self.assertAlmostEqual(gate["s_m"], p["s_m"], delta=0.11)
                self.assertLess(math.hypot(gate["position_enu_m"][0] - p["enu_m"][0], gate["position_enu_m"][1] - p["enu_m"][1]), 0.5 * p["radius_m"])
                leg = (bounds[i + 2] - bounds[i + 1]) / pace
                self.assertAlmostEqual(p["bonus_s"], round(1.5 * leg), delta=0.5, msg="%s checkpoint %d" % (mid, i + 1))
                self.assertGreater(math.hypot(p["enu_m"][0] - long["goal"]["enu_m"][0], p["enu_m"][1] - long["goal"]["enu_m"][1]), p["radius_m"] + long["goal"]["radius_m"])
            first = bounds[1] / pace
            self.assertAlmostEqual(arcade["clock_s"], round(1.5 * first + 20.0), delta=0.5)
            # a pilot at pace reaches every checkpoint with a third of the leg's allowance in hand, and the whole limit is under nine minutes
            self.assertLess(long["run_limit_s"], 540.0)
            self.assertGreater(long["run_limit_s"], 1.4 * long["route_length_m"] / pace)


if __name__ == "__main__":
    unittest.main()
