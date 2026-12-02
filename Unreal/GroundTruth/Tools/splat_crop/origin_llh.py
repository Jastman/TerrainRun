#!/usr/bin/env python3 -I
"""Longitude/latitude/ellipsoid height of a point given in a 3D Tiles root-transform's local East-North-Up frame.

  python3 -B -I origin_llh.py --tileset <dir>/tileset.json --enu 0 -5 453.5

The crop tool prints origin_enu_m for each cropped asset; this turns that into the source-origin LLH that
FGTSplatTargetConfig.SourceOriginLonLatHeight needs. Offline, no network, no token.
"""
import argparse
import gzip
import json
import math

A = 6378137.0
F = 1 / 298.257223563
E2 = F * (2 - F)


def enu_to_llh(transform16, e, n, u):
    m = transform16  # column-major 4x4; first three columns are east, north, up
    x = [m[0] * e + m[4] * n + m[8] * u + m[12],
         m[1] * e + m[5] * n + m[9] * u + m[13],
         m[2] * e + m[6] * n + m[10] * u + m[14]]
    lon = math.atan2(x[1], x[0])
    p = math.hypot(x[0], x[1])
    lat = math.atan2(x[2], p * (1 - E2))
    h = 0.0
    for _ in range(10):
        nn = A / math.sqrt(1 - E2 * math.sin(lat) ** 2)
        h = p / math.cos(lat) - nn
        lat = math.atan2(x[2], p * (1 - E2 * nn / (nn + h)))
    return math.degrees(lon), math.degrees(lat), h


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--tileset", required=True)
    ap.add_argument("--enu", type=float, nargs=3, required=True, metavar=("E", "N", "U"))
    a = ap.parse_args()
    raw = open(a.tileset, "rb").read()
    if raw[:2] == b"\x1f\x8b":
        raw = gzip.decompress(raw)
    ts = json.loads(raw)
    lon, lat, h = enu_to_llh(ts["root"]["transform"], *a.enu)
    print(json.dumps({"lon_deg": lon, "lat_deg": lat, "height_m": h}))


if __name__ == "__main__":
    main()
