#!/usr/bin/env python3
"""Terrain Run booth helper: record each flight from the booth Mac's screen and publish score + video to the follow-up site.

Run it next to the game (Scripts/booth_launch_mac.sh) on the booth Mac:

    python3 Tools/followup/booth_followup.py                 # record + upload
    python3 Tools/followup/booth_followup.py --dry           # record, keep the mp4, upload nothing
    python3 Tools/followup/booth_followup.py --list          # show screen capture devices

How it works (no game rebuild): it follows the game log. On `GTFLOW state Brief -> Fly` it starts an ffmpeg screen capture; on
`Debrief -> Recap` it stops it, reads the new leaderboard row (the flight code is the one the Recap shows), then uploads the row and
the video to https://<site>/api/flight in 4 MB parts. A run that never reaches Recap (crash, walk away) is discarded.

Needs: ffmpeg (brew install ffmpeg), Screen Recording permission for the terminal running this, and the booth key in the BOOTH_KEY
environment variable or ~/.config/groundtruth/booth_key (read at run time only, never printed or logged). Run the game full screen so
the capture is only the game.
"""
import argparse, json, os, re, signal, subprocess, sys, tempfile, threading, time, urllib.request, urllib.error
from pathlib import Path

PART = 4_000_000            # must equal PART in Site/netlify/functions/flight.mjs
MAX_PARTS = 8
HOME = Path.home()
APP_SUPPORT = HOME / "Library/Containers/com.YourCompany.GroundTruth/Data"
DEFAULT_LOG = APP_SUPPORT / "Library/Logs/GroundTruth/GroundTruth.log"
DEFAULT_BOARD = APP_SUPPORT / "Library/Application Support/Epic/GroundTruth/Saved/GroundTruth/Leaderboard/leaderboard.tsv"
STATE_RE = re.compile(r"GTFLOW state (\w+) -> (\w+)")


def log(msg):
    print(time.strftime("%H:%M:%S"), msg, flush=True)


def booth_key():
    key = os.environ.get("BOOTH_KEY", "").strip()
    if not key:
        f = HOME / ".config/groundtruth/booth_key"
        if f.is_file():
            key = f.read_text().strip()
    return key


def screen_index():
    """Index of the first 'Capture screen' avfoundation device."""
    out = subprocess.run(["ffmpeg", "-hide_banner", "-f", "avfoundation", "-list_devices", "true", "-i", ""], capture_output=True, text=True).stderr
    for line in out.splitlines():
        m = re.search(r"\[(\d+)\] Capture screen", line)
        if m:
            return m.group(1)
    return None


class Recorder:
    def __init__(self, args):
        self.args, self.proc, self.path = args, None, None

    def start(self):
        if self.proc:
            self.discard()
        a = self.args
        self.path = Path(tempfile.mkdtemp(prefix="terrainrun_")) / "flight.mp4"
        if a.test_pattern:
            src = ["-re", "-f", "lavfi", "-i", "testsrc2=size=1280x720:rate=30"]
        else:
            idx = a.screen or screen_index()
            if idx is None:
                log("No screen capture device found. Run with --list.")
                return
            src = ["-f", "avfoundation", "-framerate", "30", "-capture_cursor", "0", "-i", f"{idx}:none"]
        cmd = ["ffmpeg", "-hide_banner", "-loglevel", "error", "-y", *src,
               "-vf", "scale=1280:-2,format=yuv420p", "-c:v", "libx264", "-preset", "veryfast", "-crf", "26",
               "-maxrate", "1200k", "-bufsize", "2400k", "-t", "210", "-movflags", "+faststart", str(self.path)]   # -t: never more than 3.5 min (~31 MB at 1.2 Mbps)
        self.proc = subprocess.Popen(cmd, stdin=subprocess.PIPE, stderr=subprocess.PIPE)
        log(f"recording started -> {self.path}")

    def stop(self):
        """Stop gracefully (q on stdin lets ffmpeg finish the file). Returns the mp4 path or None."""
        if not self.proc:
            return None
        p, path = self.proc, self.path
        self.proc = None
        try:
            p.stdin.write(b"q"); p.stdin.flush()
            p.wait(timeout=20)
        except Exception:
            p.send_signal(signal.SIGINT)
            try:
                p.wait(timeout=10)
            except Exception:
                p.kill()
        if path.is_file() and path.stat().st_size > 0:
            log(f"recording stopped ({path.stat().st_size / 1e6:.1f} MB)")
            return path
        err = p.stderr.read().decode("utf8", "replace")[-300:] if p.stderr else ""
        log(f"recording produced no file. {err.strip()}")
        return None

    def discard(self):
        path = self.stop()
        if path:
            path.unlink(missing_ok=True)
            log("recording discarded")


def last_row(board):
    """Newest leaderboard row as a dict, or None. Columns: aircraft, initials, points, flight_seconds, seen_seconds, code, day."""
    try:
        lines = [l for l in Path(board).read_text().splitlines() if l and not l.startswith("#")]
    except OSError:
        return None
    if not lines:
        return None
    f = lines[-1].split("\t")
    if len(f) < 7:
        return None
    try:
        return {"aircraft": f[0], "initials": f[1], "points": int(f[2]), "flightSeconds": float(f[3]), "seenSeconds": float(f[4]), "code": f[5].lower(), "day": int(f[6])}
    except ValueError:
        return None


def call(site, key, method, path, data, content_type, retries=4):
    req = urllib.request.Request(site.rstrip("/") + path, data=data, method=method,
                                 headers={"Authorization": f"Bearer {key}", "Content-Type": content_type, "User-Agent": "terrainrun-booth"})
    for attempt in range(retries):
        try:
            with urllib.request.urlopen(req, timeout=60) as r:
                return r.status
        except urllib.error.HTTPError as e:
            if e.code in (400, 401, 413):
                raise RuntimeError(f"{method} {path.split('?')[0]} refused ({e.code})")
            err = e
        except Exception as e:
            err = e
        time.sleep(2 * (attempt + 1))
    raise RuntimeError(f"{method} {path.split('?')[0]} failed: {err}")


def publish(args, key, row, mp4):
    code = row["code"]
    meta = dict(row)
    call(args.site, key, "POST", "/api/flight", json.dumps(meta).encode(), "application/json")
    log(f"score uploaded for {code.upper()} ({row['initials']} {row['points']})")
    if not mp4:
        return
    size = mp4.stat().st_size
    parts = -(-size // PART)
    if parts > MAX_PARTS:
        log(f"video is {size / 1e6:.1f} MB, over the {MAX_PARTS * PART / 1e6:.0f} MB limit: score only")
        return
    with open(mp4, "rb") as fh:
        for n in range(parts):
            call(args.site, key, "PUT", f"/api/flight?code={code}&part={n}", fh.read(PART), "application/octet-stream")
    meta.update(videoParts=parts, videoBytes=size)
    call(args.site, key, "POST", "/api/flight", json.dumps(meta).encode(), "application/json")
    log(f"video live for {code.upper()} ({parts} part(s))")
    mp4.unlink(missing_ok=True)


def follow(path):
    """Yield new lines of the log; reopen when the game starts a new log file."""
    fh, ino = None, None
    while True:
        try:
            st = os.stat(path)
        except OSError:
            time.sleep(0.5); continue
        if fh is None or st.st_ino != ino or st.st_size < fh.tell():
            if fh:
                fh.close()
            fh, ino = open(path, "r", errors="replace"), st.st_ino
            if ino is not None and not getattr(follow, "first", False):
                fh.seek(0, os.SEEK_END); follow.first = True   # first open: only new lines
        line = fh.readline()
        if line:
            yield line
        else:
            time.sleep(0.15)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--site", default="https://terrainrun.netlify.app")
    ap.add_argument("--log", default=str(DEFAULT_LOG), help="game log to follow")
    ap.add_argument("--board", default=str(DEFAULT_BOARD), help="leaderboard.tsv")
    ap.add_argument("--screen", help="avfoundation screen index (default: first screen)")
    ap.add_argument("--dry", action="store_true", help="record and keep the mp4, upload nothing")
    ap.add_argument("--list", action="store_true", help="list capture devices and exit")
    ap.add_argument("--test-pattern", action="store_true", help="record an ffmpeg test pattern instead of the screen (for testing)")
    args = ap.parse_args()

    if args.list:
        subprocess.run(["ffmpeg", "-hide_banner", "-f", "avfoundation", "-list_devices", "true", "-i", ""]); return
    key = booth_key()
    if not key and not args.dry:
        sys.exit("No booth key. Set BOOTH_KEY or put it in ~/.config/groundtruth/booth_key (or use --dry).")

    rec, last_code = Recorder(args), None
    log(f"following {args.log}; site {args.site}{' (dry)' if args.dry else ''}")
    try:
        for line in follow(args.log):
            m = STATE_RE.search(line)
            if not m:
                continue
            a, b = m.groups()
            if b == "Fly":
                rec.start()
            elif a == "Debrief" and b == "Recap":
                mp4 = rec.stop()
                time.sleep(1.0)                      # the board row is written on this transition
                row = last_row(args.board)
                if not row or row["code"] == last_code:
                    log("no new leaderboard row; discarding")
                    if mp4: mp4.unlink(missing_ok=True)
                    continue
                last_code = row["code"]
                if args.dry:
                    log(f"dry run: {row['code'].upper()} {row['initials']} {row['points']}, video {mp4}")
                    continue
                threading.Thread(target=lambda r=row, v=mp4: _safe(args, key, r, v), daemon=True).start()
            elif b == "Wall" and rec.proc:
                rec.discard()                        # flight ended without a result
    except KeyboardInterrupt:
        pass
    finally:
        rec.discard()


def _safe(args, key, row, mp4):
    try:
        publish(args, key, row, mp4)
    except Exception as e:
        log(f"upload failed for {row['code'].upper()}: {e}")   # the mp4 is kept in its temp folder for a manual retry
        if mp4: log(f"video kept at {mp4}")


if __name__ == "__main__":
    main()
