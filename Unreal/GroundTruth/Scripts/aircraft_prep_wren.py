"""TERRAIN RUN ARCADE: prepare the Cesium consumer drone (WREN, the fourth aircraft) for the Ground Truth aircraft import. Blender in background mode.

Source: Jake's CesiumDrone.zip (consumerDrone.glb, consumerDrone.blend, source/Drone_L.fbx, source/textures/*.png). Extract it into a new, empty folder outside
the repo. Nothing of the zip itself is kept in the repo, only what this script and the texture step below write: ArtSource/Aircraft/wren.

  blender -b --factory-startup --disable-autoexec --python Scripts/aircraft_prep_wren.py -- <zip>/consumerDrone.glb <zip>/source/textures/Drone_L_Drone_Normal.png
      ArtSource/Aircraft/wren <a folder for the preview pictures>

Reads the supplied GLB (never the .blend) and writes, in the convention of ArtSource/Aircraft/glb (one node, no transform, glTF +X forward, +Y up,
metres, the pivot at the airframe centre or at the propeller hub; material names are the Unreal material instance names):
  SM_Wren_Body.glb, SM_Wren_Prop_FL.glb, SM_Wren_Prop_FR.glb, SM_Wren_Prop_RL.glb, SM_Wren_Prop_RR.glb
  wren_prep.json   (scale, bounds, rotor hub positions in Unreal centimetres, spin directions from the blade pitch, the normal map's green convention)
and three preview pictures. The model is scaled so its overall width is SPAN_M (0.30 m) with the propellers as modelled.

Next: Scripts/aircraft_import_wren.py (editor Python) imports ArtSource/Aircraft/wren. The hub positions and spin directions in wren_prep.json are the "rotors"
of the WREN entry in Content/GroundTruthData/Aircraft/aircraft_visuals.json (written by hand from it; "spin" +1 = clockwise seen from above).

Textures (ffmpeg, not this script; into ArtSource/Aircraft/wren/textures; 2048 x 2048, RGB, from the zip's source/textures):
  T_Wren_Body_D, T_Wren_Lens_D   Drone_L_Drone_BaseColor.png, Drone_L_Lenses_BaseColor.png, the alpha dropped (-pix_fmt rgb24); the Cesium branding is in these
  T_Wren_Body_N, T_Wren_Lens_N   Drone_L_Drone_Normal.png, Drone_L_Lenses_Normal.png, the alpha dropped. Green is DOWN (the DirectX sense, which Unreal wants; this
                                 script measures it and writes it to wren_prep.json), so the import does not flip the green channel
  T_Wren_Body_ORM                R = Drone_OA.png (ambient occlusion) softened to 0.65 x + 89 (of 255), so creases are shaded, not black;
                                 G = Drone_L_Drone_Roughness.png; B = Drone_L_Drone_Metallic.png
  T_Wren_Lens_ORM                R = Lenses_OA.png softened to 0.5 x + 128; G = Drone_L_Lenses_Roughness.png; B = Drone_L_Lenses_Metallic.png
    ffmpeg -i <occlusion> -i <roughness> -i <metallic> -filter_complex "[0:v]format=gbrp,extractplanes=r,lut=y='val*0.65+89',setsar=1[r];
        [1:v]format=gbrp,extractplanes=r,setsar=1[g];[2:v]format=gbrp,extractplanes=r,setsar=1[b];[g][b][r]mergeplanes=0x001020:gbrp,format=rgb24" -frames:v 1 <out.png>
  Lenses_OP.png (the lens opacity) is not used: the lens is opaque dark glass here.
"""
import json
import math
import os
import sys

import bpy
import bmesh
import numpy as np
from mathutils import Matrix, Vector

SPAN_M = 0.30
BODY_MAT = "MI_Wren_Body"
LENS_MAT = "MI_Wren_Lens"

argv = sys.argv[sys.argv.index("--") + 1:]
GLB, NORMAL_PNG, OUT_DIR, PREVIEW_DIR = argv[0], argv[1], argv[2], argv[3]
os.makedirs(OUT_DIR, exist_ok=True)
os.makedirs(PREVIEW_DIR, exist_ok=True)


def say(*a):
    print("WRENPREP", *a)
    sys.stdout.flush()


def select_only(objs, active):
    bpy.ops.object.select_all(action="DESELECT")
    for o in objs:
        o.select_set(True)
    bpy.context.view_layer.objects.active = active


def bounds(objs):
    lo = Vector((1e9, 1e9, 1e9))
    hi = Vector((-1e9, -1e9, -1e9))
    for o in objs:
        for v in o.data.vertices:
            p = o.matrix_world @ v.co
            lo = Vector((min(lo.x, p.x), min(lo.y, p.y), min(lo.z, p.z)))
            hi = Vector((max(hi.x, p.x), max(hi.y, p.y), max(hi.z, p.z)))
    return lo, hi


bpy.ops.wm.read_factory_settings(use_empty=True)
bpy.ops.import_scene.gltf(filepath=GLB)
bpy.context.view_layer.update()
say("blender", bpy.app.version_string)

# ---- 1. bake every node transform into the mesh data; drop the hierarchy and the (single key) animation ---------------------------------
meshes = [o for o in bpy.data.objects if o.type == "MESH"]
world = {o.name: o.matrix_world.copy() for o in meshes}
for o in bpy.data.objects:
    o.animation_data_clear()
for o in meshes:
    o.parent = None
    o.matrix_world = Matrix.Identity(4)
    o.data.transform(world[o.name])
    o.data.update()
for o in [o for o in bpy.data.objects if o.type != "MESH"]:
    bpy.data.objects.remove(o, do_unlink=True)
bpy.context.view_layer.update()
lo, hi = bounds(meshes)
say("source bounds (Blender Z up, front +Y)", [round(v, 4) for v in lo], [round(v, 4) for v in hi])

# ---- 2. is the normal map green-up (OpenGL) or green-down (DirectX)? --------------------------------------------------------------------
# On a low-poly face whose vertex normals are averaged with its neighbours, the baked map turns the interpolated normal back to the true
# surface, which at the middle of a flat face is the face normal. So (face normal - interpolated normal) along the tangent must correlate
# with the red channel, and along the bitangent (dP/dv, v up) with the green channel for a green-up map, or against it for a green-down map.
def normal_convention():
    img = bpy.data.images.load(NORMAL_PNG)
    img.colorspace_settings.name = "Non-Color"
    w, h = img.size
    px = np.empty(w * h * 4, dtype=np.float32)
    img.pixels.foreach_get(px)
    px = px.reshape(h, w, 4)      # row 0 is the BOTTOM row: the same sense as Blender's v
    sx = sy = 0.0
    nxx = nyy = dxx = dyy = 0.0
    used = 0
    for o in meshes:
        me = o.data
        if not me.uv_layers.active:
            continue
        body_slots = {i for i, m in enumerate(me.materials) if m and m.name.startswith("droneTex")}
        me.calc_loop_triangles()
        uv = me.uv_layers.active.data
        cn = me.corner_normals
        for t in me.loop_triangles:
            if t.material_index not in body_slots:
                continue
            p = [me.vertices[i].co for i in t.vertices]
            q = [uv[i].uv for i in t.loops]
            e1, e2 = p[1] - p[0], p[2] - p[0]
            du1, dv1 = q[1][0] - q[0][0], q[1][1] - q[0][1]
            du2, dv2 = q[2][0] - q[0][0], q[2][1] - q[0][1]
            det = du1 * dv2 - du2 * dv1
            if abs(det) < 1e-12 or t.area < 1e-9:
                continue
            tan = (e1 * dv2 - e2 * dv1) / det
            bit = (e2 * du1 - e1 * du2) / det
            ni = (cn[t.loops[0]].vector + cn[t.loops[1]].vector + cn[t.loops[2]].vector)
            if ni.length < 1e-6:
                continue
            ni.normalize()
            nf = Vector(t.normal)
            d = nf - ni
            if d.length < 0.05:       # under about 3 degrees: nothing to correct here
                continue
            tan = tan - ni * tan.dot(ni)
            bit = bit - ni * bit.dot(ni)
            if tan.length < 1e-9 or bit.length < 1e-9:
                continue
            tan.normalize()
            bit.normalize()
            u = (q[0][0] + q[1][0] + q[2][0]) / 3.0
            v = (q[0][1] + q[1][1] + q[2][1]) / 3.0
            c = px[int(v * h) % h, int(u * w) % w]
            nx, ny = float(c[0]) * 2.0 - 1.0, float(c[1]) * 2.0 - 1.0
            a = t.area
            dx, dy = d.dot(tan), d.dot(bit)
            sx += a * dx * nx
            sy += a * dy * ny
            dxx += a * dx * dx
            dyy += a * dy * dy
            nxx += a * nx * nx
            nyy += a * ny * ny
            used += 1
    cx = sx / math.sqrt(dxx * nxx) if dxx > 0 and nxx > 0 else 0.0
    cy = sy / math.sqrt(dyy * nyy) if dyy > 0 and nyy > 0 else 0.0
    return used, cx, cy


try:
    used, corr_x, corr_y = normal_convention()
    say("normal map test: %d faces, red correlation %.3f (must be clearly positive for the test to mean anything), green correlation %.3f (positive = green up / OpenGL, negative = green down / DirectX)" % (used, corr_x, corr_y))
except Exception as exc:      # the test is advisory: the prep goes on without it
    used, corr_x, corr_y = 0, 0.0, 0.0
    say("normal map test failed:", repr(exc))

# ---- 3. the four propellers: split the one propeller mesh into loose parts and group them by quadrant -----------------------------------
prop_src = bpy.data.objects["Propellor_Lowpoly"]
select_only([prop_src], prop_src)
bpy.ops.object.mode_set(mode="EDIT")
bpy.ops.mesh.select_all(action="SELECT")
bpy.ops.mesh.separate(type="LOOSE")
bpy.ops.object.mode_set(mode="OBJECT")
parts = [o for o in bpy.context.selected_objects if o.type == "MESH"]
if prop_src not in parts:
    parts.append(prop_src)
say("propeller loose parts:", len(parts))
all_pts = [v.co.copy() for o in parts for v in o.data.vertices]
mid = sum(all_pts, Vector()) / len(all_pts)
groups = {"FL": [], "FR": [], "RL": [], "RR": []}
for o in parts:
    c = sum((v.co for v in o.data.vertices), Vector()) / len(o.data.vertices)
    key = ("F" if c.y > mid.y else "R") + ("L" if c.x < mid.x else "R")     # source: front is +Y, right is +X
    groups[key].append(o)
props = {}
hubs_src = {}
for key, objs in groups.items():
    if not objs:
        raise SystemExit("no propeller parts in quadrant " + key)
    pts = [v.co.copy() for o in objs for v in o.data.vertices]
    cen = sum(pts, Vector()) / len(pts)
    # the hub caps are the parts centred on the spin axis; the blades and their roots sit to either side of it
    caps = []
    for o in objs:
        blo, bhi = bounds([o])
        bc = (blo + bhi) * 0.5
        if math.hypot(bc.x - cen.x, bc.y - cen.y) < 0.03:
            caps.append(bc)
    hub_xy = (sum(caps, Vector()) / len(caps)) if caps else cen
    glo, ghi = bounds(objs)
    hub = Vector((hub_xy.x, hub_xy.y, 0.5 * (glo.z + ghi.z)))
    radius = max(math.hypot(p.x - hub.x, p.y - hub.y) for p in pts)
    select_only(objs, objs[0])
    bpy.ops.object.join()
    joined = bpy.context.view_layer.objects.active
    joined.name = "SM_Wren_Prop_" + key
    joined.data.name = joined.name
    props[key] = joined
    hubs_src[key] = hub
    say("prop %s: %d parts, %d centred caps, hub %s, radius %.4f, %d triangles" % (key, len(objs), len(caps), [round(v, 4) for v in hub], radius, sum(len(p.vertices) - 2 for p in joined.data.polygons)))

# Spin direction from the blade pitch: a blade that lifts has its leading edge up, so its upper faces lean back, against the direction it
# travels. Positive lean along the counter-clockwise tangent (seen from above) means the propeller turns clockwise.
spin_cw = {}
for key, o in props.items():
    hub = hubs_src[key]
    lean = 0.0
    for poly in o.data.polygons:
        n = poly.normal
        if n.z < 0.2:
            continue
        r = Vector((poly.center.x - hub.x, poly.center.y - hub.y, 0.0))
        if r.length < 0.6:      # the hub and the blade roots say nothing about pitch
            continue
        r.normalize()
        ccw = Vector((-r.y, r.x, 0.0))
        lean += poly.area * n.dot(ccw)
    spin_cw[key] = lean > 0.0
    say("prop %s: upper-face lean along the counter-clockwise tangent %.5f -> turns %s seen from above" % (key, lean, "clockwise" if lean > 0.0 else "counter-clockwise"))

# ---- 4. the body: everything else joined into one mesh ----------------------------------------------------------------------------------
body_parts = [o for o in bpy.data.objects if o.type == "MESH" and o not in props.values()]
top = bpy.data.objects["Body_top_Lowpoly"]
select_only(body_parts, top)
bpy.ops.object.join()
body = bpy.context.view_layer.objects.active
body.name = "SM_Wren_Body"
body.data.name = body.name
for m in bpy.data.materials:
    if m.name.startswith("droneTex"):
        m.name = BODY_MAT
    elif m.name.startswith("Lenses"):
        m.name = LENS_MAT
say("body material slots:", [m.name for m in body.data.materials], "triangles", sum(len(p.vertices) - 2 for p in body.data.polygons))
for o in props.values():
    say(o.name, "material slots:", [m.name for m in o.data.materials])

# ---- 5. scale to SPAN_M, turn the nose to +X, put the pivot at the middle of the four hubs ------------------------------------------------
everything = [body] + list(props.values())
lo, hi = bounds(everything)
scale = SPAN_M / (hi.x - lo.x)
hub_mid = sum(hubs_src.values(), Vector()) / 4.0
origin = Vector((hub_mid.x, hub_mid.y, 0.5 * (lo.z + hi.z)))
xf = Matrix.Scale(scale, 4) @ Matrix.Rotation(math.radians(-90.0), 4, "Z") @ Matrix.Translation(-origin)
for o in everything:
    o.data.transform(xf)
    o.data.update()
hubs = {k: xf @ v for k, v in hubs_src.items()}
for key, o in props.items():
    o.data.transform(Matrix.Translation(-hubs[key]))
    o.data.update()
bpy.context.view_layer.update()
blo, bhi = bounds([body])
say("scale %.6f, pivot (source units) %s" % (scale, [round(v, 4) for v in origin]))
say("body bounds m (X forward, Y left, Z up):", [round(v, 4) for v in blo], [round(v, 4) for v in bhi])


def ue_cm(v):       # Blender (X forward, Y left, Z up, metres) -> Unreal (X forward, Y right, Z up, centimetres)
    return [round(v.x * 100.0, 3), round(-v.y * 100.0, 3), round(v.z * 100.0, 3)]


report = {
    "source": os.path.basename(GLB), "span_m": SPAN_M, "scale": scale,
    "normal_map": {"faces": used, "red_correlation": round(corr_x, 4), "green_correlation": round(corr_y, 4),
                   "green": "up_opengl" if corr_y > 0 else "down_directx"},
    "body": {"mesh": "SM_Wren_Body", "slots": [m.name for m in body.data.materials], "triangles": sum(len(p.vertices) - 2 for p in body.data.polygons),
             "bounds_min_ue_cm": ue_cm(Vector((blo.x, bhi.y, blo.z))), "bounds_max_ue_cm": ue_cm(Vector((bhi.x, blo.y, bhi.z)))},
    "props": {},
}
for key, o in props.items():
    plo, phi = bounds([o])
    pr = max(math.hypot(v.co.x, v.co.y) for v in o.data.vertices)
    report["props"][key] = {"mesh": o.name, "slots": [m.name for m in o.data.materials], "triangles": sum(len(p.vertices) - 2 for p in o.data.polygons),
                            "hub_ue_cm": ue_cm(hubs[key]), "radius_cm": round(pr * 100.0, 3), "clockwise_from_above": bool(spin_cw[key]),
                            "bounds_min_m": [round(v, 5) for v in plo], "bounds_max_m": [round(v, 5) for v in phi]}
alo, ahi = lo, hi
report["overall_size_m_forward_right_up"] = [round((ahi.y - alo.y) * scale, 4), round((ahi.x - alo.x) * scale, 4), round((ahi.z - alo.z) * scale, 4)]

# ---- 6. export: one GLB per mesh, no node transform. Each material goes out as a plain stand-in that carries only its NAME (no textures):
#         Unreal's Interchange makes one material slot per glTF material, named after it, and aircraft_import_wren.py assigns its own material
#         instances by that name. (export_materials="PLACEHOLDER" keeps the primitives apart but writes no material at all in Blender 5.3, and
#         Interchange then merges them into ONE unnamed slot: the lens lost its material that way on the first import, 2026-12-07.)
STAND_IN = {}      # the textured material's name -> the name of its plain stand-in
for mat_name in (BODY_MAT, LENS_MAT):
    src_mat = bpy.data.materials.get(mat_name)
    if src_mat is None:
        continue
    src_mat.name = mat_name + "_textured"
    plain = bpy.data.materials.new(mat_name)
    if plain.name != mat_name:
        raise RuntimeError("the stand-in material was named %s, not %s" % (plain.name, mat_name))
    STAND_IN[src_mat.name] = plain.name


def export(o):
    path = os.path.join(OUT_DIR, o.name + ".glb")
    select_only([o], o)
    textured = [s.material for s in o.material_slots]
    for s in o.material_slots:
        if s.material is None or s.material.name not in STAND_IN:
            raise RuntimeError("%s has a material slot without a stand-in: %s" % (o.name, s.material.name if s.material else None))
        s.material = bpy.data.materials[STAND_IN[s.material.name]]
    kw = dict(filepath=path, export_format="GLB", use_selection=True, export_yup=True, export_apply=False, export_materials="EXPORT",
              export_animations=False, export_skins=False, export_morph=False, export_cameras=False, export_lights=False, export_extras=False,
              export_normals=True, export_texcoords=True, export_tangents=False)
    while True:
        try:
            bpy.ops.export_scene.gltf(**kw)
            break
        except TypeError as exc:      # an option this Blender does not know: drop it and retry
            bad = [k for k in kw if k in str(exc) and k != "filepath"]
            if not bad:
                raise
            for k in bad:
                kw.pop(k)
    for s, m in zip(o.material_slots, textured):      # the textured materials back, for the previews
        s.material = m
    say("wrote", path, os.path.getsize(path), "bytes")


for o in everything:
    export(o)
with open(os.path.join(OUT_DIR, "wren_prep.json"), "w") as f:
    json.dump(report, f, indent=1)
say("report", json.dumps(report))

# ---- 7. previews (Workbench, textured): the propellers back at their hubs -----------------------------------------------------------------
try:
    for key, o in props.items():
        o.location = hubs[key]
    scene = bpy.context.scene
    scene.render.engine = "BLENDER_WORKBENCH"
    scene.display.shading.light = "STUDIO"
    scene.display.shading.color_type = "TEXTURE"
    scene.render.resolution_x = 1100
    scene.render.resolution_y = 700
    scene.render.film_transparent = False
    world = bpy.data.worlds.new("W")
    scene.world = world
    world.color = (0.35, 0.37, 0.40)
    cam_data = bpy.data.cameras.new("Cam")
    cam_data.clip_start = 0.01
    cam_data.clip_end = 50.0
    cam_data.lens = 50.0
    cam = bpy.data.objects.new("Cam", cam_data)
    scene.collection.objects.link(cam)
    scene.camera = cam
    for name, eye in (("top", Vector((0.0, 0.0, 0.75))), ("3q", Vector((0.42, 0.34, 0.26))), ("front", Vector((0.6, 0.0, 0.05)))):
        cam.location = eye
        direction = -eye
        up = "X" if name == "top" else "Y"
        cam.rotation_euler = direction.to_track_quat("-Z", "Y").to_euler()
        if name == "top":      # nose (+X) up in the picture
            cam.rotation_euler = (0.0, 0.0, math.radians(-90.0))
        scene.render.filepath = os.path.join(PREVIEW_DIR, "wren_preview_%s.png" % name)
        bpy.ops.render.render(write_still=True)
        say("preview", scene.render.filepath)
except Exception as exc:
    say("preview failed:", repr(exc))
say("done")
