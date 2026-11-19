"""Point lists and a summariser for the Ground Truth terrain height probe (WS4 gt-world). Plain python3, standard library only, no editor.

The probe (Source/GroundTruth/World/GTHeightProbeActor.*, run with Scripts/world_run_height_probe.sh) asks Cesium for Unreal for the
most-detailed Cesium World Terrain height at a list of points. This script makes that list from a FOBHGT1 raster and, after the run,
compares what Cesium reported with the raster, and tests whether a mirror, a per-tile flip or a shift explains the differences.

  python3 -B world_make_probe_points.py make [--raster R.fobhgt] [--mission real_petrel_milford.json] [--grid 8] [--route-points 20] --out points.json
  python3 -B world_make_probe_points.py make --mission-id real_lantern_zion [--grid 6] --out points.json      (a mission from Config/missions.json)
  python3 -B world_make_probe_points.py summarize --results height_probe_<stamp>.json [--raster R.fobhgt] [--top 10]

Defaults point at the Milford raster (Content/GroundTruthData/RadarFloor/real/milford_cwt_8km_10m.fobhgt) and the PETREL mission file
(Tools/radar_floor/missions/real_petrel_milford.json). `make` writes about 64 grid points across the box, the named points the
orchestrator asked for, and 20 points spaced equally along the mission route.

Reading the summary. diff = Cesium (rendered terrain) - raster, ellipsoidal metres. Baseline = the raster as is. Each hypothesis
re-samples the raster at a transformed position and reports how the differences change:
  ns_flip        latitude mirrored about the raster box centre         (row order read upside down)
  ew_flip        longitude mirrored about the box centre
  ns_flip+ew_flip both (a 180 degree rotation)
  tile_ns_flip   latitude mirrored inside each level-14 terrain tile    (quantized-mesh rows are south-first inside a tile; a per-tile
                 slip would look like a local N-S flip repeated every 0.010986 degrees)
  tile_ew_flip   the same for longitude
  best_shift     the horizontal shift (up to +-300 m) of the raster that minimises the RMS
A hypothesis "explains" the differences when its RMS drops below 40 percent of the baseline RMS and below 5 m, or when the best shift
is nonzero and the RMS falls below 40 percent. Otherwise the summary says the raster and the rendered terrain disagree in a way none
of these explains (for example different vertical datum or different terrain level; the mean difference is reported separately).
"""
import argparse
import json
import math
import os
import sys

sys.dont_write_bytecode = True
HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import world_geo as geo  # noqa: E402

PROJECT = os.path.dirname(HERE)
DEFAULT_RASTER = os.path.join(PROJECT, "Content", "GroundTruthData", "RadarFloor", "real", "milford_cwt_8km_10m.fobhgt")
DEFAULT_MISSION = os.path.join(PROJECT, "Tools", "radar_floor", "missions", "real_petrel_milford.json")
TILE_LEVEL = 14                                  # Cesium World Terrain level the raster was downloaded at
TILE_DEG = 180.0 / (2 ** TILE_LEVEL)             # geographic tiling: 2 x 1 root tiles, each level halves the span in both axes

NAMED_POINTS = [
    ("milford_airport", 167.9236, -44.6733),
    ("sound_corridor_1", 167.89, -44.655),
    ("sound_corridor_2", 167.86, -44.635),
    ("mitre_peak", 167.8564, -44.6725),
]


# --------------------------------------------------------------------------- make

def grid_points(grid, count_per_side):
    """count_per_side^2 points at cell centres of an even division of the raster box (a margin of half a division from the edges)."""
    out = []
    for r in range(count_per_side):
        for c in range(count_per_side):
            lon = grid.west + (c + 0.5) / count_per_side * (grid.east - grid.west)
            lat = grid.north - (r + 0.5) / count_per_side * (grid.north - grid.south)
            out.append({"id": "grid_r%dc%d" % (r, c), "lon": round(lon, 6), "lat": round(lat, 6)})
    return out


def route_line_points(polyline_lonlat, count):
    """`count` points equally spaced by arc length along a lon/lat polyline (equirectangular metres), including both ends."""
    if len(polyline_lonlat) < 2 or count < 2:
        raise ValueError("need a polyline of at least two points and count >= 2")
    lat0 = sum(p[1] for p in polyline_lonlat) / len(polyline_lonlat)
    kx, ky = 111320.0 * math.cos(math.radians(lat0)), 110574.0

    def dist(a, b):
        return math.hypot((b[0] - a[0]) * kx, (b[1] - a[1]) * ky)
    cumulative = [0.0]
    for a, b in zip(polyline_lonlat, polyline_lonlat[1:]):
        cumulative.append(cumulative[-1] + dist(a, b))
    total = cumulative[-1]
    out, seg = [], 0
    for i in range(count):
        target = total * i / (count - 1)
        while seg < len(polyline_lonlat) - 2 and cumulative[seg + 1] < target:
            seg += 1
        span = cumulative[seg + 1] - cumulative[seg]
        t = 0.0 if span <= 0 else (target - cumulative[seg]) / span
        a, b = polyline_lonlat[seg], polyline_lonlat[seg + 1]
        out.append({"id": "route_%02d" % i, "lon": round(a[0] + t * (b[0] - a[0]), 6), "lat": round(a[1] + t * (b[1] - a[1]), 6)})
    return out, total


def mission_points(mission_id, grid_count, route_count):
    """Point list for one mission of Config/missions.json: its start, goal, relay and radar (so the probe compares raster and rendered terrain exactly
    where the flight starts and ends), a grid across its ground raster and points equally spaced along its gt-radar route. Returns (doc, raster path)."""
    with open(os.path.join(PROJECT, "Config", "missions.json"), "r") as handle:
        doc = json.load(handle)
    m = next((x for x in doc["missions"] if x["mission_id"] == mission_id), None)
    if m is None:
        raise SystemExit("no mission %r in Config/missions.json" % mission_id)
    raster = os.path.join(PROJECT, m["floor"]["dir"], m["floor"]["ground_raster"])
    grid = geo.HeightGrid.from_file(raster)
    mo = m["floor"]["header_mesh_origin"]
    frame = geo.EnuFrame(mo["lat"], mo["lon"], mo["height_m"])
    points = []
    for name in ("start", "goal", "relay", "radar"):
        e, n = m[name]["enu_m"]
        lat, lon, _h = frame.enu_to_llh(e, n, 0.0)
        points.append({"id": name, "lon": round(lon, 6), "lat": round(lat, 6)})
    points.extend(grid_points(grid, grid_count))
    route_length = None
    mission_file = os.path.join(PROJECT, "Tools", "radar_floor", "missions", mission_id + ".json")
    if os.path.isfile(mission_file):
        with open(mission_file, "r") as handle:
            line, route_length = route_line_points(json.load(handle)["route"]["polyline_lonlat"], route_count)
        points.extend(line)
    out = {"label": "Height probe points for Cesium for Unreal: start, goal, relay and radar of %s, a grid across its ground raster, points along its route." % mission_id,
           "mission_id": mission_id, "raster": os.path.basename(raster), "box": {"west": grid.west, "south": grid.south, "east": grid.east, "north": grid.north},
           "route_length_m": route_length, "points": points}
    return out, raster


def make_points(raster_path, mission_path, grid_count, route_count):
    grid = geo.HeightGrid.from_file(raster_path)
    points = grid_points(grid, grid_count)
    notes = []
    for pid, lon, lat in NAMED_POINTS:
        inside = grid.west <= lon <= grid.east and grid.south <= lat <= grid.north
        points.append({"id": pid, "lon": lon, "lat": lat})
        if not inside:
            notes.append("%s is outside the raster box" % pid)
    route_length = None
    if mission_path:
        with open(mission_path, "r") as handle:
            mission = json.load(handle)
        line, route_length = route_line_points(mission["route"]["polyline_lonlat"], route_count)
        points.extend(line)
    doc = {"label": "Height probe points for Cesium for Unreal. Grid across the raster box, named points, and points along the PETREL route.",
           "raster": os.path.basename(raster_path), "box": {"west": grid.west, "south": grid.south, "east": grid.east, "north": grid.north},
           "route_length_m": route_length, "points": points}
    return doc, notes


# --------------------------------------------------------------------------- summarise

def _stats(diffs):
    if not diffs:
        return {"n": 0}
    n = len(diffs)
    mean = sum(diffs) / n
    rms = math.sqrt(sum(d * d for d in diffs) / n)
    ordered = sorted(diffs)
    median = ordered[n // 2] if n % 2 else 0.5 * (ordered[n // 2 - 1] + ordered[n // 2])
    return {"n": n, "mean": mean, "median": median, "rms": rms, "max_abs": max(abs(d) for d in diffs),
            "rms_about_mean": math.sqrt(sum((d - mean) ** 2 for d in diffs) / n)}


def _tile_flip(value, origin_offset):
    """Mirror `value` (degrees) inside its tile: the tile index is floor((value + offset) / TILE_DEG)."""
    shifted = value + origin_offset
    lo = math.floor(shifted / TILE_DEG) * TILE_DEG
    return lo + (lo + TILE_DEG - shifted) - origin_offset


def transforms(grid):
    """Name -> function (lon, lat) -> (lon', lat') used to re-sample the raster."""
    cx, cy = 0.5 * (grid.west + grid.east), 0.5 * (grid.south + grid.north)
    return {
        "baseline": lambda lon, lat: (lon, lat),
        "ns_flip": lambda lon, lat: (lon, 2 * cy - lat),
        "ew_flip": lambda lon, lat: (2 * cx - lon, lat),
        "ns_flip+ew_flip": lambda lon, lat: (2 * cx - lon, 2 * cy - lat),
        "tile_ns_flip": lambda lon, lat: (lon, _tile_flip(lat, 90.0)),
        "tile_ew_flip": lambda lon, lat: (_tile_flip(lon, 180.0), lat),
    }


def compare(points, grid, mapper):
    """Per-point differences (cesium - raster at the mapped position) for the points the raster covers."""
    rows = []
    for p in points:
        if p.get("sampled_height_m") is None:
            continue
        lon, lat = mapper(p["lon"], p["lat"])
        value = grid.sample(lon, lat)
        if value is None:
            continue
        rows.append({"id": p["id"], "lon": p["lon"], "lat": p["lat"], "cesium_m": p["sampled_height_m"], "raster_m": value,
                     "diff_m": p["sampled_height_m"] - value})
    return rows


def best_shift(points, grid, max_m=300.0, step_m=10.0):
    """Exhaustive search of an east/north shift of the raster (metres) minimising the RMS."""
    lat0 = 0.5 * (grid.south + grid.north)
    kx, ky = 111320.0 * math.cos(math.radians(lat0)), 110574.0
    best = None
    steps = int(max_m / step_m)
    for ie in range(-steps, steps + 1):
        for in_ in range(-steps, steps + 1):
            de, dn = ie * step_m, in_ * step_m
            rows = compare(points, grid, lambda lon, lat, de=de, dn=dn: (lon + de / kx, lat + dn / ky))
            if len(rows) < max(5, len(points) // 2):
                continue
            rms = math.sqrt(sum(r["diff_m"] ** 2 for r in rows) / len(rows))
            if best is None or rms < best[0]:
                best = (rms, de, dn, len(rows))
    return best


def analyse(results, grid, top=10):
    points = results["points"]
    out = {"hypotheses": {}, "worst": [], "unsampled": [p["id"] for p in points if not p.get("sampled")]}
    base_rows = None
    for name, mapper in transforms(grid).items():
        rows = compare(points, grid, mapper)
        out["hypotheses"][name] = _stats([r["diff_m"] for r in rows])
        if name == "baseline":
            base_rows = rows
    out["worst"] = sorted(base_rows or [], key=lambda r: -abs(r["diff_m"]))[:top]
    shift = best_shift(points, grid)
    if shift:
        out["hypotheses"]["best_shift"] = {"rms": shift[0], "east_m": shift[1], "north_m": shift[2], "n": shift[3]}
    base = out["hypotheses"].get("baseline", {})
    verdicts = []
    if base.get("n"):
        threshold = 0.4 * base["rms"]
        for name, s in out["hypotheses"].items():
            if name == "baseline" or not s.get("n", 1):
                continue
            if name == "best_shift":
                if (s["east_m"] or s["north_m"]) and s["rms"] < threshold:
                    verdicts.append("a horizontal shift of the raster by %+.0f m east, %+.0f m north brings the RMS from %.1f to %.1f m" % (s["east_m"], s["north_m"], base["rms"], s["rms"]))
            elif s["rms"] < threshold and s["rms"] < 5.0:
                verdicts.append("%s explains it: RMS %.1f m -> %.1f m" % (name, base["rms"], s["rms"]))
        if not verdicts:
            if base["rms"] < 3.0:
                verdicts.append("the raster matches what Cesium renders (RMS %.1f m, mean %+.1f m)" % (base["rms"], base["mean"]))
            else:
                verdicts.append("the raster and the rendered terrain disagree (RMS %.1f m, mean %+.1f m) and none of the mirror, per-tile flip or shift hypotheses explains it" % (base["rms"], base["mean"]))
                if base["rms_about_mean"] < 0.4 * base["rms"]:
                    verdicts.append("most of the difference is a constant offset of %+.1f m: look at the vertical datum" % base["mean"])
    else:
        verdicts.append("no point had both a Cesium height and raster coverage")
    out["verdict"] = verdicts
    return out


def format_summary(results, analysis):
    lines = []
    s = results.get("summary", {})
    lines.append("probe ok=%s points=%s sampled=%s in %.1f s%s" % (results.get("ok"), s.get("points"), s.get("sampled"), results.get("seconds", 0.0),
                                                                    ("  FAIL: " + results["fail_reason"]) if results.get("fail_reason") else ""))
    if analysis["unsampled"]:
        lines.append("unsampled: " + ", ".join(analysis["unsampled"][:20]))
    lines.append("")
    lines.append("%-18s %4s %9s %9s %9s %9s" % ("hypothesis", "n", "mean_m", "rms_m", "max_abs_m", "median_m"))
    for name, st in analysis["hypotheses"].items():
        if name == "best_shift":
            lines.append("%-18s %4d  rms %.2f at east %+.0f m, north %+.0f m" % (name, st["n"], st["rms"], st["east_m"], st["north_m"]))
        elif st.get("n"):
            lines.append("%-18s %4d %9.2f %9.2f %9.2f %9.2f" % (name, st["n"], st["mean"], st["rms"], st["max_abs"], st["median"]))
        else:
            lines.append("%-18s %4d (no covered points)" % (name, 0))
    lines.append("")
    lines.append("worst points (baseline, cesium - raster):")
    lines.append("%-20s %11s %10s %9s %9s %9s" % ("id", "lon", "lat", "cesium_m", "raster_m", "diff_m"))
    for r in analysis["worst"]:
        lines.append("%-20s %11.6f %10.6f %9.2f %9.2f %+9.2f" % (r["id"], r["lon"], r["lat"], r["cesium_m"], r["raster_m"], r["diff_m"]))
    lines.append("")
    lines.append("verdict:")
    lines.extend("  - " + v for v in analysis["verdict"])
    return "\n".join(lines)


def summarize_file(results_path, raster_path, top):
    with open(results_path, "r") as handle:
        results = json.load(handle)
    grid = geo.HeightGrid.from_file(raster_path)
    # normalise the C++ results: points carry sampled/sampled_height_m
    for p in results["points"]:
        if not p.get("sampled"):
            p["sampled_height_m"] = None
    analysis = analyse(results, grid, top)
    return results, analysis


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    sub = parser.add_subparsers(dest="cmd", required=True)
    m = sub.add_parser("make")
    m.add_argument("--raster", default=DEFAULT_RASTER)
    m.add_argument("--mission", default=DEFAULT_MISSION)
    m.add_argument("--mission-id", default=None, help="a mission_id of Config/missions.json: start/goal/relay/radar + grid + route, on that mission's ground raster")
    m.add_argument("--grid", type=int, default=8)
    m.add_argument("--route-points", type=int, default=20)
    m.add_argument("--out", required=True)
    s = sub.add_parser("summarize")
    s.add_argument("--results", required=True)
    s.add_argument("--raster", default=DEFAULT_RASTER)
    s.add_argument("--top", type=int, default=10)
    args = parser.parse_args(argv)
    if args.cmd == "make" and args.mission_id:
        doc, raster = mission_points(args.mission_id, args.grid, args.route_points)
        os.makedirs(os.path.dirname(os.path.abspath(args.out)), exist_ok=True)
        with open(args.out, "w") as handle:
            json.dump(doc, handle, indent=1)
        print("wrote %d points to %s (mission %s, raster %s)" % (len(doc["points"]), args.out, args.mission_id, raster))
        return 0
    if args.cmd == "make":
        doc, notes = make_points(args.raster, args.mission, args.grid, args.route_points)
        os.makedirs(os.path.dirname(os.path.abspath(args.out)), exist_ok=True)
        with open(args.out, "w") as handle:
            json.dump(doc, handle, indent=1)
        print("wrote %d points to %s (grid %d x %d, %d named, route %s)" % (len(doc["points"]), args.out, args.grid, args.grid, len(NAMED_POINTS),
                                                                          "none" if doc["route_length_m"] is None else "%.0f m" % doc["route_length_m"]))
        for note in notes:
            print("note: " + note)
        return 0
    results, analysis = summarize_file(args.results, args.raster, args.top)
    print(format_summary(results, analysis))
    return 0


if __name__ == "__main__":
    sys.exit(main())
