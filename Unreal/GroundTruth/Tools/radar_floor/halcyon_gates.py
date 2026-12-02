#!/usr/bin/env python3
"""Write a HALCYON real mission's optional-gates sidecar, groundtruth.gates/1 (default --mission real_halcyon_lauterbrunnen).

HALCYON has no corridor file and no flight_limits, so make_gates.py cannot design its gates. The route is a smooth 24 km
terrain-hug line (50 m steps, ~120-131 m AGL, cruise ~211 m/s), so the gates are simply spaced along it at the flight height.
Gate positions come from the mission's own route_enu_m in Config/missions.json and the route-profile CSV (same 50 m stations),
so they sit exactly on the line the autopilot and the par time use. The game loader (GTLoadGates) takes the height from our
ground raster plus height_agl_m; the sidecar is found by name, so no header or missions.json change is needed.

Gate radius is a design choice: 100 m. At 211 m/s a human holds the line to ~100 m; the goal radius is 300 m.
Gates are optional: missing one never ends the run.

Usage (from Unreal/GroundTruth):  python3 -B Tools/radar_floor/halcyon_gates.py [--mission ID] [--radius 100] [--count 7] [--max-climb-grade G]
Lauterbrunnen (2026-11-28): --first-m 1500 --last-m 12500 --max-climb-grade 0.30. The terrain-hug profile climbs the Wengen cliff at a grade
near 0.8 (170 m/s up at 211 m/s, twice HALCYON's 80 m/s limit), so gate heights sit on an envelope: never more than G metres of climb per
metre ahead (backward pass) and never more than 0.5 of descent (forward pass), always at or above the terrain-hug height.
Lauterbrunnen redesign (2026-12-02, Jake: gate 2 nearly unreachable, last gates a straight shot): python3 -B Tools/radar_floor/halcyon_gates.py
--max-climb-grade 0.30 --spec Tools/radar_floor/halcyon_gates_lauterbrunnen.json. Gate 2 moves from s=3100 to 3400 so it sits on the straight
after the Wengen turn and dive (the old spot was 7.6 s after gate 1, mid turn-and-dive); the straight after the hairpin (s=6500 to 11700) gets
five gates that alternate side to side (offset_m, left of travel positive), shrink (85 to 55 m) and change height (dz_m, relative to the route envelope).
"""
import argparse
import csv
import json
import math
import os
import sys

DEFAULT_MISSION = "real_halcyon_lauterbrunnen"


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--mission", default=DEFAULT_MISSION)
    ap.add_argument("--max-climb-grade", type=float, default=None, help="cap the climb the gates ask for (rise per metre along the route)")
    ap.add_argument("--radius", type=float, default=100.0)
    ap.add_argument("--count", type=int, default=7)
    ap.add_argument("--first-m", type=float, default=3000.0)
    ap.add_argument("--last-m", type=float, default=21000.0)
    ap.add_argument("--spec", default=None, help="JSON {gates: [{s_m, offset_m, radius_m, dz_m}]} giving each gate; replaces the even spacing")
    ap.add_argument("--out-dir", default=None, help="write the sidecar here instead of the mission's floor folder (for a dry run)")
    args = ap.parse_args()
    MISSION = args.mission
    DIR = "Content/GroundTruthData/RadarFloor/real/" + MISSION

    missions = json.load(open("Config/missions.json"))
    seq = missions["missions"] if isinstance(missions, dict) and "missions" in missions else missions
    seq = seq if isinstance(seq, list) else list(seq.values())
    mission = [m for m in seq if m.get("mission_id") == MISSION][0]
    route = mission["route_enu_m"]
    header = json.load(open(os.path.join(DIR, MISSION + "_floor.json")))
    origin = header["mesh_origin"]
    rows = list(csv.DictReader(open(os.path.join(DIR, MISSION + "_route_profile.csv"))))
    assert len(rows) == len(route), (len(rows), len(route))
    alt = [float(r["flight_alt_m"]) for r in rows]
    if args.max_climb_grade:
        for i in range(len(alt) - 2, -1, -1):
            alt[i] = max(alt[i], alt[i + 1] - args.max_climb_grade * 50.0)
        for i in range(1, len(alt)):
            alt[i] = max(alt[i], alt[i - 1] - 0.5 * 50.0)

    # Per-gate plan (2026-12-02, --spec): [{"s_m", "offset_m" (left of travel, metres), "radius_m", "dz_m" (height relative to the route envelope)}].
    # Without --spec the gates are spaced evenly on the route line as before.
    if args.spec:
        plan = json.load(open(args.spec))["gates"]
    else:
        span = args.last_m - args.first_m
        plan = [{"s_m": args.first_m + (span * i / (args.count - 1) if args.count > 1 else 0.0)} for i in range(args.count)]
    ground_dem = None
    if any(p.get("offset_m") for p in plan):
        sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
        from rfloor import fobhgt
        ground_dem = fobhgt.read(os.path.join(DIR, MISSION + "_ground.fobhgt"))
    earth_r = header.get("earth_radius_m", 6371000.0)

    gates = []
    for i, p in enumerate(plan):
        s = p["s_m"]
        k = min(len(rows) - 2, max(1, int(round(s / 50.0))))
        row = rows[k]
        e, n = route[k]
        de, dn = route[k + 1][0] - route[k - 1][0], route[k + 1][1] - route[k - 1][1]
        norm = math.hypot(de, dn)
        fe, fn = de / norm, dn / norm
        off = float(p.get("offset_m", 0.0))
        radius = float(p.get("radius_m", args.radius))
        lon, lat = float(row["lon"]), float(row["lat"])
        ground = float(row["ground_m"])
        if off:
            # left of travel is (-fn, fe) in east/north
            e, n = e - off * fn, n + off * fe
            lat += math.degrees(off * fe / earth_r)
            lon += math.degrees(-off * fn / (earth_r * math.cos(math.radians(lat))))
            ground = float(ground_dem.sample(lon, lat))
        abs_h = alt[k] + float(p.get("dz_m", 0.0))
        agl = round(abs_h - ground, 2)
        if agl < radius + 10.0 and (off or p.get("dz_m")):
            raise SystemExit("gate %d (s=%.0f m, offset %.0f m): only %.1f m above the ground there for a %.0f m radius; move it or raise dz_m" % (i + 1, s, off, agl, radius))
        gates.append({
            "id": i + 1,
            "s_m": float(row["s_m"]),
            "offset_m": off,
            "height_agl_m": agl,
            "radius_m": radius,
            "position_enu_m": [round(e, 2), round(n, 2), round(ground + agl - origin["height_m"], 2)],
            "forward_unit": [round(fe, 4), round(fn, 4), 0.0],
            "lon": round(lon, 6),
            "lat": round(lat, 6),
            "ground_m": round(ground, 2),
            "height_abs_m": round(ground + agl, 2),
        })

    doc = {
        "schema": "groundtruth.gates/1",
        "mission_id": MISSION,
        "aircraft_id": "HALCYON",
        "count": len(gates),
        "radius_m": args.radius,
        "cruise_speed_mps": mission.get("route_facts", {}).get("cruise_speed_mps", 211.0),
        "note": "Gates on the baked route line at the flight height (route-profile flight_alt_m%s), spaced evenly; optional, missing one " % (
                ", lifted to a %.2f climb-grade envelope" % args.max_climb_grade if args.max_climb_grade else "") +
                "never ends the run. Written by Tools/radar_floor/halcyon_gates.py, not by make_gates.py (HALCYON has no corridor file or flight_limits).",
        "pass_test": "A path segment From->To passes a gate (centre C, radius_m R) when the closest approach of the segment to C is within R (3-D, mesh ENU metres). Gates are taken in order.",
        "gates": gates,
    }
    out = os.path.join(args.out_dir or DIR, MISSION + "_gates.json")
    with open(out, "w") as handle:
        json.dump(doc, handle, indent=1)
        handle.write("\n")
    print("wrote %s: %d gates, radius %.0f m, s_m %s" % (out, len(gates), args.radius, [g["s_m"] for g in gates]))


if __name__ == "__main__":
    main()
