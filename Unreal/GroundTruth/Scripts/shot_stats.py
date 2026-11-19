"""Numeric look stats for Fly stills (2026-11-19), so a colour cast or a missing overlay is a number, not an opinion.
  python3 -I Scripts/shot_stats.py <png> [<png> ...]
Per image, over the 3D view (top 10 % and bottom 30 % cropped away to drop the HUD): mean R,G,B (0-255), violet share (hue 255-330 deg, sat>0.12,
val>0.10), red share (hue <15 or >345 deg, sat>0.45, val>0.25, i.e. a red surface rather than skin tones or warm walls), amber share (hue 25-50 deg,
sat>0.45, val>0.35), near-black share (val<0.04), plus the mean RGB of a 4x3 grid of cells (row-major) to compare a shaded and a sunlit facade.
Only numpy and PIL; the image is read here, never in the chat context."""
import sys

import numpy as np
from PIL import Image


def hsv(a):
    r, g, b = a[..., 0], a[..., 1], a[..., 2]
    mx, mn = a.max(-1), a.min(-1)
    d = mx - mn
    h = np.zeros_like(mx)
    m = d > 1e-6
    rc = m & (mx == r)
    gc = m & (mx == g) & ~rc
    bc = m & ~rc & ~gc
    h[rc] = ((g - b)[rc] / d[rc]) % 6
    h[gc] = (b - r)[gc] / d[gc] + 2
    h[bc] = (r - g)[bc] / d[bc] + 4
    return h * 60.0, np.where(mx > 1e-6, d / np.maximum(mx, 1e-6), 0), mx


def main(paths):
    for p in paths:
        im = Image.open(p).convert("RGB")
        w, h = im.size
        a = np.asarray(im, dtype=np.float32)[int(h * 0.10):int(h * 0.70)] / 255.0
        hue, sat, val = hsv(a)
        n = float(hue.size)
        violet = ((hue >= 255) & (hue <= 330) & (sat > 0.12) & (val > 0.10)).sum() / n
        red = (((hue < 15) | (hue > 345)) & (sat > 0.45) & (val > 0.25)).sum() / n
        amber = ((hue >= 25) & (hue <= 50) & (sat > 0.45) & (val > 0.35)).sum() / n
        black = (val < 0.04).sum() / n
        mean = a.reshape(-1, 3).mean(0) * 255
        hh, ww = a.shape[:2]
        cells = []
        for r in range(3):
            for c in range(4):
                cell = a[r * hh // 3:(r + 1) * hh // 3, c * ww // 4:(c + 1) * ww // 4].reshape(-1, 3).mean(0) * 255
                cells.append("%3d,%3d,%3d" % tuple(int(round(x)) for x in cell))
        print("%s  size=%dx%d  meanRGB=%.0f,%.0f,%.0f  violet=%.3f red=%.4f amber=%.3f black=%.3f" % (p.split("FlowShots/")[-1], w, h, mean[0], mean[1], mean[2], violet, red, amber, black))
        print("   cells(4x3): " + " | ".join(cells))


main(sys.argv[1:])
