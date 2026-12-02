#!/usr/bin/env python3
"""Layout preview of the UI gallery from the recorded draw calls (NOT Unreal's renderer): PIL text with the engine placeholder
fonts, simple alpha compositing and no real blur. Also checks text overlaps, canvas bounds, text size and the credits keep-out
strip. Run it through run_preview.sh. Python 3 with Pillow and numpy."""
import json, sys, os, math
import numpy as np
from PIL import Image, ImageDraw, ImageFont, ImageFilter

W, H = 1920, 1080
HERE = os.path.dirname(os.path.abspath(__file__))
FONTDIR = os.environ.get("GT_UE_FONTS", "/Users/Shared/Epic Games/UE_5.8/Engine/Content/Slate/Fonts/")
FONTS = {0: FONTDIR + "Roboto-BoldCondensed.ttf", 1: FONTDIR + "DroidSansMono.ttf", 2: FONTDIR + "Roboto-Regular.ttf"}
BRAND = os.path.join(HERE, "..", "..", "Brand") + os.sep
_fonts = {}
def font(slot, px):
    k = (slot, int(round(px)))
    if k not in _fonts: _fonts[k] = ImageFont.truetype(FONTS[slot], int(round(px)))
    return _fonts[k]

def srgb(c):  # tokens are sRGB; the PIL canvas is sRGB too
    return (int(round(c[0]*255)), int(round(c[1]*255)), int(round(c[2]*255)), int(round(c[3]*255)))

class Canvas:
    def __init__(self):
        self.im = Image.new("RGBA", (W, H), (0, 0, 0, 255))
        self.clip = None
    def comp(self, patch, x, y):
        x, y = int(round(x)), int(round(y))
        pw, ph = patch.size
        x0, y0, x1, y1 = max(0, x), max(0, y), min(W, x+pw), min(H, y+ph)
        if self.clip:
            cx0, cy0, cx1, cy1 = self.clip
            x0, y0, x1, y1 = max(x0, cx0), max(y0, cy0), min(x1, cx1), min(y1, cy1)
        if x1 <= x0 or y1 <= y0: return
        sub = patch.crop((x0-x, y0-y, x1-x, y1-y))
        base = self.im.crop((x0, y0, x1, y1))
        self.im.paste(Image.alpha_composite(base, sub), (x0, y0))

def solid(w, h, c):
    return Image.new("RGBA", (max(1, int(round(w))), max(1, int(round(h)))), srgb(c))

def draw_rrect(cv, x, y, w, h, r, fill, edge, ew):
    iw, ih = max(1, int(round(w))), max(1, int(round(h)))
    S = 3
    big = Image.new("RGBA", (iw*S, ih*S), (0, 0, 0, 0))
    d = ImageDraw.Draw(big)
    rr = min(r, w/2, h/2) * S
    d.rounded_rectangle([0, 0, iw*S-1, ih*S-1], radius=rr, fill=srgb(fill))
    if ew > 0 and edge[3] > 0:
        # edge drawn inside the box
        mask = Image.new("L", (iw*S, ih*S), 0)
        md = ImageDraw.Draw(mask)
        md.rounded_rectangle([0, 0, iw*S-1, ih*S-1], radius=rr, fill=255)
        inner = Image.new("L", (iw*S, ih*S), 0)
        idr = ImageDraw.Draw(inner)
        e = ew*S
        idr.rounded_rectangle([e, e, iw*S-1-e, ih*S-1-e], radius=max(0, rr-e), fill=255)
        ring = Image.fromarray(np.clip(np.array(mask, dtype=np.int16) - np.array(inner, dtype=np.int16), 0, 255).astype(np.uint8))
        ec = srgb(edge)
        col = Image.new("RGBA", big.size, ec)
        a = np.array(ring, dtype=np.float32)/255.0 * (ec[3]/255.0)
        col.putalpha(Image.fromarray((a*255).astype(np.uint8)))
        big = Image.alpha_composite(big, col)
    patch = big.resize((iw, ih), Image.LANCZOS)
    cv.comp(patch, x, y)

def draw_grad(cv, x, y, w, h, a, b, vertical):
    iw, ih = max(1, int(round(w))), max(1, int(round(h)))
    t = np.linspace(0, 1, ih if vertical else iw, dtype=np.float32)
    A = np.array(a, dtype=np.float32); B = np.array(b, dtype=np.float32)
    # premultiply-free simple lerp of rgb and alpha
    cols = (A[None, :] * (1-t)[:, None] + B[None, :] * t[:, None])
    arr = np.zeros((ih, iw, 4), dtype=np.float32)
    if vertical: arr[:, :, :] = cols[:, None, :]
    else: arr[:, :, :] = cols[None, :, :]
    arr = np.clip(arr*255, 0, 255).astype(np.uint8)
    cv.comp(Image.fromarray(arr, "RGBA"), x, y)

def draw_text(cv, op):
    px = op["px"]; slot = op["slot"]; f = font(slot, px)
    s = op["s"]; trk = op["t"]*px
    pad = int(px*0.4)
    real = f.getlength(s) + len(s) * trk   # Pillow hints small sizes, so its advances can differ from the table the C++ side used
    w = int(max(op["w"], real)) + 2*pad + 4; h = int(px*1.5) + 2*pad
    def render(color):
        patch = Image.new("RGBA", (w, h), (0, 0, 0, 0))
        d = ImageDraw.Draw(patch)
        if abs(trk) < 0.01:
            d.text((pad, pad), s, font=f, fill=srgb(color), anchor="la")
        else:
            x = pad
            for ch in s:
                d.text((x, pad), ch, font=f, fill=srgb(color), anchor="la")
                x += f.getlength(ch) + trk
        return patch
    if op["shadow"]:
        cv.comp(render([0, 0, 0, 0.62*op["c"][3]]), op["x"]-pad, op["y"]-pad + 0.07*px + 1)
    cv.comp(render(op["c"]), op["x"]-pad, op["y"]-pad)

def render(path, out_png):
    cv = Canvas()
    ops = [json.loads(l) for l in open(path) if l.strip()]
    texts = []
    shapes = []
    hits = []
    stack = []
    for op in ops:
        k = op["op"]
        if k == "full": cv.comp(solid(W, H, op["c"]), 0, 0)
        elif k == "fullgrad": draw_grad(cv, 0, 0, W, H, op["a"], op["b"], True)
        elif k == "rect": cv.comp(solid(op["w"], op["h"], op["c"]), op["x"], op["y"]) if op["w"] > 0 and op["h"] > 0 else None
        elif k == "rrect":
            shapes.append((k, op["x"], op["y"], op["w"], op["h"]))
            draw_rrect(cv, op["x"], op["y"], op["w"], op["h"], op["r"], op["c"], op["e"], op["ew"])
        elif k == "glass":
            shapes.append((k, op["x"], op["y"], op["w"], op["h"]))
            x, y, w, h = int(op["x"]), int(op["y"]), int(op["w"]), int(op["h"])
            region = cv.im.crop((max(0, x), max(0, y), min(W, x+w), min(H, y+h))).filter(ImageFilter.GaussianBlur(3))
            cv.im.paste(region, (max(0, x), max(0, y)))
            draw_rrect(cv, op["x"], op["y"], op["w"], op["h"], 8, op["c"], op["e"], op["ew"])
        elif k == "grad": draw_grad(cv, op["x"], op["y"], op["w"], op["h"], op["a"], op["b"], bool(op["v"]))
        elif k == "poly":
            pts = op["p"]
            if len(pts) < 2: continue
            xs = [p[0] for p in pts]; ys = [p[1] for p in pts]
            m = int(op["w"]) + 3
            x0, y0 = int(min(xs)) - m, int(min(ys)) - m
            x1, y1 = int(max(xs)) + m, int(max(ys)) + m
            patch = Image.new("RGBA", (max(1, x1-x0), max(1, y1-y0)), (0, 0, 0, 0))
            d = ImageDraw.Draw(patch)
            pp = [(p[0]-x0, p[1]-y0) for p in pts]
            if op["closed"]: pp.append(pp[0])
            d.line(pp, fill=srgb(op["c"]), width=max(1, int(round(op["w"]))), joint="curve")
            cv.comp(patch, x0, y0)
        elif k == "circle":
            r = op["r"]; m = int(op["w"]) + 3
            patch = Image.new("RGBA", (int(2*r)+2*m, int(2*r)+2*m), (0, 0, 0, 0))
            d = ImageDraw.Draw(patch)
            d.ellipse([m, m, m+2*r, m+2*r], outline=srgb(op["c"]), width=max(1, int(round(op["w"]))))
            cv.comp(patch, op["x"]-r-m, op["y"]-r-m)
        elif k == "tri":
            pts = op["p"]
            xs = [p[0] for p in pts]; ys = [p[1] for p in pts]
            x0, y0 = int(min(xs))-2, int(min(ys))-2
            patch = Image.new("RGBA", (int(max(xs))-x0+4, int(max(ys))-y0+4), (0, 0, 0, 0))
            ImageDraw.Draw(patch).polygon([(p[0]-x0, p[1]-y0) for p in pts], fill=srgb(op["c"]))
            cv.comp(patch, x0, y0)
        elif k == "image":
            shapes.append((k, op["x"], op["y"], op["w"], op["h"]))
            img = Image.open(BRAND + op["n"] + ".png").convert("RGBA").resize((max(1, int(op["w"])), max(1, int(op["h"]))), Image.LANCZOS)
            cv.comp(img, op["x"], op["y"])
        elif k == "text":
            draw_text(cv, op)
            texts.append(op)
        elif k == "clip":
            stack.append(cv.clip)
            c = (int(op["x"]), int(op["y"]), int(op["x"]+op["w"]), int(op["y"]+op["h"]))
            if cv.clip: c = (max(c[0], cv.clip[0]), max(c[1], cv.clip[1]), min(c[2], cv.clip[2]), min(c[3], cv.clip[3]))
            cv.clip = c
        elif k == "unclip": cv.clip = stack.pop()
        elif k == "hit": hits.append(op)
    # The credit band (the engine's widget) is drawn as a faint hatch so keep-out violations are visible; click targets are outlined.
    d = ImageDraw.Draw(cv.im, "RGBA")
    d.rectangle([0, H-72, W, H], fill=(255, 0, 255, 40))
    for h in hits:
        d.rectangle([h["x"], h["y"], h["x"]+h["w"], h["y"]+h["h"]], outline=(255, 255, 0, 70))
    cv.im.convert("RGB").save(out_png)
    return texts, shapes, hits

def check(name, texts, shapes=(), hits=()):
    issues = []
    if not name.startswith("00_"):
        for k, x, y, w, h in shapes:
            if y + h > H - 72 + 1: issues.append("SHAPE IN CREDIT BAND: %s bottom %.0f" % (k, y + h))
        # every click target must be inside the canvas and reachable (not under the credit band)
        for t in hits:
            if t["y"] + t["h"] > H + 1 and t["h"] < H: issues.append("TARGET OFF CANVAS kind %d" % t["kind"])
    for t in texts:
        if t["c"][3] < 0.05: continue
        x0, y0, x1, y1 = t["x"], t["y"], t["x"]+t["w"], t["y"]+t["h"]*0.85
        if x0 < -1 or x1 > W+1: issues.append("OFF-CANVAS x: %r (%.0f..%.0f)" % (t["s"], x0, x1))
        if y1 > H-72 + 1 and not name.startswith("00_"): issues.append("IN CREDITS STRIP: %r bottom %.0f" % (t["s"], y1))
        if t["px"] < 22 and not t.get("small"): issues.append("TOO SMALL %r %.0f" % (t["s"], t["px"]))
    for i in range(len(texts)):
        a = texts[i]
        ax0, ay0, ax1, ay1 = a["x"], a["y"]+a["h"]*0.12, a["x"]+a["w"], a["y"]+a["h"]*0.95
        for j in range(i+1, len(texts)):
            b = texts[j]
            if a["c"][3] < 0.05 or b["c"][3] < 0.05: continue
            bx0, by0, bx1, by1 = b["x"], b["y"]+b["h"]*0.12, b["x"]+b["w"], b["y"]+b["h"]*0.95
            ox = min(ax1, bx1) - max(ax0, bx0); oy = min(ay1, by1) - max(ay0, by0)
            if ox > 4 and oy > 4:
                area = ox*oy
                small = min((ax1-ax0)*(ay1-ay0), (bx1-bx0)*(by1-by0))
                if area > 0.12*small:
                    issues.append("OVERLAP %r <-> %r (%.0f%%)" % (a["s"], b["s"], 100*area/small))
    return issues

if __name__ == "__main__":
    src, dst = sys.argv[1], sys.argv[2]
    os.makedirs(dst, exist_ok=True)
    only = sys.argv[3] if len(sys.argv) > 3 else ""
    total = 0
    for f in sorted(os.listdir(src)):
        if not f.endswith(".ops") or only not in f: continue
        name = f[:-4]
        texts, shapes, hits = render(os.path.join(src, f), os.path.join(dst, name + ".png"))
        iss = check(name, texts, shapes, hits)
        total += len(iss)
        print("%-28s %3d texts  %d issues" % (name, len(texts), len(iss)))
        for i in iss: print("     ", i)
    print("total issues:", total)
