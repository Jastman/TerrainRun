"""Reference copy of the OLD fixed-azimuth radial sweep, kept only to demonstrate its gaps (copied from the old project's
Tools/radar_los.py `min_visible_agl`, generalised from its hard-wired 301 x 301 grid to a GroundGrid; the algorithm is
unchanged). Not used by the generator.

Each azimuth is a ray; each ray sample writes its value to the NEAREST cell. With a fixed number of azimuths the arc
spacing grows with range (2 pi r / n_az), so cells smaller than that spacing are never touched near the range limit.
"""
import numpy as np


def radial_sweep_agl(grid, radar_xy, antenna_abs, max_range, n_az=1440, dr=20.0):
    """Minimum visible AGL per cell (NaN where no ray landed)."""
    rx, ry = radar_xy
    out = np.full(grid.z.shape, np.nan)
    rs = np.arange(dr, max_range, dr)
    for a in np.linspace(0, 2 * np.pi, n_az, endpoint=False):
        px, py = rx + rs * np.cos(a), ry + rs * np.sin(a)
        g = grid.sample(px, py)
        slope = (g - antenna_abs) / rs
        horizon = np.maximum.accumulate(np.concatenate([[-1e9], slope[:-1]]))
        need = antenna_abs + horizon * rs - g
        i = np.clip(np.round((px - grid.x0) / grid.cell).astype(int), 0, grid.nx - 1)
        j = np.clip(np.round((py - grid.y0) / grid.cell).astype(int), 0, grid.ny - 1)
        cur = out[j, i]
        out[j, i] = np.where(np.isnan(cur), np.maximum(need, 0), np.minimum(cur, np.maximum(need, 0)))
    return out
