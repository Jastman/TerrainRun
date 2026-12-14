"""
Screen-space heat distortion for the HALCYON engine close-up (no flame, only air shimmer).
  python shimmer_post.py RAW_DIR OUT_DIR [shimmer_params.json]
Reads every f_NNNN.png in RAW_DIR; frames listed in the params file (the engine-shot frames; the build script exports the plume axis
projected into the camera) get a rising, turbulent refractive displacement inside a soft capsule behind the nozzle; every other frame is copied.
numpy + Pillow only.
"""
import sys, os, json, shutil, math
import numpy as np
from PIL import Image

raw, out = sys.argv[1], sys.argv[2]
params = json.load(open(sys.argv[3] if len(sys.argv) > 3 else os.path.join(os.path.dirname(os.path.abspath(__file__)), "shimmer_params.json")))
os.makedirs(out, exist_ok=True)
rng = np.random.default_rng(7)
WAVES = [(rng.uniform(0.0025, 0.010), rng.uniform(-0.0012, 0.0012), rng.uniform(0, 6.28), rng.uniform(0.5, 1.0), rng.uniform(0, 6.28)) for _ in range(14)]   # (ky, kx, phase, amp, phase2)

def smooth(a, b, x): x = np.clip((x - a) / (b - a), 0, 1); return x * x * (3 - 2 * x)

def shimmer(img, prm, f):
    H, W, _ = img.shape
    amt = prm["amt"]
    if amt < 0.02: return img
    ys, xs = np.mgrid[0:H, 0:W].astype(np.float32)
    mask = np.zeros((H, W), np.float32)
    pts = prm["pts"]
    for (x0, y0, r0, s0), (x1, y1, r1, s1) in zip(pts[:-1], pts[1:]):                  # capsule segments with a per-segment weight
        n = max(2, int(math.hypot(x1 - x0, y1 - y0) / max(8.0, 0.35 * r0)))
        for i in range(n + 1):
            u = i / n; cx, cy, r, s_ = x0 + (x1 - x0) * u, y0 + (y1 - y0) * u, r0 + (r1 - r0) * u, s0 + (s1 - s0) * u
            r = min(r, 230.0 * W / 1920.0)
            wgt = float(smooth(0.8, 1.6, s_) * (1.0 - smooth(2.6, 4.8, s_)))
            if wgt <= 0.001 or r < 2: continue
            x_a, x_b = int(max(0, cx - 2.2 * r)), int(min(W, cx + 2.2 * r)); y_a, y_b = int(max(0, cy - 2.2 * r)), int(min(H, cy + 2.2 * r))
            if x_a >= x_b or y_a >= y_b: continue
            d2 = ((xs[y_a:y_b, x_a:x_b] - cx) ** 2 + (ys[y_a:y_b, x_a:x_b] - cy) ** 2) / (r * r)
            m = np.exp(-d2 * 1.4) * wgt
            mask[y_a:y_b, x_a:x_b] = np.maximum(mask[y_a:y_b, x_a:x_b], m)
    if mask.max() < 0.01: return img
    t = f / 30.0
    dx = np.zeros((H, W), np.float32); dy = np.zeros((H, W), np.float32)
    for k, (ky, kx, ph, amp, ph2) in enumerate(WAVES):
        arg_ = 2 * math.pi * (ky * ys + kx * xs * 3.0) - ph - t * (2.2 + 0.4 * k % 3) * 2.0 * math.pi * 0.6 * (1 + (k % 4)) * 0.5      # waves rise upward
        wv = np.sin(arg_ + 1.3 * np.sin(2 * math.pi * 0.05 * ys + ph2 + t * 0.9)) * amp
        dx += wv * (1.0 if k % 2 == 0 else 0.4); dy += wv * (0.5 if k % 2 == 0 else 1.0)
    sc_ = 3.0 * amt * (W / 1920.0)                                                           # pixels of refraction at full heat
    dx = dx / len(WAVES) * 2.2 * sc_ * mask; dy = dy / len(WAVES) * 2.2 * sc_ * mask
    sx = np.clip(xs + dx, 0, W - 1.001); sy = np.clip(ys + dy, 0, H - 1.001)
    x0 = sx.astype(np.int32); y0 = sy.astype(np.int32); fx = (sx - x0)[..., None]; fy = (sy - y0)[..., None]
    a = img[y0, x0] * (1 - fx) + img[y0, x0 + 1] * fx; b = img[y0 + 1, x0] * (1 - fx) + img[y0 + 1, x0 + 1] * fx
    return a * (1 - fy) + b * fy

names = sorted(n for n in os.listdir(raw) if n.startswith("f_") and n.endswith(".png"))
for n in names:
    f = int(n[2:6]); dst = os.path.join(out, n)
    if str(f) in params:
        img = np.asarray(Image.open(os.path.join(raw, n)).convert("RGB"), dtype=np.float32)
        res = shimmer(img, params[str(f)], f)
        Image.fromarray(np.clip(res + 0.5, 0, 255).astype(np.uint8)).save(dst)
    elif not os.path.exists(dst) or os.path.getmtime(dst) < os.path.getmtime(os.path.join(raw, n)):
        shutil.copyfile(os.path.join(raw, n), dst)
print("done", len(names))
