"""Valley-run candidate bakes (vr_petrel_*): each is built from its mission config into a temp folder and checked for the
properties every one of them must keep: a verifying bake, the gates block in the header equal to the sidecar, 5 to 7 hidden,
spaced and reachable gates re-checked against the BAKED floor and ground rasters, par at 28 m/s, a hidden start and finish,
and a corridor file. Which design criteria each candidate met or waived is recorded in its config (`_design.criteria`, `_design.criteria_not_met`)
and printed in RADAR_FLOOR.md section 18; the tests only pin what all six keep. Skipped when a raster is absent.
"""
import csv
import json
import math
import tempfile
import unittest
from pathlib import Path

import numpy as np

import valley_mission as VM
from rfloor import fobhgt, gates, geo, glb, mission

HERE = Path(__file__).resolve().parent.parent
REAL = HERE.parent.parent / "Content" / "GroundTruthData" / "RadarFloor" / "real"
IDS = ["vr_petrel_bigsur", "vr_petrel_rimrock", "vr_petrel_rimrock_south", "vr_petrel_napali", "vr_petrel_brightangel", "vr_petrel_yosemite", "vr_petrel_kauai_waimea"]


class Common:
    MID = None

    @classmethod
    def setUpClass(cls):
        path = HERE / "missions" / ("%s.json" % cls.MID)
        if not path.exists():
            raise unittest.SkipTest("no config for %s" % cls.MID)
        cls.cfg = mission.load_config(path)
        raster = (path.parent / cls.cfg["terrain"]["path"]).resolve()
        if not raster.exists():
            raise unittest.SkipTest("raster %s absent" % raster.name)
        cls.tmp = tempfile.TemporaryDirectory()
        cls.out = Path(cls.tmp.name) / "m"
        cls.h = mission.build(cls.cfg, cls.out)
        cls.gt = json.loads((cls.out / ("%s_gates.json" % cls.MID)).read_text())
        cls.cor = json.loads((cls.out / ("%s_corridor.json" % cls.MID)).read_text())
        with open(cls.out / ("%s_route_profile.csv" % cls.MID)) as f:
            cls.rows = list(csv.DictReader(f))
        cls.floor = fobhgt.read(cls.out / cls.h["rasters"]["floor"]["file"])
        cls.ground = fobhgt.read(cls.out / cls.h["rasters"]["ground"]["file"])

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def col(self, k):
        return np.array([float(r[k]) for r in self.rows])

    def test_bake_verifies_and_carries_every_file(self):
        self.assertEqual(mission.verify(self.out, self.MID), [])
        for key in ("floor", "ground", "mesh_lod0", "mesh_lod1", "corridor", "route_profile", "gates"):
            self.assertIn(key, self.h["files"])
        self.assertIn("ILLUSTRATIVE", self.h["label"])
        self.assertEqual(self.h["aircraft_id"], "PETREL")
        for lod in (0, 1):
            gltf, _, _ = glb.read_glb(self.out / ("%s_floor_lod%d.glb" % (self.MID, lod)))
            self.assertIn("U.S. Geological Survey", gltf["asset"]["copyright"])

    def test_par_cruise_and_length(self):
        r = self.h["route"]
        self.assertEqual(r["cruise_speed_mps"], 28.0)
        self.assertGreaterEqual(r["length_m"], 1440.0)
        self.assertLessEqual(r["length_m"], 1560.0)
        self.assertAlmostEqual(r["par_time_s_at_cruise"], r["length_m"] / 28.0, delta=0.2)
        self.assertGreaterEqual(self.cfg["par_time_s"], 51.0)
        self.assertLessEqual(self.cfg["par_time_s"], 56.0)

    def test_hidden_start_and_finish_and_exposure(self):
        fa, s = self.col("floor_agl_m"), self.col("s_m")
        self.assertGreaterEqual(float(fa[s <= 100.0].min()), 40.0)
        self.assertGreaterEqual(float(fa[s >= s[-1] - 150.0].min()), 40.0)
        # exposure at a CONSTANT 40 m above ground (the design's definition); the header's route.exposed_fraction_at_agl uses the
        # legacy smoothed-over-the-highest-ground altitude, which sits higher on slopes and reads higher in a canyon
        frac = float((fa < 40.0).mean())
        self.assertGreaterEqual(frac, 0.10)             # the search accepts 12 to 45 percent; the target 20 to 35 is in the design record
        self.assertLessEqual(frac, 0.45)

    def test_route_bends_stay_inside_the_aircraft_bank_limit(self):
        m = VM.baked_report(self.MID, self.out)
        self.assertLessEqual(m["max_bank_deg"], m["bank_limit_deg"] - 0.5)
        self.assertGreaterEqual(m["bends"], 4)

    def test_gates_header_block_equals_the_sidecar(self):
        blk = self.h["gates"]
        self.assertEqual(blk["schema"], "groundtruth.gates/1")
        self.assertEqual(blk["file"], "%s_gates.json" % self.MID)
        self.assertEqual(blk["gates"], self.gt["gates"])
        self.assertEqual(blk["count"], self.gt["count"])
        self.assertEqual(self.h["files"]["gates"], blk["file"])
        self.assertNotIn("fixture", self.gt)

    def test_gates_count_spacing_hidden_and_reachable(self):
        lim = gates.flight_limits("PETREL", 28.0)
        self.assertEqual(gates.validate_document(self.gt, lim), [])
        g = self.gt["gates"]
        self.assertTrue(5 <= len(g) <= 7)
        fr = self.h["mesh_origin"]
        frame = geo.EnuFrame(fr["lat"], fr["lon"], fr["height_m"])
        for x in g:
            # independent of the design: the BAKED floor and ground rasters at the gate's lon/lat
            fl = float(self.floor.sample(x["lon"], x["lat"]))
            gr = float(self.ground.sample(x["lon"], x["lat"]))
            alt = gr + x["height_agl_m"]
            self.assertGreaterEqual(fl - alt, 4.0 - 0.6, "gate %d" % x["id"])        # 0.6 m: 5 m raster interpolation of the floor
            self.assertGreaterEqual(x["height_agl_m"], 20.0)
            lat, lon, h = frame.enu_to_llh(*x["position_enu_m"])
            self.assertAlmostEqual(float(lon), x["lon"], places=5)
            self.assertAlmostEqual(float(h), x["height_abs_m"], delta=0.1)
        self.assertLessEqual(self.gt["line"]["bank_max_deg"], lim["design_bank_deg"] + 0.3)
        self.assertLessEqual(self.gt["line"]["turn_rate_max_dps"], lim["max_turn_rate_dps"])
        self.assertEqual(self.gt["line"][ "exposed_samples"], 0)
        self.assertGreaterEqual(self.gt["line"]["agl_min_m"], lim["assist_min_agl_m"])
        self.assertEqual(self.gt["cruise_speed_mps"], 28.0)

    def test_gates_are_on_the_route_and_offsets_are_right_of_travel(self):
        st = self.cor["stations"]
        for x in self.gt["gates"]:
            i = int(round(x["s_m"] / 10.0))
            e, n = st["east_m"][i], st["north_m"][i]
            hd = math.radians(st["heading_deg"][i])
            right = np.array([math.cos(hd), -math.sin(hd)])
            d = np.array(x["position_enu_m"][:2]) - np.array([e, n])
            self.assertAlmostEqual(float(d @ right), x["offset_m"], delta=2.0)

    def test_lock_proposal_and_design_record(self):
        lp = self.h["lock_proposal"]
        self.assertGreaterEqual(lp["seconds"], 3.0)
        self.assertLessEqual(lp["seconds"], 5.0)
        self.assertEqual(lp["start_agl_m"], 22.0)
        d = self.cfg["_design"]
        self.assertEqual(d["mode"], "valley_run")
        self.assertIn("criteria", d)
        self.assertEqual(len(d["criteria"]), 12)

    def test_radar_route_and_gates_are_inside_the_terrain_box_and_ground_raster(self):
        """The world schema rule: the radar, the whole route and the gates lie inside the terrain box and the ground raster."""
        half = self.h["grid"]["requested_box_m"] / 2.0
        re_, rn_ = self.h["radar"]["enu_from_mesh_origin_m"]
        self.assertLess(max(abs(re_), abs(rn_)), half)
        st = self.cor["stations"]
        self.assertLess(max(max(abs(v) for v in st["east_m"]), max(abs(v) for v in st["north_m"])), half)
        for x in self.gt["gates"]:
            self.assertLess(max(abs(x["position_enu_m"][0]), abs(x["position_enu_m"][1])), half)
        g = self.h["grid"]
        r = self.h["radar"]
        self.assertTrue(g["west"] < r["lon"] < g["east"] and g["south"] < r["lat"] < g["north"])
        self.assertTrue(np.isfinite(float(self.ground.sample(r["lon"], r["lat"]))))

    def test_rebuild_is_byte_identical(self):
        with tempfile.TemporaryDirectory() as tmp:
            out2 = Path(tmp) / "m2"
            h2 = mission.build(self.cfg, out2)
            self.assertEqual(h2["content_hash"], self.h["content_hash"])
            self.assertEqual((out2 / ("%s_gates.json" % self.MID)).read_bytes(), (self.out / ("%s_gates.json" % self.MID)).read_bytes())


def _make(mid):
    return type("Test_" + mid, (Common, unittest.TestCase), {"MID": mid})


for _mid in IDS:
    globals()["Test_" + _mid] = _make(_mid)
del _mid

if __name__ == "__main__":
    unittest.main()
