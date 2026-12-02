import math
import struct
import tempfile
import unittest
from pathlib import Path

import numpy as np

from rfloor import fobhgt, geo, dem_io


class GeoTests(unittest.TestCase):
    def test_curvature_drop_convention(self):
        # 2.8 m at 6 km, 7.9 m at 10 km (R = 6,371 km, no refraction)
        self.assertAlmostEqual(float(geo.curvature_drop(6000.0)), 2.826, places=2)
        self.assertAlmostEqual(float(geo.curvature_drop(10000.0)), 7.848, places=2)
        self.assertAlmostEqual(float(geo.curvature_drop(500.0)), 0.0196, places=3)
        # standard 4/3-earth refraction (k = 0.25) reduces the drop to 3/4
        r43 = geo.effective_radius(geo.EARTH_RADIUS_M, 0.25)
        self.assertAlmostEqual(float(geo.curvature_drop(6000.0, r43)) / float(geo.curvature_drop(6000.0)), 0.75, places=6)
        self.assertEqual(float(geo.curvature_drop(6000.0, geo.effective_radius(None))), 0.0)

    def test_enu_roundtrip_and_orientation(self):
        f = geo.EnuFrame(45.0, 7.0, 500.0)
        lat, lon, h = f.enu_to_llh(1234.5, -987.6, 12.0)
        e, n, u = f.llh_to_enu(lat, lon, h)
        self.assertAlmostEqual(float(e), 1234.5, places=4)
        self.assertAlmostEqual(float(n), -987.6, places=4)
        self.assertAlmostEqual(float(u), 12.0, places=4)
        lat_e, lon_e, _ = f.enu_to_llh(1000.0, 0.0, 0.0)      # east moves longitude up
        lat_n, lon_n, _ = f.enu_to_llh(0.0, 1000.0, 0.0)      # north moves latitude up
        self.assertGreater(float(lon_e), 7.0)
        self.assertGreater(float(lat_n), 45.0)
        m_lon, m_lat = f.metres_per_degree()
        self.assertAlmostEqual(m_lat, 111_132 + 0.0, delta=600)          # about 111.1 km per degree of latitude
        self.assertAlmostEqual(m_lon, 111_320 * math.cos(math.radians(45.0)), delta=300)

    def test_curvature_is_physical(self):
        # a point 6 km east of the frame origin at the SAME ellipsoidal height sits about 2.8 m below the tangent plane
        f = geo.EnuFrame(45.0, 7.0, 0.0)
        lat, lon, _ = f.enu_to_llh(6000.0, 0.0, 0.0)
        _, _, u = f.llh_to_enu(lat, lon, 0.0)
        self.assertAlmostEqual(float(u), -2.83, delta=0.1)


class FobhgtTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)

    def _dem(self):
        rng = np.random.default_rng(5)
        return fobhgt.Dem(10.0, 44.0, 10.5, 44.4, (rng.random((9, 11)) * 100).astype(np.float32))

    def test_header_layout_matches_the_cpp_reader(self):
        dem = self._dem()
        p = Path(self.tmp.name) / "a.fobhgt"
        size = fobhgt.write(p, dem)
        raw = p.read_bytes()
        self.assertEqual(size, 48 + 9 * 11 * 4)
        self.assertEqual(raw[:8], b"FOBHGT1\0")
        self.assertEqual(struct.unpack_from("<II", raw, 8), (11, 9))                  # columns, rows
        self.assertEqual(struct.unpack_from("<dddd", raw, 16), (10.0, 44.0, 10.5, 44.4))  # west south east north
        first = struct.unpack_from("<f", raw, 48)[0]
        self.assertEqual(first, float(dem.data[0, 0]))                                # row 0 = NORTH, column 0 = WEST
        back = fobhgt.read(p)
        np.testing.assert_array_equal(back.data, dem.data)

    def test_sample_matches_a_scalar_port_of_ffobheightgrid(self):
        dem = self._dem()

        def cpp_sample(lon, lat):                      # scalar port of FFOBHeightGrid::Sample
            if lon < dem.west or lon > dem.east or lat < dem.south or lat > dem.north:
                return None
            x = (lon - dem.west) / (dem.east - dem.west) * (dem.cols - 1)
            y = (dem.north - lat) / (dem.north - dem.south) * (dem.rows - 1)
            x0, y0 = math.floor(x), math.floor(y)
            x1, y1 = min(x0 + 1, dem.cols - 1), min(y0 + 1, dem.rows - 1)
            h = lambda c, r: float(dem.data[r, c])
            lerp = lambda a, b, t: a + (b - a) * t
            return lerp(lerp(h(x0, y0), h(x1, y0), x - x0), lerp(h(x0, y1), h(x1, y1), x - x0), y - y0)

        rng = np.random.default_rng(1)
        lons = rng.uniform(10.0, 10.5, 200)
        lats = rng.uniform(44.0, 44.4, 200)
        got = dem.sample(lons, lats)
        for lo, la, g in zip(lons, lats, got):
            self.assertAlmostEqual(g, cpp_sample(lo, la), places=9)
        # corners and the upper edge clamp exactly like the C++ code
        self.assertEqual(float(dem.sample(10.5, 44.0)), float(dem.data[-1, -1]))
        self.assertEqual(float(dem.sample(10.0, 44.4)), float(dem.data[0, 0]))
        self.assertTrue(np.isnan(dem.sample(9.99, 44.1)))

    def test_rejects_bad_files_and_non_finite(self):
        dem = self._dem()
        bad = fobhgt.Dem(10.0, 44.0, 10.5, 44.4, np.where(dem.data > 50, np.nan, dem.data))
        with self.assertRaises(ValueError):
            fobhgt.write(Path(self.tmp.name) / "b.fobhgt", bad)
        p = Path(self.tmp.name) / "c.fobhgt"
        p.write_bytes(b"NOTFOBHG" + bytes(60))
        with self.assertRaises(ValueError):
            fobhgt.read(p)

    def test_reads_the_real_old_project_grid_read_only(self):
        p = Path(__file__).resolve().parents[5] / "Unreal" / "DroneProtectFOB" / "Content" / "FOBData" / "tiles" / "offline_fob" / "heights.bin"
        if not p.exists():
            self.skipTest("old project heights.bin not present")
        with open(p, "rb") as f:                              # header only; the 16.8 MB body is not needed here
            head = f.read(48)
        magic, cols, rows, w, s, e, n = struct.unpack("<8sIIdddd", head)
        self.assertEqual((magic, cols, rows), (b"FOBHGT1\0", 2049, 2049))
        self.assertAlmostEqual(w, -116.7498)
        self.assertAlmostEqual(n, 35.3998)

    def test_independent_old_project_reader_agrees(self):
        """The old project's pure-Python reader (Tools/tiles/fob_height_grid.py, read only) loads our file and agrees."""
        import importlib.util
        import sys
        old = Path(__file__).resolve().parents[5] / "Tools" / "tiles" / "fob_height_grid.py"
        if not old.exists():
            self.skipTest("old fob_height_grid.py not present")
        keep = sys.dont_write_bytecode
        sys.dont_write_bytecode = True                         # never write a .pyc into the old project
        try:
            spec = importlib.util.spec_from_file_location("old_fob_height_grid", old)
            mod = importlib.util.module_from_spec(spec)
            spec.loader.exec_module(mod)
        finally:
            sys.dont_write_bytecode = keep
        dem = self._dem()
        p = Path(self.tmp.name) / "r.fobhgt"
        fobhgt.write(p, dem)
        ref = mod.HeightGrid(p)
        rng = np.random.default_rng(2)
        for lon, lat in zip(rng.uniform(10.0, 10.5, 50), rng.uniform(44.0, 44.4, 50)):
            self.assertAlmostEqual(ref.height(lon, lat), float(dem.sample(lon, lat)), places=4)

    def test_geotiff_geographic_roundtrip(self):
        try:
            from PIL import Image, TiffImagePlugin
        except ImportError:
            self.skipTest("Pillow not installed")
        arr = (np.arange(12, dtype=np.float32).reshape(3, 4)) * 3.5
        ifd = TiffImagePlugin.ImageFileDirectory_v2()
        ifd[33550] = (0.001, 0.001, 0.0); ifd.tagtype[33550] = 12
        ifd[33922] = (0.0, 0.0, 0.0, 10.0, 45.0, 0.0); ifd.tagtype[33922] = 12
        ifd[34735] = (1, 1, 0, 3, 1024, 0, 1, 2, 1025, 0, 1, 1, 2048, 0, 1, 4326); ifd.tagtype[34735] = 3
        p = Path(self.tmp.name) / "t.tif"
        Image.fromarray(arr, mode="F").save(p, tiffinfo=ifd)
        d = dem_io.read_geotiff(p)
        np.testing.assert_array_equal(d.data, arr)
        self.assertAlmostEqual(d.west, 10.0005)            # PixelIsArea: nodes at pixel centres
        self.assertAlmostEqual(d.north, 44.9995)
        self.assertAlmostEqual(d.south, 44.9975)
        ifd2 = TiffImagePlugin.ImageFileDirectory_v2()       # no CRS: refused
        ifd2[33550] = (0.001, 0.001, 0.0); ifd2.tagtype[33550] = 12
        ifd2[33922] = (0.0, 0.0, 0.0, 10.0, 45.0, 0.0); ifd2.tagtype[33922] = 12
        p2 = Path(self.tmp.name) / "u.tif"
        Image.fromarray(arr, mode="F").save(p2, tiffinfo=ifd2)
        with self.assertRaises(ValueError):
            dem_io.read_geotiff(p2)


if __name__ == "__main__":
    unittest.main()
