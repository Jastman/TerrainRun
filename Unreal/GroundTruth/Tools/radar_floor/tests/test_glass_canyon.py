"""TR-01 GLASS CANYON (2026-11-29): target-mode route search, the street gate profile, the hand-built hero tower, and the invariants of the baked mission and its scan layout.
Synthetic inputs for the tools; the baked-data tests read the repo's real files and skip when they are absent (a checkout without Content)."""
import json
import math
import sys
import unittest
from pathlib import Path

import numpy as np

ROOT = Path(__file__).resolve().parents[3]            # Unreal/GroundTruth
for extra in (ROOT / "Tools" / "osm_landmarks", ROOT / "Scripts"):
    if str(extra) not in sys.path:
        sys.path.insert(0, str(extra))

import canyon_mission as CM  # noqa: E402
import make_gates as MG  # noqa: E402
from rfloor import fobhgt, geo, mission as RM  # noqa: E402

try:
    import gen_hero as H  # noqa: E402   (needs Pillow through gen_landmarks)
except ImportError:  # pragma: no cover
    H = None

MID = "real_lantern_manhattan"
BAKED = ROOT / "Content" / "GroundTruthData" / "RadarFloor" / "real" / MID
TOWER_AXIS_ENU = (-159.65, 610.68)      # One World Trade Center (OSM way 713565776), from gen_hero


def grid_graph(n=7, step=50.0):
    nodes, adj = {}, {}
    for i in range(n):
        for j in range(n):
            nodes[(i, j)] = np.array([i * step, j * step])
    for (i, j) in nodes:
        for di, dj in ((1, 0), (-1, 0), (0, 1), (0, -1)):
            k = (i + di, j + dj)
            if k in nodes:
                adj.setdefault((i, j), set()).add(k)
    return nodes, adj


class TargetPaths(unittest.TestCase):
    def test_every_path_ends_at_the_target_and_is_simple(self):
        nodes, adj = grid_graph()
        target = [(3, 3)]
        for seed in range(12):
            rng = np.random.default_rng(seed)
            raw = CM.target_path(nodes, adj, target, rng, (200.0, 300.0), limit=500.0, inner_m=1.0e6)
            self.assertIsNotNone(raw)
            self.assertTrue(np.allclose(raw[-1], nodes[(3, 3)]), "the path must END at the target node")
            self.assertGreaterEqual(float(np.hypot(*(raw[0] - raw[-1]))), 100.0 - 1e-9, "the start is away from the target")
            steps = np.hypot(*np.diff(raw, axis=0).T)
            self.assertTrue(np.allclose(steps, 50.0), "a path follows graph edges only")
            self.assertEqual(len({tuple(p) for p in raw}), len(raw), "no node is visited twice")

    def test_no_start_node_gives_none(self):
        nodes, adj = grid_graph()
        self.assertIsNone(CM.target_path(nodes, adj, [(3, 3)], np.random.default_rng(1), (9000.0, 9500.0), limit=500.0, inner_m=1.0e6))

    def test_perturbation_makes_different_routes(self):
        nodes, adj = grid_graph(9)
        routes = {tuple(map(tuple, CM.target_path(nodes, adj, [(4, 4)], np.random.default_rng(s), (250.0, 350.0), limit=600.0, inner_m=1.0e6))) for s in range(20)}
        self.assertGreater(len(routes), 3)


class StreetGateProfile(unittest.TestCase):
    def test_profile_fits_a_street(self):
        street, mesa = MG.PROFILES["lantern_street"], MG.PROFILES["lantern"]
        self.assertLess(street["radius_m"], mesa["radius_m"])
        self.assertLessEqual(street["kw"]["max_agl_m"], mesa["kw"]["max_agl_m"])
        offs = street["kw"]["offsets_m"]
        self.assertEqual(sorted(offs), sorted(-o for o in offs), "offsets are symmetric about the centreline")
        self.assertLess(street["start_agl_m"], 12.0)


@unittest.skipIf(H is None, "Pillow is not installed (gen_hero needs it)")
class HeroTower(unittest.TestCase):
    P = dict(centre=(0.0, 0.0), a0=math.radians(-162.5), r_base=45.96, r_top=32.58, spire_c=(0.2, 0.3), spire_r=2.85, ground_up=-12.4, ground_abs=-35.2)

    @classmethod
    def setUpClass(cls):
        cls.mesh = H.hero_mesh(cls.P)
        cls.pos = np.array(cls.mesh.pos, float)
        cls.tri = cls.pos[np.array(cls.mesh.idx).reshape(-1, 3)]
        cls.nrm = np.array(cls.mesh.nor, float)

    def test_heights_follow_the_osm_numbers(self):
        g = self.P["ground_up"]
        self.assertAlmostEqual(float(self.pos[:, 2].min()), g - H.SINK_M, places=3)
        self.assertAlmostEqual(float(self.pos[:, 2].max()), g + H.SPIRE_TOP_M + 0.8, places=3)          # the beacon tip at 541 m (1,776 ft)
        roof = np.isclose(self.pos[:, 2], g + H.ROOF_M, atol=1e-6)
        self.assertGreaterEqual(int(roof.sum()), 4, "the roof square sits at 417 m")

    def test_footprint_stays_inside_the_base_square(self):
        r = np.hypot(self.pos[:, 0] - self.P["centre"][0], self.pos[:, 1] - self.P["centre"][1])
        self.assertLessEqual(float(r.max()), self.P["r_base"] + 0.05)

    def test_roof_square_is_rotated_45_degrees_from_the_base(self):
        g = self.P["ground_up"]
        c = self.P["centre"]

        def corner_angles(z, radius):
            v = self.pos[np.isclose(self.pos[:, 2], z, atol=1e-6)]
            v = v[np.isclose(np.hypot(v[:, 0] - c[0], v[:, 1] - c[1]), radius, atol=0.05)]
            return sorted({round(math.degrees(math.atan2(p[1] - c[1], p[0] - c[0])) % 90.0, 3) for p in v})

        base = corner_angles(g + H.PODIUM_M, self.P["r_base"])
        top = corner_angles(g + H.ROOF_M, self.P["r_top"])
        self.assertEqual(len(base), 1)
        self.assertEqual(len(top), 1)
        self.assertAlmostEqual((top[0] - base[0]) % 90.0, 45.0, places=2)

    def test_walls_face_outward_and_normals_are_unit(self):
        self.assertTrue(np.all(np.isfinite(self.nrm)))
        self.assertTrue(np.allclose(np.linalg.norm(self.nrm, axis=1), 1.0, atol=1e-5))
        idx = np.array(self.mesh.idx).reshape(-1, 3)
        for t, ii in enumerate(idx):
            n = self.nrm[ii[0]]
            if abs(n[2]) > 0.9:
                continue                                          # roof, ring tops
            cen = self.tri[t].mean(axis=0)
            if cen[2] > self.P["ground_up"] + H.ROOF_M + 0.5:
                continue                                          # the crown rings (their inner walls face the axis on purpose) and the spire
            out = np.array([cen[0] - self.P["centre"][0], cen[1] - self.P["centre"][1]])
            if np.hypot(*out) < 1e-6:
                continue
            tri_n = np.cross(self.tri[t][1] - self.tri[t][0], self.tri[t][2] - self.tri[t][0])
            self.assertGreater(float(tri_n[0] * out[0] + tri_n[1] * out[1]), -1e-6, "a wall triangle winds inward (triangle %d)" % t)

    def test_mask_covers_the_footprint_only(self):
        import tempfile
        from PIL import Image
        base = [H.polar(self.P["centre"], self.P["r_base"], self.P["a0"] + 0.5 * math.pi * k) for k in range(4)]
        with tempfile.TemporaryDirectory() as d:
            path = Path(d) / "m.png"
            H.write_mask(str(path), base, 100.0, 400, 1.0)
            img = np.array(Image.open(path))
        self.assertEqual(int(img[200, 200]), 255)                 # the tower axis
        self.assertEqual(int(img[5, 5]), 0)                       # far outside


@unittest.skipUnless((BAKED / (MID + "_floor.json")).exists(), "the Glass Canyon bake is not in this checkout")
class BakedGlassCanyon(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.hdr = json.loads((BAKED / (MID + "_floor.json")).read_text())
        cls.cor = json.loads((BAKED / (MID + "_corridor.json")).read_text())
        cls.missions = json.loads((ROOT / "Config" / "missions.json").read_text())
        cls.entry = [m for m in cls.missions["missions"] if m["mission_id"] == MID][0]

    def test_bake_verifies(self):
        self.assertEqual(RM.verify(BAKED, MID), [])

    def test_missions_json_matches_the_bake(self):
        self.assertEqual(self.entry["floor"]["content_hash"], self.hdr["content_hash"])
        self.assertTrue((BAKED / self.entry["floor"]["gates_file"]).exists())
        st = self.cor["stations"]
        end = [round(st["east_m"][-1], 1), round(st["north_m"][-1], 1)]
        self.assertEqual(self.entry["goal"]["enu_m"], end)
        self.assertEqual(self.entry["relay"]["enu_m"], end)
        self.assertEqual(self.entry["status"], "real_first_pass")
        self.assertFalse(self.entry.get("hidden", False))

    def test_the_route_ends_at_the_foot_of_the_tower(self):
        end = self.entry["goal"]["enu_m"]
        d = math.hypot(end[0] - TOWER_AXIS_ENU[0], end[1] - TOWER_AXIS_ENU[1])
        self.assertTrue(40.0 < d < 70.0, "the relay is %.1f m from the tower axis; the 65 m base square puts its corner about 46 m out" % d)
        self.assertGreater(self.entry["route_length_m"], 580.0)
        self.assertLess(self.entry["route_length_m"], 680.0)

    def test_gates_are_hidden_street_sized_and_numerous(self):
        gates = json.loads((BAKED / self.entry["floor"]["gates_file"]).read_text())
        self.assertEqual(gates["count"], 7)
        for g in gates["gates"]:
            self.assertGreaterEqual(g["hidden_margin_m"], 3.99)
            self.assertAlmostEqual(g["radius_m"], 6.0)
            self.assertTrue(4.0 <= g["height_agl_m"] <= 18.0)
        self.assertEqual(self.hdr["gates"]["count"], 7)

    def test_the_run_is_exposed_only_in_one_avoidable_stretch(self):
        route = self.hdr["route"]
        self.assertEqual(len(route["exposed_runs"]), 1)
        self.assertEqual(route["forced_exposure_fraction"], 0)


@unittest.skipUnless((BAKED / (MID + "_floor.json")).exists(), "the Glass Canyon bake is not in this checkout")
class TowerScanLayout(unittest.TestCase):
    """The scan layout of One World Trade Center in Config/splat_targets.json against the bake: heights, one pick, and what the radar floor says about each part."""

    @classmethod
    def setUpClass(cls):
        cls.targets = json.loads((ROOT / "Config" / "splat_targets.json").read_text())["targets"]
        cls.entry = cls.targets[MID]
        cls.hdr = json.loads((BAKED / (MID + "_floor.json")).read_text())
        cls.mission = [m for m in json.loads((ROOT / "Config" / "missions.json").read_text())["missions"] if m["mission_id"] == MID][0]
        o = cls.hdr["mesh_origin"]
        cls.frame = geo.EnuFrame(o["lat"], o["lon"], o["height_m"])
        cls.floor = fobhgt.read(BAKED / cls.hdr["rasters"]["floor"]["file"])
        cls.ground = fobhgt.read(BAKED / cls.hdr["rasters"]["ground"]["file"])

    def sample(self, dem, e, n):
        lat, lon, _h = self.frame.enu_to_llh(e, n, 0.0)
        return float(dem.sample(lon, lat))

    def test_it_is_a_scene_target_with_one_pick(self):
        self.assertTrue(self.entry["scene_target"])
        self.assertNotIn("lod_asset_ids", self.entry)
        parts = self.entry["structures"]["parts"]
        self.assertEqual(sum(p["shape"] == "mast" for p in parts), 1)
        self.assertTrue(0.25 <= self.entry["structures"]["scan_radius_scale"] <= 8.0)
        self.assertTrue(-50.0 <= self.entry["structures"]["scan_height_add_m"] <= 400.0)

    def test_the_stack_is_contiguous_and_has_the_real_heights(self):
        parts = self.entry["structures"]["parts"]
        base0 = parts[0]["base_m"]
        top = base0
        for p in parts:
            self.assertAlmostEqual(p["base_m"], top, delta=0.06, msg=p["name"] + " does not sit on the part below")
            top = p["base_m"] + p["height_m"]
        self.assertAlmostEqual(parts[0]["height_m"], 57.0, delta=0.01)                       # podium
        self.assertAlmostEqual(parts[2]["base_m"] + parts[2]["height_m"] - base0, 417.0, delta=0.1)   # roof, 1,368 ft
        self.assertAlmostEqual(top - base0, 541.0, delta=0.1)                                # spire tip, 1,776 ft

    def test_the_tower_axis_is_where_the_osm_footprint_is(self):
        relay = self.mission["relay"]["enu_m"]
        p = self.entry["structures"]["parts"][0]
        self.assertAlmostEqual(relay[0] + p["east_m"], TOWER_AXIS_ENU[0], delta=0.05)
        self.assertAlmostEqual(relay[1] + p["north_m"], TOWER_AXIS_ENU[1], delta=0.05)

    def test_the_podium_is_hidden_and_the_upper_tower_is_seen_at_the_probe(self):
        relay = self.mission["relay"]["enu_m"]
        relay_ground = self.mission["relay"]["ground_abs_m"]
        parts = self.entry["structures"]["parts"]
        probe = (relay[0] + parts[0]["probe_east_m"], relay[1] + parts[0]["probe_north_m"])
        floor_abs = self.sample(self.floor, *probe)
        by_name = {p["name"]: p for p in parts}
        roof = lambda p: relay_ground + p["base_m"] + p["height_m"]              # noqa: E731  (the flow's rule: roof = anchor ground + base + height)
        self.assertLess(roof(by_name["Podium base"]), floor_abs, "the podium must read as hidden")
        self.assertLess(roof(by_name["Lower tower"]), floor_abs, "the lower tower must read as hidden")
        self.assertGreater(roof(by_name["Upper tower"]), floor_abs, "the upper tower must read as seen")
        self.assertGreater(roof(by_name["Spire"]), floor_abs)
        # and inside the footprint the baked floor is the roof itself, which is why the layout reads it on the street
        inside = self.sample(self.floor, *TOWER_AXIS_ENU)
        self.assertGreater(inside, 400.0)


if __name__ == "__main__":
    unittest.main()
