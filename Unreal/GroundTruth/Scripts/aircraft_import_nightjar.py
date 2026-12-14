"""TERRAIN RUN ARCADE: import ANTIPODE (the supersonic high-altitude jet, the fifth aircraft) into /Game/GroundTruth/Aircraft. Editor Python.

Windows:  powershell -NoProfile -ExecutionPolicy Bypass -File windows\\With-ArcadeLock.ps1 -Name build -File windows\\Run-EditorScript.ps1 -Cmd -NoStylus
              -TimeoutMinutes 30 -Script Unreal\\GroundTruth\\Scripts\\aircraft_import_nightjar.py
Mac:      UnrealEditor GroundTruth.uproject -unattended -nosplash -ExecutePythonScript=<this file>
The editor quits by itself when the script ends.

The twin of Scripts/aircraft_import_wren.py for the jet. It reads only ArtSource/Aircraft/Nightjar (written by build_nightjar.py there: export/*.glb, nightjar_meshes.json,
nightjar_materials.json) and creates, or re-imports in place, only these assets. It never rebuilds the master materials and never changes another aircraft's asset:
  /Game/GroundTruth/Aircraft/Materials/MI_Jet_*        the ten instances of the existing M_GT_AircraftSolid that nightjar_materials.json lists (colour, roughness, metal, glow)
  /Game/GroundTruth/Aircraft/Meshes/SM_Jet_Nightjar, SM_Jet_Nightjar_Gear     no collision; the gear is a ground part (aircraft_visuals.json "ground_parts")
The other material slots of the two meshes (MI_Glass_Dark, MI_LED_Red / Green / White, MI_Steel_Dark, MI_Steel_Bare, MI_Rubber, MI_Drone_AnoGunmetal) are the project's
own instances, made by Scripts/aircraft_import.py: they are used as they are and never written.

Log lines start with [GT-AIRCRAFT]; the last is RESULT OK or RESULT FAIL. A report is written to Saved/GroundTruth/AircraftImport/report_nightjar.json. The script FAILS
when a mesh's object path is not the one Content/GroundTruthData/Aircraft/aircraft_visuals.json ("ANTIPODE") names, when its material slots are not the ones the build
wrote, or when an imported size is not the size the build wrote (X forward, Y right, Z up, centimetres). Run-EditorScript.ps1 refuses to start while a compiler runs.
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
MESH_DIR = ROOT + "/Meshes"
PARENT = MAT_DIR + "/M_GT_AircraftSolid"
PROJ = unreal.Paths.convert_relative_path_to_full(unreal.Paths.project_dir())
ART = os.path.join(PROJ, "ArtSource", "Aircraft", "Nightjar")
VISUALS = os.path.join(PROJ, "Content", "GroundTruthData", "Aircraft", "aircraft_visuals.json")
REPORT = os.path.join(PROJ, "Saved", "GroundTruth", "AircraftImport", "report_nightjar.json")
EMISSIVE_GAIN = 9.0     # as Scripts/aircraft_import.py: the exported emission strength times 9
OWN_PREFIX = "MI_Jet_"  # the only material instances this script may create or write
DETAIL_TEX = "/Game/GroundTruth/Aircraft/Textures/T_Nightjar_Detail"   # ArtSource/Aircraft/Nightjar/make_detail_texture.py -> textures/T_Nightjar_Detail.png
PANEL_DETAIL = {   # per skin instance: PanelTilt (random normal tilt per panel), PanelRough, PanelGroove (dark rough panel borders), GlintStrength / GlintRoughness (polished panels), CellSize (cm)
    "MI_Jet_SkinBlack": {"DetailStrength": 1.0, "PanelTilt": 0.07, "PanelRough": 0.4, "PanelGroove": 0.7, "GlintStrength": 0.8, "GlintRoughness": 0.16, "CellSize": 150.0},
    "MI_Jet_PanelGraphite": {"DetailStrength": 0.85, "PanelTilt": 0.05, "PanelRough": 0.3, "PanelGroove": 0.6, "GlintStrength": 0.6, "GlintRoughness": 0.14, "CellSize": 90.0},
}
FAILURES = []
REPORT_DATA = {"meshes": {}, "materials": [], "shared_materials": []}


def log(msg):
    unreal.log_warning("[GT-AIRCRAFT] " + str(msg))


def fail(msg):
    FAILURES.append(str(msg))
    unreal.log_error("[GT-AIRCRAFT] FAIL " + str(msg))


def load_json(path):
    with open(path) as f:
        return json.load(f)


# ---------------------------------------------------------------------------------------------------- material instances
def instances(materials, slots_used):
    if not EAL.does_asset_exist(PARENT):
        raise RuntimeError("the master material %s is missing (Scripts/aircraft_import.py makes it)" % PARENT)
    parent = unreal.load_asset(PARENT)
    for name in sorted(slots_used):
        path = MAT_DIR + "/" + name
        if not name.startswith(OWN_PREFIX):
            # one of the project's own instances: it must be there already, and it is left alone
            if not EAL.does_asset_exist(path):
                fail("the shared material instance %s is missing (Scripts/aircraft_import.py makes it)" % path)
            else:
                REPORT_DATA["shared_materials"].append(path)
            continue
        s = materials.get(name)
        if not s:
            fail("nightjar_materials.json has no entry for %s" % name)
            continue
        try:
            mi = unreal.load_asset(path) if EAL.does_asset_exist(path) else AT.create_asset(
                name, MAT_DIR, unreal.MaterialInstanceConstant, unreal.MaterialInstanceConstantFactoryNew())
            if not mi:
                raise RuntimeError("could not create")
            MEL.set_material_instance_parent(mi, parent)
            base = s.get("base", [0.5, 0.5, 0.5])
            MEL.set_material_instance_vector_parameter_value(mi, "BaseColor", unreal.LinearColor(base[0], base[1], base[2], 1.0))
            # The Blender materials of the leading edges carry a clear coat the master has no input for: a coated surface reads a little glossier.
            rough = float(s.get("rough", 0.5)) * (1.0 - 0.25 * float(s.get("coat", 0.0)))
            MEL.set_material_instance_scalar_parameter_value(mi, "Roughness", rough)
            MEL.set_material_instance_scalar_parameter_value(mi, "Metallic", float(s.get("metal", 0.0)))
            if s.get("emis"):
                e = s["emis"]
                MEL.set_material_instance_vector_parameter_value(mi, "EmissiveColor", unreal.LinearColor(e[0], e[1], e[2], 1.0))
                MEL.set_material_instance_scalar_parameter_value(mi, "EmissiveStrength", float(s.get("emis_str", 0.0)) * EMISSIVE_GAIN)
            else:
                MEL.set_material_instance_scalar_parameter_value(mi, "EmissiveStrength", 0.0)
            if name in PANEL_DETAIL:   # panel detail and sun glint (M_GT_AircraftSolid, Scripts/hypersonic_make_materials.py); the parameters default to 0 elsewhere
                for pname, pval in PANEL_DETAIL[name].items():
                    MEL.set_material_instance_scalar_parameter_value(mi, pname, float(pval))
            if name in PANEL_DETAIL:
                tex = unreal.load_asset(DETAIL_TEX) if EAL.does_asset_exist(DETAIL_TEX) else None
                if tex:
                    MEL.set_material_instance_texture_parameter_value(mi, "DetailTex", tex)
                else:
                    log("no detail texture yet (%s): %s keeps DetailStrength but the default white" % (DETAIL_TEX, name))
            if not EAL.save_loaded_asset(mi):
                raise RuntimeError("could not save")
            REPORT_DATA["materials"].append(path)
        except Exception as exc:
            fail("material instance %s: %s" % (name, exc))
    log("material instances written: %s; shared, untouched: %s" % (", ".join(p.split("/")[-1] for p in REPORT_DATA["materials"]),
                                                                  ", ".join(p.split("/")[-1] for p in REPORT_DATA["shared_materials"])))


# ---------------------------------------------------------------------------------------------------- meshes
def pipeline():
    p = unreal.InterchangeGenericAssetsPipeline()
    p.material_pipeline.set_editor_property("import_materials", False)
    p.mesh_pipeline.set_editor_property("build_nanite", True)
    p.common_meshes_properties.set_editor_property("recompute_normals", False)
    p.common_meshes_properties.set_editor_property("recompute_tangents", True)
    return p


def import_mesh(name):
    glb = os.path.join(ART, "export", name + ".glb")
    if not os.path.isfile(glb):
        raise RuntimeError("missing mesh source " + glb)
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
    found = [p for p in paths if "SM_" in p.split("/")[-1] or "StaticMesh" in p]
    return paths, (found[0] if found else (paths[0] if paths else None))


def near(a, b, tol):
    return all(abs(float(x) - float(y)) <= tol for x, y in zip(a, b))


def ue_bounds_cm(mesh):
    """The build's bounds (Blender metres: X forward, Y LEFT, Z up) as Unreal centimetres (X forward, Y RIGHT, Z up)."""
    lo, hi = mesh["bmin"], mesh["bmax"]
    return [lo[0] * 100.0, -hi[1] * 100.0, lo[2] * 100.0], [hi[0] * 100.0, -lo[1] * 100.0, hi[2] * 100.0]


def meshes(built, visual):
    sme = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    if not sme:
        raise RuntimeError("the static mesh editor subsystem is not available")
    wanted = {"SM_Jet_Nightjar": visual["body"]["mesh"]}
    for part in visual.get("ground_parts", []):
        wanted[part["mesh"].split(".")[-1]] = part["mesh"]
    for part in visual.get("surfaces", []) + ([visual["body_without_surfaces"]] if "body_without_surfaces" in visual else []):   # elevons, rudders and the cut airframe
        wanted[part["mesh"].split(".")[-1]] = part["mesh"]
    for name in sorted(wanted):
        visual_path = wanted[name]
        try:
            if name not in built:
                raise RuntimeError("nightjar_meshes.json has no mesh " + name)
            slots_wanted = list(built[name]["slots"])
            asset_path = visual_path.split(".")[0]
            if EAL.does_asset_exist(asset_path):
                # an earlier import with other material slots is deleted first: an import over it keeps its stale slots
                old = unreal.load_asset(asset_path)
                old_slots = [str(s.get_editor_property("material_slot_name")) for s in old.get_editor_property("static_materials")] if old else []
                old = None
                if old_slots != slots_wanted:
                    log("%s: deleting the earlier import (material slots %s, wanted %s)" % (name, old_slots, slots_wanted))
                    if not EAL.delete_asset(asset_path):
                        raise RuntimeError("could not delete the earlier import " + asset_path)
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
                key = sname if EAL.does_asset_exist(MAT_DIR + "/" + sname) else (slots_wanted[i] if i < len(slots_wanted) else None)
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
            lo = [round(bb.min.x, 3), round(bb.min.y, 3), round(bb.min.z, 3)]
            hi = [round(bb.max.x, 3), round(bb.max.y, 3), round(bb.max.z, 3)]
            size_m = [round((hi[i] - lo[i]) / 100.0, 4) for i in range(3)]
            REPORT_DATA["meshes"][name] = {"object_path": obj_path, "all_paths": paths, "slots": assigned, "nanite": bool(opaque), "bounds_cm": [lo, hi], "size_m_xyz": size_m}
            log("%s: %s, %d slots %s, nanite=%s, bounds cm %s .. %s, size X/Y/Z %s m" % (name, obj_path, len(slots), assigned, opaque, lo, hi, size_m))
            if obj_path != visual_path:
                fail("%s was imported as %s but aircraft_visuals.json names %s" % (name, obj_path, visual_path))
            slot_names = [str(sl.get_editor_property("material_slot_name")) for sl in slots]
            if slot_names != slots_wanted:
                fail("%s has the material slots %s, the build wrote %s" % (name, slot_names, slots_wanted))
            want_lo, want_hi = ue_bounds_cm(built[name])
            if not (near(lo, want_lo, 1.0) and near(hi, want_hi, 1.0)):
                fail("%s bounds %s .. %s cm are not the build's %s .. %s (X forward, Y right, Z up): scale or axes went wrong" % (name, lo, hi, want_lo, want_hi))
        except Exception as exc:
            fail("mesh %s: %s\n%s" % (name, exc, traceback.format_exc()))


def import_detail_texture():
    png = os.path.join(ART, "textures", "T_Nightjar_Detail.png")
    if not os.path.isfile(png):
        raise RuntimeError("missing " + png + " (python make_detail_texture.py)")
    t = unreal.AssetImportTask()
    t.set_editor_property("filename", png)
    t.set_editor_property("destination_path", "/Game/GroundTruth/Aircraft/Textures")
    t.set_editor_property("destination_name", "T_Nightjar_Detail")
    t.set_editor_property("automated", True)
    t.set_editor_property("replace_existing", True)
    t.set_editor_property("save", False)
    AT.import_asset_tasks([t])
    tex = unreal.load_asset(DETAIL_TEX)
    if not tex:
        raise RuntimeError("texture import produced nothing")
    tex.set_editor_property("srgb", True)
    tex.set_editor_property("mip_gen_settings", unreal.TextureMipGenSettings.TMGS_FROM_TEXTURE_GROUP)
    tex.set_editor_property("compression_settings", unreal.TextureCompressionSettings.TC_DEFAULT)
    tex.set_editor_property("address_x", unreal.TextureAddress.TA_CLAMP)
    tex.set_editor_property("address_y", unreal.TextureAddress.TA_CLAMP)
    if not EAL.save_loaded_asset(tex):
        raise RuntimeError("could not save the detail texture")
    log("detail texture imported: %s" % DETAIL_TEX)


def main():
    log("art source %s" % ART)
    built = load_json(os.path.join(ART, "nightjar_meshes.json"))["meshes"]
    materials = load_json(os.path.join(ART, "nightjar_materials.json"))["materials"]
    visuals = load_json(VISUALS)
    if "ANTIPODE" not in visuals.get("aircraft", {}):
        raise RuntimeError("aircraft_visuals.json has no ANTIPODE entry")
    visual = visuals["aircraft"]["ANTIPODE"]
    slots_used = set()
    for mesh in built.values():
        slots_used.update(mesh["slots"])
    for name, step in (("texture", import_detail_texture), ("instances", lambda: instances(materials, slots_used)), ("meshes", lambda: meshes(built, visual))):
        try:
            step()
        except Exception as exc:
            fail("stage %s: %s\n%s" % (name, exc, traceback.format_exc()))
    os.makedirs(os.path.dirname(REPORT), exist_ok=True)
    with open(REPORT, "w") as f:
        json.dump(REPORT_DATA, f, indent=1, sort_keys=True)
    log("report: " + REPORT)
    unreal.log_warning("[GT-AIRCRAFT] RESULT " + ("FAIL (%d)" % len(FAILURES) if FAILURES else "OK"))


try:
    main()
except Exception:
    unreal.log_error("[GT-AIRCRAFT] RESULT FAIL\n" + traceback.format_exc())
