"""Run cine_render.py over several shots and review them.

  python cine_run.py stills <id|prefix*> ... [--at 0.2,0.5,0.8] [--full]   preview stills (or full-res with --full) + one contact sheet
  python cine_run.py render <id|prefix*> ...                                 full frame sequences (resumable), then an mp4 per shot
  python cine_run.py encode <id> ...                                         mp4 from rendered frames only

Contact sheets: Saved/GroundTruth/Cinematic/review/<name>.jpg. Shot mp4s: Saved/GroundTruth/Cinematic/shots/<id>.mp4 (H.264, crf 14).
"""
import fnmatch
import json
import os
import subprocess
import sys
import time

from PIL import Image, ImageDraw, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.abspath(os.path.join(HERE, "..", "..", "..", ".."))
CINE = os.path.join(REPO, "Saved", "GroundTruth", "Cinematic")
BLENDER = r"C:\Program Files\Blender Foundation\Blender 5.3\blender.exe"


def shot_ids(patterns):
    shots = json.load(open(os.path.join(HERE, "shots.json"), encoding="utf-8-sig"))["shots"]
    ids = [s["id"] for s in shots if not s.get("skip")]
    out = []
    for p in patterns:
        out += [i for i in ids if fnmatch.fnmatch(i, p) and i not in out]
    return out, {s["id"]: s for s in shots}


def blender(args, log):
    t0 = time.time()
    with open(log, "a", encoding="utf-8") as f:
        r = subprocess.run([BLENDER, "-b", "--factory-startup", "--python-exit-code", "1", "-P", os.path.join(HERE, "cine_render.py"), "--"] + args,
                           stdout=f, stderr=subprocess.STDOUT)
    return r.returncode, time.time() - t0


def tail_errors(log):
    lines = open(log, encoding="utf-8", errors="replace").read().splitlines()
    err = [l for l in lines if "Error" in l or "Traceback" in l or l.startswith("  File")]
    return err[-6:]


def sheet(items, name, cols=2, w=960):
    if not items:
        return None
    h = w * 9 // 16
    rows = (len(items) + cols - 1) // cols
    im = Image.new("RGB", (cols * w, rows * h), (20, 20, 20))
    dr = ImageDraw.Draw(im)
    try:
        font = ImageFont.truetype("arial.ttf", 18)
    except Exception:
        font = ImageFont.load_default()
    for k, (label, path) in enumerate(items):
        x, y = (k % cols) * w, (k // cols) * h
        if os.path.exists(path):
            im.paste(Image.open(path).convert("RGB").resize((w, h)), (x, y))
        dr.rectangle([x, y, x + 8 + 10 * len(label), y + 24], fill=(0, 0, 0))
        dr.text((x + 4, y + 2), label, fill=(255, 255, 0), font=font)
    os.makedirs(os.path.join(CINE, "review"), exist_ok=True)
    p = os.path.join(CINE, "review", name + ".jpg")
    im.save(p, quality=85)
    return p


def encode(sid, fps=30, preview=False):
    d = os.path.join(CINE, "renders", sid + ("_preview" if preview else ""))
    od = os.path.join(CINE, "shots_preview" if preview else "shots")
    os.makedirs(od, exist_ok=True)
    out = os.path.join(od, sid + ".mp4")
    r = subprocess.run(["ffmpeg", "-y", "-loglevel", "error", "-framerate", str(fps), "-i", os.path.join(d, "f_%04d.png"),
                        "-c:v", "libx264", "-preset", "slow", "-crf", "14", "-pix_fmt", "yuv420p", out], capture_output=True, text=True)
    print("  encode", sid, "ok" if r.returncode == 0 else r.stderr[-400:], flush=True)
    return out


def main():
    mode = sys.argv[1]
    args = [a for a in sys.argv[2:] if not a.startswith("--")]
    full = "--full" in sys.argv
    at = [0.2, 0.5, 0.85]
    if "--at" in sys.argv:
        at = [float(x) for x in sys.argv[sys.argv.index("--at") + 1].split(",")]
        args = [a for a in args if a != sys.argv[sys.argv.index("--at") + 1]]
    ids, shots = shot_ids(args)
    log = os.path.join(CINE, "run.log")
    if mode == "stills":
        items = []
        for sid in ids:
            n = int(round(shots[sid]["seconds"] * shots[sid].get("fps", 30)))
            for t in at:
                f = max(1, min(n, int(round(t * n))))
                extra = [] if full else ["--preview"]
                rc, dt = blender([sid, "--still", str(f)] + extra, log)
                p = os.path.join(CINE, "renders", "_stills", f"{sid}_{f:04d}{'' if full else '_p'}.png")
                print(f"{sid} f{f}: rc {rc} {dt:.0f}s", flush=True)
                if rc != 0 or not os.path.exists(p):
                    print("   ", "\n    ".join(tail_errors(log)), flush=True)
                items.append((f"{sid} f{f}", p))
        name = ("sheet_" + "_".join(a.replace("*", "") for a in args))[:80]
        print("sheet", sheet(items, name, cols=len(at) if len(at) <= 3 else 2, w=960 if len(at) <= 2 else 640))
    elif mode in ("render", "animatic"):
        pv = mode == "animatic"
        for sid in ids:
            rc, dt = blender([sid] + (["--preview"] if pv else []), log)
            print(f"{sid}: rc {rc} in {dt / 60:.1f} min", flush=True)
            if rc != 0:
                print("   ", "\n    ".join(tail_errors(log)), flush=True)
                continue
            encode(sid, shots[sid].get("fps", 30), pv)
    elif mode == "encode":
        for sid in ids:
            encode(sid, shots[sid].get("fps", 30))


if __name__ == "__main__":
    main()
