#!/usr/bin/env python3
"""Summarize a spike S run (Ground Truth WS14, gt-splat). TEST STAND-IN, NOT FOR BOOTH.

Reads TEST_STAND_IN_not_for_booth_results.json written by AGTSplatSpikeDirector and prints the numbers against the
PLAN.md 9.5 criteria. It never claims "rendered" on its own: the director only knows that splat tiles were selected
for rendering; a person confirms pixels on the labelled screenshots.

  python3 -I summarize_splat_spike.py --latest          newest run under Unreal/GroundTruth/Saved/GroundTruth/SplatSpike
  python3 -I summarize_splat_spike.py <run dir or results.json>
  python3 -I summarize_splat_spike.py --self-test
"""
import json
import os
import sys
import tempfile

RUNS = "/Users/jake.steinerman/Developer/projects/IITSEC-DroneProtectFOB-Unreal/Unreal/GroundTruth/Saved/GroundTruth/SplatSpike"
RESULTS = "TEST_STAND_IN_not_for_booth_results.json"


def find_latest(root=RUNS):
    if not os.path.isdir(root):
        return None
    runs = sorted(d for d in os.listdir(root) if os.path.isfile(os.path.join(root, d, RESULTS)))
    return os.path.join(root, runs[-1], RESULTS) if runs else None


def summarize(results):
    out = []
    say = out.append
    say("== spike S summary: %s ==" % results.get("label", "TEST STAND-IN, NOT FOR BOOTH"))
    t, s, p = results.get("tileset", {}), results.get("site", {}), results.get("placement", {})
    say("tileset %s (ion %s) test_stand_in=%s booth_eligible=%s lod_hierarchy_expected=%s"
        % (t.get("id"), int(t.get("ion_asset_id", 0)), results.get("test_stand_in"), results.get("booth_eligible"),
           t.get("lod_hierarchy_expected")))
    say("site %s synthetic=%s lon=%.6f lat=%.6f h=%.2f m pad max delta %.2f m over %.0f m"
        % (s.get("id"), s.get("synthetic"), s.get("lon", 0), s.get("lat", 0), s.get("height_m", 0),
           s.get("pad_max_delta_m", -1), s.get("pad_check_radius_m", 0)))
    say("run: map=%s rhi=%s gpu=%s viewport=%s build=%s editor_process=%s mission_map_mode=%s"
        % (results.get("map"), results.get("rhi"), results.get("gpu_adapter"), results.get("viewport"),
           results.get("build_configuration"), results.get("is_editor_process"), results.get("mission_map_mode")))
    if results.get("fail_reason"):
        say("FAILED: %s" % results["fail_reason"])
    say("placement: placed=%s scale=%s placed box (E,N,U) m=%s" % (p.get("placed"), p.get("uniform_scale"),
                                                                   [round(v, 2) for v in p.get("placed_box_size_m_enu", [])]))
    for r in p.get("registration", []):
        say("  registration %s" % json.dumps(r, sort_keys=True))
    w = results.get("prewarm", {})
    say("prewarm at %s m: root %.2fs, first splat %.2fs, load complete %.2fs"
        % (w.get("prewarm_distance_m"), w.get("root_ready_s", -1), w.get("first_splat_s", -1), w.get("load_complete_s", -1)))
    say("%-22s %5s %6s %7s %7s %7s %7s %12s %12s %5s %5s" % ("step", "sse", "r_m", "avg_ms", "p95_ms", "max_ms", "gpu_ms",
                                                               "splats_rend", "resident", "depth", "tiles"))
    for r in results.get("baseline", []) + results.get("sweep", []) + results.get("descent", []):
        say("%-22s %5.0f %6.0f %7.2f %7.2f %7.2f %7.2f %12d %12d %5d %5d"
            % (r["name"], r["sse"], r["radius_m"], r["avg_ms"], r["p95_ms"], r["max_ms"], r["avg_gpu_ms"],
               r["peak_splats_rendered"], r["peak_resident_splats"], r["deepest_rendered_depth"], r["max_tiles_rendered"]))
    pd = results.get("point_dump", {})
    if pd.get("file"):
        say("point dump: %s (%s)" % (pd.get("file"), pd.get("summary", "")[:200]))
    lod = results.get("lod", {})
    say("LOD: deepest rendered depth %s, refined=%s, wording to use: \"%s\""
        % (lod.get("deepest_rendered_depth"), lod.get("lod_refined"), lod.get("wording")))
    sc = results.get("post_scope", {})
    say("post scope: restored_exactly=%s; applied: %s" % (sc.get("restored_exactly"), sc.get("applied")))
    v = results.get("metrics_verdict", {})
    say("metrics verdict: " + ", ".join("%s=%s" % (k, v[k]) for k in sorted(v) if k != "note"))
    say("screenshots (labelled, internal only): %d" % len(results.get("screenshots", [])))
    if results.get("load_failures"):
        say("load failures: %s" % results["load_failures"])
    say("NOT a pass by itself: confirm on the screenshots that splats are visible and LOD visibly refines.")
    return "\n".join(out)


def self_test():
    fake = {
        "label": "TEST STAND-IN, NOT FOR BOOTH", "test_stand_in": True, "booth_eligible": False,
        "tileset": {"id": "standin_5011045", "ion_asset_id": 5011045, "lod_hierarchy_expected": True},
        "site": {"id": "PETREL_placeholder", "synthetic": True, "lon": 167.9, "lat": -44.6, "height_m": 3.0,
                 "pad_max_delta_m": 0.4, "pad_check_radius_m": 15},
        "placement": {"placed": True, "uniform_scale": 10, "placed_box_size_m_enu": [34.7, 41.4, 12.0],
                      "registration": [{"id": "auto_bbox", "method_error_cm": 0.0}]},
        "prewarm": {"prewarm_distance_m": 1000, "root_ready_s": 1.2, "first_splat_s": 2.0, "load_complete_s": 3.1},
        "sweep": [{"name": "sweep_sse24", "sse": 24, "radius_m": 128, "avg_ms": 9.0, "p95_ms": 11.0, "max_ms": 15.0,
                   "avg_gpu_ms": 7.0, "peak_splats_rendered": 1000, "peak_resident_splats": 2000,
                   "deepest_rendered_depth": 0, "max_tiles_rendered": 1}],
        "descent": [], "lod": {"deepest_rendered_depth": 0, "lod_refined": False, "wording": "streamed splats"},
        "post_scope": {"restored_exactly": True, "applied": "x"}, "metrics_verdict": {"lod_refined_128_to_30": False},
        "screenshots": ["a.png"],
    }
    text = summarize(fake)
    assert "streamed splats" in text and "TEST STAND-IN" in text and "sweep_sse24" in text, text
    with tempfile.TemporaryDirectory() as d:
        os.makedirs(os.path.join(d, "20261109-000000"))
        with open(os.path.join(d, "20261109-000000", RESULTS), "w") as f:
            json.dump(fake, f)
        assert find_latest(d).endswith(RESULTS)
    assert find_latest("/nonexistent-dir") is None
    print("self-test PASS")
    return 0


def main(argv):
    if "--self-test" in argv:
        return self_test()
    if "--latest" in argv or len(argv) == 0:
        path = find_latest()
        if not path:
            print("no spike S results found under %s" % RUNS)
            return 1
    else:
        path = argv[0]
        if os.path.isdir(path):
            path = os.path.join(path, RESULTS)
    with open(path) as f:
        results = json.load(f)
    print("results: %s" % path)
    print(summarize(results))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
