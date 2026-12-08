"""TERRAIN RUN ARCADE: finishes the NIGHTJAR renders (plain Python 3 with Pillow and numpy; not run inside Blender).

  python post_nightjar.py [--raw renders/raw] [--out art]

Reads what render_nightjar.py wrote (<shot>.png and, for the glow, <shot>_emit.png) and writes:
  art/NIGHTJAR.png                 the portrait cut-out: transparent, 2048 px wide, the glow of the hot edges added
  art/NIGHTJAR_locked.png          the same outline as a dark silhouette (for a locked slot)
  art/NIGHTJAR_hangar_1600x900.png, _1000x1000.png     parked in the hangar
  art/NIGHTJAR_tarmac_1600x900.png, _1000x1000.png     parked on the apron at dusk
  art/NIGHTJAR_hangar_locked_1600x900.png              the hangar picture with the aircraft as a black shape (a locked slot)
  art/hangar/nightjar.jpg, nightjar_locked.jpg         the two pictures of the aircraft select (copy to Content/GroundTruthData/UI/Hangar)
  art/NIGHTJAR_parked_cutout.png   parked, transparent, with its ground shadow (if that shot was rendered)
A shot that was not rendered is skipped.
"""
import os
import sys

import numpy as np
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
ARGS = sys.argv[1:]
PORTRAIT_WIDTH = 2048


def arg(name, default):
    return ARGS[ARGS.index(name) + 1] if name in ARGS and ARGS.index(name) + 1 < len(ARGS) else default


def load(path, mode):
    return np.asarray(Image.open(path).convert(mode), dtype=np.float32) / 255.0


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
    """Gaussian blur of a float image (H, W, C), kept in floating point so that a faint glow keeps its gradient. A wide blur is done on a smaller copy."""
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


def bloom(src, radii, weights):
    total = np.zeros_like(src)
    for r, w in zip(radii, weights):
        total += blur(src, r) * w
    return total


def save(a, path, mode):
    Image.fromarray(np.clip(a * 255.0 + 0.5, 0, 255).astype(np.uint8)).convert(mode).save(path, optimize=True)
    print("NIGHTJAR_POST %s %dx%d" % (path, a.shape[1], a.shape[0]))


def cutout(raw, name, out_path, width, locked_path=None, margin=0.035):
    src = os.path.join(raw, name + ".png")
    if not os.path.exists(src):
        return
    rgba = load(src, "RGBA")
    rgb, alpha = rgba[:, :, :3], rgba[:, :, 3:4]
    scale = rgba.shape[1] / 2560.0
    emit_path = os.path.join(raw, name + "_emit.png")
    glow = np.zeros_like(rgb)
    if os.path.exists(emit_path):
        emit = load(emit_path, "RGB")
        glow = bloom(emit, [5 * scale, 16 * scale, 44 * scale], [0.85, 0.55, 0.38])
    # premultiplied: the picture over nothing, plus the glow (which also reaches outside the outline)
    pre = rgb * alpha + glow
    a = np.maximum(alpha, np.clip(glow.max(axis=2, keepdims=True) * 1.25, 0.0, 1.0))
    straight = np.where(a > 1.0e-4, pre / np.maximum(a, 1.0e-4), 0.0)
    out = np.concatenate([np.clip(straight, 0.0, 1.0), a], axis=2)
    ys, xs = np.where(a[:, :, 0] > 0.02)
    m = int(margin * rgba.shape[1])
    x0, x1 = max(xs.min() - m, 0), min(xs.max() + m + 1, rgba.shape[1])
    y0, y1 = max(ys.min() - m, 0), min(ys.max() + m + 1, rgba.shape[0])
    out = out[y0:y1, x0:x1]
    if width:
        h = int(round(out.shape[0] * width / out.shape[1]))
        im = Image.fromarray(np.clip(out * 255.0 + 0.5, 0, 255).astype(np.uint8)).resize((width, h), Image.LANCZOS)
        out = np.asarray(im, dtype=np.float32) / 255.0
    save(out, out_path, "RGBA")
    if locked_path:
        # the outline only: a near-black fill, a thin lighter rim so that it reads on a dark panel
        al = alpha[y0:y1, x0:x1]
        if width:
            im = Image.fromarray(np.clip(al[:, :, 0] * 255.0 + 0.5, 0, 255).astype(np.uint8)).resize((width, h), Image.LANCZOS)
            al = (np.asarray(im, dtype=np.float32) / 255.0)[:, :, None]
        inner = blur(al, 3.0 * (width or rgba.shape[1]) / 2048.0)
        rim = np.clip((al - inner) * 3.0, 0.0, 1.0) * al
        fill = np.array([0.030, 0.042, 0.058], dtype=np.float32)
        edge = np.array([0.20, 0.30, 0.40], dtype=np.float32)
        save(np.concatenate([fill + (edge - fill) * rim, al], axis=2), locked_path, "RGBA")


def scene(raw, name, out_path, vignette=0.30, halo=1.0, tint=(1.0, 1.0, 1.0)):
    """halo and tint: the strength and the colour of the glow around what is bright in the picture (the low sun, the strip lights)."""
    src = os.path.join(raw, name + ".png")
    if not os.path.exists(src):
        return
    rgb = load(src, "RGB")
    scale = rgb.shape[1] / 1600.0
    hot = np.clip(rgb - 0.80, 0.0, 1.0) * 2.2
    glow = bloom(hot, [6 * scale, 20 * scale, 60 * scale], [0.55, 0.40, 0.30]) * halo * np.array(tint, dtype=np.float32)
    emit_path = os.path.join(raw, name + "_emit.png")
    if os.path.exists(emit_path):
        glow += bloom(load(emit_path, "RGB"), [3 * scale, 10 * scale, 30 * scale], [0.9, 0.6, 0.4])
    out = 1.0 - (1.0 - rgb) * (1.0 - np.clip(glow, 0.0, 1.0))
    h, w = out.shape[:2]
    yy, xx = np.mgrid[0:h, 0:w].astype(np.float32)
    r2 = ((xx - 0.5 * w) / (0.5 * w)) ** 2 + ((yy - 0.5 * h) / (0.5 * h)) ** 2
    out *= (1.0 - vignette * np.clip(r2 / 2.0, 0.0, 1.0) ** 1.2)[:, :, None]
    save(out, out_path, "RGB")


def main():
    raw = os.path.abspath(arg("--raw", os.path.join(HERE, "renders", "raw")))
    out = os.path.abspath(arg("--out", os.path.join(HERE, "art")))
    os.makedirs(out, exist_ok=True)
    cutout(raw, "portrait", os.path.join(out, "NIGHTJAR.png"), PORTRAIT_WIDTH, os.path.join(out, "NIGHTJAR_locked.png"))
    cutout(raw, "parked_cutout", os.path.join(out, "NIGHTJAR_parked_cutout.png"), 0, margin=0.01)
    for shot, size in (("hangar_wide", "1600x900"), ("hangar_square", "1000x1000"), ("tarmac_wide", "1600x900"), ("tarmac_square", "1000x1000")):
        dusk = shot.startswith("tarmac")
        scene(raw, shot, os.path.join(out, "NIGHTJAR_%s_%s.png" % (shot.split("_")[0], size)), halo=7.0 if dusk else 1.0, tint=(1.0, 0.58, 0.26) if dusk else (0.85, 0.92, 1.0))
    scene(raw, "hangar_wide_locked", os.path.join(out, "NIGHTJAR_hangar_locked_1600x900.png"), halo=1.0, tint=(0.85, 0.92, 1.0))
    # The aircraft select's two pictures (Arcade/GTArcadeFreeFly.h: Content/GroundTruthData/UI/Hangar/<ArtKey>.jpg and <ArtKey>_locked.jpg, 16:9).
    hangar = os.path.join(out, "hangar")
    for src, name in (("NIGHTJAR_hangar_1600x900.png", "nightjar.jpg"), ("NIGHTJAR_hangar_locked_1600x900.png", "nightjar_locked.jpg")):
        if os.path.exists(os.path.join(out, src)):
            os.makedirs(hangar, exist_ok=True)
            Image.open(os.path.join(out, src)).convert("RGB").save(os.path.join(hangar, name), quality=90, optimize=True)
            print("NIGHTJAR_POST %s" % os.path.join(hangar, name))


main()
