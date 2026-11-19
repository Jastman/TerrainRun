"""Read and rewrite SPZ-compressed Gaussian splat GLBs (KHR_gaussian_splatting + SPZ v2 extension).

Row-selection only: positions are decoded to choose rows; every other attribute is copied byte for byte,
so cropping never re-quantises colour, scale, rotation or SH. Offline tool, no network, no tokens.
"""
import gzip
import json
import struct

import numpy as np

SPZ_MAGIC = 0x5053474E
GLB_MAGIC = 0x46546C67


def read_glb(path):
    raw = open(path, "rb").read()
    if raw[:2] == b"\x1f\x8b":  # ion serves tiles gzip-wrapped
        raw = gzip.decompress(raw)
    magic, ver, _ = struct.unpack("<III", raw[:12])
    if magic != GLB_MAGIC or ver != 2:
        raise ValueError(f"{path}: not a glTF 2 binary")
    jl, jt = struct.unpack("<I4s", raw[12:20])
    gltf = json.loads(raw[20:20 + jl])
    bl, = struct.unpack("<I", raw[20 + jl:24 + jl])
    binchunk = raw[28 + jl:28 + jl + bl]
    return gltf, binchunk


def spz_view(gltf, binchunk):
    bv = gltf["bufferViews"][0]
    off = bv.get("byteOffset", 0)
    return gzip.decompress(binchunk[off:off + bv["byteLength"]])


class Spz:
    """Columnar SPZ v2/v3 container."""

    def __init__(self, data):
        magic, ver, n, shd, fb, flags, _ = struct.unpack("<IIIBBBB", data[:16])
        if magic != SPZ_MAGIC or ver not in (2, 3):
            raise ValueError("unsupported SPZ")
        self.version, self.n, self.sh_degree, self.frac_bits, self.flags = ver, n, shd, fb, flags
        sh_dim = {0: 0, 1: 3, 2: 8, 3: 15}[shd]
        rot = 4 if ver >= 3 else 3
        widths = [("pos", 9), ("alpha", 1), ("color", 3), ("scale", 3), ("rot", rot), ("sh", sh_dim * 3)]
        o = 16
        self.cols = {}
        for name, w in widths:
            self.cols[name] = np.frombuffer(data, dtype=np.uint8, count=n * w, offset=o).reshape(n, w)
            o += n * w
        if o != len(data):
            raise ValueError(f"SPZ size mismatch: parsed {o}, have {len(data)}")

    def positions(self):
        b = self.cols["pos"].reshape(self.n, 3, 3).astype(np.int32)
        v = b[..., 0] | (b[..., 1] << 8) | (b[..., 2] << 16)
        v = np.where(v & 0x800000, v - (1 << 24), v)
        return v.astype(np.float64) / (1 << self.frac_bits)

    def rgb(self):
        return np.clip(self.cols["color"].astype(np.float64), 0, 255).astype(np.uint8)

    def alpha(self):
        return self.cols["alpha"][:, 0]

    def select(self, mask):
        s = object.__new__(Spz)
        s.version, s.sh_degree, s.frac_bits, s.flags = self.version, self.sh_degree, self.frac_bits, self.flags
        s.cols = {k: v[mask] for k, v in self.cols.items()}
        s.n = int(mask.sum())
        return s

    def to_bytes(self):
        head = struct.pack("<IIIBBBB", SPZ_MAGIC, self.version, self.n, self.sh_degree, self.frac_bits, self.flags, 0)
        return head + b"".join(self.cols[k].tobytes() for k in ("pos", "alpha", "color", "scale", "rot", "sh"))


def write_glb(path, gltf, spz_bytes, positions_local):
    """Write a GLB with a replaced SPZ payload. positions_local: Nx3 positions in the SPZ frame (for accessor min/max)."""
    gz = gzip.compress(spz_bytes, 9, mtime=0)
    pad = (-len(gz)) % 4
    gz += b"\0" * pad
    gltf = json.loads(json.dumps(gltf))
    gltf["buffers"][0]["byteLength"] = len(gz)
    gltf["bufferViews"][0]["byteLength"] = len(gz) - pad
    gltf["bufferViews"][0]["byteOffset"] = 0
    n = len(positions_local)
    for a in gltf["accessors"]:
        a["count"] = n
    if n:
        pa = gltf["accessors"][gltf["meshes"][0]["primitives"][0]["attributes"]["POSITION"]]
        pa["min"] = [float(x) for x in positions_local.min(axis=0)]
        pa["max"] = [float(x) for x in positions_local.max(axis=0)]
    j = json.dumps(gltf, separators=(",", ":")).encode()
    j += b" " * ((-len(j)) % 4)
    total = 12 + 8 + len(j) + 8 + len(gz)
    out = struct.pack("<III", GLB_MAGIC, 2, total)
    out += struct.pack("<II", len(j), 0x4E4F534A) + j
    out += struct.pack("<II", len(gz), 0x004E4942) + gz
    open(path, "wb").write(out)
