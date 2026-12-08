"""TERRAIN RUN ARCADE: the hangar pictures of the aircraft select (UI/GTUIScreensArcade.cpp), rendered from the aircraft's own source models.

Run headless (Blender 5.x; nothing is saved):
  "C:\\Program Files\\Blender Foundation\\Blender 5.3\\blender.exe" -b --factory-startup --python render_hangar.py -- [--only wren,petrel] [--samples 320]
        [--scale 0.5] [--out <folder>] [--rig hangar|studio] [--no-locked]
then finish them with post_hangar.py (plain Python + Pillow), which writes Content/GroundTruthData/UI/Hangar/<art key>.jpg and <art key>_locked.jpg.

What a picture must be (the screen relies on it; Arcade/GTArcadeFreeFly.h names the art keys):
  16:9. The aircraft stands in the LEFT TWO THIRDS: inside x 0.03..0.78 and y 0.26..0.70 of the picture, centred near (0.42, 0.50). The stats panel covers the right
  third and the roster tiles the bottom; a roster tile shows the picture cropped around that centre. <art key>_locked.jpg is the same view with the aircraft as a black
  shape. The camera is solved for each aircraft so that its outline fills FRAME below, whatever its size.

The hangar is the one of the ANTIPODE pictures (ArtSource/Aircraft/Nightjar/render_nightjar.py, rig_hangar): the same bay, lights and view direction, so the pictures
cross-fade as one place. Every aircraft is at its true size: the big ones stand on their gear on the floor, the small ones on a flight case.

To add an aircraft: one row in AIRCRAFT (its entry in Content/GroundTruthData/Aircraft/aircraft_visuals.json, where it stands, the view). The parts, the rotor
positions and the materials are read from that file, ArtSource/Aircraft/aircraft_materials.json and the .glb files beside it.
"""
import json
import math
import os
import re
import sys

import bpy
import numpy as np
from mathutils import Quaternion, Vector

HERE = os.path.dirname(os.path.abspath(__file__))
PROJECT = os.path.abspath(os.path.join(HERE, "..", ".."))
ART = os.path.join(PROJECT, "ArtSource", "Aircraft")
VISUALS = os.path.join(PROJECT, "Content", "GroundTruthData", "Aircraft", "aircraft_visuals.json")
ARGS = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []

# Where the aircraft's outline goes in the picture: x0, x1, y0, y1 as fractions (y from the top). Centre (0.42, 0.50).
FRAME = (0.06, 0.78, 0.30, 0.70)
LENS_MM = 31.0
RES = (1920, 1080)

# art key -> the aircraft_visuals.json entry; stand: "floor" (on its own gear, skids or legs) or "case" (on a flight case, for the small ones);
# azimuth: how far round the port bow the camera stands, elevation: how far above; fill: how much of the frame the outline takes (1 = all of it);
# frame: its own FRAME (a tall aircraft may reach a little higher); rotor_turn_deg: the rotors are turned this far about their own axis from the position in
# aircraft_visuals.json (PETREL: the pusher's blades level, as it is parked: upright, the lower blade would be in the floor).
AIRCRAFT = {
    "halcyon": {"visual": "HALCYON", "stand": "floor", "azimuth": 38.0, "elevation": 7.0, "frame": (0.06, 0.78, 0.25, 0.70)},
    "petrel": {"visual": "PETREL", "stand": "floor", "azimuth": 31.0, "elevation": 12.0, "rotor_turn_deg": 90.0},
    "lantern": {"visual": "LANTERN", "stand": "floor", "azimuth": 30.0, "elevation": 12.0, "frame": (0.06, 0.78, 0.24, 0.70)},
    "wren": {"visual": "WREN", "stand": "case", "azimuth": 32.0, "elevation": 15.0, "fill": 0.92},
}
GLB_DIRS = ("glb", "wren")
# Materials that carry their own textures on the model's UVs (the WREN): folder, base name, and whether the normal map is DirectX style (green down).
TEXTURED = {
    "MI_Wren_Body": {"dir": os.path.join("wren", "textures"), "base": "T_Wren_Body", "green_down": True},
    "MI_Wren_Lens": {"dir": os.path.join("wren", "textures"), "base": "T_Wren_Lens", "green_down": True},
}
LED_SCALE = 0.22   # the position lights are on, but dim: they are written for daylight


def arg(name, default=None):
    return ARGS[ARGS.index(name) + 1] if name in ARGS and ARGS.index(name) + 1 < len(ARGS) else default


def log(text):
    print("HANGAR_RENDER " + text)
    sys.stdout.flush()


# ---------------------------------------------------------------------------------------------------------------- scene helpers (as render_nightjar.py)
def setup_cycles(scene, samples):
    scene.render.engine = "CYCLES"
    device = "CPU"
    if arg("--device", "gpu").lower() != "cpu":
        try:
            prefs = bpy.context.preferences.addons["cycles"].preferences
            for kind in ("OPTIX", "CUDA"):
                try:
                    prefs.compute_device_type = kind
                except Exception:
                    continue
                prefs.get_devices()
                gpus = [d for d in prefs.devices if d.type == kind]
                if gpus:
                    for d in prefs.devices:
                        d.use = d.type == kind
                    device = "GPU"
                    break
        except Exception as exc:
            log("no GPU: %s" % exc)
    scene.cycles.device = device
    scene.cycles.samples = samples
    scene.cycles.use_adaptive_sampling = True
    scene.cycles.adaptive_threshold = 0.01
    scene.cycles.use_denoising = True
    for den in ("OPTIX", "OPENIMAGEDENOISE") if device == "GPU" else ("OPENIMAGEDENOISE",):
        try:
            scene.cycles.denoiser = den
            break
        except Exception:
            pass
    scene.cycles.max_bounces = 6
    scene.render.image_settings.file_format = "PNG"
    scene.render.image_settings.color_mode = "RGB"
    scene.render.image_settings.color_depth = "8"
    for look in ("AgX - Medium High Contrast", "Medium High Contrast", "AgX - Base Contrast", "None"):
        try:
            scene.view_settings.view_transform = "AgX"
            scene.view_settings.look = look
            break
        except Exception:
            continue
    return device


def principled(material):
    return next(n for n in material.node_tree.nodes if n.type == "BSDF_PRINCIPLED")


def new_material(name):
    m = bpy.data.materials.new(name)
    try:
        m.use_nodes = True
    except Exception:
        pass
    return m


def simple_material(name, base, rough, metal=0.0, emis=None, emis_str=0.0, coat=0.0):
    m = new_material(name)
    bsdf = principled(m)
    bsdf.inputs["Base Color"].default_value = list(base) + [1.0]
    bsdf.inputs["Roughness"].default_value = rough
    bsdf.inputs["Metallic"].default_value = metal
    if coat:
        bsdf.inputs["Coat Weight"].default_value = coat
        bsdf.inputs["Coat Roughness"].default_value = 0.05
    if emis:
        bsdf.inputs["Emission Color"].default_value = list(emis) + [1.0]
        bsdf.inputs["Emission Strength"].default_value = emis_str
    return m


def flat_world(scene, colour, strength):
    world = bpy.data.worlds.new("HG_World")
    try:
        world.use_nodes = True
    except Exception:
        pass
    nt = world.node_tree
    for n in list(nt.nodes):
        nt.nodes.remove(n)
    out = nt.nodes.new("ShaderNodeOutputWorld")
    bg = nt.nodes.new("ShaderNodeBackground")
    bg.inputs["Color"].default_value = list(colour) + [1.0]
    bg.inputs["Strength"].default_value = strength
    nt.links.new(bg.outputs[0], out.inputs["Surface"])
    scene.world = world


def look_at(obj, target):
    obj.rotation_euler = (Vector(target) - obj.location).to_track_quat("-Z", "Y").to_euler()


def add_light(scene, kind, name, location, target, energy, colour=(1.0, 1.0, 1.0), size=1.0, size_y=None, angle=None, spot=None):
    data = bpy.data.lights.new(name, kind)
    data.energy = energy
    data.color = colour
    if kind == "AREA":
        data.shape = "RECTANGLE" if size_y else "SQUARE"
        data.size = size
        if size_y:
            data.size_y = size_y
    if kind == "SUN" and angle is not None:
        data.angle = math.radians(angle)
    if kind == "SPOT":
        data.spot_size = math.radians(spot or 45.0)
        data.spot_blend = 0.4
        data.shadow_soft_size = size
    obj = bpy.data.objects.new(name, data)
    scene.collection.objects.link(obj)
    obj.location = location
    look_at(obj, target)
    return obj


def add_plane(name, centre, size_x, size_y, material, normal="Z"):
    bpy.ops.mesh.primitive_plane_add(size=1.0, location=centre)
    obj = bpy.context.active_object
    obj.name = name
    obj.scale = (size_x, size_y, 1.0)
    if normal == "X":
        obj.rotation_euler = (0.0, math.radians(90.0), 0.0)
    elif normal == "Y":
        obj.rotation_euler = (math.radians(90.0), 0.0, 0.0)
    if material is not None:
        obj.data.materials.append(material)
    return obj


def add_box(name, centre, size, material, bevel=0.0):
    bpy.ops.mesh.primitive_cube_add(size=1.0, location=centre)
    obj = bpy.context.active_object
    obj.name = name
    obj.scale = size
    if material is not None:
        obj.data.materials.append(material)
    if bevel > 0.0:
        bpy.ops.object.transform_apply(location=False, rotation=False, scale=True)
        mod = obj.modifiers.new("HG_Bevel", "BEVEL")
        mod.width = bevel
        mod.segments = 3
        bpy.ops.object.shade_smooth()
        try:
            smooth = obj.modifiers.new("HG_Normals", "WEIGHTED_NORMAL")
            smooth.keep_sharp = True
        except Exception:
            pass
    return obj


# ---------------------------------------------------------------------------------------------------------------- the aircraft
def find_glb(mesh_path):
    """An aircraft_visuals.json mesh path (/Game/.../SM_X.SM_X) -> the .glb it was imported from."""
    name = mesh_path.rsplit(".", 1)[-1]
    for sub in GLB_DIRS:
        path = os.path.join(ART, sub, name + ".glb")
        if os.path.exists(path):
            return path
    raise RuntimeError("no .glb for " + mesh_path)


def import_part(scene, path, name, location=(0.0, 0.0, 0.0), quaternion=(1.0, 0.0, 0.0, 0.0)):
    """The models are in metres, X forward, Y left, Z up, with the part's own origin (a rotor: its hub)."""
    before = set(bpy.data.objects)
    bpy.ops.import_scene.gltf(filepath=path)
    new = [o for o in bpy.data.objects if o not in before]
    root = bpy.data.objects.new(name, None)
    scene.collection.objects.link(root)
    for obj in new:
        if obj.parent is None:
            obj.parent = root
    root.location = location
    root.rotation_mode = "QUATERNION"
    root.rotation_quaternion = Quaternion(quaternion)
    return [o for o in new if o.type == "MESH"]


def ue_to_blender(location_cm, rotation_xyzw):
    """aircraft_visuals.json is Unreal: centimetres, X forward, Y RIGHT. A mirror in Y: the position flips its Y, a rotation flips its X and Z parts."""
    x, y, z = location_cm
    qx, qy, qz, qw = rotation_xyzw
    return (x / 100.0, -y / 100.0, z / 100.0), (qw, -qx, qy, -qz)


def build_aircraft(scene, visual, rotor_turn_deg=0.0):
    with open(VISUALS, "r", encoding="utf-8") as handle:
        entry = json.load(handle)["aircraft"][visual]
    meshes = []
    body = entry.get("body_without_surfaces") or entry["body"]     # the whole model in one piece (the game's body has its control surfaces cut out)
    parts = [(body, "body")] + [(p, "ground") for p in entry.get("ground_parts", [])] + [(p, "rotor") for p in entry.get("rotors", [])]
    for index, (part, kind) in enumerate(parts):
        location, quaternion = ue_to_blender(part.get("location_cm", [0, 0, 0]), part.get("rotation_xyzw", [0, 0, 0, 1]))
        if kind == "rotor" and rotor_turn_deg:
            quaternion = Quaternion(quaternion) @ Quaternion((0.0, 0.0, 1.0), math.radians(rotor_turn_deg))     # a rotor spins about its own Z
        meshes += import_part(scene, find_glb(part["mesh"]), "HG_%s_%s_%d" % (visual, kind, index), location, quaternion)
    return meshes


def image(path, colour):
    img = bpy.data.images.load(path, check_existing=True)
    if not colour:
        img.colorspace_settings.name = "Non-Color"
    return img


def textured_material(name, spec, table):
    """Base colour, normal and occlusion/roughness/metallic pictures on the model's UVs. size: the UVs are in metres and the picture repeats every size metres."""
    m = new_material("HG_" + name)
    nt = m.node_tree
    bsdf = principled(m)
    coord = nt.nodes.new("ShaderNodeTexCoord")
    mapping = nt.nodes.new("ShaderNodeMapping")
    k = spec["uv_scale"]
    mapping.inputs["Scale"].default_value = (k, k, k)
    nt.links.new(coord.outputs["UV"], mapping.inputs["Vector"])

    def tex(path, colour):
        node = nt.nodes.new("ShaderNodeTexImage")
        node.image = image(path, colour)
        nt.links.new(mapping.outputs["Vector"], node.inputs["Vector"])
        return node

    d = tex(spec["D"], True)
    tint = spec.get("tint", [1, 1, 1])
    if list(tint) != [1, 1, 1]:
        mix = nt.nodes.new("ShaderNodeMix")
        mix.data_type = "RGBA"
        mix.blend_type = "MULTIPLY"
        mix.inputs["Factor"].default_value = 1.0
        nt.links.new(d.outputs["Color"], mix.inputs["A"])
        mix.inputs["B"].default_value = list(tint) + [1.0]
        nt.links.new(mix.outputs["Result"], bsdf.inputs["Base Color"])
    else:
        nt.links.new(d.outputs["Color"], bsdf.inputs["Base Color"])
    orm = tex(spec["ORM"], False)
    sep = nt.nodes.new("ShaderNodeSeparateColor")
    nt.links.new(orm.outputs["Color"], sep.inputs["Color"])
    rough = nt.nodes.new("ShaderNodeMath")
    rough.operation = "MULTIPLY"
    rough.use_clamp = True
    rough.inputs[1].default_value = spec.get("rough_mul", 1.0)
    nt.links.new(sep.outputs["Green"], rough.inputs[0])
    nt.links.new(rough.outputs[0], bsdf.inputs["Roughness"])
    nt.links.new(sep.outputs["Blue"], bsdf.inputs["Metallic"])
    n = tex(spec["N"], False)
    normal = nt.nodes.new("ShaderNodeNormalMap")
    normal.inputs["Strength"].default_value = spec.get("nrm", 1.0)
    if spec.get("green_down"):
        nsep = nt.nodes.new("ShaderNodeSeparateColor")
        inv = nt.nodes.new("ShaderNodeMath")
        inv.operation = "SUBTRACT"
        inv.inputs[0].default_value = 1.0
        comb = nt.nodes.new("ShaderNodeCombineColor")
        nt.links.new(n.outputs["Color"], nsep.inputs["Color"])
        nt.links.new(nsep.outputs["Green"], inv.inputs[1])
        nt.links.new(nsep.outputs["Red"], comb.inputs["Red"])
        nt.links.new(inv.outputs[0], comb.inputs["Green"])
        nt.links.new(nsep.outputs["Blue"], comb.inputs["Blue"])
        nt.links.new(comb.outputs["Color"], normal.inputs["Color"])
    else:
        nt.links.new(n.outputs["Color"], normal.inputs["Color"])
    nt.links.new(normal.outputs["Normal"], bsdf.inputs["Normal"])
    if spec.get("coat"):
        bsdf.inputs["Coat Weight"].default_value = spec["coat"]
        bsdf.inputs["Coat Roughness"].default_value = 0.06
    return m


def aircraft_material(name, table, cache):
    if name in cache:
        return cache[name]
    spec = table.get(name)
    own = TEXTURED.get(name)
    if own:
        folder = os.path.join(ART, own["dir"])
        m = textured_material(name, {"D": os.path.join(folder, own["base"] + "_D.png"), "N": os.path.join(folder, own["base"] + "_N.png"),
                                     "ORM": os.path.join(folder, own["base"] + "_ORM.png"), "uv_scale": 1.0, "green_down": own["green_down"]}, table)
    elif spec is None:
        log("no material data for %s: plain grey" % name)
        m = simple_material("HG_" + name, (0.2, 0.2, 0.2), 0.5)
    elif (spec.get("tex") or {}).get("D"):
        t = spec["tex"]
        m = textured_material(name, {"D": os.path.join(ART, t["D"]), "N": os.path.join(ART, t["N"]), "ORM": os.path.join(ART, t["ORM"]),
                                     "uv_scale": 1.0 / spec.get("size", 1.0) if spec.get("uv", "m") == "m" else 1.0, "tint": spec.get("tint", [1, 1, 1]),
                                     "rough_mul": spec.get("rough_mul", 1.0), "nrm": spec.get("nrm", 1.0), "coat": spec.get("coat", 0.0)}, table)
    else:
        m = simple_material("HG_" + name, spec.get("base", [0.5, 0.5, 0.5]), spec.get("rough", 0.5), spec.get("metal", 0.0), spec.get("emis"),
                            spec.get("emis_str", 0.0) * LED_SCALE, spec.get("coat", 0.0))
    cache[name] = m
    return m


def paint(meshes):
    with open(os.path.join(ART, "aircraft_materials.json"), "r", encoding="utf-8") as handle:
        table = json.load(handle)["materials"]
    cache = {}
    for obj in meshes:
        for slot in obj.material_slots:
            if slot.material:
                slot.material = aircraft_material(re.sub(r"\.\d+$", "", slot.material.name), table, cache)


def world_points(meshes):
    bpy.context.view_layer.update()
    chunks = []
    for obj in meshes:
        co = np.empty(len(obj.data.vertices) * 3, dtype=np.float64)
        obj.data.vertices.foreach_get("co", co)
        m = np.array(obj.matrix_world)
        chunks.append(co.reshape(-1, 3) @ m[:3, :3].T + m[:3, 3])
    return np.concatenate(chunks, axis=0)


# ---------------------------------------------------------------------------------------------------------------- the hangar (render_nightjar.py rig_hangar, floor at zf)
def wet_ground_material(name, base, dry_rough, wet_rough, scale):
    m = simple_material(name, base, dry_rough)
    nt = m.node_tree
    bsdf = principled(m)
    coord = nt.nodes.new("ShaderNodeTexCoord")
    noise = nt.nodes.new("ShaderNodeTexNoise")
    noise.inputs["Scale"].default_value = scale
    noise.inputs["Detail"].default_value = 5.0
    ramp = nt.nodes.new("ShaderNodeValToRGB")
    el = ramp.color_ramp.elements
    el[0].position, el[0].color = 0.44, (wet_rough, wet_rough, wet_rough, 1.0)
    el[1].position, el[1].color = 0.60, (dry_rough, dry_rough, dry_rough, 1.0)
    nt.links.new(coord.outputs["Object"], noise.inputs["Vector"])
    nt.links.new(noise.outputs[0], ramp.inputs[0])
    nt.links.new(ramp.outputs["Color"], bsdf.inputs["Roughness"])
    return m


def rig_hangar(scene, zf, aim):
    """A dark hangar: strip lights overhead, the doors behind the tail a little open on a cold dawn. zf: the floor's height; aim: where the key and the spot point."""
    flat_world(scene, (0.006, 0.008, 0.012), 1.0)
    floor = wet_ground_material("HG_Floor", (0.040, 0.042, 0.046), 0.34, 0.09, 0.16)
    wall = simple_material("HG_Wall", (0.028, 0.030, 0.034), 0.62)
    steel = simple_material("HG_Steel", (0.05, 0.05, 0.055), 0.4, metal=0.8)
    add_plane("HG_FloorPlane", (0.0, 0.0, zf), 200.0, 140.0, floor)
    add_plane("HG_SideWall", (0.0, -30.0, zf + 8.0), 200.0, 18.0, wall, normal="Y")
    add_plane("HG_Ceiling", (0.0, 0.0, zf + 15.0), 200.0, 140.0, wall)
    add_box("HG_DoorLeafA", (-34.0, -44.0, zf + 7.5), (0.5, 50.0, 15.0), wall)
    add_box("HG_DoorLeafB", (-34.0, 21.0, zf + 7.5), (0.5, 56.0, 15.0), wall)
    dawn = simple_material("HG_Dawn", (0.0, 0.0, 0.0), 0.5, emis=(0.34, 0.56, 1.0), emis_str=1.15)
    add_plane("HG_DawnGlow", (-60.0, -13.0, zf + 11.0), 26.0, 90.0, dawn, normal="X")
    add_light(scene, "AREA", "HG_DawnLight", (-36.0, -13.0, zf + 6.0), (0.0, -2.0, zf + 2.0), 7000.0, (0.50, 0.70, 1.0), size=12.0, size_y=9.0)
    strip = simple_material("HG_Strip", (0.0, 0.0, 0.0), 0.5, emis=(0.78, 0.89, 1.0), emis_str=16.0)
    for kx in range(-4, 5):
        for ky in (-1.5, -0.5, 0.5, 1.5):
            add_box("HG_StripLight", (kx * 7.4 + 1.0, ky * 6.4, zf + 13.4), (4.8, 0.26, 0.08), strip)
    for kx in range(-4, 6):
        add_box("HG_Truss", (kx * 7.4 - 2.7, 0.0, zf + 14.1), (0.28, 130.0, 0.55), steel)
    amber = simple_material("HG_Amber", (0.0, 0.0, 0.0), 0.5, emis=(1.0, 0.52, 0.14), emis_str=24.0)
    for kx in range(-4, 4):
        add_box("HG_WallLamp", (kx * 8.0 + 2.0, -29.8, zf + 2.6), (0.7, 0.1, 0.18), amber)
    add_light(scene, "AREA", "HG_Key", (19.0, 15.0, zf + 5.2), aim, 8200.0, (1.0, 0.80, 0.58), size=5.0)
    add_light(scene, "AREA", "HG_Top", (0.0, 0.0, zf + 12.5), (0.0, 0.0, zf), 2600.0, (0.82, 0.9, 1.0), size=20.0, size_y=5.0)
    add_light(scene, "SPOT", "HG_NoseSpot", (15.0, -6.0, zf + 12.0), aim, 5200.0, (0.86, 0.93, 1.0), size=0.5, spot=30.0)


def rig_studio(scene, zf, aim):
    """A plain grey room for checking a model: no hangar."""
    flat_world(scene, (0.55, 0.57, 0.60), 1.0)
    add_plane("HG_FloorPlane", (0.0, 0.0, zf), 400.0, 400.0, simple_material("HG_Floor", (0.30, 0.30, 0.31), 0.6))
    add_light(scene, "SUN", "HG_Key", (8.0, 10.0, zf + 16.0), aim, 3.2, (1.0, 0.97, 0.92), angle=6.0)
    add_light(scene, "SUN", "HG_Rim", (-14.0, -8.0, zf + 5.0), aim, 1.6, (0.85, 0.92, 1.0), angle=10.0)


def flight_case(low, high, zf_top):
    """A hard flight case under a small aircraft. low, high: the aircraft's bounds. Returns the floor's height."""
    length = max(0.50, (high[0] - low[0]) + 0.22)
    width = max(0.40, (high[1] - low[1]) + 0.12)
    height = 0.19
    cx, cy = 0.5 * (low[0] + high[0]) - 0.02, 0.5 * (low[1] + high[1])
    # a mid-grey moulded case (the small aircraft are dark, and so is the locked shape: a black case would swallow them), with the fine grain of the moulding
    shell = simple_material("HG_CaseShell", (0.085, 0.089, 0.094), 0.52)
    nt = shell.node_tree
    coord, grain, bump = nt.nodes.new("ShaderNodeTexCoord"), nt.nodes.new("ShaderNodeTexNoise"), nt.nodes.new("ShaderNodeBump")
    grain.inputs["Scale"].default_value = 900.0
    grain.inputs["Detail"].default_value = 2.0
    bump.inputs["Strength"].default_value = 0.22
    bump.inputs["Distance"].default_value = 0.0004
    nt.links.new(coord.outputs["Object"], grain.inputs["Vector"])
    nt.links.new(grain.outputs[0], bump.inputs["Height"])
    nt.links.new(bump.outputs["Normal"], principled(shell).inputs["Normal"])
    trim = simple_material("HG_CaseTrim", (0.008, 0.008, 0.009), 0.7)
    latch = simple_material("HG_CaseLatch", (0.42, 0.43, 0.45), 0.34, metal=1.0)
    hazard = simple_material("HG_CaseStripe", (0.85, 0.36, 0.02), 0.5)
    base_h = height * 0.66
    lid_h = height - base_h - 0.006
    add_box("HG_CaseBase", (cx, cy, zf_top - height + 0.5 * base_h), (length, width, base_h), shell, bevel=0.014)
    add_box("HG_CaseSeam", (cx, cy, zf_top - lid_h - 0.003), (length - 0.012, width - 0.012, 0.006), trim)
    add_box("HG_CaseLid", (cx, cy, zf_top - 0.5 * lid_h), (length, width, lid_h), shell, bevel=0.014)
    # ribs on the lid's long sides, latches and a stripe on the side the camera sees (+Y is port, where the camera stands), a handle on the front
    for k in (-0.30, 0.30):
        add_box("HG_CaseLatch", (cx + k * length, cy + 0.5 * width + 0.004, zf_top - lid_h - 0.006), (0.046, 0.010, 0.058), latch, bevel=0.003)
    add_box("HG_CaseStripe", (cx, cy + 0.5 * width + 0.0006, zf_top - height + 0.36 * base_h), (length * 0.62, 0.0014, 0.016), hazard)
    add_box("HG_CaseHandle", (cx + 0.5 * length + 0.008, cy, zf_top - lid_h - 0.030), (0.016, 0.15, 0.030), trim, bevel=0.005)
    for kx in (-1, 1):
        for ky in (-1, 1):
            add_box("HG_CaseFoot", (cx + kx * (0.5 * length - 0.06), cy + ky * (0.5 * width - 0.06), zf_top - height - 0.004), (0.05, 0.05, 0.010), trim)
    return zf_top - height - 0.009


# ---------------------------------------------------------------------------------------------------------------- the camera
def project(scene, cam, points):
    """World points -> picture fractions (x from the left, y from the top) and depth, as bpy_extras.object_utils.world_to_camera_view."""
    bpy.context.view_layer.update()
    inv = np.array(cam.matrix_world.inverted())
    pc = points @ inv[:3, :3].T + inv[:3, 3]
    frame = cam.data.view_frame(scene=scene)
    xs, ys, zf = [v.x for v in frame], [v.y for v in frame], -frame[0].z
    depth = -pc[:, 2]
    x = (pc[:, 0] * zf / depth - min(xs)) / (max(xs) - min(xs))
    y = (pc[:, 1] * zf / depth - min(ys)) / (max(ys) - min(ys))
    return x, 1.0 - y, depth


def solve_camera(scene, cam, points, direction, fill, frame):
    """Stands the camera along direction from the aircraft and slides the lens so that the aircraft's outline is centred in the frame and as large as fits."""
    low, high = points.min(axis=0), points.max(axis=0)
    centre = Vector(0.5 * (low + high))
    x0, x1, y0, y1 = frame
    tx, ty = 0.5 * (x0 + x1), 0.5 * (y0 + y1)
    wide, tall = (x1 - x0) * fill, (y1 - y0) * fill
    dist = 3.0 * float(np.linalg.norm(high - low))
    cam.data.shift_x = cam.data.shift_y = 0.0

    def measure():
        x, y, depth = project(scene, cam, points)
        return x.min(), x.max(), y.min(), y.max(), depth

    def place():
        cam.location = centre + direction * dist
        look_at(cam, centre)

    place()
    a = measure()
    cam.data.shift_x = cam.data.shift_y = 0.1
    b = measure()
    gain_x = (0.5 * (b[0] + b[1]) - 0.5 * (a[0] + a[1])) / 0.1      # how far the picture moves for one unit of lens shift
    gain_y = (0.5 * (b[2] + b[3]) - 0.5 * (a[2] + a[3])) / 0.1
    cam.data.shift_x = cam.data.shift_y = 0.0
    for _ in range(40):
        place()
        xa, xb, ya, yb, depth = measure()
        cam.data.shift_x -= (0.5 * (xa + xb) - tx) / gain_x
        cam.data.shift_y -= (0.5 * (ya + yb) - ty) / gain_y
        grow = max((xb - xa) / wide, (yb - ya) / tall)
        if abs(grow - 1.0) < 2.0e-4:
            break
        dist *= grow
    xa, xb, ya, yb, depth = measure()
    if not (x0 - 0.005 <= xa and xb <= x1 + 0.005 and y0 - 0.005 <= ya and yb <= y1 + 0.005):
        raise RuntimeError("the camera solve did not fit the aircraft: x %.3f..%.3f y %.3f..%.3f" % (xa, xb, ya, yb))
    return dist, (xa, xb, ya, yb), (float(depth.min()), float(depth.max()))


# ---------------------------------------------------------------------------------------------------------------- one aircraft
def render_aircraft(key, out_dir, samples, scale, rig, locked):
    spec = AIRCRAFT[key]
    bpy.ops.wm.read_factory_settings(use_empty=True)
    scene = bpy.context.scene
    device = setup_cycles(scene, samples)
    scene.render.resolution_x, scene.render.resolution_y = int(RES[0] * scale), int(RES[1] * scale)
    scene.render.resolution_percentage = 100
    scene.render.film_transparent = False

    meshes = build_aircraft(scene, spec["visual"], spec.get("rotor_turn_deg", 0.0))
    paint(meshes)
    points = world_points(meshes)
    low, high = points.min(axis=0), points.max(axis=0)
    centre = 0.5 * (low + high)
    log("%s: %d parts, %.3f x %.3f x %.3f m, lowest point %.3f" % (key, len(meshes), high[0] - low[0], high[1] - low[1], high[2] - low[2], low[2]))
    zf = float(low[2])
    if rig == "hangar" and spec["stand"] == "case":
        zf = flight_case(low, high, zf)
    aim = (float(centre[0]), float(centre[1]), float(centre[2]))
    (rig_hangar if rig == "hangar" else rig_studio)(scene, zf, aim)

    cam_data = bpy.data.cameras.new("HG_Camera")
    cam = bpy.data.objects.new("HG_Camera", cam_data)
    scene.collection.objects.link(cam)
    cam_data.lens = LENS_MM
    cam_data.sensor_width = 36.0
    scene.camera = cam
    azimuth, elevation = math.radians(float(arg("--azimuth", spec["azimuth"]))), math.radians(float(arg("--elevation", spec["elevation"])))
    direction = Vector((math.cos(elevation) * math.cos(azimuth), math.cos(elevation) * math.sin(azimuth), math.sin(elevation)))
    dist, box, depths = solve_camera(scene, cam, points, direction, spec.get("fill", 1.0), spec.get("frame", FRAME))
    cam_data.clip_start, cam_data.clip_end = max(0.005, 0.25 * depths[0]), 2000.0
    if cam.location.z < zf + 0.03:
        raise RuntimeError("the camera is under the floor: raise the elevation of " + key)
    # A little depth of field for the small ones: the aircraft stays sharp end to end (at most about 1.2 px of blur at 1920 wide), the hangar softens behind it.
    if rig == "hangar":
        half = 0.5 * (depths[1] - depths[0]) * 1000.0
        focus = 0.5 * (depths[1] + depths[0]) * 1000.0
        fstop = LENS_MM * LENS_MM * half / (0.0225 * focus * focus)
        cam_data.dof.use_dof = True
        cam_data.dof.focus_distance = focus / 1000.0
        cam_data.dof.aperture_fstop = min(22.0, max(2.8, fstop))
    log("%s: camera %.2f m away at height %.2f m above the floor, f/%.1f, outline x %.3f..%.3f y %.3f..%.3f" % (
        key, dist, cam.location.z - zf, cam_data.dof.aperture_fstop if cam_data.dof.use_dof else 0.0, box[0], box[1], box[2], box[3]))

    suffix = "" if rig == "hangar" else "_" + rig
    scene.render.filepath = os.path.join(out_dir, key + suffix + ".png")
    bpy.ops.render.render(write_still=True)
    log("%s -> %s (%s, %d samples)" % (key, scene.render.filepath, device, scene.cycles.samples))
    if locked and rig == "hangar":
        # the LOCKED picture: the same view with the whole aircraft a matte black shape and its lights off (a real render: the floor shows the shape's reflection)
        dark = simple_material("HG_Silhouette", (0.0015, 0.002, 0.003), 0.9)
        principled(dark).inputs["Specular IOR Level"].default_value = 0.02
        for obj in meshes:
            for slot in obj.material_slots:
                slot.material = dark
        scene.render.filepath = os.path.join(out_dir, key + "_locked.png")
        bpy.ops.render.render(write_still=True)
        log("%s -> %s" % (key, scene.render.filepath))


def main():
    out_dir = os.path.abspath(arg("--out", os.path.join(PROJECT, "Saved", "HangarArt", "raw")))
    os.makedirs(out_dir, exist_ok=True)
    keys = [k for k in (arg("--only") or ",".join(AIRCRAFT)).split(",") if k]
    for key in keys:
        if key not in AIRCRAFT:
            raise RuntimeError("unknown art key " + key)
        render_aircraft(key, out_dir, int(arg("--samples", "320")), float(arg("--scale", "1.0")), arg("--rig", "hangar"), "--no-locked" not in ARGS)


main()
