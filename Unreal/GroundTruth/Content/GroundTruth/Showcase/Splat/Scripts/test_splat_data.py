#!/usr/bin/env python3
"""Offline checks of Data/splat_spike.json (Ground Truth WS14, gt-splat). TEST STAND-IN, NOT FOR BOOTH.

Checks the fields AGTSplatSpikeDirector::LoadData reads, the labelling rules, and that the excluded video-derived
tilesets named in SHOWCASE_THREAD.md (5098965, 5099022) are absent. Run: python3 -I test_splat_data.py
"""
import json
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
DATA = os.path.join(HERE, "..", "Data", "splat_spike.json")
EXCLUDED = {5098965, 5098966, 5099022}
STAND_INS = {6136402, 5011045}
AXES = {"+X", "-X", "+Y", "-Y", "+Z", "-Z", "X", "Y", "Z"}
FAILS = []


def check(name, ok):
    print(("PASS " if ok else "FAIL ") + name)
    if not ok:
        FAILS.append(name)


def main():
    with open(DATA) as f:
        d = json.load(f)
    check("label says not for booth", "NOT FOR BOOTH" in d.get("label", ""))
    ts = d.get("tilesets", [])
    check("at least one tileset", len(ts) >= 1)
    check("exactly one primary", sum(1 for t in ts if t.get("primary")) == 1)
    for t in ts:
        tid = t.get("id", "?")
        aid = t.get("ion_asset_id")
        check("%s: ion id is a positive int" % tid, isinstance(aid, int) and aid > 0)
        check("%s: not an excluded video-derived tileset" % tid, aid not in EXCLUDED)
        check("%s: known stand-ins are flagged test_stand_in" % tid, aid not in STAND_INS or t.get("test_stand_in") is True)
        a = t.get("source_anchor", {})
        check("%s: anchor mode valid" % tid, a.get("mode", "bbox_bottom") in ("bbox_bottom", "bbox_center", "explicit_llh"))
        check("%s: up axis valid" % tid, a.get("local_up_axis", "+Z").upper() in AXES)
        check("%s: scale > 0" % tid, float(a.get("uniform_scale", 1.0)) > 0)
    check("6136402 marked as no LOD hierarchy",
          all(not t.get("lod_hierarchy") for t in ts if t.get("ion_asset_id") == 6136402))
    sites = d.get("sites", [])
    check("at least one site", len(sites) >= 1)
    for s in sites:
        sid = s.get("id", "?")
        check("%s: lon/lat in range" % sid, -180 <= s.get("lon", 999) <= 180 and -90 <= s.get("lat", 999) <= 90)
        check("%s: marked synthetic until missions.json exists" % sid, s.get("synthetic") is True)
        check("%s: prewarm distance > 0" % sid, s.get("prewarm_distance_m", 0) > 0)
        check("%s: hole radius >= 0 m, or in [-1, 0) for automatic" % sid, s.get("terrain_hole_radius_m", 0) >= -1)
    r = d.get("run", {})
    sse = r.get("sse_sweep", [])
    check("sweep covers 8..64", sse and min(sse) <= 8 and max(sse) >= 64)
    check("descent goes 128 -> 30", r.get("descent_start_m") == 128 and r.get("descent_end_m") == 30)
    check("terrain is Cesium World Terrain (ion 1)", r.get("terrain_ion_asset_id") == 1)
    text = json.dumps(d).lower()
    for word in ("byurakan", "telescope", "palace of fine arts", "armenia"):
        check("real subject not named: %s" % word, word not in text)
    print("\n%d failure(s)" % len(FAILS))
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main())
