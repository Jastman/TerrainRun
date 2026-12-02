#!/usr/bin/env python3
r"""Terrain Run booth helper: record each flight from the booth machine's screen and publish score + video to the follow-up site.

Runs on the booth Mac or Windows PC next to the packaged game:

    python3 Tools/followup/booth_followup.py                 # record + upload
    python3 Tools/followup/booth_followup.py --dry           # record, keep the mp4, upload nothing
    python3 Tools/followup/booth_followup.py --list          # show screen capture devices
    python3 Tools/followup/booth_followup.py --backfill all  # upload score rows already on the board (or a comma list of codes), then exit

Scripts/booth_launch_mac.sh / booth_launch_win.ps1 start it in the background; without it no QR works. Its log: Mac
~/Library/Logs/TerrainRun/booth_followup.log, Windows %LOCALAPPDATA%\TerrainRun\booth_followup.log. Only one copy runs at a time (lock file
in the queue folder: Mac ~/Library/Application Support/TerrainRun, Windows %LOCALAPPDATA%\TerrainRun).

How it works (no game rebuild): it follows the game log. On `GTFLOW state ... -> Fly` it starts an ffmpeg screen capture; on
`Debrief -> Recap` it stops it, reads the leaderboard row whose code matches this session's code from the log (`Flow: session .. (code XXXXXX) started`), then queues the row and
the video for https://<site>/api/flight (4 MB parts). The queue (pending.json, recordings/ beside it) survives restarts and is retried every
60 s until it uploads, so a network drop only delays the QR page. A run that never reaches Recap (crash, walk away) is discarded. If the
screen capture fails (no Screen Recording permission), the score still uploads without a video.

Needs: Python 3.8+, ffmpeg on PATH (Mac: brew install ffmpeg, plus Screen Recording permission for the terminal running this; Windows:
winget install Gyan.FFmpeg), and the booth key in the BOOTH_KEY environment variable or ~/.config/groundtruth/booth_key (Windows:
%USERPROFILE%\.config\groundtruth\booth_key; read at run time only, never printed or logged). Without ffmpeg flights upload score only.
Run the game full screen so the capture is only the game (Windows captures the whole desktop unless --screen WxH+X+Y is given).
"""
import argparse, json, os, re, shutil, signal, subprocess, sys, tempfile, threading, time, urllib.request, urllib.error
from pathlib import Path

PART = 4_000_000            # must equal PART in Site/netlify/functions/flight.mjs
MAX_PARTS = 8
HOME = Path.home()
WINDOWS = sys.platform == "win32"
if WINDOWS:
    import msvcrt
    LOCALAPPDATA = Path(os.environ.get("LOCALAPPDATA") or HOME / "AppData/Local")
    # Development packages (Update-And-Build.ps1 -Package) write Saved\ beside the exe; Shipping ones write %LOCALAPPDATA%\GroundTruth\Saved.
    # [Gemini GEM-OPS] parents[4] resolves <RepoRoot> from Unreal/GroundTruth/Tools/followup/booth_followup.py (was parents[2]).
    LOG_CANDIDATES = [Path(__file__).resolve().parents[4] / "Saved/Packaged/GroundTruth-Win/Windows/GroundTruth/Saved/Logs/GroundTruth.log",
                      LOCALAPPDATA / "GroundTruth/Saved/Logs/GroundTruth.log"]
    DEFAULT_BOARD = None                     # derived from the log: <Saved>/GroundTruth/Leaderboard/leaderboard.tsv
    DEFAULT_STATE = LOCALAPPDATA / "TerrainRun"
else:
    import fcntl
    APP_SUPPORT = HOME / "Library/Containers/com.YourCompany.GroundTruth/Data"
    LOG_CANDIDATES = [APP_SUPPORT / "Library/Logs/GroundTruth/GroundTruth.log"]
    DEFAULT_BOARD = APP_SUPPORT / "Library/Application Support/Epic/GroundTruth/Saved/GroundTruth/Leaderboard/leaderboard.tsv"
    DEFAULT_STATE = HOME / "Library/Application Support/TerrainRun"
NO_WINDOW = 0x08000000 if WINDOWS else 0     # CREATE_NO_WINDOW: ffmpeg must not pop a console at the booth
# Every flight (crashed and timed-out too) is also written to flights.tsv beside the board; the board holds completed flights only.
FLIGHTS_NAME = "flights.tsv"
STATE_RE = re.compile(r"GTFLOW state (\w+) -> (\w+)")
SESSION_RE = re.compile(r"Flow: session \S+ \(code (\w+)\) started")   # logged at every session start, before Fly
BOARD_RE = re.compile(r"Flow: leaderboard (?:loaded, \d+ rows \((.+?leaderboard\.tsv)\)|row added .* saved to (.+?leaderboard\.tsv))")
# Upload queue, outside the game's sandbox (this script is not sandboxed). TERRAINRUN_STATE_DIR overrides it (tests).
STATE_DIR = Path(os.environ.get("TERRAINRUN_STATE_DIR") or DEFAULT_STATE)
RETRY_SECONDS = 60
MAX_AGE_SECONDS = 5 * 24 * 3600   # give up on a queued flight after 5 days


def log(msg):
    print(time.strftime("%H:%M:%S"), msg, flush=True)


def booth_key():
    key = os.environ.get("BOOTH_KEY", "").strip()
    if not key:
        f = HOME / ".config/groundtruth/booth_key"
        if f.is_file():
            try:
                key = f.read_text(encoding="utf-8-sig").strip()   # -sig: Notepad may save a BOM
            except OSError:
                key = ""
    return key


def key_issue(key):
    """# [Gemini GEM-R2] Validate booth key shape (never returns or logs the key value) to catch 1-byte Ctrl+V control-char pastes before sending malformed HTTP headers."""
    if not key:
        return "missing"
    if any(ord(c) < 0x21 or ord(c) > 0x7E for c in key):
        return f"contains control/non-ASCII character(s) (len={len(key)}; likely a broken Ctrl+V paste in PowerShell)"
    if len(key) < 8:
        return f"too short (len={len(key)}, expected >= 8 chars)"
    return None


def _key_file_mtime():
    """Return mtime of booth_key file (0 if missing) so uploader wakes immediately when Setup-TerrainRun rewrites it."""
    try:
        return (HOME / ".config/groundtruth/booth_key").stat().st_mtime
    except OSError:
        return 0.0


def write_status(code, state, detail=""):
    """# [Gemini GEM-31] Write live upload_status.json for in-game Recap() feedback without exposing secrets."""
    try:
        STATE_DIR.mkdir(parents=True, exist_ok=True)
        tmp = STATE_DIR / "upload_status.tmp"
        payload = {"code": (code or "").upper(), "state": state, "detail": detail, "updatedAt": time.time()}
        tmp.write_text(json.dumps(payload), encoding="utf-8")
        os.replace(tmp, STATE_DIR / "upload_status.json")
    except Exception:
        pass


_last_auth_problem = False


def default_log():
    """First game log that exists (newest if several), else the first candidate (followed once the game creates it)."""
    found = [p for p in LOG_CANDIDATES if p.is_file()]
    return max(found, key=lambda p: p.stat().st_mtime) if found else LOG_CANDIDATES[0]


def board_beside_log(log_path):
    """Windows: the log is <Saved>/Logs/GroundTruth.log and the board <Saved>/GroundTruth/Leaderboard/leaderboard.tsv."""
    return Path(log_path).parent.parent / "GroundTruth/Leaderboard/leaderboard.tsv"


def screen_index():
    """Index of the first 'Capture screen' avfoundation device."""
    out = subprocess.run(["ffmpeg", "-hide_banner", "-f", "avfoundation", "-list_devices", "true", "-i", ""], capture_output=True, text=True).stderr
    for line in out.splitlines():
        m = re.search(r"\[(\d+)\] Capture screen", line)
        if m:
            return m.group(1)
    return None


def game_window_region():
    """Windows: client-area rectangle (WxH, x, y) of the visible game window (Unreal's 'UnrealWindow' class), or None.
    Used so the recording shows only the game, not the whole desktop. Needs the window on screen, not minimised and not covered."""
    try:
        import ctypes
        from ctypes import wintypes
        u = ctypes.windll.user32
        u.SetProcessDPIAware()                       # physical pixels, to match gdigrab on a 100% display
        found = []
        cb = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)(lambda h, _: (found.append(h) if u.IsWindowVisible(h) and not u.IsIconic(h) and _cls(u, h) == "UnrealWindow" else None) or True)
        u.EnumWindows(cb, 0)
        for h in found:
            rc, pt = wintypes.RECT(), wintypes.POINT(0, 0)
            u.GetClientRect(h, ctypes.byref(rc)); u.ClientToScreen(h, ctypes.byref(pt))
            w, ht = rc.right & ~1, rc.bottom & ~1    # even sizes for yuv420p
            if w >= 320 and ht >= 240:
                return f"{w}x{ht}", str(pt.x), str(pt.y)
    except Exception as e:
        log(f"game window lookup failed ({e}): recording the whole desktop")
    return None


def _cls(u, h):
    import ctypes
    buf = ctypes.create_unicode_buffer(64)
    u.GetClassNameW(h, buf, 64)
    return buf.value


class Recorder:
    def __init__(self, args):
        self.args, self.proc, self.path = args, None, None

    def start(self):
        if self.proc:
            self.discard()
        a = self.args
        self.path = Path(tempfile.mkdtemp(prefix="terrainrun_")) / "flight.mp4"
        if not shutil.which("ffmpeg"):
            log("ffmpeg not found on PATH: this flight uploads score only (Mac: brew install ffmpeg; Windows: winget install Gyan.FFmpeg).")
            return
        if a.test_pattern:
            src = ["-re", "-f", "lavfi", "-i", "testsrc2=size=1280x720:rate=30"]
        elif WINDOWS:
            src = ["-f", "gdigrab", "-framerate", "30", "-draw_mouse", "0"]
            m = re.fullmatch(r"(\d+x\d+)\+(-?\d+)\+(-?\d+)", a.screen or "")
            region = (m.groups() if m else None) or (None if getattr(a, "desktop", False) else game_window_region())
            if region:
                src += ["-video_size", region[0], "-offset_x", region[1], "-offset_y", region[2]]
                log(f"recording region {region[0]} at {region[1]},{region[2]}")
            else:
                log("game window not found (or --desktop): recording the whole desktop")
            src += ["-i", "desktop"]
        else:
            idx = a.screen or screen_index()
            if idx is None:
                log("No screen capture device found. Run with --list.")
                return
            src = ["-f", "avfoundation", "-framerate", "30", "-capture_cursor", "0", "-i", f"{idx}:none"]
        cmd = ["ffmpeg", "-hide_banner", "-loglevel", "error", "-y", *src,
               "-vf", "scale=1280:-2,format=yuv420p", "-r", "30", "-c:v", "libx264", "-profile:v", "high", "-level", "4.0", "-preset", "veryfast", "-crf", "26",   # -r 30 + -level 4.0: gdigrab's 1/1000000 timebase made x264 write level 6.2, which iPhones refuse to play
               "-maxrate", "1200k", "-bufsize", "2400k", "-t", "210", "-movflags", "+faststart", str(self.path)]   # -t: never more than 3.5 min (~31 MB at 1.2 Mbps)
        try:
            self.proc = subprocess.Popen(cmd, stdin=subprocess.PIPE, stderr=subprocess.PIPE, creationflags=NO_WINDOW)
        except OSError as e:
            log(f"could not start ffmpeg ({e}): this flight uploads score only")
            return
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
            try:
                if WINDOWS:
                    p.terminate()                    # no SIGINT for a console-less child on Windows
                else:
                    p.send_signal(signal.SIGINT)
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


def row_for_code(board, code):
    """Newest leaderboard row whose flight code is `code`, as a dict, or None. Columns: aircraft, initials, points, flight_seconds, seen_seconds, code, day.
    Matching on the code the game logged for THIS session (not just the last line) stops an old row being published with a new video."""
    if not code:
        return None
    for row in reversed(board_rows(board)):
        if row["code"] == code.lower():
            return row
    return None


def board_rows(board):
    """Every parseable row of the ranked board, then of flights.tsv (file order, so the newest row for a code comes last)."""
    rows = []
    for p in (Path(board), Path(board).with_name(FLIGHTS_NAME)):
        try:
            lines = [l for l in p.read_text(encoding="utf-8", errors="replace").splitlines() if l and not l.startswith("#")]
        except OSError:
            continue
        for line in lines:
            f = line.split("\t")
            if len(f) < 7:
                continue
            try:
                rows.append({"aircraft": f[0], "initials": f[1], "points": int(f[2]), "flightSeconds": float(f[3]), "seenSeconds": float(f[4]), "code": f[5].lower(), "day": int(f[6])})
            except ValueError:
                pass
    return rows


# ---- durable upload queue: pending.json lists {row, mp4, queuedAt}; recordings live in STATE_DIR/recordings until uploaded ----
_qlock = threading.Lock()
_wake = threading.Event()


def _pending_path():
    return STATE_DIR / "pending.json"


def _load_pending():
    try:
        items = json.loads(_pending_path().read_text())
        return items if isinstance(items, list) else []
    except (OSError, ValueError):
        return []


def _save_pending(items):
    STATE_DIR.mkdir(parents=True, exist_ok=True)
    tmp = _pending_path().with_suffix(".tmp")
    tmp.write_text(json.dumps(items, indent=1))
    os.replace(tmp, _pending_path())


def enqueue(row, mp4=None):
    """Queue a flight for upload (replaces an older entry with the same code; keeps its recording if this one has none)."""
    keep = None
    if mp4:
        rec_dir = STATE_DIR / "recordings"
        rec_dir.mkdir(parents=True, exist_ok=True)
        keep = rec_dir / f"{row['code']}.mp4"
        shutil.move(str(mp4), keep)
        shutil.rmtree(Path(mp4).parent, ignore_errors=True)   # the recorder's temp folder
    with _qlock:
        items = _load_pending()
        for it in items:
            if it["row"]["code"] == row["code"] and not keep:
                keep = it.get("mp4")
        items = [it for it in items if it["row"]["code"] != row["code"]]
        items.append({"row": row, "mp4": str(keep) if keep else None, "queuedAt": time.time()})
        _save_pending(items)
    write_status(row["code"], "queued", "Queued for upload")
    log(f"queued {row['code'].upper()} ({row['initials']} {row['points']}{', with video' if keep else ', score only'})")
    _wake.set()


def drain(args, key):
    """Try every queued flight once (newest first). Returns the number still pending."""
    global _last_auth_problem
    # [Gemini GEM-OPS] Re-read booth_key() on every drain pass so updating booth_key takes effect without restarting the daemon.
    active_key = booth_key() or key
    with _qlock:
        items = list(_load_pending())
    if not items:
        _last_auth_problem = False
        return 0
    # [Gemini GEM-31] Prioritize newest flight first so live QR flights aren't blocked behind old queued rows.
    items = sorted(items, key=lambda x: x.get("queuedAt", 0), reverse=True)
    # [Gemini GEM-R2] Guard against malformed/1-byte booth_key (e.g. 0x16 from PS 5.1 Ctrl+V) before sending invalid Authorization headers.
    issue = key_issue(active_key)
    if issue:
        _last_auth_problem = True
        st_name = "no_key" if issue == "missing" else "auth_error"
        write_status(items[0]["row"]["code"], st_name, f"booth_key {issue}")
        log(f"skipping upload ({len(items)} queued): booth_key {issue} — re-run windows\\Setup-TerrainRun.ps1 -Offline -PromptBoothKey (copy key first, then press Enter)")
        return len(items)
    _last_auth_problem = False
    for it in items:
        row, code = it["row"], it["row"]["code"]
        mp4 = Path(it["mp4"]) if it.get("mp4") and Path(it["mp4"]).is_file() else None
        done = False
        if time.time() - it.get("queuedAt", 0) > MAX_AGE_SECONDS:
            log(f"giving up on {code.upper()} (queued over {MAX_AGE_SECONDS // 86400} days)")
            done = True
        else:
            try:
                publish(args, active_key, row, mp4)
                done = True
            except Exception as e:
                err_msg = str(e)
                log(f"upload failed for {code.upper()}, will retry in {RETRY_SECONDS} s: {err_msg}")
                if "refused (401)" in err_msg:
                    _last_auth_problem = True
                    write_status(code, "auth_error", "HTTP 401: BOOTH_KEY rejected by server")
                    # [Gemini GEM-R2] Stop hammering the API for remaining queued flights this cycle when the key itself is rejected.
                    break
                write_status(code, "error", err_msg[:120])
        if done:
            if mp4:
                mp4.unlink(missing_ok=True)
            with _qlock:
                _save_pending([x for x in _load_pending() if x["row"]["code"] != code or x.get("queuedAt") != it.get("queuedAt")])
    with _qlock:
        return len(_load_pending())


def uploader(args, key):
    """Background worker: drains the queue at start, whenever a flight is queued, and every RETRY_SECONDS while anything is pending."""
    last_mtime = _key_file_mtime()
    while True:
        try:
            left = drain(args, key)
        except Exception as e:                       # never let the worker die
            left = 0
            log(f"upload worker error: {e}")
        # [Gemini GEM-31] On auth_error/no_key with pending items, poll booth_key mtime every 2 s so fixing the key uploads immediately.
        if left > 0 and _last_auth_problem:
            waited = 0
            while waited < RETRY_SECONDS:
                if _wake.wait(2):
                    break
                now_mtime = _key_file_mtime()
                if now_mtime != last_mtime:
                    last_mtime = now_mtime
                    break
                waited += 2
        else:
            _wake.wait(RETRY_SECONDS)
        last_mtime = _key_file_mtime()
        _wake.clear()


def single_instance():
    """Hold an exclusive lock for the life of the process; exit quietly if another copy already holds it."""
    STATE_DIR.mkdir(parents=True, exist_ok=True)
    fh = open(STATE_DIR / "booth_followup.lock", "a+")
    try:
        if WINDOWS:
            fh.seek(0); msvcrt.locking(fh.fileno(), msvcrt.LK_NBLCK, 1)
        else:
            fcntl.flock(fh, fcntl.LOCK_EX | fcntl.LOCK_NB)
    except OSError:
        sys.exit("booth_followup is already running.")
    return fh


def call(site, key, method, path, data, content_type, retries=4):
    req = urllib.request.Request(site.rstrip("/") + path, data=data, method=method,
                                 headers={"Authorization": f"Bearer {key}", "Content-Type": content_type, "User-Agent": "terrainrun-booth"})
    for attempt in range(retries):
        try:
            with urllib.request.urlopen(req, timeout=60) as r:
                return r.status
        except urllib.error.HTTPError as e:
            # [Gemini GEM-R2] Always read and surface the HTTP error body on 4xx/5xx so 400 vs 401 causes are explicit in booth_followup.log.
            try:
                body = e.read().decode("utf-8", "replace").strip()[:240]
            except Exception:
                body = ""
            detail = f": {body}" if body else ""
            if e.code == 401:
                # [Gemini GEM-OPS] Clear actionable error when BOOTH_KEY is rejected by the follow-up API.
                raise RuntimeError(
                    f"{method} {path.split('?')[0]} refused (401){detail} — BOOTH_KEY rejected by server; "
                    "re-run windows\\Setup-TerrainRun.ps1 -Offline -PromptBoothKey with the exact Netlify BOOTH_KEY"
                )
            if e.code in (400, 413):
                raise RuntimeError(f"{method} {path.split('?')[0]} refused ({e.code}){detail}")
            err = f"HTTP {e.code}{detail}"
        except Exception as e:
            err = e
        time.sleep(2 * (attempt + 1))
    raise RuntimeError(f"{method} {path.split('?')[0]} failed: {err}")


def publish(args, key, row, mp4):
    code = row["code"]
    meta = dict(row)
    call(args.site, key, "POST", "/api/flight", json.dumps(meta).encode(), "application/json")
    write_status(code, "ok", "Live on terrainrun.netlify.app")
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
    """Yield new lines of the log. The file is opened only for each read and closed again: on Windows a held handle stops the game
    renaming the old log at startup (it then writes GroundTruth_2.log and we would miss it). A new log (other file id or creation time,
    or shorter than what we read) is read from its start; the log already there when we start is read from its end (only new lines)."""
    ident, pos, buf = None, None, b""
    while True:
        try:
            st = os.stat(path)
        except OSError:
            if pos is None:
                pos = 0                              # no log yet: whatever the game writes next is new
            time.sleep(0.5); continue
        now = (st.st_ino, st.st_ctime if WINDOWS else 0)   # Windows st_ctime is the creation time
        if pos is None:
            ident, pos = now, st.st_size
        elif now != ident or st.st_size < pos:
            ident, pos, buf = now, 0, b""
        if st.st_size > pos:
            try:
                with open(path, "rb") as fh:
                    fh.seek(pos); chunk = fh.read(st.st_size - pos)
            except OSError:
                time.sleep(0.5); continue
            pos += len(chunk)
            *lines, buf = (buf + chunk).split(b"\n")
            for line in lines:
                yield line.decode("utf-8", "replace").lstrip("\ufeff")
        else:
            time.sleep(0.15)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--site", default="https://terrainrun.netlify.app")
    ap.add_argument("--log", help="game log to follow (default: the packaged game's log on this platform)")
    ap.add_argument("--board", help="leaderboard.tsv (default: the packaged game's board; also taken from the game log)")
    ap.add_argument("--screen", help="Mac: avfoundation screen index (default: first screen). Windows: capture area WxH+X+Y (default: whole desktop)")
    ap.add_argument("--desktop", action="store_true", help="Windows: record the whole desktop instead of just the game window (the default finds the game window at each flight start)")
    ap.add_argument("--logfile", help="append this script's output to this file (the Windows launcher uses it)")
    ap.add_argument("--dry", action="store_true", help="record and keep the mp4, upload nothing")
    ap.add_argument("--list", action="store_true", help="list capture devices and exit")
    ap.add_argument("--test-pattern", action="store_true", help="record an ffmpeg test pattern instead of the screen (for testing)")
    ap.add_argument("--backfill", metavar="CODES", help="'all' or a comma list of codes: queue those board rows (score only), upload, exit")
    args = ap.parse_args()
    if args.logfile:
        Path(args.logfile).parent.mkdir(parents=True, exist_ok=True)
        sys.stdout = sys.stderr = open(args.logfile, "a", encoding="utf-8", buffering=1)
    args.log = args.log or str(default_log())
    board_given = bool(args.board)
    args.board = args.board or str(DEFAULT_BOARD or board_beside_log(args.log))

    if args.list:
        if WINDOWS:
            log("Windows captures the desktop with gdigrab; pass --screen WxH+X+Y to capture one monitor."); return
        subprocess.run(["ffmpeg", "-hide_banner", "-f", "avfoundation", "-list_devices", "true", "-i", ""]); return
    key = booth_key()
    if not key and not args.dry:
        sys.exit("No booth key. Set BOOTH_KEY or put it in ~/.config/groundtruth/booth_key (or use --dry).")
    # [Gemini GEM-R2] Warn on malformed/short booth_key at startup while keeping local recording/queuing alive until a valid key is saved.
    startup_key_issue = None if args.dry else key_issue(key)
    if startup_key_issue:
        log(f"WARNING: booth_key {startup_key_issue}; flights will queue locally until fixed via Setup-TerrainRun.ps1 -Offline -PromptBoothKey")

    if args.backfill:
        want = None if args.backfill.strip().lower() == "all" else {c.strip().lower() for c in args.backfill.split(",") if c.strip()}
        latest = {r["code"]: r for r in board_rows(args.board)}          # newest row per code
        rows = [r for c, r in latest.items() if want is None or c in want]
        missing = sorted((want or set()) - set(latest))
        if missing:
            log(f"not on the board: {', '.join(c.upper() for c in missing)}")
        for r in rows:
            enqueue(r)
        left = drain(args, key)
        log(f"backfill done: {len(rows) - left if rows else 0} uploaded, {left} still queued")
        sys.exit(1 if left else 0)

    lock = single_instance()   # noqa: F841 (held until exit)
    if not args.dry:
        threading.Thread(target=uploader, args=(args, key), daemon=True).start()
    rec, last_code, session_code = Recorder(args), None, None
    log(f"following {args.log}; board {args.board}; site {args.site}{' (dry)' if args.dry else ''}; queue {STATE_DIR}")
    try:
        for line in follow(args.log):
            bm = None if board_given else BOARD_RE.search(line)
            if bm:
                found = (bm.group(1) or bm.group(2)).strip()
                if os.path.isabs(found) and os.path.normcase(found) != os.path.normcase(args.board):
                    args.board = found               # the game logs where it really keeps the board (relative paths: keep ours)
                    log(f"board: {found}")
                continue
            sm = SESSION_RE.search(line)
            if sm:
                session_code = sm.group(1).lower()   # the code the Recap will show for this flight
                continue
            m = STATE_RE.search(line)
            if not m:
                continue
            a, b = m.groups()
            if b == "Fly":
                rec.start()
            elif a == "Debrief" and b == "Recap":
                mp4 = rec.stop()
                row = None
                for _ in range(6):                   # the board row is written on this transition; give it up to ~3 s
                    time.sleep(0.5)
                    row = row_for_code(args.board, session_code)
                    if row:
                        break
                if not row or row["code"] == last_code:
                    log(f"no leaderboard row for this flight (session code {session_code or 'unknown'}); discarding")
                    if mp4: mp4.unlink(missing_ok=True)
                    continue
                last_code = row["code"]
                if args.dry:
                    log(f"dry run: {row['code'].upper()} {row['initials']} {row['points']}, video {mp4}")
                    continue
                enqueue(row, mp4)                    # the uploader thread picks it up now and retries until it lands
            elif b == "Wall" and rec.proc:
                rec.discard()                        # flight ended without a result
    except KeyboardInterrupt:
        pass
    finally:
        rec.discard()


if __name__ == "__main__":
    main()
