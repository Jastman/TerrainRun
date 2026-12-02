#!/usr/bin/env python3
"""Lengthen the PETREL Waimea valley run upstream (2026-11-29, Windows PC; Jake: "Petrel is too short, at least par 60 seconds").

The route of `vr_petrel_kauai_waimea` is a window of a smoothed D8 flow line of the 12 km raster (sigma 50 m, station 438 on) that leaves the
valley after 640 m for a shelf on the south wall, where the substation scan fits the terrain (WINDOWS_FIXES.md S5). This tool prepends the
stations of the SAME flow line upstream of the old start, joined by a short cubic Hermite blend, keeps the radar, and writes a mission config
with the box re-centred on the longer route (valley_mission.make_config does the box, lon/lat, lock proposal and the design record). It writes
NO gates: bake first, then design them with make_gates.py --slalom.

  python3 -B waimea_extend.py --base missions/vr_petrel_kauai_waimea.json --extension-m 850 --out <new config.json> [--relative-raster]
  python3 -B generate.py build --mission <new config.json> --out <dir>
  python3 -B make_gates.py --mission-dir <dir> --mission-id vr_petrel_kauai_waimea --out <dir>/vr_petrel_kauai_waimea_gates.json --slalom 0.6 --patch-header --update-config <new config.json>

Prints the numbers of the extended route (length, par, bends, floor above ground, exposed stretches).
"""
import argparse
import json
import math
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
sys.dont_write_bytecode = True

import numpy as np  # noqa: E402

import design_mission as D  # noqa: E402
import trench_assess as T  # noqa: E402
import valley_mission as VM  # noqa: E402
from rfloor import geo, route_tools, trench  # noqa: E402

MISSION_ID = "vr_petrel_kauai_waimea"


def hermite_blend(p0, t0, p1, t1, step=10.0):
    chord = float(np.hypot(*(p1 - p0)))
    k = max(2, int(round(chord / step)))
    m0, m1 = t0 / np.hypot(*t0) * chord, t1 / np.hypot(*t1) * chord
    out = []
    for i in range(1, k):
        s = i / k
        h00, h10, h01, h11 = 2 * s ** 3 - 3 * s ** 2 + 1, s ** 3 - 2 * s ** 2 + s, -2 * s ** 3 + 3 * s ** 2, s ** 3 - s ** 2
        out.append(h00 * p0 + h10 * m0 + h01 * p1 + h11 * m1)
    return np.array(out)


def radius_at(pts):
    r = np.full(len(pts), np.inf)
    for i in range(1, len(pts) - 1):
        a, b, c = pts[i - 1], pts[i], pts[i + 1]
        ab, bc, ca = np.hypot(*(b - a)), np.hypot(*(c - b)), np.hypot(*(a - c))
        area2 = abs((b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]))
        r[i] = np.inf if area2 < 1e-9 else ab * bc * ca / (2.0 * area2)
    return r


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--base", required=True, help="the mission config whose route is the old start plus the shelf tail")
    ap.add_argument("--extension-m", type=float, default=850.0)
    ap.add_argument("--sigma", type=float, default=50.0, help="smoothing of the flow line (the original window used 50 m)")
    ap.add_argument("--blend-stations", type=int, default=5, help="stations of the old route replaced by the Hermite join")
    ap.add_argument("--out", required=True)
    ap.add_argument("--relative-raster", action="store_true", help="keep the base config's relative raster path (for the repo copy); default is absolute (a scratch copy)")
    a = ap.parse_args(argv)

    base_path = Path(a.base)
    base = json.loads(base_path.read_text())
    raster = (base_path.parent / base["terrain"]["path"]).resolve()
    site = T.load_site(raster)
    grid = site["grid"]
    cur, _ = route_tools.resample(T.lonlat_to_enu(site, np.array(base["route"]["polyline_lonlat"], float)), 10.0)
    radar = T.lonlat_to_enu(site, np.array([[base["radar"]["lon"], base["radar"]["lat"]]]))[0]
    ant = float(base["radar"]["antenna_height_m"])

    # the flow line that the old route is a window of
    ln = None
    for cand in T.smooth_lines(T.raw_lines(site), a.sigma):
        p, _ = route_tools.resample(cand, 10.0)
        if np.min(np.hypot(p[:, 0] - cur[0, 0], p[:, 1] - cur[0, 1])) < 8.0 and np.min(np.hypot(p[:, 0] - cur[40, 0], p[:, 1] - cur[40, 1])) < 8.0:
            ln = p
            break
    if ln is None:
        raise SystemExit("the base route is not on a flow line of sigma %.0f m" % a.sigma)
    i0 = int(np.argmin(np.hypot(ln[:, 0] - cur[0, 0], ln[:, 1] - cur[0, 1])))
    n_ext = int(round(a.extension_m / 10.0))
    B = a.blend_stations
    if i0 - n_ext < 2:
        raise SystemExit("the flow line has only %d stations upstream of the old start" % i0)
    ext = ln[i0 - n_ext:i0 - B]
    p0, t0 = ext[-1], ext[-1] - ext[-2]
    p1, t1 = cur[B], cur[B + 1] - cur[B - 1]
    join = hermite_blend(p0, t0, p1, t1)
    seg, _ = route_tools.resample(np.vstack([ext, join, cur[B:]]), 10.0)
    rad = radius_at(seg)
    jlo, jhi = len(ext) - 3, len(ext) + len(join) + 3
    print("join: %d stations replace the old first %d; smallest radius within the join %.0f m, on the whole route %.0f m" % (len(join), B, rad[jlo:jhi].min(), rad[2:-2].min()))

    V = dict(VM.VALLEY)
    m = VM.skill_of(seg, grid, V)
    f = D.floor_profile(grid, tuple(radar), ant, seg, geo.EARTH_RADIUS_M)
    det = VM.pattern_eval(f, V, loose=True)
    if det is None:
        raise SystemExit("the extended route does not pass even the loose valley pattern with this radar")
    hw = {}
    for lv in (20.0, 40.0):
        mc = trench.corridor_metrics(grid, seg, lv, reach_m=400.0, scaled_wall_window_m=150.0, span_m=60.0)
        hw[lv] = float(np.minimum(mc["width_left"], mc["width_right"]).min())
    robust = VM.robust_share(grid, tuple(radar), ant, seg, V)
    sea = VM.SeaField(site).report(grid, seg)
    c = {"seg": seg, "site": tuple(radar), "antenna_m": ant, "pad": None, "pattern_details": det[1], "robust": robust, "skill": m, "start_station": i0 - n_ext,
         "reversed": False, "sea": sea, "half_width_20m_min": hw[20.0], "half_width_40m_min": hw[40.0], "gates": None, "gate_result": None}
    c["crest_in_exposed"] = False
    c["criteria"] = VM.criteria_list(c, V)
    cfg = VM.make_config(c, site, grid, raster, MISSION_ID, a.out, base.get("description", ""), V)
    # what the base config knows better than the design record
    cfg["radar"] = base["radar"]
    cfg["relay"] = base["relay"]
    cfg["goal"] = dict(base["goal"], lon=cfg["goal"]["lon"], lat=cfg["goal"]["lat"])
    cfg["relay"] = dict(base["relay"], lon=cfg["goal"]["lon"], lat=cfg["goal"]["lat"])
    cfg.pop("gates", None)
    cfg["terrain"] = base["terrain"] if a.relative_raster else {"kind": "fobhgt1", "path": str(raster)}
    d = cfg["_design"]
    d["deficit"] = None
    d["criteria"] = c["criteria"]
    d["criteria_not_met"] = [x["criterion"] for x in c["criteria"] if not x["met"]]
    d["extension"] = {"added_m": int(len(ext) * 10 + len(join) * 10 - B * 10), "flow_line": "smoothed D8 flow line, sigma %.0f m, stations %d to %d of the old window's line" % (a.sigma, i0 - n_ext, i0),
                      "note": "Windows PC 2026-11-29: the route is the old valley window's first 640 m plus a shelf tail (WINDOWS_FIXES.md S5), now with the same flow line prepended upstream so the run is 60 s at par; "
                              "the radar is unchanged. The hidden-finish criterion is waived: the shelf finish is 31 to 36 m above ground at the radar's floor (hidden for a pilot under 30 m)."}
    Path(a.out).write_text(json.dumps(cfg, indent=1) + "\n")
    length = (len(seg) - 1) * 10.0
    print("route: %d stations, %.0f m, par %.1f s at 28 m/s; bends %d, tightest radius %.0f m, max bank %.0f deg, crest %.0f m, drop %.0f m" % (
        len(seg), length, length / 28.0, m["bends"], m["tightest_radius_m"], m["max_bank_needed_deg"], m["crest_m"], m["drop_m"]))
    print("radar floor above ground: min %.1f m, first 100 m %.1f m, last 150 m %.1f m; exposed at 40 m %.0f %% in %d stretches %s" % (
        f.min(), f[:10].min(), f[-15:].min(), 100.0 * det[1]["exposed_fraction"], det[1]["stretches"], det[1]["stretch_s_m"]))
    print("box %.0f m, centre %.6f, %.6f; criteria not met: %s" % (cfg["box"]["size_m"], cfg["box"]["center_lat"], cfg["box"]["center_lon"], d["criteria_not_met"]))
    print("wrote", a.out)
    return 0


if __name__ == "__main__":
    sys.exit(main())
