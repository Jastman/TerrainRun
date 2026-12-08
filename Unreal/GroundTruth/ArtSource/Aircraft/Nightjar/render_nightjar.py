"""TERRAIN RUN ARCADE: renders of NIGHTJAR (the model check views, the portrait cut-out source, the hangar and tarmac pictures).

Run headless on the .blend that build_nightjar.py saved (nothing is saved back into it):
  "C:\\Program Files\\Blender Foundation\\Blender 5.3\\blender.exe" -b NIGHTJAR.blend --python render_nightjar.py -- --set checks
  ... -- --set portrait          (transparent, 3200 px wide; post_nightjar.py crops it and adds the glow)
  ... -- --set hangar            (parked on its gear in a dark hangar, 1600x900 and 1000x1000)
  ... -- --set tarmac            (parked on a wet apron at dusk, 1600x900 and 1000x1000)
  ... -- --set locked            (the hangar picture with the aircraft as a black shape, for a locked slot)
  ... -- --shots check_top,check_front [--samples 32] [--scale 0.5] [--out renders]

Every picture is written as <out>/<shot>.png (default: renders/raw beside this file). Pictures with a glow also get <shot>_emit.png (the lights only, everything else black) so the bloom can be
added afterwards by post_nightjar.py (plain Python + Pillow; the Blender compositor is not used).
Cycles on the GPU (OptiX) when there is one, else the CPU.
"""
import math
import os
import sys

import bpy
from mathutils import Vector

HERE = os.path.dirname(os.path.abspath(__file__))
ARGS = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
BODY_NAME = "SM_Jet_Nightjar"
GEAR_NAME = "SM_Jet_Nightjar_Gear"
Z_GROUND = -2.0
CENTRE = Vector((1.1, 0.0, 0.15))
EMISSIVE = ("MI_Jet_HeatWarm", "MI_Jet_HeatHot", "MI_Jet_NozzleGlow", "MI_Jet_NozzleCore", "MI_LED_Red", "MI_LED_Green", "MI_LED_White")


def arg(name, default=None):
    return ARGS[ARGS.index(name) + 1] if name in ARGS and ARGS.index(name) + 1 < len(ARGS) else default


# ---------------------------------------------------------------------------------------------------------------- shots
# dir: from the aircraft toward the camera. persp: lens in mm and a distance; ortho: the width of the view in metres.
SHOTS = {
    "check_3q_front": {"dir": (1.0, 0.78, 0.42), "lens": 85, "dist": 46.0, "res": (1280, 720), "rig": "studio"},
    "check_3q_rear": {"dir": (-1.0, 0.36, 0.30), "lens": 85, "dist": 46.0, "res": (1280, 720), "rig": "studio"},
    "check_chase": {"dir": (-1.0, 0.0, 0.17), "lens": 50, "dist": 34.0, "res": (1280, 720), "rig": "studio"},
    "check_low_front": {"dir": (1.0, 0.55, -0.12), "lens": 70, "dist": 40.0, "res": (1280, 720), "rig": "studio", "gear": True},
    "check_top": {"dir": (0.0, 0.0, 1.0), "ortho": 23.0, "up": (0.0, 1.0, 0.0), "res": (1280, 640), "rig": "studio"},
    "check_bottom": {"dir": (0.0, 0.0, -1.0), "ortho": 23.0, "up": (0.0, 1.0, 0.0), "res": (1280, 640), "rig": "studio"},
    "check_side": {"dir": (0.0, 1.0, 0.0), "ortho": 23.0, "res": (1280, 400), "rig": "studio", "gear": True},
    "check_front": {"dir": (1.0, 0.0, 0.0), "ortho": 11.0, "res": (1280, 560), "rig": "studio", "gear": True},
    "check_rear": {"dir": (-1.0, 0.0, 0.0), "ortho": 11.0, "res": (1280, 560), "rig": "studio"},
    # the portrait: the view of the other aircraft portraits (nose toward the lower left, seen from above the port bow)
    "portrait": {"dir": (1.0, 0.86, 0.50), "lens": 100, "dist": 60.0, "res": (3200, 1800), "rig": "sun", "transparent": True, "emit_pass": True, "samples": 256},
    # parked, seen low from off the bow. The wide pictures keep the aircraft in the left two thirds (room for a panel on the right); hangar: nose to
    # the left, tarmac: nose to the right.
    "hangar_wide": {"cam": (17.5, 8.8, 1.5), "look": (2.05, 0.8, -0.35), "lens": 31, "res": (1600, 900), "rig": "hangar", "gear": True, "emit_pass": True, "samples": 320},
    "hangar_square": {"cam": (17.5, 8.8, 1.5), "look": (2.5, 0.0, -0.2), "lens": 29, "res": (1000, 1000), "rig": "hangar", "gear": True, "emit_pass": True, "samples": 320},
    # the hangar picture of a LOCKED aircraft: the same view with the whole aircraft a matte black shape and its lights off (a real render, so the floor shows the
    # shape's reflection and shadow and nothing of the paint or the nozzles)
    "hangar_wide_locked": {"cam": (17.5, 8.8, 1.5), "look": (2.05, 0.8, -0.35), "lens": 31, "res": (1600, 900), "rig": "hangar", "gear": True, "silhouette": True, "samples": 320},
    "tarmac_wide": {"cam": (17.5, -8.8, -1.3), "look": (2.97, 0.78, 0.1), "lens": 31, "res": (1600, 900), "rig": "tarmac", "gear": True, "emit_pass": True, "samples": 320},
    "tarmac_square": {"cam": (17.5, -8.8, -1.3), "look": (2.5, 0.0, 0.5), "lens": 29, "res": (1000, 1000), "rig": "tarmac", "gear": True, "emit_pass": True, "samples": 320},
    # the same parked view with nothing behind it (a ground shadow only), for a screen that wants its own backdrop
    "parked_cutout": {"cam": (17.5, 8.8, 1.5), "look": (2.5, 0.0, -0.2), "lens": 31, "res": (1600, 900), "rig": "sun", "gear": True, "transparent": True,
                      "catcher": True, "emit_pass": True, "samples": 256},
}
SETS = {
    "checks": ["check_3q_front", "check_3q_rear", "check_chase", "check_low_front", "check_top", "check_bottom", "check_side", "check_front", "check_rear"],
    "portrait": ["portrait"],
    "hangar": ["hangar_wide", "hangar_square"],
    "locked": ["hangar_wide_locked"],
    "tarmac": ["tarmac_wide", "tarmac_square"],
    "cutout": ["parked_cutout"],
}


# ---------------------------------------------------------------------------------------------------------------- scene helpers
def setup_cycles(scene, samples):
    scene.render.engine = "CYCLES"
    device = "CPU"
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
        print("NIGHTJAR_RENDER no GPU: %s" % exc)
    scene.cycles.device = device
    scene.cycles.samples = samples
    scene.cycles.use_adaptive_sampling = True
    scene.cycles.adaptive_threshold = 0.01
    scene.cycles.use_denoising = True
    for den in ("OPTIX", "OPENIMAGEDENOISE"):
        try:
            scene.cycles.denoiser = den
            break
        except Exception:
            pass
    scene.cycles.max_bounces = 6
    scene.render.image_settings.file_format = "PNG"
    scene.render.image_settings.color_mode = "RGBA"
    scene.render.image_settings.color_depth = "8"
    for look in ("AgX - Medium High Contrast", "Medium High Contrast", "AgX - Base Contrast", "None"):
        try:
            scene.view_settings.view_transform = "AgX"
            scene.view_settings.look = look
            break
        except Exception:
            continue
    return device


def new_world(name):
    world = bpy.data.worlds.new(name)
    try:
        world.use_nodes = True
    except Exception:
        pass
    nt = world.node_tree
    for n in list(nt.nodes):
        nt.nodes.remove(n)
    return world, nt


def gradient_world(scene, stops, strength):
    """A plain sky: stops are (elevation in degrees, colour), from straight down (-90) to the zenith (90)."""
    world, nt = new_world("NJ_World")
    out = nt.nodes.new("ShaderNodeOutputWorld")
    bg = nt.nodes.new("ShaderNodeBackground")
    geo = nt.nodes.new("ShaderNodeNewGeometry")
    sep = nt.nodes.new("ShaderNodeSeparateXYZ")
    ramp = nt.nodes.new("ShaderNodeValToRGB")
    remap = nt.nodes.new("ShaderNodeMapRange")
    # Incoming points back at the camera, so the direction looked along is its negative: 0 straight down, 0.5 the horizon, 1 the zenith
    remap.inputs["From Min"].default_value = -1.0
    remap.inputs["From Max"].default_value = 1.0
    remap.inputs["To Min"].default_value = 1.0
    remap.inputs["To Max"].default_value = 0.0
    stops = sorted(stops)
    el = ramp.color_ramp.elements
    for k, (deg, colour) in enumerate(stops):
        pos = 0.5 + 0.5 * math.sin(math.radians(deg))
        e = el[k] if k < 2 else el.new(pos)
        e.position = pos
        e.color = list(colour) + [1.0]
    nt.links.new(geo.outputs["Incoming"], sep.inputs[0])
    nt.links.new(sep.outputs[2], remap.inputs["Value"])
    nt.links.new(remap.outputs[0], ramp.inputs[0])
    nt.links.new(ramp.outputs["Color"], bg.inputs["Color"])
    bg.inputs["Strength"].default_value = strength
    nt.links.new(bg.outputs[0], out.inputs["Surface"])
    scene.world = world


def flat_world(scene, colour, strength):
    world, nt = new_world("NJ_World")
    out = nt.nodes.new("ShaderNodeOutputWorld")
    bg = nt.nodes.new("ShaderNodeBackground")
    bg.inputs["Color"].default_value = list(colour) + [1.0]
    bg.inputs["Strength"].default_value = strength
    nt.links.new(bg.outputs[0], out.inputs["Surface"])
    scene.world = world


def look_at(obj, target, up=None):
    direction = Vector(target) - obj.location
    obj.rotation_euler = direction.to_track_quat("-Z", "Y").to_euler()
    if up is not None:
        # roll so that the picture's up is the given world direction (used by the straight-down views)
        fwd = direction.normalized()
        upv = Vector(up)
        right = fwd.cross(upv).normalized()
        true_up = right.cross(fwd)
        from mathutils import Matrix
        rot = Matrix((right, true_up, -fwd)).transposed()
        obj.rotation_euler = rot.to_euler()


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


def simple_material(name, base, rough, metal=0.0, emis=None, emis_str=0.0, coat=0.0):
    m = bpy.data.materials.new(name)
    try:
        m.use_nodes = True
    except Exception:
        pass
    bsdf = next(n for n in m.node_tree.nodes if n.type == "BSDF_PRINCIPLED")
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


def add_plane(scene, name, centre, size_x, size_y, material, normal="Z"):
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


def add_box(scene, name, centre, size, material):
    bpy.ops.mesh.primitive_cube_add(size=1.0, location=centre)
    obj = bpy.context.active_object
    obj.name = name
    obj.scale = size
    if material is not None:
        obj.data.materials.append(material)
    return obj


def set_glow(scale_heat, scale_nozzle, scale_led=0.12):
    """Scales the emission of the aircraft's own lights for this picture (the .blend is not saved)."""
    for name in EMISSIVE:
        m = bpy.data.materials.get(name)
        if not m:
            continue
        bsdf = next(n for n in m.node_tree.nodes if n.type == "BSDF_PRINCIPLED")
        if "base_emission" not in m:
            m["base_emission"] = bsdf.inputs["Emission Strength"].default_value
        k = scale_heat if "Heat" in name else (scale_nozzle if "Nozzle" in name else scale_led)
        bsdf.inputs["Emission Strength"].default_value = m["base_emission"] * k


# ---------------------------------------------------------------------------------------------------------------- lighting rigs
STUDIO_SKY = [(-90, (0.30, 0.30, 0.31)), (-4, (0.42, 0.42, 0.43)), (0, (0.86, 0.86, 0.84)), (8, (0.74, 0.76, 0.79)), (90, (0.62, 0.66, 0.74))]
CLEAR_SKY = [(-90, (0.20, 0.19, 0.18)), (-3, (0.36, 0.36, 0.36)), (0, (0.74, 0.82, 0.92)), (10, (0.50, 0.63, 0.82)), (40, (0.28, 0.44, 0.72)), (90, (0.20, 0.34, 0.62))]
DUSK_SKY = [(-90, (0.02, 0.02, 0.025)), (-1.5, (0.05, 0.035, 0.03)), (0, (1.0, 0.40, 0.11)), (2.5, (0.95, 0.33, 0.12)), (6, (0.62, 0.22, 0.20)), (12, (0.26, 0.13, 0.26)),
            (24, (0.07, 0.08, 0.22)), (45, (0.025, 0.04, 0.13)), (90, (0.010, 0.018, 0.07))]


def rig_studio(scene, shot):
    gradient_world(scene, STUDIO_SKY, 1.0)
    add_light(scene, "SUN", "NJ_Key", (8.0, 10.0, 16.0), CENTRE, 3.2, (1.0, 0.97, 0.92), angle=6.0)
    add_light(scene, "SUN", "NJ_Rim", (-14.0, -8.0, 5.0), CENTRE, 1.6, (0.85, 0.92, 1.0), angle=10.0)
    set_glow(1.0, 1.0)


def rig_sun(scene, shot):
    """Sunlit against a clear sky, like the portraits of the other aircraft (which are in-game pictures in sunlight)."""
    gradient_world(scene, CLEAR_SKY, 1.25)
    add_light(scene, "SUN", "NJ_Key", (10.0, 14.0, 20.0), CENTRE, 5.0, (1.0, 0.96, 0.9), angle=2.5)
    add_light(scene, "SUN", "NJ_Rim", (-16.0, -9.0, 4.0), CENTRE, 2.2, (0.78, 0.88, 1.0), angle=8.0)
    add_light(scene, "AREA", "NJ_Fill", (18.0, -6.0, 3.0), CENTRE, 2600.0, (0.9, 0.94, 1.0), size=14.0)
    set_glow(1.0, 1.0)
    if shot.get("catcher"):
        ground = add_plane(scene, "NJ_Catcher", (0.0, 0.0, Z_GROUND), 120.0, 120.0, simple_material("NJ_CatcherMat", (0.2, 0.2, 0.2), 0.6))
        ground.is_shadow_catcher = True


def wet_ground_material(name, base, dry_rough, wet_rough, scale):
    """Damp ground with standing water: a noise picks between a rough and a mirror-smooth finish."""
    m = simple_material(name, base, dry_rough)
    nt = m.node_tree
    bsdf = next(n for n in nt.nodes if n.type == "BSDF_PRINCIPLED")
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


def rig_hangar(scene, shot):
    """A dark hangar: strip lights overhead (what the black skin reflects), the doors behind the tail a little open on a cold dawn."""
    flat_world(scene, (0.006, 0.008, 0.012), 1.0)
    floor = wet_ground_material("NJ_Floor", (0.040, 0.042, 0.046), 0.34, 0.09, 0.16)
    wall = simple_material("NJ_Wall", (0.028, 0.030, 0.034), 0.62)
    steel = simple_material("NJ_Steel", (0.05, 0.05, 0.055), 0.4, metal=0.8)
    add_plane(scene, "NJ_FloorPlane", (0.0, 0.0, Z_GROUND), 200.0, 140.0, floor)
    add_plane(scene, "NJ_SideWall", (0.0, -30.0, 6.0), 200.0, 18.0, wall, normal="Y")
    add_plane(scene, "NJ_Ceiling", (0.0, 0.0, 13.0), 200.0, 140.0, wall)
    # the back wall is the door: two leaves with a gap, the dawn behind them
    add_box(scene, "NJ_DoorLeafA", (-34.0, -44.0, 5.5), (0.5, 50.0, 15.0), wall)
    add_box(scene, "NJ_DoorLeafB", (-34.0, 21.0, 5.5), (0.5, 56.0, 15.0), wall)
    dawn = simple_material("NJ_Dawn", (0.0, 0.0, 0.0), 0.5, emis=(0.34, 0.56, 1.0), emis_str=1.15)
    add_plane(scene, "NJ_DawnGlow", (-60.0, -13.0, 9.0), 26.0, 90.0, dawn, normal="X")
    add_light(scene, "AREA", "NJ_DawnLight", (-36.0, -13.0, 4.0), (0.0, -2.0, 0.0), 7000.0, (0.50, 0.70, 1.0), size=12.0, size_y=9.0)
    # strip lights along the bay, trusses across it
    strip = simple_material("NJ_Strip", (0.0, 0.0, 0.0), 0.5, emis=(0.78, 0.89, 1.0), emis_str=16.0)
    for kx in range(-4, 5):
        for ky in (-1.5, -0.5, 0.5, 1.5):
            add_box(scene, "NJ_StripLight", (kx * 7.4 + 1.0, ky * 6.4, 11.4), (4.8, 0.26, 0.08), strip)
    for kx in range(-4, 6):
        add_box(scene, "NJ_Truss", (kx * 7.4 - 2.7, 0.0, 12.1), (0.28, 130.0, 0.55), steel)
    # amber work lamps low on the side wall, a warm key from the camera side, a cool spot on the nose
    amber = simple_material("NJ_Amber", (0.0, 0.0, 0.0), 0.5, emis=(1.0, 0.52, 0.14), emis_str=24.0)
    for kx in range(-4, 4):
        add_box(scene, "NJ_WallLamp", (kx * 8.0 + 2.0, -29.8, 0.6), (0.7, 0.1, 0.18), amber)
    add_light(scene, "AREA", "NJ_Key", (19.0, 15.0, 3.2), (5.0, 0.0, -0.2), 8200.0, (1.0, 0.80, 0.58), size=5.0)
    add_light(scene, "AREA", "NJ_Top", (0.0, 0.0, 10.5), (0.0, 0.0, 0.0), 2600.0, (0.82, 0.9, 1.0), size=20.0, size_y=5.0)
    add_light(scene, "SPOT", "NJ_NoseSpot", (15.0, -6.0, 10.0), (8.0, 0.0, -0.5), 5200.0, (0.86, 0.93, 1.0), size=0.5, spot=30.0)
    set_glow(0.6, 0.0)


def rig_tarmac(scene, shot):
    """A wet apron at dusk: the sun on the horizon behind the tail, a deep blue sky, apron lights in the standing water."""
    gradient_world(scene, DUSK_SKY, 1.0)
    apron = wet_ground_material("NJ_Apron", (0.032, 0.033, 0.037), 0.30, 0.035, 0.11)
    add_plane(scene, "NJ_ApronPlane", (0.0, 0.0, Z_GROUND), 1600.0, 1600.0, apron)
    sun_dir = Vector((-0.993, 0.120, 0.050)).normalized()
    add_light(scene, "SUN", "NJ_Sun", sun_dir * 60.0, (0.0, 0.0, 0.0), 5.5, (1.0, 0.50, 0.20), angle=2.5)
    disc = simple_material("NJ_SunDisc", (0.0, 0.0, 0.0), 0.5, emis=(1.0, 0.46, 0.13), emis_str=40.0)
    bpy.ops.mesh.primitive_uv_sphere_add(radius=13.0, location=sun_dir * 1400.0, segments=48, ring_count=24)
    sun = bpy.context.active_object
    sun.name = "NJ_SunBall"
    sun.data.materials.append(disc)
    sun.visible_shadow = False
    add_light(scene, "AREA", "NJ_Sky", (6.0, -10.0, 14.0), CENTRE, 4200.0, (0.42, 0.58, 1.0), size=24.0)
    add_light(scene, "AREA", "NJ_Kick", (21.0, -15.0, 2.6), (6.0, 0.0, -0.2), 2400.0, (0.62, 0.78, 1.0), size=5.0)
    # blue taxiway edge lights, amber apron floods far behind
    blue = simple_material("NJ_TaxiBlue", (0.0, 0.0, 0.0), 0.5, emis=(0.10, 0.30, 1.0), emis_str=60.0)
    amber = simple_material("NJ_ApronAmber", (0.0, 0.0, 0.0), 0.5, emis=(1.0, 0.60, 0.20), emis_str=60.0)
    for k in range(-10, 11):
        add_box(scene, "NJ_TaxiLight", (k * 11.0 - 30.0, 26.0 + 0.16 * k * 11.0, Z_GROUND + 0.14), (0.14, 0.14, 0.22), blue)
        add_box(scene, "NJ_TaxiLight", (k * 11.0 - 36.0, 44.0 + 0.16 * k * 11.0, Z_GROUND + 0.14), (0.14, 0.14, 0.22), blue)
    for k in range(-6, 7):
        add_box(scene, "NJ_Flood", (-300.0, k * 38.0 + 120.0, 9.0), (0.4, 0.9, 0.4), amber)
    set_glow(0.6, 0.0)


RIGS = {"studio": rig_studio, "sun": rig_sun, "hangar": rig_hangar, "tarmac": rig_tarmac}


# ---------------------------------------------------------------------------------------------------------------- one picture
def clear_rig(scene):
    for obj in list(scene.objects):
        if obj.name.startswith("NJ_"):
            bpy.data.objects.remove(obj, do_unlink=True)


def render_shot(name, out_dir, samples_override, scale):
    shot = SHOTS[name]
    scene = bpy.context.scene
    clear_rig(scene)
    device = setup_cycles(scene, int(samples_override or shot.get("samples", 64)))
    body, gear = bpy.data.objects[BODY_NAME], bpy.data.objects[GEAR_NAME]
    gear.hide_render = not shot.get("gear", False)
    body.hide_render = False
    RIGS[shot["rig"]](scene, shot)

    cam_data = bpy.data.cameras.new("NJ_Camera")
    cam = bpy.data.objects.new("NJ_Camera", cam_data)
    scene.collection.objects.link(cam)
    if "cam" in shot:
        cam.location = shot["cam"]
        cam_data.lens = shot["lens"]
        look_at(cam, shot["look"])
    else:
        direction = Vector(shot["dir"]).normalized()
        if "ortho" in shot:
            cam_data.type = "ORTHO"
            cam_data.ortho_scale = shot["ortho"]
            cam.location = CENTRE + direction * 60.0
        else:
            cam_data.lens = shot["lens"]
            cam.location = CENTRE + direction * shot["dist"]
        look_at(cam, CENTRE, shot.get("up"))
    cam_data.clip_start, cam_data.clip_end = 0.1, 2000.0
    scene.camera = cam
    w, h = shot["res"]
    scene.render.resolution_x, scene.render.resolution_y = int(w * scale), int(h * scale)
    scene.render.resolution_percentage = 100
    scene.render.film_transparent = bool(shot.get("transparent", False))
    path = os.path.join(out_dir, name + ".png")
    scene.render.filepath = path
    painted = {}
    if shot.get("silhouette"):
        dark = simple_material("NJ_Silhouette", (0.0015, 0.002, 0.003), 0.9)
        next(n for n in dark.node_tree.nodes if n.type == "BSDF_PRINCIPLED").inputs["Specular IOR Level"].default_value = 0.02   # a shape, not a painted aircraft
        for obj in (body, gear):
            painted[obj.name] = [s.material for s in obj.material_slots]
            for slot in obj.material_slots:
                slot.material = dark
    bpy.ops.render.render(write_still=True)
    for obj in (body, gear):
        for slot, mat in zip(obj.material_slots, painted.get(obj.name, [])):
            slot.material = mat
    print("NIGHTJAR_RENDER %s -> %s (%s, %d samples)" % (name, path, device, scene.cycles.samples))

    if shot.get("emit_pass"):
        # the lights only: every other material black, no world, no lamps
        saved = {}
        for obj in scene.objects:
            if obj.type == "MESH":
                saved[obj.name] = [s.material for s in obj.material_slots]
        black = simple_material("NJ_Black", (0.0, 0.0, 0.0), 1.0)
        bsdf = next(n for n in black.node_tree.nodes if n.type == "BSDF_PRINCIPLED")
        bsdf.inputs["Specular IOR Level"].default_value = 0.0
        for obj in scene.objects:
            if obj.type != "MESH":
                continue
            if obj.name not in (BODY_NAME, GEAR_NAME):
                obj.hide_render = True
                continue
            for slot in obj.material_slots:
                if slot.material and slot.material.name not in EMISSIVE:
                    slot.material = black
        lamps = [o for o in scene.objects if o.type == "LIGHT"]
        for lamp in lamps:
            lamp.hide_render = True
        world = scene.world
        flat_world(scene, (0.0, 0.0, 0.0), 0.0)
        scene.render.film_transparent = False
        scene.cycles.samples = 48
        scene.render.filepath = os.path.join(out_dir, name + "_emit.png")
        bpy.ops.render.render(write_still=True)
        scene.world = world
        for obj in scene.objects:
            if obj.type == "MESH" and obj.name in saved:
                for slot, mat in zip(obj.material_slots, saved[obj.name]):
                    slot.material = mat
        print("NIGHTJAR_RENDER %s_emit" % name)


def main():
    out_dir = os.path.abspath(arg("--out", os.path.join(HERE, "renders", "raw")))
    os.makedirs(out_dir, exist_ok=True)
    names = []
    if arg("--set"):
        names += SETS[arg("--set")]
    if arg("--shots"):
        names += [s for s in arg("--shots").split(",") if s]
    if not names:
        names = SETS["checks"]
    for name in names:
        render_shot(name, out_dir, arg("--samples"), float(arg("--scale", "1.0")))


main()
