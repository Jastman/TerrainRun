#!/usr/bin/env python3
"""Ground Truth WS7 (gt-look): Na Pali water check views (LOOK.md section 8.3). Offline; writes a wow-review views file.

Four Cesium-terrain views at the start of the coastal PETREL candidate line from LOOK.md section 7 (100 m offshore,
-159.65266 22.17906 to -159.63982 22.18481): 50 m and 120 m above the sea, looking ALONG the coast (the line's heading) and
INLAND (90 deg to the right of it, toward the cliffs and valleys). Plus, from the raster, the share of the frame that is sea,
land and sky (a ray per 16 px over a 1920x1080, 65 deg lens; sea = cells within 1 m of the raster's own sea level).
  python3 -B Scripts/look_napali_water_views.py [out.json]
"""
import json, math, os, sys
import numpy as np
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import look_wow_views as W

SEA = 13.79                       # ellipsoidal sea level of the Na Pali raster (LOOK.md section 7)
A = (-159.65266, 22.17906)
B = (-159.63982, 22.18481)


def frame_shares(g, x, y, eye, heading, pitch, fov=65.0, w=1920, h=1080, step=16):
    f = (w / 2) / math.tan(math.radians(fov / 2))
    sea = land = sky = 0
    hd, pt = math.radians(heading), math.radians(pitch)
    fwd = np.array([math.sin(hd) * math.cos(pt), math.cos(hd) * math.cos(pt), math.sin(pt)])
    right = np.array([math.cos(hd), -math.sin(hd), 0.0])
    up = np.cross(right, fwd)
    d = np.arange(5.0, 12000.0, 10.0)
    for py in range(step // 2, h, step):
        for px in range(step // 2, w, step):
            v = fwd * f + right * (px - w / 2) - up * (py - h / 2)
            v /= np.linalg.norm(v)
            X, Y, Z = x + v[0] * d, y + v[1] * d, eye + v[2] * d
            gz = g.sample(X, Y)
            hit = np.nonzero(~np.isnan(gz) & (gz >= Z))[0]
            if len(hit) == 0:
                sky += 1          # sky, or ground beyond the 12 km / outside the box
            elif gz[hit[0]] <= SEA + 1.0:
                sea += 1
            else:
                land += 1
    n = sea + land + sky
    return round(sea / n, 2), round(land / n, 2), round(sky / n, 2)


def main():
    out = sys.argv[1] if len(sys.argv) > 1 else os.path.join(W.LOOKDIR, "napali_water_views.json")
    g = W.Grid(os.path.join(W.RD, "napali_cwt_8km_10m.fobhgt"))
    x = (A[0] - g.west) * g.mlon
    y = (A[1] - g.south) * g.mlat
    along = math.degrees(math.atan2((B[0] - A[0]) * g.mlon, (B[1] - A[1]) * g.mlat)) % 360
    views = []
    for agl in (50.0, 120.0):
        for name, hdg in (("along", along), ("inland", (along + 90) % 360)):
            eye = SEA + agl
            pitch = -math.degrees(math.atan2(agl, 1500.0))     # look at the sea surface / foot of the coast about 1.5 km ahead
            b = math.radians(hdg)
            tx, ty = x + math.sin(b) * 1500, y + math.cos(b) * 1500
            tlon, tlat = g.to_lonlat(tx, ty)
            c = {"x": x, "y": y, "heading": hdg, "eye_m": eye}
            sea, land, sky = frame_shares(g, x, y, eye, hdg, pitch)
            views.append({"id": "w_%s_%dm" % (name, agl), "kind": name, "agl_m": agl, "lon": A[0], "lat": A[1], "height_m": eye,
                          "heading_deg": round(hdg, 1), "pitch_deg": round(pitch, 1), "fov_deg": 65.0,
                          "target": [round(tlon, 7), round(tlat, 7), SEA], "ground_m": SEA,
                          "frame_share_from_raster": {"sea": sea, "land": land, "sky_or_beyond": sky},
                          "sun": W.choose_lit_sun(g, c, A[1], A[0])})
            print(views[-1]["id"], "heading %.0f pitch %.1f sea %.2f land %.2f sky %.2f sun %s el %.0f" % (
                hdg, pitch, sea, land, sky, views[-1]["sun"]["utc"], views[-1]["sun"]["elevation_deg"]))
    doc = {"schema": "groundtruth.wowreview/1", "generator": "Scripts/look_napali_water_views.py", "fov_deg": 65.0,
           "sites": [{"id": "napali", "name": "Na Pali coast, Kauai (water check)", "raster": "napali_cwt_8km_10m.fobhgt",
                      "origin": [A[0], A[1], SEA], "note": "", "views": views}]}
    json.dump(doc, open(out, "w"), indent=1)
    print("wrote", out)


if __name__ == "__main__":
    main()
