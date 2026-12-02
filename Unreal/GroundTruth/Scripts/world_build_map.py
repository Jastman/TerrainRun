"""Build the greybox mission level(s) from Config/missions.json (WS4 gt-world). Run INSIDE the editor; see Docs/GroundTruth/WORLD.md.

  UnrealEditor GroundTruth.uproject -ExecutePythonScript="<abs path>/world_build_map.py --mission synthetic_petrel --quit"

Options (also accepted through the environment variable GT_WORLD_ARGS when the command line cannot carry them):
  --mission ID       build this mission (repeatable);  --aircraft PETREL  the same by aircraft id (repeatable);  --all
  --variant default|google|osm|osm_landmarks   osm: CWT + imagery + Cesium OSM Buildings (ion 96188) with the authored material, built to <plain map>_OSM;
                     osm_landmarks: the same plus procedural hero landmarks, <plain map>_OSM_Landmarks (Scripts/look_osm.py). default: Cesium World Terrain + imagery; google: adds the Google Photorealistic 3D Tiles as the PICTURE
                     (written to the mission's map_google_variant). The Google layer is absent from default maps.
  --replace          overwrite an existing map (builds a temporary map, saves it over the old one, then deletes the temporary map)
                     WINDOWS 2026-11-29: on the Windows PC the save over an existing map hit the editor ensure "ExistingObject == 0" (ObjectTools.cpp:1015), which deleted the old
                     map and left the temporary _Build_<mission>_<time> map. Recovery that worked: re-run WITHOUT --replace (the map is gone, so it saves directly), then delete the leftover
                     _Build_*.umap files. Keep a copy of the old map first.
  --replace-assets   delete and re-import this script's own floor mesh assets when they already exist
  --plan             print what would be built and exit; needs no editor and does not import unreal
  --no-hash          skip hashing the baked floor files while validating
  --quit             quit the editor when done (redundant with -ExecutePythonScript, which closes the editor itself after the script returns)
  --keep-open        keep the editor open afterwards for inspection (sets the PythonScriptPlugin keep-alive flag; close the editor by hand)

Each map gets: CesiumGeoreference at the mission origin, Cesium World Terrain (ion asset 1) with imagery, CesiumSunSky + fog + post
process, the translucent radar floor mesh anchored with a CesiumGlobeAnchor (east-south-up at the floor anchor), greybox markers
(radar, route, start, goal, relay) attached to the floor actor, and a PlayerStart at the route start. The ion credential is never
read or stored here; the saved map is scanned for a credential-shaped string.

Everything is SYNTHETIC and ILLUSTRATIVE. This script has NOT been run in an editor by its author.
"""
import os
import sys
import time

sys.dont_write_bytecode = True
HERE = os.path.dirname(os.path.abspath(__file__))
if HERE not in sys.path:
    sys.path.insert(0, HERE)


def parse_args(argv):
    opts = {"mission": [], "aircraft": [], "all": False, "variant": "default", "replace": False, "replace_assets": False, "plan": False,
            "no_hash": False, "quit": False, "keep_open": False}
    args = list(argv)
    if not args and os.environ.get("GT_WORLD_ARGS"):
        args = os.environ["GT_WORLD_ARGS"].split()
    index = 0
    while index < len(args):
        arg = args[index]
        if arg in ("--mission", "--aircraft", "--variant"):
            index += 1
            if index >= len(args):
                raise SystemExit("%s needs a value" % arg)
            if arg == "--variant":
                opts["variant"] = args[index]
            else:
                opts[arg[2:]].append(args[index])
        elif arg in ("--all", "--replace", "--replace-assets", "--plan", "--no-hash", "--quit", "--keep-open"):
            opts[arg[2:].replace("-", "_")] = True
        else:
            raise SystemExit("unknown argument %r" % arg)
        index += 1
    if opts["variant"] not in ("default", "google", "osm", "osm_landmarks"):
        raise SystemExit("--variant must be default, google, osm or osm_landmarks")
    return opts


def select_missions(doc, opts):
    """--all and --aircraft take only VISIBLE missions (a mission with hidden: true is a superseded revision kept for the record); a hidden one can
    still be built by naming it with --mission."""
    missions = doc["missions"]
    visible = [m for m in missions if not m.get("hidden")]
    if opts["all"]:
        return list(visible)
    chosen = []
    for wanted in opts["mission"]:
        match = [m for m in missions if m["mission_id"] == wanted]
        if not match:
            raise SystemExit("no mission %r in missions.json (have %s)" % (wanted, ", ".join(m["mission_id"] for m in missions)))
        chosen.extend(match)
    for wanted in opts["aircraft"]:
        match = [m for m in visible if m["aircraft_id"] == wanted.upper()]
        if not match:
            raise SystemExit("no mission for aircraft %r" % wanted)
        chosen.extend(match)
    if not chosen:
        raise SystemExit("choose --mission ID, --aircraft NAME or --all")
    seen, unique = set(), []
    for mission in chosen:
        if mission["mission_id"] not in seen:
            seen.add(mission["mission_id"])
            unique.append(mission)
    return unique


def target_map(mission, variant):
    """Map asset path for a variant. osm / osm_landmarks are not in missions.json: they sit beside the plain (non-Google) map,
    <plain map>_OSM and <plain map>_OSM_Landmarks, so the mission's map entries are never touched."""
    if variant == "google":
        return mission["map_google_variant"]
    if variant in ("osm", "osm_landmarks"):
        plain = min((mission["map"], mission["map_google_variant"]), key=len)
        # 2026-11-29: Manhattan's missions.json `map` IS the OSM map (GT_Lantern_Manhattan_OSM), so strip an existing OSM suffix first; otherwise the build wrote ..._OSM_OSM.
        for suffix in ("_OSM_Landmarks", "_OSM"):
            if plain.endswith(suffix):
                plain = plain[:-len(suffix)]
                break
        return plain + ("_OSM" if variant == "osm" else "_OSM_Landmarks")
    return mission["map"]


def plan_lines(doc, missions, variant):
    lines = []
    for m in missions:
        target = target_map(m, variant)
        f = m["floor"]
        lines.append("%s (%s) -> %s" % (m["mission_id"], m["aircraft_id"], target))
        lines.append("    origin %.5f, %.5f, h %.1f m (confirmed=%s, SYNTHETIC=%s); floor anchor %s at h %.1f m"
                     % (m["origin"]["lat"], m["origin"]["lon"], m["origin"]["height_m"], m["origin"]["confirmed"], m["synthetic"],
                        f["anchor"]["placement"], f["anchor"]["height_m"]))
        lines.append("    floor %s/%s (%s); route %d points, %.0f m; relay prewarm %.0f m; par %.0f s"
                     % (f["dir"], f["mesh_lod0"], f["content_hash"][:12], len(m["route_enu_m"]), m["route_length_m"],
                        m["relay"]["prewarm"]["trigger_distance_m"], m["par_seconds"]))
        picture = "Google 3D Tiles (picture only) over hidden Cesium World Terrain" if variant == "google" else \
            "Cesium World Terrain + imagery + Cesium OSM Buildings (asset 96188, picture only) with the authored facade material%s" % (
                " + hero landmarks" if variant == "osm_landmarks" else "") if variant in ("osm", "osm_landmarks") else \
            "Cesium World Terrain (asset %d) + %s imagery" % (doc["defaults"]["terrain"]["ion_asset_id"], m["picture"]["imagery_source"])
        lines.append("    picture: " + picture)
    return lines


def build_one(wc, unreal, doc, mission, variant, replace, replace_assets):
    started = time.time()
    map_path = target_map(mission, variant)
    map_file = wc.asset_to_file(map_path)
    exists = os.path.exists(map_file)
    if exists and not replace:
        raise RuntimeError("%s already exists; pass --replace to overwrite it" % map_path)
    wc.log("building", mission["mission_id"], "->", map_path, "(variant %s)" % variant)

    material = wc.ensure_floor_material()
    mesh, mesh_report = wc.import_floor_meshes(mission, replace_assets, reuse_existing=variant in wc.OSM_VARIANTS)
    wc.log("floor mesh imported:", mesh_report)

    levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
    build_path = map_path if not exists else "%s/_Build_%s_%d" % (wc.MAPS_DIR, mission["mission_id"], int(started))
    if not levels.new_level(build_path, False):
        raise RuntimeError("new_level failed: " + build_path)
    world = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_editor_world()
    wc.set_props(world.get_world_settings(), enable_world_bounds_checks=False)
    game_mode = wc.set_game_mode(world, doc)

    georef = wc.make_georeference(mission)
    wc.make_sky(mission, georef)
    wc.make_atmosphere_extras()
    terrain = wc.make_terrain(doc, mission, georef, variant)
    floor_actor, _anchor = wc.place_floor(mission, georef, mesh, material)
    import world_geo as geo
    ground_grid = geo.HeightGrid.from_file(os.path.join(wc.project_dir(), mission["floor"]["dir"], mission["floor"]["ground_raster"]))
    wc.place_markers_and_start(mission, floor_actor, ground_grid)
    osm_report = None
    if variant in wc.OSM_VARIANTS:
        import look_osm
        osm_report = look_osm.apply(wc, unreal, doc, mission, georef, terrain["osm"], ground_grid, variant == "osm_landmarks", replace_assets)
        wc.log("OSM look:", osm_report)

    problems = wc.verify_google_is_picture_only(world)
    if problems:
        raise RuntimeError("Google picture-only rule violated: " + "; ".join(problems))
    if not unreal.EditorLoadingAndSavingUtils.save_map(world, map_path):
        raise RuntimeError("save_map failed: " + map_path)
    if not os.path.isfile(map_file):
        raise RuntimeError("the map file was not written: " + map_file)
    if wc.scan_saved_file_for_credentials(map_file):
        raise RuntimeError("DANGER: the saved map contains a credential-shaped string; do not commit it. Delete %s and report to the orchestrator "
                           "(the string is not shown here)" % map_file)

    removed_temp = None
    if build_path != map_path:
        temp_file = wc.asset_to_file(build_path)
        removed_temp = bool(unreal.EditorAssetLibrary.delete_asset(build_path))
        if not removed_temp:
            wc.warn("temporary map could not be deleted, delete it by hand:", temp_file)

    # Reload and count what was saved (a saved file that does not reload is a failed build).
    if not levels.load_level(map_path):
        raise RuntimeError("the saved map did not reload: " + map_path)
    reloaded = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem).get_editor_world()
    counts = {tag: len(wc.actors_with_tag(reloaded, tag)) for tag in
              (wc.T_WORLD, wc.T_FLOOR, wc.T_CWT, wc.T_GOOGLE, wc.T_OSM, wc.T_RADAR, wc.T_START, wc.T_GOAL, wc.T_RELAY, wc.T_ROUTE)}
    expect = {wc.T_FLOOR: 1, wc.T_CWT: 1, wc.T_RADAR: 1, wc.T_GOAL: 1, wc.T_RELAY: 1, wc.T_ROUTE: len(wc.route_marker_indices(len(mission["route_enu_m"]))),
              wc.T_GOOGLE: 1 if variant == "google" else 0, wc.T_OSM: 1 if variant in wc.OSM_VARIANTS else 0, wc.T_START: 2}   # start marker + PlayerStart
    mismatches = {t: (counts[t], n) for t, n in expect.items() if counts[t] != n}
    result = {"ok": not mismatches, "mission_id": mission["mission_id"], "aircraft_id": mission["aircraft_id"], "variant": variant, "map": map_path,
              "map_file": map_file, "map_bytes": os.path.getsize(map_file), "tag_counts": counts, "tag_mismatches": mismatches,
              "mesh": mesh_report, "game_mode": game_mode, "imagery_asset_id": terrain["imagery_asset_id"], "osm": osm_report,
              "temp_map_deleted": removed_temp, "synthetic": mission["synthetic"], "seconds": round(time.time() - started, 1)}
    wc.write_result("build_%s_%s" % (mission["mission_id"], variant), result)
    return result


def main(argv=None):
    opts = parse_args(sys.argv[1:] if argv is None else argv)
    import world_missions_schema as schema
    doc = schema.load_missions()
    errors = schema.validate_document(doc, check_hashes=not opts["no_hash"])
    if errors:
        print("[GT-WORLD] missions.json is invalid:")
        for line in errors:
            print("  - " + line)
        return 1
    missions = select_missions(doc, opts)
    if opts["plan"]:
        print("[GT-WORLD] PLAN (nothing built):")
        for line in plan_lines(doc, missions, opts["variant"]):
            print("  " + line)
        return 0
    import unreal
    import world_common as wc
    ok = True
    if opts["keep_open"]:
        wc.keep_python_alive(True)
    try:
        wc.ensure_clean_editor()
        for mission in missions:
            result = build_one(wc, unreal, doc, mission, opts["variant"], opts["replace"], opts["replace_assets"])
            ok = ok and result["ok"]
    except Exception as exc:  # noqa: BLE001
        import traceback
        wc.error(str(exc))
        wc.error(traceback.format_exc())
        wc.write_result("build_failed", {"ok": False, "error": str(exc)})
        ok = False
    wc.log("DONE", "ALL OK" if ok else "FAILED (see the lines above)")
    if opts["quit"]:
        wc.quit_editor()
    return 0 if ok else 1


if __name__ == "__main__":
    main()
