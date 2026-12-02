"""5-point alignment check for one mission map (WS4 gt-world). Run INSIDE the full editor (not -nullrhi) with the ion credential in the
environment so Cesium World Terrain streams; it ticks for a while, so it needs the editor to keep running.

  CESIUM_ION_TOKEN="$(cat <your authoring token file>)" "<UE>/Engine/Binaries/Mac/UnrealEditor.app/Contents/MacOS/UnrealEditor" \
      <proj>/GroundTruth.uproject -ExecutePythonScript="<abs>/world_check_alignment.py --mission synthetic_petrel --quit"

Options (or GT_WORLD_ARGS): --mission ID (exactly one per run), --variant default|google (which map to open), --plan (print the five
points from the baked headers; needs no editor), --timeout SECONDS (tile wait per point, default 90), --quit (close the editor when
the check finishes; without it the editor stays open for inspection).

Why it sets keep-alive: with -ExecutePythonScript the PythonScriptPlugin closes the editor on the tick after the script returns unless
UEditorPythonScriptingLibrary's keep-alive flag is set (first editor run, 2026-11-09: the editor exited 0.3 s after this script started).
This script is tick-driven, so it sets the flag first and clears it (or quits) when the check is finished or has failed.

What it measures, at five asymmetric points that sit on mesh nodes of the baked floor (so no interpolation noise):
  A. ground raster (what the flight core and the floor were baked from) against the RENDERED terrain (a downward trace on Cesium World
     Terrain physics meshes; the camera is moved over each point and the tileset is waited on). This is the plan's "within 1 m" check.
     For a synthetic mission it is not applicable (fictional ground) and is reported without a verdict.
  B. floor raster against the PLACED FLOOR MESH (a trace on the floor actor with a temporary Visibility collision). This checks the
     anchor, scale, axes and curvature convention of the placement, and is meaningful for synthetic floors too.
  C. origin probe: rendered terrain height at the georeference origin, and the anchor height that would put the floor's own ground at
     that terrain (suggested values for missions.json; not applied).
Results: Saved/GroundTruth/world/alignment_<mission>.json and one summary block in the log. The level is left DIRTY (the temporary
collision is restored but not saved); the script never saves it. Not run by its author: every trace call is UNVERIFIED API use.
Google Photorealistic 3D Tiles are never traced or measured here: only the Cesium World Terrain tagged gt:tileset:cwt and the floor.
"""
import json
import os
import sys
import time

sys.dont_write_bytecode = True
HERE = os.path.dirname(os.path.abspath(__file__))
if HERE not in sys.path:
    sys.path.insert(0, HERE)

import world_geo as geo  # noqa: E402

# (column fraction, row fraction) of the five points: asymmetric on purpose so a mirrored or rotated placement shows up.
POINT_FRACTIONS = ((0.50, 0.50), (0.68, 0.36), (0.31, 0.42), (0.37, 0.77), (0.82, 0.71))


def parse_args(argv):
    opts = {"mission": None, "variant": "default", "plan": False, "timeout": 90.0, "quit": False}
    args = list(argv)
    if not args and os.environ.get("GT_WORLD_ARGS"):
        args = os.environ["GT_WORLD_ARGS"].split()
    index = 0
    while index < len(args):
        arg = args[index]
        if arg in ("--mission", "--variant", "--timeout"):
            index += 1
            if index >= len(args):
                raise SystemExit("%s needs a value" % arg)
            opts[arg[2:]] = float(args[index]) if arg == "--timeout" else args[index]
        elif arg in ("--plan", "--quit"):
            opts[arg[2:]] = True
        else:
            raise SystemExit("unknown argument %r" % arg)
        index += 1
    if not opts["mission"]:
        raise SystemExit("choose --mission ID (one mission per run: the check leaves the level dirty)")
    if opts["variant"] not in ("default", "google"):
        raise SystemExit("--variant must be default or google")
    return opts


def pick_points(mission, project_dir):
    """The five check points as dicts. Pure Python (reads the baked header and rasters); used by --plan, the editor run and the tests.

    lon/lat are the raster node's position in the BAKED frame. world_lon/world_lat are where the same ENU point lands once the floor is
    placed at floor.anchor (equal to lon/lat for a native floor, elsewhere for a rehosted synthetic floor). expected_*_world_m is the
    ellipsoidal height the placed floor mesh (or the real terrain, for a native floor) should have there:
    anchor height + (raster height - header mesh-origin height). The curvature drop of the frame and the d^2/2R in the ellipsoid cancel."""
    floor = mission["floor"]
    folder = os.path.join(project_dir, floor["dir"])
    ground = geo.HeightGrid.from_file(os.path.join(folder, floor["ground_raster"]))
    floor_grid = geo.HeightGrid.from_file(os.path.join(folder, floor["floor_raster"]))
    stride = max(1, int(round(mission["terrain_box"]["mesh_cell_m"] / mission["terrain_box"]["floor_cell_m"])))
    origin = floor["header_mesh_origin"]
    anchor = floor["anchor"]
    frame = geo.EnuFrame(origin["lat"], origin["lon"], origin["height_m"])
    anchor_frame = geo.EnuFrame(anchor["lat"], anchor["lon"], anchor["height_m"])
    points = []
    for index, (fc, fr) in enumerate(POINT_FRACTIONS):
        col = int(round(fc * (ground.cols - 1) / stride)) * stride
        row = int(round(fr * (ground.rows - 1) / stride)) * stride
        col, row = min(col, ground.cols - 1), min(row, ground.rows - 1)
        lon, lat = ground.node_lonlat(row, col)
        e, n, _u = frame.llh_to_enu(lat, lon, origin["height_m"])
        wlat, wlon, _h = anchor_frame.enu_to_llh(e, n, 0.0)
        g, f = float(ground.at(row, col)), float(floor_grid.at(row, col))
        points.append({"index": index, "row": row, "col": col, "lon": lon, "lat": lat, "enu_m": [round(e, 2), round(n, 2)],
                       "world_lon": wlon, "world_lat": wlat,
                       "raster_ground_abs_m": g, "raster_floor_abs_m": f,
                       "expected_ground_world_m": anchor["height_m"] + (g - origin["height_m"]),
                       "expected_floor_world_m": anchor["height_m"] + (f - origin["height_m"])})
    return points


def summarise(points, tolerance_m, ground_applicable):
    """Verdicts from per-point measurements (pure; unit-tested). Each point may carry terrain_abs_m and floor_mesh_abs_m (or None)."""
    ground_diffs, mesh_diffs = [], []
    for p in points:
        if p.get("terrain_abs_m") is not None:
            p["ground_diff_m"] = round(p["terrain_abs_m"] - p["expected_ground_world_m"], 3)
            ground_diffs.append(p["ground_diff_m"])
        if p.get("floor_mesh_abs_m") is not None:
            p["floor_mesh_diff_m"] = round(p["floor_mesh_abs_m"] - p["expected_floor_world_m"], 3)
            mesh_diffs.append(p["floor_mesh_diff_m"])
    out = {"tolerance_m": tolerance_m, "points_measured_terrain": len(ground_diffs), "points_measured_floor_mesh": len(mesh_diffs)}
    if ground_diffs:
        out["ground_vs_rendered_terrain_m"] = {"max_abs": round(max(abs(d) for d in ground_diffs), 3),
                                               "mean": round(sum(ground_diffs) / len(ground_diffs), 3), "diffs": ground_diffs}
    if mesh_diffs:
        out["floor_mesh_vs_raster_m"] = {"max_abs": round(max(abs(d) for d in mesh_diffs), 3), "diffs": mesh_diffs}
    if len(mesh_diffs) == 5:
        out["floor_mesh_verdict"] = "PASS" if max(abs(d) for d in mesh_diffs) <= tolerance_m else "FAIL"
    else:
        out["floor_mesh_verdict"] = "INCOMPLETE (%d of 5 points measured)" % len(mesh_diffs)
    if not ground_applicable:
        out["ground_verdict"] = "NOT APPLICABLE (synthetic ground is fictional; differences shown for information only)"
    elif len(ground_diffs) == 5:
        out["ground_verdict"] = "PASS" if max(abs(d) for d in ground_diffs) <= tolerance_m else "FAIL"
    else:
        out["ground_verdict"] = "INCOMPLETE (%d of 5 points measured)" % len(ground_diffs)
    return out


# --------------------------------------------------------------------------- editor part (a coroutine driven by Slate ticks)

class Driver:
    """Runs a generator on editor ticks. The generator yields ('sleep', seconds) or ('until', predicate, timeout_seconds) and receives
    True when an 'until' timed out, else False (None on the first send)."""

    def __init__(self, unreal, generator, on_done):
        self.unreal, self.gen, self.on_done = unreal, generator, on_done
        self.wake, self.pred, self.deadline = 0.0, None, 0.0
        self.send_value = None
        self.handle = unreal.register_slate_post_tick_callback(self.tick)

    def finish(self, error=None):
        try:
            self.unreal.unregister_slate_post_tick_callback(self.handle)
        except Exception:  # noqa: BLE001
            pass
        self.on_done(error)

    def tick(self, _dt):
        now = time.time()
        try:
            if self.pred is not None:
                if self.pred():
                    self.send_value = False
                elif now >= self.deadline:
                    self.send_value = True
                else:
                    return
                self.pred = None
            elif now < self.wake:
                return
            step = self.gen.send(self.send_value)
            if step[0] == "sleep":
                self.wake, self.send_value = now + step[1], False
            else:
                self.pred, self.deadline = step[1], now + step[2]
        except StopIteration:
            self.finish()
        except Exception as exc:  # noqa: BLE001
            import traceback
            self.finish("%s\n%s" % (exc, traceback.format_exc()))


# Output order of GameplayStatics::BreakHitResult (the HitResult struct has no exported fields in Python, only to_dict()/to_tuple()).
HIT_TUPLE_ORDER = ("blocking_hit", "initial_overlap", "time", "distance", "location", "impact_point", "normal", "impact_normal", "phys_mat",
                   "hit_actor", "hit_component", "hit_bone_name", "bone_name", "hit_item", "element_index", "face_index", "trace_start", "trace_end")
TRACE_PROFILE = "BlockAll"      # engine collision profile (BaseEngine.ini): WorldStatic object type, blocks everything (fallback trace only)
# Runtime evidence (editor log, 2026-11-09): the TraceTypeQuery entry TRACE_TYPE_QUERY1 exists but is deprecated: "Use 'TraceTypeQuery.ECC_VISIBILITY'".
TRACE_CHANNEL_NAMES = ("ECC_VISIBILITY", "TRACE_TYPE_QUERY1")


def hit_fields(result):
    """Normalises what line_trace_single_by_profile returns ((bool, HitResult) or HitResult) into a dict keyed like BreakHitResult's outputs.

    Verified against the 5.8.3 sources: FHitResult exports no properties to Python; UStruct.to_dict() calls the struct's native break
    function (GameplayStatics.BreakHitResult) and keys the dict by the Pythonized output names; to_tuple() gives the same values in order.
    The ETraceTypeQuery header entries are UMETA(Hidden), but the editor log shows the Python enum still has ECC_VISIBILITY, so the
    channel trace is the primary path and the by-profile trace (which takes a profile name) is the fallback."""
    candidate = result
    if isinstance(result, tuple):
        candidate = next((item for item in result if hasattr(item, "to_dict") or hasattr(item, "to_tuple")), None)
    if candidate is None:
        return None
    try:
        raw = dict(candidate.to_dict())
    except Exception:  # noqa: BLE001
        raw = dict(zip(HIT_TUPLE_ORDER, candidate.to_tuple()))
    return {(k[2:] if k.startswith("b_") else k): v for k, v in raw.items()}      # tolerate "b_blocking_hit" vs "blocking_hit"


def same_actor(a, b):
    if a is None or b is None:
        return False
    if a is b:
        return True
    try:
        return a.get_path_name() == b.get_path_name()
    except Exception:  # noqa: BLE001
        return False


def run_check(wc, unreal, doc, mission, opts, points):
    """Generator doing the whole check. Every stage records its own errors in result['errors'] instead of aborting, so a partial
    result file (with raw trace diagnostics) is always written. Returns the result dict."""
    result = {"mission_id": mission["mission_id"], "aircraft_id": mission["aircraft_id"], "variant": opts["variant"],
              "synthetic": mission["synthetic"], "points": points, "ok": False, "errors": [], "diagnostics": []}

    def stage_error(stage, exc):
        import traceback
        result["errors"].append({"stage": stage, "error": str(exc), "trace": traceback.format_exc().splitlines()[-4:]})
        wc.error("stage %s failed: %s" % (stage, exc))

    map_path = mission["map_google_variant"] if opts["variant"] == "google" else mission["map"]
    levels = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem)
    if not levels.load_level(map_path):
        raise RuntimeError("could not load " + map_path + " (build it first with world_build_map.py)")
    editor = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem)
    world = editor.get_editor_world()
    cwt = (wc.actors_with_tag(world, wc.T_CWT) or [None])[0]
    floor_actor = (wc.actors_with_tag(world, wc.T_FLOOR) or [None])[0]
    georef = (unreal.GameplayStatics.get_all_actors_of_class(world, unreal.CesiumGeoreference) or [None])[0]
    if not (cwt and floor_actor and georef):
        raise RuntimeError("the map lacks the tagged Cesium World Terrain, floor actor or georeference (tags %s, %s)" % (wc.T_CWT, wc.T_FLOOR))
    comp = floor_actor.get_editor_property("static_mesh_component")
    result["cwt_max_screen_space_error"] = float(cwt.get_editor_property("maximum_screen_space_error"))

    def progress():
        # LoadProgress is a UPROPERTY(BlueprintGetter=...): exported as the property `load_progress`, not as a get_ method (PyGenUtil skips getters).
        try:
            return float(cwt.get_editor_property("load_progress"))
        except Exception:  # noqa: BLE001
            return float(cwt.get_load_progress())

    def to_unreal(lon, lat, h):
        return georef.transform_longitude_latitude_height_position_to_unreal(unreal.Vector(lon, lat, h))

    def to_llh(vec):
        v = georef.transform_unreal_position_to_longitude_latitude_height(vec)
        return v.x, v.y, v.z

    def move_camera(lon, lat, h):
        editor.set_level_viewport_camera_info(to_unreal(lon, lat, h + 250.0), unreal.Rotator(0, -90, 0))

    def trace(lon, lat, h, target, ignore):
        """One downward trace between h+1500 m and h-1500 m. Returns the ellipsoidal height of the first blocking hit when it is on `target`,
        else None. The first few raw outcomes are kept in result['diagnostics'] to make a failed run debuggable."""
        top, bottom = to_unreal(lon, lat, h + 1500.0), to_unreal(lon, lat, h - 1500.0)
        channel = next((getattr(unreal.TraceTypeQuery, name) for name in TRACE_CHANNEL_NAMES if hasattr(unreal.TraceTypeQuery, name)), None)
        if channel is not None:
            raw = unreal.SystemLibrary.line_trace_single(world, top, bottom, channel, True, ignore, unreal.DrawDebugTrace.NONE, True)
        else:
            raw = unreal.SystemLibrary.line_trace_single_by_profile(world, top, bottom, TRACE_PROFILE, True, ignore, unreal.DrawDebugTrace.NONE, True)
        fields = hit_fields(raw)
        note = {"blocking": bool(fields and fields.get("blocking_hit")), "keys": sorted(fields) if fields else None}
        if fields and fields.get("blocking_hit"):
            actor = fields.get("hit_actor")
            note["actor"] = actor.get_actor_label() if actor is not None else None
            note["on_target"] = same_actor(actor, target)
        if len(result["diagnostics"]) < 12:
            result["diagnostics"].append(note)
        if fields and fields.get("blocking_hit") and same_actor(fields.get("hit_actor"), target):
            return to_llh(fields["impact_point"])[2]
        return None

    def ready_when_hit(lon, lat, h, target, ignore, store):
        """Predicate for ('until', ...): tiles reported loaded for 2 s, then a trace once a second until it hits `target`."""
        state = {"loaded_since": None, "last_trace": 0.0}

        def check():
            now = time.time()
            if progress() >= 100.0:
                state["loaded_since"] = state["loaded_since"] or now
            else:
                state["loaded_since"] = None
            if state["loaded_since"] is None or now - state["loaded_since"] < 2.0 or now - state["last_trace"] < 1.0:
                return False
            state["last_trace"] = now
            height = trace(lon, lat, h, target, ignore)
            if height is None:
                return False
            store["height"] = height
            return True
        return check

    # --- C. origin probe and A. terrain, one camera stop per point
    origin = mission["origin"]
    probes = [("origin", origin["lon"], origin["lat"], origin["height_m"])] + \
             [("p%d" % p["index"], p["world_lon"], p["world_lat"], p["expected_ground_world_m"]) for p in points]
    terrain = {}
    consecutive_timeouts = 0
    try:
        for name, lon, lat, h in probes:
            move_camera(lon, lat, h)
            store = {}
            timed_out = yield ("until", ready_when_hit(lon, lat, h, cwt, [floor_actor], store), opts["timeout"])
            terrain[name] = {"height": store.get("height"), "timed_out": bool(timed_out and "height" not in store), "load_progress": progress()}
            wc.log("probe %s: terrain height %s (tile load progress %.0f%%%s)" % (name, terrain[name]["height"], terrain[name]["load_progress"],
                                                                                  ", TIMED OUT without a hit" if terrain[name]["timed_out"] else ""))
            consecutive_timeouts = consecutive_timeouts + 1 if terrain[name]["timed_out"] else 0
            if consecutive_timeouts >= 2:
                stage_error("terrain", RuntimeError("two probes in a row found no terrain hit within %.0f s; skipping the rest (tiles not loading, no "
                                                    "physics meshes, or the trace does not reach them; see diagnostics)" % opts["timeout"]))
                break
    except Exception as exc:  # noqa: BLE001
        stage_error("terrain", exc)
    result["origin_probe"] = terrain.get("origin")
    for p in points:
        t = terrain.get("p%d" % p["index"]) or {}
        p["terrain_abs_m"] = t.get("height")
        p["terrain_tiles_ready"] = bool(t) and not t.get("timed_out")
    if (terrain.get("origin") or {}).get("height") is not None:
        rendered = terrain["origin"]["height"]
        result["suggested"] = {
            "origin_height_m": round(rendered, 2),
            "note": "Rendered terrain height (ellipsoidal) at the georeference origin. Put it in the mission's origin.height_m and floor.anchor.height_m "
                    "(they are one value) so the floor's own ground at the box centre sits on this terrain. A suggestion; nothing was changed."}

    # --- B. floor mesh. The floor component's default responses block everything (StaticMesh default profile), so only its collision
    # ENABLED state is switched, temporarily; the terrain actor is ignored so the first blocking hit is the floor.
    original_enabled = None
    try:
        original_enabled = comp.get_collision_enabled()
        comp.set_collision_enabled(unreal.CollisionEnabled.QUERY_ONLY)
        yield ("sleep", 0.5)
        for p in points:
            p["floor_mesh_abs_m"] = trace(p["world_lon"], p["world_lat"], p["expected_floor_world_m"], floor_actor, [cwt])
    except Exception as exc:  # noqa: BLE001
        stage_error("floor_mesh", exc)
    finally:
        try:
            comp.set_collision_enabled(original_enabled if original_enabled is not None else unreal.CollisionEnabled.NO_COLLISION)
        except Exception as exc:  # noqa: BLE001
            stage_error("restore_collision", exc)

    tolerance = mission["alignment_check"]["tolerance_m"]
    result["summary"] = summarise(points, tolerance, mission["alignment_check"]["expected_to_match_rendered_terrain"])
    ground = result["summary"]["ground_verdict"]
    result["ok"] = (not result["errors"] and result["summary"]["floor_mesh_verdict"] == "PASS"
                    and (ground == "PASS" or ground.startswith("NOT APPLICABLE")))
    return result


def main(argv=None):
    opts = parse_args(sys.argv[1:] if argv is None else argv)
    import world_missions_schema as schema
    doc = schema.load_missions()
    errors = schema.validate_document(doc, check_hashes=False)
    if errors:
        print("[GT-WORLD] missions.json is invalid:")
        for line in errors:
            print("  - " + line)
        return 1
    matches = [m for m in doc["missions"] if m["mission_id"] == opts["mission"]]
    if not matches:
        raise SystemExit("no mission %r" % opts["mission"])
    mission = matches[0]
    if opts["plan"]:
        project = os.path.dirname(HERE)
        print("[GT-WORLD] alignment points for %s (on mesh nodes; raster values from the baked files):" % mission["mission_id"])
        for p in pick_points(mission, project):
            print("  #%d row %d col %d  ENU %s  baked lon/lat %.6f, %.6f  world lon/lat %.6f, %.6f  raster ground %.2f floor %.2f  "
                  "expected world ground %.2f floor %.2f"
                  % (p["index"], p["row"], p["col"], p["enu_m"], p["lon"], p["lat"], p["world_lon"], p["world_lat"], p["raster_ground_abs_m"],
                     p["raster_floor_abs_m"], p["expected_ground_world_m"], p["expected_floor_world_m"]))
        return 0

    import unreal
    import world_common as wc
    wc.keep_python_alive(True)          # must come first: see the module docstring
    try:
        points = pick_points(mission, wc.project_dir())
    except Exception as exc:  # noqa: BLE001
        wc.error("cannot pick the alignment points:", exc)
        wc.write_result("alignment_%s" % mission["mission_id"], {"ok": False, "error": str(exc), "mission_id": mission["mission_id"]})
        wc.keep_python_alive(False)
        return 1
    wc.log("alignment check for", mission["mission_id"], "variant", opts["variant"], "- the editor must stay running and in the foreground")
    holder = {}

    def done(error):
        if error:
            wc.error(error)
            wc.write_result("alignment_%s" % mission["mission_id"], {"ok": False, "error": error, "mission_id": mission["mission_id"]})
        else:
            result = holder["result"]
            wc.write_result("alignment_%s" % mission["mission_id"], result)
            s = result["summary"]
            wc.log("floor mesh vs raster:", s.get("floor_mesh_vs_raster_m"), "->", s["floor_mesh_verdict"])
            wc.log("ground raster vs rendered terrain:", s.get("ground_vs_rendered_terrain_m"), "->", s["ground_verdict"])
            wc.log("suggested origin height:", result.get("suggested"))
            for item in result.get("errors", []):
                wc.error("stage error:", item)
            wc.log("first trace diagnostics:", result.get("diagnostics", [])[:4])
        if opts["quit"]:
            wc.quit_editor()
        else:
            wc.log("finished; the editor stays open (keep-alive is still set). Close it by hand, or run with --quit next time.")

    def runner():
        result = yield from run_check(wc, unreal, doc, mission, opts, points)
        holder["result"] = result

    Driver(unreal, runner(), done)
    wc.log("check is running on editor ticks; the script has returned but the editor is being kept alive")
    return 0


if __name__ == "__main__":
    main()
