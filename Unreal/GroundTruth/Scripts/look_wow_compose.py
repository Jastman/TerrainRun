#!/usr/bin/env python3
"""Ground Truth WS7 (gt-look): compose the WOW REVIEW contact sheets and index (Docs/GroundTruth/LOOK.md section 8).

  python3 -B Scripts/look_wow_compose.py <WowReview/<stamp> folder>

Per site: <folder>/sheet_<site>.png, three views as rows, Cesium World Terrain + Bing on the left, Google Photorealistic 3D
Tiles on the right, each picture scaled to 960x540 (no other change: no crop, grade or retouch), a caption with the site
name and the one-line note, and per view the camera (lat, lon, height above ground, heading), the sun used and the load
state at capture. Notes come from <folder>/notes.json ({"<site>": {"wow": n, "note": "..."}}) when present.
Also <folder>/index.html listing the sites with notes and thumbnails. Missing pictures are drawn as a labelled grey box.
"""
import html
import json
import os
import sys

from PIL import Image, ImageDraw, ImageFont

TW, TH = 960, 540
PAD = 16
VARIANTS = (("cwt", "Cesium World Terrain + Bing imagery (as in the game)"), ("google", "Google Photorealistic 3D Tiles (picture only)"))


def font(size):
    for p in ("/System/Library/Fonts/Supplemental/Arial.ttf", "/System/Library/Fonts/Helvetica.ttc", "/Library/Fonts/Arial.ttf"):
        if os.path.exists(p):
            try:
                return ImageFont.truetype(p, size)
            except OSError:
                pass
    return ImageFont.load_default()


def wrap(draw, text, f, width):
    words, lines, cur = text.split(), [], ""
    for w in words:
        t = (cur + " " + w).strip()
        if draw.textlength(t, font=f) > width and cur:
            lines.append(cur)
            cur = w
        else:
            cur = t
    if cur:
        lines.append(cur)
    return lines


def main(folder):
    views = json.load(open(os.path.join(folder, "wow_views.json")))
    notes_path = os.path.join(folder, "notes.json")
    notes = json.load(open(notes_path)) if os.path.exists(notes_path) else {}
    F_T, F_N, F_S = font(34), font(22), font(17)
    rows = []
    for site in views["sites"]:
        sid = site["id"]
        sdir = os.path.join(folder, sid)
        n = notes.get(sid, {})
        note = n.get("note", "(no note yet)")
        wow = n.get("wow")
        title = site["name"] + ("   wow %s/5" % wow if wow else "")
        W = PAD * 3 + TW * 2
        probe = Image.new("RGB", (10, 10))
        dprobe = ImageDraw.Draw(probe)
        note_lines = wrap(dprobe, note, F_N, W - 2 * PAD)
        head_h = PAD + 44 + 30 * len(note_lines) + 34
        row_h = TH + 52
        H = head_h + row_h * len(site["views"]) + PAD
        sheet = Image.new("RGB", (W, H), (18, 20, 23))
        d = ImageDraw.Draw(sheet)
        d.text((PAD, PAD), title, font=F_T, fill=(240, 240, 240))
        y = PAD + 46
        for line in note_lines:
            d.text((PAD, y), line, font=F_N, fill=(215, 205, 170))
            y += 30
        for i, (_, label) in enumerate(VARIANTS):
            d.text((PAD + i * (TW + PAD), y + 4), label, font=F_N, fill=(150, 190, 230))
        y = head_h
        thumbs = []
        status = []
        for v in site["views"]:
            for i, (var, _) in enumerate(VARIANTS):
                x = PAD + i * (TW + PAD)
                png = os.path.join(sdir, "%s_%s.png" % (var, v["id"]))
                meta_p = os.path.join(sdir, "%s_%s.json" % (var, v["id"]))
                meta = json.load(open(meta_p)) if os.path.exists(meta_p) else None
                if os.path.exists(png):
                    im = Image.open(png).convert("RGB").resize((TW, TH), Image.LANCZOS)
                    sheet.paste(im, (x, y))
                else:
                    d.rectangle([x, y, x + TW, y + TH], fill=(60, 60, 60))
                    d.text((x + 20, y + 20), "not captured yet (the %s run has not reached this view)" % var, font=F_N, fill=(230, 230, 230))
                if meta:
                    st = "loaded 100%%, waited %.0f s" % meta["wait_s"] if meta["settled"] else \
                        "NOT fully loaded: %.1f%% after %.0f s" % (meta["load_progress_pct"], meta["wait_s"])
                    if meta.get("load_failures"):
                        st += "; load failures: " + ", ".join(meta["load_failures"][:3])
                    st += "; %.1f ms/frame" % meta["avg_frame_ms"]
                    status.append((sid, v["id"], var, meta["settled"], meta["load_progress_pct"], meta.get("load_failures", [])))
                else:
                    st = "no capture record"
                h_used = v.get("height_cwt_m", v["height_m"]) if var == "cwt" else v["height_m"]
                cam = "%s  %.5f, %.5f  %d m above ground (eye %.0f m ellipsoidal), heading %03d, FOV %d" % (
                    v["id"], v["lat"], v["lon"], round(h_used - v["ground_m"]), h_used, v["heading_deg"], v["fov_deg"])
                sun = "sun %s, %.0f deg high, %+.0f deg off the heading" % (v["sun"]["utc"], v["sun"]["elevation_deg"], v["sun"]["bearing_off_heading_deg"])
                d.text((x, y + TH + 4), cam, font=F_S, fill=(200, 200, 200))
                d.text((x, y + TH + 25), sun + "  |  " + st, font=F_S, fill=(170, 170, 170) if (meta and meta["settled"]) else (240, 150, 120))
                thumbs.append(os.path.relpath(png, folder))
            y += row_h
        out = os.path.join(folder, "sheet_%s.png" % sid)
        sheet.save(out, optimize=True)
        small = sheet.resize((W // 4, H // 4), Image.LANCZOS)
        small.save(os.path.join(folder, "thumb_%s.png" % sid))
        rows.append((site, note, wow, status))
    # index
    parts = ["<!doctype html><meta charset='utf-8'><title>Wow review</title>",
             "<style>body{background:#121417;color:#ddd;font:15px -apple-system,Helvetica,sans-serif;margin:24px}"
             "h1{font-weight:600}.s{display:flex;gap:18px;margin:18px 0;border-top:1px solid #333;padding-top:14px}"
             ".s img{width:480px;border:1px solid #333}.n{max-width:760px}.w{color:#e8c66a;font-weight:600}a{color:#8cc4ff}"
             "small{color:#999}</style>",
             "<h1>Ground Truth wow review</h1><p>Real tiles only: Cesium World Terrain + Bing imagery (left) and Google "
             "Photorealistic 3D Tiles as the picture only (right). No retouching or grading; sun position and auto exposure "
             "only. Views chosen from the held terrain rasters (Scripts/look_wow_views.py). Credits are on each picture.</p>"]
    for site, note, wow, status in rows:
        sid = site["id"]
        bad = [s for s in status if not s[3]]
        parts.append("<div class='s'><a href='sheet_%s.png'><img src='thumb_%s.png'></a><div class='n'><h2>%s</h2>"
                     "<p class='w'>%s</p><p>%s</p><p><small>%d of %d pictures captured; %d not fully loaded at capture. "
                     "Pictures: %s</small></p></div></div>" % (
                         sid, sid, html.escape(site["name"]), ("wow %s/5" % wow) if wow else "", html.escape(note), len(status),
                         2 * len(site["views"]), len(bad),
                         " ".join("<a href='%s/%s_%s.png'>%s %s</a>" % (sid, var, v["id"], var, v["id"])
                                  for v in site["views"] for var, _ in VARIANTS)))
    with open(os.path.join(folder, "index.html"), "w") as f:
        f.write("\n".join(parts))
    print("composed %d sheets + index.html in %s" % (len(rows), folder))


if __name__ == "__main__":
    main(sys.argv[1])
