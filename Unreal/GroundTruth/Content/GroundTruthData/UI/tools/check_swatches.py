#!/usr/bin/env python3
"""Reads the 00_swatches.png of a UI gallery run and checks that the Slate pipeline reproduces the UI token colours.

    check_swatches.py <path to 00_swatches.png>
    check_swatches.py --selftest            (builds synthetic pictures and shows the verdicts; needs no Unreal)

The frame draws five squares (Night, Amber, Cyan, Red, White) on mid grey, and a glass panel over a white strip. This samples the
centre of each (the 1920 x 1080 design canvas scaled to the picture, letterboxed) and compares with the sRGB hex values of the
storyboard UI system. If the colours are systematically lighter or darker it says which way, and the switch to try:
    gt.UI.LinearTokens 1   (tokens are passed to Slate unconverted; use if the picture is too DARK)
Standard library only; 8-bit PNGs (what Unreal writes)."""
import struct, sys, zlib

DESIGN_W, DESIGN_H = 1920.0, 1080.0
SWATCHES = [("Night #070B10", 0x070B10, 300.0), ("Amber #FFB13B", 0xFFB13B, 630.0), ("Cyan #3FE0D2", 0x3FE0D2, 960.0),
            ("Red #FF4A57", 0xFF4A57, 1290.0), ("White #FFFFFF", 0xFFFFFF, 1620.0)]
SWATCH_Y = 460.0
WHITE_STRIP = (630.0, 750.0)    # plain white, left half of the strip
GLASS_OVER_WHITE = (1290.0, 750.0)   # glass over the white strip, right half
TOL = 6
# Slate packs vertex colours as 8-bit LINEAR values (ElementBatcher.h PackVertexColor), so near-black tokens lose precision: the linear value of
# #070B10 is about 0.5 of one 8-bit step, which rounds to 1 and displays as about (13,13,13). Night therefore gets a wider tolerance.
DARK_TOL = 12


def read_png(path):
    data = open(path, "rb").read()
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        raise ValueError("not a PNG")
    pos, idat, width, height, depth, ctype = 8, b"", 0, 0, 0, 0
    while pos < len(data):
        n, kind = struct.unpack(">I4s", data[pos:pos + 8])
        body = data[pos + 8:pos + 8 + n]
        if kind == b"IHDR":
            width, height, depth, ctype, _, _, interlace = struct.unpack(">IIBBBBB", body)
            if interlace:
                raise ValueError("interlaced PNG not supported")
        elif kind == b"IDAT":
            idat += body
        pos += 12 + n
    if depth != 8 or ctype not in (2, 6):
        raise ValueError("need an 8-bit RGB or RGBA PNG (got depth %d, type %d)" % (depth, ctype))
    bpp = 3 if ctype == 2 else 4
    raw = zlib.decompress(idat)
    stride = width * bpp
    rows, prev = [], bytearray(stride)
    p = 0
    for _ in range(height):
        f = raw[p]; line = bytearray(raw[p + 1:p + 1 + stride]); p += 1 + stride
        for i in range(stride):
            a = line[i - bpp] if i >= bpp else 0
            b = prev[i]
            c = prev[i - bpp] if i >= bpp else 0
            if f == 1: line[i] = (line[i] + a) & 255
            elif f == 2: line[i] = (line[i] + b) & 255
            elif f == 3: line[i] = (line[i] + ((a + b) >> 1)) & 255
            elif f == 4:
                pa, pb, pc = abs(b - c), abs(a - c), abs(a + b - 2 * c)
                pr = a if (pa <= pb and pa <= pc) else (b if pb <= pc else c)
                line[i] = (line[i] + pr) & 255
        rows.append(line); prev = line
    return width, height, bpp, rows


def sample(img, dx, dy, radius=6):
    w, h, bpp, rows = img
    s = min(w / DESIGN_W, h / DESIGN_H)
    ox, oy = (w - DESIGN_W * s) / 2.0, (h - DESIGN_H * s) / 2.0
    cx, cy = int(round(ox + dx * s)), int(round(oy + dy * s))
    acc = [0, 0, 0]; n = 0
    for y in range(max(0, cy - radius), min(h, cy + radius + 1)):
        row = rows[y]
        for x in range(max(0, cx - radius), min(w, cx + radius + 1)):
            for c in range(3): acc[c] += row[x * bpp + c]
            n += 1
    return tuple(int(round(a / n)) for a in acc)


def hex_rgb(v):
    return ((v >> 16) & 255, (v >> 8) & 255, v & 255)


def gamma(rgb, g):
    return tuple(int(round(255.0 * ((c / 255.0) ** g))) for c in rgb)


def run(path):
    img = read_png(path)
    print("picture %dx%d" % (img[0], img[1]))
    worst, deltas = 0, []
    for name, hx, x in SWATCHES:
        exp, got = hex_rgb(hx), sample(img, x, SWATCH_Y)
        d = max(abs(a - b) for a, b in zip(exp, got))
        tol = DARK_TOL if max(exp) < 20 else TOL
        worst = max(worst, 0 if d <= tol else d)
        deltas.append((exp, got))
        print("  %-14s expected %-15s got %-15s max delta %3d  %s" % (name, exp, got, d, "ok" if d <= tol else "MISMATCH"))
    white, glass = sample(img, *WHITE_STRIP), sample(img, *GLASS_OVER_WHITE)
    night = hex_rgb(0x070B10)
    want_glass = tuple(int(round(0.36 * w + 0.64 * n)) for w, n in zip(white, night))   # 64 percent Night over white (blur is a flat colour here)
    dg = max(abs(a - b) for a, b in zip(want_glass, glass))
    print("  white strip    %s;  glass over it: expected about %s got %s  max delta %d  %s" % (white, want_glass, glass, dg, "ok" if dg <= 14 else "MISMATCH"))
    if worst <= TOL and dg <= 14:
        print("RESULT: PASS  token colours and glass match the storyboard UI system.")
        return 0
    # Which direction? Compare the observed amber, cyan and red channels with gamma-shifted expectations.
    def err(g):
        return sum(max(abs(a - b) for a, b in zip(gamma(hex_rgb(hx), g), got)) for (_, hx, _), (_, got) in zip(SWATCHES[1:4], deltas[1:4]))
    lighter, darker, asis = err(1 / 2.2), err(2.2), err(1.0)
    best = min((asis, "as-is"), (lighter, "lighter"), (darker, "darker"))[1]
    if best == "lighter":
        print("RESULT: FAIL  colours look washed out (about gamma 1/2.2 lighter). If this run used  gt.UI.LinearTokens 1  drop it (the default 0 converts sRGB to linear); if it was the default, tell gt-ui: Slate is gamma-correcting twice.")
    elif best == "darker":
        print("RESULT: FAIL  colours look too dark (about gamma 2.2 darker). Run again with  -ExecCmds=\"gt.UI.LinearTokens 1\"  and tell gt-ui if that fixes it.")
    else:
        print("RESULT: FAIL  colours differ in a way that is not a plain gamma shift; send the picture to gt-ui.")
    return 1


def make_png(path, w, h, fn):
    rows = b"".join(b"\x00" + b"".join(bytes(fn(x, y)) for x in range(w)) for y in range(h))
    def chunk(k, d):
        c = struct.pack(">I", len(d)) + k + d
        return c + struct.pack(">I", zlib.crc32(k + d) & 0xFFFFFFFF)
    open(path, "wb").write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) + chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b""))


def selftest():
    import os, tempfile
    d = tempfile.mkdtemp(prefix="gt_swatch_")
    W, H = 960, 540    # half size: tests the scaling of the sample points
    s = W / DESIGN_W
    def painter(g):
        def px(x, y):
            dx, dy = x / s, y / s
            col = (128, 128, 128)
            for _, hx, cx in SWATCHES:
                if abs(dx - cx) <= 100 and abs(dy - SWATCH_Y) <= 100: col = hex_rgb(hx)
            if 300 <= dx <= 1620 and 700 <= dy <= 800:
                col = (255, 255, 255) if dx < 960 else (96, 99, 102)
            return gamma(col, g) if col not in ((128, 128, 128),) and not (300 <= dx <= 1620 and 700 <= dy <= 800) else col
        return px
    ok = 0
    for label, g, expect in (("exact", 1.0, 0), ("too dark (gamma 2.2)", 2.2, 1), ("washed out (gamma 1/2.2)", 1 / 2.2, 1)):
        p = os.path.join(d, "s.png"); make_png(p, W, H, painter(g))
        print("--- synthetic picture: %s" % label)
        rc = run(p)
        ok += 1 if rc == expect else 0
    print("selftest: %d of 3 behaved as expected" % ok)
    return 0 if ok == 3 else 1


if __name__ == "__main__":
    if len(sys.argv) == 2 and sys.argv[1] == "--selftest":
        sys.exit(selftest())
    if len(sys.argv) != 2:
        print(__doc__); sys.exit(2)
    sys.exit(run(sys.argv[1]))
