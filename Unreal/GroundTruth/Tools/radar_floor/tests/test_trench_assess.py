import json
import tempfile
import unittest
from pathlib import Path

import numpy as np

import trench_assess
from rfloor import defects, fobhgt, synthetic


class DefectScanTests(unittest.TestCase):
    def test_spike_pit_drop_and_constant_run_are_counted(self):
        rng = np.random.default_rng(4)
        h = 100.0 + np.cumsum(rng.normal(0, 0.3, (60, 60)), axis=0) * 0.1
        clean = defects.scan(h, 10.0)
        self.assertEqual((clean["isolated_spikes_over_40m"], clean["isolated_pits_over_40m"]), (0, 0))
        self.assertEqual(clean["one_cell_drops_ge_100m_per_10m"], 0)
        h2 = h.copy()
        h2[30, 30] += 80.0                    # spike
        h2[10, 10] -= 80.0                    # pit
        h2[40, 5:12] = 150.0                  # constant run (a filled void / flat triangle strip)
        h2[:, 50:] += 150.0                   # a 150 m step across one cell
        d = defects.scan(h2, 10.0)
        self.assertGreaterEqual(d["isolated_spikes_over_40m"], 1)
        self.assertGreaterEqual(d["isolated_pits_over_40m"], 1)
        self.assertGreaterEqual(d["constant_height_runs_ge4_cells"], 3)
        self.assertGreaterEqual(d["one_cell_drops_ge_100m_per_10m"], 55)

    def test_cliff_bounded_flat_plateau_is_reported(self):
        h = np.zeros((120, 120))
        h[:, :] = 50.0 + np.random.default_rng(1).normal(0, 20.0, h.shape)
        h[30:90, 30:90] = 300.0               # 600 m x 600 m flat top with vertical sides
        d = defects.scan(h, 10.0)
        self.assertGreater(d["cliff_bounded_flat_plateau_km2"], 0.3)


class AssessCommandTests(unittest.TestCase):
    def test_finds_the_synthetic_canyon_and_reports_all_fields(self):
        terr = synthetic.make("canyon")
        dem, frame = synthetic.make_dem(terr, 5.0, 1250.0)
        with tempfile.TemporaryDirectory() as td:
            p = Path(td) / "canyon.fobhgt"
            fobhgt.write(p, dem)
            res = trench_assess.run(p, "synthetic_canyon", ["LANTERN"], radar=True)
        self.assertGreater(len(res["centreline_source"]), 0)
        v = res["aircraft"]["LANTERN"]
        for key in ("baseline_150m_wall_window", "scaled_wall_window"):
            w = v[key]
            self.assertIn(w["verdict"], ("TRUE corridor", "partial", "none"))
            for k in ("width_total_m", "wall_height_left_m", "enclosure_ratio", "forward_blockage", "ahead_clear_m", "tightest_bend_radius_m"):
                self.assertIn(k, w["stats"])
            self.assertIn("start", w["ends"])
        self.assertIn("defects", res)
        # the best candidate runs along the canyon: its middle is near the known centreline
        w = v["scaled_wall_window"]
        if w["verdict"] != "none":
            lon, lat = w["ends"]["start"]
            e, n, _ = frame.llh_to_enu(lat, lon, 0.0)
            self.assertLess(abs(float(n) - float(terr.centerline(e))), 60.0)

    def test_given_centreline_is_assessed_as_is(self):
        terr = synthetic.make("canyon")
        dem, frame = synthetic.make_dem(terr, 5.0, 1250.0)
        x, y = terr.route(10.0)
        la, lo, _ = frame.enu_to_llh(x, y, 0.0)
        with tempfile.TemporaryDirectory() as td:
            p = Path(td) / "canyon.fobhgt"
            fobhgt.write(p, dem)
            c = Path(td) / "route.json"
            c.write_text(json.dumps({"polyline_lonlat": [[float(a), float(b)] for a, b in zip(lo, la)]}))
            res = trench_assess.run(p, "c", ["LANTERN"], trench_assess.read_centreline(c))
        self.assertEqual(res["centreline_source"], "given")
        st = res["aircraft"]["LANTERN"]["baseline_150m_wall_window"]["stats"]
        self.assertGreater(st["wall_height_left_m"]["median"], 50.0)             # the synthetic canyon has walls of about 100 m
        self.assertLess(st["width_total_m"]["median"], 200.0)


if __name__ == "__main__":
    unittest.main()
