"""Hides the black strip at the horizon of a -GTFlyover capture (the Google tiles end a little short of the sky's horizon).

Per frame: find the thin, nearly black, nearly straight run of pixels in the horizon band, fit a line to it (the camera's bank tilts it), and on every column where the strip really is black
replace it with a soft vertical blend between the sky above and the far land below. Columns where a building crosses the line are left alone. Usage:
    python fix_horizon_strip.py <frames_dir_in> <frames_dir_out>        (f_%06d.png files)
"""
import sys, os, glob
import numpy as np
from PIL import Image

def luma(a):
    return 0.299 * a[..., 0] + 0.587 * a[..., 1] + 0.114 * a[..., 2]

def fix(a):
    H, W, _ = a.shape
    L = luma(a.astype(np.float32))
    lo, hi = int(H * 0.08), int(H * 0.75)
    blk = L[lo:hi] < 14.0
    xs, ys, ts = [], [], []
    for x in range(0, W, 4):
        col = blk[:, x]
        if not col.any():
            continue
        d = np.diff(np.concatenate(([0], col.astype(np.int8), [0])))
        st, en = np.where(d == 1)[0], np.where(d == -1)[0]
        for s0, e0 in zip(st, en):
            if 1 <= e0 - s0 <= 9 and s0 > 0 and e0 < blk.shape[0]:   # every thin dark run is a candidate; the line is voted for below
                xs.append(x); ys.append(lo + (s0 + e0) / 2.0); ts.append(e0 - s0)
    if len(xs) < 12:
        return a, False
    xs, ys, ts = np.array(xs, np.float32), np.array(ys, np.float32), np.array(ts, np.float32)
    best, bm, bb = -1, 0.0, 0.0
    for m_ in np.arange(-0.2, 0.2001, 0.004):
        r = ys - m_ * xs
        hist, edges = np.histogram(r, bins=np.arange(r.min() - 1, r.max() + 3, 3.0))
        k_ = int(np.argmax(hist))
        if hist[k_] > best:
            best, bm, bb = int(hist[k_]), m_, (edges[k_] + edges[k_ + 1]) / 2.0
    if best < max(12, W // 4 * 0.05):
        return a, False
    keep = np.abs(ys - (bm * xs + bb)) < 5.0
    m, b = np.polyfit(xs[keep], ys[keep], 1)
    t = float(np.median(ts[keep]))
    X = np.arange(W)
    yc = np.round(m * X + b).astype(int)
    HALF = 16
    K = 2 * HALF + 1
    k = np.arange(K)[:, None]
    rows = np.clip(yc[None, :] - HALF + k, 0, H - 1)
    cols = np.broadcast_to(X[None, :], rows.shape)
    win = a[rows, cols].astype(np.float32)                    # K x W x 3
    B = luma(win) < 20.0
    # In every column take the thin dark run (at most 18 px) nearest the fitted line; a thicker dark run is a building's face and is left alone.
    run = np.full(W, -1)
    has = np.zeros(W, bool)
    top = np.zeros(W, int)
    bot = np.zeros(W, int)
    dist = np.full(W, 1e9)
    for kk in range(K + 1):
        b = B[kk] if kk < K else np.zeros(W, bool)
        start = b & (run < 0)
        run = np.where(start, kk, run)
        end = (~b) & (run >= 0)
        length = kk - run
        centre = (run + kk - 1) / 2.0
        d = np.abs(centre - HALF)
        better = end & (length <= 40) & (d < dist)
        top = np.where(better, run, top)
        bot = np.where(better, np.where(length > 18, run + int(round(t)) + 1, kk - 1), bot)   # a long run: the strip sits on a dark roof, only its top edge is the strip
        dist = np.where(better, d, dist)
        has |= better
        run = np.where(end, -1, run)
    ok = has & (top > 3) & (bot < K - 4)
    t0 = np.clip(top - 3, 0, K - 1)
    t1 = np.clip(bot + 3, 0, K - 1)
    above = win[np.clip(t0 - 1, 0, K - 1), np.arange(W)]
    below = win[np.clip(t1 + 1, 0, K - 1), np.arange(W)]
    span = np.maximum(1, t1 - t0 + 1).astype(np.float32)
    w = np.clip((k - t0[None, :] + 0.5) / span[None, :], 0, 1)
    w = (w * w * (3 - 2 * w))[:, :, None]
    blend = above[None] * (1 - w) + below[None] * w
    inside = (k >= t0[None, :]) & (k <= t1[None, :]) & ok[None, :]
    out = a.copy()
    out[rows[inside], cols[inside]] = np.clip(blend[inside], 0, 255).astype(np.uint8)
    return out, True

if __name__ == "__main__":
    src, dst = sys.argv[1], sys.argv[2]
    os.makedirs(dst, exist_ok=True)
    files = sorted(glob.glob(os.path.join(src, "f_*.png")))
    fixed = 0
    for f in files:
        a = np.array(Image.open(f).convert("RGB"))
        out, did = fix(a)
        if did:
            out, _ = fix(out)   # a second pass takes what the first one's fit missed
        fixed += did
        Image.fromarray(out).save(os.path.join(dst, os.path.basename(f)), compress_level=1)
    print("frames %d, strip fixed in %d" % (len(files), fixed))
