#!/usr/bin/env python3
"""Radar-floor generator command line (numpy only; Pillow only for GeoTIFF input).

  python3 generate.py build  --mission missions/synthetic_petrel.json [--out DIR]
  python3 generate.py verify --out DIR --mission-id synthetic_petrel
  python3 generate.py synth-dem --type valley --cell 25 --out valley.fobhgt
  python3 generate.py score  --aircraft PETREL --dem terrain.fobhgt --center-lat .. --center-lon .. --size 4000
  python3 generate.py score  --aircraft PETREL --synthetic fjord

Run with `python3 -B` (or leave as is) from any directory; paths are resolved from this file's location when relative
defaults are used. SYNTHETIC output is labelled illustrative in every header.
"""
import argparse
import json
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))

from rfloor import fobhgt, mission, scoring, synthetic  # noqa: E402

DEFAULT_OUT = HERE.parent.parent / "Content" / "GroundTruthData" / "RadarFloor"


def cmd_build(a):
    cfg = mission.load_config(a.mission)
    out = Path(a.out) if a.out else DEFAULT_OUT / ("synthetic" if cfg["terrain"]["kind"] == "synthetic" else "real") / cfg["mission_id"]
    t0 = time.time()
    header = mission.build(cfg, out, quiet=False)
    print("wrote %s in %.1fs" % (out, time.time() - t0))
    problems = mission.verify(out, cfg["mission_id"])
    if problems:
        print("VERIFY FAILED:", problems)
        return 1
    print("verify ok, content_hash", header["content_hash"])
    return 0


def cmd_verify(a):
    problems = mission.verify(a.out, a.mission_id)
    print("OK" if not problems else "PROBLEMS: %s" % problems)
    return 1 if problems else 0


def cmd_synth_dem(a):
    terr = synthetic.make(a.type)
    dem, _ = synthetic.make_dem(terr, a.cell, a.extent or terr.box_m * 1.25)
    size = fobhgt.write(a.out, dem)
    print(synthetic.SYNTHETIC_LABEL)
    print("wrote %s (%d x %d, %d bytes)" % (a.out, dem.cols, dem.rows, size))
    return 0


def cmd_score(a):
    res = scoring.run_cli(a)
    print(json.dumps(res, indent=1))
    return 0


def main(argv=None):
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = p.add_subparsers(dest="cmd", required=True)
    b = sub.add_parser("build")
    b.add_argument("--mission", required=True)
    b.add_argument("--out")
    b.set_defaults(fn=cmd_build)
    v = sub.add_parser("verify")
    v.add_argument("--out", required=True)
    v.add_argument("--mission-id", required=True)
    v.set_defaults(fn=cmd_verify)
    s = sub.add_parser("synth-dem")
    s.add_argument("--type", choices=sorted(synthetic.KINDS), required=True)
    s.add_argument("--cell", type=float, default=25.0)
    s.add_argument("--extent", type=float)
    s.add_argument("--out", required=True)
    s.set_defaults(fn=cmd_synth_dem)
    c = sub.add_parser("score")
    scoring.add_cli_args(c)
    c.set_defaults(fn=cmd_score)
    a = p.parse_args(argv)
    return a.fn(a)


if __name__ == "__main__":
    sys.exit(main())
