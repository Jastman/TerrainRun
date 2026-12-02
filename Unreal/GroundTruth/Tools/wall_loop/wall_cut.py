"""Turn wall_edl.json into the finished videos with ffmpeg (no NLE). Docs/GroundTruth/WALL_LOOP.md section 6.

  python wall_cut.py wall_edl.json [--only wall] [--preview]   (--preview: 960x540, fast, for checking cut points)

EDL (paths relative to the EDL file):
  "fps", "width", "height"                  output frame
  "captures": {"petrel": "<capture dir>"}   -GTWallCapture folders (frames/f_NNNNNN.png)
  "videos":   {"ops": "<file.mp4>"}         rendered beats (wall_ops.py)
  "grade": {"contrast", "saturation", "gamma", "grain", "vignette", "bloom"}   one look over every location; subtle
  "clips": [{"id", "src": "petrel" | "ops", "in", "out" (capture frame index or video seconds), "speed": 1.0, "xfade": 0.0 (seconds blended into the previous clip), "note"}]
  "outputs": {"wall": {"file", "clips": [ids], "fade_in": 0.0, "fade_out": 1.0}, ...}

Every clip is rendered to a graded intermediate (cache keyed by its settings, so re-cuts are fast), then joined with hard cuts or xfades.
The Wall loop is silent (the game plays mus_menu under it); outputs may name an "audio" file to mux.
"""
import argparse
import hashlib
import json
import os
import subprocess
import sys


def run(cmd):
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode != 0:
        sys.stderr.write(" ".join(cmd) + "\n" + r.stderr[-3000:] + "\n")
        raise SystemExit("ffmpeg failed")
    return r


def probe_duration(path):
    r = run(["ffprobe", "-v", "error", "-show_entries", "format=duration", "-of", "default=nw=1:nk=1", path])
    return float(r.stdout.strip())


def grade_filter(gr, w, h):
    f = [f"scale={w}:{h}:flags=lanczos:force_original_aspect_ratio=increase", f"crop={w}:{h}"]
    eq = []
    for k in ("contrast", "saturation", "gamma"):
        if k in gr:
            eq.append(f"{k}={gr[k]}")
    if eq:
        f.append("eq=" + ":".join(eq))
    chain = ",".join(f)
    bloom = float(gr.get("bloom", 0))
    if bloom > 0:
        chain += f",split[a][b];[b]curves=all='0/0 0.7/0.05 1/1',gblur=sigma={max(4, w / 160):.1f}[g];[a][g]blend=all_mode=screen:all_opacity={bloom}"
    if gr.get("vignette"):
        chain += ",vignette=angle=PI/7"
    if gr.get("grain", 0):
        chain += f",noise=alls={int(gr['grain'])}:allf=t"
    return chain


def render_clip(edl, base, clip, w, h, fps, cache, preview):
    src = clip["src"]
    speed = float(clip.get("speed", 1.0))
    gr = edl.get("grade", {}) if clip.get("grade", True) else {}
    key = hashlib.sha1(json.dumps([clip, gr, w, h, fps, edl["captures"].get(src), edl.get("videos", {}).get(src)], sort_keys=True).encode()).hexdigest()[:12]
    out = os.path.join(cache, f"{clip['id']}_{key}.mp4")
    if os.path.exists(out):
        return out
    vf = grade_filter(gr, w, h)
    if speed != 1.0:
        vf = f"setpts=PTS/{speed}," + vf
    enc = ["-c:v", "libx264", "-preset", "ultrafast" if preview else "medium", "-crf", "24" if preview else "10", "-pix_fmt", "yuv420p", "-r", str(fps), "-an"]
    if src in edl.get("captures", {}):
        cdir = os.path.join(base, edl["captures"][src])
        cap = json.load(open(os.path.join(cdir, "capture.json"), encoding="utf-8")) if os.path.exists(os.path.join(cdir, "capture.json")) else {}
        ext = cap.get("ext", "png")
        cap_fps = cap.get("fps", fps)
        a, b = int(clip["in"]), int(clip["out"])
        cmd = ["ffmpeg", "-y", "-loglevel", "error", "-framerate", str(cap_fps), "-start_number", str(a), "-i", os.path.join(cdir, "frames", f"f_%06d.{ext}"),
               "-frames:v", str(b - a), "-vf", vf] + enc + [out]
    else:
        vid = os.path.join(base, edl["videos"][src])
        a, b = float(clip["in"]), float(clip["out"])
        cmd = ["ffmpeg", "-y", "-loglevel", "error", "-ss", f"{a:.3f}", "-t", f"{b - a:.3f}", "-i", vid, "-vf", vf] + enc + [out]
    print(f"  clip {clip['id']}: {src} {clip['in']}..{clip['out']} x{speed}", flush=True)
    run(cmd)
    return out


def join(parts, xfades, out, fps, fade_in, fade_out, audio, preview, w, h):
    durs = [probe_duration(p) for p in parts]
    inputs = []
    for p in parts:
        inputs += ["-i", p]
    # One timebase and frame rate for every input, so concat and xfade can be chained.
    norm = "".join(f"[{i}:v]setpts=PTS-STARTPTS,fps={fps},settb=AVTB[s{i}];" for i in range(len(parts)))
    if all(x <= 0 for x in xfades[1:]):
        fc = norm + "".join(f"[s{i}]" for i in range(len(parts))) + f"concat=n={len(parts)}:v=1:a=0[v]"
        total = sum(durs)
    else:
        fc, prev, t = norm, "[s0]", durs[0]
        for i in range(1, len(parts)):
            x = max(0.0, xfades[i])
            if x > 0:
                fc += f"{prev}[s{i}]xfade=transition=fade:duration={x:.3f}:offset={t - x:.3f},settb=AVTB[x{i}];"
                t += durs[i] - x
            else:
                fc += f"{prev}[s{i}]concat=n=2:v=1:a=0,settb=AVTB[x{i}];"
                t += durs[i]
            prev = f"[x{i}]"
        fc = fc + f"{prev}null[v]"
        total = t
    post = []
    if fade_in > 0:
        post.append(f"fade=t=in:st=0:d={fade_in}")
    if fade_out > 0:
        post.append(f"fade=t=out:st={total - fade_out:.3f}:d={fade_out}")
    if post:
        fc = fc[:-len("[v]")] + "[v0];[v0]" + ",".join(post) + "[v]"   # fc always ends with the [v] label here
    cmd = ["ffmpeg", "-y", "-loglevel", "error"] + inputs
    if audio:
        cmd += ["-i", audio]
    cmd += ["-filter_complex", fc, "-map", "[v]"]
    if audio:
        cmd += ["-map", f"{len(parts)}:a", "-c:a", "aac", "-b:a", "192k", "-shortest"]
    else:
        cmd += ["-an"]
    vbr = ["-crf", "26", "-preset", "veryfast"] if preview else ["-crf", "17", "-preset", "slow", "-maxrate", "45M" if w >= 3840 else "20M", "-bufsize", "90M"]
    cmd += ["-c:v", "libx264", "-profile:v", "high", "-pix_fmt", "yuv420p", "-r", str(fps)] + vbr + ["-movflags", "+faststart", out]
    run(cmd)
    return total


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("edl")
    ap.add_argument("--only", default="")
    ap.add_argument("--preview", action="store_true")
    args = ap.parse_args()
    edl = json.load(open(args.edl, encoding="utf-8"))
    base = os.path.dirname(os.path.abspath(args.edl))
    fps = edl.get("fps", 30)
    w, h = (960, 540) if args.preview else (edl.get("width", 3840), edl.get("height", 2160))
    cache = os.path.join(base, "cache_preview" if args.preview else "cache")
    os.makedirs(cache, exist_ok=True)
    clips = {c["id"]: c for c in edl["clips"]}
    for name, o in edl["outputs"].items():
        if args.only and name != args.only:
            continue
        ids = o["clips"]
        print(f"{name}: {len(ids)} clips", flush=True)
        parts = [render_clip(edl, base, clips[i], w, h, fps, cache, args.preview) for i in ids]
        xf = [float(clips[i].get("xfade", 0)) for i in ids]
        out = os.path.join(base, o["file"] if not args.preview else "preview_" + o["file"])
        os.makedirs(os.path.dirname(out) or ".", exist_ok=True)
        audio = os.path.join(base, o["audio"]) if o.get("audio") else None
        total = join(parts, xf, out, fps, float(o.get("fade_in", 0)), float(o.get("fade_out", 0)), audio, args.preview, w, h)
        print(f"  -> {out} ({total:.2f} s)", flush=True)


if __name__ == "__main__":
    main()
