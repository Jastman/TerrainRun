"""Downloader tests: tile maths, quantized-mesh codec, dry-run safety and a fake-server apply run (no real token, no network)."""
import contextlib
import gzip
import io
import json
import math
import os
import tempfile
import unittest
from pathlib import Path
from unittest import mock

import numpy as np

import download_cwt
from rfloor import fobhgt, quantized_mesh as qm

FAKE_TOKEN = "TEST-ONLY-FAKE-TOKEN-0123456789"      # a test value; the real token is never read by any test
FAKE_ACCESS = "TEST-ONLY-FAKE-ACCESS-TOKEN-9876543210"


def plane(lon, lat):
    return 1000.0 + 5000.0 * (lon - 7.0) + 3000.0 * (lat - 45.0)


def fake_tile(z, x, y, n=17):
    west, south, east, north = qm.tile_bounds(z, x, y)
    k = np.arange(n)
    uu = np.round(k * qm.QUANT / (n - 1)).astype(np.int64)
    U, V = np.meshgrid(uu, uu)
    lon = west + (U / qm.QUANT) * (east - west)
    lat = south + (V / qm.QUANT) * (north - south)
    h = plane(lon, lat).ravel()
    idx = np.arange(n * n).reshape(n, n)
    tris = []
    for r in range(n - 1):
        for c in range(n - 1):
            a, b, d, e = idx[r, c], idx[r, c + 1], idx[r + 1, c], idx[r + 1, c + 1]
            tris += [[a, b, d], [b, e, d]]
    return qm.encode(U.ravel(), V.ravel(), h, np.array(tris), float(h.min()), float(h.max()))


class FakeIon:
    """Stands in for Cesium ion: endpoint, layer.json and tiles. Records the request URLs and headers."""

    def __init__(self, max_zoom=15, gzip_json=False, available=None, projection="EPSG:4326"):
        self.calls = []
        self.max_zoom = max_zoom
        self.gzip_json = gzip_json
        self.available = available
        self.projection = projection

    def _json(self, obj):
        raw = json.dumps(obj).encode()
        return gzip.compress(raw) if self.gzip_json else raw

    def __call__(self, url, headers):
        self.calls.append((url, dict(headers)))
        if url == download_cwt.ION_ENDPOINT:
            assert headers["Authorization"] == "Bearer " + FAKE_TOKEN
            return self._json({"url": "https://assets.example.invalid/1/", "accessToken": FAKE_ACCESS,
                               "attributions": [{"html": "Fake terrain attribution for tests", "collapsible": False}]})
        assert headers["Authorization"] == "Bearer " + FAKE_ACCESS
        if url.endswith("/layer.json"):
            layer = {"tiles": ["{z}/{x}/{y}.terrain?v={version}"], "version": "1.2.0", "maxzoom": self.max_zoom,
                     "projection": self.projection, "scheme": "tms"}
            if self.available is not None:
                layer["available"] = self.available
            return self._json(layer)
        rel = url.split("/1/", 1)[1].split("?")[0]
        z, x, y = (int(v) for v in rel.replace(".terrain", "").split("/"))
        return gzip.compress(fake_tile(z, x, y))


class TileMathTests(unittest.TestCase):
    def test_bounds_and_ranges(self):
        self.assertEqual(qm.tile_bounds(0, 0, 0), (-180.0, -90.0, 0.0, 90.0))
        self.assertEqual(qm.tile_bounds(0, 1, 0), (0.0, -90.0, 180.0, 90.0))
        self.assertEqual(qm.tile_bounds(1, 3, 1), (90.0, 0.0, 180.0, 90.0))
        x0, x1, y0, y1 = qm.tiles_for_bbox(13, 6.999, 44.999, 7.001, 45.001)
        w = qm.tile_width_deg(13)
        self.assertEqual(x0, math.floor((6.999 + 180) / w))
        self.assertLessEqual(x1 - x0, 1)
        # an exact tile boundary does not add an extra tile
        self.assertEqual(qm.tiles_for_bbox(1, 0.0, 0.0, 90.0, 90.0), (2, 2, 1, 1))

    def test_auto_level_is_finer_for_finer_cells(self):
        self.assertEqual(qm.auto_level(25.0), 13)
        self.assertGreater(qm.auto_level(2.0), qm.auto_level(25.0))


class CodecTests(unittest.TestCase):
    def test_roundtrip_and_rasterize(self):
        z, x, y = 13, 8192 + 5, 100 + 4096   # any valid tile
        raw = fake_tile(z, x, y)
        u, v, h, tris, lo, hi = qm.decode(raw)
        self.assertEqual(len(u), 17 * 17)
        self.assertEqual(len(tris), 2 * 16 * 16)
        lon, lat, hh = qm.tile_vertices_lonlat(z, x, y, u.astype(float), v.astype(float), h)
        np.testing.assert_allclose(hh, plane(lon, lat), atol=0.05)
        west, south, east, north = qm.tile_bounds(z, x, y)
        raster = np.full((40, 50), np.nan)
        qm.rasterize(raster, west, south, east, north, lon, lat, hh, tris)
        self.assertFalse(np.isnan(raster).any())
        LON, LAT = np.meshgrid(np.linspace(west, east, 50), np.linspace(north, south, 40))
        np.testing.assert_allclose(raster, plane(LON, LAT), atol=0.1)

    def test_high_water_mark_decoding(self):
        # a hand-made tile: 4 vertices, triangles (0,1,2) (2,1,3) -> codes 0,0,0 then 1,2,0
        u = np.array([0, 100, 0, 100]); v = np.array([0, 0, 100, 100])
        raw = qm.encode(u, v, np.array([5.0, 6.0, 7.0, 8.0]), np.array([[0, 1, 2], [2, 1, 3]]), 5.0, 8.0)
        du, dv, dh, tris, _, _ = qm.decode(raw)
        self.assertEqual(tris.tolist(), [[0, 1, 2], [2, 1, 3]])
        np.testing.assert_allclose(dh, [5.0, 6.0, 7.0, 8.0], atol=1e-3)


class DryRunTests(unittest.TestCase):
    def test_dry_run_reads_no_token_and_opens_no_network(self):
        out = io.StringIO()
        with tempfile.TemporaryDirectory() as td, mock.patch.object(download_cwt, "get_token", side_effect=AssertionError("token read")), \
                mock.patch("urllib.request.urlopen", side_effect=AssertionError("network used")), contextlib.redirect_stdout(out):
            dest = Path(td) / "dem.fobhgt"
            rc = download_cwt.main(["--center-lat", "45.0", "--center-lon", "7.0", "--size-m", "10000", "--cell-m", "25",
                                    "--out", str(dest)])
            self.assertEqual(rc, 0)
            self.assertFalse(dest.exists())
            self.assertEqual(list(Path(td).iterdir()), [])
        text = out.getvalue()
        self.assertIn("DRY RUN", text)
        self.assertIn("estimated_download_mb", text)
        self.assertIn("ASSUMPTION", text)

    def test_plan_numbers(self):
        p = download_cwt.plan(45.0, 7.0, 10000.0, 25.0)
        self.assertEqual(p["level"], 13)
        self.assertTrue(p["level_is_automatic"])
        self.assertGreaterEqual(p["tile_count"], 16)
        self.assertLessEqual(p["tile_count"], 49)
        self.assertGreater(p["output_grid"]["columns"], 401)               # box plus margin
        lo, hi = p["estimated_download_mb"]
        self.assertLess(lo, hi)
        p2 = download_cwt.plan(45.0, 7.0, 1000.0, 2.0)
        self.assertGreater(p2["level"], 13)


class ApplyTests(unittest.TestCase):
    def run_apply(self, td, extra=(), ion=None, environ=None):
        ion = ion or FakeIon()
        out = io.StringIO()
        err = io.StringIO()
        dest = Path(td) / "dem.fobhgt"
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            rc = download_cwt.main(["--center-lat", "45.0", "--center-lon", "7.0", "--size-m", "300", "--cell-m", "25",
                                    "--out", str(dest), "--apply", *extra], fetch=ion,
                                   environ={"CESIUM_ION_TOKEN": FAKE_TOKEN} if environ is None else environ)
        return rc, dest, ion, out.getvalue(), err.getvalue()

    def test_apply_with_a_fake_server_bakes_the_raster(self):
        with tempfile.TemporaryDirectory() as td:
            rc, dest, ion, out, err = self.run_apply(td)
            self.assertEqual(rc, 0, err)
            dem = fobhgt.read(dest)
            lon = np.array([6.9992, 7.0, 7.0006]); lat = np.array([44.9993, 45.0, 45.0008])
            np.testing.assert_allclose(dem.sample(lon, lat), plane(lon, lat), atol=0.2)
            src = json.loads((Path(td) / "dem.fobhgt.source.json").read_text())
            self.assertIn("Cesium World Terrain", src["source"])
            self.assertIn("ellipsoidal", src["vertical_datum"])
            self.assertEqual(src["attribution"][0]["html"], "Fake terrain attribution for tests")
            self.assertGreater(src["downloaded_bytes"], 0)
            for blob in (out, err, json.dumps(src), dest.read_bytes().decode("latin-1")):      # secrets never leak
                self.assertNotIn(FAKE_TOKEN, blob)
                self.assertNotIn(FAKE_ACCESS, blob)
            urls = [c[0] for c in ion.calls]
            self.assertEqual(urls[0], download_cwt.ION_ENDPOINT)
            self.assertTrue(all(FAKE_TOKEN not in u and FAKE_ACCESS not in u for u in urls))   # token only in headers

    def test_token_file_is_the_fallback_and_missing_token_is_an_error(self):
        with tempfile.TemporaryDirectory() as td:
            tf = Path(td) / "tok"
            tf.write_text(FAKE_TOKEN + "\n")
            self.assertEqual(download_cwt.get_token(str(tf), environ={}), FAKE_TOKEN)
            self.assertEqual(download_cwt.get_token(str(tf), environ={"CESIUM_ION_TOKEN": "from-env"}), "from-env")
            with self.assertRaises(download_cwt.DownloadError):
                download_cwt.get_token(str(Path(td) / "nope"), environ={})
            rc, dest, ion, out, err = self.run_apply(td, environ={"CESIUM_ION_TOKEN": ""}, extra=("--token-file", str(Path(td) / "nope")))
            self.assertEqual(rc, 2)
            self.assertFalse(dest.exists())
            self.assertEqual(ion.calls, [])

    def test_size_cap_aborts_before_any_tile_is_fetched(self):
        with tempfile.TemporaryDirectory() as td:
            rc, dest, ion, out, err = self.run_apply(td, extra=("--max-mb", "0.0001"))
            self.assertEqual(rc, 2)
            self.assertIn("exceeds --max-mb", err)
            self.assertFalse(dest.exists())
            self.assertTrue(all(".terrain" not in c[0] for c in ion.calls))

    def test_level_deeper_than_maxzoom_is_refused(self):
        with tempfile.TemporaryDirectory() as td:
            rc, dest, ion, out, err = self.run_apply(td, ion=FakeIon(max_zoom=10))
            self.assertEqual(rc, 2)
            self.assertIn("maxzoom", err)

    def test_gzip_compressed_json_and_tiles(self):
        """Regression: ion serves layer.json and the endpoint gzip-compressed; urllib does not decompress."""
        with tempfile.TemporaryDirectory() as td:
            ion = FakeIon(gzip_json=True)
            self.assertEqual(ion(download_cwt.ION_ENDPOINT, {"Authorization": "Bearer " + FAKE_TOKEN})[:2], b"\x1f\x8b")
            rc, dest, ion, out, err = self.run_apply(td, ion=ion)
            self.assertEqual(rc, 0, err)
            self.assertTrue(dest.exists())
            src = json.loads((Path(td) / "dem.fobhgt.source.json").read_text())
            self.assertEqual(src["attribution"][0]["html"], "Fake terrain attribution for tests")
            self.assertNotIn(FAKE_TOKEN, out + err)

    def test_cap_counts_the_bytes_actually_received(self):
        with tempfile.TemporaryDirectory() as td:
            # force the pre-download estimate to pass, so only the running total of received bytes can trip the cap
            with mock.patch.object(download_cwt, "EST_KB_PER_TILE", (0.0001, 0.0001)):
                rc, dest, ion, out, err = self.run_apply(td, extra=("--max-mb", "0.0006"))
            self.assertEqual(rc, 2)
            self.assertIn("Downloaded more than --max-mb", err)
            self.assertFalse(dest.exists())
            self.assertTrue(any(".terrain" in c[0] for c in ion.calls))     # it did start fetching tiles

    def test_unavailable_tiles_and_wrong_projection_are_refused(self):
        with tempfile.TemporaryDirectory() as td:
            rc, dest, ion, out, err = self.run_apply(td, ion=FakeIon(available=[[]] * 16))
            self.assertEqual(rc, 2)
            self.assertIn("not listed as available", err)
            rc, dest, ion, out, err = self.run_apply(td, ion=FakeIon(projection="EPSG:3857"))
            self.assertEqual(rc, 2)
            self.assertIn("Unsupported terrain layer", err)
            self.assertFalse(dest.exists())

    def test_errors_never_contain_the_token(self):
        class Boom(FakeIon):
            def __call__(self, url, headers):
                if url.endswith("layer.json"):
                    raise OSError("connection problem for Bearer %s and %s" % (FAKE_TOKEN, FAKE_ACCESS))
                return super().__call__(url, headers)
        with tempfile.TemporaryDirectory() as td:
            rc, dest, ion, out, err = self.run_apply(td, ion=Boom())
            self.assertEqual(rc, 2)
            self.assertNotIn(FAKE_TOKEN, err + out)
            self.assertNotIn(FAKE_ACCESS, err + out)


if __name__ == "__main__":
    unittest.main()
