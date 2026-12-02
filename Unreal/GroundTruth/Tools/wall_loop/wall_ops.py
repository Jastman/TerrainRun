"""Beat 2 of the Wall loop (Docs/GroundTruth/WALL_LOOP.md section 3a): the mission-ops display, rendered purely by code.

Reads the baked mission data read-only (Content/GroundTruthData/RadarFloor/real/<mission>/: ground and floor rasters, route, gates, radar)
and Config/missions.json (pin label, display name), and draws per frame: hillshaded terrain, the radar sweep revealing what the radar
sees at the route's hug height (red = seen, cool = hidden), the route drawing in along its length with its gates, the callsign, a
countdown and small data readouts. Frames pipe to ffmpeg. Deterministic: everything is a function of the frame time.

  python wall_ops.py --mission real_lantern_manhattan --out ops.mp4 [--seconds 7 --fps 30 --width 3840 --height 2160]

Palette: the Wall UI tokens (Source/GroundTruth/UI/GTUITokens.h). Fonts: the UI's font slots (Content/GroundTruthData/UI/Fonts), else the
engine placeholders the game itself falls back to. No film names, no ILLUSTRATIVE/fictional copy: only the game's own mission labels and numbers.
"""
import argparse
import json
import math
import os
import struct
import subprocess
import sys

import numpy as np
from PIL import Image, ImageDraw, ImageFilter, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
PROJECT = os.environ.get("GT_PROJECT") or os.path.normpath(os.path.join(HERE, "..", ".."))
UE_FONTS = r"C:\Program Files\Epic Games\UE_5.8\Engine\Content\Slate\Fonts"

NIGHT = (0x07, 0x0B, 0x10)
AMBER = (0xFF, 0xB1, 0x3B)
CYAN = (0x3F, 0xE0, 0xD2)
RED = (0xFF, 0x4A, 0x57)
TEXT = (0xE1, 0xEA, 0xF1)
LABEL = (0xA6, 0xB8, 0xC6)


def smooth(a, b, t):
    """Smoothstep from a to b."""
    if b == a:
        return 1.0 if t >= b else 0.0
    x = min(1.0, max(0.0, (t - a) / (b - a)))
    return x * x * (3 - 2 * x)


def read_fobhgt(path):
    with open(path, "rb") as f:
        data = f.read()
    if data[:7] != b"FOBHGT1":
        raise SystemExit(f"{path}: not FOBHGT1")
    cols, rows = struct.unpack_from("<II", data, 8)
    arr = np.frombuffer(data, dtype="<f4", count=cols * rows, offset=48).reshape(rows, cols).astype(np.float64)
    return arr


def font(slot, size):
    slots = {
        "display": (["BigShouldersDisplay-ExtraBold.ttf", "BigShouldersDisplay-Bold.ttf"], "Roboto-BoldCondensed.ttf"),
        "mono": (["IBMPlexMono-Medium.ttf", "IBMPlexMono-Regular.ttf"], "DroidSansMono.ttf"),
        "sans": (["IBMPlexSans-Regular.ttf"], "Roboto-Regular.ttf"),
    }
    files, placeholder = slots[slot]
    for name in files:
        p = os.path.join(PROJECT, "Content", "GroundTruthData", "UI", "Fonts", name)
        if os.path.exists(p):
            return ImageFont.truetype(p, size)
    for p in (os.path.join(UE_FONTS, placeholder), r"C:\Windows\Fonts\bahnschrift.ttf"):
        if os.path.exists(p):
            return ImageFont.truetype(p, size)
    return ImageFont.load_default()


def hillshade(z, cell_e, cell_n, az_deg=315.0, alt_deg=40.0, zfactor=1.6):
    dzdx = np.gradient(z, axis=1) / cell_e
    dzdy = -np.gradient(z, axis=0) / cell_n  # row 0 = north
    slope = np.arctan(zfactor * np.hypot(dzdx, dzdy))
    aspect = np.arctan2(dzdy, -dzdx)
    az = math.radians(360.0 - az_deg + 90.0)
    alt = math.radians(alt_deg)
    hs = np.sin(alt) * np.cos(slope) + np.cos(alt) * np.sin(slope) * np.cos(az - aspect)
    return np.clip(hs, 0, 1)


def load_mission(mission_id):
    base = os.path.join(PROJECT, "Content", "GroundTruthData", "RadarFloor", "real", mission_id)
    meta = json.load(open(os.path.join(base, f"{mission_id}_floor.json"), encoding="utf-8"))
    ground = read_fobhgt(os.path.join(base, meta["files"]["ground"]))
    floor = read_fobhgt(os.path.join(base, meta["files"]["floor"]))
    gates = []
    gp = os.path.join(base, f"{mission_id}_gates.json")
    if os.path.exists(gp):
        gates = json.load(open(gp, encoding="utf-8")).get("gates", [])
    missions = json.load(open(os.path.join(PROJECT, "Config", "missions.json"), encoding="utf-8"))
    entry = next((m for m in missions["missions"] if m["mission_id"] == mission_id), {})
    return meta, ground, floor, gates, entry


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--mission", default="real_lantern_manhattan")
    ap.add_argument("--out", required=True)
    ap.add_argument("--seconds", type=float, default=7.0)
    ap.add_argument("--fps", type=float, default=30.0)
    ap.add_argument("--width", type=int, default=3840)
    ap.add_argument("--height", type=int, default=2160)
    ap.add_argument("--still", type=float, default=None, help="write one PNG at this time instead of a video")
    args = ap.parse_args()

    W, H = args.width, args.height
    S = H / 2160.0  # layout scale (designed at 3840x2160)
    meta, ground, floor, gates, entry = load_mission(args.mission)
    g = meta["grid"]
    rows, cols = ground.shape
    west, east, south, north = g["west"], g["east"], g["south"], g["north"]
    agl = float(meta["route"]["agl_m"])
    route = meta["route"]["polyline_lonlat"]
    radar = meta["radar"]

    def lonlat_to_rc(lon, lat):
        return (north - lat) / (north - south) * (rows - 1), (lon - west) / (east - west) * (cols - 1)

    # Crop window (raster cells): 16:9 around the route and the radar with a margin. It may run past the raster; outside is night.
    rr = np.array([lonlat_to_rc(p[0], p[1]) for p in route])
    rad_r, rad_c = lonlat_to_rc(radar["lon"], radar["lat"])
    r0, r1 = rr[:, 0].min(), rr[:, 0].max()
    c0, c1 = rr[:, 1].min(), rr[:, 1].max()
    if 0 <= rad_r < rows and 0 <= rad_c < cols:
        r0, r1, c0, c1 = min(r0, rad_r), max(r1, rad_r), min(c0, rad_c), max(c1, rad_c)
    cr, cc = (r0 + r1) / 2, (c0 + c1) / 2
    aspect = (W / H) * (g["cell_m_north"] / g["cell_m_east"])
    half_h = max((r1 - r0) * 0.5 * 1.3, (c1 - c0) * 0.5 * 1.3 / aspect, rows * 0.08)
    half_w = half_h * aspect
    cc -= half_w * 0.18  # leave the left third for the readouts: push the map right
    crop = (cr - half_h, cc - half_w, cr + half_h, cc + half_w)  # r0, c0, r1, c1

    def rc_to_px(r, c, zoom=1.0):
        x = (c - crop[1]) / (crop[3] - crop[1]) * W
        y = (r - crop[0]) / (crop[2] - crop[0]) * H
        return (x - W / 2) * zoom + W / 2, (y - H / 2) * zoom + H / 2

    # Static layers at output resolution: bilinear samples of the raster at every pixel centre; outside the raster is masked.
    py_, px_ = np.mgrid[0:H, 0:W].astype(np.float32)
    samp_r = crop[0] + (py_ + 0.5) / H * (crop[2] - crop[0])
    samp_c = crop[1] + (px_ + 0.5) / W * (crop[3] - crop[1])
    inside = ((samp_r >= 0) & (samp_r <= rows - 1) & (samp_c >= 0) & (samp_c <= cols - 1)).astype(np.float32)
    r_i = np.clip(np.floor(samp_r).astype(np.int32), 0, rows - 2)
    c_i = np.clip(np.floor(samp_c).astype(np.int32), 0, cols - 2)
    fr = np.clip(samp_r - r_i, 0, 1)
    fc = np.clip(samp_c - c_i, 0, 1)
    del py_, px_

    def resample(arr):
        a = arr.astype(np.float32)
        v00 = a[r_i, c_i]; v01 = a[r_i, c_i + 1]; v10 = a[r_i + 1, c_i]; v11 = a[r_i + 1, c_i + 1]
        return (v00 * (1 - fc) + v01 * fc) * (1 - fr) + (v10 * (1 - fc) + v11 * fc) * fr

    hs = hillshade(ground, g["cell_m_east"], g["cell_m_north"])
    seen = (ground + agl > floor).astype(np.float32)  # red where the radar sees the aircraft at the hug height
    hs_px = resample(hs)
    seen_px = np.clip(resample(seen), 0, 1)
    zrel = resample(ground)
    zn = (zrel - np.percentile(zrel, 2)) / max(1.0, np.percentile(zrel, 98) - np.percentile(zrel, 2))
    zn = np.clip(zn, 0, 1)

    edge = np.clip(np.minimum.reduce([samp_r + 20, samp_c + 20, rows + 19 - samp_r, cols + 19 - samp_c]) / 20.0, 0, 1)  # soft raster edge
    base = np.empty((H, W, 3), np.float32)
    shade = (0.18 + 0.82 * hs_px) * (0.55 + 0.45 * zn)
    for k, (lo, hi) in enumerate(((10, 120), (16, 150), (24, 170))):  # night blue-grey terrain
        base[..., k] = lo + (hi - lo) * shade
    red = np.array(RED, np.float32)
    cool = np.array((40, 120, 150), np.float32)
    base *= (inside * edge)[..., None]
    seen_px *= inside
    over = (seen_px[..., None] * red + (1 - seen_px[..., None]) * cool) * (inside * edge)[..., None]
    # Contour-ish grid lines every 1/12 of the frame.
    yy, xx = np.mgrid[0:H, 0:W].astype(np.float32)
    grid = ((np.mod(xx, W / 16) < 2 * S) | (np.mod(yy, H / 9) < 2 * S)).astype(np.float32)
    rx, ry = rc_to_px(rad_r, rad_c)
    ang = np.arctan2(yy - ry, xx - rx)  # -pi..pi
    dist = np.hypot(xx - rx, yy - ry)

    # Route in pixels and its cumulative length.
    pts = [rc_to_px(r, c) for r, c in rr]
    seg = [math.hypot(pts[i + 1][0] - pts[i][0], pts[i + 1][1] - pts[i][1]) for i in range(len(pts) - 1)]
    cum = np.concatenate([[0], np.cumsum(seg)])
    gate_px = [rc_to_px(*lonlat_to_rc(gt["lon"], gt["lat"])) for gt in gates if "lon" in gt]
    gate_frac = []
    for gx, gy in gate_px:
        d = [math.hypot(px - gx, py - gy) for px, py in pts]
        gate_frac.append(cum[int(np.argmin(d))] / max(1.0, cum[-1]))

    f_disp = font("display", int(150 * S))
    f_mono = font("mono", int(40 * S))
    f_mono_s = font("mono", int(30 * S))
    f_big = font("display", int(220 * S))
    callsign = entry.get("aircraft_id", meta.get("aircraft_id", ""))
    pin = entry.get("pin_label", "")
    place = entry.get("display_name", "")
    length_m = float(meta["route"]["length_m"])
    start = meta["mission_points"]["start"]

    nframes = int(round(args.seconds * args.fps))
    proc = None
    if args.still is None:
        cmd = ["ffmpeg", "-y", "-loglevel", "error", "-f", "rawvideo", "-pix_fmt", "rgb24", "-s", f"{W}x{H}", "-r", str(args.fps), "-i", "-",
               "-c:v", "libx264", "-preset", "slow", "-crf", "12", "-pix_fmt", "yuv420p", "-movflags", "+faststart", args.out]
        proc = subprocess.Popen(cmd, stdin=subprocess.PIPE)
    frames = [int(round(args.still * args.fps))] if args.still is not None else range(nframes)
    T = args.seconds
    for fi in frames:
        t = fi / args.fps
        u = t / T
        # Terrain wipes in top to bottom in the first 0.6 s.
        wipe = np.clip((yy / H - (smooth(0, 0.6, t) * 1.2 - 0.1)) / -0.1, 0, 1) if t < 0.7 else 1.0
        # Radar sweep: one and a half turns from 0.3 s, with a 70-degree fading trail; what it has passed stays lit at 55 %.
        sweep_a = -math.pi / 2 + (t - 0.3) / 3.2 * 2 * math.pi
        rel = np.mod(sweep_a - ang, 2 * math.pi)
        trail = np.clip(1 - rel / math.radians(70), 0, 1) ** 2 if t > 0.3 else np.zeros_like(ang)
        covered = (rel <= (sweep_a + math.pi / 2)) if (sweep_a + math.pi / 2) < 2 * math.pi else np.ones_like(ang, bool)
        lit = np.where(covered, 0.55, 0.0) if t > 0.3 else 0.0
        a = np.clip(lit + 0.45 * trail, 0, 1) * smooth(0.3, 0.8, t)
        frame = base * (0.35 + 0.65 * smooth(0.0, 0.5, t))
        frame = frame * (1 - 0.55 * a[..., None]) + over * (0.55 * a[..., None])
        frame += grid[..., None] * np.array(CYAN, np.float32) * 0.10
        frame += (trail * smooth(0.3, 0.8, t))[..., None] * np.array(CYAN, np.float32) * 0.22 * np.clip(1 - dist / (W * 0.9), 0, 1)[..., None]
        frame *= wipe if np.isscalar(wipe) else wipe[..., None]
        # Vignette.
        frame *= (1 - 0.35 * ((xx / W - 0.5) ** 2 + (yy / H - 0.5) ** 2) * 2.2)[..., None]
        img = Image.fromarray(np.clip(frame, 0, 255).astype(np.uint8), "RGB")

        # Route drawing in (1.0 s to 5.2 s) with a glow.
        prog = smooth(1.0, 5.2, t)
        lay = Image.new("RGBA", (W, H), (0, 0, 0, 0))
        dr = ImageDraw.Draw(lay)
        if prog > 0:
            target = prog * cum[-1]
            k = int(np.searchsorted(cum, target))
            path = pts[:max(1, k)]
            if k < len(pts) and k > 0:
                f = (target - cum[k - 1]) / max(1e-6, seg[k - 1])
                path = pts[:k] + [(pts[k - 1][0] + (pts[k][0] - pts[k - 1][0]) * f, pts[k - 1][1] + (pts[k][1] - pts[k - 1][1]) * f)]
            if len(path) >= 2:
                glow = Image.new("RGBA", (W // 4, H // 4), (0, 0, 0, 0))
                ImageDraw.Draw(glow).line([(x / 4, y / 4) for x, y in path], fill=AMBER + (160,), width=max(2, int(10 * S)))
                glow = glow.filter(ImageFilter.GaussianBlur(6 * S)).resize((W, H), Image.BILINEAR)
                lay = Image.alpha_composite(lay, glow)
                dr = ImageDraw.Draw(lay)
                dr.line(path, fill=AMBER + (255,), width=max(2, int(7 * S)), joint="curve")
                hx, hy = path[-1]
                rr_ = 14 * S
                dr.ellipse([hx - rr_, hy - rr_, hx + rr_, hy + rr_], fill=(255, 255, 255, 255))
            for (gx, gy), gf in zip(gate_px, gate_frac):
                if gf <= prog:
                    gr = 22 * S
                    dr.ellipse([gx - gr, gy - gr, gx + gr, gy + gr], outline=CYAN + (230,), width=max(2, int(4 * S)))
        # Radar mark.
        rm = 26 * S * (1 + 0.15 * math.sin(t * 6))
        dr.ellipse([rx - rm, ry - rm, rx + rm, ry + rm], outline=RED + (255,), width=max(2, int(5 * S)))
        dr.ellipse([rx - 8 * S, ry - 8 * S, rx + 8 * S, ry + 8 * S], fill=RED + (255,))
        # Start and goal marks.
        for key, col in (("start", CYAN), ("goal", AMBER)):
            p = meta["mission_points"].get(key)
            if p:
                px, py = rc_to_px(*lonlat_to_rc(p["lon"], p["lat"]))
                s = 18 * S
                dr.rectangle([px - s, py - s, px + s, py + s], outline=col + (255,), width=max(2, int(4 * S)))
        img = Image.alpha_composite(img.convert("RGBA"), lay)
        # A slow, constant push-in on the map (not the text): 1.00 -> 1.07 over the beat, so the display never sits still.
        z = 1.0 + 0.07 * u
        if z > 1.0001:
            cw, ch = W / z, H / z
            img = img.resize((W, H), Image.BICUBIC, box=((W - cw) / 2, (H - ch) / 2, (W + cw) / 2, (H + ch) / 2))

        # Text: left scrim, callsign, mission label, readouts, countdown.
        txt = Image.new("RGBA", (W, H), (0, 0, 0, 0))
        td = ImageDraw.Draw(txt)
        ta = int(255 * smooth(0.5, 1.1, t))
        if ta > 0:
            scrim = np.zeros((H, W // 2), np.float32)
            scrim[:] = np.linspace(0.75, 0.0, W // 2)[None, :]
            sc = Image.fromarray((scrim * ta).astype(np.uint8), "L")
            dark = Image.new("RGBA", (W // 2, H), NIGHT + (255,))
            dark.putalpha(sc)
            txt.paste(dark, (0, 0))
            x0 = int(120 * S)
            td.text((x0, int(150 * S)), pin.upper(), font=f_mono, fill=LABEL + (ta,))
            td.text((x0, int(210 * S)), callsign.upper(), font=f_big, fill=AMBER + (ta,))
            td.text((x0, int(450 * S)), place, font=f_mono, fill=TEXT + (ta,))
            lines = [
                ("START", f"{abs(start['lat']):.4f}{'N' if start['lat'] >= 0 else 'S'}  {abs(start['lon']):.4f}{'E' if start['lon'] >= 0 else 'W'}"),
                ("ROUTE", f"{length_m * prog:,.0f} m"),
                ("HUG", f"{agl:.0f} m AGL"),
                ("GATES", f"{len(gate_px)}"),
            ]
            y = int(1500 * S)
            for k_, v_ in lines:
                td.text((x0, y), k_, font=f_mono_s, fill=LABEL + (ta,))
                td.text((x0 + int(220 * S), y), v_, font=f_mono_s, fill=TEXT + (ta,))
                y += int(62 * S)
            # Legend.
            lx, ly = W - int(760 * S), H - int(200 * S)
            td.rectangle([lx, ly, lx + int(40 * S), ly + int(40 * S)], fill=RED + (ta,))
            td.text((lx + int(60 * S), ly), "SEEN", font=f_mono_s, fill=TEXT + (ta,))
            td.rectangle([lx + int(300 * S), ly, lx + int(340 * S), ly + int(40 * S)], fill=(40, 120, 150, ta))
            td.text((lx + int(360 * S), ly), "HIDDEN", font=f_mono_s, fill=TEXT + (ta,))
            # Countdown to the launch (the cut to the flight).
            remain = max(0.0, T - t)
            cd = f"T-00:{int(math.ceil(remain - 1e-6)):02d}"
            td.text((W - int(120 * S), int(150 * S)), cd, font=f_disp, fill=TEXT + (ta,), anchor="ra")
            td.text((W - int(120 * S), int(110 * S)), "LAUNCH", font=f_mono_s, fill=LABEL + (ta,), anchor="ra")
        img = Image.alpha_composite(img, txt).convert("RGB")
        # Last 4 frames: a short flash into the hard cut.
        if T - t < 4 / args.fps:
            img = Image.blend(img, Image.new("RGB", (W, H), (255, 255, 255)), 0.25)
        if proc:
            proc.stdin.write(img.tobytes())
        else:
            img.save(args.out)
        if fi % 30 == 0:
            print(f"ops frame {fi}/{nframes}", file=sys.stderr, flush=True)
    if proc:
        proc.stdin.close()
        if proc.wait() != 0:
            raise SystemExit("ffmpeg failed")
    print(f"wrote {args.out}")


if __name__ == "__main__":
    main()
