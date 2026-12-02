"""Report-only data-quality scan of a terrain raster (numpy only, writes nothing).

Same defect families as gt-look's Milford diagnosis (Scripts/look_terrain_diag.py, Docs/GroundTruth/LOOK.md): near-vertical
one-cell drops, isolated spikes, constant-height runs (filled voids, triangulated flats), flat plateaus bounded by cliffs
(a "lid"), and planar (zero-curvature) areas. gt-look's own `diagnose()` needs sea-level cells and stops on inland rasters,
so this scan is generic: it needs no sea. Thresholds scale with the cell size where a slope is meant.

Counts are SIGNALS, not verdicts: a cliff-bounded flat plateau is also what a real mesa top looks like. The constant-run
and spike counts inside rugged terrain are the sharper void signals. Judge on pictures before trusting a surface.
"""
from collections import deque

import numpy as np


def _components(mask):
    rows, cols = mask.shape
    seen = np.zeros(mask.shape, bool)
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


def scan(h, cell_m, sea_level=None):
    """Defect signals for height array h [rows, cols] (metres) at cell_m. Returns a dict of counts and shares."""
    h = np.asarray(h, float)
    rows, cols = h.shape
    base = float(h.min()) if sea_level is None else sea_level
    drop_thr_100 = 10.0 * cell_m        # 100 m in one 10 m cell (84 degrees)
    drop_thr_60 = 6.0 * cell_m
    dx = np.abs(np.diff(h, axis=1))
    dy = np.abs(np.diff(h, axis=0))
    out = {
        "cells": int(h.size), "cell_m": cell_m,
        "one_cell_drops_ge_60m_per_10m": int((dx >= drop_thr_60).sum() + (dy >= drop_thr_60).sum()),
        "one_cell_drops_ge_100m_per_10m": int((dx >= drop_thr_100).sum() + (dy >= drop_thr_100).sum()),
    }
    pad = np.pad(h, 1, mode="edge")
    nb = np.stack([pad[1 + a:rows + 1 + a, 1 + b:cols + 1 + b] for a in (-1, 0, 1) for b in (-1, 0, 1) if (a, b) != (0, 0)])
    interior = np.zeros(h.shape, bool)
    interior[1:-1, 1:-1] = True
    out["isolated_spikes_over_40m"] = int(((h - nb.max(axis=0) > 40.0) & interior).sum())
    out["isolated_pits_over_40m"] = int(((nb.min(axis=0) - h > 40.0) & interior).sum())
    runs_cells = 0
    n_runs = 0
    for M in (h, h.T):
        same = (np.abs(np.diff(M, axis=1)) < 1e-4) & (M[:, 1:] > base + 5.0)
        four = same[:, :-2] & same[:, 1:-1] & same[:, 2:]
        n_runs += int(four.sum())
        runs_cells += int(four.sum())
    out["constant_height_runs_ge4_cells"] = n_runs
    # planar (zero curvature) share, excluding flat sea-level-like areas
    d2x = np.abs(h[:, :-2] - 2 * h[:, 1:-1] + h[:, 2:])[1:-1, :]
    d2y = np.abs(h[:-2, :] - 2 * h[1:-1, :] + h[2:, :])[:, 1:-1]
    planar = (d2x < 0.01) & (d2y < 0.01)
    flat_low = np.abs(h[1:-1, 1:-1] - np.median(h[h <= np.percentile(h, 5)])) < 2.0
    out["planar_cell_share_excluding_lowest_flat"] = round(float((planar & ~flat_low).mean()), 4)
    # flat plateaus bounded by cliffs
    gy, gx = np.gradient(h, cell_m)
    slope = np.degrees(np.arctan(np.hypot(gx, gy)))
    flat = (slope < 1.5) & (h > base + 20.0)
    plateaus = []
    for cells in _components(flat):
        area = len(cells) * cell_m * cell_m
        if area < 250000.0:
            continue
        rr = np.array([c[0] for c in cells]); cc = np.array([c[1] for c in cells])
        ring = np.zeros(h.shape, bool)
        for dr in (-2, -1, 0, 1, 2):
            for dc in (-2, -1, 0, 1, 2):
                ring[np.clip(rr + dr, 0, rows - 1), np.clip(cc + dc, 0, cols - 1)] = True
        mask = np.zeros(h.shape, bool)
        mask[rr, cc] = True
        edge = ring & ~mask
        plateaus.append({"area_km2": round(area / 1e6, 2), "median_height_m": round(float(np.median(h[rr, cc])), 1),
                         "boundary_median_slope_deg": round(float(np.median(slope[edge])), 1) if edge.any() else None,
                         "cliff_bounded": bool(edge.any() and np.median(slope[edge]) > 40.0)})
    out["flat_plateaus_over_0.25km2"] = sorted(plateaus, key=lambda p: -p["area_km2"])[:5]
    out["cliff_bounded_flat_plateau_km2"] = round(sum(p["area_km2"] for p in plateaus if p["cliff_bounded"]), 2)
    out["steep_cell_share_over_45deg"] = round(float((slope > 45.0).mean()), 3)
    return out
