"""Difference between two Fly stills of the same moment (the auto flow is repeatable to about a metre), e.g. a run with -GTFloorInFlight against one without,
so a faint overlay becomes a number (2026-11-19). python3 -I Scripts/shot_diff.py <with.png> <without.png>
Crops the HUD (top 10 %, bottom 30 %) and prints: share of pixels that differ by >25 (max channel), the mean RGB change over those pixels, and the same for 4 horizontal bands."""
import sys

import numpy as np
from PIL import Image

a = np.asarray(Image.open(sys.argv[1]).convert("RGB"), dtype=np.float32)
b = np.asarray(Image.open(sys.argv[2]).convert("RGB"), dtype=np.float32)
h = a.shape[0]
a, b = a[int(h * 0.10):int(h * 0.70)], b[int(h * 0.10):int(h * 0.70)]
d = a - b
big = np.abs(d).max(-1) > 25
print("%s  differing=%.3f  meanChange(R,G,B)=%s" % (sys.argv[1].split("FlowShots/")[-1], big.mean(), np.round(d[big].mean(0), 1) if big.any() else "none"))
n = d.shape[0] // 4
for i in range(4):
    sub, sb = d[i * n:(i + 1) * n], big[i * n:(i + 1) * n]
    print("   band %d: differing=%.3f meanChange=%s  meanAll=%s" % (i, sb.mean(), np.round(sub[sb].mean(0), 1) if sb.any() else "none", np.round(sub.reshape(-1, 3).mean(0), 1)))
