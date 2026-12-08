"""Post for the TERRAIN RUN key art: speed blur on the terrain only (aircraft stay sharp), speed lines, bloom, anamorphic glints, grade, JPEG out.

python post_key_art.py <beauty.png> <mask.png> <out_4k.jpg> [out_1080.jpg]
beauty: Cycles render (build_key_art.py --pass beauty). mask: the same frame with the aircraft white on black (--pass mask).
"""
import sys, math, os
import numpy as np
from PIL import Image, ImageFilter

beauty_p, mask_p, out4k = sys.argv[1], sys.argv[2], sys.argv[3]
out1080 = sys.argv[4] if len(sys.argv) > 4 else None
ZOOM = float(os.environ.get("KA_ZOOM", 0.05))        # radial speed-blur reach (fraction of the radius at the frame edge)
BLOOM = float(os.environ.get("KA_BLOOM", 0.5))
VP = (float(os.environ.get("KA_VPX", 0.40)), float(os.environ.get("KA_VPY", 0.40)))   # where everything is flying away from (fraction of width/height)

img = Image.open(beauty_p).convert("RGB")
W, H = img.size
mask = Image.open(mask_p).convert("L").resize((W, H))
rgb = np.asarray(img).astype(np.float32) / 255.0
m = np.asarray(mask).astype(np.float32) / 255.0
rng = np.random.default_rng(1)

# ---- 1. radial zoom blur of the whole frame, then keep the aircraft sharp on top
def zoom_blur(im, cx, cy, reach, steps=28):
    acc = np.zeros((H, W, 3), np.float32)
    wsum = 0.0
    for k in range(steps):
        t = k / (steps - 1)
        s = 1.0 - reach * t                      # sample towards the vanishing point: background streams outwards
        w = 1.0 - 0.55 * t
        # affine: output (x, y) <- input (cx + (x - cx) * s, ...)
        coeffs = (s, 0, cx * (1 - s), 0, s, cy * (1 - s))
        acc += np.asarray(im.transform((W, H), Image.AFFINE, coeffs, resample=Image.BILINEAR)).astype(np.float32) / 255.0 * w
        wsum += w
    return acc / wsum

cx, cy = VP[0] * W, VP[1] * H
blur = zoom_blur(img, cx, cy, ZOOM)
mk = np.asarray(Image.fromarray((m * 255).astype(np.uint8)).filter(ImageFilter.GaussianBlur(max(1.0, W / 1900)))).astype(np.float32) / 255.0
mk3 = mk[..., None]
comp = blur * (1 - mk3) + rgb * mk3

# ---- 2. speed lines: thin streaks radiating from the vanishing point, strongest at the frame edge, behind and around the aircraft
lines = Image.new("L", (W, H), 0)
from PIL import ImageDraw
d = ImageDraw.Draw(lines)
for _ in range(220):
    ang = rng.uniform(0, 2 * math.pi)
    r0 = rng.uniform(0.35, 0.95) * math.hypot(W, H) * 0.5
    ln = rng.uniform(0.04, 0.16) * math.hypot(W, H)
    x0, y0 = cx + math.cos(ang) * r0, cy + math.sin(ang) * r0
    x1, y1 = cx + math.cos(ang) * (r0 + ln), cy + math.sin(ang) * (r0 + ln)
    d.line([(x0, y0), (x1, y1)], fill=int(rng.uniform(40, 150)), width=max(1, int(W / 2200 * rng.uniform(0.7, 2.0))))
lines = lines.filter(ImageFilter.GaussianBlur(W / 2600))
la = np.asarray(lines).astype(np.float32) / 255.0 * (1 - mk) * 0.30
# only over the left-hand part lightly (the title sits there): fade the lines out on the left third
xs = np.linspace(0, 1, W, dtype=np.float32)[None, :]
la *= np.clip((xs - 0.12) / 0.4, 0.25, 1.0)
comp = comp + la[..., None] * np.array([1.0, 0.93, 0.8], np.float32)

# ---- 3. bloom and glints
lum = comp.max(axis=2)
hi = np.clip((lum - 0.78) / 0.22, 0, 1) ** 1.5
hi3 = hi[..., None] * comp
def gblur(a, r):
    return np.asarray(Image.fromarray((np.clip(a, 0, 1) * 255).astype(np.uint8)).filter(ImageFilter.GaussianBlur(r))).astype(np.float32) / 255.0
bloom = gblur(hi3, W / 220) * 1.3 + gblur(hi3, W / 60) * 0.9 + gblur(hi3, W / 20) * 0.6
comp = comp + bloom * BLOOM

def streak(a, dx, dy, n, decay):
    out = np.zeros_like(a)
    for k in range(1, n):
        w = math.exp(-k * decay)
        out += w * np.roll(np.roll(a, int(dx * k), axis=1), int(dy * k), axis=0)
        out += w * np.roll(np.roll(a, -int(dx * k), axis=1), -int(dy * k), axis=0)
    return out
spark = np.clip((lum - 0.96) / 0.04, 0, 1)[..., None] * comp            # only the hottest pixels: specular glints, nozzle cores, LEDs
small = gblur(spark, 1.0)
hor = streak(small, max(1, W // 1900), 0, int(W * 0.06), 4.0 / (W * 0.06)) * 0.05
ver = streak(small, 0, max(1, W // 1900), int(W * 0.025), 5.0 / (W * 0.025)) * 0.04
diag1 = streak(small, max(1, W // 2600), max(1, W // 2600), int(W * 0.02), 5.0 / (W * 0.02)) * 0.03
comp = comp + (hor + ver + diag1) * np.array([1.0, 0.9, 0.78], np.float32)

# ---- 4. grade: filmic contrast, warm lights, cool shadows, saturation, vignette, grain
c = np.clip(comp, 0, 1.6)
luma = (c * np.array([0.2126, 0.7152, 0.0722], np.float32)).sum(axis=2, keepdims=True)
sat = float(os.environ.get("KA_SAT", 1.28))
c = luma + (c - luma) * sat
shadow_tint = np.array([0.93, 0.99, 1.07], np.float32)
light_tint = np.array([1.08, 1.0, 0.88], np.float32)
t = np.clip(luma, 0, 1)
c = c * (shadow_tint * (1 - t) + light_tint * t)
cont = float(os.environ.get("KA_CONTRAST", 1.12))
c = 0.5 + (np.clip(c, 0, 1.4) - 0.5) * cont
c = np.clip(c, 0, 1)
c = c ** float(os.environ.get("KA_GAMMA", 0.95))
yy, xx = np.mgrid[0:H, 0:W].astype(np.float32)
rr = np.hypot((xx / W - 0.55) * 1.0, (yy / H - 0.5) * 0.9)
vig = 1.0 - 0.28 * np.clip((rr - 0.35) / 0.6, 0, 1) ** 1.6
c = c * vig[..., None]
# deeper sky: a cool gradient over the top of the frame (the aircraft are masked out so they keep their colour)
sky_g = np.clip(1.0 - yy / (H * 0.62), 0, 1) ** 1.4
sky_tint = np.array([0.80, 0.90, 1.06], np.float32)
c = c * (1 - 0.35 * sky_g[..., None] * (1 - mk3[..., 0:1] * 0 - 0.0) ) + c * sky_tint * 0.35 * sky_g[..., None] * (1 - mk3)  + c * 0.35 * sky_g[..., None] * mk3 * 0

c = c + rng.normal(0, 0.006, c.shape).astype(np.float32)
out = Image.fromarray((np.clip(c, 0, 1) * 255 + 0.5).astype(np.uint8))
out.save(out4k, quality=90, subsampling=0)
if out1080:
    out.resize((1920, 1080), Image.LANCZOS).save(out1080, quality=90, subsampling=0)
print("post done", out.size)
