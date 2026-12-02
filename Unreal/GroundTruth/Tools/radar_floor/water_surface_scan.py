#!/usr/bin/env python3
"""Report-only check of a reservoir or lake surface in a terrain raster, plus the generic defect scan (rfloor/defects.py).

  python3 -I -B water_surface_scan.py --raster <file.fobhgt> --level 873.5 [--tol 0.6]

For a water level W (ellipsoidal metres, the raster's datum) it reports:
  water cells       cells within +-tol of W, as area, the number of connected patches and the largest patch
  flatness          height spread over the largest patch (a real reservoir in CWT is flat to a few decimetres)
  shoreline         the one-cell ring around the largest patch: median and 90th percentile slope (deg), share of ring
                    cells more than 30 m above W within one cell (a vertical step = a lid or cut, not a shore), and
                    share of ring cells BELOW W - 2 m (water drawn above the land = a lid or a fill)
  lid signal        flat cells (slope under 1.5 deg) more than 5 m above W in patches over 0.05 km2 bordering the water
Counts are signals, not verdicts; judge on pictures. Writes nothing unless --json is given. ILLUSTRATIVE analysis.
"""
import argparse
import json
import sys
from collections import deque
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
sys.dont_write_bytecode = True

import numpy as np  # noqa: E402

from rfloor import defects, fobhgt, geo  # noqa: E402


def components(mask):
    rows, cols = mask.shape
    seen = np.zeros_like(mask, bool)
    out = []
    for r0, c0 in zip(*np.nonzero(mask)):
        if seen[r0, c0]:
            continue
        q = deque([(r0, c0)])
        seen[r0, c0] = True
        cells = []
        while q:
            r, c = q.popleft()
            cells.append((r, c))
            for dr, dc in ((1, 0), (-1, 0), (0, 1), (0, -1)):
                rr, cc = r + dr, c + dc
                if 0 <= rr < rows and 0 <= cc < cols and mask[rr, cc] and not seen[rr, cc]:
                    seen[rr, cc] = True
                    q.append((rr, cc))
        out.append(cells)
    return out


def water_check(h, cell_m, level, tol=0.6):
    h = np.asarray(h, float)
    water = np.abs(h - level) <= tol
    comps = components(water)
    res = {"level_m": level, "tol_m": tol, "water_area_km2": round(float(water.sum()) * cell_m * cell_m / 1e6, 3),
           "patches": len(comps)}
    if not comps:
        return res
    big = max(comps, key=len)
    rr = np.array([c[0] for c in big]); cc = np.array([c[1] for c in big])
    m = np.zeros(h.shape, bool)
    m[rr, cc] = True
    ring = np.zeros(h.shape, bool)
    ring[:-1] |= m[1:]; ring[1:] |= m[:-1]; ring[:, :-1] |= m[:, 1:]; ring[:, 1:] |= m[:, :-1]
    ring &= ~m
    gy, gx = np.gradient(h, cell_m)
    slope = np.degrees(np.arctan(np.hypot(gx, gy)))
    res.update({"largest_patch_km2": round(len(big) * cell_m * cell_m / 1e6, 3),
                "largest_patch_spread_m": round(float(h[m].max() - h[m].min()), 2),
                "shore_cells": int(ring.sum()),
                "shore_slope_median_deg": round(float(np.median(slope[ring])), 1),
                "shore_slope_p90_deg": round(float(np.percentile(slope[ring], 90)), 1),
                "shore_step_over_30m_share": round(float((h[ring] - level > 30.0).mean()), 4),
                "shore_below_water_share": round(float((h[ring] < level - 2.0).mean()), 4)})
    flat_high = (slope < 1.5) & (h > level + 5.0)
    near = np.zeros(h.shape, bool)
    k = int(max(1, round(50.0 / cell_m)))
    for dr in range(-k, k + 1, max(1, k // 2)):
        for dc in range(-k, k + 1, max(1, k // 2)):
            near |= np.roll(np.roll(m, dr, 0), dc, 1)
    lids = [len(c) * cell_m * cell_m / 1e6 for c in components(flat_high & near)]
    res["flat_patches_above_water_near_shore_km2"] = [round(a, 3) for a in sorted(lids, reverse=True) if a >= 0.05][:5]
    return res


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--raster", required=True)
    ap.add_argument("--level", type=float, action="append", required=True)
    ap.add_argument("--tol", type=float, default=0.6)
    ap.add_argument("--json")
    a = ap.parse_args(argv)
    dem = fobhgt.read(a.raster)
    clat = (dem.north + dem.south) / 2.0
    m_lon, m_lat = geo.EnuFrame(clat, (dem.east + dem.west) / 2.0).metres_per_degree()
    cell = 0.5 * (dem.dlon * m_lon + dem.dlat * m_lat)
    h = dem.data.astype(float)
    out = {"raster": Path(a.raster).name, "cell_m": round(cell, 2), "defects": defects.scan(h, cell, sea_level=min(a.level)),
           "water": [water_check(h, cell, lv, a.tol) for lv in a.level]}
    text = json.dumps(out, indent=1)
    if a.json:
        Path(a.json).write_text(text + "\n")
    print(text)
    return 0


if __name__ == "__main__":
    sys.exit(main())
