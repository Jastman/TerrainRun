"""Raster helpers for the street scene: supersampled vector masks (PIL) and noise-modulated layer compositing (numpy).

Every mask is drawn at SS x the final resolution and box-reduced, so edges are antialiased (no staircases). Colours are sRGB in 0..1.
"""
import math

import numpy as np
from PIL import Image, ImageDraw, ImageFilter


class Canvas:
    """ENU extent -> image pixels. Row 0 = north edge, column 0 = west edge (the same as the mesh UVs: u east, v south)."""

    def __init__(self, e0, e1, n0, n1, px, ss):
        self.e0, self.e1, self.n0, self.n1, self.px, self.ss = e0, e1, n0, n1, px, ss
        self.W = int(round((e1 - e0) / px))
        self.H = int(round((n1 - n0) / px))
        self.sp = px / ss

    # ---- supersampled drawing
    def new(self):
        img = Image.new("L", (self.W * self.ss, self.H * self.ss), 0)
        return img, ImageDraw.Draw(img)

    def pts(self, xy):
        xy = np.asarray(xy, float)
        return [(float(x), float(y)) for x, y in zip((xy[:, 0] - self.e0) / self.sp, (self.n1 - xy[:, 1]) / self.sp)]

    def finish(self, img):
        """Box-reduce the supersampled mask to the final grid. Returns float32 0..1."""
        out = np.asarray(img.reduce(self.ss), dtype=np.float32) / 255.0
        img.close()
        return out

    def poly(self, dr, ring, fill=255):
        if len(ring) >= 3:
            dr.polygon(self.pts(ring), fill=fill)

    def area(self, dr, outers, inners=(), fill=255):
        for r in outers:
            self.poly(dr, r, fill)
        for r in inners:
            self.poly(dr, r, 0)

    def polyline(self, dr, xy, width_m, fill=255, round_joins=True):
        """Thick polyline as quads per segment + discs at the vertices (round joins and caps)."""
        xy = np.asarray(xy, float)
        if len(xy) < 2:
            return
        hw = 0.5 * width_m
        for a, b in zip(xy[:-1], xy[1:]):
            d = b - a
            L = math.hypot(d[0], d[1])
            if L < 1e-6:
                continue
            nrm = np.array([-d[1], d[0]]) / L * hw
            self.poly(dr, [a + nrm, b + nrm, b - nrm, a - nrm], fill)
        if round_joins:
            r = hw / self.sp
            for x, y in self.pts(xy):
                dr.ellipse([x - r, y - r, x + r, y + r], fill=fill)

    def thin_line(self, dr, xy, width_m, fill=255):
        """Line for markings and joints: PIL line, at least one supersampled pixel wide."""
        w = max(1, int(round(width_m / self.sp)))
        p = self.pts(xy)
        if len(p) >= 2:
            dr.line(p, fill=fill, width=w, joint="curve" if w > 2 else None)

    def rect(self, dr, c, u, hu, hv, fill=255):
        """Oriented rectangle centred at c with unit axis u (half length hu along u, hv across)."""
        c = np.asarray(c, float)
        u = np.asarray(u, float)
        v = np.array([-u[1], u[0]])
        self.poly(dr, [c + u * hu + v * hv, c - u * hu + v * hv, c - u * hu - v * hv, c + u * hu - v * hv], fill)

    # ---- final-resolution helpers
    def enu_to_pix(self, e, n):
        return (np.asarray(e) - self.e0) / self.px - 0.5, (self.n1 - np.asarray(n)) / self.px - 0.5

    def sample(self, arr, e, n):
        c, r = self.enu_to_pix(e, n)
        c = np.clip(np.round(c).astype(int), 0, self.W - 1)
        r = np.clip(np.round(r).astype(int), 0, self.H - 1)
        return arr[r, c]


# ------------------------------------------------------------------ noise

def value_noise(H, W, cell_px, rng):
    """Smooth value noise in about -1..1 with features about cell_px pixels wide (bicubic upsampled random grid)."""
    gh = max(2, int(math.ceil(H / cell_px)) + 3)
    gw = max(2, int(math.ceil(W / cell_px)) + 3)
    g = rng.standard_normal((gh, gw)).astype(np.float32)
    img = Image.fromarray(g, mode="F").resize((int(gw * cell_px), int(gh * cell_px)), Image.BICUBIC)
    a = np.asarray(img, dtype=np.float32)
    oy = int(rng.integers(0, max(1, a.shape[0] - H)))
    ox = int(rng.integers(0, max(1, a.shape[1] - W)))
    a = a[oy:oy + H, ox:ox + W]
    return a / (np.std(a) + 1e-6) * 0.5


def fbm(H, W, cell_px, octaves, rng, gain=0.5):
    out = np.zeros((H, W), np.float32)
    amp, tot = 1.0, 0.0
    c = cell_px
    for _ in range(octaves):
        if c < 1.5:
            out += amp * rng.standard_normal((H, W)).astype(np.float32) * 0.5
        else:
            out += amp * value_noise(H, W, c, rng)
        tot += amp
        amp *= gain
        c /= 2.0
    return out / tot


def white(H, W, rng):
    return rng.standard_normal((H, W)).astype(np.float32)


def _box1d(a, r, axis):
    if r < 1:
        return a
    p = np.pad(a, [(r + 1, r) if ax == axis else (0, 0) for ax in range(a.ndim)], mode="edge")
    c = np.cumsum(p, axis=axis, dtype=np.float64)
    n = a.shape[axis]
    hi = np.take(c, np.arange(2 * r + 1, 2 * r + 1 + n), axis=axis)
    lo = np.take(c, np.arange(0, n), axis=axis)
    return ((hi - lo) / (2 * r + 1)).astype(np.float32)


def blur(a, radius_px):
    """Approximate Gaussian (three box passes per axis), sigma about radius_px."""
    a = np.asarray(a, np.float32)
    r = max(0, int(round(radius_px * 0.85)))
    if r == 0:
        k = np.array([0.25, 0.5, 0.25], np.float32) if radius_px > 0.3 else None
        if k is None:
            return a
        p = np.pad(a, 1, mode="edge")
        a = k[0] * p[1:-1, :-2] + k[1] * p[1:-1, 1:-1] + k[2] * p[1:-1, 2:]
        p = np.pad(a, 1, mode="edge")
        return k[0] * p[:-2, 1:-1] + k[1] * p[1:-1, 1:-1] + k[2] * p[2:, 1:-1]
    for _ in range(3):
        a = _box1d(_box1d(a, r, 0), r, 1)
    return a


class Compositor:
    """Painter's algorithm in float32: over(alpha, colour) with colour (H,W,3) or a constant; also tracks a roughness channel."""

    def __init__(self, H, W, base_rgb, base_rough):
        self.rgb = np.empty((H, W, 3), np.float32)
        self.rgb[:] = np.asarray(base_rgb, np.float32)
        self.rough = np.full((H, W), base_rough, np.float32)

    def over(self, alpha, rgb, rough):
        a = np.clip(alpha, 0.0, 1.0)[..., None]
        self.rgb *= (1.0 - a)
        self.rgb += a * rgb
        a2 = a[..., 0]
        self.rough *= (1.0 - a2)
        self.rough += a2 * rough

    def to_images(self):
        rgb = np.clip(self.rgb * 255.0 + 0.5, 0, 255).astype(np.uint8)
        rough = np.clip(self.rough * 255.0 + 0.5, 0, 255).astype(np.uint8)
        return Image.fromarray(rgb, "RGB"), Image.fromarray(rough, "L")


def tint(base, mod):
    """base (3,) colour times a (H,W) modulation -> (H,W,3)."""
    return np.asarray(base, np.float32)[None, None, :] * mod[..., None]


def mix(c1, c2, t):
    t = np.clip(t, 0.0, 1.0)[..., None]
    return np.asarray(c1, np.float32) * (1.0 - t) + np.asarray(c2, np.float32) * t
