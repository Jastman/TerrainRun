"""TERRAIN RUN ARCADE: import WREN (the Cesium camera quad, the fourth aircraft) into /Game/GroundTruth/Aircraft. Editor Python.

Windows:  powershell -NoProfile -ExecutionPolicy Bypass -File windows\\With-ArcadeLock.ps1 -Name build -File windows\\Run-EditorScript.ps1 -Cmd -NoStylus
              -TimeoutMinutes 30 -Script Unreal\\GroundTruth\\Scripts\\aircraft_import_wren.py
Mac:      UnrealEditor GroundTruth.uproject -unattended -nosplash -ExecutePythonScript=<this file>
The editor quits by itself when the script ends.

The twin of Scripts/aircraft_import.py for ONE aircraft whose model is not an FOB model. It reads only ArtSource/Aircraft/wren (written by Scripts/aircraft_prep_wren.py and
the texture step described there) and creates, or re-imports in place, only these assets. It never rebuilds the master materials and never touches another aircraft's asset:
  /Game/GroundTruth/Aircraft/Textures/T_Wren_Body_{D,N,ORM}, T_Wren_Lens_{D,N,ORM}
  /Game/GroundTruth/Aircraft/Materials/MI_Wren_Body, MI_Wren_Lens     instances of the existing M_GT_AircraftCarbon (base colour, normal, occlusion/roughness/metallic maps)
  /Game/GroundTruth/Aircraft/Meshes/SM_Wren_Body, SM_Wren_Prop_FL, _FR, _RL, _RR     Nanite, no collision; each propeller has its pivot at its hub
The art has its own folder (not ArtSource/Aircraft/glb and textures) so that aircraft_import.py never picks it up: that script flips the green channel of every *_N
texture (its carbon normal map is green-up), and WREN's normal maps are green-down already.

Log lines start with [GT-AIRCRAFT]; the last is RESULT OK or RESULT FAIL. A report is written to Saved/GroundTruth/AircraftImport/report_wren.json. The script FAILS when
a mesh's object path is not the one Content/GroundTruthData/Aircraft/aircraft_visuals.json ("WREN") names, when its material slots are not the ones the prep wrote, or when
an imported size is not the size the prep wrote. Run-EditorScript.ps1 refuses to start while a compiler runs (another session's unit tests): start it again.

Afterwards, the Choose card's portrait (Content/GroundTruthData/UI/Aircraft/WREN.png), made 2026-12-07 from the PACKAGED arcade game's aircraft showcase: two pictures and a key.
Tools/aircraft_portraits/Make-AircraftPortraits.ps1 starts the booth exe, so the two runs went through windows\\Run-ArcadeShots.ps1 (-Res 1920x1080, an input script that only quits):
  colour  -ExtraArgs "-GTAircraftShowcase -GTNoGlobe -GTAvisIds=WREN -GTAvisView=3q -GTAvisSettle=2 -GTAvisZoom=1.3 -GTAvisNoFloor -GTAvisExposure=0 -GTAvisBackdrop=000000
          -GTAvisBackdropLum=0 -dpcvars=r.BloomQuality=0"
  matte   the same with -GTAvisExposure=3 (the whole aircraft bright on black)
  key     Tools\\aircraft_portraits\\Key-AircraftPortrait.ps1 -In <colour> -Matte <matte> -Out Content\\GroundTruthData\\UI\\Aircraft\\WREN.png, and a copy of the PNG into the
          packaged build's GroundTruth\\Content\\GroundTruthData\\UI\\Aircraft (the next package stages it from the project by itself)
-GTAvisBackdrop is there to HIDE the showcase's studio sphere, not for its colour: in the arcade package the sphere is not drawn but it keeps the sky light off the aircraft
(shadow sides come out black); the backdrop plane itself comes out black, which is what the key wants. The stopped propellers rest at a slightly different angle on every run
(the log line "GTAVIS shot 3q ... rotor0_angle"): repeat a run until the two pictures agree within about half a degree.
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
PARENT = MAT_DIR + "/M_GT_AircraftCarbon"
PROJ = unreal.Paths.convert_relative_path_to_full(unreal.Paths.project_dir())
ART = os.path.join(PROJ, "ArtSource", "Aircraft", "wren")
VISUALS = os.path.join(PROJ, "Content", "GroundTruthData", "Aircraft", "aircraft_visuals.json")
REPORT = os.path.join(PROJ, "Saved", "GroundTruth", "AircraftImport", "report_wren.json")
MATERIALS = {"MI_Wren_Body": "T_Wren_Body", "MI_Wren_Lens": "T_Wren_Lens"}     # material instance (the mesh's slot name) -> its texture set
PROPS = ["FL", "FR", "RL", "RR"]                                               # the order of "rotors" in aircraft_visuals.json
FAILURES = []
REPORT_DATA = {"meshes": {}, "materials": [], "textures": []}


def log(msg):
    unreal.log_warning("[GT-AIRCRAFT] " + str(msg))


def fail(msg):
    FAILURES.append(str(msg))
    unreal.log_error("[GT-AIRCRAFT] FAIL " + str(msg))


def load_json(path):
    with open(path) as f:
        return json.load(f)


# ---------------------------------------------------------------------------------------------------- textures
def textures(prep):
    flip_green = prep.get("normal_map", {}).get("green") == "up_opengl"       # Unreal wants green down; the prep measured which way this map is
    tasks = []
    names = []
    for base in sorted(MATERIALS.values()):
        for suffix in ("D", "N", "ORM"):
            name = "%s_%s" % (base, suffix)
            png = os.path.join(ART, "textures", name + ".png")
            if not os.path.isfile(png):
                fail("missing texture source " + png)
                continue
            t = unreal.AssetImportTask()
            t.set_editor_property("filename", png)
            t.set_editor_property("destination_path", TEX_DIR)
            t.set_editor_property("destination_name", name)
            t.set_editor_property("automated", True)
            t.set_editor_property("replace_existing", True)
            t.set_editor_property("save", False)
            tasks.append(t)
            names.append(name)
    AT.import_asset_tasks(tasks)
    for n in names:
        a = unreal.load_asset(TEX_DIR + "/" + n)
        if not a:
            fail("texture not imported: " + n)
            continue
        if n.endswith("_N"):
            a.set_editor_property("compression_settings", unreal.TextureCompressionSettings.TC_NORMALMAP)
            a.set_editor_property("srgb", False)
            a.set_editor_property("flip_green_channel", bool(flip_green))
        elif n.endswith("_ORM"):
            a.set_editor_property("compression_settings", unreal.TextureCompressionSettings.TC_MASKS)
            a.set_editor_property("srgb", False)
        else:
            a.set_editor_property("srgb", True)
        if not EAL.save_loaded_asset(a):
            fail("could not save texture " + n)
            continue
        REPORT_DATA["textures"].append(TEX_DIR + "/" + n)
    log("textures: %s (normal maps: green %s)" % (", ".join(names), "flipped" if flip_green else "as authored, green down"))


# ---------------------------------------------------------------------------------------------------- material instances
def instances():
    if not EAL.does_asset_exist(PARENT):
        raise RuntimeError("the master material %s is missing (Scripts/aircraft_import.py makes it)" % PARENT)
    parent = unreal.load_asset(PARENT)
    for name, base in sorted(MATERIALS.items()):
        try:
            path = MAT_DIR + "/" + name
            mi = unreal.load_asset(path) if EAL.does_asset_exist(path) else AT.create_asset(
                name, MAT_DIR, unreal.MaterialInstanceConstant, unreal.MaterialInstanceConstantFactoryNew())
            if not mi:
                raise RuntimeError("could not create")
            MEL.set_material_instance_parent(mi, parent)
            for suffix, param in (("D", "BaseColorTex"), ("N", "NormalTex"), ("ORM", "ORMTex")):
                tex = unreal.load_asset("%s/%s_%s" % (TEX_DIR, base, suffix))
                if not tex:
                    raise RuntimeError("missing texture %s_%s" % (base, suffix))
                MEL.set_material_instance_texture_parameter_value(mi, param, tex)
                got = MEL.get_material_instance_texture_parameter_value(mi, param)
                if not got or got.get_path_name() != tex.get_path_name():
                    raise RuntimeError("parameter %s did not take %s_%s" % (param, base, suffix))
            MEL.set_material_instance_scalar_parameter_value(mi, "UVScale", 1.0)       # the model has its own unwrapped UVs: one tile
            MEL.set_material_instance_vector_parameter_value(mi, "Tint", unreal.LinearColor(1.0, 1.0, 1.0, 1.0))
            MEL.set_material_instance_scalar_parameter_value(mi, "RoughMul", 1.0)
            if not EAL.save_loaded_asset(mi):
                raise RuntimeError("could not save")
            REPORT_DATA["materials"].append(path)
        except Exception as exc:
            fail("material instance %s: %s" % (name, exc))
    log("material instances: " + ", ".join(sorted(MATERIALS)))


# ---------------------------------------------------------------------------------------------------- meshes
def pipeline():
    p = unreal.InterchangeGenericAssetsPipeline()
    p.material_pipeline.set_editor_property("import_materials", False)
    p.mesh_pipeline.set_editor_property("build_nanite", True)
    p.common_meshes_properties.set_editor_property("recompute_normals", False)
    p.common_meshes_properties.set_editor_property("recompute_tangents", True)
    return p


def import_mesh(name):
    glb = os.path.join(ART, name + ".glb")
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


def meshes(prep, visuals):
    sme = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem)
    if not sme:
        raise RuntimeError("the static mesh editor subsystem is not available")
    wren = visuals["aircraft"]["WREN"]
    # name -> (the slots the prep wrote, the object path the game will load, the bounds the prep wrote in Unreal centimetres or None)
    wanted = {prep["body"]["mesh"]: (prep["body"]["slots"], wren["body"]["mesh"], (prep["body"]["bounds_min_ue_cm"], prep["body"]["bounds_max_ue_cm"]))}
    for i, key in enumerate(PROPS):
        p = prep["props"][key]
        wanted[p["mesh"]] = (p["slots"], wren["rotors"][i]["mesh"], None)
        if not near(wren["rotors"][i]["location_cm"], p["hub_ue_cm"], 0.01) or (wren["rotors"][i]["spin"] > 0) != bool(p["clockwise_from_above"]):
            fail("aircraft_visuals.json rotor %d (%s) does not match wren_prep.json: %s spin %s against hub %s clockwise %s" % (
                i, key, wren["rotors"][i]["location_cm"], wren["rotors"][i]["spin"], p["hub_ue_cm"], p["clockwise_from_above"]))
    for name in sorted(wanted):
        slots_wanted, visual_path, bounds_wanted = wanted[name]
        try:
            # A mesh imported earlier with other material slots is deleted first: an import over it keeps its stale slots. (The first WREN import, 2026-12-07,
            # had one unnamed slot for the whole body, because the GLB carried no materials; see section 6 of Scripts/aircraft_prep_wren.py.)
            asset_path = visual_path.split(".")[0]
            if EAL.does_asset_exist(asset_path):
                old = unreal.load_asset(asset_path)
                old_slots = [str(s.get_editor_property("material_slot_name")) for s in old.get_editor_property("static_materials")] if old else []
                old = None
                if old_slots != list(slots_wanted):
                    log("%s: deleting the earlier import (material slots %s, wanted %s)" % (name, old_slots, list(slots_wanted)))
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
                key = sname if sname in MATERIALS else (slots_wanted[i] if i < len(slots_wanted) else None)
                mi = unreal.load_asset(MAT_DIR + "/" + key) if key in MATERIALS else None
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
            if slot_names != list(slots_wanted):
                fail("%s has the material slots %s, the prep wrote %s" % (name, slot_names, list(slots_wanted)))
            if bounds_wanted and not (near(lo, bounds_wanted[0], 0.2) and near(hi, bounds_wanted[1], 0.2)):
                fail("%s bounds %s .. %s cm are not the prep's %s .. %s (X forward, Y right, Z up): scale or axes went wrong" % (name, lo, hi, bounds_wanted[0], bounds_wanted[1]))
            if not bounds_wanted:
                # a propeller: its pivot is the hub, so it is centred on the origin, flat, and as long as the prep measured
                radius = max(abs(lo[0]), abs(hi[0]), abs(lo[1]), abs(hi[1]))
                want = max(p["radius_cm"] for p in prep["props"].values())
                if radius > want + 0.2 or radius < 0.5 * want or (hi[2] - lo[2]) > 3.0:
                    fail("%s is not a propeller about its hub: bounds %s .. %s cm, radius wanted %.2f cm" % (name, lo, hi, want))
        except Exception as exc:
            fail("mesh %s: %s\n%s" % (name, exc, traceback.format_exc()))


def main():
    log("art source %s" % ART)
    prep = load_json(os.path.join(ART, "wren_prep.json"))
    visuals = load_json(VISUALS)
    if "WREN" not in visuals.get("aircraft", {}):
        raise RuntimeError("aircraft_visuals.json has no WREN entry")
    for name, step in (("textures", lambda: textures(prep)), ("instances", instances), ("meshes", lambda: meshes(prep, visuals))):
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
