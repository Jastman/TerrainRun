import hashlib
import json
import math
import tempfile
import unittest
from pathlib import Path

import numpy as np

from rfloor import fobhgt, geo, glb, mission
from .helpers import FlatTerrain, WallTerrain, mission_cfg, write_dem_file, NOMINAL_LAT, NOMINAL_LON


class KnownPointMissionTests(unittest.TestCase):
    """Full path on a FOBHGT1 DEM: floor raster, then sample it the way the C++ margin query does."""

    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        t = Path(cls.tmp.name)
        # ridge crest 50 m at x = +200; radar at x = -200 with a 5 m antenna; flat earth so the numbers are exact
        write_dem_file(WallTerrain(), t / "wall.fobhgt", 5.0, 1700.0)
        cls.cfg = mission_cfg("wall", t / "wall.fobhgt", 1000.0, 10.0, (-200.0, 0.0), 5.0, earth_radius_m=None, mesh_cell=20.0)
        cls.out = t / "out"
        cls.header = mission.build(cls.cfg, cls.out)
        cls.floor = fobhgt.read(cls.out / "wall_floor.fobhgt")
        cls.ground = fobhgt.read(cls.out / "wall_ground.fobhgt")
        cls.frame = geo.EnuFrame(NOMINAL_LAT, NOMINAL_LON, 0.0)

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def at(self, dem, e, n):
        lat, lon, _ = self.frame.enu_to_llh(e, n, 0.0)
        return float(dem.sample(lon, lat))

    def test_masked_point_below_floor_exposed_point_above(self):
        floor_behind = self.at(self.floor, 400.0, 0.0)           # 600 m behind the radar side of the ridge
        ground_behind = self.at(self.ground, 400.0, 0.0)
        self.assertAlmostEqual(ground_behind, 100.0, delta=0.2)
        self.assertGreater(floor_behind, 150.0)                   # the radar shadow reaches well above the ground
        margin = lambda alt: alt - floor_behind                   # the gameplay query: altitude minus floor
        self.assertLess(margin(ground_behind + 20.0), 0.0)        # a drone 20 m above the ground is hidden
        self.assertGreater(margin(floor_behind + 30.0), 0.0)      # well above the shadow it is seen
        floor_front = self.at(self.floor, -100.0, 0.0)            # radar side of the ridge
        self.assertAlmostEqual(floor_front, self.at(self.ground, -100.0, 0.0), delta=0.01)
        self.assertGreater((self.at(self.ground, -100.0, 0.0) + 1.0) - floor_front, 0.0)

    def test_floor_is_never_below_the_ground(self):
        self.assertTrue(np.all(self.floor.data >= self.ground.data - 1e-3))

    def test_header_documents_the_conventions(self):
        h = self.header
        self.assertEqual(h["schema"], "groundtruth.radar_floor/1")
        self.assertIn("ILLUSTRATIVE", h["label"])
        self.assertEqual(h["grid"]["format"], "FOBHGT1")
        self.assertEqual((h["grid"]["columns"], h["grid"]["rows"]), (self.floor.cols, self.floor.rows))
        self.assertIn("ELLIPSOIDAL", h["datum"]["vertical"])
        self.assertEqual(len(h["content_hash"]), 64)
        self.assertEqual(h["curvature"]["applied"], False)
        self.assertEqual(h["radar"]["antenna_height_m"], 5.0)
        self.assertAlmostEqual(h["radar"]["enu_from_mesh_origin_m"][0], -200.0, delta=0.5)
        self.assertEqual(h["curvature"]["drop_m_at_500_1500_6000_10000_m"], [0.0, 0.0, 0.0, 0.0])   # flat earth requested
        self.assertEqual(mission.verify(self.out, "wall"), [])

    def test_verify_detects_tampering(self):
        t = Path(self.tmp.name) / "tamper"
        mission.build(self.cfg, t)
        p = t / "wall_floor.fobhgt"
        raw = bytearray(p.read_bytes())
        raw[100] ^= 0xFF
        p.write_bytes(bytes(raw))
        self.assertTrue(any("sha256" in s for s in mission.verify(t, "wall")))


class CurvatureHeaderAndMeshTests(unittest.TestCase):
    def test_curvature_convention_in_header_and_in_the_mesh(self):
        with tempfile.TemporaryDirectory() as td:
            t = Path(td)
            write_dem_file(FlatTerrain(100.0), t / "flat.fobhgt", 50.0, 9000.0)
            cfg = mission_cfg("flat", t / "flat.fobhgt", 8000.0, 100.0, (0.0, 0.0), 50.0, earth_radius_m=6371000.0, mesh_cell=400.0)
            h = mission.build(cfg, t / "out")
            self.assertEqual(h["curvature"]["drop_m_at_500_1500_6000_10000_m"], [0.02, 0.177, 2.825, 7.848])
            self.assertEqual(h["curvature"]["earth_radius_m"], 6371000.0)
            # flat ground, antenna 50 m (horizon 25 km): everything is exposed, the floor is the ground
            self.assertEqual(h["stats"]["exposed_at_ground_fraction"], 1.0)
            # the mesh vertex is the true 3-D point in the origin's tangent frame: it sits d^2/2R below the plane
            _, pos, idx = glb.read_glb(t / "out" / "flat_floor_lod0.glb")
            e, up, nz = pos[:, 0], pos[:, 1], pos[:, 2]
            d = np.hypot(e, nz)
            expect = -(d ** 2) / (2 * 6371000.0)           # floor = ground = h0 = 100, so up = -(d^2 / 2R)
            self.assertLess(float(np.abs(up - expect).max()), 0.05)
            self.assertAlmostEqual(float(up.min()), -(4000 * math.sqrt(2)) ** 2 / (2 * 6371000.0), delta=0.05)   # corner, 2.51 m

    def test_unit_glb_structure(self):
        with tempfile.TemporaryDirectory() as td:
            t = Path(td)
            write_dem_file(WallTerrain(), t / "w.fobhgt", 10.0, 1500.0)
            cfg = mission_cfg("w", t / "w.fobhgt", 600.0, 10.0, (-200.0, 0.0), 5.0, mesh_cell=20.0)
            h = mission.build(cfg, t / "out")
            n = h["grid"]["columns"]
            for lod, key in ((0, "lod0"), (1, "lod1")):
                gltf, pos, idx = glb.read_glb(t / "out" / ("w_floor_lod%d.glb" % lod))
                m = h["meshes"][key]
                self.assertEqual(pos.shape[0], m["vertices"])
                self.assertEqual(idx.size, 3 * m["triangles"])
                self.assertEqual(m["triangles"], 2 * (m["vertex_rows"] - 1) * (m["vertex_cols"] - 1))
                tri = idx.reshape(-1, 3).astype(np.int64)
                p0, p1, p2 = pos[tri[:, 0]], pos[tri[:, 1]], pos[tri[:, 2]]
                nrm = np.cross(p1 - p0, p2 - p0)
                self.assertTrue(np.all(nrm[:, 1] > 0), "every triangle must face up (+y in glTF)")
                self.assertEqual(gltf["accessors"][0]["min"], [float(v) for v in pos.min(axis=0)])
                self.assertNotIn("extras", gltf["asset"])          # flat metadata only (Unreal importer logs on objects)
                self.assertIn("ILLUSTRATIVE", gltf["asset"]["copyright"])
                self.assertNotIn("extras", json.dumps(gltf))
            self.assertEqual(h["meshes"]["lod0"]["vertex_cols"], 31)          # 600 m / 20 m + 1
            self.assertEqual(h["meshes"]["lod1"]["vertex_cols"], 9)           # stride 8 (20 m x 4 of 10 m cells), ends included
            self.assertEqual(n, 61)


class DisplayCapMeshTests(unittest.TestCase):
    """mesh.display_cap_agl_m writes display-only GLBs; the scoring floor, hashes and normal meshes stay exactly as they were."""
    CAP = 8.0

    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        t = Path(cls.tmp.name)
        write_dem_file(WallTerrain(), t / "w.fobhgt", 10.0, 1500.0)
        cfg = mission_cfg("w", t / "w.fobhgt", 600.0, 10.0, (-200.0, 0.0), 5.0, mesh_cell=20.0)
        cls.plain = mission.build(cfg, t / "plain")
        capped = json.loads(json.dumps(cfg, default=str))
        capped["mesh"]["display_cap_agl_m"] = cls.CAP
        cls.capped = mission.build(capped, t / "capped")
        cls.t = t

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def test_no_cap_writes_no_display_file(self):
        self.assertEqual(sorted(p.name for p in (self.t / "plain").glob("*display*")), [])

    def test_cap_leaves_scoring_files_hash_and_normal_meshes_untouched(self):
        self.assertEqual(self.plain["content_hash"], self.capped["content_hash"])
        self.assertEqual(self.plain["files_sha256"], self.capped["files_sha256"])
        self.assertFalse(any("display" in k for k in self.capped["files_sha256"]))
        for name in ("w_floor.fobhgt", "w_ground.fobhgt", "w_floor_lod0.glb", "w_floor_lod1.glb", "w_floor.json"):
            self.assertEqual((self.t / "plain" / name).read_bytes(), (self.t / "capped" / name).read_bytes(), name)
        mission.verify(self.t / "capped", "w")

    def test_display_mesh_stays_under_the_cap_and_is_lower_than_the_real_floor(self):
        ground = fobhgt.read(self.t / "capped" / "w_ground.fobhgt")
        mo = self.capped["mesh_origin"]
        frame = geo.EnuFrame(mo["lat"], mo["lon"], mo["height_m"])
        for lod in (0, 1):
            _g, pos, _i = glb.read_glb(self.t / "capped" / ("w_floor_display_lod%d.glb" % lod))
            _g, real, _i = glb.read_glb(self.t / "capped" / ("w_floor_lod%d.glb" % lod))
            self.assertEqual(pos.shape, real.shape)
            lat, lon, _ = frame.enu_to_llh(pos[:, 0].astype(float), -pos[:, 2].astype(float), 0.0)
            above = pos[:, 1] + mo["height_m"] - np.array([float(ground.sample(lo, la)) for lo, la in zip(lon, lat)])
            self.assertGreaterEqual(int(np.isfinite(above).sum()), 25)    # rim vertices can sample a hair outside the raster
            self.assertLessEqual(float(np.nanmax(above)), self.CAP + 0.5)
            self.assertGreater(float(real[:, 1].max()) - float(pos[:, 1].max()), 1.0, "the cap must actually bite in this scene")
            self.assertTrue(np.all(pos[:, 1] <= real[:, 1] + 1e-3))

    def test_bad_cap_is_rejected(self):
        with self.assertRaises(ValueError):
            mission.enu_for_cap(geo.EnuFrame(NOMINAL_LAT, NOMINAL_LON, 0.0), np.array([[NOMINAL_LAT]]), np.array([[NOMINAL_LON]]),
                                np.array([[10.0]]), np.array([[0.0]]), 0.0)


class DeterminismTests(unittest.TestCase):
    def test_two_builds_are_byte_identical(self):
        with tempfile.TemporaryDirectory() as td:
            t = Path(td)
            write_dem_file(WallTerrain(), t / "w.fobhgt", 10.0, 1500.0)
            cfg = mission_cfg("w", t / "w.fobhgt", 600.0, 10.0, (-200.0, 0.0), 5.0, earth_radius_m=6371000.0, mesh_cell=20.0)
            a = mission.build(cfg, t / "a")
            b = mission.build(cfg, t / "b")
            self.assertEqual(a["content_hash"], b["content_hash"])
            for name in ("w_floor.fobhgt", "w_ground.fobhgt", "w_floor_lod0.glb", "w_floor_lod1.glb", "w_floor.json"):
                self.assertEqual((t / "a" / name).read_bytes(), (t / "b" / name).read_bytes(), name)

    def test_synthetic_mission_builds_and_is_labelled(self):
        cfg = {"mission_id": "mini", "aircraft_id": "LANTERN", "illustrative": True,
               "terrain": {"kind": "synthetic", "type": "canyon", "seed": 11, "dem_cell_m": 4.0},
               "box": {"size_m": 400, "cell_m": 4}, "radar": {"enu": [100, 100], "antenna_height_m": 10},
               "mesh": {"cell_m": 8, "lod_factor": 4, "agl_ref_m": 60}}
        with tempfile.TemporaryDirectory() as td:
            a = mission.build(cfg, Path(td) / "a")
            b = mission.build(cfg, Path(td) / "b")
            self.assertEqual(a["content_hash"], b["content_hash"])
            self.assertIn("SYNTHETIC", a["label"])
            self.assertEqual(a["terrain_source"]["kind"], "synthetic")
            self.assertEqual(mission.verify(Path(td) / "a", "mini"), [])


if __name__ == "__main__":
    unittest.main()
