"""Editor-side helpers for the Ground Truth world scripts (WS4 gt-world). Imports `unreal`: run inside the editor's Python.

NOTHING in this file has been run against a real editor (the author cannot run Unreal). Every Unreal API use is either copied
from a pattern that already works in the old project's scripts (fob_import.py, reimport_chairs.py, read only) or marked
UNVERIFIED in Docs/GroundTruth/WORLD.md. The Cesium ion credential is never read here: the GroundTruth module puts it into the
default ion server in memory from CESIUM_ION_TOKEN, and every tileset and overlay below keeps its own token field EMPTY so it
uses that server credential. `scan_saved_file_for_credentials` checks a saved map for a credential-shaped string.
"""
import json
import os
import re
import sys
import time

import unreal

HERE = os.path.dirname(os.path.abspath(__file__))
if HERE not in sys.path:
    sys.path.insert(0, HERE)
import world_geo as geo  # noqa: E402
import world_missions_schema as schema  # noqa: E402

TAG = "[GT-WORLD]"
GAME_ROOT = "/Game/GroundTruth"
MAPS_DIR = GAME_ROOT + "/Maps"
FLOOR_ASSET_DIR = MAPS_DIR + "/Floors"
MATERIAL_DIR = MAPS_DIR + "/Materials"
FLOOR_MATERIAL = MATERIAL_DIR + "/M_GT_FloorGreybox"
MARKER_MATERIAL = MATERIAL_DIR + "/M_GT_MarkerUnlit"
GOOGLE_ASSET_ID = 2275207          # Google Photorealistic 3D Tiles on Cesium ion: picture only

T_WORLD = "gt:world"
T_FLOOR = "gt:floor"
T_CWT = "gt:tileset:cwt"
T_GOOGLE = "gt:tileset:google-picture-only"
OSM_BUILDINGS_ASSET_ID = 96188      # Cesium OSM Buildings on Cesium ion: picture only here (the flight reads the baked raster)
T_OSM = "gt:tileset:osm-buildings-picture-only"
OSM_VARIANTS = ("osm", "osm_landmarks")
T_RADAR, T_START, T_GOAL, T_RELAY, T_ROUTE = "gt:radar", "gt:start", "gt:goal", "gt:relay", "gt:route"

EAL = unreal.EditorAssetLibrary
MEL = unreal.MaterialEditingLibrary


# --------------------------------------------------------------------------- logging and results

def log(*parts):
    unreal.log("%s %s" % (TAG, " ".join(str(p) for p in parts)))


def warn(*parts):
    unreal.log_warning("%s WARNING %s" % (TAG, " ".join(str(p) for p in parts)))


def error(*parts):
    unreal.log_error("%s ERROR %s" % (TAG, " ".join(str(p) for p in parts)))


def project_dir():
    return unreal.Paths.convert_relative_path_to_full(unreal.Paths.project_dir()).rstrip("/")


def asset_to_file(game_path, extension=".umap"):
    """/Game/GroundTruth/Maps/GT_Petrel -> <project>/Content/GroundTruth/Maps/GT_Petrel.umap."""
    if not game_path.startswith("/Game/"):
        raise ValueError("not a /Game path: " + game_path)
    return os.path.join(project_dir(), "Content", game_path[len("/Game/"):] + extension)


def write_result(name, payload):
    """Writes Saved/GroundTruth/world/<name>.json (Saved/ is gitignored) and logs one RESULT line the orchestrator can grep."""
    folder = os.path.join(project_dir(), "Saved", "GroundTruth", "world")
    os.makedirs(folder, exist_ok=True)
    path = os.path.join(folder, name + ".json")
    with open(path, "w") as handle:
        json.dump(payload, handle, indent=1, sort_keys=True)
    log("RESULT %s %s (%s)" % ("OK" if payload.get("ok") else "FAIL", name, path))
    return path


def keep_python_alive(flag):
    """With -ExecutePythonScript the editor closes itself on the next tick after the script returns, UNLESS this flag is set
    (EditorPythonExecuter.cpp in the PythonScriptPlugin, read in UE 5.8.3). Latent scripts (tick-driven, like the alignment check)
    must set it True first, and clear it (or call quit_editor) when they are done."""
    try:
        unreal.EditorPythonScripting.set_keep_python_script_alive(bool(flag))
        return True
    except Exception as exc:  # noqa: BLE001
        warn("could not set keep-python-script-alive=%s: %s" % (flag, exc))
        return False


def quit_editor():
    """Quits the editor (unreal.SystemLibrary.quit_editor is named in the PythonScriptPlugin's own documentation); also clears keep-alive."""
    keep_python_alive(False)
    for attempt in (lambda: unreal.SystemLibrary.quit_editor(),
                    lambda: unreal.SystemLibrary.execute_console_command(unreal.EditorLevelLibrary.get_editor_world(), "QUIT_EDITOR")):
        try:
            attempt()
            return True
        except Exception as exc:  # noqa: BLE001
            warn("quit attempt failed:", exc)
    return False


def set_props(obj, required=(), **props):
    """set_editor_property for each key; a missing OPTIONAL property is logged, a missing REQUIRED one raises."""
    for key, value in props.items():
        try:
            obj.set_editor_property(key, value)
        except Exception as exc:  # noqa: BLE001
            if key in required:
                raise RuntimeError("could not set required property %r: %s" % (key, exc))
            warn("optional property %r not set: %s" % (key, exc))


# --------------------------------------------------------------------------- guards

def ensure_clean_editor():
    editor = unreal.get_editor_subsystem(unreal.UnrealEditorSubsystem)
    if editor.get_game_world():
        raise RuntimeError("Stop PIE before running the world scripts.")
    saving = unreal.EditorLoadingAndSavingUtils
    if saving.get_dirty_content_packages() or saving.get_dirty_map_packages():
        raise RuntimeError("The editor has unsaved changes; save or discard them first (nothing was touched).")


def scan_saved_file_for_credentials(path):
    """True when the saved file contains a JWT-shaped string (ASCII or UTF-16). The value is never returned or logged."""
    with open(path, "rb") as handle:
        data = handle.read()
    flat = data.replace(b"\x00", b"")
    return re.search(rb"eyJ[A-Za-z0-9_-]{8,}\.[A-Za-z0-9_-]{8,}", flat) is not None


# --------------------------------------------------------------------------- spawning helpers (patterns from fob_import.py)

def eas():
    return unreal.get_editor_subsystem(unreal.EditorActorSubsystem)


def spawn(cls, location=None, rotation=None):
    return eas().spawn_actor_from_class(cls, location or unreal.Vector(0, 0, 0), rotation or unreal.Rotator(0, 0, 0))


def add_component(actor, cls):
    subsystem = unreal.get_engine_subsystem(unreal.SubobjectDataSubsystem)
    root = subsystem.k2_gather_subobject_data_for_instance(actor)[0]
    handle, _fail = subsystem.add_new_subobject(unreal.AddNewSubobjectParams(parent_handle=root, new_class=cls, blueprint_context=None))
    return unreal.SubobjectDataBlueprintFunctionLibrary.get_object(unreal.SubobjectDataBlueprintFunctionLibrary.get_data(handle))


def label(actor, name, folder, tags):
    actor.set_actor_label(name)
    actor.set_folder_path(folder)
    existing = [str(t) for t in actor.tags]
    actor.tags = existing + [t for t in tags if t not in existing]


def actors_with_tag(world, tag):
    return list(unreal.GameplayStatics.get_all_actors_with_tag(world, tag))


# --------------------------------------------------------------------------- materials

def _expr(material, cls, x, y):
    return MEL.create_material_expression(material, cls, x, y)


def _vparam(material, name, rgb, x, y):
    e = _expr(material, unreal.MaterialExpressionVectorParameter, x, y)
    e.set_editor_property("parameter_name", name)
    e.set_editor_property("default_value", unreal.LinearColor(rgb[0], rgb[1], rgb[2], 1.0))
    return e


def _sparam(material, name, value, x, y):
    e = _expr(material, unreal.MaterialExpressionScalarParameter, x, y)
    e.set_editor_property("parameter_name", name)
    e.set_editor_property("default_value", value)
    return e


def _new_material(path):
    folder, name = path.rsplit("/", 1)
    return unreal.AssetToolsHelpers.get_asset_tools().create_asset(name, folder, unreal.Material, unreal.MaterialFactoryNew())


def _link_any(a, a_out, b, pins):
    """connect a's output to the first of b's input pins that exists (pin names of engine expressions differ by version; UNVERIFIED in 5.8)."""
    for pin in pins:
        if MEL.connect_material_expressions(a, a_out, b, pin):
            return
    raise RuntimeError("no input pin of %s accepted %s" % (type(b).__name__, list(pins)))


def _op(m, cls, a, b, x, y):
    e = _expr(m, cls, x, y)
    MEL.connect_material_expressions(a, "", e, "A")
    MEL.connect_material_expressions(b, "", e, "B")
    return e


def _fn(m, cls, a, x, y, pin=""):
    e = _expr(m, cls, x, y)
    MEL.connect_material_expressions(a, "", e, pin)
    return e


def _line(m, v, spacing, sharp, x, y):
    """Thin repeating line pattern 0..1: bright within a hair of every multiple of `spacing`: pow(abs(frac(v / spacing) * 2 - 1), sharp)."""
    frac = _fn(m, unreal.MaterialExpressionFrac, _op(m, unreal.MaterialExpressionDivide, v, spacing, x, y), x + 160, y)
    tri = _fn(m, unreal.MaterialExpressionAbs, _op(m, unreal.MaterialExpressionSubtract, _op(m, unreal.MaterialExpressionMultiply, frac, _expr(m, unreal.MaterialExpressionConstant, x + 160, y + 60), x + 300, y), _expr(m, unreal.MaterialExpressionConstant, x + 300, y + 60), x + 440, y), x + 580, y)
    return tri, frac


def build_floor_material_graph(m):
    """The radar ceiling look (2026-11-18): unlit translucent two-sided red coverage surface that reads on pale terrain and sky.
    Hue: vertex colour R (floor height above ground / 100 m, RADAR_FLOOR.md section 5) blends ColorExposed (hot red, floor low) to ColorHidden (deep crimson,
    floor high). On top of a faint base fill: world-Z contour lines (the ceiling's shape), a world XY grid, a fresnel rim, a bright contact line where the
    sheet meets terrain or buildings (depth fade), and a near-camera fade so the sheet never washes out the screen. All strengths are scalar parameters."""
    vc = _expr(m, unreal.MaterialExpressionVertexColor, -1400, -400)
    tint = _expr(m, unreal.MaterialExpressionLinearInterpolate, -1100, -400)
    MEL.connect_material_expressions(_vparam(m, "ColorExposed", (1.0, 0.03, 0.02), -1400, -600), "", tint, "A")
    MEL.connect_material_expressions(_vparam(m, "ColorHidden", (0.72, 0.03, 0.28), -1400, -500), "", tint, "B")
    MEL.connect_material_expressions(vc, "R", tint, "Alpha")
    wp = _expr(m, unreal.MaterialExpressionWorldPosition, -1700, 100)
    comps = {}
    for key, y in (("x", 0), ("y", 100), ("z", 200)):
        c = _expr(m, unreal.MaterialExpressionComponentMask, -1500, 100 + y)
        c.set_editor_property("r", key == "x")
        c.set_editor_property("g", key == "y")
        c.set_editor_property("b", key == "z")
        MEL.connect_material_expressions(wp, "", c, "")
        comps[key] = c
    sharp = _sparam(m, "LineSharpness", 28.0, -1500, 420)
    zline, _ = _line(m, comps["z"], _sparam(m, "ContourSpacingCm", 1000.0, -1500, 340), sharp, -1300, 200)
    xline, _ = _line(m, comps["x"], _sparam(m, "GridSpacingCm", 10000.0, -1500, 560), sharp, -1300, 520)
    yline, _ = _line(m, comps["y"], _sparam(m, "GridSpacingCm", 10000.0, -1500, 640), sharp, -1300, 700)
    # the pins "Exp" (Power) differ by name in some versions; _link_any tries both
    zpow = _expr(m, unreal.MaterialExpressionPower, -700, 200)
    MEL.connect_material_expressions(zline, "", zpow, "Base")
    _link_any(sharp, "", zpow, ("Exp", "Exponent"))
    xpow = _expr(m, unreal.MaterialExpressionPower, -700, 520)
    MEL.connect_material_expressions(xline, "", xpow, "Base")
    _link_any(sharp, "", xpow, ("Exp", "Exponent"))
    ypow = _expr(m, unreal.MaterialExpressionPower, -700, 700)
    MEL.connect_material_expressions(yline, "", ypow, "Base")
    _link_any(sharp, "", ypow, ("Exp", "Exponent"))
    grid = _op(m, unreal.MaterialExpressionMax, xpow, ypow, -520, 600)
    pattern = _op(m, unreal.MaterialExpressionAdd,
                  _op(m, unreal.MaterialExpressionMultiply, zpow, _sparam(m, "ContourStrength", 0.55, -700, 290), -520, 200),
                  _op(m, unreal.MaterialExpressionMultiply, grid, _sparam(m, "GridStrength", 0.30, -520, 700), -340, 600), -200, 400)
    fres = _expr(m, unreal.MaterialExpressionFresnel, -900, 0)
    _link_any(_sparam(m, "RimPower", 2.5, -1100, 40), "", fres, ("ExponentIn", "Exponent"))
    rim = _op(m, unreal.MaterialExpressionMultiply, fres, _sparam(m, "RimStrength", 0.55, -900, 120), -700, 0)
    # contact: 1 where the sheet touches terrain or a building, 0 beyond ContactDistanceCm
    fade = _expr(m, unreal.MaterialExpressionDepthFade, -900, -250)
    try:
        fade.set_editor_property("fade_distance_default", 400.0)
    except Exception as exc:  # noqa: BLE001
        warn("depth fade distance not set:", exc)
    _link_any(_expr(m, unreal.MaterialExpressionConstant, -1100, -250), "", fade, ("Opacity", "InOpacity"))
    contact = _op(m, unreal.MaterialExpressionMultiply, _fn(m, unreal.MaterialExpressionOneMinus, fade, -700, -250),
                  _sparam(m, "ContactStrength", 1.4, -900, -170), -500, -250)
    lines = _op(m, unreal.MaterialExpressionAdd, _op(m, unreal.MaterialExpressionAdd, pattern, rim, 0, 300), contact, 160, 300)
    # clamp to 1: a hotter emissive tonemaps from red toward orange-yellow (seen in the 2026-11-18 Manhattan Fly still)
    intensity = _fn(m, unreal.MaterialExpressionSaturate, _op(m, unreal.MaterialExpressionAdd, _sparam(m, "Brightness", 0.45, 160, 150), lines, 340, 250), 440, 250)
    # 2026-11-19: through EyeAdaptationInverse (extended luminance range: a plain <=1.0 emissive is ~1/600 of a displayed white in daylight, so the
    # ceiling drew near-black in Fly). Existing asset: rerun Scripts/world_rebuild_floor_material.py in the editor.
    adapt = _expr(m, unreal.MaterialExpressionEyeAdaptationInverse, 640, 0)
    apins = [str(n) for n in MEL.get_material_expression_input_names(adapt)]
    MEL.connect_material_expressions(_op(m, unreal.MaterialExpressionMultiply, tint, intensity, 520, 0), "", adapt, apins[0])
    MEL.connect_material_expressions(_expr(m, unreal.MaterialExpressionConstant, 520, 80), "", adapt, apins[1])
    MEL.connect_material_property(adapt, "", unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    # near-camera fade: 0 inside NearFadeStartCm, 1 beyond Start + Range
    near = _fn(m, unreal.MaterialExpressionSaturate,
               _op(m, unreal.MaterialExpressionDivide,
                   _op(m, unreal.MaterialExpressionSubtract, _expr(m, unreal.MaterialExpressionPixelDepth, 160, 500), _sparam(m, "NearFadeStartCm", 500.0, 160, 570), 340, 500),
                   _sparam(m, "NearFadeRangeCm", 2500.0, 340, 600), 520, 500), 700, 500)
    base = _op(m, unreal.MaterialExpressionAdd, _sparam(m, "Opacity", 0.34, 340, 330),
               _op(m, unreal.MaterialExpressionMultiply, lines, _sparam(m, "LineOpacity", 0.45, 340, 400), 520, 380), 700, 330)
    opacity = _op(m, unreal.MaterialExpressionMultiply, _fn(m, unreal.MaterialExpressionSaturate, base, 860, 330), near, 1020, 400)
    MEL.connect_material_property(opacity, "", unreal.MaterialProperty.MP_OPACITY)


def ensure_floor_material(rebuild=False):
    """Translucent unlit radar-ceiling material (graph in build_floor_material_graph). With rebuild=True an existing asset's graph is cleared and
    rebuilt in place (no asset deleted, so every map keeps its reference)."""
    exists = EAL.does_asset_exist(FLOOR_MATERIAL)
    if exists and not rebuild:
        return unreal.load_asset(FLOOR_MATERIAL)
    m = unreal.load_asset(FLOOR_MATERIAL) if exists else _new_material(FLOOR_MATERIAL)
    if m is None:
        raise RuntimeError("could not create " + FLOOR_MATERIAL)
    if exists:
        MEL.delete_all_material_expressions(m)
    set_props(m, required=("blend_mode", "two_sided"), blend_mode=unreal.BlendMode.BLEND_TRANSLUCENT, two_sided=True)
    try:
        m.set_editor_property("shading_model", unreal.MaterialShadingModel.MSM_UNLIT)
    except Exception as exc:  # noqa: BLE001
        warn("unlit shading model not set:", exc)
    build_floor_material_graph(m)
    errors = MEL.recompile_material(m)
    if errors:
        raise RuntimeError("floor material failed to compile: %s" % "; ".join(errors))
    if not EAL.save_loaded_asset(m):
        raise RuntimeError("could not save " + FLOOR_MATERIAL)
    log("created" if not exists else "rebuilt", FLOOR_MATERIAL)
    return m


def ensure_marker_materials():
    """One unlit parent plus one instance per marker kind; returns {kind: material instance}."""
    if not EAL.does_asset_exist(MARKER_MATERIAL):
        m = _new_material(MARKER_MATERIAL)
        if m is None:
            raise RuntimeError("could not create " + MARKER_MATERIAL)
        try:
            m.set_editor_property("shading_model", unreal.MaterialShadingModel.MSM_UNLIT)
        except Exception as exc:  # noqa: BLE001
            warn("unlit shading model not set on markers:", exc)
        # 2026-11-19: the emissive goes through EyeAdaptationInverse (extended luminance range: a plain 1.0 emissive shows black in daylight, which
        # drew the route/start markers as black discs in Fly). Existing assets are patched by Scripts/look_fix_marker_material.py.
        adapt = _expr(m, unreal.MaterialExpressionEyeAdaptationInverse, -200, 0)
        pins = [str(n) for n in MEL.get_material_expression_input_names(adapt)]
        MEL.connect_material_expressions(_vparam(m, "Color", (1.0, 1.0, 1.0), -400, 0), "", adapt, pins[0])
        MEL.connect_material_expressions(_expr(m, unreal.MaterialExpressionConstant, -400, 80), "", adapt, pins[1])
        MEL.connect_material_property(adapt, "", unreal.MaterialProperty.MP_EMISSIVE_COLOR)
        errors = MEL.recompile_material(m)
        if errors:
            raise RuntimeError("marker material failed to compile: %s" % "; ".join(errors))
        EAL.save_loaded_asset(m)
    parent = unreal.load_asset(MARKER_MATERIAL)
    colours = {"radar": (1.0, 0.1, 0.1), "route": (0.1, 0.9, 1.0), "start": (0.2, 1.0, 0.3), "goal": (1.0, 0.85, 0.1), "relay": (1.0, 0.55, 0.9)}
    out = {}
    tools = unreal.AssetToolsHelpers.get_asset_tools()
    for kind, rgb in colours.items():
        path = "%s/MI_GT_Marker_%s" % (MATERIAL_DIR, kind)
        if EAL.does_asset_exist(path):
            out[kind] = unreal.load_asset(path)
            continue
        mi = tools.create_asset("MI_GT_Marker_" + kind, MATERIAL_DIR, unreal.MaterialInstanceConstant, unreal.MaterialInstanceConstantFactoryNew())
        MEL.set_material_instance_parent(mi, parent)
        MEL.set_material_instance_vector_parameter_value(mi, "Color", unreal.LinearColor(rgb[0], rgb[1], rgb[2], 1.0))
        EAL.save_loaded_asset(mi)
        out[kind] = mi
    return out


# --------------------------------------------------------------------------- floor mesh import

def _import_pipeline():
    pipeline = unreal.InterchangeGenericAssetsPipeline()
    pipeline.material_pipeline.set_editor_property("import_materials", False)
    pipeline.mesh_pipeline.set_editor_property("build_nanite", False)           # translucent greybox: Nanite is for opaque meshes
    pipeline.common_meshes_properties.set_editor_property("recompute_normals", False)   # the GLB carries smooth normals
    pipeline.common_meshes_properties.set_editor_property("recompute_tangents", False)
    try:   # vertex colours carry floor height above ground (R) and ground contact (G); UNVERIFIED enum name in 5.8
        pipeline.common_meshes_properties.set_editor_property("vertex_color_import_option", unreal.InterchangeVertexColorImportOption.IVCIO_REPLACE)
    except Exception as exc:  # noqa: BLE001
        warn("vertex colour import option not set (the default may still import them):", exc)
    return pipeline


def disable_nanite(mesh):
    """The first editor run showed Nanite enabled on the imported floor mesh despite build_nanite=False on the pipeline (a translucent
    material cannot use Nanite). Turn it off explicitly, the same property route the old project's importer uses. Returns the flag."""
    try:
        settings = mesh.get_editor_property("nanite_settings")
        settings.set_editor_property("enabled", False)
        mesh.set_editor_property("nanite_settings", settings)
        return bool(mesh.get_editor_property("nanite_settings").get_editor_property("enabled"))
    except Exception as exc:  # noqa: BLE001
        warn("could not turn Nanite off on %s: %s" % (mesh.get_name(), exc))
        return None


def _import_glb(glb_path, dest_folder, dest_name, replace_assets=False):
    EAL.make_directory(dest_folder)
    existing = "%s/%s" % (dest_folder, dest_name)
    if EAL.does_asset_exist(existing):
        if not replace_assets:
            raise RuntimeError("%s already exists; re-run with --replace-assets to delete and re-import this mesh asset (it is a "
                               "script-generated asset, but the deletion is explicit)" % existing)
        log("deleting the previous script-generated mesh asset", existing)
        if not EAL.delete_asset(existing):
            raise RuntimeError("could not delete " + existing)
    task = unreal.AssetImportTask()
    for key, value in (("filename", glb_path), ("destination_path", dest_folder), ("destination_name", dest_name), ("automated", True),
                       ("replace_existing", True), ("save", False), ("options", _import_pipeline())):
        task.set_editor_property(key, value)
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    found = None
    for object_path in task.get_editor_property("imported_object_paths"):
        asset = unreal.load_asset(str(object_path).split(".")[0])
        if isinstance(asset, unreal.StaticMesh):
            found = (str(object_path).split(".")[0], asset)
            break
    if not found:
        raise RuntimeError("Interchange imported no StaticMesh from %s (imported: %s)" % (glb_path, list(task.get_editor_property("imported_object_paths"))))
    final = "%s/%s" % (dest_folder, dest_name)
    if found[0] != final:
        if EAL.does_asset_exist(final):
            raise RuntimeError("%s already exists; cannot move the new import there (delete or rename it by hand)" % final)
        if not EAL.rename_asset(found[0], final):
            raise RuntimeError("could not move %s to %s" % (found[0], final))
    mesh = unreal.load_asset(final)
    disable_nanite(mesh)
    if not EAL.save_loaded_asset(mesh):
        raise RuntimeError("could not save " + final)
    return mesh


def mesh_bounds_cm(mesh):
    """((minx, miny, minz), (maxx, maxy, maxz)) of the static mesh in cm. UNVERIFIED which accessor exists; tries two."""
    try:
        box = mesh.get_bounding_box()
        return (box.min.x, box.min.y, box.min.z), (box.max.x, box.max.y, box.max.z)
    except Exception:  # noqa: BLE001
        b = mesh.get_bounds()
        o, e = b.origin, b.box_extent
        return (o.x - e.x, o.y - e.y, o.z - e.z), (o.x + e.x, o.y + e.y, o.z + e.z)


def check_mesh_axes(mesh, mission):
    """Sanity check of Interchange's glTF axis and scale handling against the header. Returns a dict; raises on a clear mismatch.

    Expected (RADAR_FLOOR.md section 5): glTF (east, up, -north) metres is imported as UE (east, -north, up) cm, so the extents are
    about box size in X and Y and about (floor max - floor min) in Z. This cannot see an east-west mirror; the 5-point check can."""
    size_cm = mission["terrain_box"]["size_m"] * 100.0
    zrange_cm = (mission["floor"]["floor_abs_max_m"] - mission["floor"]["floor_abs_min_m"]) * 100.0
    lo, hi = mesh_bounds_cm(mesh)
    extent = [hi[i] - lo[i] for i in range(3)]
    report = {"extent_cm": [round(v, 1) for v in extent], "expected_xy_cm": size_cm, "expected_z_cm_about": round(zrange_cm, 1)}
    for axis in (0, 1):
        if abs(extent[axis] - size_cm) > 0.03 * size_cm:
            raise RuntimeError("floor mesh extent on axis %s is %.0f cm, expected about %.0f cm (scale or axis problem). Measured: %s"
                               % ("XY"[axis], extent[axis], size_cm, report))
    cap = mission["floor"].get("floor_display_cap_agl_m")
    if cap is not None:   # clamped display mesh: its height range is the surface range plus up to the cap, so only bound it
        # The capped mesh's height is the surface relief plus at most the cap, NOT the true floor range (a street-level radar behind a skyline has a floor
        # that peaks kilometres up, Glass Canyon 2026-11-29: 5.8 km vs a 0.57 km mesh), so the lower bound is the smaller of 30 percent of the range and one cap.
        lower = min(0.3 * zrange_cm, 100.0 * cap)
        if not (lower <= extent[2] <= zrange_cm + 100.0 * cap + 1500.0):
            raise RuntimeError("display floor mesh vertical extent is %.0f cm, outside %.0f to %.0f cm (up axis problem?). Measured: %s"
                               % (extent[2], lower, zrange_cm + 100.0 * cap + 1500.0, report))
    elif abs(extent[2] - zrange_cm) > 0.2 * zrange_cm + 1500.0:
        raise RuntimeError("floor mesh vertical extent is %.0f cm, expected about %.0f cm (up axis problem?). Measured: %s" % (extent[2], zrange_cm, report))
    return report


def floor_display_mesh_files(mission):
    """(lod0_name, lod1_name, is_display). The display-only clamped GLBs are used ONLY when floor.floor_display_cap_agl_m is set;
    otherwise (every mission but the capped one) the normal hashed GLBs, exactly as before. A set cap with no file is an error."""
    floor = mission["floor"]
    if "floor_display_cap_agl_m" not in floor:
        return floor["mesh_lod0"], floor["mesh_lod1"], False
    names = ["%s_floor_display_lod%d.glb" % (mission["mission_id"], lod) for lod in (0, 1)]
    for name in names:
        if not os.path.isfile(os.path.join(project_dir(), floor["dir"], name)):
            raise RuntimeError("floor_display_cap_agl_m is set but %s is missing; re-bake the mission with mesh.display_cap_agl_m" % name)
    return names[0], names[1], True


def import_floor_meshes(mission, replace_assets=False, reuse_existing=False):
    folder = os.path.join(project_dir(), mission["floor"]["dir"])
    dest = "%s/%s" % (FLOOR_ASSET_DIR, mission["mission_id"])
    name0, name1, _display = floor_display_mesh_files(mission)
    if reuse_existing and not replace_assets and EAL.does_asset_exist(dest + "/SM_RadarFloor_LOD0"):
        # 2026-11-19 (OSM look variants): the floor mesh is shared by every map of the mission and is NOT rebuilt or deleted; same asset, same bytes.
        lod0 = unreal.load_asset(dest + "/SM_RadarFloor_LOD0")
        return lod0, {"axes": check_mesh_axes(lod0, mission), "lod": "existing asset reused (not re-imported)", "nanite_enabled": disable_nanite(lod0),
                      "lod0_asset": dest + "/SM_RadarFloor_LOD0", "lod1_source_asset": dest + "/SM_RadarFloor_LOD1_Source"}
    lod0 = _import_glb(os.path.join(folder, name0), dest, "SM_RadarFloor_LOD0", replace_assets)
    lod1 = _import_glb(os.path.join(folder, name1), dest, "SM_RadarFloor_LOD1_Source", replace_assets)
    axes = check_mesh_axes(lod0, mission)
    lod_note = "not attempted"
    try:   # UNVERIFIED: merge the coarse mesh in as LOD 1 of the fine one
        sme = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
        index = sme.set_lod_from_static_mesh(lod0, 1, lod1, 0, True)
        lod_note = "LOD 1 set from the coarse mesh (index %s)" % index
    except Exception as exc:  # noqa: BLE001
        lod_note = "LOD merge failed, LOD0 only (%s)" % exc
        warn(lod_note)
    nanite = disable_nanite(lod0)               # again after the merge, which may rebuild the mesh
    if not EAL.save_loaded_asset(lod0):
        raise RuntimeError("could not save the floor mesh after the LOD step")
    return lod0, {"axes": axes, "lod": lod_note, "nanite_enabled": nanite, "lod0_asset": dest + "/SM_RadarFloor_LOD0", "lod1_source_asset": dest + "/SM_RadarFloor_LOD1_Source"}


# --------------------------------------------------------------------------- Cesium actors

def make_georeference(mission):
    georef = spawn(unreal.CesiumGeoreference)
    label(georef, "CesiumGeoreference", "GroundTruth/World", ["DEFAULT_GEOREFERENCE", T_WORLD, "gt:mission:" + mission["mission_id"],
                                                               "gt:aircraft:" + mission["aircraft_id"], "gt:synthetic" if mission["synthetic"] else "gt:real"])
    origin = mission["origin"]
    set_props(georef, required=("origin_longitude", "origin_latitude", "origin_height"),
              origin_longitude=origin["lon"], origin_latitude=origin["lat"], origin_height=origin["height_m"])
    return georef


def make_sky(mission, georef):
    """CesiumSunSky (sun, atmosphere, sky light) at a low afternoon sun so relief reads; plus light fog and a global post process."""
    try:
        sun = spawn(unreal.CesiumSunSky)
    except Exception as exc:  # noqa: BLE001
        warn("CesiumSunSky could not be spawned (%s); falling back to a plain directional light + sky atmosphere" % exc)
        return _plain_sky()
    label(sun, "CesiumSunSky", "GroundTruth/Lighting", [T_WORLD])
    lighting = mission["lighting"]
    set_props(sun, time_zone=lighting["time_zone"], solar_time=lighting["solar_time"], day=lighting["day"], month=lighting["month"],
              year=lighting["year"], use_daylight_saving_time=lighting["use_daylight_saving_time"])
    # The sun sky finds the level's default georeference (tag DEFAULT_GEOREFERENCE) through its globe anchor; its own `georeference`
    # property is deprecated in this plugin version (first editor run, 2026-11-09), so it is not set.
    try:
        sun.update_sun()
    except Exception as exc:  # noqa: BLE001
        warn("update_sun() not available:", exc)
    return sun


def _plain_sky():
    light = spawn(unreal.DirectionalLight, rotation=unreal.Rotator(0, -30, -60))
    label(light, "Sun", "GroundTruth/Lighting", [T_WORLD])
    sky = spawn(unreal.SkyAtmosphere)
    label(sky, "SkyAtmosphere", "GroundTruth/Lighting", [T_WORLD])
    skylight = spawn(unreal.SkyLight)
    label(skylight, "SkyLight", "GroundTruth/Lighting", [T_WORLD])
    return light


def make_atmosphere_extras():
    fog = spawn(unreal.ExponentialHeightFog)
    label(fog, "HeightFog", "GroundTruth/Lighting", [T_WORLD])
    try:
        component = fog.get_editor_property("component")
        set_props(component, fog_density=0.0008, fog_height_falloff=0.05)
    except Exception as exc:  # noqa: BLE001
        warn("fog not tuned:", exc)
    volume = spawn(unreal.PostProcessVolume)
    label(volume, "PP_Global", "GroundTruth/Lighting", [T_WORLD])
    volume.set_editor_property("unbound", True)
    settings = volume.get_editor_property("settings")
    set_props(settings, override_auto_exposure_bias=True, auto_exposure_bias=0.3, override_bloom_intensity=True, bloom_intensity=0.3,
              override_vignette_intensity=True, vignette_intensity=0.2)
    volume.set_editor_property("settings", settings)


def make_tileset(name, ion_asset_id, tag, georef, max_sse, physics, forbid_holes, extra_tags=()):
    """A Cesium ion tileset actor with its OWN credential field empty (uses the default ion server's in-memory credential)."""
    tileset = spawn(unreal.Cesium3DTileset)
    label(tileset, name, "GroundTruth/World", [T_WORLD, tag] + list(extra_tags))
    set_props(tileset, required=("tileset_source", "ion_asset_id", "ion_access_token", "georeference"),
              tileset_source=unreal.TilesetSource.FROM_CESIUM_ION, ion_asset_id=ion_asset_id, ion_access_token="", georeference=georef)
    set_props(tileset, maximum_screen_space_error=max_sse, forbid_holes=forbid_holes, show_credits_on_screen=True, create_physics_meshes=physics)
    return tileset


def add_imagery(tileset, ion_asset_id):
    overlay = add_component(tileset, unreal.CesiumIonRasterOverlay)
    set_props(overlay, required=("ion_asset_id", "ion_access_token"), ion_asset_id=ion_asset_id, ion_access_token="")
    set_props(overlay, show_credits_on_screen=True)
    return overlay


def make_terrain(doc, mission, georef, variant):
    d = doc["defaults"]
    google = variant == "google"
    cwt = make_tileset("Cesium World Terrain", d["terrain"]["ion_asset_id"], T_CWT, georef, d["terrain"]["max_screen_space_error"],
                       d["terrain"]["create_physics_meshes"], True, ["gt:terrain-truth"])
    imagery_id = d["imagery"]["ion_asset_id"]
    if mission["picture"]["imagery_source"] != d["imagery"]["source"]:
        imagery_id = d["imagery"]["alternatives"][mission["picture"]["imagery_source"]]["ion_asset_id"]
    overlay = None
    if google:
        # The Google tileset is the picture; Cesium World Terrain stays loaded (truth) but is not drawn, and needs no imagery.
        cwt.set_actor_hidden_in_game(True)
        try:
            cwt.set_is_temporarily_hidden_in_editor(True)
        except Exception as exc:  # noqa: BLE001
            warn("could not hide CWT in the editor view:", exc)
    else:
        overlay = add_imagery(cwt, imagery_id)
    out = {"cwt": cwt, "imagery_overlay": overlay, "google": None, "osm": None, "imagery_asset_id": None if google else imagery_id}
    if variant in OSM_VARIANTS:
        # Cesium World Terrain with imagery (the ground picture) + Cesium OSM Buildings (picture only, no physics, no hole forbidding).
        out["osm"] = make_tileset("Cesium OSM Buildings (picture only)", OSM_BUILDINGS_ASSET_ID, T_OSM, georef,
                                  float(os.environ.get("GT_OSM_SSE") or d["terrain"]["max_screen_space_error"]), False, False, ["gt:picture-only"])
    if google:
        g = d["google_3d_tiles"]
        out["google"] = make_tileset("Google Photorealistic 3D Tiles (picture only)", g["ion_asset_id"], T_GOOGLE, georef,
                                     float(os.environ.get("GT_GOOGLE_SSE") or d["terrain"]["max_screen_space_error"]),   # GT_GOOGLE_SSE: capture experiment only
                                     False, False, ["gt:picture-only"])
    return out


# --------------------------------------------------------------------------- floor placement and markers

def place_floor(mission, georef, mesh, material):
    actor = eas().spawn_actor_from_object(mesh, unreal.Vector(0, 0, 0), unreal.Rotator(0, 0, 0))
    label(actor, "RadarFloor_" + mission["mission_id"], "GroundTruth/Floor", [T_WORLD, T_FLOOR, "gt:synthetic" if mission["synthetic"] else "gt:real"])
    root = actor.get_editor_property("root_component")
    set_props(root, mobility=unreal.ComponentMobility.MOVABLE)
    comp = actor.get_editor_property("static_mesh_component")
    comp.set_material(0, material)
    set_props(comp, cast_shadow=False)
    comp.set_collision_enabled(unreal.CollisionEnabled.NO_COLLISION)   # the floor is data, never collision (the flight uses the baked raster)
    anchor_component = add_component(actor, unreal.CesiumGlobeAnchorComponent)
    set_props(anchor_component, georeference=georef)
    anchor = mission["floor"]["anchor"]
    anchor_component.move_to_longitude_latitude_height(unreal.Vector(anchor["lon"], anchor["lat"], anchor["height_m"]))
    anchor_component.snap_to_east_south_up()
    return actor, anchor_component


def frame_location_cm(mission, east_m, north_m, abs_height_m):
    """Unreal relative location (cm) of an ENU point and absolute height, relative to the floor actor (anchored at header mesh origin)."""
    f = mission["floor"]
    up = geo.frame_up_m(abs_height_m, east_m, north_m, f["header_mesh_origin"]["height_m"], f["earth_radius_m"])
    x, y, z = geo.enu_to_ue_cm(east_m, north_m, up)
    return unreal.Vector(x, y, z)


def _attach(child, parent):
    child.attach_to_actor(parent, "", unreal.AttachmentRule.KEEP_RELATIVE, unreal.AttachmentRule.KEEP_RELATIVE,
                          unreal.AttachmentRule.KEEP_RELATIVE, False)


def add_marker(mission, parent, kind, name, enu, abs_height_m, shape, scale_cm, materials, tag):
    mesh = unreal.load_asset("/Engine/BasicShapes/" + shape)
    if not mesh:
        warn("engine shape missing:", shape)
        return None
    actor = eas().spawn_actor_from_object(mesh, unreal.Vector(0, 0, 0), unreal.Rotator(0, 0, 0))
    label(actor, name, "GroundTruth/Markers", [T_WORLD, tag])
    comp = actor.get_editor_property("static_mesh_component")
    comp.set_material(0, materials[kind])
    comp.set_collision_enabled(unreal.CollisionEnabled.NO_COLLISION)
    set_props(comp, cast_shadow=False)
    set_props(actor.get_editor_property("root_component"), mobility=unreal.ComponentMobility.MOVABLE)
    _attach(actor, parent)
    actor.set_actor_relative_location(frame_location_cm(mission, enu[0], enu[1], abs_height_m), False, False)
    actor.set_actor_relative_scale3d(unreal.Vector(scale_cm / 100.0, scale_cm / 100.0, scale_cm / 100.0))
    return actor


MAX_ROUTE_MARKERS = 40


def route_marker_indices(count):
    """Indices of the route points that get a marker: all of them up to MAX_ROUTE_MARKERS, else evenly spaced including the first and last
    (the real Milford route has 124 points at 10 m; 40 markers keep the level light and still show the line)."""
    if count <= MAX_ROUTE_MARKERS:
        return list(range(count))
    last = count - 1
    return sorted({round(i * last / (MAX_ROUTE_MARKERS - 1)) for i in range(MAX_ROUTE_MARKERS)})


def place_markers_and_start(mission, floor_actor, ground_grid):
    """Radar, route, start, goal and relay markers (greybox aids, tagged, no collision) and the PlayerStart at the route start."""
    materials = ensure_marker_materials()
    frame = geo.EnuFrame(mission["floor"]["header_mesh_origin"]["lat"], mission["floor"]["header_mesh_origin"]["lon"],
                         mission["floor"]["header_mesh_origin"]["height_m"])
    radar = mission["radar"]
    add_marker(mission, floor_actor, "radar", "Marker_Radar", radar["enu_m"], radar["antenna_abs_m"], "Cone", 600.0, materials, T_RADAR)
    for index in route_marker_indices(len(mission["route_enu_m"])):
        enu = mission["route_enu_m"][index]
        lat, lon, _ = frame.enu_to_llh(enu[0], enu[1], 0.0)
        ground = ground_grid.sample(lon, lat) if ground_grid else None
        height = (ground if ground is not None else mission["start"]["ground_abs_m"]) + 2.0
        add_marker(mission, floor_actor, "route", "Marker_Route_%02d" % index, enu, height, "Sphere", 120.0, materials, T_ROUTE)
    goal, relay, start = mission["goal"], mission["relay"], mission["start"]
    add_marker(mission, floor_actor, "goal", "Marker_Goal", goal["enu_m"], goal["ground_abs_m"] + 4.0, "Cylinder", 800.0, materials, T_GOAL)
    add_marker(mission, floor_actor, "relay", "Marker_Relay", relay["enu_m"], relay["ground_abs_m"] + 4.0, "Cylinder", 500.0, materials, T_RELAY)
    add_marker(mission, floor_actor, "start", "Marker_Start", start["enu_m"], start["ground_abs_m"] + start["agl_m"], "Sphere", 250.0, materials, T_START)
    player_start = eas().spawn_actor_from_class(unreal.PlayerStart, unreal.Vector(0, 0, 0), unreal.Rotator(0, 0, 0))
    label(player_start, "PlayerStart_" + mission["aircraft_id"], "GroundTruth/Markers",
          [T_WORLD, T_START, "gt:aircraft:" + mission["aircraft_id"], "gt:mission:" + mission["mission_id"]])
    set_props(player_start.get_editor_property("root_component"), mobility=unreal.ComponentMobility.MOVABLE)   # a static PlayerStart cannot attach to the movable floor (PIE warning, first run)
    _attach(player_start, floor_actor)
    player_start.set_actor_relative_location(frame_location_cm(mission, start["enu_m"][0], start["enu_m"][1], start["ground_abs_m"] + start["agl_m"]), False, False)
    player_start.set_actor_relative_rotation(unreal.Rotator(0, 0, geo.ue_yaw_deg_from_heading(start["heading_deg"])), False, False)
    return player_start


def set_game_mode(world, doc):
    path = doc["defaults"].get("game_mode_class")
    if not path:
        return "none configured"
    try:
        cls = unreal.load_class(None, path)
    except Exception:  # noqa: BLE001
        cls = None
    if not cls:
        warn("game mode class %s is not available (gt-flow has not built it yet?); the level keeps the default game mode" % path)
        return "class %s not available" % path
    world.get_world_settings().set_editor_property("default_game_mode", cls)
    return path


def verify_google_is_picture_only(world):
    """Fails when any tileset using the Google asset has physics meshes, or when it is not tagged picture-only."""
    problems = []
    for actor in unreal.GameplayStatics.get_all_actors_of_class(world, unreal.Cesium3DTileset):
        if int(actor.get_editor_property("ion_asset_id")) == GOOGLE_ASSET_ID:
            tags = [str(t) for t in actor.tags]
            if actor.get_editor_property("create_physics_meshes"):
                problems.append("%s has physics meshes (collision) enabled" % actor.get_actor_label())
            if T_GOOGLE not in tags:
                problems.append("%s is not tagged %s" % (actor.get_actor_label(), T_GOOGLE))
        if int(actor.get_editor_property("ion_asset_id")) == OSM_BUILDINGS_ASSET_ID:
            if actor.get_editor_property("create_physics_meshes"):
                problems.append("%s (OSM Buildings) has physics meshes (collision) enabled" % actor.get_actor_label())
            if T_OSM not in [str(t) for t in actor.tags]:
                problems.append("%s is not tagged %s" % (actor.get_actor_label(), T_OSM))
    return problems
