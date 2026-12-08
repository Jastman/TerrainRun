"""TERRAIN RUN ARCADE: finishes the hangar pictures of the aircraft select (plain Python 3 with Pillow and numpy; not run inside Blender).

  python post_hangar.py [--raw <folder>] [--out <folder>] [--only wren,petrel]

Reads what render_hangar.py wrote (<art key>.png and <art key>_locked.png; default Saved/HangarArt/raw) and writes
Content/GroundTruthData/UI/Hangar/<art key>.jpg and <art key>_locked.jpg: the glow around what is bright in the picture (the dawn in the doors, the lamps), darker
corners, JPEG. The numbers are those of the NIGHTJAR pictures (ArtSource/Aircraft/Nightjar/post_nightjar.py, scene()), so the hangar looks the same in all of them.
The game loads every .jpg in that folder by its name (UI/GTUILogos.cpp, LoadHangarArt); nothing is imported in the editor.
"""
import os
import sys

import numpy as np
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
PROJECT = os.path.abspath(os.path.join(HERE, "..", ".."))
ARGS = sys.argv[1:]


def arg(name, default=None):
    return ARGS[ARGS.index(name) + 1] if name in ARGS and ARGS.index(name) + 1 < len(ARGS) else default


def gauss(a, sigma):
    """Separable Gaussian of a float image (H, W)."""
    r = max(1, int(3.0 * sigma + 0.5))
    x = np.arange(-r, r + 1, dtype=np.float32)
    k = np.exp(-0.5 * (x / max(sigma, 1.0e-3)) ** 2)
    k /= k.sum()
    p = np.pad(a, ((0, 0), (r, r)), mode="edge")
    a = sum(k[i] * p[:, i:i + a.shape[1]] for i in range(2 * r + 1))
    p = np.pad(a, ((r, r), (0, 0)), mode="edge")
    return sum(k[i] * p[i:i + a.shape[0], :] for i in range(2 * r + 1))


def blur(a, sigma):
    """Gaussian blur of a float image (H, W, C). A wide blur is done on a smaller copy."""
    h, w = a.shape[:2]
    f = max(1, int(sigma / 3.0))
    out = np.zeros_like(a)
    for c in range(a.shape[2]):
        ch = np.ascontiguousarray(a[:, :, c], dtype=np.float32)
        if f > 1:
            ch = np.asarray(Image.fromarray(ch).resize((max(1, w // f), max(1, h // f)), Image.BOX), dtype=np.float32)
        ch = gauss(ch, sigma / f).astype(np.float32)
        if f > 1:
            ch = np.asarray(Image.fromarray(ch).resize((w, h), Image.BICUBIC), dtype=np.float32)
        out[:, :, c] = ch
    return np.clip(out, 0.0, None)


def finish(src, dst, vignette=0.30, tint=(0.85, 0.92, 1.0)):
    rgb = np.asarray(Image.open(src).convert("RGB"), dtype=np.float32) / 255.0
    scale = rgb.shape[1] / 1600.0
    hot = np.clip(rgb - 0.80, 0.0, 1.0) * 2.2
    glow = np.zeros_like(rgb)
    for radius, weight in zip((6 * scale, 20 * scale, 60 * scale), (0.55, 0.40, 0.30)):
        glow += blur(hot, radius) * weight
    glow *= np.array(tint, dtype=np.float32)
    out = 1.0 - (1.0 - rgb) * (1.0 - np.clip(glow, 0.0, 1.0))
    h, w = out.shape[:2]
    yy, xx = np.mgrid[0:h, 0:w].astype(np.float32)
    r2 = ((xx - 0.5 * w) / (0.5 * w)) ** 2 + ((yy - 0.5 * h) / (0.5 * h)) ** 2
    out *= (1.0 - vignette * np.clip(r2 / 2.0, 0.0, 1.0) ** 1.2)[:, :, None]
    Image.fromarray(np.clip(out * 255.0 + 0.5, 0, 255).astype(np.uint8)).save(dst, quality=90, optimize=True)
    print("HANGAR_POST %s %dx%d" % (dst, w, h))


def main():
    raw = os.path.abspath(arg("--raw", os.path.join(PROJECT, "Saved", "HangarArt", "raw")))
    out = os.path.abspath(arg("--out", os.path.join(PROJECT, "Content", "GroundTruthData", "UI", "Hangar")))
    only = [k for k in (arg("--only") or "").split(",") if k]
    os.makedirs(out, exist_ok=True)
    done = 0
    for name in sorted(os.listdir(raw)):
        base, ext = os.path.splitext(name)
        key = base[:-len("_locked")] if base.endswith("_locked") else base
        if ext.lower() != ".png" or base.endswith("_studio") or (only and key not in only):
            continue
        finish(os.path.join(raw, name), os.path.join(out, base + ".jpg"))
        done += 1
    if not done:
        raise SystemExit("no pictures in " + raw)


main()
