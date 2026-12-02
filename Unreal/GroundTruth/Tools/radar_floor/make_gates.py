#!/usr/bin/env python3
"""Design gates (schema groundtruth.gates/1) for an ALREADY BAKED mission, from its own output files, and write a sidecar.

  python3 -B make_gates.py --mission-dir <Content/.../real/real_petrel_snake> --mission-id real_petrel_snake \\
      --out <dir>/real_petrel_snake_gates.json --fixture [--speed 28] [--count 6]

Reads `<id>_floor.json` (frame), `<id>_corridor.json` (centreline stations), `<id>_floor.fobhgt` and `<id>_ground.fobhgt` (the
rasters the game samples). Writes only the gates file; it never modifies the mission's other outputs. `--fixture` flags the
file `"fixture": true` (a test fixture for gate logic on a mission that has no valley-run design; the gate positions are
valid against that mission's floor, but the route is not a valley run). For new valley-run bakes the gates come out of
`generate.py build` (the mission config's `gates` block), not from this tool.
"""
import argparse
import json
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
sys.dont_write_bytecode = True

import numpy as np  # noqa: E402

from rfloor import fobhgt, gates, geo  # noqa: E402


# Design parameters for a slow multirotor in a short slot (LANTERN, 2026-11-18). The PETREL defaults need a 1.5 km route; the Zion slot is about
# 600 m, flown at 10 m/s with a 9 m gate. Spacing, first and last gaps (the last gap leaves the run-in to the relay), heights and offsets are in metres.
PROFILES = {
    "lantern": {"radius_m": 9.0, "start_agl_m": 12.0, "count_range": (6, 10), "kw": {
        "spacing_m": (45.0, 100.0), "first_min_m": 40.0, "first_max_m": 110.0, "last_gap_m": 50.0, "last_gap_max_m": 120.0, "min_agl_m": 5.0,
        "max_agl_m": 30.0, "counts": (8, 7, 9, 6, 10), "height_step_m": 1.0, "ground_clear_m": 4.0, "hide_floor_m": 12.0,
        "offsets_m": tuple(float(o) for o in range(-20, 21, 4))}},
    # Street canyon (TR-01 GLASS CANYON, 2026-11-29): a 630 m run down Church Street with 8 to 15 m of free half width and walls that rise straight from it, so the
    # ring is 6 m (not the 9 m of an open mesa top: a 9 m ring plus any slalom offset reaches a wall) and the gates sit low, where the radar floor leaves room.
    "lantern_street": {"radius_m": 6.0, "start_agl_m": 9.0, "count_range": (6, 10), "kw": {
        "spacing_m": (45.0, 100.0), "first_min_m": 40.0, "first_max_m": 110.0, "last_gap_m": 50.0, "last_gap_max_m": 120.0, "min_agl_m": 5.0,
        "max_agl_m": 18.0, "counts": (7, 8, 6, 9, 10), "height_step_m": 1.0, "ground_clear_m": 4.0, "hide_floor_m": 20.0,
        "offsets_m": tuple(float(o) for o in range(-12, 13, 2))}},
    # High street canyon (TR-01 GLASS CANYON Midtown, 2026-12-01): about 1 km at 120 m (35 storeys) between the Rockefeller Center towers, above the
    # mid-rise roofs; the gates sit between 110 and 135 m, the ring is 8 m (avenues are 30 m wall to wall, streets 18 m, the towers set back above that).
    "lantern_high": {"radius_m": 8.0, "start_agl_m": 120.0, "count_range": (6, 10), "kw": {
        "spacing_m": (60.0, 130.0), "first_min_m": 50.0, "first_max_m": 120.0, "last_gap_m": 60.0, "last_gap_max_m": 140.0, "min_agl_m": 110.0,
        "max_agl_m": 135.0, "counts": (8, 7, 9, 6, 10), "height_step_m": 1.0, "ground_clear_m": 8.0, "hide_floor_m": 125.0,
        "offsets_m": tuple(float(o) for o in range(-8, 9, 2))}},
}


def design_from_baked(mission_dir, mission_id, speed=None, count=None, start_agl=22.0, slalom_fraction=None, keep_stations_from=None,
                      min_offset_m=10.0, max_bank_deg=38.0, profile=None, max_offset_m=None, max_agl_m=None):
    d = Path(mission_dir)
    hdr = json.loads((d / ("%s_floor.json" % mission_id)).read_text())
    cor = json.loads((d / ("%s_corridor.json" % mission_id)).read_text())
    mo = hdr["mesh_origin"]
    frame = geo.EnuFrame(mo["lat"], mo["lon"], mo["height_m"])
    st = cor["stations"]
    rt = gates.RouteLine(st["s_m"], np.stack([st["east_m"], st["north_m"]], axis=1), st["ground_m"])
    gdem = fobhgt.read(d / hdr["rasters"]["ground"]["file"])
    fdem = fobhgt.read(d / hdr["rasters"]["floor"]["file"])
    ground_fn, floor_fn = gates.terrain_callables_from_rasters(frame, gdem, fdem)
    limits = gates.flight_limits(hdr.get("aircraft_id") or "PETREL", speed)
    kw, radius = {}, gates.RADIUS_M
    if profile:
        prof = PROFILES[profile]
        kw, radius, start_agl = dict(prof["kw"]), prof["radius_m"], prof["start_agl_m"]
    if slalom_fraction:
        # SLALOM (2026-11-10): alternate the gates left and right of the centreline, each offset up to `slalom_fraction` of the half corridor width on its
        # side at the gate height (never closer than min_offset_m to the centre); each gate is still hidden by the margin and the line is still reachable.
        kw.update({"slalom": {"fraction": float(slalom_fraction), "half_fn": gates.corridor_half_fn(cor), "min_offset_m": float(min_offset_m), "max_bank_deg": float(max_bank_deg)},
              "offsets_m": kw.get("offsets_m") or gates.offsets_for_slalom(float(max_offset_m) if max_offset_m else 60.0)})
        if keep_stations_from:
            old = json.loads(Path(keep_stations_from).read_text())
            kw["fixed_stations_m"] = [g["s_m"] for g in old["gates"]]
    if max_agl_m:
        kw["max_agl_m"] = float(max_agl_m)           # WINDOWS-FIX 2026-11-29: keep the gates low enough for the stock autopilot (PETREL Waimea: 40 m)
    res = gates.design_gates(rt, ground_fn, floor_fn, limits, count=count, radius_m=radius, start_agl_m=start_agl, **kw)
    # Round-trip through the compact spec (what the mission config stores), so the sidecar is exactly what a rebuild from the config writes.
    spec = gates.spec_from_result(res, limits, radius_m=radius, start_agl_m=start_agl)
    if profile:
        spec["rules"] = {"count_range": list(PROFILES[profile]["count_range"]), "spacing_m": list(PROFILES[profile]["kw"]["spacing_m"])}
    res = gates.result_from_spec(rt, spec, ground_fn, floor_fn, limits)
    doc = gates.build_document(mission_id, hdr.get("aircraft_id"), frame, rt, res, ground_fn, floor_fn, limits, radius_m=radius, start_agl_m=start_agl)
    if slalom_fraction:
        doc["slalom"] = {"fraction_of_half_corridor_width": float(slalom_fraction), "min_offset_m": float(min_offset_m), "max_bank_deg": float(max_bank_deg),
                         "note": "Gates alternate left and right of the centreline (2026-11-10); each offset is at most the fraction of the corridor's half width on "
                                 "its side at the gate's height. Stations, radius and the hidden margin rules are unchanged."}
    return doc, limits, hdr, spec


def patch_header(mission_dir, mission_id, doc, gates_path):
    """Rewrite only the gates parts of the baked header: the gates block, the gates file's sha256 and the content hash (the same rule as
    rfloor/mission.py: sha256 of the header JSON, keys sorted, without the content_hash key)."""
    import hashlib
    hp = Path(mission_dir) / ("%s_floor.json" % mission_id)
    h = json.loads(hp.read_text())
    h["gates"] = gates.header_block(doc, gates_path.name)
    h["files_sha256"]["gates"] = hashlib.sha256(gates_path.read_bytes()).hexdigest()
    body = {k: v for k, v in h.items() if k != "content_hash"}
    h["content_hash"] = hashlib.sha256(json.dumps(body, sort_keys=True, separators=(",", ":")).encode()).hexdigest()
    hp.write_text(json.dumps(h, indent=1, sort_keys=True) + "\n")


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--mission-dir", required=True)
    ap.add_argument("--mission-id", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--speed", type=float)
    ap.add_argument("--count", type=int)
    ap.add_argument("--profile", choices=sorted(PROFILES), help="design parameters for a slow multirotor in a short slot (lantern) or a street canyon (lantern_street)")
    ap.add_argument("--fixture", action="store_true")
    ap.add_argument("--slalom", type=float, metavar="FRACTION", help="alternate the gates left and right; each offset up to FRACTION (0.6) of the half corridor width on its side")
    ap.add_argument("--keep-stations", metavar="GATES_JSON", help="with --slalom: keep the gate stations (s_m) of this existing sidecar; only offsets and heights change")
    ap.add_argument("--min-offset", type=float, default=10.0, help="with --slalom: the smallest offset from the centreline, metres (default 10)")
    ap.add_argument("--max-bank", type=float, default=38.0, help="with --slalom: the largest bank of the best line through the gates, degrees (default 38; the aircraft's limit is 48.7)")
    ap.add_argument("--max-offset", type=float, help="with --slalom: the largest offset from the centreline, metres (default 60)")
    ap.add_argument("--max-agl", type=float, help="the highest gate centre above ground, metres (default 70)")
    ap.add_argument("--patch-header", action="store_true", help="also rewrite the gates block, files_sha256.gates and content_hash of the mission header "
                    "(<id>_floor.json in --mission-dir); nothing else in the bake changes")
    ap.add_argument("--update-config", metavar="MISSION_CONFIG_JSON", help="also write the gate list into this mission config's `gates` block, so a rebuild reproduces the sidecar")
    a = ap.parse_args(argv)
    doc, limits, hdr, spec = design_from_baked(a.mission_dir, a.mission_id, a.speed, a.count, slalom_fraction=a.slalom, keep_stations_from=a.keep_stations,
                                               min_offset_m=a.min_offset, max_bank_deg=a.max_bank, profile=a.profile, max_offset_m=a.max_offset, max_agl_m=a.max_agl)
    if a.fixture:
        doc = dict(doc, fixture=True, fixture_note=(
            "TEST FIXTURE for gate logic in the game (gt-flow2). The route is the existing %s mission, which is a gentle reach, not a "
            "valley run; gates are designed at %.0f m/s against its baked floor (that mission's own cruise is %.0f m/s). They are valid "
            "(hidden, spaced, reachable) but not a final design." % (a.mission_id, limits["speed_mps"], hdr.get("route", {}).get("cruise_speed_mps", 0))))
    prof = PROFILES.get(a.profile) if a.profile else None
    rules = {"count_range": prof["count_range"], "spacing_m": prof["kw"]["spacing_m"], "radius_m": prof["radius_m"]} if prof else {}
    problems = gates.validate_document(doc, limits, **rules)
    if problems:
        print(json.dumps({"problems": problems}))
        return 1
    Path(a.out).write_text(json.dumps(doc, indent=1) + "\n")
    if a.patch_header:
        patch_header(Path(a.mission_dir), a.mission_id, doc, Path(a.out))
    if a.update_config:
        cp = Path(a.update_config)
        cfg = json.loads(cp.read_text())
        cfg["gates"] = spec
        cp.write_text(json.dumps(cfg, indent=1) + "\n")
    print(json.dumps({"out": a.out, "count": doc["count"], "line": doc["line"], "problems": problems,
                      "gates": [(g["id"], g["s_m"], g["offset_m"], g["height_agl_m"], g["hidden_margin_m"], g["bank_to_next_deg"], g["feature"])
                                for g in doc["gates"]]}, indent=1))
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
