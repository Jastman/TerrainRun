"""Single-observer radar horizon (shadow floor) over a height raster.

Seeded from the old project's Tools/radar_los.py (radial horizon sweep, AGL output) and Tools/tiles/build_voxels.py
lines 120-135 (`shadow = rz + slope * r`, the radar shadow boundary). Differences by design:

* Every TARGET CELL gets its own ray to the radar (a per-cell line-of-sight march), so there are no azimuth gaps and
  no forward-splat holes, whatever the cell size. radar_los.py steps a fixed 1440 azimuths and writes each sample to
  the nearest cell, which leaves holes below about 24 m cells at 5.5 km.
* The value is computed at the cell centre / node, not at the nearest ray sample.
* The output is an ABSOLUTE elevation (same datum as the terrain), not an AGL.
* Earth curvature is explicit and referenced to the antenna (see geo.py).

Definition. Work in the tangent frame at the antenna: z_t = H - A - d^2 / (2 R_eff), where H is absolute terrain
elevation, A the absolute antenna elevation and d the horizontal distance from the antenna. Straight lines in this
frame are lines of sight. The horizon slope towards a target at distance d is

    m(d) = max over samples s in (0, d) of  z_t(s) / s          (terrain strictly between antenna and target)

A target at absolute elevation Z is visible iff (Z - A - d^2/(2R)) / d >= m(d). The shadow boundary (the floor) is

    floor_abs(d) = A + m(d) * d + d^2 / (2 R_eff)

and the effective floor is max(floor_abs, ground) because nothing flies below the ground. margin = Z - floor.
"""
import math

import numpy as np

from . import geo


class GroundGrid:
    """Rectilinear ENU height raster z[j, i] at (x0 + i*cell, y0 + j*cell), metres. Bilinear sampling, edges clamped."""

    def __init__(self, x0, y0, cell, z):
        self.x0, self.y0, self.cell = float(x0), float(y0), float(cell)
        self.z = np.asarray(z, dtype=np.float64)
        self.ny, self.nx = self.z.shape
        if self.nx < 2 or self.ny < 2:
            raise ValueError("GroundGrid needs at least 2 x 2 samples")

    def contains(self, x, y):
        x, y = np.asarray(x, float), np.asarray(y, float)
        return ((x >= self.x0) & (x <= self.x0 + (self.nx - 1) * self.cell)
                & (y >= self.y0) & (y <= self.y0 + (self.ny - 1) * self.cell))

    def sample(self, x, y):
        fx = (np.asarray(x, float) - self.x0) / self.cell
        fy = (np.asarray(y, float) - self.y0) / self.cell
        i0 = np.clip(np.floor(fx).astype(np.int64), 0, self.nx - 2)
        j0 = np.clip(np.floor(fy).astype(np.int64), 0, self.ny - 2)
        tx = np.clip(fx - i0, 0.0, 1.0)
        ty = np.clip(fy - j0, 0.0, 1.0)
        z = self.z
        return ((z[j0, i0] * (1 - tx) + z[j0, i0 + 1] * tx) * (1 - ty)
                + (z[j0 + 1, i0] * (1 - tx) + z[j0 + 1, i0 + 1] * tx) * ty)


def horizon_slope(grid, radar_xy, antenna_abs, tx, ty, r_eff=geo.EARTH_RADIUS_M, step_m=None, budget=6_000_000):
    """Max tangent-frame slope m(d) of the terrain strictly between the antenna and each target (-inf if none).

    tx, ty: target ENU coordinates (any shape). Returns (m, d) with the same shape as tx.
    step_m: ray sampling step; default half the grid cell. Samples lie at s = k * step_m for 0 < s < d - step_m / 2.
    """
    tx, ty = np.broadcast_arrays(np.asarray(tx, float), np.asarray(ty, float))
    shape = tx.shape
    rx, ry = float(radar_xy[0]), float(radar_xy[1])
    dx, dy = tx.ravel() - rx, ty.ravel() - ry
    d = np.hypot(dx, dy)
    ds = grid.cell * 0.5 if step_m is None else float(step_m)
    if ds <= 0:
        raise ValueError("step_m must be positive")
    m = np.full(d.shape, -np.inf)
    if d.size == 0:
        return m.reshape(shape), d.reshape(shape)
    order = np.argsort(d, kind="stable")          # nearby targets first: short rays share small chunks
    kmax_all = max(int(math.floor((d.max() - 0.5 * ds) / ds)), 0)
    chunk = max(1, int(budget // max(kmax_all, 1)))
    inv_2r = 0.0 if not math.isfinite(r_eff) else 1.0 / (2.0 * r_eff)
    for a in range(0, d.size, chunk):
        idx = order[a:a + chunk]
        dc = d[idx]
        k = int(math.floor((dc.max() - 0.5 * ds) / ds))
        if k < 1:
            continue
        s = ds * np.arange(1, k + 1, dtype=np.float64)
        safe = np.where(dc > 0, dc, 1.0)
        ux = (dx[idx] / safe)[:, None]
        uy = (dy[idx] / safe)[:, None]
        g = grid.sample(rx + ux * s, ry + uy * s)
        slope = (g - antenna_abs - s * s * inv_2r) / s
        slope = np.where(s[None, :] < (dc[:, None] - 0.5 * ds), slope, -np.inf)
        m[idx] = slope.max(axis=1)
    return m.reshape(shape), d.reshape(shape)


def floor_abs_from_slope(m, d, ground, antenna_abs, r_eff=geo.EARTH_RADIUS_M, clamp_to_ground=True):
    """Absolute shadow-boundary elevation from the horizon slope; where no terrain occludes (m = -inf) the boundary is
    below everything, i.e. the ground (or -inf when not clamped)."""
    inv_2r = 0.0 if not math.isfinite(r_eff) else 1.0 / (2.0 * r_eff)
    with np.errstate(invalid="ignore"):
        raw = antenna_abs + m * d + d * d * inv_2r
    raw = np.where(np.isfinite(m), raw, -np.inf)
    if clamp_to_ground:
        return np.maximum(raw, ground)
    return raw


def compute_floor(grid, radar_xy, antenna_abs, tx, ty, ground_at_targets, r_eff=geo.EARTH_RADIUS_M, step_m=None,
                  clamp_to_ground=True):
    """Convenience: effective floor (absolute elevation) at target points."""
    m, d = horizon_slope(grid, radar_xy, antenna_abs, tx, ty, r_eff=r_eff, step_m=step_m)
    return floor_abs_from_slope(m, d, ground_at_targets, antenna_abs, r_eff=r_eff, clamp_to_ground=clamp_to_ground)


def is_visible(grid, radar_xy, antenna_abs, x, y, z_abs, r_eff=geo.EARTH_RADIUS_M, step_m=None):
    """Direct line-of-sight test for a target at absolute elevation z_abs (no clamping to the ground)."""
    ground = grid.sample(x, y)
    floor = compute_floor(grid, radar_xy, antenna_abs, x, y, ground, r_eff=r_eff, step_m=step_m, clamp_to_ground=False)
    return np.asarray(z_abs, float) >= floor
