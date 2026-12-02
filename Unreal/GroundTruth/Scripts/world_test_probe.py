"""Unit tests for world_make_probe_points.py (WS4). Plain python3:  python3 -B -m unittest world_test_probe -v

The C++ probe itself (Source/GroundTruth/World) cannot be run here; these tests cover the point list and the summariser with
synthetic rasters and fabricated "Cesium results" whose difference to the raster is a known mirror, per-tile flip, shift or offset.
"""
import json
import math
import os
import random
import struct
import sys
import tempfile
import unittest

sys.dont_write_bytecode = True
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import world_geo as geo  # noqa: E402
import world_make_probe_points as probe  # noqa: E402


def write_raster(path, west, south, east, north, cols, rows, fn):
    with open(path, "wb") as handle:
        handle.write(struct.pack("<8sIIdddd", b"FOBHGT1\0", cols, rows, west, south, east, north))
        values = []
        for r in range(rows):
            lat = north - r * (north - south) / (rows - 1)
            for c in range(cols):
                lon = west + c * (east - west) / (cols - 1)
                values.append(fn(lon, lat))
        handle.write(struct.pack("<%df" % len(values), *values))


def relief(lon, lat):
    """Smooth deterministic relief with features at the 0.01 to 0.05 degree scale (about 1 to 5 km)."""
    return (120.0 + 90.0 * math.sin(lon * 200.0 + 1.0) * math.cos(lat * 170.0) + 60.0 * math.sin(lat * 330.0 + lon * 90.0)
            + 40.0 * math.cos(lon * 410.0 - lat * 260.0))


class ProbeFixture(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.raster = os.path.join(cls.tmp.name, "r.fobhgt")
        write_raster(cls.raster, 167.8476, -44.6974, 167.9524, -44.6226, 210, 150, relief)
        cls.grid = geo.HeightGrid.from_file(cls.raster)

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def results_from(self, mapper, offset=0.0):
        doc, _ = probe.make_points(self.raster, probe.DEFAULT_MISSION, 8, 20)
        pts = []
        for p in doc["points"]:
            lon, lat = mapper(p["lon"], p["lat"])
            value = self.grid.sample(lon, lat)
            if value is None:
                continue
            pts.append({"id": p["id"], "lon": p["lon"], "lat": p["lat"], "sampled": True, "sampled_height_m": value + offset})
        return {"ok": True, "seconds": 3.0, "summary": {"points": len(pts), "sampled": len(pts)}, "points": pts}

    def verdict(self, results):
        return probe.analyse(results, self.grid)["verdict"]


class MakePointsTests(unittest.TestCase):
    def test_real_milford_point_list(self):
        doc, notes = probe.make_points(probe.DEFAULT_RASTER, probe.DEFAULT_MISSION, 8, 20)
        points = doc["points"]
        self.assertEqual(len(points), 64 + 4 + 20)
        self.assertEqual(len({p["id"] for p in points}), len(points))
        box = doc["box"]
        for p in points:
            self.assertTrue(box["west"] <= p["lon"] <= box["east"] and box["south"] <= p["lat"] <= box["north"], p)
        self.assertEqual(notes, [])
        names = {p["id"]: p for p in points}
        self.assertEqual((names["milford_airport"]["lon"], names["milford_airport"]["lat"]), (167.9236, -44.6733))
        self.assertEqual((names["sound_corridor_1"]["lon"], names["sound_corridor_1"]["lat"]), (167.89, -44.655))
        self.assertEqual((names["sound_corridor_2"]["lon"], names["sound_corridor_2"]["lat"]), (167.86, -44.635))
        self.assertEqual((names["mitre_peak"]["lon"], names["mitre_peak"]["lat"]), (167.8564, -44.6725))
        with open(probe.DEFAULT_MISSION) as handle:
            line = json.load(handle)["route"]["polyline_lonlat"]
        self.assertEqual((names["route_00"]["lon"], names["route_00"]["lat"]), (round(line[0][0], 6), round(line[0][1], 6)))
        self.assertEqual((names["route_19"]["lon"], names["route_19"]["lat"]), (round(line[-1][0], 6), round(line[-1][1], 6)))
        self.assertGreater(doc["route_length_m"], 1000.0)

    def test_route_points_are_equally_spaced(self):
        line = [[167.0, -44.0], [167.0, -44.005], [167.0, -44.02]]            # uneven vertices on one straight line
        pts, total = probe.route_line_points(line, 11)
        kx, ky = 111320.0 * math.cos(math.radians(-44.01)), 110574.0
        gaps = [math.hypot((b["lon"] - a["lon"]) * kx, (b["lat"] - a["lat"]) * ky) for a, b in zip(pts, pts[1:])]
        self.assertAlmostEqual(sum(gaps), total, delta=0.5)
        self.assertLess(max(gaps) - min(gaps), 0.5)

    def test_cli_writes_a_file_the_cpp_probe_can_read(self):
        with tempfile.TemporaryDirectory() as tmp:
            out = os.path.join(tmp, "p.json")
            self.assertEqual(probe.main(["make", "--out", out]), 0)
            with open(out) as handle:
                doc = json.load(handle)
            self.assertEqual(len(doc["points"]), 88)
            for p in doc["points"]:
                self.assertEqual(set(p), {"id", "lon", "lat"})
                self.assertIsInstance(p["lon"], float)


class MissionPointsTests(unittest.TestCase):
    def test_a_mission_point_list_holds_its_start_goal_relay_radar_grid_and_route_inside_the_raster(self):
        for mission_id in ("real_petrel_snake", "real_lantern_zion"):
            doc, raster = probe.mission_points(mission_id, 6, 20)
            ids = [p["id"] for p in doc["points"]]
            self.assertEqual(ids[:4], ["start", "goal", "relay", "radar"])
            self.assertEqual(len(doc["points"]), 4 + 36 + 20)
            self.assertTrue(raster.endswith(mission_id + "_ground.fobhgt") and os.path.isfile(raster))
            grid = geo.HeightGrid.from_file(raster)
            for p in doc["points"]:
                self.assertIsNotNone(grid.sample(p["lon"], p["lat"]), (mission_id, p))      # every probe point has a raster value to compare with
            self.assertGreater(doc["route_length_m"], 500.0)
        with self.assertRaises(SystemExit):
            probe.mission_points("no_such_mission", 6, 20)

    def test_cli_mission_id_writes_the_file(self):
        with tempfile.TemporaryDirectory() as tmp:
            out = os.path.join(tmp, "p.json")
            self.assertEqual(probe.main(["make", "--mission-id", "real_lantern_zion", "--grid", "4", "--out", out]), 0)
            with open(out) as handle:
                doc = json.load(handle)
            self.assertEqual(len(doc["points"]), 4 + 16 + 20)


class SummaryTests(ProbeFixture):
    def test_identical_data_matches(self):
        r = self.results_from(lambda lon, lat: (lon, lat))
        a = probe.analyse(r, self.grid)
        self.assertLess(a["hypotheses"]["baseline"]["rms"], 0.01)
        self.assertIn("matches", a["verdict"][0])

    def test_north_south_mirror_is_identified(self):
        cy = 0.5 * (self.grid.south + self.grid.north)
        r = self.results_from(lambda lon, lat: (lon, 2 * cy - lat))
        a = probe.analyse(r, self.grid)
        self.assertGreater(a["hypotheses"]["baseline"]["rms"], 20.0)
        self.assertLess(a["hypotheses"]["ns_flip"]["rms"], 0.01)
        self.assertTrue(any(v.startswith("ns_flip explains") for v in a["verdict"]), a["verdict"])
        self.assertFalse(any(v.startswith("ew_flip explains") for v in a["verdict"]))

    def test_east_west_mirror_and_rotation(self):
        cx, cy = 0.5 * (self.grid.west + self.grid.east), 0.5 * (self.grid.south + self.grid.north)
        a = probe.analyse(self.results_from(lambda lon, lat: (2 * cx - lon, lat)), self.grid)
        self.assertTrue(any(v.startswith("ew_flip explains") for v in a["verdict"]), a["verdict"])
        a = probe.analyse(self.results_from(lambda lon, lat: (2 * cx - lon, 2 * cy - lat)), self.grid)
        self.assertTrue(any(v.startswith("ns_flip+ew_flip explains") for v in a["verdict"]), a["verdict"])

    def test_per_tile_flips(self):
        a = probe.analyse(self.results_from(lambda lon, lat: (lon, probe._tile_flip(lat, 90.0))), self.grid)
        self.assertTrue(any(v.startswith("tile_ns_flip explains") for v in a["verdict"]), a["verdict"])
        a = probe.analyse(self.results_from(lambda lon, lat: (probe._tile_flip(lon, 180.0), lat)), self.grid)
        self.assertTrue(any(v.startswith("tile_ew_flip explains") for v in a["verdict"]), a["verdict"])

    def test_tile_flip_stays_inside_its_tile(self):
        for lat in (-44.6733, -44.655, -44.635, -44.6725):
            flipped = probe._tile_flip(lat, 90.0)
            self.assertEqual(math.floor((lat + 90.0) / probe.TILE_DEG), math.floor((flipped + 90.0) / probe.TILE_DEG))
            self.assertAlmostEqual(probe._tile_flip(flipped, 90.0), lat, places=9)

    def test_horizontal_shift_is_found(self):
        kx = 111320.0 * math.cos(math.radians(-44.66))
        r = self.results_from(lambda lon, lat: (lon + 60.0 / kx, lat))            # Cesium sees the raster 60 m further east
        a = probe.analyse(r, self.grid)
        shift = a["hypotheses"]["best_shift"]
        self.assertAlmostEqual(shift["east_m"], 60.0, delta=10.0)
        self.assertAlmostEqual(shift["north_m"], 0.0, delta=10.0)
        self.assertTrue(any("horizontal shift" in v for v in a["verdict"]), a["verdict"])

    def test_constant_offset_points_at_the_vertical_datum(self):
        r = self.results_from(lambda lon, lat: (lon, lat), offset=30.0)
        a = probe.analyse(r, self.grid)
        self.assertAlmostEqual(a["hypotheses"]["baseline"]["mean"], 30.0, places=3)
        self.assertTrue(any("vertical datum" in v for v in a["verdict"]), a["verdict"])

    def test_unsampled_points_are_listed_and_skipped(self):
        r = self.results_from(lambda lon, lat: (lon, lat))
        r["points"][3]["sampled"] = False
        a = probe.analyse(r, self.grid)
        self.assertEqual(a["unsampled"], [r["points"][3]["id"]])
        text = probe.format_summary(r, a)
        self.assertIn("unsampled:", text)
        self.assertIn("verdict:", text)

    def test_summarize_cli_reads_the_cpp_results_shape(self):
        pts = [{"id": "a", "lon": 167.9, "lat": -44.66, "sampled": True, "sampled_height_m": 12.5, "raster_m": 12.0, "diff_m": 0.5},
               {"id": "b", "lon": 167.91, "lat": -44.67, "sampled": False}]
        results = {"schema": "groundtruth.height_probe/1", "ok": False, "fail_reason": "1 point(s) could not be sampled", "seconds": 9.5,
                   "summary": {"points": 2, "sampled": 1}, "points": pts}
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, "res.json")
            with open(path, "w") as handle:
                json.dump(results, handle)
            self.assertEqual(probe.main(["summarize", "--results", path, "--raster", self.raster]), 0)


if __name__ == "__main__":
    unittest.main()
