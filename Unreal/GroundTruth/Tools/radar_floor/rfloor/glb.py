"""Minimal deterministic GLB writer for the radar-floor surface mesh (numpy + stdlib).

The binary writer follows the pattern of the old project's Tools/tiles/fob_geo.py (write_glb / BinBuilder), copied.

Coordinate mapping, ENU (east, north, up) -> glTF (x, y, z) = (east, up, -north). This is a proper rotation (determinant
+1), so counter-clockwise seen from above stays the front face. Units are metres. The mesh origin is the ENU frame
origin recorded in the JSON header (lat, lon, height); `up` already contains the earth-curvature drop because each
vertex is the true 3-D point (lat, lon, floor elevation) expressed in that tangent frame.

Per-vertex data:
  NORMAL    smooth normal from the vertex grid
  COLOR_0   RGBA8 normalised: R = clamp(floor AGL / agl_ref_m, 0, 1)   (0 = floor on the ground, 1 = at or above ref)
                              G = 1 where the floor touches the ground (floor AGL <= contact_eps_m), else 0
                              B = 0, A = 1
            The G channel is the baked zero-crossing for contact lines.
"""
import json
import struct

import numpy as np


def grid_indices(n, stride):
    """Indices 0, stride, 2*stride ... always ending at n-1."""
    idx = list(range(0, n, stride))
    if idx[-1] != n - 1:
        idx.append(n - 1)
    return np.asarray(idx, dtype=np.int64)


def triangulate(rows, cols):
    """Two triangles per quad, alternating diagonal, counter-clockwise seen from above (rows run north to south)."""
    r, c = np.meshgrid(np.arange(rows - 1), np.arange(cols - 1), indexing="ij")
    v00 = (r * cols + c).ravel()          # north-west
    v10 = v00 + 1                          # north-east
    v01 = v00 + cols                       # south-west
    v11 = v01 + 1                          # south-east
    flip = ((r + c) % 2 == 1).ravel()
    # normal quad: NW,SW,SE and NW,SE,NE   (CCW from above because row index grows towards south)
    a = np.stack([v00, v01, v11], axis=1)
    b = np.stack([v00, v11, v10], axis=1)
    # flipped diagonal: NW,SW,NE and NE,SW,SE
    a2 = np.stack([v00, v01, v10], axis=1)
    b2 = np.stack([v10, v01, v11], axis=1)
    t1 = np.where(flip[:, None], a2, a)
    t2 = np.where(flip[:, None], b2, b)
    return np.concatenate([t1, t2], axis=0).astype(np.uint32)   # deterministic order: all first halves, then all second


def vertex_normals(enu):
    """Smooth up-facing normals for a [rows, cols, 3] ENU grid (row 0 = north)."""
    rows, cols, _ = enu.shape
    di = np.zeros_like(enu)
    dj = np.zeros_like(enu)
    di[:, 1:-1] = enu[:, 2:] - enu[:, :-2]
    di[:, 0] = enu[:, 1] - enu[:, 0]
    di[:, -1] = enu[:, -1] - enu[:, -2]
    dj[1:-1] = enu[:-2] - enu[2:]          # towards north
    dj[0] = enu[0] - enu[1]
    dj[-1] = enu[-2] - enu[-1]
    n = np.cross(di, dj)
    length = np.linalg.norm(n, axis=-1, keepdims=True)
    n = n / np.maximum(length, 1e-12)
    return np.where(n[..., 2:3] < 0, -n, n)


def enu_to_gltf(a):
    a = np.asarray(a)
    return np.stack([a[..., 0], a[..., 2], -a[..., 1]], axis=-1)


def build_mesh(enu, floor_agl, agl_ref_m, contact_eps_m=0.5, stride=1):
    """Return (positions[N,3] f32 glTF, normals, colours u8[N,4], indices u32, rows, cols) for a strided sub-grid."""
    rows, cols, _ = enu.shape
    ri, ci = grid_indices(rows, stride), grid_indices(cols, stride)
    sub = enu[np.ix_(ri, ci)]
    agl = floor_agl[np.ix_(ri, ci)]
    nrm = vertex_normals(sub)
    pos = enu_to_gltf(sub).reshape(-1, 3).astype(np.float32)
    nor = enu_to_gltf(nrm).reshape(-1, 3).astype(np.float32)
    col = np.zeros((agl.size, 4), dtype=np.uint8)
    col[:, 0] = np.round(np.clip(agl.ravel() / agl_ref_m, 0.0, 1.0) * 255.0).astype(np.uint8)
    col[:, 1] = np.where(agl.ravel() <= contact_eps_m, 255, 0).astype(np.uint8)
    col[:, 3] = 255
    idx = triangulate(len(ri), len(ci))
    return pos, nor, col, idx, len(ri), len(ci)


def write_glb(path, pos, nor, col, idx, name, copyright_text=""):
    """Write one mesh. Indices are uint16 when they fit, else uint32.

    Metadata is kept FLAT: only plain strings in `asset` (generator, copyright). No `extras` objects anywhere, because the
    Unreal glTF importer logs 'Json Value of type Object used as a String' for them. Origin, datum and attribution live in
    the JSON header next to the mesh; the attribution text is repeated in `asset.copyright`.
    """
    use16 = pos.shape[0] <= 65535
    ibytes = idx.astype("<u2" if use16 else "<u4").tobytes()
    chunks = []

    def add(raw, target):
        while sum(len(c) for c in chunks) % 4:
            chunks.append(b"\0")
        offset = sum(len(c) for c in chunks)
        chunks.append(raw)
        return {"buffer": 0, "byteOffset": offset, "byteLength": len(raw), "target": target}

    views = [
        add(np.ascontiguousarray(pos, dtype="<f4").tobytes(), 34962),
        add(np.ascontiguousarray(nor, dtype="<f4").tobytes(), 34962),
        add(np.ascontiguousarray(col, dtype=np.uint8).tobytes(), 34962),
        add(ibytes, 34963),
    ]
    blob = b"".join(chunks)
    blob += b"\0" * ((4 - len(blob) % 4) % 4)
    gltf = {
        "asset": dict({"version": "2.0", "generator": "groundtruth radar_floor"},
                      **({"copyright": copyright_text} if copyright_text else {})),
        "scene": 0,
        "scenes": [{"nodes": [0]}],
        "nodes": [{"name": name, "mesh": 0}],
        "meshes": [{"name": name, "primitives": [{
            "attributes": {"POSITION": 0, "NORMAL": 1, "COLOR_0": 2}, "indices": 3, "mode": 4}]}],
        "accessors": [
            {"bufferView": 0, "componentType": 5126, "count": int(pos.shape[0]), "type": "VEC3",
             "min": [float(v) for v in pos.min(axis=0)], "max": [float(v) for v in pos.max(axis=0)]},
            {"bufferView": 1, "componentType": 5126, "count": int(nor.shape[0]), "type": "VEC3"},
            {"bufferView": 2, "componentType": 5121, "normalized": True, "count": int(col.shape[0]), "type": "VEC4"},
            {"bufferView": 3, "componentType": 5123 if use16 else 5125, "count": int(idx.size), "type": "SCALAR"},
        ],
        "bufferViews": views,
        "buffers": [{"byteLength": len(blob)}],
    }
    js = json.dumps(gltf, separators=(",", ":"), sort_keys=True).encode("utf-8")
    js += b" " * ((4 - len(js) % 4) % 4)
    total = 12 + 8 + len(js) + 8 + len(blob)
    with open(path, "wb") as f:
        f.write(struct.pack("<4sII", b"glTF", 2, total))
        f.write(struct.pack("<I4s", len(js), b"JSON"))
        f.write(js)
        f.write(struct.pack("<I4s", len(blob), b"BIN\0"))
        f.write(blob)
    return total


def read_glb(path):
    """Tiny reader used by the tests: returns (gltf_json, positions[N,3], indices[M]) from a file written above."""
    with open(path, "rb") as f:
        raw = f.read()
    magic, version, total = struct.unpack_from("<4sII", raw, 0)
    if magic != b"glTF" or version != 2 or total != len(raw):
        raise ValueError("Not a valid GLB written by this tool")
    jlen, jtype = struct.unpack_from("<I4s", raw, 12)
    gltf = json.loads(raw[20:20 + jlen])
    off = 20 + jlen
    blen, btype = struct.unpack_from("<I4s", raw, off)
    blob = raw[off + 8:off + 8 + blen]
    acc = gltf["accessors"]
    views = gltf["bufferViews"]
    pv = views[acc[0]["bufferView"]]
    pos = np.frombuffer(blob, dtype="<f4", count=acc[0]["count"] * 3, offset=pv["byteOffset"]).reshape(-1, 3)
    iv = views[acc[3]["bufferView"]]
    dt = "<u2" if acc[3]["componentType"] == 5123 else "<u4"
    idx = np.frombuffer(blob, dtype=dt, count=acc[3]["count"], offset=iv["byteOffset"])
    return gltf, pos, idx
