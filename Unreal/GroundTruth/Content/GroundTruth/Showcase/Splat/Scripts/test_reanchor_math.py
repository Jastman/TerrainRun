#!/usr/bin/env python3
"""Offline check of the splat re-anchoring math in Source/GroundTruth/Showcase/Splat/GTSplatLibrary.cpp.

Ground Truth WS14 (gt-splat). Test stand-in work only; nothing here is booth content.

This re-implements, in plain Python with Unreal's row-vector matrix convention, exactly the composition used by
UGTSplatLibrary::ComputeReanchorTransform:

    M = Inverse(SourceLocalEsuToUnreal) * Scale(k) * Yaw(targetHeading - sourceHeading) * TargetLocalEsuToUnreal

and checks it against an independent model of Cesium for Unreal's georeference (ECEF -> Unreal = East, South, Up
in centimetres about the georeference origin). It proves the formula, not the C++ (which still needs a build).

Run:  python3 test_reanchor_math.py        (exit code 0 = all pass)
"""
import math
import sys

A, B = 6378137.0, 6356752.314245  # WGS84
E2 = 1.0 - (B * B) / (A * A)


def llh_to_ecef(lon, lat, h):
    lo, la = math.radians(lon), math.radians(lat)
    n = A / math.sqrt(1.0 - E2 * math.sin(la) ** 2)
    return [(n + h) * math.cos(la) * math.cos(lo), (n + h) * math.cos(la) * math.sin(lo), (n * (1 - E2) + h) * math.sin(la)]


def norm(v):
    s = math.sqrt(sum(x * x for x in v))
    return [x / s for x in v]


def cross(a, b):
    return [a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]]


def dot(a, b):
    return sum(x * y for x, y in zip(a, b))


def sub(a, b):
    return [x - y for x, y in zip(a, b)]


def add(a, b):
    return [x + y for x, y in zip(a, b)]


def mul(a, s):
    return [x * s for x in a]


def geodetic_normal(p):
    return norm([p[0] / (A * A), p[1] / (A * A), p[2] / (B * B)])


def enu_axes(p, georef, local_up=(0, 0, 1)):
    """Mirror of UGTSplatLibrary::EnuAxes."""
    if georef:
        u = geodetic_normal(p)
        e = norm(cross([0, 0, 1], u))
        n = norm(cross(u, e))
        return e, n, u
    u = norm(list(local_up))
    e = [0, 1, 0] if abs(u[0]) > 0.9 else [1, 0, 0]
    e = norm(sub(e, mul(u, dot(e, u))))
    n = norm(cross(u, e))
    return e, n, u


# 4x4 row-vector matrices (Unreal FMatrix convention: p' = p * M, translation in the last row).
def mat(rows):
    return [list(r) for r in rows]


def matmul(a, b):
    return [[sum(a[i][k] * b[k][j] for k in range(4)) for j in range(4)] for i in range(4)]


def xform(p, m):
    v = [p[0], p[1], p[2], 1.0]
    return [sum(v[k] * m[k][j] for k in range(4)) for j in range(3)]


def xdir(d, m):
    v = [d[0], d[1], d[2], 0.0]
    return [sum(v[k] * m[k][j] for k in range(4)) for j in range(3)]


def inverse_affine(m):
    r = [[m[j][i] for j in range(3)] for i in range(3)]  # transpose of upper 3x3 (valid only for scaled-orthogonal)
    # general 3x3 inverse
    a = [[m[i][j] for j in range(3)] for i in range(3)]
    det = (a[0][0] * (a[1][1] * a[2][2] - a[1][2] * a[2][1]) - a[0][1] * (a[1][0] * a[2][2] - a[1][2] * a[2][0])
           + a[0][2] * (a[1][0] * a[2][1] - a[1][1] * a[2][0]))
    inv = [[0] * 3 for _ in range(3)]
    for i in range(3):
        for j in range(3):
            minor = [[a[x][y] for y in range(3) if y != i] for x in range(3) if x != j]
            inv[i][j] = ((-1) ** (i + j)) * (minor[0][0] * minor[1][1] - minor[0][1] * minor[1][0]) / det
    t = m[3][:3]
    it = [-sum(t[k] * inv[k][j] for k in range(3)) for j in range(3)]
    del r
    return [inv[0] + [0.0], inv[1] + [0.0], inv[2] + [0.0], it + [1.0]]


def georef_ecef_to_unreal(origin_llh):
    """Independent model of ACesiumGeoreference::ComputeEarthCenteredEarthFixedToUnrealTransformation."""
    o = llh_to_ecef(*origin_llh)
    e, n, u = enu_axes(o, True)
    s = mul(n, -1.0)
    # Unreal = ((p - o) . E, (p - o) . S, (p - o) . U) * 100
    rot = [[e[i] * 100, s[i] * 100, u[i] * 100, 0.0] for i in range(3)]
    t = [-dot(o, e) * 100, -dot(o, s) * 100, -dot(o, u) * 100, 1.0]
    return rot + [t]


def local_frame(ecef_to_unreal, anchor, georef, local_up=(0, 0, 1)):
    """Mirror of UGTSplatLibrary::MakeLocalFrame."""
    e, n, u = enu_axes(anchor, georef, local_up)
    s = mul(n, -1.0)
    l2e = mat([e[i] * 0.01 for i in range(3)] + [0.0] for _ in [0])
    l2e = [[x * 0.01 for x in e] + [0.0], [x * 0.01 for x in s] + [0.0], [x * 0.01 for x in u] + [0.0], list(anchor) + [1.0]]
    return matmul(l2e, ecef_to_unreal)


def yaw(deg):
    c, s = math.cos(math.radians(deg)), math.sin(math.radians(deg))
    # FRotationMatrix(FRotator(0, Yaw, 0)): X row = (cos, sin, 0), Y row = (-sin, cos, 0)
    return [[c, s, 0, 0], [-s, c, 0, 0], [0, 0, 1, 0], [0, 0, 0, 1]]


def scale(k):
    return [[k, 0, 0, 0], [0, k, 0, 0], [0, 0, k, 0], [0, 0, 0, 1]]


def reanchor(ecef_to_unreal, src_anchor, src_georef, src_up, src_heading, k, tgt_llh, tgt_heading):
    """Mirror of UGTSplatLibrary::ComputeReanchorTransform."""
    src = local_frame(ecef_to_unreal, src_anchor, src_georef, src_up)
    tgt = local_frame(ecef_to_unreal, llh_to_ecef(*tgt_llh), True)
    return matmul(matmul(matmul(inverse_affine(src), scale(k)), yaw(tgt_heading - src_heading)), tgt)


def close(a, b, tol):
    return all(abs(x - y) <= tol for x, y in zip(a, b))


FAILS = []


def check(name, ok, detail=""):
    print(("PASS " if ok else "FAIL ") + name + (("  " + detail) if detail else ""))
    if not ok:
        FAILS.append(name)


def run_case(label, src_anchor, src_georef, src_up, src_heading, k, tgt_llh, tgt_heading):
    g = georef_ecef_to_unreal(tgt_llh)  # booth missions put the georeference origin at the mission area
    m = reanchor(g, src_anchor, src_georef, src_up, src_heading, k, tgt_llh, tgt_heading)
    # Where Cesium puts a source point in Unreal before the actor transform: ECEF->Unreal of the georeference.
    place = lambda p: xform(xform(p, g), m)
    e, n, u = enu_axes(src_anchor, src_georef, src_up)
    tgt_ecef = llh_to_ecef(*tgt_llh)
    te, tn, tu = enu_axes(tgt_ecef, True)
    tgt_unreal = xform(tgt_ecef, g)
    # 1. anchor lands on the site
    a = place(src_anchor)
    check(label + ": anchor lands on target", close(a, tgt_unreal, 0.01), "err_cm=%.4f" % math.dist(a, tgt_unreal))
    # 2. source up -> target up, scaled by k (1 source unit up -> k m up)
    p_up = place(add(src_anchor, u))
    want = xform(add(tgt_ecef, mul(tu, k)), g)
    check(label + ": up maps to up, scaled", close(p_up, want, 0.05), "err_cm=%.4f" % math.dist(p_up, want))
    # 3. the source heading direction maps to the target heading direction
    hs = math.radians(src_heading)
    src_dir = add(mul(n, math.cos(hs)), mul(e, math.sin(hs)))  # compass: 0 = north, 90 = east
    ht = math.radians(tgt_heading)
    tgt_dir = add(mul(tn, math.cos(ht)), mul(te, math.sin(ht)))
    p_h = place(add(src_anchor, src_dir))
    want_h = xform(add(tgt_ecef, mul(tgt_dir, k)), g)
    check(label + ": heading maps to heading", close(p_h, want_h, 0.05), "err_cm=%.4f" % math.dist(p_h, want_h))
    # 4. handedness preserved (no mirror): det of the actor matrix's 3x3 > 0
    d = (m[0][0] * (m[1][1] * m[2][2] - m[1][2] * m[2][1]) - m[0][1] * (m[1][0] * m[2][2] - m[1][2] * m[2][0])
         + m[0][2] * (m[1][0] * m[2][1] - m[1][1] * m[2][0]))
    check(label + ": no mirror (det > 0)", d > 0, "det=%.3f k^3=%.3f" % (d, k ** 3))


def main():
    pad = (167.9236, -44.6733, 5.0)  # PETREL placeholder site (synthetic, unconfirmed)
    # Non-georeferenced stand-ins (ion "georeferenced": false): content near the Earth's centre, up axis is data.
    run_case("nongeo +Z up", [0.18, -0.18, -0.44], False, (0, 0, 1), 0.0, 10.0, pad, 0.0)
    run_case("nongeo +Y up, heading 90", [0.18, -0.18, -0.44], False, (0, 1, 0), 0.0, 10.0, pad, 90.0)
    run_case("nongeo -Y up, src heading 30", [120.0, -40.0, 900.0], False, (0, -1, 0), 30.0, 0.02, pad, 250.0)
    run_case("nongeo +X up", [5.0, 1.0, -2.0], False, (1, 0, 0), 0.0, 3.0, pad, 45.0)
    # A georeferenced capture (what Jake's new capture may be): San Francisco -> pad.
    run_case("georef SF -> pad", llh_to_ecef(-122.4484, 37.8029, 2.0), True, (0, 0, 1), 15.0, 1.0, pad, 200.0)
    print("\n%d failure(s)" % len(FAILS))
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main())
