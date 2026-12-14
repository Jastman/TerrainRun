"""TERRAIN RUN ARCADE: ANTIPODE's upper-surface detail texture, drawn procedurally (no photo, no third-party art, nothing hand-painted).

  python make_detail_texture.py            writes textures/T_Nightjar_Detail.png (RGBA, straight alpha) and textures/T_Nightjar_Detail_preview.png

The texture is a planform projection of the upper skin: u runs along the nose (+X, metres -9.4 .. 11.6), v across the span in UNREAL's frame (Y right, metres -4.7 .. 4.7), so the
material (Scripts/hypersonic_make_materials.py, parameters DetailTex / DetailStrength) samples it with the object-space position and masks it to faces that look up. Contents (all
fictional, no real insignia, no text): two-tone blue-grey panel fills, access panel outlines with rivet rows, wing-walk and no-step boxes, small stencil bars and chevrons, a warning
triangle and a rescue-arrows pictogram near the canopy, a canopy frame with a glass fill, heat-stained leading and trailing edges, and flow streaks. Frame: Blender +Y is port; the
picture uses Unreal Y (right) = minus Blender Y, so a port panel is drawn at negative v.
"""
import math
import os
import random

import numpy as np
from PIL import Image, ImageChops, ImageDraw, ImageFilter

HERE = os.path.dirname(os.path.abspath(__file__))
X0, X1, Y0, Y1 = -9.4, 11.6, -4.7, 4.7
PPM = 195.0                                   # pixels per metre
W, H = int(round((X1 - X0) * PPM)), int(round((Y1 - Y0) * PPM))
random.seed(20261211)
rng = np.random.default_rng(20261211)

NOSE = [(11.0, 0.0), (10.9, 0.028), (10.6, 0.085), (10.0, 0.19), (9.0, 0.34), (7.5, 0.54), (6.0, 0.74), (4.5, 0.95), (3.0, 1.22), (2.0, 1.48), (1.0, 1.8)]


def half_width(x):
    if x >= 11.0:
        return 0.0
    if x >= 1.0:
        for (xa, wa), (xb, wb) in zip(NOSE, NOSE[1:]):
            if xb <= x <= xa:
                return wb + (wa - wb) * (x - xb) / (xa - xb)
    if x >= -6.6:
        return 1.8 + (1.0 - x) * 0.3684
    if x >= -7.4:
        return 4.6 + (4.48 - 4.6) * (-6.6 - x) / 0.8
    if x >= -8.15:
        return 4.48 + (1.6 - 4.48) * (-7.4 - x) / 0.75
    return max(1.6 + (1.25 - 1.6) * (-8.15 - x) / 0.55, 0.0)


def px(x, y):
    """Blender metres (x forward, y port) to picture pixels."""
    return ((x - X0) * PPM, (-y - Y0) * PPM)


def poly(pts):
    return [px(x, y) for x, y in pts]


def layer():
    return Image.new("RGBA", (W, H), (0, 0, 0, 0))


def over(base, top):
    return Image.alpha_composite(base, top)


def blur_noise(scale_m, seed):
    r = np.random.default_rng(seed)
    n = r.random((H // 8, W // 8)).astype(np.float32)
    im = Image.fromarray((n * 255).astype(np.uint8)).resize((W, H), Image.BICUBIC).filter(ImageFilter.GaussianBlur(scale_m * PPM / 3.0))
    a = np.asarray(im, dtype=np.float32) / 255.0
    return (a - a.min()) / max(1e-6, a.max() - a.min())


def planform_mask():
    m = Image.new("L", (W, H), 0)
    d = ImageDraw.Draw(m)
    xs = np.linspace(11.0, -8.7, 600)
    d.polygon(poly([(float(x), half_width(float(x))) for x in xs] + [(float(x), -half_width(float(x))) for x in xs[::-1]]), fill=255)
    return m


def line(d, pts, color, width_m, closed=False):
    p = poly(pts)
    if closed:
        p = p + [p[0]]
    d.line(p, fill=color, width=max(1, int(round(width_m * PPM))), joint="curve")


def rrect(cx, cy, lx, ly, cut):
    """A chamfered rectangle (like the angular access panels): corners cut by `cut` metres."""
    x0, x1, y0, y1 = cx - lx / 2, cx + lx / 2, cy - ly / 2, cy + ly / 2
    return [(x0 + cut, y0), (x1 - cut, y0), (x1, y0 + cut), (x1, y1 - cut), (x1 - cut, y1), (x0 + cut, y1), (x0, y1 - cut), (x0, y0 + cut)]


def rivets(d, a, b, color, step=0.11, r=0.012):
    n = max(2, int(math.hypot(b[0] - a[0], b[1] - a[1]) / step))
    for k in range(n + 1):
        x, y = a[0] + (b[0] - a[0]) * k / n, a[1] + (b[1] - a[1]) * k / n
        cx, cy = px(x, y)
        rr = max(1.0, r * PPM)
        d.ellipse([cx - rr, cy - rr, cx + rr, cy + rr], fill=color)


def main():
    img = layer()
    mask = planform_mask()
    LIGHT, MID, PAINT_W, RED, AMBER = (168, 182, 200, 235), (120, 138, 162, 200), (226, 232, 240, 235), (214, 52, 40, 235), (228, 168, 52, 235)
    # ---- two-tone skin: a low-frequency blue / warm-grey weathering, then the lighter panel fills
    tone = blur_noise(1.6, 1)
    arr = np.zeros((H, W, 4), np.float32)
    blue = np.array([28, 44, 74], np.float32)
    warm = np.array([62, 60, 58], np.float32)
    arr[..., :3] = blue[None, None, :] * (1 - tone[..., None]) + warm[None, None, :] * tone[..., None]
    arr[..., 3] = 70 + 70 * blur_noise(0.5, 2)
    img = over(img, Image.fromarray(arr.astype(np.uint8), "RGBA"))
    fills = layer()
    d = ImageDraw.Draw(fills)
    for side in (1.0, -1.0):
        d.polygon(poly([(0.9, side * 1.75), (-6.4, side * 4.45), (-7.3, side * 4.4), (-7.9, side * 1.9), (-5.0, side * 1.1), (-0.5, side * 1.25)]), fill=(70, 92, 124, 105))
        d.polygon(poly([(-1.0, side * 2.0), (-6.0, side * 4.25), (-6.55, side * 4.2), (-2.5, side * 1.9)]), fill=(96, 116, 146, 80))
    d.polygon(poly([(9.5, 0.12), (4.0, 0.78), (-1.5, 0.84), (-6.8, 0.52), (-6.8, -0.52), (-1.5, -0.84), (4.0, -0.78), (9.5, -0.12)]), fill=(52, 70, 100, 120))
    d.polygon(poly([(3.0, 0.45), (-1.4, 0.58), (-1.4, -0.58), (3.0, -0.45)]), fill=(98, 118, 148, 120))
    img = over(img, fills)
    # ---- panel outlines (thin light lines, like the reference's rectangles) and rivet rows
    lines = layer()
    d = ImageDraw.Draw(lines)
    panels = [(1.2, 0.0, 3.6, 0.82, 0.18), (-2.3, 0.0, 2.8, 0.9, 0.2), (-5.4, 0.0, 2.2, 0.8, 0.16), (7.0, 0.0, 2.4, 0.34, 0.1)]
    for cx, cy, lx, ly, cut in panels:
        line(d, rrect(cx, cy, lx, ly, cut), LIGHT, 0.011, True)
        rivets(d, (cx - lx / 2 + cut, cy + ly / 2 - 0.05), (cx + lx / 2 - cut, cy + ly / 2 - 0.05), MID)
        rivets(d, (cx - lx / 2 + cut, cy - ly / 2 + 0.05), (cx + lx / 2 - cut, cy - ly / 2 + 0.05), MID)
    for side in (1.0, -1.0):
        for (cx, cy, lx, ly, cut) in ((-2.4, 2.9, 3.4, 1.5, 0.22), (-5.2, 3.5, 1.8, 1.0, 0.16), (-0.8, 2.3, 1.4, 0.7, 0.12)):
            line(d, rrect(cx, side * cy, lx, ly, cut), LIGHT, 0.011, True)
        # wing walk and no-step boxes
        line(d, rrect(-3.7, side * 1.65, 1.5, 0.34, 0.06), AMBER, 0.014, True)
        for k in range(7):
            x = -3.15 + k * 0.2
            line(d, [(x, side * 1.55), (x - 0.1, side * 1.75)], (228, 168, 52, 170), 0.01)
        # elevon cuts and hinge line
        for y0, y1 in ((1.86, 3.06), (3.16, 4.30)):
            line(d, [(-6.95, side * y0), (-6.95, side * y1)], MID, 0.016)
        for yc in (1.81, 3.11, 4.35):
            line(d, [(-6.95, side * yc), (-8.0 + 0.6 * (yc - 1.8) / 2.5 * 0.0, side * yc)], MID, 0.012)
        # chord lines
        for yl in (2.35, 3.3):
            line(d, [(1.0 - (yl - 1.8) / 0.3684 * 0.7, side * yl), (-6.9, side * yl)], MID, 0.008)
    # fuselage frames
    for xf in np.arange(8.4, -6.8, -1.7):
        w = min(half_width(float(xf)) - 0.25, 0.8)
        if w > 0.1:
            line(d, [(float(xf), -w), (float(xf), w)], MID, 0.007)
    img = over(img, lines)
    # ---- stencils: abstract bars and chevrons (no letters), warning triangle, rescue pictogram, serial blocks
    st = layer()
    d = ImageDraw.Draw(st)
    for side in (1.0, -1.0):
        for k in range(5):
            x = 8.2 - k * 0.12
            line(d, [(x, side * 0.30), (x - 0.06, side * 0.42)], PAINT_W, 0.012)
        for k in range(9):
            line(d, [(2.0 - k * 0.07, side * 0.62), (2.0 - k * 0.07, side * 0.70 + 0.04 * (k % 3))], PAINT_W, 0.009)
        for j in range(3):
            for k in range(4):
                x0 = -0.6 - k * 0.14
                line(d, [(x0, side * (2.7 + j * 0.12)), (x0 - 0.08, side * (2.7 + j * 0.12))], PAINT_W, 0.012)
    tri = [(5.0, 0.40), (4.68, 0.58), (5.0, 0.76)]
    line(d, tri, RED, 0.02, True)
    line(d, [(4.96, 0.58), (4.9, 0.58)], RED, 0.02)
    d.ellipse([px(4.84, 0.58)[0] - 3, px(4.84, 0.58)[1] - 3, px(4.84, 0.58)[0] + 3, px(4.84, 0.58)[1] + 3], fill=RED)
    tri2 = [(5.0, -0.40), (4.68, -0.58), (5.0, -0.76)]
    line(d, tri2, AMBER, 0.02, True)
    # rescue pictogram: a bracket with two arrows pointing at the canopy
    line(d, [(6.35, -0.62), (6.65, -0.62), (6.65, -0.94), (6.35, -0.94)], PAINT_W, 0.012, True)
    line(d, [(6.5, -0.66), (6.5, -0.9)], PAINT_W, 0.016)
    line(d, [(6.44, -0.72), (6.5, -0.66), (6.56, -0.72)], PAINT_W, 0.012)
    line(d, [(6.44, -0.84), (6.5, -0.9), (6.56, -0.84)], PAINT_W, 0.012)
    for k in range(6):
        line(d, [(3.0 - k * 0.13, 0.95), (3.0 - k * 0.13, 1.02)], PAINT_W, 0.012)
    img = over(img, st)
    # ---- the canopy (sensor dome): a hexagonal frame with a dark glass fill and a sun streak
    cn = layer()
    d = ImageDraw.Draw(cn)
    hexa = [(7.3, 0.0), (6.9, 0.30), (5.55, 0.36), (4.8, 0.2), (4.8, -0.2), (5.55, -0.36), (6.9, -0.30)]
    hexa = [(7.3, 0.0), (6.9, 0.30), (5.6, 0.38), (4.75, 0.22), (4.75, -0.22), (5.6, -0.38), (6.9, -0.30)]
    d.polygon(poly(hexa), fill=(6, 10, 20, 235))
    d.polygon(poly([(6.8, 0.0), (6.4, 0.2), (5.7, 0.26), (5.2, 0.12), (5.55, 0.04), (6.4, 0.06)]), fill=(70, 96, 140, 120))
    line(d, hexa, LIGHT, 0.03, True)
    line(d, [(6.0, 0.37), (6.0, -0.37)], LIGHT, 0.014)
    line(d, [(5.2, 0.28), (5.2, -0.28)], LIGHT, 0.010)
    img = over(img, cn)
    # ---- heat-stained edges: a warm-to-blue band inside the leading and trailing edges, and flow streaks
    m = np.asarray(mask, np.float32) / 255.0
    dist = np.asarray(mask.filter(ImageFilter.GaussianBlur(0.22 * PPM)), np.float32) / 255.0
    edge = np.clip(1.0 - dist * 1.6, 0.0, 1.0) * m                       # 1 at the edge, 0 well inside
    stain = np.zeros((H, W, 4), np.float32)
    stain[..., 0] = 84 + 40 * edge
    stain[..., 1] = 66 + 8 * edge
    stain[..., 2] = 62 - 14 * edge
    stain[..., 3] = 150 * edge * (0.45 + 0.55 * blur_noise(0.25, 3))
    img = over(img, Image.fromarray(stain.astype(np.uint8), "RGBA"))
    sk = layer()
    d = ImageDraw.Draw(sk)
    for _ in range(420):
        x = random.uniform(-7.0, 10.5)
        w = half_width(x)
        if w < 0.2:
            continue
        y = random.uniform(-w * 0.9, w * 0.9)
        ln = random.uniform(0.15, 0.9)
        tint = random.choice([(10, 14, 22, random.randint(18, 40)), (170, 184, 204, random.randint(10, 26))])
        line(d, [(x, y), (x - ln, y + random.uniform(-0.02, 0.02))], tint, random.uniform(0.004, 0.014))
    img = over(img, sk)
    # ---- fine grain so the paint breaks up, then keep it on the planform only
    a = np.asarray(img, np.float32)
    a[..., 3] *= (0.92 + 0.08 * rng.random((H, W)).astype(np.float32))
    a[..., 3] *= m
    out = Image.fromarray(np.clip(a, 0, 255).astype(np.uint8), "RGBA")
    folder = os.path.join(HERE, "textures")
    os.makedirs(folder, exist_ok=True)
    out.save(os.path.join(folder, "T_Nightjar_Detail.png"), optimize=True)
    prev = Image.new("RGBA", (W, H), (14, 16, 20, 255))
    Image.alpha_composite(prev, out).convert("RGB").resize((W // 3, H // 3), Image.LANCZOS).save(os.path.join(folder, "T_Nightjar_Detail_preview.png"))
    print("T_Nightjar_Detail.png %dx%d, %.0f px/m, x %.1f..%.1f y %.1f..%.1f (Unreal frame)" % (W, H, PPM, X0, X1, Y0, Y1))


main()
