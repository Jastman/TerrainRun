#!/usr/bin/env python3 -I
"""Crop a Cesium ion Gaussian-splat tileset (SPZ GLB tiles) to a feathered disc and merge it into ONE tile.

Offline only: reads a local copy of the tileset (tileset.json + tile GLBs), never touches the network or any token.
Output per asset: <out>/tileset.json + <out>/0.glb, ready to upload to ion (upload needs Jake's yes) or load by URL.

  python3 -B -I splat_crop.py --src <dir with tileset.json> --out <dir> --center-e 0 --center-n -5 --r-full 58 --r-zero 76

Frame: SPZ coordinates are East/North/Up metres relative to the node translation (tile frame = local ENU at the
tileset transform origin). Alpha is faded linearly from r-full to r-zero (alpha byte scaled); splats fading below
alpha 4/255 are dropped. Colour, scale, rotation and SH bytes are copied untouched.
"""
import argparse
import gzip
import json
import os
import sys

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import glb_spz as g  # noqa: E402


def load_json(path):
    raw = open(path, "rb").read()
    if raw[:2] == b"\x1f\x8b":
        raw = gzip.decompress(raw)
    return json.loads(raw)


def tile_uris(ts):
    out = []

    def walk(t):
        c = t.get("content") or {}
        u = c.get("uri") or c.get("url")
        if u:
            out.append(u)
        for ch in t.get("children", []):
            walk(ch)

    walk(ts["root"])
    return out


def node_offset(gltf):
    m = np.array(gltf["nodes"][0]["matrix"], dtype=np.float64).reshape(4, 4).T
    t = m[:3, 3]
    # Derived from the ion matrix [1,0,0 | 0,0,-1 | 0,1,0] and the glTF Y-up -> 3D Tiles Z-up rotation:
    # E = x + tx, N = y - tz, U = z + ty.
    expected = np.array([[1, 0, 0], [0, 0, 1], [0, -1, 0]], dtype=np.float64)
    if not np.allclose(m[:3, :3], expected):
        raise ValueError("unexpected node rotation; tool only handles the ion splat layout")
    return np.array([t[0], -t[2], t[1]])  # ENU offset of the SPZ origin


def crop_asset(src, out, ce, cn, r_full, r_zero, ground_pct, min_alpha=4, ground_u_override=None):
    ts = load_json(os.path.join(src, "tileset.json"))
    parts = []
    for u in tile_uris(ts):
        gltf, b = g.read_glb(os.path.join(src, u))
        s = g.Spz(g.spz_view(gltf, b))
        parts.append((gltf, s, node_offset(gltf)))
    base_gltf = parts[0][0]
    kept_cols, enu_all, total_in = [], [], 0
    for gltf, s, off in parts:
        total_in += s.n
        enu = s.positions() + off
        d = np.hypot(enu[:, 0] - ce, enu[:, 1] - cn)
        fade = np.clip((r_zero - d) / max(r_zero - r_full, 1e-6), 0.0, 1.0)
        fade = fade * fade * (3 - 2 * fade)  # smoothstep
        a = np.rint(s.alpha().astype(np.float64) * fade).astype(np.uint8)
        keep = a >= min_alpha
        sub = s.select(keep)
        sub.cols["alpha"] = a[keep].reshape(-1, 1)
        kept_cols.append((sub, enu[keep]))
    n = sum(s.n for s, _ in kept_cols)
    if n == 0:
        raise SystemExit("crop removed everything; check --center-e/--center-n")
    enu = np.vstack([e for _, e in kept_cols])
    # Ground height: low percentile of Up inside the full-opacity disc (robust to roofs, trees and pylons).
    inner = np.hypot(enu[:, 0] - ce, enu[:, 1] - cn) <= r_full * 0.6
    ground_u = float(np.percentile(enu[inner, 2], ground_pct))
    if ground_u_override is not None:
        ground_u = ground_u_override  # use one value for every LOD so they line up vertically
    # New SPZ origin = (ce, cn, ground_u) so the glb is centred on the site and the ground sits at local z=0.
    origin = np.array([ce, cn, ground_u])
    local = enu - origin
    lim = (1 << 23) / (1 << kept_cols[0][0].frac_bits)
    assert np.abs(local).max() < lim, "position exceeds 24-bit SPZ range"
    fb = kept_cols[0][0].frac_bits
    q = np.rint(local * (1 << fb)).astype(np.int64) & 0xFFFFFF
    pos = np.stack([q & 0xFF, (q >> 8) & 0xFF, (q >> 16) & 0xFF], axis=-1).astype(np.uint8).reshape(n, 9)
    merged = object.__new__(g.Spz)
    first = kept_cols[0][0]
    merged.version, merged.sh_degree, merged.frac_bits, merged.flags, merged.n = first.version, first.sh_degree, fb, first.flags, n
    merged.cols = {k: np.vstack([s.cols[k] for s, _ in kept_cols]) for k in first.cols}
    merged.cols["pos"] = pos
    gltf = json.loads(json.dumps(base_gltf))
    # Node translation for the new origin: E = x + tx, N = y - tz, U = z + ty.
    mat = gltf["nodes"][0]["matrix"]
    mat[12], mat[13], mat[14] = float(origin[0]), float(origin[2]), float(-origin[1])
    os.makedirs(out, exist_ok=True)
    g.write_glb(os.path.join(out, "0.glb"), gltf, merged.to_bytes(), local)
    # Tileset JSON: one root tile, same transform and extensions as the source, new box in the tile (ENU) frame.
    lo, hi = enu.min(axis=0), enu.max(axis=0)
    c, h = (lo + hi) / 2, (hi - lo) / 2
    new = json.loads(json.dumps(ts))
    root = {"boundingVolume": {"box": [c[0], c[1], c[2], h[0], 0, 0, 0, h[1], 0, 0, 0, h[2]]},
            "geometricError": 0.0, "refine": ts["root"].get("refine", "REPLACE"), "content": {"uri": "0.glb"}}
    if "transform" in ts["root"]:
        root["transform"] = ts["root"]["transform"]
    new["root"] = root
    new["geometricError"] = float(max(h[0], h[1]) * 2)
    json.dump(new, open(os.path.join(out, "tileset.json"), "w"), separators=(",", ":"))
    return {"in": total_in, "out": n, "ground_u_enu_m": ground_u, "box_half_m": [float(x) for x in h],
            "origin_enu_m": [float(x) for x in origin], "glb_bytes": os.path.getsize(os.path.join(out, "0.glb"))}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--src", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--center-e", type=float, default=0.0)
    ap.add_argument("--center-n", type=float, default=-5.0)
    ap.add_argument("--r-full", type=float, default=58.0)
    ap.add_argument("--r-zero", type=float, default=76.0)
    ap.add_argument("--ground-pct", type=float, default=8.0)
    ap.add_argument("--ground-u", type=float, default=None, help="Up (m, tile frame) of the ground at the centre; overrides --ground-pct")
    a = ap.parse_args()
    print(json.dumps(crop_asset(a.src, a.out, a.center_e, a.center_n, a.r_full, a.r_zero, a.ground_pct, ground_u_override=a.ground_u)))


if __name__ == "__main__":
    main()
