#!/usr/bin/env python3
"""Print visit and click counts for the Terrain Run follow-up page.

Reads the booth key from $BOOTH_KEY or ~/.config/groundtruth/booth_key (never printed) and asks /api/track?stats=1.
Usage: python3 Tools/followup/site_stats.py [--base https://terrainrun.netlify.app] [--json]
"""
import argparse, json, os, sys, urllib.request, urllib.error
from pathlib import Path


def load_key():
    key = os.environ.get("BOOTH_KEY", "").strip()
    if not key:
        f = Path.home() / ".config" / "groundtruth" / "booth_key"
        if f.exists():
            key = f.read_text().strip()
    return key


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--base", default="https://terrainrun.netlify.app")
    ap.add_argument("--json", action="store_true")
    a = ap.parse_args()
    key = load_key()
    if not key:
        sys.exit("No booth key. Set BOOTH_KEY or create ~/.config/groundtruth/booth_key (mode 600).")
    req = urllib.request.Request(a.base.rstrip("/") + "/api/track?stats=1", headers={"Authorization": "Bearer " + key})
    try:
        with urllib.request.urlopen(req, timeout=30) as r:
            d = json.load(r)
    except urllib.error.HTTPError as e:
        sys.exit("HTTP %d from the stats endpoint%s" % (e.code, " (key rejected)" if e.code == 401 else ""))
    if a.json:
        print(json.dumps(d, indent=2))
        return
    t = d.get("total", {})
    print("Page views %d  (new visits %d)   link clicks %d   video plays %d" % (t.get("view", 0), d.get("visits", 0), t.get("click", 0), t.get("play", 0)))
    print("\nBy day")
    for day, c in sorted(d.get("byDay", {}).items()):
        print("  %s  views %-4d clicks %-4d plays %d" % (day, c.get("view", 0), c.get("click", 0), c.get("play", 0)))
    print("\nViews by page:", ", ".join("%s %d" % kv for kv in sorted(d.get("views", {}).items())) or "none")
    print("\nSources (utm_source/medium/campaign)")
    for k, v in sorted(d.get("sources", {}).items(), key=lambda kv: -kv[1]):
        print("  %-44s %d" % (k, v))
    print("\nClicks by link")
    for k, v in d.get("clicks", {}).items():
        print("  %-36s %d" % (k, v))


main()
