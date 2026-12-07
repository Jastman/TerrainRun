"""Draws the TERRAIN RUN ARCADE application icon: an amber gate ring, a delta-wing jet flying through it over dark mountains, and a cyan pixel-italic "A"
(the same pixel look as the ARCADE wordmark on the Wall). Pure Pillow, no assets.

  python make_arcade_icon.py            # writes terrain_run_arcade_1024.png here and ..\\..\\Build\\Windows\\Application.ico (the exe icon UBT embeds)

Re-run it after changing the drawing; commit both outputs.
"""
import math
import os
import sys

from PIL import Image, ImageChops, ImageDraw, ImageFilter

HERE = os.path.dirname(os.path.abspath(__file__))
OUT_PNG = os.path.join(HERE, "terrain_run_arcade_1024.png")
OUT_ICO = os.path.normpath(os.path.join(HERE, "..", "..", "Build", "Windows", "Application.ico"))

S = 4                       # supersampling
N = 1024 * S
AMBER = (255, 176, 49)
CYAN = (63, 224, 210)
NIGHT = (7, 11, 16)


def lerp(a, b, t):
    return tuple(int(a[i] + (b[i] - a[i]) * t) for i in range(3))


def background():
    img = Image.new("RGB", (N, N))
    px = ImageDraw.Draw(img)
    top, mid, bot = (10, 18, 32), (22, 52, 78), (9, 14, 22)
    for y in range(N):
        t = y / (N - 1)
        px.line([(0, y), (N, y)], fill=lerp(top, mid, t / 0.62) if t < 0.62 else lerp(mid, bot, (t - 0.62) / 0.38))
    # two mountain ranges, far (teal) and near (dark)
    far = [(0, 0.80), (0.14, 0.66), (0.26, 0.74), (0.42, 0.58), (0.56, 0.72), (0.70, 0.62), (0.86, 0.74), (1.0, 0.64)]
    near = [(0, 0.90), (0.18, 0.78), (0.34, 0.88), (0.52, 0.76), (0.68, 0.90), (0.84, 0.80), (1.0, 0.88)]
    for pts, col in ((far, (20, 46, 62)), (near, (8, 15, 22))):
        poly = [(int(x * N), int(y * N)) for x, y in pts] + [(N, N), (0, N)]
        px.polygon(poly, fill=col)
    return img


def ring_layer():
    layer = Image.new("RGBA", (N, N), (0, 0, 0, 0))
    d = ImageDraw.Draw(layer)
    cx, cy, r, w = int(0.50 * N), int(0.45 * N), int(0.34 * N), int(0.065 * N)
    d.ellipse([cx - r, cy - r, cx + r, cy + r], outline=AMBER + (255,), width=w)
    glow = layer.filter(ImageFilter.GaussianBlur(int(0.03 * N)))
    out = Image.new("RGBA", (N, N), (0, 0, 0, 0))
    out = Image.alpha_composite(out, glow)
    out = Image.alpha_composite(out, glow)
    out = Image.alpha_composite(out, layer)
    return out


def jet_layer():
    # Top view, nose up, in a 100-unit box centred on the origin.
    right = [(0, -48), (3.5, -34), (6, -14), (38, 17), (41, 29), (13, 23), (10, 41), (4, 47), (0, 44)]
    poly = right + [(-x, y) for x, y in reversed(right)]
    angle = math.radians(38)
    ca, sa = math.cos(angle), math.sin(angle)
    scale = 0.0064 * N
    cx, cy = 0.50 * N, 0.45 * N

    def tf(p):
        x, y = p
        return (cx + (x * ca - y * sa) * scale, cy + (x * sa + y * ca) * scale)

    pts = [tf(p) for p in poly]
    layer = Image.new("RGBA", (N, N), (0, 0, 0, 0))
    d = ImageDraw.Draw(layer)
    d.polygon(pts, fill=(236, 240, 246, 255))
    # darker wing roots, canopy, and the engine glow
    d.polygon([tf(p) for p in [(0, -40), (2.6, -26), (3.4, -10), (-3.4, -10), (-2.6, -26)]], fill=(40, 52, 70, 255))
    d.polygon([tf(p) for p in [(7, 4), (36, 20), (38, 28), (12, 22)]], fill=(196, 204, 216, 255))
    d.polygon([tf(p) for p in [(-7, 4), (-36, 20), (-38, 28), (-12, 22)]], fill=(196, 204, 216, 255))
    ex, ey = tf((0, 47))
    er = 0.032 * N
    d.ellipse([ex - er, ey - er, ex + er, ey + er], fill=(255, 168, 64, 255))
    shadow = Image.new("RGBA", (N, N), (0, 0, 0, 0))
    sd = ImageDraw.Draw(shadow)
    sd.polygon([(x + 0.012 * N, y + 0.016 * N) for x, y in pts], fill=(0, 0, 0, 150))
    shadow = shadow.filter(ImageFilter.GaussianBlur(int(0.012 * N)))
    return Image.alpha_composite(shadow, layer)


def pixel_a():
    rows = ["01110", "10001", "10001", "11111", "10001", "10001", "10001"]
    cell = int(0.034 * N)
    shear = 0.22
    ox, oy = int(0.60 * N), int(0.67 * N)
    layer = Image.new("RGBA", (N, N), (0, 0, 0, 0))
    d = ImageDraw.Draw(layer)
    for ry, row in enumerate(rows):
        for rx, c in enumerate(row):
            if c != "1":
                continue
            x = ox + rx * cell + int((len(rows) - ry) * cell * shear)
            y = oy + ry * cell
            d.rectangle([x + cell // 3, y + cell // 3, x + cell + cell // 3 - 1, y + cell + cell // 3 - 1], fill=NIGHT + (255,))   # hard shadow
    for ry, row in enumerate(rows):
        for rx, c in enumerate(row):
            if c != "1":
                continue
            x = ox + rx * cell + int((len(rows) - ry) * cell * shear)
            y = oy + ry * cell
            d.rectangle([x, y, x + cell - 1, y + cell - 1], fill=CYAN + (255,))
    return layer


def main():
    img = background().convert("RGBA")
    img = Image.alpha_composite(img, ring_layer())
    img = Image.alpha_composite(img, jet_layer())
    img = Image.alpha_composite(img, pixel_a())
    # rounded-square mask
    mask = Image.new("L", (N, N), 0)
    ImageDraw.Draw(mask).rounded_rectangle([0, 0, N - 1, N - 1], radius=int(0.22 * N), fill=255)
    img.putalpha(ImageChops.multiply(img.getchannel("A"), mask))
    master = img.resize((1024, 1024), Image.LANCZOS)
    master.save(OUT_PNG)
    sizes = [256, 128, 64, 48, 32, 24, 16]
    master.save(OUT_ICO, format="ICO", sizes=[(s, s) for s in sizes])
    print("wrote", OUT_PNG)
    print("wrote", OUT_ICO)


if __name__ == "__main__":
    sys.exit(main())
