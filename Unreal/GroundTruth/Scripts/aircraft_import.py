"""Ground Truth (gt-assets): import the authored FOB aircraft models into Unreal/GroundTruth/Content/GroundTruth/Aircraft.

Run in the FULL editor (no tiles needed; Interchange import and material editing need the editor, not a commandlet):
  UnrealEditor GroundTruth.uproject -unattended -nosplash -stdout -FullStdOutLogOutput -ExecutePythonScript=<this file>

Reads only ArtSource/Aircraft (written by Scripts/aircraft_prepare_source.py): glb meshes, the carbon textures, aircraft_meshes.json
(material slot order per mesh) and aircraft_materials.json (parameters per material slot name). Touches no map, no other
workstream's asset and nothing in the old project. Nothing is deleted: existing assets of this script are re-imported in place.

Creates:
  /Game/GroundTruth/Aircraft/Textures/T_Carbon_{D,N,ORM}
  /Game/GroundTruth/Aircraft/Materials/M_GT_AircraftSolid, M_GT_AircraftCarbon   (PBR masters, Nanite-capable, no world-space tricks)
  /Game/GroundTruth/Aircraft/Materials/M_GT_AircraftBackdrop                      (unlit neutral backdrop for the showcase)
  /Game/GroundTruth/Aircraft/Materials/MI_*                                       (36 material instances, same names as the FOB slots)
  /Game/GroundTruth/Aircraft/Meshes/SM_*                                          (11 meshes, Nanite where the materials allow, no collision)
Log lines start with [GT-AIRCRAFT]; the last is RESULT OK or RESULT FAIL. A report is written to
Saved/GroundTruth/AircraftImport/report.json (imported asset paths, triangle counts, bounds in metres).

Environment: GT_AIRCRAFT_ONLY=SM_a,SM_b limits the meshes; GT_AIRCRAFT_STAGES=materials,meshes limits the stages (default: textures,masters,instances,meshes).
"""
import json
import os
import traceback

import unreal

AT = unreal.AssetToolsHelpers.get_asset_tools()
MEL = unreal.MaterialEditingLibrary
EAL = unreal.EditorAssetLibrary

ROOT = "/Game/GroundTruth/Aircraft"
MAT_DIR = ROOT + "/Materials"
TEX_DIR = ROOT + "/Textures"
MESH_DIR = ROOT + "/Meshes"
PROJ = unreal.Paths.convert_relative_path_to_full(unreal.Paths.project_dir())
ART = os.path.join(PROJ, "ArtSource", "Aircraft")
REPORT = os.path.join(PROJ, "Saved", "GroundTruth", "AircraftImport", "report.json")
EMISSIVE_GAIN = 9.0     # the old FOB pipeline multiplied the exported emission strength by 9 (SCREEN_GAIN)
FAILURES = []
REPORT_DATA = {"meshes": {}, "materials": [], "textures": []}


def log(msg):
    unreal.log_warning("[GT-AIRCRAFT] " + str(msg))


def fail(msg):
    FAILURES.append(str(msg))
    unreal.log_error("[GT-AIRCRAFT] FAIL " + str(msg))


def load_json(name):
    with open(os.path.join(ART, name)) as f:
        return json.load(f)


# ---------------------------------------------------------------------------------------------------- material graph helpers
def expr(m, cls, x, y, **props):
    e = MEL.create_material_expression(m, cls, x, y)
    for k, v in props.items():
        e.set_editor_property(k, v)
    return e


def sparam(m, name, v, x, y):
    return expr(m, unreal.MaterialExpressionScalarParameter, x, y, parameter_name=name, default_value=float(v))


def vparam(m, name, rgba, x, y):
    return expr(m, unreal.MaterialExpressionVectorParameter, x, y, parameter_name=name,
                default_value=unreal.LinearColor(rgba[0], rgba[1], rgba[2], rgba[3] if len(rgba) > 3 else 1.0))


def tparam(m, name, x, y, sampler=None, default=None):
    e = expr(m, unreal.MaterialExpressionTextureSampleParameter2D, x, y, parameter_name=name)
    if default:
        e.set_editor_property("texture", unreal.load_asset(default))
    if sampler is not None:
        e.set_editor_property("sampler_type", sampler)
    return e


def mul(m, a, b, x, y, a_out="", b_out=""):
    e = expr(m, unreal.MaterialExpressionMultiply, x, y)
    MEL.connect_material_expressions(a, a_out, e, "A")
    MEL.connect_material_expressions(b, b_out, e, "B")
    return e


def lerp(m, a, b, t, x, y, a_out="", b_out="", t_out=""):
    e = expr(m, unreal.MaterialExpressionLinearInterpolate, x, y)
    MEL.connect_material_expressions(a, a_out, e, "A")
    MEL.connect_material_expressions(b, b_out, e, "B")
    MEL.connect_material_expressions(t, t_out, e, "Alpha")
    return e


def new_material(name):
    path = MAT_DIR + "/" + name
    if EAL.does_asset_exist(path):
        m = unreal.load_asset(path)
        MEL.delete_all_material_expressions(m)   # rebuild the graph in place; the asset itself is never deleted
        return m
    return AT.create_asset(name, MAT_DIR, unreal.Material, unreal.MaterialFactoryNew())


def save_master(m, nanite=True):
    if nanite:
        MEL.set_base_material_usage(m, unreal.MaterialUsage.MATUSAGE_NANITE, True)
    errors = MEL.recompile_material(m)
    if errors:
        raise RuntimeError("material compile failed for %s: %s" % (m.get_name(), "; ".join(errors)))
    if not EAL.save_loaded_asset(m):
        raise RuntimeError("could not save " + m.get_name())


def master_solid():
    m = new_material("M_GT_AircraftSolid")
    MEL.connect_material_property(vparam(m, "BaseColor", (0.5, 0.5, 0.5, 1), -600, -200), "RGB", unreal.MaterialProperty.MP_BASE_COLOR)
    MEL.connect_material_property(sparam(m, "Roughness", 0.5, -600, 0), "", unreal.MaterialProperty.MP_ROUGHNESS)
    MEL.connect_material_property(sparam(m, "Metallic", 0.0, -600, 100), "", unreal.MaterialProperty.MP_METALLIC)
    MEL.connect_material_property(sparam(m, "Specular", 0.5, -600, 200), "", unreal.MaterialProperty.MP_SPECULAR)
    em = mul(m, vparam(m, "EmissiveColor", (0, 0, 0, 1), -700, 300), sparam(m, "EmissiveStrength", 0.0, -700, 420), -400, 330, "RGB", "")
    MEL.connect_material_property(em, "", unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    save_master(m)


def master_carbon():
    m = new_material("M_GT_AircraftCarbon")
    tc = expr(m, unreal.MaterialExpressionTextureCoordinate, -1500, 0)
    uv = mul(m, tc, sparam(m, "UVScale", 1.0, -1500, 100), -1250, 0)
    d = tparam(m, "BaseColorTex", -950, -300, None, TEX_DIR + "/T_Carbon_D")
    o = tparam(m, "ORMTex", -950, 100, unreal.MaterialSamplerType.SAMPLERTYPE_MASKS, TEX_DIR + "/T_Carbon_ORM")
    n = tparam(m, "NormalTex", -950, 500, unreal.MaterialSamplerType.SAMPLERTYPE_NORMAL, TEX_DIR + "/T_Carbon_N")
    for t in (d, o, n):
        MEL.connect_material_expressions(uv, "", t, "UVs")
    bc = mul(m, d, vparam(m, "Tint", (1, 1, 1, 1), -700, -420), -450, -300, "RGB", "RGB")
    MEL.connect_material_property(bc, "", unreal.MaterialProperty.MP_BASE_COLOR)
    rough = mul(m, o, sparam(m, "RoughMul", 1.0, -700, 150), -450, 120, "G", "")
    sat = expr(m, unreal.MaterialExpressionSaturate, -250, 120)
    MEL.connect_material_expressions(rough, "", sat, "")
    MEL.connect_material_property(sat, "", unreal.MaterialProperty.MP_ROUGHNESS)
    MEL.connect_material_property(o, "B", unreal.MaterialProperty.MP_METALLIC)
    MEL.connect_material_property(o, "R", unreal.MaterialProperty.MP_AMBIENT_OCCLUSION)
    MEL.connect_material_property(n, "RGB", unreal.MaterialProperty.MP_NORMAL)
    save_master(m)


def master_backdrop():
    m = new_material("M_GT_AircraftBackdrop")
    try:
        m.set_editor_property("shading_model", unreal.MaterialShadingModel.MSM_UNLIT)
    except Exception as exc:
        fail("backdrop shading model not set to unlit: %s" % exc)
    m.set_editor_property("two_sided", True)
    e = mul(m, vparam(m, "BackdropColor", (0.5, 0.5, 0.5, 1), -500, 0), sparam(m, "Luminance", 1.0, -500, 120), -250, 30, "RGB", "")
    MEL.connect_material_property(e, "", unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    save_master(m, nanite=False)


def masters():
    master_solid()
    master_carbon()
    master_backdrop()
    log("masters ok")


# ---------------------------------------------------------------------------------------------------- textures
def tex_name(png):
    return os.path.splitext(os.path.basename(png))[0]


def textures():
    tasks = []
    names = []
    for fn in sorted(os.listdir(os.path.join(ART, "textures"))):
        if not fn.lower().endswith(".png"):
            continue
        t = unreal.AssetImportTask()
        t.set_editor_property("filename", os.path.join(ART, "textures", fn))
        t.set_editor_property("destination_path", TEX_DIR)
        t.set_editor_property("destination_name", tex_name(fn))
        t.set_editor_property("automated", True)
        t.set_editor_property("replace_existing", True)
        t.set_editor_property("save", False)
        tasks.append(t)
        names.append(tex_name(fn))
    AT.import_asset_tasks(tasks)
    for n in names:
        a = unreal.load_asset(TEX_DIR + "/" + n)
        if not a:
            fail("texture not imported: " + n)
            continue
        if n.endswith("_N"):
            a.set_editor_property("compression_settings", unreal.TextureCompressionSettings.TC_NORMALMAP)
            a.set_editor_property("srgb", False)
            a.set_editor_property("flip_green_channel", True)    # the generated normal map is OpenGL-style (green up)
        elif n.endswith("_ORM"):
            a.set_editor_property("compression_settings", unreal.TextureCompressionSettings.TC_MASKS)
            a.set_editor_property("srgb", False)
        else:
            a.set_editor_property("srgb", True)
        EAL.save_loaded_asset(a)
        REPORT_DATA["textures"].append(TEX_DIR + "/" + n)
    log("textures: " + ", ".join(names))


# ---------------------------------------------------------------------------------------------------- material instances
def mi_asset(name, parent):
    path = MAT_DIR + "/" + name
    mi = unreal.load_asset(path) if EAL.does_asset_exist(path) else AT.create_asset(
        name, MAT_DIR, unreal.MaterialInstanceConstant, unreal.MaterialInstanceConstantFactoryNew())
    MEL.set_material_instance_parent(mi, unreal.load_asset(MAT_DIR + "/" + parent))
    return mi


def instances():
    mats = load_json("aircraft_materials.json")["materials"]
    sv = MEL.set_material_instance_scalar_parameter_value
    vv = lambda mi, k, c: MEL.set_material_instance_vector_parameter_value(mi, k, unreal.LinearColor(c[0], c[1], c[2], 1.0))
    n = 0
    for name, s in sorted(mats.items()):
        try:
            tex = s.get("tex") or {}
            if tex.get("D"):
                mi = mi_asset(name, "M_GT_AircraftCarbon")
                for slot, param in (("D", "BaseColorTex"), ("N", "NormalTex"), ("ORM", "ORMTex")):
                    if tex.get(slot):
                        asset = unreal.load_asset(TEX_DIR + "/" + tex_name(tex[slot]))
                        if not asset:
                            raise RuntimeError("missing texture " + tex[slot])
                        MEL.set_material_instance_texture_parameter_value(mi, param, asset)
                sv(mi, "UVScale", 1.0 / s.get("size", 1.0) if s.get("uv", "m") == "m" else 1.0)
                vv(mi, "Tint", s.get("tint", [1, 1, 1]))
                sv(mi, "RoughMul", s.get("rough_mul", 1.0))
            else:
                mi = mi_asset(name, "M_GT_AircraftSolid")
                vv(mi, "BaseColor", s.get("base", [0.5, 0.5, 0.5]))
                sv(mi, "Roughness", s.get("rough", 0.5))
                sv(mi, "Metallic", s.get("metal", 0.0))
                if s.get("emis"):
                    vv(mi, "EmissiveColor", s["emis"])
                    sv(mi, "EmissiveStrength", s.get("emis_str", 0.0) * EMISSIVE_GAIN)
            if not EAL.save_loaded_asset(mi):
                raise RuntimeError("could not save")
            REPORT_DATA["materials"].append(MAT_DIR + "/" + name)
            n += 1
        except Exception as exc:
            fail("material instance %s: %s" % (name, exc))
    log("material instances: %d of %d" % (n, len(mats)))


# ---------------------------------------------------------------------------------------------------- meshes
def pipeline():
    p = unreal.InterchangeGenericAssetsPipeline()
    p.material_pipeline.set_editor_property("import_materials", False)
    p.mesh_pipeline.set_editor_property("build_nanite", True)
    p.common_meshes_properties.set_editor_property("recompute_normals", False)
    p.common_meshes_properties.set_editor_property("recompute_tangents", True)
    return p


def import_mesh(name):
    glb = os.path.join(ART, "glb", name + ".glb")
    t = unreal.AssetImportTask()
    t.set_editor_property("filename", glb)
    t.set_editor_property("destination_path", MESH_DIR)
    t.set_editor_property("destination_name", name)
    t.set_editor_property("automated", True)
    t.set_editor_property("replace_existing", True)
    t.set_editor_property("save", False)
    t.set_editor_property("options", pipeline())
    AT.import_asset_tasks([t])
    paths = [str(p) for p in t.get_editor_property("imported_object_paths")]
    log("%s imported objects: %s" % (name, paths))
    meshes = [p for p in paths if "SM_" in p.split("/")[-1] or "StaticMesh" in p]
    return paths, (meshes[0] if meshes else (paths[0] if paths else None))


def tri_count(sm):
    for getter in (lambda: sm.get_num_triangles(), lambda: unreal.StaticMeshEditorSubsystem.get_number_verts(sm, 0)):
        try:
            return int(getter())
        except Exception:
            pass
    return -1


def meshes():
    metas = load_json("aircraft_meshes.json")["meshes"]
    only = [x for x in os.environ.get("GT_AIRCRAFT_ONLY", "").split(",") if x]
    names = only or sorted(metas)
    sme = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    if not sme:
        raise RuntimeError("the static mesh editor subsystem is not available")
    for name in names:
        try:
            meta = metas[name]
            paths, obj_path = import_mesh(name)
            if not obj_path:
                raise RuntimeError("import produced no mesh")
            sm = unreal.load_asset(obj_path.split(".")[0])
            if not sm:
                raise RuntimeError("cannot load " + obj_path)
            slots = list(sm.get_editor_property("static_materials"))
            assigned = []
            for i, sl in enumerate(slots):
                sname = str(sl.get_editor_property("material_slot_name"))
                key = sname if EAL.does_asset_exist(MAT_DIR + "/" + sname) else (meta["slots"][i] if i < len(meta["slots"]) else None)
                mi = unreal.load_asset(MAT_DIR + "/" + key) if key else None
                if not mi:
                    raise RuntimeError("no material instance for slot %d (%s, expected %s)" % (i, sname, key))
                sm.set_material(i, mi)
                assigned.append("%s->%s" % (sname, key))
            mats = [sm.get_material(i) for i in range(len(slots))]
            opaque = all(m and m.get_blend_mode() in (unreal.BlendMode.BLEND_OPAQUE, unreal.BlendMode.BLEND_MASKED) for m in mats)
            ns = sm.get_editor_property("nanite_settings")
            ns.set_editor_property("enabled", bool(opaque))
            sm.set_editor_property("nanite_settings", ns)
            try:
                sme.remove_collisions(sm)           # a visual model: no collision, no overlap (the flight core owns contacts)
            except Exception as exc:
                log("remove_collisions: %s" % exc)
            bs = sm.get_editor_property("body_setup")
            if bs:
                bs.set_editor_property("collision_trace_flag", unreal.CollisionTraceFlag.CTF_USE_SIMPLE_AS_COMPLEX)
            if not EAL.save_loaded_asset(sm):
                raise RuntimeError("could not save " + name)
            bb = sm.get_bounding_box()
            size_m = [round((bb.max.x - bb.min.x) / 100.0, 4), round((bb.max.y - bb.min.y) / 100.0, 4), round((bb.max.z - bb.min.z) / 100.0, 4)]
            REPORT_DATA["meshes"][name] = {
                "object_path": obj_path, "all_paths": paths, "slots": assigned, "nanite": bool(opaque), "triangles_reported": tri_count(sm),
                "triangles_source": meta.get("tris"),
                "bounds_cm": [[round(bb.min.x, 2), round(bb.min.y, 2), round(bb.min.z, 2)], [round(bb.max.x, 2), round(bb.max.y, 2), round(bb.max.z, 2)]],
                "size_m_xyz": size_m, "source_size_m_xyz": [round(meta["bmax"][i] - meta["bmin"][i], 4) for i in range(3)],
            }
            log("%s: %d slots, nanite=%s, size X/Y/Z %s m (source %s m), tris source %s" % (
                name, len(slots), opaque, size_m, REPORT_DATA["meshes"][name]["source_size_m_xyz"], meta.get("tris")))
        except Exception as exc:
            fail("mesh %s: %s\n%s" % (name, exc, traceback.format_exc()))


def main():
    stages = [x for x in os.environ.get("GT_AIRCRAFT_STAGES", "textures,masters,instances,meshes").split(",") if x]
    log("stages: %s; art source %s" % (stages, ART))
    steps = {"textures": textures, "masters": masters, "instances": instances, "meshes": meshes}
    for s in stages:
        try:
            steps[s]()
        except Exception as exc:
            fail("stage %s: %s\n%s" % (s, exc, traceback.format_exc()))
    os.makedirs(os.path.dirname(REPORT), exist_ok=True)
    with open(REPORT, "w") as f:
        json.dump(REPORT_DATA, f, indent=1, sort_keys=True)
    log("report: " + REPORT)
    unreal.log_warning("[GT-AIRCRAFT] RESULT " + ("FAIL (%d)" % len(FAILURES) if FAILURES else "OK"))


try:
    main()
except Exception:
    unreal.log_error("[GT-AIRCRAFT] RESULT FAIL\n" + traceback.format_exc())
