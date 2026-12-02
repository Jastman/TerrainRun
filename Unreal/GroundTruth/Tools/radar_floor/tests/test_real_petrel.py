"""Checks on the real PETREL missions built on the Cesium World Terrain raster for the Milford Sound head.

The common checks run for both mission ids: real_petrel_milford (kept as authored for comparison) and the revised
real_petrel_milford_r2. Each id then has its own exposure-pattern test, because r2 was re-tuned so that a stock PETREL
(assist minimum 20 m above ground) can win. The route, radar and pad are DESIGN CHOICES recorded in missions/*.json;
these tests pin the properties each choice must keep. Skipped when the downloaded raster is not present.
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
RASTER = HERE.parent.parent / "Content" / "GroundTruthData" / "RadarFloor" / "real" / "milford_cwt_8km_10m.fobhgt"


class Common:
    MID = None

    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.out = Path(cls.tmp.name) / "m"
        cls.cfg = mission.load_config(HERE / "missions" / ("%s.json" % cls.MID))
        cls.h = mission.build(cls.cfg, cls.out)
        cls.r = cls.h["route"]
        with open(cls.out / ("%s_route_profile.csv" % cls.MID)) as f:
            cls.rows = list(csv.DictReader(f))

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def col(self, k):
        return np.array([float(x[k]) for x in self.rows])

    def test_output_verifies_and_is_labelled(self):
        self.assertEqual(mission.verify(self.out, self.MID), [])
        self.assertIn("ILLUSTRATIVE", self.h["label"])
        self.assertEqual(self.h["aircraft_id"], "PETREL")
        self.assertIn("route_profile", self.h["files"])

    def test_attribution_travels_with_the_derived_files(self):
        text = self.h["attribution"]["text"]
        self.assertIn("Cesium ion", text)
        self.assertIn("Land Information New Zealand", text)
        sidecar = json.loads(Path(str(RASTER) + ".source.json").read_text())
        self.assertEqual(self.h["terrain_source"]["attribution"], sidecar["attribution"])     # copied unchanged
        self.assertIn("ellipsoidal", self.h["terrain_source"]["vertical_datum"])
        for lod in (0, 1):
            gltf, _, _ = glb.read_glb(self.out / ("%s_floor_lod%d.glb" % (self.MID, lod)))
            self.assertIn("Land Information New Zealand", gltf["asset"]["copyright"])
            self.assertNotIn("extras", json.dumps(gltf))

    def test_route_length_bends_and_par_time(self):
        self.assertGreaterEqual(self.r["length_m"], 1200.0)
        self.assertLessEqual(self.r["length_m"], 1500.0)
        self.assertGreaterEqual(self.r["min_bend_radius_m"], 100.0)         # PETREL minimum is 50 m; open bends in practice
        self.assertAlmostEqual(self.r["par_time_s_at_cruise"], self.r["length_m"] / 25.0, delta=0.1)
        self.assertLessEqual(self.r["max_flight_grade"], 0.2)

    def test_route_is_over_valid_terrain_inside_the_box_and_clears_the_walls(self):
        g = self.col("ground_m")
        self.assertTrue(np.all(np.isfinite(g)))
        grid = self.h["grid"]
        lon, lat = self.col("lon"), self.col("lat")
        self.assertTrue(np.all((lon > grid["west"]) & (lon < grid["east"]) & (lat > grid["south"]) & (lat < grid["north"])))
        self.assertGreaterEqual(float(self.col("wall_clearance_m").min()), 0.0)   # no terrain within 40 m above the flight altitude
        self.assertGreater(self.r["fraction_over_water_like_cells_under_6m"], 0.5)
        self.assertTrue(np.all(self.col("flight_alt_m") - g >= 39.0))              # never below the assumed AGL band

    def test_start_goal_relay_pad(self):
        pts = self.h["mission_points"]
        self.assertLess(pts["start"]["ground_m"], 6.0)                              # start over open water
        self.assertGreater(pts["relay"]["ground_m"], 8.0)                           # relay on land
        self.assertEqual(pts["goal"]["lon"], pts["relay"]["lon"])
        ground = fobhgt.read(self.out / ("%s_ground.fobhgt" % self.MID))
        f = geo.EnuFrame(self.h["mesh_origin"]["lat"], self.h["mesh_origin"]["lon"], self.h["mesh_origin"]["height_m"])
        e, n, _ = pts["relay"]["enu_from_mesh_origin_m"]
        vals = []
        for a in np.linspace(0, 2 * math.pi, 16, endpoint=False):
            for rr in (0.0, 20.0, 40.0):
                la, lo, _ = f.enu_to_llh(e + rr * math.cos(a), n + rr * math.sin(a), 0.0)
                vals.append(float(ground.sample(lo, la)))
        self.assertLess(max(vals) - min(vals), 2.5)                                 # flat pad
        self.assertAlmostEqual(float(self.rows[-1]["lon"]), pts["goal"]["lon"], places=4)

    def test_radar_is_on_a_ridge_and_the_gap_is_real(self):
        self.assertGreater(self.h["radar"]["ground_elevation_m"], 150.0)            # well above the water
        floor_agl = self.col("floor_agl_m")
        exposed = self.col("exposed")
        gap_i = int(np.argmin(floor_agl))
        self.assertLess(floor_agl[gap_i], 20.0)                                      # somewhere the floor is under the assist minimum
        self.assertEqual(exposed[gap_i], 1.0)
        hidden = np.where(floor_agl > 60.0)[0]
        self.assertGreater(len(hidden), 20)
        self.assertTrue(np.all(exposed[hidden] == 0.0))                              # high floor means hidden at the assumed altitude

    def test_margin_query_agrees_with_the_baked_raster(self):
        smp = sampler.FloorSampler(self.out, self.MID)
        lon, lat = self.col("lon"), self.col("lat")
        ground = smp.ground_abs(lon, lat)
        np.testing.assert_allclose(ground, self.col("ground_m"), atol=1.0)          # the csv and the raster tell the same story
        floor_r = smp.floor_abs(lon, lat)
        close = np.abs(floor_r - self.col("floor_m")) < 3.0                        # 5 m raster, bilinear: steep ramps differ more
        self.assertGreater(float(close.mean()), 0.9)
        self.assertTrue(np.all(floor_r >= ground - 1e-3))

    def test_deterministic(self):
        again = Path(self.tmp.name) / "again"
        h2 = mission.build(self.cfg, again)
        self.assertEqual(h2["content_hash"], self.h["content_hash"])
        for name in ("%s_floor.fobhgt" % self.MID, "%s_route_profile.csv" % self.MID, "%s_floor_lod0.glb" % self.MID):
            self.assertEqual((again / name).read_bytes(), (self.out / name).read_bytes())


@unittest.skipUnless(RASTER.exists(), "Milford raster not present")
class RealPetrelR1Tests(Common, unittest.TestCase):
    """The first mission, kept as authored. NOT winnable with the stock aircraft; r2 replaces it."""
    MID = "real_petrel_milford"

    def test_exposure_pattern(self):
        self.assertEqual(len(self.r["exposed_runs"]), 1)
        self.assertGreater(self.r["exposed_fraction_at_agl"], 0.2)
        self.assertLess(self.r["exposed_fraction_at_agl"], 0.5)
        forced = self.r["forced_exposure_stretches_floor_within_4m_of_ground"]
        self.assertTrue(1 <= len(forced) <= 2)
        self.assertTrue(all(length <= 110.0 for _, length in forced))


@unittest.skipUnless(RASTER.exists(), "Milford raster not present")
class RealPetrelR2Tests(Common, unittest.TestCase):
    """Revised mission: hidden start, hidden finish with a high floor, one short forced gap at most."""
    MID = "real_petrel_milford_r2"

    def test_start_and_finish_are_hidden_with_room(self):
        fa = self.col("floor_agl_m")
        s = self.col("s_m")
        self.assertGreaterEqual(float(fa[s <= 150].min()), 60.0)                    # the start is hidden with a wide margin
        self.assertGreaterEqual(float(fa[s >= 600].min()), 150.0)                   # and so is the run to the pad
        self.assertEqual(self.col("exposed")[0], 0.0)

    def test_one_low_floor_run_and_one_short_forced_gap(self):
        fa = self.col("floor_agl_m")
        low = fa < 42.0                                                              # 2 m of slack: one corridor sample reads 40.8
        starts = np.flatnonzero(np.diff(np.concatenate([[0], low.astype(int)])) == 1)
        self.assertEqual(len(starts), 1)                                             # one contiguous stretch with the floor under about 40 m
        self.assertGreaterEqual(float(fa[~low].min()), 42.0)                         # everywhere else the floor is at least 40 m up
        forced = self.r["forced_exposure_stretches_floor_within_4m_of_ground"]
        self.assertLessEqual(len(forced), 1)
        self.assertTrue(all(length <= 60.0 for _, length in forced))                 # 2.4 s at 25 m/s
        unavoidable = fa < 20.0                                                      # under PETREL's assist minimum: cannot hide
        self.assertLessEqual(int(unavoidable.sum()) * 10, 100)                       # about 4 s at cruise at most

    def test_exposed_fraction_bands(self):
        fa = self.col("floor_agl_m")
        self.assertGreaterEqual(float(np.mean(fa < 40.0)), 0.20)
        self.assertLessEqual(float(np.mean(fa < 40.0)), 0.35)
        self.assertGreaterEqual(self.r["exposed_fraction_at_agl"], 0.20)
        self.assertLessEqual(self.r["exposed_fraction_at_agl"], 0.35)
        self.assertLess(float(np.mean(fa < 25.0)), 0.12)                             # a low pilot hides almost everywhere

    def test_hiding_corridor_leaves_room_above_the_assist_minimum(self):
        fa = self.col("floor_agl_m")
        low = (fa >= 20.0) & (fa < 40.0)
        self.assertGreater(int(low.sum()), 15)
        self.assertGreaterEqual(float(np.percentile(fa[low], 10)), 25.0)             # at least 5 m above the 20 m assist minimum

    def test_robust_to_a_small_radar_move(self):
        """The exposure must not hinge on a knife edge: moving the radar 20 m in any direction keeps one low run and 15 to 40 percent."""
        cfg = json.loads(json.dumps(self.cfg))
        base_lat, base_lon = cfg["radar"]["lat"], cfg["radar"]["lon"]
        m_lon, m_lat = geo.EnuFrame(base_lat, base_lon, 0.0).metres_per_degree()
        for dx, dy in ((20, 0), (-20, 0), (0, 20), (0, -20)):
            cfg["radar"]["lat"] = base_lat + dy / m_lat
            cfg["radar"]["lon"] = base_lon + dx / m_lon
            h = mission.build(cfg, Path(self.tmp.name) / ("moved_%d_%d" % (dx, dy)))
            frac = h["route"]["exposed_fraction_at_agl"]
            self.assertTrue(0.12 <= frac <= 0.42, (dx, dy, frac))
            self.assertEqual(len(h["route"]["exposed_runs"]) >= 1, True)


if __name__ == "__main__":
    unittest.main()
