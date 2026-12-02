"""Overhead planning map of a cinematic location: Sentinel-2 core image with hillshade, a 1 km ENU grid with labels, the peak
heights, and (for mission locations) the route, gates and relay. Used to place cameras and flight paths in shots.json.

  python cine_map.py <loc> [--mission <mission_id>] [--half <m>]   -> Saved/GroundTruth/Cinematic/maps/<loc>.jpg
"""
import argparse
import csv
import json
import os
import sys

import numpy as np
from PIL import Image, ImageDraw, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(os.path.dirname(HERE), "radar_floor"))
from rfloor import fobhgt, geo  # noqa: E402

REPO = os.path.abspath(os.path.join(HERE, "..", "..", "..", ".."))
DATA = os.path.join(REPO, "Saved", "GroundTruth", "Cinematic", "data")
CONTENT = os.path.join(REPO, "Unreal", "GroundTruth", "Content", "GroundTruthData")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("loc")
    ap.add_argument("--mission")
    ap.add_argument("--half", type=float, default=8000.0)
    ap.add_argument("--px", type=int, default=1100)
    ap.add_argument("--ce", type=float, default=0.0, help="map centre east (m)")
    ap.add_argument("--cn", type=float, default=0.0, help="map centre north (m)")
    ap.add_argument("--tag", default="")
    a = ap.parse_args()
    d = os.path.join(DATA, a.loc)
    meta = json.load(open(os.path.join(d, "location.json")))
    fr = geo.EnuFrame(meta["lat"], meta["lon"], 0.0)
    dem = fobhgt.read(os.path.join(d, "core.fobhgt"))
    img = Image.open(os.path.join(d, "core.png")).convert("RGB")
    cj = json.load(open(os.path.join(d, "core.json")))
    ih = cj["max_e"]
    px = a.px
    half = a.half
    # ENU sample grid -> lat/lon -> height and image colour
    s = np.linspace(-half, half, px)
    E, N = np.meshgrid(s + a.ce, s[::-1] + a.cn)
    lat, lon, _ = fr.enu_to_llh(E, N, np.zeros_like(E))
    fx = (lon - dem.west) / dem.dlon
    fy = (dem.north - lat) / dem.dlat
    xi = np.clip(fx.astype(int), 0, dem.cols - 1)
    yi = np.clip(fy.astype(int), 0, dem.rows - 1)
    Hm = dem.data[yi, xi]
    gy, gx = np.gradient(Hm, 2 * half / px)
    az, el = np.radians(315), np.radians(40)
    sl = np.arctan(np.hypot(gx, gy))
    asp = np.arctan2(-gx, gy)
    hs = np.clip(np.sin(el) * np.cos(sl) + np.cos(el) * np.sin(sl) * np.cos(az - asp), 0, 1)
    iu = np.clip(((E + ih) / (2 * ih) * img.width).astype(int), 0, img.width - 1)
    iv = np.clip(((ih - N) / (2 * ih) * img.height).astype(int), 0, img.height - 1)
    col = np.asarray(img, np.float32)[iv, iu] / 255.0
    out = np.clip(col * (0.45 + 0.85 * hs[..., None]) * 1.2, 0, 1)
    im = Image.fromarray((out * 255).astype(np.uint8))
    dr = ImageDraw.Draw(im)
    try:
        font = ImageFont.truetype("arial.ttf", 13)
    except Exception:
        font = ImageFont.load_default()

    def to_px(e, n):
        return (e - a.ce + half) / (2 * half) * px, (half - (n - a.cn)) / (2 * half) * px

    step = 500 if half <= 4500 else (1000 if half <= 9000 else 5000)
    for v in np.arange(np.ceil((a.ce - half) / step) * step, a.ce + half + 1, step):
        x, _ = to_px(v, a.cn)
        dr.line([(x, 0), (x, px)], fill=(200, 200, 200), width=1)
        dr.text((x + 2, 2), f"{v / 1000:+.1f}", fill=(255, 255, 0), font=font)
    for v in np.arange(np.ceil((a.cn - half) / step) * step, a.cn + half + 1, step):
        _, y = to_px(a.ce, v)
        dr.line([(0, y), (px, y)], fill=(200, 200, 200), width=1)
        dr.text((2, y + 2), f"{v / 1000:+.1f}", fill=(255, 255, 0), font=font)
    # local peaks: highest point in each 2 km block
    blk = int(px / (2 * half / (2000 if half > 4500 else 1000)))
    for by in range(0, px - blk + 1, blk):
        for bx in range(0, px - blk + 1, blk):
            sub = Hm[by:by + blk, bx:bx + blk]
            j = np.unravel_index(np.argmax(sub), sub.shape)
            y, x = by + j[0], bx + j[1]
            dr.ellipse([x - 2, y - 2, x + 2, y + 2], fill=(255, 60, 60))
            dr.text((x + 3, y - 6), f"{sub[j]:.0f}", fill=(255, 220, 220), font=font)
    if a.mission:
        rp = os.path.join(CONTENT, "RadarFloor", "real", a.mission, a.mission + "_route_profile.csv")
        rows = list(csv.DictReader(open(rp)))
        e, n, _ = fr.llh_to_enu(np.array([float(r["lat"]) for r in rows]), np.array([float(r["lon"]) for r in rows]), 0.0)
        dr.line([to_px(x, y) for x, y in zip(e, n)], fill=(0, 255, 255), width=3)
        sx, sy = to_px(e[0], n[0])
        dr.text((sx + 4, sy), "START", fill=(0, 255, 255), font=font)
        gp = os.path.join(CONTENT, "RadarFloor", "real", a.mission, a.mission + "_gates.json")
        if os.path.exists(gp):
            for g in json.load(open(gp))["gates"]:
                ge, gn, _ = fr.llh_to_enu(g["lat"], g["lon"], 0.0)
                x, y = to_px(ge, gn)
                dr.ellipse([x - 5, y - 5, x + 5, y + 5], outline=(255, 160, 0), width=2)
                dr.text((x + 6, y), f"G{g['id']} s{g['s_m']:.0f}", fill=(255, 160, 0), font=font)
        print("route length", rows[-1]["s_m"])
    dr.text((8, px - 20), f"{a.loc}  ENU km grid, x=east y=north, red = 2 km block peaks (ellipsoidal m)", fill=(255, 255, 255), font=font)
    os.makedirs(os.path.join(REPO, "Saved", "GroundTruth", "Cinematic", "maps"), exist_ok=True)
    p = os.path.join(REPO, "Saved", "GroundTruth", "Cinematic", "maps", a.loc + a.tag + ".jpg")
    im.save(p, quality=88)
    print(p, "height range", float(Hm.min()), float(Hm.max()))


if __name__ == "__main__":
    main()
