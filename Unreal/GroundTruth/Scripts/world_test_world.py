"""Unit tests for the WS4 world scripts. Plain python3, no editor:

  cd /Users/jake.steinerman/Developer/projects/IITSEC-DroneProtectFOB-Unreal/Unreal/GroundTruth/Scripts
  python3 -B -m unittest world_test_world -v

Covers the pure parts (geodesy, FOBHGT1 reading, schema and consistency checks, the generator, argument parsing, alignment point
selection and verdicts) and, through a FAKE `unreal` module (world_test_fake_unreal.py), the control flow of the build and alignment
scripts. The fake proves the scripts' logic runs; it says nothing about whether the real Unreal API accepts the calls.
"""
import copy
import importlib
import json
import math
import os
import random
import re
import shutil
import sys
import tempfile
import types
import unittest

sys.dont_write_bytecode = True
HERE = os.path.dirname(os.path.abspath(__file__))
PROJECT = os.path.dirname(HERE)
if HERE not in sys.path:
    sys.path.insert(0, HERE)

import world_geo as geo  # noqa: E402
import world_gen_missions as gen  # noqa: E402
import world_missions_schema as schema  # noqa: E402
import world_test_fake_unreal as fake  # noqa: E402

DOC = schema.load_missions()
_IDS = [m["mission_id"] for m in DOC["missions"]]
# Positions in missions.json by id (the file lists the locked real missions first, so the old fixed indices moved).
I_LANTERN, I_PETREL, I_HALCYON = _IDS.index("synthetic_lantern"), _IDS.index("synthetic_petrel"), _IDS.index("synthetic_halcyon")
I_R2, I_R1 = _IDS.index("real_petrel_milford_r2"), _IDS.index("real_petrel_milford")


def read_json(path):
    with open(path, "r") as handle:
        return json.load(handle)


def read_text(path):
    with open(path, "r") as handle:
        return handle.read()


def write_bytes(path, data):
    with open(path, "wb") as handle:
        handle.write(data)


def mission(aircraft="PETREL"):
    """The SYNTHETIC mission of an aircraft (the file also holds real ones)."""
    return copy.deepcopy(next(m for m in DOC["missions"] if m["aircraft_id"] == aircraft and m["synthetic"]))


# --------------------------------------------------------------------------- geodesy and FOBHGT1

class GeoTests(unittest.TestCase):
    def test_enu_roundtrip_and_known_distance(self):
        frame = geo.EnuFrame(-44.67, 167.93, 12.0)
        lat, lon, h = frame.enu_to_llh(1234.5, -987.6, 3.2)
        e, n, u = frame.llh_to_enu(lat, lon, h)
        self.assertAlmostEqual(e, 1234.5, places=3)
        self.assertAlmostEqual(n, -987.6, places=3)
        self.assertAlmostEqual(u, 3.2, places=3)
        lat2, lon2, _ = frame.enu_to_llh(0.0, 1000.0, 0.0)
        self.assertAlmostEqual((lat2 - frame.lat) * 111132.0, 1000.0, delta=15.0)   # about 111 km per degree of latitude (varies with latitude)

    def test_agrees_with_the_radar_floor_numpy_frame(self):
        try:
            import numpy  # noqa: F401
        except ImportError:
            self.skipTest("numpy not installed")
        sys.path.insert(0, os.path.join(PROJECT, "Tools", "radar_floor"))
        try:
            from rfloor import geo as rgeo
        finally:
            sys.path.pop(0)
        rng = random.Random(5)
        for _ in range(50):
            lat, lon = rng.uniform(-60, 60), rng.uniform(-180, 180)
            h0 = rng.uniform(0, 3000)
            e, n, u = rng.uniform(-5000, 5000), rng.uniform(-5000, 5000), rng.uniform(-50, 500)
            ours = geo.EnuFrame(lat, lon, h0).enu_to_llh(e, n, u)
            theirs = rgeo.EnuFrame(lat, lon, h0).enu_to_llh(e, n, u)
            self.assertAlmostEqual(ours[0], float(theirs[0]), places=9)
            self.assertAlmostEqual(ours[1], float(theirs[1]), places=9)
            self.assertAlmostEqual(ours[2], float(theirs[2]), places=4)

    def test_curvature_and_frame_up_are_inverse(self):
        self.assertAlmostEqual(geo.curvature_drop_m(6000.0), 2.825, places=2)       # RADAR_FLOOR.md: 2.8 m at 6 km
        self.assertAlmostEqual(geo.curvature_drop_m(10000.0), 7.848, places=2)
        up = geo.frame_up_m(900.0, 3000.0, 4000.0, 14.2)
        self.assertAlmostEqual(geo.abs_height_from_frame_up_m(up, 3000.0, 4000.0, 14.2), 900.0, places=9)
        self.assertEqual(geo.curvature_drop_m(1e6, None), 0.0)

    def test_unreal_axes_and_yaw(self):
        # East is +X, north is -Y (Cesium's georeference frame), up is +Z, metres to centimetres.
        self.assertEqual(geo.enu_to_ue_cm(10.0, 20.0, 3.0), (1000.0, -2000.0, 300.0))
        self.assertEqual(geo.ue_cm_to_enu(1000.0, -2000.0, 300.0), (10.0, 20.0, 3.0))
        self.assertAlmostEqual(geo.heading_deg_from_vector(1, 0), 90.0)
        self.assertAlmostEqual(geo.heading_deg_from_vector(0, 1), 0.0)
        self.assertAlmostEqual(geo.heading_deg_from_vector(-1, 0), 270.0)
        # Unreal yaw: a unit +X vector rotated by yaw points at (cos, sin) in (X, Y) = (east, south).
        for heading in (0.0, 45.0, 90.0, 135.0, 180.0, 270.0, 359.0):
            yaw = math.radians(geo.ue_yaw_deg_from_heading(heading))
            x, y = math.cos(yaw), math.sin(yaw)                    # direction in (east, south)
            east, north = x, -y
            self.assertAlmostEqual(geo.heading_deg_from_vector(east, north) % 360.0, heading % 360.0, places=6)

    def test_heightgrid_matches_the_documented_layout(self):
        m = mission()
        folder = os.path.join(PROJECT, m["floor"]["dir"])
        grid = geo.HeightGrid.from_file(os.path.join(folder, m["floor"]["ground_raster"]))
        self.assertEqual((grid.cols, grid.rows), (481, 481))
        lon0, lat0 = grid.node_lonlat(0, 0)
        self.assertAlmostEqual(lon0, grid.west)
        self.assertAlmostEqual(lat0, grid.north)                       # row 0 = NORTH
        lon1, lat1 = grid.node_lonlat(grid.rows - 1, grid.cols - 1)
        self.assertAlmostEqual(lon1, grid.east)
        self.assertAlmostEqual(lat1, grid.south)
        self.assertAlmostEqual(grid.sample(*grid.node_lonlat(100, 200)), grid.at(100, 200), places=3)
        self.assertIsNone(grid.sample(grid.west - 0.001, grid.north))
        mid = grid.sample((grid.node_lonlat(100, 200)[0] + grid.node_lonlat(100, 201)[0]) / 2, grid.node_lonlat(100, 200)[1])
        self.assertAlmostEqual(mid, (grid.at(100, 200) + grid.at(100, 201)) / 2.0, places=3)

    def test_heightgrid_rejects_garbage(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, "x.fobhgt")
            with open(path, "wb") as handle:
                handle.write(b"NOTAGRID" + b"\0" * 64)
            with self.assertRaises(ValueError):
                geo.HeightGrid.from_file(path)

    def test_floor_header_origin_height_is_the_ground_at_the_box_centre(self):
        for aircraft in ("LANTERN", "PETREL", "HALCYON"):
            m = mission(aircraft)
            grid = geo.HeightGrid.from_file(os.path.join(PROJECT, m["floor"]["dir"], m["floor"]["ground_raster"]))
            o = m["floor"]["header_mesh_origin"]
            self.assertAlmostEqual(grid.sample(o["lon"], o["lat"]), o["height_m"], delta=0.5, msg=aircraft)


# --------------------------------------------------------------------------- schema, semantics, generator

class MissionsFileTests(unittest.TestCase):
    def test_the_shipped_file_validates_with_hashes(self):
        self.assertEqual(schema.validate_document(DOC), [])

    def test_the_synthetic_missions_are_synthetic_and_labelled(self):
        synthetic = [m for m in DOC["missions"] if m["synthetic"]]
        self.assertEqual([m["aircraft_id"] for m in synthetic], ["LANTERN", "PETREL", "HALCYON"])
        for m in synthetic:
            self.assertIn("SYNTHETIC", m["label"])
            self.assertIn("ILLUSTRATIVE", m["label"])
            self.assertFalse(m["origin"]["confirmed"])
            self.assertEqual(m["status"], "placeholder")
            self.assertFalse(m["picture"]["google_3d_tiles"])
        petrel = mission("PETREL")["origin"]
        self.assertAlmostEqual(petrel["lat"], -44.67)
        self.assertAlmostEqual(petrel["lon"], 167.93)
        self.assertIn("NOT confirmed", petrel["place_note"])

    def test_the_greybox_rule_picks_the_locked_missions(self):
        """gt-flow's GTChooseMissionIdForAircraft: the first VISIBLE non-synthetic mission for the aircraft in file order (prefer real), or the first visible synthetic one.
        Mirrored here (the C++ test Test_RealMissions.cpp runs the real function on the real file)."""
        def choose(aircraft, prefer_real=True):
            first = None
            for m in DOC["missions"]:
                if m["aircraft_id"] != aircraft or m.get("hidden"):
                    continue
                first = first or m["mission_id"]
                if prefer_real != m["synthetic"]:
                    return m["mission_id"]
            return first
        self.assertEqual(choose("PETREL"), "vr_petrel_kauai_waimea")      # PLAN v0.8.8: Waimea Canyon first (Na Pali parked, box fix pending); Snake is a hidden variant
        self.assertEqual(choose("PETREL", prefer_real=False), "synthetic_petrel")
        self.assertEqual(choose("LANTERN"), "real_lantern_zion")
        self.assertEqual(choose("LANTERN", prefer_real=False), "synthetic_lantern")
        self.assertEqual(choose("HALCYON"), "synthetic_halcyon")
        self.assertEqual(_IDS[:3], ["vr_petrel_kauai_waimea", "real_petrel_snake", "real_lantern_zion"])          # the order the task asked for
        self.assertLess(_IDS.index("real_petrel_milford_r2"), _IDS.index("real_petrel_milford"))

    def test_superseded_missions_are_hidden_and_the_hidden_flag_is_validated(self):
        hidden = [m["mission_id"] for m in DOC["missions"] if m.get("hidden")]
        self.assertEqual(sorted(hidden), ["real_petrel_hells", "real_petrel_milford", "real_petrel_milford_r2", "real_petrel_snake"])
        for m in DOC["missions"]:
            if m.get("hidden"):
                self.assertTrue(m["hidden_note"])
                self.assertTrue("superseded" in m["name"] + m["hidden_note"] or "variant" in m["hidden_note"], m["mission_id"])
        for mission_id in ("vr_petrel_kauai_waimea", "real_lantern_zion", "synthetic_lantern", "synthetic_petrel", "synthetic_halcyon"):
            self.assertNotIn("hidden", next(m for m in DOC["missions"] if m["mission_id"] == mission_id))
        bad = copy.deepcopy(DOC)
        bad["missions"][I_R1].pop("hidden_note")
        self.assertTrue(any("hidden_note" in e for e in schema.validate_document(bad, check_hashes=False)))
        bad = copy.deepcopy(DOC)
        bad["missions"][I_R1]["hidden"] = False                  # only true is allowed: absent means visible
        self.assertTrue(schema.validate_structure(bad, schema.SCHEMA))
        bad = copy.deepcopy(DOC)
        for m in bad["missions"]:
            m["hidden"], m["hidden_note"] = True, "x"
        self.assertTrue(any("every mission is hidden" in e for e in schema.validate_document(bad, check_hashes=False)))

    def test_the_two_locked_missions(self):
        snake = next(m for m in DOC["missions"] if m["mission_id"] == "real_petrel_snake")
        zion = next(m for m in DOC["missions"] if m["mission_id"] == "real_lantern_zion")
        self.assertEqual((snake["aircraft_id"], snake["map"]), ("PETREL", "/Game/GroundTruth/Maps/GT_Petrel_Snake"))
        self.assertEqual((zion["aircraft_id"], zion["map"]), ("LANTERN", "/Game/GroundTruth/Maps/GT_Lantern_Zion"))
        for m, lock_start in ((snake, 22.0), (zion, 9.0)):
            header = read_json(os.path.join(PROJECT, m["floor"]["dir"], m["floor"]["header"]))
            self.assertFalse(m["synthetic"])
            self.assertIn("FICTIONAL", m["label"])
            self.assertEqual(m["lock"], {"seconds": header["lock_proposal"]["seconds"], "decay_per_second": header["lock_proposal"]["decay_per_second"]})
            self.assertEqual(m["start"]["agl_m"], lock_start)
            self.assertEqual(m["start"]["agl_m"], header["lock_proposal"]["start_agl_m"])
            self.assertEqual(m["floor"]["anchor"]["placement"], "native")
            self.assertEqual(m["origin"]["lat"], header["mesh_origin"]["lat"])
            self.assertEqual(m["origin"]["lon"], header["mesh_origin"]["lon"])
            self.assertEqual(m["origin"]["height_m"], header["mesh_origin"]["height_m"])
            self.assertFalse(m["origin"]["confirmed"])
            self.assertEqual(m["terrain_source"]["ion_asset_id"], 1)                     # Cesium World Terrain; Google stays off
            self.assertFalse(m["picture"]["google_3d_tiles"])
            self.assertIn("Cesium ion", m["attribution"])
            self.assertEqual(m["par_seconds"], header["route"]["par_time_s"] if "par_time_s" in header["route"] else m["par_seconds"])
            self.assertEqual(m["floor"]["corridor_file"], header["files"]["corridor"])
            self.assertTrue(os.path.isfile(os.path.join(PROJECT, m["floor"]["dir"], m["floor"]["corridor_file"])))
            self.assertNotIn("max_range_m", m["radar"])                                  # gt-radar chose none; nothing is invented
            self.assertNotIn("SYNTHETIC", m["label"].upper().replace("NOT SYNTHETIC", ""))
        self.assertEqual(snake["floor"]["corridor_level_agl_m"], 20.0)
        self.assertEqual(zion["floor"]["corridor_level_agl_m"], 9.0)
        self.assertEqual(zion["relay"]["prewarm"]["trigger_distance_m"], 72.0)           # 6 s at LANTERN's 12 m/s, not measured
        self.assertAlmostEqual(snake["route_length_m"], 1250.0, delta=5.0)
        self.assertAlmostEqual(zion["route_length_m"], 605.0, delta=5.0)
        self.assertIn("NOT the Virgin River Narrows", zion["origin"]["place_note"])

    def test_the_corridor_file_checks_catch_a_bad_reference(self):
        bad = copy.deepcopy(DOC)
        bad["missions"][0]["floor"]["corridor_level_agl_m"] = 33.0
        self.assertTrue(any("is not one of the corridor file's levels" in e for e in schema.validate_document(bad, check_hashes=False)))
        bad = copy.deepcopy(DOC)
        bad["missions"][0]["floor"]["corridor_file"] = "missing_corridor.json"
        self.assertTrue(any("missing corridor file" in e for e in schema.validate_document(bad, check_hashes=False)))
        bad = copy.deepcopy(DOC)
        bad["missions"][0]["floor"].pop("corridor_level_agl_m")
        self.assertTrue(any("go together" in e for e in schema.validate_document(bad, check_hashes=False)))
        bad = copy.deepcopy(DOC)
        bad["missions"][0]["floor"]["corridor_file"] = "../evil.json"
        self.assertTrue(schema.validate_structure(bad, schema.SCHEMA))

    def test_r2_differs_from_the_first_mission_only_in_the_radar_and_ids(self):
        r1 = next(m for m in DOC["missions"] if m["mission_id"] == "real_petrel_milford")
        r2 = next(m for m in DOC["missions"] if m["mission_id"] == "real_petrel_milford_r2")
        for key in ("origin", "terrain_box", "goal", "relay", "route_enu_m", "route_length_m", "par_seconds", "attribution", "terrain_source", "picture",
                    "lighting", "aircraft_id", "synthetic", "status", "terrain_type"):
            self.assertEqual(r1[key], r2[key], key)
        for key in ("anchor", "header_mesh_origin", "earth_radius_m", "floor_abs_max_m"):
            self.assertEqual(r1["floor"][key], r2["floor"][key], key)
        for key in ("enu_m", "ground_abs_m", "heading_deg"):
            self.assertEqual(r1["start"][key], r2["start"][key], key)           # same start point; only the start height was tuned
        self.assertNotEqual(r1["radar"], r2["radar"])
        self.assertNotEqual(r1["floor"]["content_hash"], r2["floor"]["content_hash"])
        self.assertEqual(r2["floor"]["content_hash"][:12], "a4593a09e026")
        self.assertEqual(r2["radar"]["antenna_height_m"], 24.0)
        self.assertAlmostEqual(r2["radar"]["enu_m"][0], -20.1, delta=0.1)
        self.assertAlmostEqual(r2["radar"]["enu_m"][1], 1150.0, delta=0.1)
        self.assertEqual(r2["leaderboard_id"], "gt-petrel-milford-r2-first-pass")
        self.assertEqual(r2["map"], "/Game/GroundTruth/Maps/GT_Petrel_Milford_R2")
        self.assertEqual(r2["map_google_variant"], "/Game/GroundTruth/Maps/GT_Petrel_Milford_R2_Google")
        self.assertFalse(r2["origin"]["confirmed"])
        self.assertIn("superseded", r1["name"])
        self.assertIn("unwinnable", r1["revision_note"])

    def test_r2_tuning_in_mission_data_and_the_first_mission_untouched(self):
        r1 = next(m for m in DOC["missions"] if m["mission_id"] == "real_petrel_milford")
        r2 = next(m for m in DOC["missions"] if m["mission_id"] == "real_petrel_milford_r2")
        self.assertEqual(r2["lock"], {"seconds": 5.0, "decay_per_second": 0.5})
        self.assertEqual(r2["start"]["agl_m"], 24.0)
        self.assertEqual(r1["start"]["agl_m"], 40.0)
        self.assertNotIn("lock", r1)
        for m in DOC["missions"]:
            if m["mission_id"] not in ("real_petrel_milford_r2", "real_petrel_snake", "real_lantern_zion", "real_petrel_hells", "vr_petrel_kauai_waimea"):
                self.assertNotIn("lock", m, m["mission_id"])
        note = r2["revision_note"]
        for needle in ("lock {seconds 5.0, decay_per_second 0.5}", "start.agl_m 24", "3.78", "11 of 12", "4.8 m", "3.0 s lock", "GREYBOX.md sections 12 to 14"):
            self.assertIn(needle, note)
        self.assertIn("24 m", r2["start"]["agl_note"])
        self.assertLess(r2["lock"]["seconds"], r2["run_limit_s"])

    def test_lock_schema_rejects_bad_values(self):
        for bad in ({"seconds": 0.0, "decay_per_second": 0.5}, {"seconds": -1.0, "decay_per_second": 0.5}, {"seconds": 5.0}, {"seconds": 5.0, "decay_per_second": -0.1},
                    {"seconds": 5.0, "decay_per_second": 0.5, "extra": 1}):
            d = copy.deepcopy(DOC)
            d["missions"][I_R2]["lock"] = bad
            self.assertTrue(schema.validate_structure(d, schema.SCHEMA), bad)

    def test_the_real_milford_mission(self):
        real = [m for m in DOC["missions"] if not m["synthetic"]]
        self.assertEqual([m["mission_id"] for m in real], ["vr_petrel_kauai_waimea", "real_petrel_snake", "real_lantern_zion", "real_petrel_milford_r2", "real_petrel_milford", "real_petrel_hells"])
        m = next(x for x in real if x["mission_id"] == "real_petrel_milford")
        self.assertEqual((m["aircraft_id"], m["status"], m["map"], m["map_google_variant"]),
                         ("PETREL", "real_first_pass", "/Game/GroundTruth/Maps/GT_Petrel_Milford", "/Game/GroundTruth/Maps/GT_Petrel_Milford_Google"))
        self.assertIn("FICTIONAL", m["label"])
        self.assertIn("ILLUSTRATIVE", m["label"])
        self.assertNotIn("SYNTHETIC", m["label"].upper().replace("NOT SYNTHETIC", ""))
        self.assertFalse(m["origin"]["confirmed"])                       # first pass: the location review is not finished
        self.assertEqual(m["floor"]["anchor"]["placement"], "native")    # real floor, no rehosting
        self.assertEqual(m["floor"]["anchor"]["height_m"], m["floor"]["header_mesh_origin"]["height_m"])
        self.assertIn("Cesium ion", m["attribution"])
        self.assertIn("Land Information New Zealand", m["attribution"])
        self.assertEqual(m["picture"], dict(m["picture"], source="cesium_world_terrain_imagery", imagery_source="bing_aerial", google_3d_tiles=False))
        self.assertEqual(m["terrain_source"]["ion_asset_id"], 1)
        self.assertTrue(m["alignment_check"]["expected_to_match_rendered_terrain"])
        self.assertEqual(m["leaderboard_id"], "gt-petrel-milford-first-pass")
        self.assertEqual(m["origin"]["lat"], m["floor"]["header_mesh_origin"]["lat"])
        self.assertEqual(m["origin"]["lon"], m["floor"]["header_mesh_origin"]["lon"])

    def test_the_real_missions_agree_with_the_gt_radar_files(self):
        for mission_id in ("real_petrel_milford", "real_petrel_milford_r2"):
            self.check_real_against_radar_files(mission_id)

    def check_real_against_radar_files(self, mission_id):
        m = next(x for x in DOC["missions"] if x["mission_id"] == mission_id)
        header = read_json(os.path.join(PROJECT, m["floor"]["dir"], m["floor"]["header"]))
        points = header["mission_points"]
        self.assertAlmostEqual(m["start"]["enu_m"][0], points["start"]["enu_from_mesh_origin_m"][0], delta=0.2)
        self.assertAlmostEqual(m["start"]["enu_m"][1], points["start"]["enu_from_mesh_origin_m"][1], delta=0.2)
        self.assertAlmostEqual(m["goal"]["enu_m"][0], points["goal"]["enu_from_mesh_origin_m"][0], delta=0.2)
        self.assertAlmostEqual(m["goal"]["enu_m"][1], points["goal"]["enu_from_mesh_origin_m"][1], delta=0.2)
        self.assertEqual(m["relay"]["enu_m"], m["goal"]["enu_m"])
        self.assertAlmostEqual(m["start"]["ground_abs_m"], points["start"]["ground_m"], delta=0.1)
        self.assertAlmostEqual(m["goal"]["ground_abs_m"], points["goal"]["ground_m"], delta=0.1)
        self.assertAlmostEqual(m["route_length_m"], header["route"]["length_m"], delta=2.0)
        self.assertEqual(m["attribution"], header["attribution"]["text"])
        self.assertEqual(m["floor"]["content_hash"], header["content_hash"])
        self.assertGreater(len(m["route_enu_m"]), 100)
        radar = header["radar"]
        self.assertAlmostEqual(m["radar"]["enu_m"][0], radar["enu_from_mesh_origin_m"][0], delta=0.1)
        self.assertAlmostEqual(m["radar"]["enu_m"][1], radar["enu_from_mesh_origin_m"][1], delta=0.1)
        self.assertEqual(m["radar"]["antenna_height_m"], radar["antenna_height_m"])

    def test_the_real_origin_height_is_the_probe_derived_value(self):
        for mission_id in ("real_petrel_milford", "real_petrel_milford_r2"):
            self.check_origin_height(mission_id)

    def check_origin_height(self, mission_id):
        m = next(x for x in DOC["missions"] if x["mission_id"] == mission_id)
        grid = geo.HeightGrid.from_file(os.path.join(PROJECT, m["floor"]["dir"], m["floor"]["ground_raster"]))
        raster = grid.sample(m["origin"]["lon"], m["origin"]["lat"])
        self.assertAlmostEqual(raster, 103.36, delta=0.05)
        self.assertAlmostEqual(m["origin"]["height_m"] - raster, 0.47, delta=0.1)        # the probe's local median correction
        self.assertIn("height_probe_20261109-163708", m["origin"]["height_note"])
        self.assertIn("39 probe points", m["origin"]["height_note"])

    def test_google_is_declared_picture_only_and_off(self):
        g = DOC["defaults"]["google_3d_tiles"]
        self.assertEqual((g["ion_asset_id"], g["role"], g["default_enabled"], g["uses_for_floor_flight_altitude_collision"]),
                         (2275207, "picture_only", False, False))

    def test_generator_output_equals_the_file(self):
        self.assertEqual(gen.render(gen.build_document()), read_text(gen.CONFIG_PATH))

    def test_generator_is_deterministic(self):
        self.assertEqual(gen.render(gen.build_document()), gen.render(gen.build_document()))

    def test_route_lengths_match_the_radar_floor_report(self):
        # RADAR_FLOOR.md section 10: centrelines about 695 m, 1504 m and 8004 m long.
        expected = {"LANTERN": 695.0, "PETREL": 1504.0, "HALCYON": 8004.0}
        for aircraft, length in expected.items():
            self.assertAlmostEqual(mission(aircraft)["route_length_m"], length, delta=0.02 * length)

    def test_json_schema_library_agrees_when_present(self):
        try:
            import jsonschema
        except ImportError:
            self.skipTest("jsonschema not installed")
        validator = jsonschema.Draft202012Validator(schema.SCHEMA)
        self.assertEqual(list(validator.iter_errors(DOC)), [])
        bad_cases = []
        for mutate in (lambda d: d["missions"][I_LANTERN].pop("label"), lambda d: d["missions"][I_PETREL].update(aircraft_id="X-WING"),
                       lambda d: d["missions"][I_HALCYON]["origin"].update(lat=95.0), lambda d: d.update(schema="other/1"),
                       lambda d: d["missions"][I_LANTERN]["floor"].update(content_hash="nothex"), lambda d: d["missions"][I_LANTERN].update(extra=1),
                       lambda d: d["defaults"]["google_3d_tiles"].update(default_enabled=True),
                       lambda d: d["missions"][I_LANTERN]["route_enu_m"].append([1.0])):
            d = copy.deepcopy(DOC)
            mutate(d)
            bad_cases.append(d)
        for d in bad_cases:
            self.assertTrue(list(validator.iter_errors(d)), "jsonschema accepted a bad document")
            self.assertTrue(schema.validate_structure(d, schema.SCHEMA), "our validator accepted a bad document")

    def _expect_failure(self, mutate, needle, hashes=False):
        d = copy.deepcopy(DOC)
        mutate(d)
        errors = schema.validate_document(d, check_hashes=hashes)
        self.assertTrue(any(needle in e for e in errors), "expected %r in %s" % (needle, errors))

    def test_semantic_breakages_are_caught(self):
        self._expect_failure(lambda d: d["missions"][I_LANTERN].update(label="A mission"), "must say SYNTHETIC")
        self._expect_failure(lambda d: d["missions"][I_PETREL]["origin"].update(confirmed=True), "cannot have a confirmed origin")
        self._expect_failure(lambda d: d["missions"][I_PETREL].update(status="chosen"), "cannot have status 'chosen'")
        self._expect_failure(lambda d: d["missions"][I_PETREL].update(synthetic=False), "needs origin.confirmed")
        self._expect_failure(lambda d: d["missions"][I_PETREL]["alignment_check"].update(expected_to_match_rendered_terrain=True), "cannot be expected to match")
        self._expect_failure(lambda d: d["missions"][I_HALCYON].update(leaderboard_id=d["missions"][I_PETREL]["leaderboard_id"]), "duplicate leaderboard_id")
        self._expect_failure(lambda d: d["missions"][I_R2].pop("attribution"), "needs the terrain credit")
        self._expect_failure(lambda d: d["missions"][I_R2].update(attribution=""), "empty string")
        self._expect_failure(lambda d: d["missions"][I_R2].update(label="Real terrain"), "must still say FICTIONAL")
        self._expect_failure(lambda d: d["missions"][I_R2].update(status="chosen"), "needs origin.confirmed")
        self._expect_failure(lambda d: d["missions"][I_R2].update(status="placeholder"), "cannot have status 'placeholder'")
        self._expect_failure(lambda d: d["missions"][I_R2]["floor"]["anchor"].update(placement="rehosted"), "native placement")
        self._expect_failure(lambda d: d["missions"].append(copy.deepcopy(d["missions"][I_R2])), "duplicate mission_id")
        self._expect_failure(lambda d: d["missions"][I_HALCYON].update(mission_id=d["missions"][I_PETREL]["mission_id"]), "duplicate mission_id")
        self._expect_failure(lambda d: d["missions"][I_PETREL]["route_enu_m"].append([5000.0, 5000.0]), "outside the terrain box")
        self._expect_failure(lambda d: d["missions"][I_PETREL].update(route_length_m=900.0), "does not match the polyline length")
        self._expect_failure(lambda d: d["missions"][I_PETREL]["start"].update(heading_deg=10.0), "off the first route segment")
        self._expect_failure(lambda d: d["missions"][I_PETREL]["start"].update(ground_abs_m=999.0), "differs from the ground raster")
        self._expect_failure(lambda d: d["missions"][I_PETREL]["floor"].update(content_hash="0" * 64), "content_hash differs")
        self._expect_failure(lambda d: d["missions"][I_PETREL]["radar"].update(enu_m=[1.0, 2.0]), "differs from the floor header")
        self._expect_failure(lambda d: d["missions"][I_PETREL]["floor"]["anchor"].update(lat=0.0), "share latitude and longitude")
        self._expect_failure(lambda d: d["missions"][I_PETREL]["floor"]["anchor"].update(placement="native"), "native floor placement")
        self._expect_failure(lambda d: d["missions"][I_PETREL]["floor"].update(floor_raster="missing.fobhgt"), "missing baked file")
        self._expect_failure(lambda d: d["missions"][I_PETREL].update(run_limit_s=10.0), "par_seconds exceeds run_limit_s")
        self._expect_failure(lambda d: d["missions"][I_PETREL]["picture"].update(google_3d_tiles=True), "picture.source is not google_3d_tiles")

    def test_a_tampered_baked_file_is_caught_by_the_hash_check(self):
        with tempfile.TemporaryDirectory() as tmp:
            shutil.copytree(os.path.join(PROJECT, "Content", "GroundTruthData", "RadarFloor", "synthetic", "synthetic_petrel"),
                            os.path.join(tmp, "Content", "GroundTruthData", "RadarFloor", "synthetic", "synthetic_petrel"))
            target = os.path.join(tmp, "Content", "GroundTruthData", "RadarFloor", "synthetic", "synthetic_petrel", "synthetic_petrel_floor.fobhgt")
            with open(target, "r+b") as handle:
                handle.seek(-4, os.SEEK_END)
                handle.write(b"\x00\x00\x80\x3f")
            one = copy.deepcopy(DOC)
            one["missions"] = [one["missions"][I_PETREL]]
            errors = schema.validate_semantics(one, project=tmp)
            self.assertTrue(any("does not match the SHA-256" in e for e in errors), errors)
            self.assertFalse(any("synthetic_petrel_floor.fobhgt" in e and "missing" in e for e in errors))

    def test_credential_shapes_are_refused_without_echoing_them(self):
        fake_jwt = "eyJhbGciOiJIUzI1NiJ9" + "." + "eyJzdWIiOiJ0ZXN0In0"          # JWT-shaped, not a credential
        for key in ("ion_access_token", "api_key", "Secret", "password"):
            d = copy.deepcopy(DOC)
            d["defaults"][key] = "x"
            errors = schema.validate_semantics(d, check_files=False)
            self.assertTrue(any("credential field" in e for e in errors), key)
        d = copy.deepcopy(DOC)
        d["missions"][I_LANTERN]["name"] = "oops " + fake_jwt
        errors = schema.find_credential_shapes(d)
        self.assertTrue(errors)
        self.assertFalse(any(fake_jwt in e for e in errors), "the offending value must not be echoed")
        d = copy.deepcopy(DOC)
        d["missions"][I_LANTERN]["name"] = "Authorization: Bearer abcdefghijklmnop1234"
        self.assertTrue(schema.find_credential_shapes(d))
        self.assertEqual(schema.find_credential_shapes(DOC), [])

    def test_cli_exit_codes(self):
        self.assertEqual(schema.main(["--no-hash"]), 0)
        with tempfile.TemporaryDirectory() as tmp:
            bad = os.path.join(tmp, "bad.json")
            with open(bad, "w") as handle:
                handle.write("{not json")
            self.assertEqual(schema.main([bad]), 1)


# --------------------------------------------------------------------------- argument parsing and plan

class BuildArgsTests(unittest.TestCase):
    def setUp(self):
        import world_build_map as wbm
        self.wbm = wbm

    def test_parse_and_select(self):
        opts = self.wbm.parse_args(["--aircraft", "petrel", "--aircraft", "LANTERN", "--variant", "google", "--replace", "--quit"])
        self.assertEqual((opts["variant"], opts["replace"], opts["quit"], opts["plan"]), ("google", True, True, False))
        chosen = self.wbm.select_missions(DOC, opts)
        # --aircraft selects every VISIBLE mission of that aircraft (the real Snake PETREL and the synthetic one), then LANTERN's
        self.assertEqual([m["mission_id"] for m in chosen], ["vr_petrel_kauai_waimea", "synthetic_petrel", "real_lantern_zion", "synthetic_lantern"])
        self.assertEqual([m["mission_id"] for m in self.wbm.select_missions(DOC, self.wbm.parse_args(["--all"]))],
                         ["vr_petrel_kauai_waimea", "real_lantern_zion", "synthetic_lantern", "synthetic_petrel", "synthetic_halcyon"])    # hidden ones are skipped
        only = self.wbm.select_missions(DOC, self.wbm.parse_args(["--mission", "real_petrel_milford_r2"]))     # but a hidden one can be named
        self.assertEqual([m["map"] for m in only], ["/Game/GroundTruth/Maps/GT_Petrel_Milford_R2"])

    def test_environment_fallback_and_errors(self):
        os.environ["GT_WORLD_ARGS"] = "--mission synthetic_halcyon --plan"
        try:
            opts = self.wbm.parse_args([])
        finally:
            del os.environ["GT_WORLD_ARGS"]
        self.assertEqual(opts["mission"], ["synthetic_halcyon"])
        self.assertTrue(opts["plan"])
        for bad in (["--bogus"], ["--variant", "sideways"], ["--mission"]):
            with self.assertRaises(SystemExit):
                self.wbm.parse_args(bad)
        with self.assertRaises(SystemExit):
            self.wbm.select_missions(DOC, self.wbm.parse_args([]))
        with self.assertRaises(SystemExit):
            self.wbm.select_missions(DOC, self.wbm.parse_args(["--mission", "nope"]))

    def test_plan_mode_needs_no_unreal(self):
        sys.modules.pop("unreal", None)
        self.assertEqual(self.wbm.main(["--mission", "synthetic_petrel", "--plan"]), 0)
        self.assertNotIn("unreal", sys.modules)
        text = "\n".join(self.wbm.plan_lines(DOC, [mission("PETREL")], "google"))
        self.assertIn("picture only", text)
        self.assertIn("GT_Petrel_Google", text)


# --------------------------------------------------------------------------- alignment points and verdicts

class AlignmentPureTests(unittest.TestCase):
    def setUp(self):
        import world_check_alignment as wca
        self.wca = wca

    def test_points_sit_on_mesh_nodes_and_are_asymmetric(self):
        for aircraft in ("LANTERN", "PETREL", "HALCYON"):
            m = mission(aircraft)
            stride = round(m["terrain_box"]["mesh_cell_m"] / m["terrain_box"]["floor_cell_m"])
            points = self.wca.pick_points(m, PROJECT)
            self.assertEqual(len(points), 5)
            self.assertEqual(len({(p["row"], p["col"]) for p in points}), 5)
            half = m["terrain_box"]["size_m"] / 2.0
            for p in points:
                self.assertEqual(p["row"] % stride, 0)
                self.assertEqual(p["col"] % stride, 0)
                self.assertLess(abs(p["enu_m"][0]), half)
                self.assertLess(abs(p["enu_m"][1]), half)
            self.assertNotEqual(sorted(p["enu_m"][0] for p in points), sorted(-p["enu_m"][0] for p in points), aircraft)
            self.assertTrue(any(p["raster_floor_abs_m"] - p["raster_ground_abs_m"] > 5.0 for p in points),
                            "%s: at least one point must have the floor above the ground so a height error shows" % aircraft)

    def test_world_coordinates_and_expected_heights(self):
        m = mission("PETREL")
        points = self.wca.pick_points(m, PROJECT)
        a, h0 = m["floor"]["anchor"], m["floor"]["header_mesh_origin"]["height_m"]
        for p in points:
            self.assertAlmostEqual(p["expected_floor_world_m"], a["height_m"] + p["raster_floor_abs_m"] - h0, places=6)
            frame = geo.EnuFrame(a["lat"], a["lon"], a["height_m"])
            e, n, _ = frame.llh_to_enu(p["world_lat"], p["world_lon"], a["height_m"])
            self.assertAlmostEqual(e, p["enu_m"][0], delta=0.02)
            self.assertAlmostEqual(n, p["enu_m"][1], delta=0.02)
        # A native placement puts the world point back at the baked lon/lat.
        native = copy.deepcopy(m)
        native["synthetic"] = native["floor"]["anchor"]["placement"] = None
        native["floor"]["anchor"] = dict(native["floor"]["header_mesh_origin"], placement="native")
        for p in self.wca.pick_points(native, PROJECT):
            self.assertAlmostEqual(p["world_lon"], p["lon"], places=7)
            self.assertAlmostEqual(p["world_lat"], p["lat"], places=7)
            self.assertAlmostEqual(p["expected_ground_world_m"], p["raster_ground_abs_m"], places=6)

    def test_verdicts(self):
        def pts(ground_err, mesh_err):
            return [{"expected_ground_world_m": 100.0, "terrain_abs_m": 100.0 + ground_err, "expected_floor_world_m": 150.0,
                     "floor_mesh_abs_m": 150.0 + mesh_err} for _ in range(5)]
        s = self.wca.summarise(pts(0.4, 0.05), 1.0, True)
        self.assertEqual((s["floor_mesh_verdict"], s["ground_verdict"]), ("PASS", "PASS"))
        s = self.wca.summarise(pts(1.4, 0.05), 1.0, True)
        self.assertEqual(s["ground_verdict"], "FAIL")
        s = self.wca.summarise(pts(1.4, 3.0), 1.0, False)
        self.assertEqual(s["floor_mesh_verdict"], "FAIL")
        self.assertTrue(s["ground_verdict"].startswith("NOT APPLICABLE"))
        partial = pts(0.0, 0.0)
        partial[2]["floor_mesh_abs_m"] = None
        self.assertTrue(self.wca.summarise(partial, 1.0, True)["floor_mesh_verdict"].startswith("INCOMPLETE"))

    def test_plan_prints_without_unreal(self):
        sys.modules.pop("unreal", None)
        self.assertEqual(self.wca.main(["--mission", "synthetic_lantern", "--plan"]), 0)
        self.assertNotIn("unreal", sys.modules)
        with self.assertRaises(SystemExit):
            self.wca.parse_args([])


# --------------------------------------------------------------------------- build flow with a FAKE unreal

class FakeEditorCase(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.mkdtemp(prefix="gt_world_test_")
        os.makedirs(os.path.join(self.tmp, "Content"))
        os.symlink(os.path.join(PROJECT, "Content", "GroundTruthData"), os.path.join(self.tmp, "Content", "GroundTruthData"))

        def bounds(path):
            match = re.search(r"/Floors/([a-z0-9_]+)/", path)
            if not match or "SM_RadarFloor" not in path:
                return None
            m = next(x for x in DOC["missions"] if x["mission_id"] == match.group(1))
            half, zrange = m["terrain_box"]["size_m"] * 50.0, (m["floor"]["floor_abs_max_m"] - m["floor"]["floor_abs_min_m"]) * 100.0
            scale = getattr(self, "mesh_scale", 1.0)
            return (-half * scale, -half * scale, 0.0), (half * scale, half * scale, zrange * scale)
        self.module, self.state = fake.install(self.tmp, bounds)
        for name in ("world_common", "world_build_map", "world_check_alignment"):
            sys.modules.pop(name, None)
        self.wc = importlib.import_module("world_common")
        self.wbm = importlib.import_module("world_build_map")
        self.addCleanup(self.cleanup)

    def cleanup(self):
        fake.uninstall()
        shutil.rmtree(self.tmp, ignore_errors=True)

    def build(self, mission_id="synthetic_petrel", variant="default", replace=False, replace_assets=False):
        m = next(x for x in DOC["missions"] if x["mission_id"] == mission_id)
        return self.wbm.build_one(self.wc, self.module, DOC, m, variant, replace, replace_assets)

    def by_tag(self, tag):
        return [a for a in self.state["world"].actors if tag in a.tags]


class FloorDisplayCapTests(FakeEditorCase):
    """floor.floor_display_cap_agl_m is opt-in: only the capped mission imports the display-only GLBs; everyone else is unchanged."""

    def mission(self, mid):
        return copy.deepcopy(next(x for x in DOC["missions"] if x["mission_id"] == mid))

    def test_only_the_manhattan_mission_sets_the_cap(self):
        capped = [m["mission_id"] for m in DOC["missions"] if "floor_display_cap_agl_m" in m["floor"]]
        self.assertEqual(capped, ["real_lantern_manhattan"])

    def test_no_cap_falls_back_to_the_normal_hashed_meshes(self):
        for mid in ("real_lantern_zion", "synthetic_petrel"):
            m = self.mission(mid)
            self.assertEqual(self.wc.floor_display_mesh_files(m), (m["floor"]["mesh_lod0"], m["floor"]["mesh_lod1"], False))

    def test_cap_selects_the_display_meshes(self):
        m = self.mission("real_lantern_manhattan")
        self.assertEqual(self.wc.floor_display_mesh_files(m),
                         ("real_lantern_manhattan_floor_display_lod0.glb", "real_lantern_manhattan_floor_display_lod1.glb", True))

    def test_cap_without_the_display_file_is_an_error_not_a_silent_fallback(self):
        m = self.mission("real_lantern_manhattan")
        m["floor"]["dir"] = self.mission("real_lantern_zion")["floor"]["dir"]
        with self.assertRaises(RuntimeError):
            self.wc.floor_display_mesh_files(m)

    def test_schema_accepts_a_positive_cap_and_rejects_a_bad_or_unbacked_one(self):
        doc = copy.deepcopy(DOC)
        self.assertEqual(schema.validate_document(doc), [])
        zion = next(m for m in doc["missions"] if m["mission_id"] == "real_lantern_zion")
        zion["floor"]["floor_display_cap_agl_m"] = 150.0       # no display GLB baked for Zion
        self.assertTrue(any("display mesh is missing" in e for e in schema.validate_document(doc)))
        zion["floor"]["floor_display_cap_agl_m"] = -5
        self.assertTrue(schema.validate_document(doc))


class ApiNameTests(unittest.TestCase):
    """Every unreal.<Enum>.<ENTRY> used by the world scripts must be a name known to exist (see ENUMS in world_test_fake_unreal.py)."""

    def test_every_enum_entry_used_exists_and_the_known_bad_name_is_gone(self):
        used = set()
        for name in ("world_common.py", "world_build_map.py", "world_check_alignment.py"):
            used.update(re.findall(r"unreal\.([A-Z][A-Za-z0-9]+)\.([A-Z][A-Z0-9_]+)\b", read_text(os.path.join(HERE, name))))
        self.assertTrue(used)
        problems = [(e, n) for e, n in sorted(used) if e not in fake.ENUMS or n not in fake.ENUMS[e]]
        self.assertEqual(problems, [], "enum entries not in the verified table (verify against the editor/headers, then add them)")
        self.assertNotIn(("CollisionResponse", "ECR_BLOCK"), used)
        self.assertNotIn(("TraceTypeQuery", "TRACE_TYPE_QUERY1"), used)            # deprecated alias; ECC_VISIBILITY is the supported name

    def test_the_strict_fake_rejects_the_name_that_failed_in_the_editor(self):
        module, _ = fake.build("/tmp", lambda path: None)
        with self.assertRaises(AttributeError):
            module.CollisionResponse.ECR_BLOCK
        self.assertEqual(module.CollisionResponseType.ECR_BLOCK, "CollisionResponseType.ECR_BLOCK")

    def test_no_script_calls_getter_methods_the_python_layer_does_not_export(self):
        # PyGenUtil.IsScriptExposedFunction skips BlueprintGetter/BlueprintSetter functions: LoadProgress must be read as a property.
        text = read_text(os.path.join(HERE, "world_check_alignment.py"))
        self.assertIn('get_editor_property("load_progress")', text)
        self.assertLess(text.index('get_editor_property("load_progress")'), text.index("get_load_progress()"))
        for name in ("world_common.py", "world_build_map.py", "world_check_alignment.py"):
            self.assertNotIn("line_trace_multi(", read_text(os.path.join(HERE, name)).replace("line_trace_multi_by_profile", ""))


class BuildFlowTests(FakeEditorCase):
    def test_default_map_has_everything_and_no_google(self):
        result = self.build()
        self.assertTrue(result["ok"], result)
        counts = result["tag_counts"]
        self.assertEqual((counts["gt:floor"], counts["gt:tileset:cwt"], counts["gt:tileset:google-picture-only"], counts["gt:radar"],
                          counts["gt:goal"], counts["gt:relay"], counts["gt:start"]), (1, 1, 0, 1, 1, 1, 2))
        self.assertEqual(counts["gt:route"], len(mission("PETREL")["route_enu_m"]))
        self.assertEqual(self.state["saved_maps"], ["/Game/GroundTruth/Maps/GT_Petrel"])
        self.assertTrue(os.path.isfile(os.path.join(self.tmp, "Content", "GroundTruth", "Maps", "GT_Petrel.umap")))
        self.assertEqual(result["imagery_asset_id"], 2)
        self.assertTrue(result["synthetic"])
        report = os.path.join(self.tmp, "Saved", "GroundTruth", "world", "build_synthetic_petrel_default.json")
        self.assertTrue(read_json(report)["ok"])

    def test_georeference_and_tilesets_carry_no_credential(self):
        self.build()
        georef = self.by_tag("DEFAULT_GEOREFERENCE")[0]
        self.assertAlmostEqual(georef.props["origin_latitude"], -44.67)
        self.assertAlmostEqual(georef.props["origin_longitude"], 167.93)
        for actor in self.state["world"].actors:
            for key, value in actor.props.items():
                if "token" in key:
                    self.assertEqual(value, "", "%s.%s must stay empty" % (actor.label, key))
        cwt = self.by_tag("gt:tileset:cwt")[0]
        self.assertEqual((cwt.props["ion_asset_id"], cwt.props["ion_access_token"], cwt.props["create_physics_meshes"]), (1, "", True))
        self.assertIs(cwt.props["georeference"], georef)
        self.assertFalse(cwt.hidden_in_game)

    def test_script_text_never_reads_the_credential(self):
        for name in ("world_common.py", "world_build_map.py", "world_check_alignment.py", "world_gen_missions.py", "world_missions_schema.py",
                     "world_geo.py"):
            text = read_text(os.path.join(HERE, name))
            for match in re.finditer(r"(os\.environ|getenv|environ\.get)[^\n]*", text):
                self.assertIn("GT_WORLD_ARGS", match.group(0), "%s reads an environment variable other than GT_WORLD_ARGS: %s" % (name, match.group(0)))
            self.assertNotIn("cesium_ion_token", text.replace("Config/Private/cesium_ion_token.txt", ""), name)

    def test_first_editor_run_fixes(self):
        """Findings of the first real run (2026-11-09): Nanite on the translucent floor mesh, deprecated sun-sky georeference, static PlayerStart."""
        result = self.build()
        self.assertIs(result["mesh"]["nanite_enabled"], False)
        sun = [a for a in self.state["world"].actors if a.cls is self.module.CesiumSunSky][0]
        self.assertNotIn("georeference", sun.props)
        start = [a for a in self.by_tag("gt:start") if a.cls.__name__ == "PlayerStart"][0]
        self.assertEqual(start.props["root_component"].props["mobility"], self.module.ComponentMobility.MOVABLE)
        for stage_asset in ("SM_RadarFloor_LOD0", "SM_RadarFloor_LOD1_Source"):
            self.assertTrue(any(stage_asset in path for path in self.state["existing_assets"]))

    def test_keep_open_sets_the_keep_alive_flag_and_default_does_not(self):
        self.assertEqual(self.wbm.main(["--mission", "synthetic_petrel"]), 0)
        self.module.EditorPythonScripting.set_keep_python_script_alive.assert_not_called()
        self.assertEqual(self.wbm.main(["--mission", "synthetic_petrel", "--replace", "--replace-assets", "--keep-open"]), 0)
        self.module.EditorPythonScripting.set_keep_python_script_alive.assert_called_once_with(True)

    def test_google_variant_adds_a_picture_only_tileset_and_hides_terrain(self):
        result = self.build(variant="google")
        self.assertTrue(result["ok"], result)
        self.assertEqual(self.state["saved_maps"], ["/Game/GroundTruth/Maps/GT_Petrel_Google"])
        google = self.by_tag("gt:tileset:google-picture-only")
        self.assertEqual(len(google), 1)
        g = google[0]
        self.assertEqual((g.props["ion_asset_id"], g.props["ion_access_token"], g.props["create_physics_meshes"]), (2275207, "", False))
        self.assertIn("gt:picture-only", g.tags)
        cwt = self.by_tag("gt:tileset:cwt")[0]
        self.assertTrue(cwt.hidden_in_game)
        self.assertTrue(cwt.props["create_physics_meshes"])             # terrain stays the truth for traces
        self.assertIsNone(result["imagery_asset_id"])                    # imagery is not streamed for a hidden terrain

    def test_google_with_physics_meshes_is_refused(self):
        original = self.wc.make_tileset

        def bad(name, ion_asset_id, tag, georef, max_sse, physics, forbid_holes, extra_tags=()):
            return original(name, ion_asset_id, tag, georef, max_sse, True if tag == self.wc.T_GOOGLE else physics, forbid_holes, extra_tags)
        self.wc.make_tileset = bad
        with self.assertRaises(RuntimeError) as ctx:
            self.build(variant="google")
        self.assertIn("Google picture-only rule", str(ctx.exception))
        self.assertEqual(self.state["saved_maps"], [])

    def test_floor_is_anchored_with_a_globe_anchor_and_has_no_collision(self):
        self.build()
        floor = self.by_tag("gt:floor")[0]
        comp = floor.props["static_mesh_component"]
        comp.set_collision_enabled.assert_called_once()
        self.assertIn("NO_COLLISION", str(comp.set_collision_enabled.call_args))
        anchors = [c for c in self.state["components"] if c.cls is self.module.CesiumGlobeAnchorComponent]
        self.assertEqual(len(anchors), 1)
        moved = anchors[0].move_to_longitude_latitude_height.call_args[0][0]
        a = mission("PETREL")["floor"]["anchor"]
        self.assertEqual((moved.x, moved.y, moved.z), (a["lon"], a["lat"], a["height_m"]))
        anchors[0].snap_to_east_south_up.assert_called_once()
        self.assertIs(anchors[0].props["georeference"], self.by_tag("DEFAULT_GEOREFERENCE")[0])
        overlays = [c for c in self.state["components"] if c.cls is self.module.CesiumIonRasterOverlay]
        self.assertEqual([(o.props["ion_asset_id"], o.props["ion_access_token"]) for o in overlays], [(2, "")])

    def test_markers_use_the_documented_frame(self):
        self.build()
        m = mission("PETREL")
        radar = self.by_tag("gt:radar")[0]
        self.assertIs(radar.parent, self.by_tag("gt:floor")[0])
        expect = self.wc.frame_location_cm(m, m["radar"]["enu_m"][0], m["radar"]["enu_m"][1], m["radar"]["antenna_abs_m"])
        self.assertAlmostEqual(radar.rel_location.x, m["radar"]["enu_m"][0] * 100.0, places=3)
        self.assertAlmostEqual(radar.rel_location.y, -m["radar"]["enu_m"][1] * 100.0, places=3)           # north is -Y
        self.assertAlmostEqual(radar.rel_location.z, expect.z, places=3)
        drop = geo.curvature_drop_m(math.hypot(*m["radar"]["enu_m"]))
        self.assertAlmostEqual(radar.rel_location.z / 100.0, m["radar"]["antenna_abs_m"] - m["floor"]["header_mesh_origin"]["height_m"] - drop, places=3)
        start = [a for a in self.by_tag("gt:start") if a.cls.__name__ == "PlayerStart"][0]
        self.assertAlmostEqual(start.rel_rotation.yaw, geo.ue_yaw_deg_from_heading(m["start"]["heading_deg"]))
        self.assertAlmostEqual(start.rel_location.z / 100.0, m["start"]["ground_abs_m"] + m["start"]["agl_m"]
                               - m["floor"]["header_mesh_origin"]["height_m"] - geo.curvature_drop_m(math.hypot(*m["start"]["enu_m"])), places=3)
        self.assertIn("gt:aircraft:PETREL", start.tags)

    def test_route_markers_are_capped_and_keep_both_ends(self):
        self.assertEqual(self.wc.route_marker_indices(33), list(range(33)))
        idx = self.wc.route_marker_indices(124)
        self.assertEqual((len(idx), idx[0], idx[-1]), (40, 0, 123))
        self.assertEqual(idx, sorted(set(idx)))

    def test_the_real_milford_map_builds_next_to_the_synthetic_one_without_replace(self):
        self.assertTrue(self.build("synthetic_petrel")["ok"])
        result = self.build("real_petrel_milford")                       # a new map name: no --replace, no deletion
        self.assertTrue(result["ok"], result)
        r2 = self.build("real_petrel_milford_r2")                          # also a new name
        self.assertTrue(r2["ok"], r2)
        self.assertEqual(self.state["saved_maps"], ["/Game/GroundTruth/Maps/GT_Petrel", "/Game/GroundTruth/Maps/GT_Petrel_Milford",
                                                    "/Game/GroundTruth/Maps/GT_Petrel_Milford_R2"])
        self.assertEqual(self.state["deleted_assets"], [])
        self.assertTrue(any(path.endswith("Floors/real_petrel_milford_r2/SM_RadarFloor_LOD0") for path in self.state["existing_assets"]))
        counts = result["tag_counts"]
        self.assertEqual((counts["gt:route"], counts["gt:tileset:google-picture-only"], counts["gt:floor"]), (40, 0, 1))
        self.assertFalse(result["synthetic"])
        self.assertEqual(result["imagery_asset_id"], 2)
        real = next(x for x in DOC["missions"] if x["mission_id"] == "real_petrel_milford")
        anchors = [c for c in self.state["components"] if c.cls is self.module.CesiumGlobeAnchorComponent]
        moved = anchors[-1].move_to_longitude_latitude_height.call_args[0][0]
        self.assertEqual((moved.x, moved.y, moved.z), (167.909081, -44.676917, 103.36))      # native: the floor stays at its own baked frame
        georef = [a for a in self.state["world"].actors if a.cls is self.module.CesiumGeoreference][0]
        self.assertAlmostEqual(georef.props["origin_height"], real["origin"]["height_m"])
        self.assertTrue(any(path.endswith("Floors/real_petrel_milford/SM_RadarFloor_LOD0") for path in self.state["existing_assets"]))
        self.assertIn("gt:real", self.by_tag("gt:floor")[0].tags)

    def test_all_three_missions_build(self):
        for mission_id in ("synthetic_lantern", "synthetic_petrel", "synthetic_halcyon", "real_petrel_milford_r2"):
            result = self.build(mission_id)
            self.assertTrue(result["ok"], (mission_id, result))
        self.assertEqual(self.state["saved_maps"], ["/Game/GroundTruth/Maps/GT_Lantern", "/Game/GroundTruth/Maps/GT_Petrel",
                                                    "/Game/GroundTruth/Maps/GT_Halcyon", "/Game/GroundTruth/Maps/GT_Petrel_Milford_R2"])

    def test_the_two_locked_missions_build_new_maps_without_replace_or_deletion(self):
        for mission_id, map_name in (("real_petrel_snake", "GT_Petrel_Snake"), ("real_lantern_zion", "GT_Lantern_Zion")):
            result = self.build(mission_id)
            self.assertTrue(result["ok"], (mission_id, result))
            self.assertFalse(result["synthetic"])
            self.assertEqual(result["imagery_asset_id"], 2)
            self.assertEqual(result["tag_counts"]["gt:tileset:google-picture-only"], 0)    # Google is never in the default map
            self.assertEqual(result["tag_counts"]["gt:floor"], 1)
            self.assertTrue(any(path.endswith("Floors/%s/SM_RadarFloor_LOD0" % mission_id) for path in self.state["existing_assets"]))
        self.assertEqual(self.state["saved_maps"], ["/Game/GroundTruth/Maps/GT_Petrel_Snake", "/Game/GroundTruth/Maps/GT_Lantern_Zion"])
        self.assertEqual(self.state["deleted_assets"], [])

    def test_wrong_import_scale_is_refused_with_numbers(self):
        self.mesh_scale = 0.01
        with self.assertRaises(RuntimeError) as ctx:
            self.build()
        self.assertIn("scale or axis problem", str(ctx.exception))
        self.assertIn("Measured", str(ctx.exception))
        self.assertEqual(self.state["saved_maps"], [])

    def test_credential_shaped_string_in_the_saved_map_fails_the_build(self):
        self.state["map_bytes"] = b"header " + "eyJhbGciOiJIUzI1NiJ9".encode() + b"." + "eyJzdWIiOiJ0ZXN0In0".encode() + b" tail"
        with self.assertRaises(RuntimeError) as ctx:
            self.build()
        self.assertIn("credential-shaped", str(ctx.exception))
        self.assertNotIn("eyJ", str(ctx.exception))
        utf16 = "x eyJhbGciOiJIUzI1NiJ9.eyJzdWIiOiJ0ZXN0In0".encode("utf-16-le")
        path = os.path.join(self.tmp, "t.bin")
        write_bytes(path, utf16)
        self.assertTrue(self.wc.scan_saved_file_for_credentials(path))
        write_bytes(path, b"plain map bytes without anything secret")
        self.assertFalse(self.wc.scan_saved_file_for_credentials(path))

    def test_existing_map_needs_replace_and_replace_uses_a_temporary_map(self):
        self.build()
        with self.assertRaises(RuntimeError) as ctx:
            self.build()
        self.assertIn("--replace", str(ctx.exception))
        self.state["existing_assets"].add("/Game/GroundTruth/Maps/Floors/synthetic_petrel/SM_RadarFloor_LOD0")
        with self.assertRaises(RuntimeError) as ctx:
            self.build(replace=True)
        self.assertIn("--replace-assets", str(ctx.exception))
        result = self.build(replace=True, replace_assets=True)
        self.assertTrue(result["ok"])
        self.assertTrue(result["temp_map_deleted"])
        self.assertTrue(self.state["new_levels"][-1].startswith("/Game/GroundTruth/Maps/_Build_synthetic_petrel_"))
        self.assertTrue(any("SM_RadarFloor_LOD0" in path for path in self.state["deleted_assets"]))
        self.assertEqual(self.state["saved_maps"][-1], "/Game/GroundTruth/Maps/GT_Petrel")

    def test_dirty_editor_and_pie_are_refused(self):
        self.state["dirty"] = True
        with self.assertRaises(RuntimeError):
            self.wc.ensure_clean_editor()

    def test_main_runs_end_to_end_and_reports_failure(self):
        self.assertEqual(self.wbm.main(["--mission", "synthetic_petrel", "--quit"]), 0)
        self.module.SystemLibrary.quit_editor.assert_called()
        self.assertEqual(self.wbm.main(["--mission", "synthetic_petrel"]), 1)             # map exists: refused
        fail = read_json(os.path.join(self.tmp, "Saved", "GroundTruth", "world", "build_failed.json"))
        self.assertFalse(fail["ok"])


class AlignmentFlowTests(FakeEditorCase):
    def run_alignment(self, mesh_error=0.0, ground_error=0.0, tiles_ready=True):
        self.build()
        import world_check_alignment as wca
        self.wca = wca
        clock = [1000.0]
        wca.time = types.SimpleNamespace(time=lambda: clock[0])
        world = self.state["world"]
        georef = [a for a in world.actors if a.cls is self.module.CesiumGeoreference][0]
        cwt, floor = self.by_tag("gt:tileset:cwt")[0], self.by_tag("gt:floor")[0]
        georef.transform_longitude_latitude_height_position_to_unreal = lambda v: fake.Vector(v.x, v.y, v.z)
        georef.transform_unreal_position_to_longitude_latitude_height = lambda v: fake.Vector(v.x, v.y, v.z)
        cwt.get_load_progress = (lambda: 100.0) if tiles_ready else (lambda: 40.0)
        m = mission("PETREL")
        points = wca.pick_points(m, PROJECT)
        by_lonlat = {(round(p["world_lon"], 7), round(p["world_lat"], 7)): p for p in points}
        origin = m["origin"]
        floor_comp = floor.props["static_mesh_component"]
        floor_comp.collision_on = False
        floor_comp.set_collision_enabled = lambda mode: setattr(floor_comp, "collision_on", "QUERY" in str(mode))
        floor_comp.get_collision_enabled = lambda: "NO_COLLISION"

        def hit(actor, lon, lat, height):
            """What line_trace_single returns: (bool, HitResult); the HitResult only offers to_dict()/to_tuple() (no exported fields)."""
            fields = {"blocking_hit": True, "impact_point": fake.Vector(lon, lat, height), "hit_actor": actor}
            return (True, types.SimpleNamespace(to_dict=lambda: dict(fields)))

        no_hit = (False, types.SimpleNamespace(to_dict=lambda: {"blocking_hit": False, "impact_point": fake.Vector(), "hit_actor": None}))
        self.trace_calls = []

        def trace(world_ctx, top, bottom, channel, complex_, ignore, debug, ignore_self, *rest):
            self.trace_calls.append((channel, tuple(a.label for a in ignore)))
            key = (round(top.x, 7), round(top.y, 7))
            p = by_lonlat.get(key)
            at_origin = key == (round(origin["lon"], 7), round(origin["lat"], 7))
            if cwt in ignore:                                              # floor phase: the terrain is ignored
                if floor_comp.collision_on and p:
                    return hit(floor, top.x, top.y, p["expected_floor_world_m"] + mesh_error)
                return no_hit
            if not tiles_ready:
                return no_hit
            if at_origin:
                return hit(cwt, top.x, top.y, 3.21)                        # the origin probe; point 0 sits at the same place
            return hit(cwt, top.x, top.y, p["expected_ground_world_m"] + ground_error)
        self.module.SystemLibrary.line_trace_single = trace
        self.state["tick_callbacks"].clear()
        opts = wca.parse_args(["--mission", "synthetic_petrel", "--timeout", "30"])
        done = {}
        self.wc.write_result = lambda name, payload: done.update(name=name, payload=payload)
        self.wc.quit_editor = lambda: done.update(quit=True)
        wca_main_result = wca.main(["--mission", "synthetic_petrel", "--timeout", "30", "--quit"])
        self.assertEqual(wca_main_result, 0)
        tick = self.state["tick_callbacks"][0]
        for _ in range(400):
            if "payload" in done:
                break
            clock[0] += 1.0
            tick(0.016)
        return done, floor_comp

    def test_pass_and_collision_is_restored(self):
        done, comp = self.run_alignment(mesh_error=0.02, ground_error=0.3)
        payload = done["payload"]
        self.assertTrue(payload["ok"], payload)
        self.assertEqual(payload["summary"]["floor_mesh_verdict"], "PASS")
        self.assertTrue(payload["summary"]["ground_verdict"].startswith("NOT APPLICABLE"))     # synthetic
        self.assertEqual(payload["summary"]["points_measured_floor_mesh"], 5)
        self.assertAlmostEqual(payload["suggested"]["origin_height_m"], 3.21)
        self.assertFalse(comp.collision_on, "the temporary collision must be restored")
        self.assertTrue(done.get("quit"))
        calls = [c.args for c in self.module.EditorPythonScripting.set_keep_python_script_alive.call_args_list]
        self.assertEqual(calls, [(True,)], "keep-alive must be set before the check starts (quit_editor is stubbed here and clears it)")
        self.assertIn("/Game/GroundTruth/Maps/GT_Petrel", self.state["loaded_levels"])
        self.assertNotIn("2275207", json.dumps(payload))                                      # Google is never measured

    def test_keep_alive_is_cleared_by_the_real_quit_helper(self):
        self.module.EditorPythonScripting.set_keep_python_script_alive.reset_mock()
        self.wc.keep_python_alive(True)
        self.wc.quit_editor()
        calls = [c.args for c in self.module.EditorPythonScripting.set_keep_python_script_alive.call_args_list]
        self.assertEqual(calls, [(True,), (False,)])
        self.module.SystemLibrary.quit_editor.assert_called()

    def test_floor_placement_error_is_a_failure(self):
        done, _ = self.run_alignment(mesh_error=4.0)
        self.assertFalse(done["payload"]["ok"])
        self.assertEqual(done["payload"]["summary"]["floor_mesh_verdict"], "FAIL")

    def test_tiles_that_never_give_a_hit_are_reported_not_hung_and_the_floor_stage_still_runs(self):
        done, comp = self.run_alignment(tiles_ready=False)
        payload = done["payload"]
        self.assertFalse(any(p["terrain_tiles_ready"] for p in payload["points"]))
        self.assertTrue(any(e["stage"] == "terrain" and "two probes in a row" in e["error"] for e in payload["errors"]))
        self.assertFalse(payload["ok"])                                       # errors make it a FAIL, with data kept
        self.assertEqual(payload["summary"]["floor_mesh_verdict"], "PASS")    # the floor stage ran regardless
        self.assertFalse(comp.collision_on)
        self.assertGreater(len(payload["diagnostics"]), 0)

    def test_trace_uses_the_visibility_channel_ignores_the_other_actor_and_reads_hits_through_to_dict(self):
        done, _ = self.run_alignment()
        channels = {c for c, _ in self.trace_calls}
        self.assertEqual(channels, {"TraceTypeQuery.ECC_VISIBILITY"})
        self.assertIn(("TraceTypeQuery.ECC_VISIBILITY", ("RadarFloor_synthetic_petrel",)), self.trace_calls)       # terrain phase ignores the floor
        self.assertIn(("TraceTypeQuery.ECC_VISIBILITY", ("Cesium World Terrain",)), self.trace_calls)             # floor phase ignores the terrain
        self.assertTrue(done["payload"]["diagnostics"][0]["blocking"])
        self.assertIn("impact_point", done["payload"]["diagnostics"][0]["keys"])


if __name__ == "__main__":
    unittest.main()
