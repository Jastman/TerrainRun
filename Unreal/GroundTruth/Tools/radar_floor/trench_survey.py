#!/usr/bin/env python3
"""Batch trench survey: run trench_assess on many rasters and print a ranked summary.

  python3 -B trench_survey.py --real-dir <dir with *.fobhgt> --out survey.json
  python3 -B trench_survey.py --raster name=path[=flag text] [--raster ...] --aircraft PETREL,LANTERN,HALCYON

Ranking: for each place the best aircraft score = longest in-band run / required length (capped at 1, plus 1 for a TRUE
corridor), using the scaled wall window; highest first. Report only; writes just the JSON you name.
"""
import argparse
import json
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
sys.dont_write_bytecode = True

import trench_assess  # noqa: E402

DEFAULT_SITES = {
    "milford_lidfix": ("Content/GroundTruth/Look/milford_cwt_8km_10m_lidfix_PROPOSAL.fobhgt", "INFERRED: gt-look lid-fix proposal (lid set to 3.71 m)"),
    "bigsur": ("Content/GroundTruthData/RadarFloor/real/bigsur_cwt_8km_10m.fobhgt", ""),
    "napali": ("Content/GroundTruthData/RadarFloor/real/napali_cwt_8km_10m.fobhgt", ""),
    "zion_main": ("Content/GroundTruthData/RadarFloor/real/zion_main_cwt_4000m_5m.fobhgt", ""),
    "zion_narrows": ("Content/GroundTruthData/RadarFloor/real/zion_narrows_cwt_4000m_5m.fobhgt", ""),
    "blackcanyon": ("Content/GroundTruthData/RadarFloor/real/blackcanyon_cwt_8000m_10m.fobhgt", "level 14 only: coarser than the 10 m cells suggest"),
    "horseshoe": ("Content/GroundTruthData/RadarFloor/real/horseshoe_cwt_8000m_10m.fobhgt", ""),
    "yosemite": ("Content/GroundTruthData/RadarFloor/real/yosemite_cwt_8000m_10m.fobhgt", ""),
    "havasu": ("Content/GroundTruthData/RadarFloor/real/havasu_cwt_8000m_10m.fobhgt", ""),
    "brightangel": ("Content/GroundTruthData/RadarFloor/real/brightangel_cwt_8000m_10m.fobhgt", ""),
    "zion_narrows2": ("Content/GroundTruthData/RadarFloor/real/zion_narrows2_cwt_2000m_2.5m.fobhgt", "level 16, 2.5 m"),
    "brightangel_gorge": ("Content/GroundTruthData/RadarFloor/real/brightangel_gorge_cwt_3000m_10m.fobhgt", "level 14, 10 m; level 15 not available"),
    "corinth": ("Content/GroundTruthData/RadarFloor/real/corinth_cwt_3000m_20m.fobhgt", "level 13, 20 m; canal NOT in the data (see RADAR_FLOOR.md)"),
    "verdon": ("Content/GroundTruthData/RadarFloor/real/verdon_cwt_6000m_20m.fobhgt", "level 13, 20 m"),
    "petra_siq": ("Content/GroundTruthData/RadarFloor/real/petra_siq_cwt_6000m_20m.fobhgt", "level 13, 20 m; the Siq (3 to 12 m wide) is below the resolution"),
}


def score(res, aircraft):
    """Best aircraft score using the scaled wall window: in-band run / required length (max 1), plus 1 for a TRUE corridor."""
    best = 0.0
    for a in aircraft:
        v = res["aircraft"].get(a, {}).get("scaled_wall_window")
        if not v:
            continue
        r = v["result"]
        x = min(1.0, r.get("in_band_run_m", 0.0) / r["required_length_m"]) + (1.0 if v["verdict"] == "TRUE corridor" else 0.0)
        best = max(best, x)
    return best


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--raster", action="append", help="name=path[=flag]")
    ap.add_argument("--aircraft", default="LANTERN,PETREL,HALCYON")
    ap.add_argument("--radar", action="store_true")
    ap.add_argument("--out")
    a = ap.parse_args(argv)
    proj = HERE.parent.parent
    sites = {}
    if a.raster:
        for item in a.raster:
            parts = item.split("=", 2)
            sites[parts[0]] = (parts[1], parts[2] if len(parts) > 2 else "")
    else:
        sites = {k: (str(proj / v[0]), v[1]) for k, v in DEFAULT_SITES.items()}
    aircraft = a.aircraft.split(",")
    results = {}
    for name, (path, flag) in sites.items():
        results[name] = trench_assess.run(path, name, aircraft, None, a.radar, None, None, None, flag)
    ranking = sorted(results, key=lambda k: -score(results[k], aircraft))
    summary = [{"rank": i + 1, "site": k, "score": round(score(results[k], aircraft), 2),
                "verdicts_150m_window": {ac: results[k]["aircraft"][ac]["verdict"] for ac in aircraft if ac in results[k]["aircraft"]},
                "verdicts_scaled_window": {ac: results[k]["aircraft"][ac]["verdict_scaled"] for ac in aircraft if ac in results[k]["aircraft"]}} for i, k in enumerate(ranking)]
    out = {"ranking": summary, "sites": results}
    if a.out:
        Path(a.out).write_text(json.dumps(out, indent=1) + "\n")
    for s in summary:
        print(s)
    return 0


if __name__ == "__main__":
    sys.exit(main())
