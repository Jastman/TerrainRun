"""TERRAIN RUN ARCADE: a local stand-in for the GitHub release API, for Test-ArcadeUpdater.ps1.

  python -I feed_http_server.py <release folder>

Serves a release folder (the output of windows\\Release-Arcade.ps1, with its latest.json) on 127.0.0.1, the way the updater meets GitHub:
  GET /repos/<owner>/<repo>/releases   the release list as JSON, with an ETag; answers 304 when If-None-Match still fits
  GET /download/<file>                 302 to /blob/<file>   (GitHub sends a download to another host the same way)
  GET /blob/<file>                     the file; honours "Range: bytes=N-" with 206, so a cut download can go on
  GET /stats                           how often each of those happened, as JSON
Prints "PORT <n>" on the first line and runs until it is killed. It listens on the loopback address only.
"""
import json
import os
import sys
import threading
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

ROOT = os.path.abspath(sys.argv[1]) if len(sys.argv) > 1 else os.getcwd()
STATS = {"list": 0, "not_modified": 0, "redirects": 0, "full": 0, "ranged": 0}
LOCK = threading.Lock()
ETAG = '"feed-1"'


def bump(key):
    with LOCK:
        STATS[key] += 1


class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, fmt, *args):
        pass

    def send_bytes(self, code, body, ctype="application/json", extra=None):
        self.send_response(code)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(body)))
        for k, v in (extra or {}).items():
            self.send_header(k, v)
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        try:
            path = self.path.split("?")[0]
            port = self.server.server_address[1]
            if path.startswith("/repos/") and path.endswith("/releases"):
                if self.headers.get("If-None-Match") == ETAG:
                    bump("not_modified")
                    self.send_response(304)
                    self.send_header("ETag", ETAG)
                    self.send_header("Content-Length", "0")
                    self.end_headers()
                    return
                bump("list")
                with open(os.path.join(ROOT, "latest.json"), "r", encoding="utf-8") as f:
                    rel = json.load(f)
                for a in rel.get("assets", []):
                    a["browser_download_url"] = "http://127.0.0.1:%d/download/%s" % (port, a["name"])
                self.send_bytes(200, json.dumps([rel]).encode("utf-8"), extra={"ETag": ETAG})
            elif path == "/stats":
                with LOCK:
                    body = json.dumps(STATS).encode("utf-8")
                self.send_bytes(200, body)
            elif path.startswith("/download/"):
                bump("redirects")
                self.send_response(302)
                self.send_header("Location", "/blob/" + path[len("/download/"):])
                self.send_header("Content-Length", "0")
                self.end_headers()
            elif path.startswith("/blob/"):
                name = os.path.basename(path)
                full = os.path.join(ROOT, name)
                if not os.path.isfile(full):
                    self.send_bytes(404, b"{}")
                    return
                size = os.path.getsize(full)
                start = 0
                rng = self.headers.get("Range")
                if rng and rng.startswith("bytes=") and rng.endswith("-"):
                    start = int(rng[6:-1])
                    if start >= size:
                        self.send_bytes(416, b"", extra={"Content-Range": "bytes */%d" % size})
                        return
                    bump("ranged")
                    self.send_response(206)
                    self.send_header("Content-Range", "bytes %d-%d/%d" % (start, size - 1, size))
                else:
                    bump("full")
                    self.send_response(200)
                self.send_header("Content-Type", "application/octet-stream")
                self.send_header("Content-Length", str(size - start))
                self.send_header("Accept-Ranges", "bytes")
                self.end_headers()
                with open(full, "rb") as f:
                    f.seek(start)
                    while True:
                        block = f.read(16384)
                        if not block:
                            break
                        self.wfile.write(block)
            else:
                self.send_bytes(404, b"{}")
        except (BrokenPipeError, ConnectionError, OSError):
            self.close_connection = True   # the client cut the download: that is the point of the test


class QuietServer(ThreadingHTTPServer):
    def handle_error(self, request, client_address):
        pass   # a client that hangs up in the middle is what the test does on purpose: no traceback for it


def main():
    server = QuietServer(("127.0.0.1", 0), Handler)
    server.daemon_threads = True
    print("PORT %d" % server.server_address[1], flush=True)
    server.serve_forever()


if __name__ == "__main__":
    main()
