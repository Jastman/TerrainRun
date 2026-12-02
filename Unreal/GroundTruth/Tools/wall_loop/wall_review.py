"""Review helpers for a -GTWallCapture folder or a finished cut, so choosing shots never needs full frames (WALL_LOOP.md section 6 and 6a).

  python wall_review.py contact <capture dir>   one JPEG per state segment (Fly split into 20 s parts), 12 thumbnails 480 px wide, labelled
                                                 frame / state time / camera / SEEN, into <capture dir>/contact/
  python wall_review.py qc <capture dir>        frame QC (missing, black, blown-out, frozen; every 3rd frame) -> <capture dir>/qc.txt
  python wall_review.py qcvideo <file.mp4>      black and frozen spans of a finished cut (ffmpeg blackdetect/freezedetect) plus the loop seam
  python wall_review.py stills <file.mp4> t1 t2 ...   PNG stills of a cut at those seconds (cut points, loop seam), next to the file
"""
import csv
import json
import os
import subprocess
import sys

import numpy as np
from PIL import Image, ImageDraw, ImageFont


def rows(cdir):
    with open(os.path.join(cdir, "frames.csv"), encoding="utf-8") as f:
        return list(csv.DictReader(f))


def segments(rs):
    segs, cur = [], None
    for r in rs:
        key = (r["state"], r["serial"])
        if not cur or cur["key"] != key:
            cur = {"key": key, "state": r["state"], "rows": []}
            segs.append(cur)
        cur["rows"].append(r)
    out = []
    for s in segs:
        n = len(s["rows"])
        part = 600 if s["state"] == "Fly" else n  # 20 s at 30 fps
        for i in range(0, n, part):
            out.append({"state": s["state"], "rows": s["rows"][i:i + part], "part": i // part})
    return out


def contact(cdir):
    rs = rows(cdir)
    os.makedirs(os.path.join(cdir, "contact"), exist_ok=True)
    try:
        fnt = ImageFont.truetype(r"C:\Windows\Fonts\consola.ttf", 18)
    except OSError:
        fnt = ImageFont.load_default()
    for k, s in enumerate(segments(rs)):
        sel = [s["rows"][int(i)] for i in np.linspace(0, len(s["rows"]) - 1, min(12, len(s["rows"])))]
        tw, th = 480, 270
        sheet = Image.new("RGB", (tw * 4, (th + 26) * 3 + 34), (12, 14, 18))
        d = ImageDraw.Draw(sheet)
        first, last = s["rows"][0], s["rows"][-1]
        d.text((8, 6), f"{s['state']} part {s['part']}  frames {first['frame']}-{last['frame']}  state_t {float(first['state_t']):.1f}-{float(last['state_t']):.1f} s", font=fnt, fill=(230, 230, 230))
        for i, r in enumerate(sel):
            p = os.path.join(cdir, r["file"])
            x, y = (i % 4) * tw, 34 + (i // 4) * (th + 26)
            if os.path.exists(p):
                im = Image.open(p).convert("RGB")
                im.draft("RGB", (tw, th))
                sheet.paste(im.resize((tw, th), Image.BILINEAR), (x, y))
            seen = " SEEN" if r.get("seen") == "1" else ""
            d.text((x + 4, y + th + 3), f"f{r['frame']} t{float(r['state_t']):.1f} {r['cam']}{seen} agl{float(r['agl']):.0f}", font=fnt, fill=(255, 120, 120) if seen else (200, 210, 220))
        name = os.path.join(cdir, "contact", f"{k:02d}_{s['state']}_{s['part']}.jpg")
        sheet.save(name, quality=85)
        print(name)


def qc(cdir):
    rs = rows(cdir)
    cap = json.load(open(os.path.join(cdir, "capture.json"), encoding="utf-8")) if os.path.exists(os.path.join(cdir, "capture.json")) else {}
    report, prev, frozen_run = [], None, 0
    missing = [r["frame"] for r in rs if not os.path.exists(os.path.join(cdir, r["file"]))]
    report.append(f"capture: {cap.get('aircraft')} {cap.get('mission')} frames {len(rs)} (capture.json says {cap.get('frames')}, skipped busy {cap.get('skipped_busy')}, end '{cap.get('end')}')")
    report.append(f"missing files: {len(missing)}" + (f" (first {missing[:10]})" if missing else ""))
    bad = []
    size = None
    for r in rs[::3]:
        p = os.path.join(cdir, r["file"])
        if not os.path.exists(p):
            continue
        im = Image.open(p)
        size = size or im.size
        a = np.asarray(im.convert("L").resize((480, 270)), np.float32)
        mean, blown = a.mean(), (a > 250).mean()
        if mean < 8:
            bad.append(f"f{r['frame']} {r['state']} black (mean {mean:.1f})")
        if blown > 0.05:
            bad.append(f"f{r['frame']} {r['state']} blown out ({blown * 100:.0f} % at 250+)")
        if prev is not None and np.abs(a - prev).mean() < 0.15 and r["state"] == "Fly":
            frozen_run += 1
            if frozen_run == 3:
                bad.append(f"f{r['frame']} Fly frozen (no change across 9 frames)")
        else:
            frozen_run = 0
        prev = a
    report.append(f"frame size: {size}")
    by_state = {}
    for r in rs:
        by_state.setdefault(r["state"], 0)
        by_state[r["state"]] += 1
    report.append("frames per state: " + ", ".join(f"{k} {v} ({v / float(cap.get('fps', 30)):.1f} s)" for k, v in by_state.items()))
    seen = sum(1 for r in rs if r.get("seen") == "1")
    report.append(f"SEEN frames in Fly: {seen}")
    report.append(f"problems: {len(bad)}")
    report += ["  " + b for b in bad[:60]]
    open(os.path.join(cdir, "qc.txt"), "w", encoding="utf-8").write("\n".join(report) + "\n")
    print("\n".join(report[:12 + min(20, len(bad))]))


def qcvideo(path):
    r = subprocess.run(["ffmpeg", "-hide_banner", "-i", path, "-vf", "blackdetect=d=0.25:pix_th=0.06,freezedetect=n=0.002:d=0.6", "-an", "-f", "null", "-"], capture_output=True, text=True)
    lines = [l for l in r.stderr.splitlines() if "blackdetect" in l or "freeze_" in l]
    print(f"{path}: {len(lines)} black/freeze events")
    for l in lines[:40]:
        print("  " + l.split("]")[-1].strip())


def stills(path, times):
    base = os.path.splitext(path)[0]
    for t in times:
        out = f"{base}_t{float(t):06.2f}.png"
        subprocess.run(["ffmpeg", "-y", "-loglevel", "error", "-ss", str(t), "-i", path, "-frames:v", "1", "-vf", "scale=1280:-2", out], check=True)
        print(out)


if __name__ == "__main__":
    cmd = sys.argv[1]
    if cmd == "contact":
        contact(sys.argv[2])
    elif cmd == "qc":
        qc(sys.argv[2])
    elif cmd == "qcvideo":
        qcvideo(sys.argv[2])
    elif cmd == "stills":
        stills(sys.argv[2], sys.argv[3:])
    else:
        raise SystemExit(__doc__)
