"""East River water surface for TR-01 GLASS CANYON (real_lantern_manhattan), 2026-11-30.

  python -B Tools/river_water/gen_water.py [--mission real_lantern_manhattan] [--level-abs -34.10] [--half 3000] [--cell 100]

Writes Content/GroundTruthData/RiverWater/<mission>_water.glb: a flat grid at a constant ELLIPSOIDAL water level, in the mission's ENU mesh frame
(same origin, axes and glTF conventions as Tools/osm_landmarks/gen_hero.py, so Scripts/look_street_scene.py imports it the same way and the game
places it with a globe anchor at the mission origin snapped east-south-up). Each vertex's up value follows the earth's curvature
(Scripts/world_geo.frame_up_m), so the surface stays at the water level across the 6 km grid instead of rising about 0.7 m at its edges.
The level is 0.26 m above Cesium World Terrain's flat river surface (about -34.36 m in nyc_midtown_cwt_4800m_5m.fobhgt), so it covers the
terrain's blurry aerial imagery of the water; land (above about -33.5 m) stays above it. Picture only: the flight reads the baked rasters.
"""
import argparse
import json
import os
import sys

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, os.path.join(ROOT, "Scripts"))
sys.path.insert(0, os.path.join(ROOT, "Tools", "radar_floor"))
sys.path.insert(0, os.path.join(ROOT, "Tools", "osm_landmarks"))
import gen_landmarks as GL  # noqa: E402
import world_geo as wgeo  # noqa: E402
from rfloor import fobhgt, geo as rgeo  # noqa: E402


def main(argv=None):
    ap = argparse.ArgumentParser()
    ap.add_argument("--mission", default="real_lantern_manhattan")
    ap.add_argument("--level-abs", type=float, default=-34.10, help="water level, WGS84 ellipsoidal metres")
    ap.add_argument("--centre", type=float, nargs=2, default=(0.0, -1650.0), metavar=("EAST", "NORTH"), help="grid centre, ENU metres")
    ap.add_argument("--half", type=float, default=3000.0, help="half size of the grid, metres")
    ap.add_argument("--cell", type=float, default=100.0)
    ap.add_argument("--dem", default="nyc_midtown_cwt_4800m_5m.fobhgt", help="terrain raster in RadarFloor/real (reports the river height at the centre)")
    ap.add_argument("--out", default=os.path.join(ROOT, "Content", "GroundTruthData", "RiverWater"))
    a = ap.parse_args(argv)

    real = os.path.join(ROOT, "Content", "GroundTruthData", "RadarFloor", "real")
    hdr = json.load(open(os.path.join(real, a.mission, a.mission + "_floor.json")))
    o = hdr["mesh_origin"]
    terrain = fobhgt.read(os.path.join(real, a.dem))
    frame = rgeo.EnuFrame(o["lat"], o["lon"], o["height_m"])
    lat_c, lon_c, _ = frame.enu_to_llh(a.centre[0], a.centre[1], 0.0)
    river = float(terrain.sample(float(lon_c), float(lat_c)))

    n = int(round(2.0 * a.half / a.cell))
    es = a.centre[0] + np.linspace(-a.half, a.half, n + 1)
    ns = a.centre[1] + np.linspace(-a.half, a.half, n + 1)
    mesh = GL.Mesh()
    col = (0, 0, 255, 255)
    for j, nn in enumerate(ns):
        for i, ee in enumerate(es):
            up = float(wgeo.frame_up_m(a.level_abs, float(ee), float(nn), o["height_m"]))
            mesh.pos.append((float(ee), float(nn), up))
            mesh.nor.append((0.0, 0.0, 1.0))
            mesh.col.append(col)
            mesh.uv.append(((ee - es[0]) / 100.0, (nn - ns[0]) / 100.0))
    w = n + 1
    for j in range(n):
        for i in range(n):
            k = j * w + i
            mesh.idx += [k, k + 1, k + w + 1, k, k + w + 1, k + w]     # counter-clockwise seen from above (east, north, up)
    os.makedirs(a.out, exist_ok=True)
    glb = os.path.join(a.out, a.mission + "_water.glb")
    GL.write_glb(glb, mesh, "SM_GT_RiverWater_" + a.mission, "Procedural water surface; level from Cesium World Terrain (Cesium ion)")
    report = {"mission": a.mission, "level_abs_m": a.level_abs, "river_surface_cwt_abs_m": round(river, 3), "centre_enu_m": list(a.centre),
              "half_m": a.half, "cell_m": a.cell, "vertices": len(mesh.pos), "triangles": len(mesh.idx) // 3,
              "up_range_m": [round(min(p[2] for p in mesh.pos), 3), round(max(p[2] for p in mesh.pos), 3)]}
    with open(os.path.join(a.out, a.mission + "_water.json"), "w") as fh:
        json.dump(report, fh, indent=1)
    print(json.dumps(report, indent=1))
    return 0


if __name__ == "__main__":
    sys.exit(main())
