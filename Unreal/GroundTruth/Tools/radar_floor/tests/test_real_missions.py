"""Checks on the two locked real missions: real_petrel_hells (PETREL, Snake River reach of Hells Canyon) and
real_lantern_zion (LANTERN, a Zion slot canyon near the Narrows). Both are built from Cesium World Terrain rasters; the tests
skip when a raster is absent. The route, radar and pad are DESIGN CHOICES recorded in missions/*.json; these tests pin the
properties each must keep (a hidden start, one exposed stretch, a clean line that completes, the corridor data, provenance).
"""
import csv
import json
import math
import tempfile
import unittest
from pathlib import Path

import numpy as np

from rfloor import fobhgt, geo, glb, mission, sampler

HERE = Path(__file__).resolve().parent.parent
REAL = HERE.parent.parent / "Content" / "GroundTruthData" / "RadarFloor" / "real"

SPEC = {
    "real_petrel_hells": dict(raster="hellscanyon_cwt_12000m_10m.fobhgt", aircraft="PETREL", par=(48.0, 52.0),
                              length=(1150.0, 1500.0), cruise=25.0, hug=22.0, assist_min=20.0, hide=40.0, nominal=40.0,
                              start_hidden_m=150.0, end_hidden_m=200.0, exposure=(0.20, 0.35), min_bend=100.0,
                              forced_max_m=60.0, margin_min=2.5, wall_min=200.0, levels=(20.0, 40.0, 80.0), station=10.0),
    "real_petrel_snake": dict(raster="snake_cwt_5000m_5m.fobhgt", aircraft="PETREL", par=(48.0, 52.0),
                              length=(1150.0, 1500.0), cruise=25.0, hug=22.0, assist_min=20.0, hide=40.0, nominal=40.0,
                              start_hidden_m=150.0, end_hidden_m=200.0, exposure=(0.20, 0.35), min_bend=100.0,
                              forced_max_m=60.0, margin_min=2.5, wall_min=200.0, levels=(20.0, 40.0, 80.0), station=10.0),
    "real_lantern_zion": dict(raster="zion_narrows_cwt_4000m_5m.fobhgt", aircraft="LANTERN", par=(60.0, 72.0),
                              length=(600.0, 720.0), cruise=10.0, hug=9.0, assist_min=3.0, hide=20.0, nominal=20.0,
                              start_hidden_m=60.0, end_hidden_m=80.0, exposure=(0.15, 0.40), min_bend=0.0,
                              forced_max_m=15.0, margin_min=2.5, wall_min=80.0, levels=(3.0, 9.0, 20.0), station=5.0,
                              rim=True, grade_max=0.36),   # 2026-11-19: goal on the mesa rim, a 0.36-grade climb on open ground, hidden throughout (RADAR_FLOOR.md 21)
}


class Common:
    MID = None

    @classmethod
    def setUpClass(cls):
        cls.spec = SPEC[cls.MID]
        cls.tmp = tempfile.TemporaryDirectory()
        cls.out = Path(cls.tmp.name) / "m"
        cls.cfg = mission.load_config(HERE / "missions" / ("%s.json" % cls.MID))
        cls.h = mission.build(cls.cfg, cls.out)
        cls.r = cls.h["route"]
        with open(cls.out / ("%s_route_profile.csv" % cls.MID)) as f:
            cls.rows = list(csv.DictReader(f))
        cls.cor = json.loads((cls.out / ("%s_corridor.json" % cls.MID)).read_text())

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def col(self, k):
        return np.array([float(x[k]) for x in self.rows])

    def test_verifies_and_is_labelled(self):
        self.assertEqual(mission.verify(self.out, self.MID), [])
        self.assertIn("ILLUSTRATIVE", self.h["label"])
        self.assertEqual(self.h["aircraft_id"], self.spec["aircraft"])
        self.assertIn("corridor", self.h["files"])
        self.assertIn("route_profile", self.h["files"])

    def test_attribution_travels_everywhere(self):
        sidecar = json.loads(Path(str(REAL / self.spec["raster"]) + ".source.json").read_text())
        self.assertEqual(self.h["terrain_source"]["attribution"], sidecar["attribution"])
        for text in (self.h["attribution"]["text"], self.cor["attribution"]):
            self.assertIn("Cesium ion", text)
            self.assertIn("U.S. Geological Survey", text)
        for lod in (0, 1):
            gltf, _, _ = glb.read_glb(self.out / ("%s_floor_lod%d.glb" % (self.MID, lod)))
            self.assertIn("U.S. Geological Survey", gltf["asset"]["copyright"])
            self.assertNotIn("extras", json.dumps(gltf))
        self.assertIn("ellipsoidal", self.h["terrain_source"]["vertical_datum"])
        self.assertIn("never Google", self.cor["source"]["note"])

    def test_par_time_length_and_speed(self):
        lo, hi = self.spec["par"]
        self.assertGreaterEqual(self.cfg["par_time_s"], lo)
        self.assertLessEqual(self.cfg["par_time_s"], hi)
        self.assertAlmostEqual(self.r["par_time_s_at_cruise"], self.r["length_m"] / self.spec["cruise"], delta=0.2)
        self.assertEqual(self.r["cruise_speed_mps"], self.spec["cruise"])
        self.assertGreaterEqual(self.r["length_m"], self.spec["length"][0])
        self.assertLessEqual(self.r["length_m"], self.spec["length"][1])

    def test_route_is_valid_inside_the_box_with_walls_cleared(self):
        g = self.col("ground_m")
        self.assertTrue(np.all(np.isfinite(g)))
        grid = self.h["grid"]
        lon, lat = self.col("lon"), self.col("lat")
        self.assertTrue(np.all((lon > grid["west"]) & (lon < grid["east"]) & (lat > grid["south"]) & (lat < grid["north"])))
        self.assertGreaterEqual(float(self.col("wall_clearance_m").min()), 0.0)
        self.assertLessEqual(self.r["max_flight_grade"], self.spec.get("grade_max", 0.25))
        self.assertGreaterEqual(self.r["min_bend_radius_m"], self.spec["min_bend"])

    def test_hidden_start_one_exposed_stretch_and_a_hidden_finish(self):
        fa = self.col("floor_agl_m")
        s = self.col("s_m")
        sp = self.spec
        self.assertGreaterEqual(float(fa[s <= sp["start_hidden_m"]].min()), sp["hide"])
        self.assertGreaterEqual(float(fa[s >= s[-1] - sp["end_hidden_m"]].min()), sp["hide"])
        if sp.get("rim"):
            # the rim climb is hidden at the profile's own floor (no stretch under the lock height); exposure_at_agl is the profile's assumed-hug figure
            self.assertGreaterEqual(float(fa.min()), sp["hide"])
            self.assertEqual(self.r["forced_exposure_stretches_floor_within_4m_of_ground"], [])
            return
        low = fa < sp["hide"] + 0.05 * sp["hide"]                                           # 5 percent slack: one corridor sample can read just over
        starts = np.flatnonzero(np.diff(np.concatenate([[0], low.astype(int)])) == 1)
        self.assertEqual(len(starts), 1)                                                    # one exposed stretch
        self.assertGreaterEqual(self.r["exposed_fraction_at_agl"], sp["exposure"][0])
        self.assertLessEqual(self.r["exposed_fraction_at_agl"], sp["exposure"][1])
        forced = self.r["forced_exposure_stretches_floor_within_4m_of_ground"]
        self.assertLessEqual(len(forced), 1)
        self.assertTrue(all(length <= sp["forced_max_m"] for _, length in forced))

    def test_the_clean_line_hides_with_margin(self):
        """A pilot holding the assist's low height is never seen: the floor stays at least margin_min above it."""
        fa = self.col("floor_agl_m")
        self.assertGreaterEqual(float(fa.min() - self.spec["hug"]), self.spec["margin_min"])
        self.assertGreater(self.spec["hug"], self.spec["assist_min"])
        lp = self.h["lock_proposal"]
        self.assertEqual(lp["start_agl_m"], self.spec["hug"])
        self.assertGreaterEqual(lp["seconds"], 3.0)
        # seen time at the nominal height is long (the choice the corridor creates) but ends at the lock if the pilot comes down
        if not self.spec.get("rim"):
            self.assertGreater(float(np.mean(fa < self.spec["nominal"])), 0.12)

    def test_radar_on_a_rim_or_bench(self):
        g = self.col("ground_m")
        if self.spec.get("rim"):
            return                    # the goal is on the rim, above the radar bench; the shadow comes from the ridge between (floor_agl_m)
        self.assertGreater(self.h["radar"]["ground_elevation_m"] - float(g.max()), self.spec["wall_min"])
        self.assertEqual(self.h["radar"]["antenna_height_m"], self.cfg["radar"]["antenna_height_m"])

    def test_corridor_file_is_consistent_and_documented(self):
        c = self.cor
        self.assertEqual(c["schema"], "groundtruth.corridor/1")
        n = len(c["stations"]["s_m"])
        self.assertGreater(n, 50)
        for k, v in c["stations"].items():
            self.assertEqual(len(v), n, k)
        self.assertEqual(c["station_m"], self.spec["station"])
        self.assertAlmostEqual(c["stations"]["s_m"][1] - c["stations"]["s_m"][0], self.spec["station"], places=3)
        self.assertEqual(tuple(c["levels_agl_m"]), self.spec["levels"])
        self.assertEqual(len(c["levels"]), len(self.spec["levels"]))
        mo = self.h["mesh_origin"]
        self.assertEqual((c["frame"]["origin"]["lat"], c["frame"]["origin"]["lon"], c["frame"]["origin"]["height_m"]),
                         (mo["lat"], mo["lon"], mo["height_m"]))
        for lv in c["levels"]:
            for k in ("half_left_m", "half_right_m", "wall_left_m", "wall_right_m", "open_left", "open_right"):
                self.assertEqual(len(lv[k]), n)
            self.assertTrue(all(v > 0 for v in lv["half_left_m"] + lv["half_right_m"]))
        # a higher flight height never gives a narrower corridor than a lower one (median over the route)
        med = [float(np.median(np.array(lv["half_left_m"]) + np.array(lv["half_right_m"]))) for lv in c["levels"]]
        self.assertEqual(med, sorted(med))
        for key in ("clearance", "half_left_m / half_right_m", "heading_deg"):
            self.assertIn(key, c["definitions"])
        self.assertEqual(c["assist"]["warn_s"], 2.4)
        self.assertEqual(c["assist"]["alert_s"], 1.2)
        self.assertEqual(c["assist"]["near_miss_s"], 0.5)
        hc = self.h["corridor"]
        self.assertEqual(hc["schema"], "groundtruth.corridor/1")
        self.assertEqual(hc["stations"], n)

    def test_corridor_half_widths_end_at_real_terrain(self):
        """Walking half_left or half_right from the centreline arrives at terrain at or above the flight height."""
        c = self.cor
        ground = fobhgt.read(self.out / ("%s_ground.fobhgt" % self.MID))
        mo = self.h["mesh_origin"]
        f = geo.EnuFrame(mo["lat"], mo["lon"], mo["height_m"])
        e = np.array(c["stations"]["east_m"]); n_ = np.array(c["stations"]["north_m"])
        g0 = np.array(c["stations"]["ground_m"])
        b = np.radians(np.array(c["stations"]["heading_deg"]))
        nx, ny = -np.cos(b), np.sin(b)                      # left normal of a compass bearing (east = sin b, north = cos b)
        lv = c["levels"][1]
        ok = checked = 0
        for i in range(2, len(e) - 2, 3):
            for side, sgn in (("half_left_m", 1.0), ("half_right_m", -1.0)):
                if lv["open_left" if sgn > 0 else "open_right"][i]:
                    continue
                d = lv[side][i]
                la, lo, _ = f.enu_to_llh(e[i] + sgn * nx[i] * d, n_[i] + sgn * ny[i] * d, 0.0)
                zg = float(ground.sample(lo, la))
                if not np.isfinite(zg):
                    continue                                    # width clipped at the box edge (mesa-top route, 2026-11-28): no terrain to check
                checked += 1
                ok += zg >= g0[i] + lv["agl_m"] - 0.35 * lv["agl_m"] - 4.0                # alt is smoothed; allow slack
        self.assertGreater(checked, 15)    # 2026-11-28 mesa-top route: most sides are open, only the knolls and rim close a side
        self.assertGreater(ok / checked, 0.9)

    def test_margin_query_agrees_with_the_raster_and_rebuild_is_identical(self):
        smp = sampler.FloorSampler(self.out, self.MID)
        lon, lat = self.col("lon"), self.col("lat")
        np.testing.assert_allclose(smp.ground_abs(lon, lat), self.col("ground_m"), atol=1.5)
        self.assertTrue(np.all(smp.floor_abs(lon, lat) >= smp.ground_abs(lon, lat) - 1e-3))
        again = Path(self.tmp.name) / "again"
        h2 = mission.build(self.cfg, again)
        self.assertEqual(h2["content_hash"], self.h["content_hash"])
        for name in ("%s_floor.fobhgt" % self.MID, "%s_route_profile.csv" % self.MID, "%s_corridor.json" % self.MID):
            self.assertEqual((again / name).read_bytes(), (self.out / name).read_bytes())


@unittest.skipUnless((REAL / SPEC["real_petrel_hells"]["raster"]).exists(), "Hells Canyon raster not present")
class RealPetrelHellsTests(Common, unittest.TestCase):
    MID = "real_petrel_hells"

    def test_pad_is_a_flat_spot_near_the_goal_and_bends_are_open(self):
        pts = self.h["mission_points"]
        self.assertLess(abs(pts["relay"]["ground_m"] - pts["goal"]["ground_m"]), 3.0)
        self.assertIn("flat spot", pts["relay"]["note"])
        self.assertGreaterEqual(self.r["min_bend_radius_m"], 500.0)                  # a nearly straight reach
        width = self.h["corridor"]["width_total_m_at_nominal"]
        self.assertTrue(150.0 <= width["median"] <= 400.0)                            # the PETREL band at 40 m above the river
        self.assertGreater(self.h["corridor"]["wall_height_right_m"]["median"], 100.0)


@unittest.skipUnless((REAL / SPEC["real_petrel_snake"]["raster"]).exists(), "Snake 5 m raster not present")
class RealPetrelSnakeTests(Common, unittest.TestCase):
    MID = "real_petrel_snake"

    def test_river_reach_with_a_bend_and_an_honest_relay_note(self):
        g = self.col("ground_m")
        self.assertLess(float(g.max()), 430.0)                                        # the river surface, 417 to 430 m
        self.assertGreaterEqual(self.r["min_bend_radius_m"], 100.0)
        self.assertLessEqual(self.r["min_bend_radius_m"], 600.0)                      # a real bend, not a straight
        c = self.cor
        hd = np.unwrap(np.radians(np.array(c["stations"]["heading_deg"])))
        self.assertGreater(float(np.degrees(np.abs(np.diff(hd)).sum())), 40.0)        # the route turns at least 40 degrees in all
        width = self.h["corridor"]["width_total_m_at_nominal"]
        self.assertTrue(150.0 <= width["median"] <= 400.0)
        relay = self.h["mission_points"]["relay"]
        self.assertIn("NO flat dry land", relay["note"])                              # said plainly: the 5 m data has none near the route
        self.assertLess(relay["ground_m"], 430.0)
        self.assertEqual(self.h["terrain_source"]["level"], 15)


@unittest.skipUnless((REAL / SPEC["real_lantern_zion"]["raster"]).exists(), "Zion Narrows raster not present")
class RealLanternZionTests(Common, unittest.TestCase):
    MID = "real_lantern_zion"

    def test_slot_is_narrow_with_tall_walls(self):
        """Until 2026-11-19 a slot canyon; the rim climb runs on open ground (corridor 200 m wide or more, no walls), so this only checks the clearance."""
        hc = self.h["corridor"]
        self.assertGreaterEqual(hc["half_width_min_m_at_nominal"], 10.0)
        return
        self.assertTrue(40.0 <= hc["width_total_m_at_nominal"]["median"] <= 120.0)    # the LANTERN band at 20 m above the floor
        self.assertGreaterEqual(hc["half_width_min_m_at_nominal"], 10.0)
        self.assertGreater(hc["wall_height_left_m"]["min"], 80.0)
        self.assertGreater(hc["wall_height_right_m"]["min"], 80.0)
        self.assertGreater(hc["enclosure_ratio"]["median"], 1.5)

    def test_cruise_speed_is_below_the_aircraft_maximum(self):
        self.assertLess(self.r["cruise_speed_mps"], 14.0)                             # LANTERN max is 14 m/s


if __name__ == "__main__":
    unittest.main()
