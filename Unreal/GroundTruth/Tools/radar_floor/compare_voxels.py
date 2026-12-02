#!/usr/bin/env python3
"""Compare this generator's floor against the OLD pipeline's radar shadow boundary on the same terrain.

Reads (never writes) the old project's Tools/tiles/build_voxels.py + fob_geo.py: it imports them with bytecode writing
disabled and calls build_voxels.compute_fields(), whose aux['shadow'] is `rz + slope * r` (lines 120-135, the radar
shadow boundary in the tangent frame at the pad). The terrain is the old `SyntheticTerrain` (an analytic fictional
ridge + hill), evaluated at the voxel column centres.

The old code applies NO earth curvature to SyntheticTerrain, so this comparison switches curvature off here (r_eff =
inf) to compare only the sweep method. Curvature is tested separately in tests/test_viewshed.py.

Usage: python3 -B compare_voxels.py [--old-tiles /path/to/Tools/tiles] [--json out.json]
"""
import argparse
import json
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
sys.dont_write_bytecode = True

import numpy as np  # noqa: E402

from rfloor import viewshed  # noqa: E402

DEFAULT_OLD = HERE.parents[3] / "Tools" / "tiles"      # <repo>/Tools/tiles (the old project's tools, read-only)


def run(old_tiles, nx=256, cells=(39.0625, 20.0, 10.0)):
    sys.path.insert(0, str(old_tiles))
    import build_voxels as old  # noqa: E402  (read-only import; bytecode writing is disabled above)
    import fob_geo as G  # noqa: E402

    terr = old.SyntheticTerrain()
    t0 = time.time()
    fields, aux = old.compute_fields(nx, nx, 2, terrain=terr)
    t_old = time.time() - t0
    old_shadow = aux["shadow"]                       # [east, north]; -1e9 where nothing occludes
    ground = aux["ground"]
    xc, yc = aux["xc"], aux["yc"]
    X, Y = np.meshgrid(xc, yc, indexing="ij")
    rx, ry, rz = G.RADAR
    old_has = old_shadow > -1e8
    old_floor = np.maximum(np.where(old_has, old_shadow, ground), ground)

    report = {"old": {"module": "Tools/tiles/build_voxels.py compute_fields", "columns": [nx, nx],
                      "column_m": float((old.BOX_X[1] - old.BOX_X[0]) / nx), "radar_enu": [rx, ry, rz],
                      "seconds": round(t_old, 2), "ray_step_m": 20.0, "occluded_columns": int(old_has.sum())},
              "terrain": "old SyntheticTerrain (fictional ridge + hill), analytic, no curvature",
              "variants": []}
    half = (old.BOX_X[1] - old.BOX_X[0]) / 2.0 + 200.0
    for cell in cells:
        n = int(np.ceil(2 * half / cell)) + 1
        xs = -half + np.arange(n) * cell
        GX, GY = np.meshgrid(xs, xs)
        grid = viewshed.GroundGrid(-half, -half, cell, terr.height(GX, GY))
        t0 = time.time()
        m, d = viewshed.horizon_slope(grid, (rx, ry), rz, X, Y, r_eff=np.inf)
        t_new = time.time() - t0
        raw = viewshed.floor_abs_from_slope(m, d, ground, rz, r_eff=np.inf, clamp_to_ground=False)
        new_has = np.isfinite(raw)
        new_floor = np.maximum(np.where(new_has, raw, ground), ground)
        both = old_has & new_has
        # the raw shadow boundary is meaningful only where it is above the ground; below ground (next to the radar,
        # where the boundary dives steeply) tiny sampling differences become metres and are clamped away anyway
        above = both & ((old_shadow > ground) | (raw > ground))
        diff = (raw - old_shadow)[above]
        eff = new_floor - old_floor
        vis = {}
        for agl in (10.0, 30.0, 60.0):
            a = (ground + agl) >= old_floor
            b = (ground + agl) >= new_floor
            vis["agree_visible_at_%gm_AGL" % agl] = round(float(np.mean(a == b)), 5)
        report["variants"].append({
            "work_grid_cell_m": cell, "seconds": round(t_new, 2),
            "occluded_columns": int(new_has.sum()), "occluded_in_both": int(both.sum()), "boundary_above_ground_columns": int(above.sum()),
            "occluded_only_old": int((old_has & ~new_has).sum()), "occluded_only_new": int((new_has & ~old_has).sum()),
            "shadow_diff_m_where_boundary_above_ground": {
                "mean": round(float(diff.mean()), 4), "rms": round(float(np.sqrt((diff ** 2).mean())), 4),
                "p95_abs": round(float(np.percentile(np.abs(diff), 95)), 4), "max_abs": round(float(np.abs(diff).max()), 4)},
            "effective_floor_diff_m_all_columns": {
                "rms": round(float(np.sqrt((eff ** 2).mean())), 4), "p95_abs": round(float(np.percentile(np.abs(eff), 95)), 4),
                "max_abs": round(float(np.abs(eff).max()), 4)},
            "visibility_agreement": vis,
        })
    return report


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--old-tiles", default=str(DEFAULT_OLD))
    p.add_argument("--json")
    a = p.parse_args()
    rep = run(Path(a.old_tiles))
    text = json.dumps(rep, indent=1)
    print(text)
    if a.json:
        Path(a.json).write_text(text + "\n")


if __name__ == "__main__":
    main()
