"""Crop, clean, re-orient and decimate a standard 3DGS PLY into LOD PLYs.

Input is a capture-frame PLY (e.g. y down). Output PLYs are Z-up, metres, centred on the
crop centre with ground at u = 0, so they can be uploaded to ion as local-coordinate splats
and placed with a plain anchor. Spherical harmonics beyond DC are dropped (no view dependence).

  python3 -B -I ply_crop.py --src scene.ply --out outdir --center-xz -1.6 0.1 \
      --up-axis -y --metres-per-unit 30 --r-full 1.5 --r-zero 2.0 --lods 20000 70000 250000 0
(0 = keep all splats in the crop.)
"""
import argparse
import os
import sys

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from ply_io import read_ply, write_ply  # noqa: E402


def quat_mul(a, b):
    w1, x1, y1, z1 = a[..., 0], a[..., 1], a[..., 2], a[..., 3]
    w2, x2, y2, z2 = b[..., 0], b[..., 1], b[..., 2], b[..., 3]
    return np.stack([w1 * w2 - x1 * x2 - y1 * y2 - z1 * z2,
                     w1 * x2 + x1 * w2 + y1 * z2 - z1 * y2,
                     w1 * y2 - x1 * z2 + y1 * w2 + z1 * x2,
                     w1 * z2 + x1 * y2 - y1 * x2 + z1 * w2], axis=-1)


def quat_to_mat(q):
    w, x, y, z = q
    return np.array([[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
                     [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                     [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]])


def mat_to_quat(m):
    w = np.sqrt(max(0.0, 1 + m[0, 0] + m[1, 1] + m[2, 2])) / 2
    x = np.sqrt(max(0.0, 1 + m[0, 0] - m[1, 1] - m[2, 2])) / 2
    y = np.sqrt(max(0.0, 1 - m[0, 0] + m[1, 1] - m[2, 2])) / 2
    z = np.sqrt(max(0.0, 1 - m[0, 0] - m[1, 1] + m[2, 2])) / 2
    x = np.copysign(x, m[2, 1] - m[1, 2])
    y = np.copysign(y, m[0, 2] - m[2, 0])
    z = np.copysign(z, m[1, 0] - m[0, 1])
    return np.array([w, x, y, z])


# M maps source axes to (east, north, up) for each supported source up axis.
UP_MATRICES = {
    "-y": np.array([[1, 0, 0], [0, 0, 1], [0, -1, 0]], float),   # y down, z forward (COLMAP-like)
    "+y": np.array([[1, 0, 0], [0, 0, -1], [0, 1, 0]], float),
    "+z": np.eye(3),
}


def reorient(pos, quat, scales, M, metres_per_unit):
    pos2 = pos @ M.T * metres_per_unit
    rq = mat_to_quat(M)
    quat2 = quat_mul(np.broadcast_to(rq, quat.shape), quat)
    quat2 /= np.linalg.norm(quat2, axis=1, keepdims=True)
    return pos2, quat2, scales + np.log(metres_per_unit)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--src", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--center-xz", type=float, nargs=2, required=True, help="crop centre in source units, the two horizontal axes")
    ap.add_argument("--up-axis", default="-y", choices=list(UP_MATRICES))
    ap.add_argument("--metres-per-unit", type=float, required=True)
    ap.add_argument("--r-full", type=float, required=True, help="source units, full opacity inside")
    ap.add_argument("--r-zero", type=float, required=True, help="source units, opacity feathered to 0 here")
    ap.add_argument("--min-alpha", type=float, default=0.05)
    ap.add_argument("--max-scale-m", type=float, default=3.0, help="drop splats larger than this (floaters)")
    ap.add_argument("--ground-pct", type=float, default=5.0)
    ap.add_argument("--ground-ring", type=float, nargs=2, metavar=("R_IN", "R_OUT"),
                    help="source units: ground (u=0) = median height of splats in this ring around the centre "
                         "(use when the subject sits in a pit/bowl so the lowest point is not the ground)")
    ap.add_argument("--lods", type=int, nargs="+", required=True)
    a = ap.parse_args()

    names, d = read_ply(a.src)
    ix = {n: i for i, n in enumerate(names)}
    pos = d[:, [ix["x"], ix["y"], ix["z"]]].astype(np.float64)
    M = UP_MATRICES[a.up_axis]
    enu = pos @ M.T
    # horizontal axes after reorientation are enu[:,0], enu[:,1]; centre given in source xz -> convert
    c_src = np.zeros(3)
    horiz = [i for i in range(3) if abs(M[2, i]) < 0.5]
    c_src[horiz[0]], c_src[horiz[1]] = a.center_xz
    c_enu = c_src @ M.T
    dist = np.hypot(enu[:, 0] - c_enu[0], enu[:, 1] - c_enu[1])
    op = 1 / (1 + np.exp(-d[:, ix["opacity"]]))
    sc = d[:, [ix["scale_0"], ix["scale_1"], ix["scale_2"]]]
    smax_m = np.exp(sc).max(1) * a.metres_per_unit
    keep = (dist < a.r_zero) & (op > a.min_alpha) & (smax_m < a.max_scale_m)
    print("in crop disc:", int(((dist < a.r_zero)).sum()), "kept after alpha/floater filter:", int(keep.sum()))
    idx = np.nonzero(keep)[0]

    q = d[idx][:, [ix["rot_0"], ix["rot_1"], ix["rot_2"], ix["rot_3"]]].astype(np.float64)
    q /= np.linalg.norm(q, axis=1, keepdims=True)
    p2, q2, s2 = reorient(pos[idx], q, sc[idx].astype(np.float64), M, a.metres_per_unit)
    c2 = c_enu * a.metres_per_unit
    p2[:, 0] -= c2[0]
    p2[:, 1] -= c2[1]
    dm = dist[idx] * a.metres_per_unit
    r_full, r_zero = a.r_full * a.metres_per_unit, a.r_zero * a.metres_per_unit
    if a.ground_ring:
        ring = (dist[idx] >= a.ground_ring[0]) & (dist[idx] < a.ground_ring[1]) & (op[idx] > 0.3)
        if ring.sum() < 100:
            raise SystemExit("ground ring has only %d splats" % ring.sum())
        ground = float(np.median(p2[ring, 2]))
    else:
        ground = float(np.percentile(p2[:, 2], a.ground_pct))
    p2[:, 2] -= ground
    print("ground u (source frame metres) removed:", round(ground, 2),
          "crop radius m: full %.1f zero %.1f" % (r_full, r_zero), "height range m:", np.percentile(p2[:, 2], [1, 99]).round(1))
    feather = np.clip((r_zero - dm) / max(r_zero - r_full, 1e-6), 0, 1)
    op_new = np.clip(op[idx] * feather, 1e-4, 1 - 1e-4)
    keep2 = op_new > a.min_alpha
    p2, q2, s2, op_new, idx = p2[keep2], q2[keep2], s2[keep2], op_new[keep2], idx[keep2]
    importance = op_new * np.exp(s2).prod(1)
    order = np.argsort(-importance)
    dc = d[idx][:, [ix["f_dc_0"], ix["f_dc_1"], ix["f_dc_2"]]]
    cols = ["x", "y", "z", "f_dc_0", "f_dc_1", "f_dc_2", "opacity", "scale_0", "scale_1", "scale_2", "rot_0", "rot_1", "rot_2", "rot_3"]
    os.makedirs(a.out, exist_ok=True)
    total = len(order)
    for li, k in enumerate(a.lods):
        n = total if k <= 0 or k >= total else k
        sel = order[:n]
        grow = min((total / n) ** (1 / 3), 2.0) if n < total else 1.0
        ls = s2[sel] + np.log(grow)
        out = np.column_stack([p2[sel], dc[sel], np.log(op_new[sel] / (1 - op_new[sel])), ls, q2[sel]]).astype(np.float32)
        path = os.path.join(a.out, "lod%d.ply" % li)
        write_ply(path, cols, out)
        print("LOD%d: %d splats (scale x%.2f) %.1f MB -> %s" % (li, n, grow, os.path.getsize(path) / 1e6, path))
    return 0


if __name__ == "__main__":
    sys.exit(main())
