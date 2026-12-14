"""
HALCYON hangar rollout: one pilot loading cutscene, built entirely in Blender (EEVEE).

  blender -b --python build_halcyon_rollout.py -- --save-blend            build + save halcyon_rollout.blend
  blender -b --python build_halcyon_rollout.py -- --still 120 --out s.png  build, render one frame
  blender -b halcyon_rollout.blend -a                                      (frames: set by --frames-dir at build time)

Args (after --): --frames-dir DIR  --w 1920 --h 1080  --samples 48  --still N  --out FILE  --save-blend
                 --start N --end N  (frame range, default 1..540 = 18 s at 30 fps)

World: hangar interior x +-20, y -45..0 (door wall at y=0, nose of the jet points +Y), apron + runway outside, mountains far +Y.
The aircraft is the game's HALCYON (SM_Drone_FlightJet + Gear) with the paint table of KeyArt/build_key_art.py.
Everything else is procedural; people are rig-less jointed figures posed by Python per frame.
"""
import bpy, bmesh, math, os, sys, random
import numpy as np
from mathutils import Vector, Matrix, Euler

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))          # Unreal/GroundTruth
AC = os.path.join(ROOT, "ArtSource", "Aircraft")
argv = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
def arg(n, d):
    return argv[argv.index(n) + 1] if n in argv else d
W, H = int(arg("--w", 1920)), int(arg("--h", 1080))
SAMPLES = int(arg("--samples", 48))
FRAMES_DIR = arg("--frames-dir", os.path.join(os.environ.get("TEMP", "."), "halcyon_frames"))
F0, F1 = int(arg("--start", 1)), int(arg("--end", 750))
TS = 2.5                                                  # the action (crew, jet, engine) starts TS seconds in: the opening is dark shots + the doors sliding open
FPS = 30
random.seed(11)
bpy.ops.wm.read_factory_settings(use_empty=True)
sc = bpy.context.scene

# ------------------------------------------------------------------------------------------------ helpers
def nodes_new(mat):
    mat.use_nodes = True
    mat.node_tree.nodes.clear()
    return mat.node_tree

def N(nt, t, **kw):
    n = nt.nodes.new(t)
    for k, v in kw.items():
        setattr(n, k, v)
    return n

def mathn(nt, op, a=None, b=None, clamp=False):
    n = nt.nodes.new("ShaderNodeMath"); n.operation = op; n.use_clamp = clamp
    for i, v in ((0, a), (1, b)):
        if v is None: continue
        if isinstance(v, (int, float)): n.inputs[i].default_value = v
        else: nt.links.new(v, n.inputs[i])
    return n.outputs[0]

def maprange(nt, v, a0, a1, b0=0.0, b1=1.0, ease=False):
    n = nt.nodes.new("ShaderNodeMapRange")
    n.interpolation_type = "SMOOTHSTEP" if ease else "LINEAR"; n.clamp = True
    n.inputs[1].default_value, n.inputs[2].default_value = a0, a1
    n.inputs[3].default_value, n.inputs[4].default_value = b0, b1
    nt.links.new(v, n.inputs[0]); return n.outputs[0]

def setin(node, name, val):
    if name in node.inputs:
        node.inputs[name].default_value = val

MATS = {}
def pbr(name, col, rough=0.5, metal=0.0, emit=None, es=0.0, coat=0.0, alpha=1.0, spec=0.5):
    if name in MATS: return MATS[name]
    m = bpy.data.materials.new(name); MATS[name] = m
    nt = nodes_new(m)
    b = N(nt, "ShaderNodeBsdfPrincipled")
    b.inputs["Base Color"].default_value = (*col, 1)
    b.inputs["Roughness"].default_value = rough
    b.inputs["Metallic"].default_value = metal
    setin(b, "Coat Weight", coat); setin(b, "Coat Roughness", 0.08)
    setin(b, "Alpha", alpha)
    if emit:
        setin(b, "Emission Color", (*emit, 1)); setin(b, "Emission Strength", es)
    o = N(nt, "ShaderNodeOutputMaterial"); nt.links.new(b.outputs[0], o.inputs[0])
    return m

def emissive(name, col, strength):
    if name in MATS: return MATS[name]
    m = bpy.data.materials.new(name); MATS[name] = m
    nt = nodes_new(m)
    e = N(nt, "ShaderNodeEmission"); e.inputs[0].default_value = (*col, 1); e.inputs[1].default_value = strength
    o = N(nt, "ShaderNodeOutputMaterial"); nt.links.new(e.outputs[0], o.inputs[0])
    return m

COLL = bpy.data.collections.new("Scene"); sc.collection.children.link(COLL)
def link(ob, coll=None):
    (coll or COLL).objects.link(ob); return ob

def mesh_from_bm(name, bm, mat=None, smooth=False, coll=None):
    me = bpy.data.meshes.new(name); bm.to_mesh(me); bm.free()
    if smooth:
        for p in me.polygons: p.use_smooth = True
    ob = bpy.data.objects.new(name, me); link(ob, coll)
    if mat: me.materials.append(mat)
    return ob

def bm_box(bm, c, s, rot=None):
    M = Matrix.Translation(c)
    if rot is not None: M = M @ Euler(rot).to_matrix().to_4x4()
    M = M @ Matrix.Diagonal((s[0], s[1], s[2], 1))
    bmesh.ops.create_cube(bm, size=1.0, matrix=M)

def bm_beam(bm, a, b, t, t2=None):
    a, b = Vector(a), Vector(b); d = b - a; L = d.length
    if L < 1e-5: return
    q = Vector((0, 0, 1)).rotation_difference(d.normalized())
    M = Matrix.Translation((a + b) / 2) @ q.to_matrix().to_4x4() @ Matrix.Diagonal((t, t2 or t, L, 1))
    bmesh.ops.create_cube(bm, size=1.0, matrix=M)

def bm_cyl(bm, c, r, h, seg=14, rot=None, r2=None):
    M = Matrix.Translation(c)
    if rot is not None: M = M @ Euler(rot).to_matrix().to_4x4()
    bmesh.ops.create_cone(bm, cap_ends=True, segments=seg, radius1=r, radius2=(r if r2 is None else r2), depth=h, matrix=M)

def bm_sphere(bm, c, r, sc_=(1, 1, 1), seg=14):
    M = Matrix.Translation(c) @ Matrix.Diagonal((sc_[0], sc_[1], sc_[2], 1))
    bmesh.ops.create_uvsphere(bm, u_segments=seg, v_segments=max(6, seg // 2), radius=r, matrix=M)

def one(name, fn, mat, smooth=False, coll=None):
    bm = bmesh.new(); fn(bm); return mesh_from_bm(name, bm, mat, smooth, coll)

def plane(name, c, sx, sy, mat, rot=(0, 0, 0)):
    bm = bmesh.new(); bm_box(bm, c, (sx, sy, 0.002), rot); return mesh_from_bm(name, bm, mat)

def empty(name, loc=(0, 0, 0), parent=None, coll=None):
    e = bpy.data.objects.new(name, None); e.empty_display_size = 0.1
    link(e, coll); e.location = loc
    if parent: e.parent = parent
    return e

# ------------------------------------------------------------------------------------------------ constants
HX, HY0, HZ_EAVE, HZ_RIDGE = 20.0, -45.0, 11.0, 15.0      # hangar half width, back wall y, eave and ridge height
DOOR_HALF, DOOR_H = 14.0, 12.5
SUN_AZ, SUN_EL = -10.5, 7.5                               # sunrise: low sun straight in through the doors (+Y), a little off to the -X side, so the light sweeps across the nose
JET_Y0 = -20.0
T_ROLL, T_DOOR = 9.0, 15.5                               # T_DOOR is recomputed from the taxi profile below
V_TAXI = 3.4                                              # m/s, taxi speed (accelerates over 4 s)

def sun_dir():                                            # towards the sun
    az, el = math.radians(SUN_AZ), math.radians(SUN_EL)
    return Vector((math.sin(az) * math.cos(el), math.cos(az) * math.cos(el), math.sin(el)))

# ------------------------------------------------------------------------------------------------ materials
def concrete_floor():
    m = bpy.data.materials.new("HangarFloor"); nt = nodes_new(m)
    tc = N(nt, "ShaderNodeTexCoord"); mp = N(nt, "ShaderNodeMapping"); mp.inputs["Scale"].default_value = (1, 1, 1)
    nt.links.new(tc.outputs["Object"], mp.inputs[0])
    n1 = N(nt, "ShaderNodeTexNoise", noise_dimensions="3D"); n1.inputs["Scale"].default_value = 0.35; n1.inputs["Detail"].default_value = 6
    nt.links.new(mp.outputs[0], n1.inputs["Vector"])
    n2 = N(nt, "ShaderNodeTexNoise", noise_dimensions="3D"); n2.inputs["Scale"].default_value = 5.0; n2.inputs["Detail"].default_value = 8
    nt.links.new(mp.outputs[0], n2.inputs["Vector"])
    n3 = N(nt, "ShaderNodeTexNoise", noise_dimensions="3D"); n3.inputs["Scale"].default_value = 70.0; n3.inputs["Detail"].default_value = 4
    nt.links.new(mp.outputs[0], n3.inputs["Vector"])
    # polished epoxy: glossy patches where noise is low, scuffed elsewhere
    n4 = N(nt, "ShaderNodeTexNoise", noise_dimensions="3D"); n4.inputs["Scale"].default_value = 11.0; n4.inputs["Detail"].default_value = 8; n4.inputs["Distortion"].default_value = 0.4
    nt.links.new(mp.outputs[0], n4.inputs["Vector"])
    aof = N(nt, "ShaderNodeAmbientOcclusion"); aof.inputs["Distance"].default_value = 0.8
    wearf = mathn(nt, "ADD", mathn(nt, "MULTIPLY", n4.outputs["Fac"], 0.65), mathn(nt, "MULTIPLY", mathn(nt, "SUBTRACT", 1.0, aof.outputs["AO"]), 0.35))
    rough = maprange(nt, mathn(nt, "ADD", wearf, mathn(nt, "MULTIPLY", n1.outputs["Fac"], 0.0)), 0.2, 0.8, 0.15, 0.55)              # scuffs / wear: broken-up specular
    col = N(nt, "ShaderNodeMix", data_type="RGBA")
    col.inputs[6].default_value = (0.20, 0.205, 0.21, 1); col.inputs[7].default_value = (0.11, 0.115, 0.12, 1)
    nt.links.new(maprange(nt, n2.outputs["Fac"], 0.35, 0.65), col.inputs[0])
    # expansion joints (grid lines every 5 m) as dark seams
    sep = N(nt, "ShaderNodeSeparateXYZ"); nt.links.new(tc.outputs["Object"], sep.inputs[0])
    def seam(ax, off):
        x = mathn(nt, "ADD", ax, off)
        f = mathn(nt, "ABSOLUTE", mathn(nt, "SUBTRACT", mathn(nt, "FRACT", mathn(nt, "DIVIDE", x, 5.0)), 0.5))
        return mathn(nt, "LESS_THAN", f, 0.0, True) if False else maprange(nt, f, 0.485, 0.5, 0.0, 1.0)
    sm = mathn(nt, "MAXIMUM", seam(sep.outputs[0], 0.0), seam(sep.outputs[1], 2.5))
    col2 = N(nt, "ShaderNodeMix", data_type="RGBA"); col2.inputs[7].default_value = (0.02, 0.02, 0.022, 1)
    nt.links.new(sm, col2.inputs[0]); nt.links.new(col.outputs[2], col2.inputs[6])
    bump = N(nt, "ShaderNodeBump"); bump.inputs["Strength"].default_value = 0.05
    nt.links.new(n4.outputs["Fac"], bump.inputs["Height"])
    b = N(nt, "ShaderNodeBsdfPrincipled")
    nt.links.new(col2.outputs[2], b.inputs["Base Color"])
    nt.links.new(mathn(nt, "MAXIMUM", rough, mathn(nt, "MULTIPLY", sm, 0.9)), b.inputs["Roughness"])
    nt.links.new(bump.outputs[0], b.inputs["Normal"])
    setin(b, "Coat Weight", 0.5); setin(b, "Coat Roughness", 0.05)
    o = N(nt, "ShaderNodeOutputMaterial"); nt.links.new(b.outputs[0], o.inputs[0])
    return m

def corrugated(name, col, rough=0.5, metal=0.6, scale=1.6, axis="X", amp=0.35):
    m = bpy.data.materials.new(name); nt = nodes_new(m)
    tc = N(nt, "ShaderNodeTexCoord")
    sep = N(nt, "ShaderNodeSeparateXYZ"); nt.links.new(tc.outputs["Object"], sep.inputs[0])
    wv = N(nt, "ShaderNodeTexWave", wave_type="BANDS", bands_direction=axis, wave_profile="SAW")
    wv.inputs["Scale"].default_value = scale; wv.inputs["Distortion"].default_value = 0.0
    nt.links.new(tc.outputs["Object"], wv.inputs["Vector"])
    nz = N(nt, "ShaderNodeTexNoise", noise_dimensions="3D"); nz.inputs["Scale"].default_value = 2.5; nz.inputs["Detail"].default_value = 6
    nt.links.new(tc.outputs["Object"], nz.inputs["Vector"])
    bump = N(nt, "ShaderNodeBump"); bump.inputs["Strength"].default_value = amp; bump.inputs["Distance"].default_value = 0.05
    nt.links.new(wv.outputs["Fac"], bump.inputs["Height"])
    mix = N(nt, "ShaderNodeMix", data_type="RGBA")
    mix.inputs[6].default_value = (*col, 1); mix.inputs[7].default_value = (col[0] * 0.8, col[1] * 0.8, col[2] * 0.8, 1)
    nt.links.new(maprange(nt, nz.outputs["Fac"], 0.4, 0.7, 0.0, 0.35), mix.inputs[0])
    b = N(nt, "ShaderNodeBsdfPrincipled")
    nt.links.new(mix.outputs[2], b.inputs["Base Color"])
    b.inputs["Metallic"].default_value = metal
    nt.links.new(maprange(nt, nz.outputs["Fac"], 0.3, 0.8, rough * 0.8, rough * 1.4), b.inputs["Roughness"])
    nt.links.new(bump.outputs[0], b.inputs["Normal"])
    o = N(nt, "ShaderNodeOutputMaterial"); nt.links.new(b.outputs[0], o.inputs[0])
    return m

def outdoor_concrete(name, col, joint=8.0):
    m = bpy.data.materials.new(name); nt = nodes_new(m)
    tc = N(nt, "ShaderNodeTexCoord")
    sep = N(nt, "ShaderNodeSeparateXYZ"); nt.links.new(tc.outputs["Object"], sep.inputs[0])
    nz = N(nt, "ShaderNodeTexNoise", noise_dimensions="3D"); nz.inputs["Scale"].default_value = 0.6; nz.inputs["Detail"].default_value = 8
    nt.links.new(tc.outputs["Object"], nz.inputs["Vector"])
    nz2 = N(nt, "ShaderNodeTexNoise", noise_dimensions="3D"); nz2.inputs["Scale"].default_value = 40.0
    nt.links.new(tc.outputs["Object"], nz2.inputs["Vector"])
    def seam(ax):
        f = mathn(nt, "ABSOLUTE", mathn(nt, "SUBTRACT", mathn(nt, "FRACT", mathn(nt, "DIVIDE", ax, joint)), 0.5))
        return maprange(nt, f, 0.49, 0.5, 0.0, 1.0)
    sm = mathn(nt, "MAXIMUM", seam(sep.outputs[0]), seam(sep.outputs[1]))
    mix = N(nt, "ShaderNodeMix", data_type="RGBA")
    mix.inputs[6].default_value = (*col, 1); mix.inputs[7].default_value = (col[0] * 0.6, col[1] * 0.58, col[2] * 0.55, 1)
    nt.links.new(maprange(nt, nz.outputs["Fac"], 0.35, 0.7, 0.0, 0.35), mix.inputs[0])
    mix2 = N(nt, "ShaderNodeMix", data_type="RGBA"); mix2.inputs[7].default_value = (0.03, 0.03, 0.03, 1)
    nt.links.new(sm, mix2.inputs[0]); nt.links.new(mix.outputs[2], mix2.inputs[6])
    b = N(nt, "ShaderNodeBsdfPrincipled"); nt.links.new(mix2.outputs[2], b.inputs["Base Color"])
    nt.links.new(maprange(nt, nz2.outputs["Fac"], 0.3, 0.7, 0.55, 0.85), b.inputs["Roughness"])
    bump = N(nt, "ShaderNodeBump"); bump.inputs["Strength"].default_value = 0.12
    nt.links.new(nz2.outputs["Fac"], bump.inputs["Height"]); nt.links.new(bump.outputs[0], b.inputs["Normal"])
    o = N(nt, "ShaderNodeOutputMaterial"); nt.links.new(b.outputs[0], o.inputs[0])
    return m

def asphalt():
    m = bpy.data.materials.new("Asphalt"); nt = nodes_new(m)
    tc = N(nt, "ShaderNodeTexCoord")
    nz = N(nt, "ShaderNodeTexNoise", noise_dimensions="3D"); nz.inputs["Scale"].default_value = 90.0; nz.inputs["Detail"].default_value = 3
    nt.links.new(tc.outputs["Object"], nz.inputs["Vector"])
    nz2 = N(nt, "ShaderNodeTexNoise", noise_dimensions="3D"); nz2.inputs["Scale"].default_value = 0.2; nz2.inputs["Detail"].default_value = 4
    nt.links.new(tc.outputs["Object"], nz2.inputs["Vector"])
    mix = N(nt, "ShaderNodeMix", data_type="RGBA")
    mix.inputs[6].default_value = (0.04, 0.04, 0.043, 1); mix.inputs[7].default_value = (0.09, 0.085, 0.08, 1)
    nt.links.new(maprange(nt, nz2.outputs["Fac"], 0.35, 0.7), mix.inputs[0])
    b = N(nt, "ShaderNodeBsdfPrincipled"); nt.links.new(mix.outputs[2], b.inputs["Base Color"])
    nt.links.new(maprange(nt, nz.outputs["Fac"], 0.2, 0.8, 0.6, 0.9), b.inputs["Roughness"])
    bump = N(nt, "ShaderNodeBump"); bump.inputs["Strength"].default_value = 0.3
    nt.links.new(nz.outputs["Fac"], bump.inputs["Height"]); nt.links.new(bump.outputs[0], b.inputs["Normal"])
    o = N(nt, "ShaderNodeOutputMaterial"); nt.links.new(b.outputs[0], o.inputs[0])
    return m

def hazard_mat():
    m = bpy.data.materials.new("Hazard"); nt = nodes_new(m)
    tc = N(nt, "ShaderNodeTexCoord"); sep = N(nt, "ShaderNodeSeparateXYZ"); nt.links.new(tc.outputs["Object"], sep.inputs[0])
    s = mathn(nt, "ADD", sep.outputs[0], sep.outputs[1])
    f = mathn(nt, "FRACT", mathn(nt, "DIVIDE", s, 1.2))
    st = mathn(nt, "GREATER_THAN", f, 0.5)
    mix = N(nt, "ShaderNodeMix", data_type="RGBA")
    mix.inputs[6].default_value = (0.9, 0.62, 0.02, 1); mix.inputs[7].default_value = (0.02, 0.02, 0.02, 1)
    nt.links.new(st, mix.inputs[0])
    b = N(nt, "ShaderNodeBsdfPrincipled"); nt.links.new(mix.outputs[2], b.inputs["Base Color"]); b.inputs["Roughness"].default_value = 0.45
    o = N(nt, "ShaderNodeOutputMaterial"); nt.links.new(b.outputs[0], o.inputs[0])
    return m

# ------------------------------------------------------------------------------------------------ hangar structure
def build_hangar():
    steel = pbr("SteelBlue", (0.05, 0.075, 0.12), 0.45, 0.8)
    steelY = pbr("SteelYellow", (0.9, 0.62, 0.03), 0.45, 0.2)
    steelDk = pbr("SteelDark", (0.03, 0.033, 0.04), 0.5, 0.9)
    floor_m = concrete_floor()
    # floor
    one("Floor", lambda bm: bm_box(bm, (0, HY0 / 2 - 0.0, -0.25), (2 * HX, -HY0 + 0.0, 0.5)), floor_m)
    # walls (corrugated), back, left, right, front with door opening
    wallm = corrugated("WallSheet", (0.045, 0.048, 0.055), 0.6, 0.2, scale=1.4, axis="X", amp=1.2)
    wallm_y = corrugated("WallSheetY", (0.045, 0.048, 0.055), 0.6, 0.2, scale=1.4, axis="Y", amp=1.2)
    def walls(bm):
        pass
    bm = bmesh.new()
    bm_box(bm, (0, HY0 - 0.15, 7.5), (2 * HX + 0.6, 0.3, 15.0))                     # back
    for sgn in (-1, 1):                                                              # front wall pieces beside the door
        w = HX - DOOR_HALF
        bm_box(bm, (sgn * (DOOR_HALF + w / 2), 0.15, 6.0), (w, 0.3, 12.0))
    bm_box(bm, (0, 0.15, DOOR_H + (HZ_EAVE + 3.0 - DOOR_H) / 2 + 0.0), (2 * DOOR_HALF, 0.3, HZ_EAVE + 3.0 - DOOR_H))   # lintel + gable fill
    ob = mesh_from_bm("Walls", bm, wallm)
    bm = bmesh.new()
    bm_box(bm, (-HX - 0.15, HY0 / 2, 6.0), (0.3, -HY0, 12.0))                       # left
    bm_box(bm, (HX + 0.15, HY0 / 2, 6.0), (0.3, -HY0, 12.0))                        # right
    ob = mesh_from_bm("WallsSide", bm, wallm_y)
    # side walls need the other band direction: use a second pass material via vertex split is overkill; the sheet bump reads fine on both
    # gable triangles (front + back above eave)
    bm = bmesh.new()
    for y in (HY0 - 0.0, 0.0):
        v = [bm.verts.new(p) for p in [(-HX, y, HZ_EAVE), (HX, y, HZ_EAVE), (0, y, HZ_RIDGE + 0.1)]]
        bm.faces.new(v)
    mesh_from_bm("Gables", bm, wallm)
    # dark lower band (skirt) inside
    one("Skirt", lambda bm: [bm_box(bm, (0, HY0 + 0.02, 0.6), (2 * HX, 0.04, 1.2)),
                             bm_box(bm, (-HX + 0.02, HY0 / 2, 0.6), (0.04, -HY0, 1.2)),
                             bm_box(bm, (HX - 0.02, HY0 / 2, 0.6), (0.04, -HY0, 1.2))], pbr("Skirt", (0.07, 0.08, 0.09), 0.6, 0.2))
    # roof: two sloped sheets
    roofm = corrugated("RoofSheet", (0.16, 0.17, 0.19), 0.6, 0.3, scale=1.2, axis="X", amp=0.4)
    bm = bmesh.new()
    ang = math.atan2(HZ_RIDGE - HZ_EAVE, HX)
    ln = math.hypot(HX, HZ_RIDGE - HZ_EAVE) + 1.0
    for sgn in (-1, 1):
        bm_box(bm, (sgn * (HX / 2 + 0.2), HY0 / 2, (HZ_EAVE + HZ_RIDGE) / 2 + 0.12), (ln, -HY0 + 0.6, 0.12), rot=(0, -sgn * ang, 0))
    mesh_from_bm("Roof", bm, roofm)
    # clerestory glow strips high on both side walls (sky light)
    sky = emissive("ClerestoryGlass", (0.02, 0.025, 0.035), 0.05)          # dark glass: no sky light from the side walls
    bm = bmesh.new()
    for sgn in (-1, 1):
        for k in range(6):
            bm_box(bm, (sgn * (HX - 0.02), HY0 + 4 + k * 7.2, 8.2), (0.05, 5.4, 1.6))
    mesh_from_bm("ClerestoryGlass", bm, sky)
    mullion = pbr("Mullion", (0.02, 0.02, 0.025), 0.5, 0.8)
    bm = bmesh.new()
    for sgn in (-1, 1):
        for k in range(6):
            y0 = HY0 + 4 + k * 7.2
            for j in (-1, 0, 1): bm_box(bm, (sgn * (HX - 0.05), y0 + j * 1.8, 8.2), (0.1, 0.08, 1.7))
            bm_box(bm, (sgn * (HX - 0.05), y0, 8.2), (0.1, 5.6, 0.07))
    mesh_from_bm("Mullions", bm, mullion)
    # trusses
    bm = bmesh.new()
    bays = [HY0 + 3.0 + 6.0 * i for i in range(8)]                  # -42 .. 0
    nodes_x = [-HX + 4.0 * k for k in range(11)]
    def top(x): return HZ_EAVE - 0.35 + (HZ_RIDGE - HZ_EAVE) * (1 - abs(x) / HX)
    BOT = 9.2
    for y in bays:
        for a, b in zip(nodes_x[:-1], nodes_x[1:]):
            bm_beam(bm, (a, y, top(a)), (b, y, top(b)), 0.22, 0.16)               # top chord
            bm_beam(bm, (a, y, BOT), (b, y, BOT), 0.2, 0.16)                       # bottom chord
        for k, x in enumerate(nodes_x):
            bm_beam(bm, (x, y, BOT), (x, y, top(x)), 0.1)
        for k in range(10):
            a, b = nodes_x[k], nodes_x[k + 1]
            if k % 2 == 0: bm_beam(bm, (a, y, BOT), (b, y, top(b)), 0.09)
            else: bm_beam(bm, (a, y, top(a)), (b, y, BOT), 0.09)
        for sgn in (-1, 1):                                                            # columns
            bm_beam(bm, (sgn * (HX - 0.3), y, 0.0), (sgn * (HX - 0.3), y, BOT), 0.42, 0.3)
    for x in nodes_x:                                                                  # purlins
        bm_beam(bm, (x, HY0 + 0.5, top(x) + 0.12), (x, 0.0, top(x) + 0.12), 0.14, 0.12)
    for x in (-HX + 0.2, HX - 0.2, -10.0, 10.0, 0.0):
        bm_beam(bm, (x, HY0 + 0.5, BOT), (x, 0.0, BOT), 0.2, 0.18)
    mesh_from_bm("Trusses", bm, steel)
    # yellow lower column wraps + bollards on columns
    bm = bmesh.new()
    for y in bays:
        for sgn in (-1, 1): bm_box(bm, (sgn * (HX - 0.3), y, 0.7), (0.5, 0.38, 1.4))
    mesh_from_bm("ColumnGuards", bm, steelY)
    # bridge crane: rails on the side walls, a bridge beam, trolley, chain and hook
    bm = bmesh.new()
    for sgn in (-1, 1):
        bm_beam(bm, (sgn * (HX - 0.8), HY0 + 1.0, 8.0), (sgn * (HX - 0.8), -1.0, 8.0), 0.3, 0.4)
    mesh_from_bm("CraneRails", bm, steelDk)
    crane = empty("CraneBridge", (0, -31.0, 0))
    bm = bmesh.new()
    bm_beam(bm, (-HX + 0.8, 0, 7.5), (HX - 0.8, 0, 7.5), 0.9, 0.7)
    for sgn in (-1, 1): bm_box(bm, (sgn * (HX - 0.8), 0, 7.7), (0.8, 2.2, 0.8))
    bm_beam(bm, (-HX + 0.8, 0.55, 8.1), (HX - 0.8, 0.55, 8.1), 0.08, 0.5)
    ob = mesh_from_bm("CraneGirder", bm, steelY); ob.parent = crane
    trol = empty("CraneTrolley", (4.0, 0, 0), crane)
    bm = bmesh.new()
    bm_box(bm, (0, 0, 6.85), (1.5, 1.4, 0.5))
    for z in np.arange(3.2, 6.6, 0.22):
        bm_cyl(bm, (0, 0, z), 0.03, 0.2, 6, rot=(math.pi / 2, 0, 0) if int(z * 100) % 2 else (0, math.pi / 2, 0))
    bm_box(bm, (0, 0, 3.0), (0.35, 0.25, 0.4)); bm_beam(bm, (0, 0, 2.7), (0.0, 0, 2.2), 0.08)
    ob = mesh_from_bm("CraneHook", bm, steelDk); ob.parent = trol
    bm = bmesh.new(); bm_cyl(bm, (0, 0, 2.55), 0.14, 0.12, 10, rot=(math.pi / 2, 0, 0), r2=0.14)
    ob = mesh_from_bm("HookRing", bm, steelY); ob.parent = trol
    # hanging lamps (high bay): emissive fixtures + a handful of real area lights
    lampm = emissive("LampEmit", (1.0, 0.86, 0.66), 70.0)
    shade = pbr("LampShade", (0.5, 0.52, 0.55), 0.4, 0.8)
    bm = bmesh.new(); bm2 = bmesh.new()
    lamp_pos = []
    for iy, y in enumerate(bays[:-1]):
        for x in (-12.0, 0.0, 12.0):
            z = top(x) - 0.4
            lamp_pos.append((x, y + 3.0, z))
    for (x, y, z) in lamp_pos:
        bm_cyl(bm, (x, y, z - 0.9), 0.6, 0.35, 14, r2=0.15)
        bm_beam(bm, (x, y, z), (x, y, z - 0.75), 0.04)
        bm_cyl(bm2, (x, y, z - 1.08), 0.42, 0.04, 14)
    mesh_from_bm("LampShades", bm, shade); mesh_from_bm("LampBulbs", bm2, lampm)
    for i, (x, y, z) in enumerate(lamp_pos):
        if i % 2: continue
        ld = bpy.data.lights.new(f"Lamp{i}", "AREA"); ld.shape = "DISK"; ld.size = 1.2
        stage = abs(x) < 9.5 and -32.0 < y < -2.0                               # focal pool over the jet + marshaller; everything else is dimmed
        ld.energy = 3200 if stage else 3200 * 0.3; ld.color = (1.0, 0.84, 0.62)
        lo = link(bpy.data.objects.new(f"Lamp{i}", ld)); lo.location = (x, y, z - 1.1)
        ld.use_shadow = (i % 8 == 0)
    # fluorescent strips along the bottom chords + coloured bay lights near the front
    bm = bmesh.new()
    for y in bays:
        bm_box(bm, (-8.0, y + 0.3, BOT - 0.2), (6.0, 0.15, 0.06)); bm_box(bm, (8.0, y + 0.3, BOT - 0.2), (6.0, 0.15, 0.06))
    mesh_from_bm("Tubes", bm, emissive("TubeEmit", (0.82, 0.92, 1.0), 9.0))
    # big sliding doors, parked open on the outside of the front wall
    doorm = pbr("DoorSheet", (0.035, 0.06, 0.11), 0.55, 0.15)
    for sgn in (-1, 1):
        d = empty(f"DoorLeaf{'L' if sgn < 0 else 'R'}", (sgn * (DOOR_HALF + 7.0 + 0.2), 0.9, 0))
        bm = bmesh.new(); bm_box(bm, (0, 0, DOOR_H / 2 + 0.3), (14.0, 0.25, DOOR_H + 0.6))
        o1 = mesh_from_bm(d.name + "_skin", bm, doorm); o1.parent = d
        bm = bmesh.new()
        for k in range(-3, 4): bm_box(bm, (k * 2.0, -0.17, DOOR_H / 2 + 0.3), (0.16, 0.12, DOOR_H + 0.4))
        for z in (1.0, 4.5, 8.0, 11.5): bm_box(bm, (0, -0.17, z), (14.0, 0.14, 0.2))
        o2 = mesh_from_bm(d.name + "_ribs", bm, steel); o2.parent = d
        bm = bmesh.new()
        bm_box(bm, (0, 0.14, 0.45), (14.0, 0.06, 0.9)); bm_box(bm, (0, -0.2, 0.45), (14.0, 0.06, 0.9))          # hazard footers both sides
        bm_box(bm, (-sgn * 6.75, -0.2, DOOR_H / 2 + 0.3), (0.5, 0.05, DOOR_H - 0.4)); bm_box(bm, (-sgn * 6.75, 0.14, DOOR_H / 2 + 0.3), (0.5, 0.05, DOOR_H - 0.4))
        o3 = mesh_from_bm(d.name + "_hz", bm, hazard_mat()); o3.parent = d
        bm = bmesh.new()
        for ci in range(6):
            for ri in range(4):
                for yy in (-0.2, 0.17): bm_box(bm, (-5.75 + ci * 2.3, yy, 1.9 + ri * 2.95), (2.0, 0.05, 2.5))
        o5 = mesh_from_bm(d.name + "_panels", bm, pbr("DoorPanel", (0.06, 0.085, 0.12), 0.5, 0.1)); o5.parent = d
        bevel(o5, 0.015, 2)
        bm = bmesh.new()
        for k in (-5, -1, 3): bm_cyl(bm, (k + 0.5, 0, DOOR_H + 0.5), 0.3, 0.2, 12, rot=(math.pi / 2, 0, 0))
        o4 = mesh_from_bm(d.name + "_wheels", bm, steelDk); o4.parent = d
    bm = bmesh.new()
    bm_beam(bm, (-HX - 8.0, 0.9, DOOR_H + 0.9), (HX + 8.0, 0.9, DOOR_H + 0.9), 0.4, 0.5)       # top track
    bm_beam(bm, (-HX - 8.0, 0.75, 0.04), (HX + 8.0, 0.75, 0.04), 0.1, 0.05)
    mesh_from_bm("DoorTrack", bm, steelDk)
    # hazard frame around the opening
    bm = bmesh.new()
    for sgn in (-1, 1): bm_box(bm, (sgn * (DOOR_HALF + 0.18), 0.33, DOOR_H / 2), (0.36, 0.06, DOOR_H))
    bm_box(bm, (0, 0.33, DOOR_H + 0.18), (2 * DOOR_HALF + 0.72, 0.06, 0.36))
    mesh_from_bm("DoorFrame", bm, hazard_mat())

    # floor markings
    yellow = pbr("PaintYellow", (0.85, 0.6, 0.02), 0.5, 0.0)
    white = pbr("PaintWhite", (0.8, 0.8, 0.78), 0.5, 0.0)
    red = pbr("PaintRed", (0.6, 0.04, 0.03), 0.5, 0.0)
    green = pbr("PaintGreen", (0.04, 0.4, 0.12), 0.5, 0.0)
    Z = 0.010
    bm = bmesh.new()
    def line(c, sx, sy): bm_box(bm, (c[0], c[1], Z), (sx, sy, 0.004))
    # aircraft parking box (14 x 12) around the jet
    cx, cy, bw, bl = 0.0, JET_Y0, 13.0, 14.0
    line((cx - bw / 2, cy, ), 0.18, bl); line((cx + bw / 2, cy), 0.18, bl)
    line((cx, cy - bl / 2), bw, 0.18); line((cx, cy + bl / 2), bw, 0.18)
    # tow / centre line through the whole hangar and out the door
    for y in np.arange(HY0 + 1.0, -0.5, 4.0): line((0, y + 1.5), 0.16, 3.0)
    # walkway lines along walls (green) and equipment zones (red)
    for sgn in (-1, 1): line((sgn * (HX - 3.2), HY0 / 2), 0.14, -HY0 - 2.0)
    for (x, y, sx, sy) in [(-16.0, -36.0, 5.0, 3.6), (16.0, -12.0, 4.0, 3.0), (-9.0, -23.0, 3.4, 3.4)]:
        line((x, y - sy / 2), sx, 0.1); line((x, y + sy / 2), sx, 0.1); line((x - sx / 2, y), 0.1, sy); line((x + sx / 2, y), 0.1, sy)
    mesh_from_bm("FloorYellow", bm, yellow)
    bm = bmesh.new()
    def lineg(c, sx, sy): bm_box(bm, (c[0], c[1], Z + 0.001), (sx, sy, 0.004))
    for sgn in (-1, 1):
        lineg((sgn * (HX - 3.2) , HY0 / 2), 0.0, 0.0)
    mesh_from_bm("FloorWhite", bm, white)
    # hazard strip on the threshold
    bm = bmesh.new(); bm_box(bm, (0, -0.8, Z), (2 * DOOR_HALF, 1.0, 0.004)); mesh_from_bm("Threshold", bm, hazard_mat())
    # big stencilled text on the wall + floor
    for (txt, loc, rot, size, mat_) in [("HANGAR  03", (0, HY0 + 0.05, 9.5), (math.pi / 2, 0, 0), 2.6, yellow),
                                        ("HALCYON", (0, JET_Y0 - 10.5, Z), (0, 0, 0), 1.3, white)]:
        cu = bpy.data.curves.new(txt, "FONT"); cu.body = txt; cu.size = size; cu.align_x = "CENTER"; cu.extrude = 0.003
        ob = bpy.data.objects.new(txt, cu); link(ob); ob.location = loc; ob.rotation_euler = rot; cu.materials.append(mat_)
    # exit signs
    ex = emissive("ExitSign", (0.1, 1.0, 0.3), 8.0)
    bm = bmesh.new()
    bm_box(bm, (-HX + 0.2, -6.0, 3.4), (0.1, 1.0, 0.35)); bm_box(bm, (HX - 0.2, HY0 + 6.0, 3.4), (0.1, 1.0, 0.35))
    mesh_from_bm("ExitSigns", bm, ex)
    return top, bays

# ------------------------------------------------------------------------------------------------ props
def decal(name, xy, sx, sy, kind, rz=0.0, z=0.011):
    m = bpy.data.materials.get("Decal_" + kind)
    if m is None:
        m = bpy.data.materials.new("Decal_" + kind); nt = nodes_new(m)
        tc = N(nt, "ShaderNodeTexCoord"); sep = N(nt, "ShaderNodeSeparateXYZ"); nt.links.new(tc.outputs["UV"], sep.inputs[0])
        nz = N(nt, "ShaderNodeTexNoise", noise_dimensions="3D"); nz.inputs["Scale"].default_value = 3.5 if kind == "oil" else 9.0; nz.inputs["Detail"].default_value = 6.0
        nt.links.new(tc.outputs["UV"], nz.inputs["Vector"])
        nz2 = N(nt, "ShaderNodeTexNoise", noise_dimensions="3D"); nz2.inputs["Scale"].default_value = 60.0; nt.links.new(tc.outputs["UV"], nz2.inputs["Vector"])
        cx = mathn(nt, "SUBTRACT", sep.outputs[0], 0.5); cy = mathn(nt, "SUBTRACT", sep.outputs[1], 0.5)
        if kind == "tyre":
            r = mathn(nt, "MAXIMUM", mathn(nt, "ABSOLUTE", mathn(nt, "MULTIPLY", cx, 2.0)), mathn(nt, "MULTIPLY", mathn(nt, "ABSOLUTE", mathn(nt, "MULTIPLY", cy, 2.0)), 0.9))
            base = mathn(nt, "SUBTRACT", 1.0, r)
        else:
            r = mathn(nt, "SQRT", mathn(nt, "ADD", mathn(nt, "MULTIPLY", cx, cx), mathn(nt, "MULTIPLY", cy, cy)))
            base = mathn(nt, "SUBTRACT", 1.0, mathn(nt, "MULTIPLY", r, 2.0))
        shape = mathn(nt, "ADD", mathn(nt, "MULTIPLY", base, 1.3), mathn(nt, "SUBTRACT", nz.outputs["Fac"], 0.55))
        alpha = maprange(nt, shape, 0.15, 0.4, 0.0, {"oil": 0.92, "tyre": 0.55, "scuff": 0.28}[kind])
        if kind != "oil": alpha = mathn(nt, "MULTIPLY", alpha, maprange(nt, nz2.outputs["Fac"], 0.35, 0.65, 0.3, 1.0))
        b = N(nt, "ShaderNodeBsdfPrincipled")
        b.inputs["Base Color"].default_value = {"oil": (0.012, 0.012, 0.015, 1), "tyre": (0.015, 0.015, 0.016, 1), "scuff": (0.1, 0.1, 0.1, 1)}[kind]
        b.inputs["Roughness"].default_value = {"oil": 0.06, "tyre": 0.55, "scuff": 0.7}[kind]
        tr = N(nt, "ShaderNodeBsdfTransparent"); mx = N(nt, "ShaderNodeMixShader")
        nt.links.new(alpha, mx.inputs[0]); nt.links.new(tr.outputs[0], mx.inputs[1]); nt.links.new(b.outputs[0], mx.inputs[2])
        o = N(nt, "ShaderNodeOutputMaterial"); nt.links.new(mx.outputs[0], o.inputs[0])
        m.surface_render_method = "DITHERED"
    bm = bmesh.new()
    v = [bm.verts.new((-0.5, -0.5, 0)), bm.verts.new((0.5, -0.5, 0)), bm.verts.new((0.5, 0.5, 0)), bm.verts.new((-0.5, 0.5, 0))]
    f = bm.faces.new(v); uvl = bm.loops.layers.uv.new("UVMap")
    for lp, uv in zip(f.loops, [(0, 0), (1, 0), (1, 1), (0, 1)]): lp[uvl].uv = uv
    ob = mesh_from_bm(name, bm, m); ob.location = (xy[0], xy[1], z); ob.scale = (sx, sy, 1.0); ob.rotation_euler[2] = rz
    ob.visible_shadow = False
    return ob

def build_props():
    red = pbr("CartRed", (0.55, 0.03, 0.025), 0.35, 0.1, coat=0.3)
    steelB = pbr("SteelBare", (0.55, 0.56, 0.58), 0.32, 1.0)
    dark = pbr("PlasticBlack", (0.015, 0.015, 0.017), 0.45, 0.0)
    rub = pbr("RubberProp", (0.02, 0.02, 0.02), 0.85, 0.0)
    blue = pbr("DrumBlue", (0.04, 0.12, 0.45), 0.4, 0.3)
    orange = pbr("DrumOrange", (0.85, 0.28, 0.02), 0.4, 0.3)
    wood = pbr("Pallet", (0.32, 0.2, 0.1), 0.8, 0.0)
    grey = pbr("GreyBox", (0.3, 0.32, 0.34), 0.5, 0.3)
    yel = pbr("PropYellow", (0.9, 0.62, 0.03), 0.4, 0.1)
    green = pbr("PropGreen", (0.05, 0.3, 0.1), 0.45, 0.1)
    # tool carts (several)
    def cart(name, x, y, rotz, col):
        bm = bmesh.new()
        bm_box(bm, (0, 0, 0.55), (1.0, 0.55, 0.8)); bm_box(bm, (0, 0, 1.0), (1.06, 0.6, 0.06))
        for k in range(4): bm_box(bm, (0, 0.28, 0.25 + k * 0.17), (0.9, 0.02, 0.13)) if False else None
        ob = mesh_from_bm(name, bm, col)
        bm = bmesh.new()
        for k in range(4): bm_box(bm, (0, -0.285, 0.26 + k * 0.17), (0.88, 0.015, 0.02)); bm_box(bm, (0, -0.292, 0.3 + k * 0.17), (0.3, 0.02, 0.025))
        for sx in (-0.42, 0.42):
            for sy in (-0.22, 0.22): bm_cyl(bm, (sx, sy, 0.1), 0.1, 0.06, 12, rot=(0, math.pi / 2, 0))
        bm_box(bm, (0.52, 0.0, 1.0), (0.04, 0.5, 0.35))
        mesh_from_bm(name + "_trim", bm, steelB).parent = ob
        bm = bmesh.new()                                                               # tools on top
        for k in range(5): bm_beam(bm, (-0.4 + k * 0.17, -0.15, 1.04), (-0.4 + k * 0.17, 0.12, 1.06), 0.03, 0.025)
        bm_box(bm, (0.2, 0.0, 1.1), (0.28, 0.2, 0.1))
        mesh_from_bm(name + "_tools", bm, yel).parent = ob
        ob.location = (x, y, 0); ob.rotation_euler = (0, 0, rotz)
        return ob
    cart("ToolCart1", -16.0, -36.0, 0.25, red); cart("ToolCart2", -9.3, -23.2, -0.6, red); cart("ToolCart3", 16.0, -12.0, 1.6, blue)
    # workbench + shelves along the back wall left
    bm = bmesh.new()
    bm_box(bm, (-12.0, HY0 + 0.8, 0.45), (5.0, 0.9, 0.9)); bm_box(bm, (-12.0, HY0 + 0.8, 0.93), (5.2, 1.0, 0.07))
    bm_box(bm, (-12.0, HY0 + 0.32, 1.9), (5.0, 0.04, 1.7))
    mesh_from_bm("Workbench", bm, grey)
    bm = bmesh.new()
    for i in range(5):
        for j in range(3): bm_box(bm, (11.0 + i * 1.7, HY0 + 0.45, 0.5 + j * 0.9), (1.5, 0.5, 0.06))
    for i in range(6):
        bm_beam(bm, (10.2 + i * 1.7, HY0 + 0.3, 0.0), (10.2 + i * 1.7, HY0 + 0.3, 3.0), 0.06)
    mesh_from_bm("Shelving", bm, yel)
    bm = bmesh.new(); random.seed(5)
    for i in range(5):
        for j in range(3):
            for k in range(2):
                if random.random() < 0.75: bm_box(bm, (10.6 + i * 1.7 + k * 0.6, HY0 + 0.45, 0.65 + j * 0.9), (0.5, 0.4, 0.3 + random.random() * 0.15))
    mesh_from_bm("ShelfBoxes", bm, wood)
    # drums
    bm = bmesh.new(); bm2 = bmesh.new()
    for k, (x, y) in enumerate([(17.5, -38.5), (16.6, -38.0), (17.4, -37.4), (17.7, -35.8), (-18.0, -8.0), (-17.2, -8.4), (-18.1, -7.2)]):
        (bm if k % 2 == 0 else bm2).__class__  # noqa
        b_ = bm if k < 4 else bm2
        bm_cyl(b_, (x, y, 0.45), 0.29, 0.9, 16)
        bm_cyl(b_, (x, y, 0.91), 0.27, 0.03, 16)
    mesh_from_bm("DrumsBlue", bm, blue, True); mesh_from_bm("DrumsOrange", bm2, orange, True)
    # crates and pallets
    bm = bmesh.new()
    for (x, y, s) in [(18.0, -30.0, 1.2), (18.0, -28.6, 1.0), (17.4, -29.4, 0.8), (-18.0, -42.0, 1.4), (-16.4, -42.2, 1.1), (-17.6, -40.8, 1.0)]:
        bm_box(bm, (x, y, s / 2 + 0.14), (s, s * 1.1, s)); bm_box(bm, (x, y, 0.07), (s + 0.2, s * 1.1 + 0.2, 0.14))
    mesh_from_bm("Crates", bm, wood)
    # tyre stack, gas bottles, extinguishers, cable reels
    bm = bmesh.new()
    for k in range(5): bm_cyl(bm, (18.4, -17.0, 0.16 + k * 0.32), 0.5, 0.3, 18)
    for k in range(3): bm_cyl(bm, (17.5, -18.8, 0.16 + k * 0.32), 0.45, 0.3, 18)
    mesh_from_bm("Tyres", bm, rub, True)
    bm = bmesh.new()
    for k in range(4): bm_cyl(bm, (-18.8 + k * 0.38, -30.0, 0.7), 0.15, 1.4, 12, r2=0.15); bm_sphere(bm, (-18.8 + k * 0.38, -30.0, 1.4), 0.15, seg=12)
    mesh_from_bm("GasBottles", bm, green, True)
    bm = bmesh.new()
    for y in (-8.0, -26.0, -41.0):
        bm_cyl(bm, (-HX + 0.4, y, 0.7), 0.1, 0.5, 12)
    mesh_from_bm("Extinguishers", bm, pbr("Extinguisher", (0.7, 0.02, 0.02), 0.3, 0.3), True)
    bm = bmesh.new()
    for (x, y) in [(-18.0, -14.0), (-18.0, -45.0 + 12)]:
        bm_cyl(bm, (x, y, 0.5), 0.55, 0.08, 20, rot=(0, math.pi / 2, 0)); bm_cyl(bm, (x, y + 0.3, 0.5), 0.55, 0.08, 20, rot=(0, math.pi / 2, 0)); bm_cyl(bm, (x, y + 0.15, 0.5), 0.3, 0.25, 14, rot=(0, math.pi / 2, 0))
    mesh_from_bm("CableReels", bm, orange)
    # ground power unit (GPU) cart next to the jet
    gpu = empty("GPU", (7.2, -23.0, 0), None); gpu.rotation_euler[2] = math.pi - 0.35
    bm = bmesh.new(); bm_box(bm, (0, 0, 0.85), (1.7, 0.9, 1.1)); bm_box(bm, (0, 0.0, 0.25), (1.8, 1.0, 0.3)); bm_beam(bm, (-0.8, 0.0, 1.0), (-1.6, 0.0, 0.85), 0.05)
    o = mesh_from_bm("GPU_body", bm, yel); o.parent = gpu
    bm = bmesh.new()
    for sx in (-0.65, 0.65):
        for sy in (-0.5, 0.5): bm_cyl(bm, (sx, sy, 0.22), 0.22, 0.12, 14, rot=(math.pi / 2, 0, 0))
    bm_box(bm, (0.0, -0.46, 1.1), (1.4, 0.04, 0.6))
    mesh_from_bm("GPU_wheels", bm, rub, True).parent = gpu
    bm = bmesh.new(); bm_box(bm, (0.5, -0.47, 1.1), (0.4, 0.02, 0.3)); mesh_from_bm("GPU_panel", bm, emissive("GPUPanel", (0.2, 1.0, 0.4), 4.0)).parent = gpu
    # tow tractor (simple, near the left wall)
    tr = empty("Tractor", (15.0, -36.0, 0), None); tr.rotation_euler[2] = 2.1
    bm = bmesh.new(); bm_box(bm, (0, 0, 0.55), (2.6, 1.3, 0.6)); bm_box(bm, (0.5, 0, 1.0), (1.1, 1.2, 0.5)); bm_box(bm, (-0.5, 0, 1.0), (0.9, 1.2, 0.12))
    for sx in (-0.9, 0.9): bm_beam(bm, (sx, -0.55, 1.0), (sx, -0.55, 1.8), 0.05); bm_beam(bm, (sx, 0.55, 1.0), (sx, 0.55, 1.8), 0.05)
    bm_box(bm, (0, 0, 1.82), (2.2, 1.3, 0.06))
    mesh_from_bm("Tractor_body", bm, orange).parent = tr
    bm = bmesh.new()
    for sx in (-0.9, 0.9):
        for sy in (-0.7, 0.7): bm_cyl(bm, (sx, sy, 0.38), 0.38, 0.28, 16, rot=(math.pi / 2, 0, 0))
    mesh_from_bm("Tractor_wheels", bm, rub, True).parent = tr
    # yellow ladder / stairs
    bm = bmesh.new()
    for sy in (-0.3, 0.3): bm_beam(bm, (14.0, -8.0 + sy, 0.0), (14.0, -8.0 + sy + 0.0, 0.0), 0.0)
    mesh_from_bm("noop", bm, steelB)
    st = empty("Stairs", (-12.0, -12.0, 0))
    bm = bmesh.new()
    for k in range(6): bm_box(bm, (0, k * 0.28, 0.2 + k * 0.22), (1.1, 0.32, 0.05))
    for sx in (-0.55, 0.55): bm_beam(bm, (sx, 0, 0.0), (sx, 1.7, 1.45), 0.05); bm_beam(bm, (sx, 0, 1.0), (sx, 1.7, 2.45), 0.04)
    bm_box(bm, (0, 1.9, 1.4), (1.2, 0.6, 0.05))
    mesh_from_bm("Stairs_mesh", bm, yel).parent = st; st.rotation_euler[2] = 0.7
    # floor wear: oil spills with reflections, rubber marks, scuffs (alpha-masked decals)
    for (x, y, sx, sy, k, rz) in [(-1.6, -21.5, 1.6, 1.2, "oil", 0.3), (2.6, -19.5, 1.0, 0.8, "oil", 1.1), (-6.0, -21.0, 2.0, 1.5, "oil", 2.0), (6.0, -30.0, 2.2, 1.6, "oil", 0.5),
                                  (-3.0, -33.0, 1.2, 1.0, "oil", 1.7), (0.0, -8.0, 1.4, 1.1, "oil", 0.2), (10.0, -22.0, 3.0, 2.0, "scuff", 0.4), (-12.0, -12.0, 3.5, 2.5, "scuff", 1.2),
                                  (0.66, -12.0, 0.45, 18.0, "tyre", 0.0), (-0.66, -12.0, 0.45, 18.0, "tyre", 0.0), (-3.0, -3.5, 5.0, 2.0, "tyre", 0.5), (4.0, -4.0, 4.0, 1.6, "tyre", -0.4),
                                  (0.0, -36.0, 9.0, 3.5, "scuff", 0.0), (-9.0, -40.0, 5.0, 3.0, "scuff", 0.7)]:
        decal(f"Decal_{k}", (x, y), sx, sy, k, rz)

# ------------------------------------------------------------------------------------------------ exterior
def fbm_field(shape, wls, amps, seed, ridged=0.0):
    rng = np.random.default_rng(seed); out = np.zeros(shape, np.float32)
    for wl, amp in zip(wls, amps):
        gh, gw = int(shape[0] / wl) + 3, int(shape[1] / wl) + 3
        g = rng.random((gh, gw)).astype(np.float32)
        yy = np.arange(shape[0], dtype=np.float32) / wl; xx = np.arange(shape[1], dtype=np.float32) / wl
        y0 = np.floor(yy).astype(int); x0 = np.floor(xx).astype(int)
        fy = (yy - y0)[:, None]; fx = (xx - x0)[None, :]
        fy = fy * fy * (3 - 2 * fy); fx = fx * fx * (3 - 2 * fx)
        a = g[y0][:, x0]; b = g[y0][:, x0 + 1]; c = g[y0 + 1][:, x0]; d = g[y0 + 1][:, x0 + 1]
        up = ((a * (1 - fx) + b * fx) * (1 - fy) + (c * (1 - fx) + d * fx) * fy) * 2 - 1
        if ridged > 0:
            r = 1 - np.abs(up); up = up * (1 - ridged) + (r * r * 2 - 1) * ridged
        out += up * amp
    return out

def build_exterior():
    apron_m = outdoor_concrete("ApronConcrete", (0.42, 0.40, 0.37), 8.0)
    one("Apron", lambda bm: bm_box(bm, (0, 55.0, -0.26), (150.0, 112.0, 0.5)), apron_m)
    one("ThresholdSlab", lambda bm: bm_box(bm, (0, 0.5, -0.25), (2 * HX + 0.6, 1.0, 0.5)), apron_m)
    # taxiway / runway
    asp = asphalt()
    one("Runway", lambda bm: bm_box(bm, (0, 1000.0, -0.3), (46.0, 1880.0, 0.5)), asp)
    yel = pbr("PaintYellow", (0.85, 0.6, 0.02), 0.5, 0.0); white = pbr("PaintWhite", (0.8, 0.8, 0.78), 0.5, 0.0)
    bm = bmesh.new()
    for y in np.arange(112.0, 1900.0, 36.0): bm_box(bm, (0, y, -0.035), (0.35, 18.0, 0.004))
    mesh_from_bm("RunwayDash", bm, white)
    # apron lead-in line from the door and a curve onto the runway
    bm = bmesh.new()
    bm_box(bm, (0, 56.0, 0.012), (0.2, 112.0, 0.004))
    mesh_from_bm("ApronLine", bm, yel)
    bm = bmesh.new()
    for sgn in (-1, 1):
        bm_box(bm, (sgn * 22.2, 1000.0, -0.035), (0.4, 1880.0, 0.004))
    mesh_from_bm("RunwayEdges", bm, white)
    # tie-down rings, a few cones, wheel chocks stack, hi-vis cones along the apron
    orange = pbr("ConeOrange", (0.95, 0.22, 0.02), 0.4, 0.0, emit=(1.0, 0.2, 0.0), es=0.2)
    bm = bmesh.new()
    for (x, y) in [(-12, 6), (12, 6), (-16, 20), (16, 20), (-20, 40), (20, 40), (-24, 64), (24, 64)]:
        bm_cyl(bm, (x, y, 0.3), 0.16, 0.6, 10, r2=0.025); bm_cyl(bm, (x, y, 0.02), 0.22, 0.04, 10)
    mesh_from_bm("Cones", bm, orange)
    bm = bmesh.new()
    for (x, y) in [(-13.0, 15.0), (14.5, 22.0), (-40.0, 30.0)]:
        bm_cyl(bm, (x, y, 3.0), 0.05, 6.0, 6); bm_box(bm, (x, y, 6.3), (0.9, 0.25, 0.4))
    mesh_from_bm("Lights", bm, pbr("PoleSteel", (0.2, 0.2, 0.22), 0.5, 0.8))
    # windsock
    # apron wear: tyre-mark sweeps from the door, stand number, hold lines, patches
    for (x, y, sx, sy, k, rz) in [(0.66, 20.0, 0.4, 40.0, "tyre", 0.0), (-0.66, 20.0, 0.4, 40.0, "tyre", 0.0), (0.0, 3.0, 5.0, 3.0, "tyre", 0.0), (-8.0, 14.0, 6.0, 4.0, "scuff", 0.3),
                                  (14.0, 30.0, 7.0, 4.0, "scuff", 1.0), (-16.0, 52.0, 8.0, 5.0, "scuff", 0.5), (6.0, 9.0, 2.0, 1.4, "oil", 0.4)]:
        decal(f"ApronDecal_{k}", (x, y), sx, sy, k, rz, z=0.012)
    bm = bmesh.new()
    for yy in (24.0, 70.0): bm_box(bm, (0, yy, 0.012), (26.0, 0.3, 0.004)); bm_box(bm, (0, yy + 0.6, 0.012), (26.0, 0.12, 0.004))
    mesh_from_bm("HoldLines", bm, pbr("PaintYellow", (0.85, 0.6, 0.02), 0.5, 0.0))
    cu = bpy.data.curves.new("StandNo", "FONT"); cu.body = "03"; cu.size = 4.0; cu.align_x = "CENTER"; cu.extrude = 0.003
    st_ = bpy.data.objects.new("StandNo", cu); link(st_); st_.location = (9.0, 14.0, 0.013); st_.rotation_euler = (0, 0, math.pi / 2); cu.materials.append(pbr("PaintWhite", (0.8, 0.8, 0.78), 0.5, 0.0))
    # layered mountains: foothills, mid range, far snowy range; atmospheric depth in the shader
    nx, ny = 420, 400
    x0, x1, y0, y1 = -16000.0, 16000.0, -300.0, 16000.0
    X, Y = np.meshgrid(np.linspace(x0, x1, nx), np.linspace(y0, y1, ny))
    ridg = fbm_field((ny, nx), [34, 16, 7, 3], [1.0, 0.5, 0.2, 0.08], 4, ridged=0.45)
    soft = fbm_field((ny, nx), [60, 22], [1.0, 0.5], 9, ridged=0.2)
    d = np.sqrt((X * 0.7) ** 2 + (Y - 300.0) ** 2)
    def sm(a_, b_): return np.clip((d - a_) / (b_ - a_), 0, 1) ** 1.2
    amp = 240.0 * sm(2600, 5200) + 950.0 * sm(6200, 9200) + 1900.0 * sm(10500, 14500)
    Zh = (ridg * 0.5 + 0.55) * amp + soft * 120.0 * sm(2000, 6000)
    Zh += fbm_field((ny, nx), [8, 3], [1.0, 0.4], 2) * 4.0 * np.clip(d / 800.0, 0, 1)
    Zh = np.maximum(Zh, 0.0)
    flat = np.clip((d - 1500.0) / 900.0, 0, 1)
    Zh = Zh * flat - 0.6 * (1 - flat)
    bm = bmesh.new()
    vs = [bm.verts.new((X[j, i], Y[j, i], Zh[j, i])) for j in range(ny) for i in range(nx)]
    for j in range(ny - 1):
        for i in range(nx - 1):
            bm.faces.new((vs[j * nx + i], vs[j * nx + i + 1], vs[(j + 1) * nx + i + 1], vs[(j + 1) * nx + i]))
    ob = mesh_from_bm("Terrain", bm, terrain_material(), True)
    ob.visible_shadow = False
    if "--noterrain" in argv: ob.hide_render = True
    # sun disc (camera-visible only) so bloom/flare has something to grab
    sd = sun_dir(); disc = bpy.data.objects.new("SunDisc", bpy.data.meshes.new("SunDisc")); link(disc)
    bm = bmesh.new(); bmesh.ops.create_uvsphere(bm, u_segments=24, v_segments=12, radius=1.0); bm.to_mesh(disc.data); bm.free()
    disc.location = sd * 6000.0; disc.scale = (6000.0 * math.tan(math.radians(0.9)),) * 3
    disc.data.materials.append(emissive("SunDiscMat", (1.0, 0.62, 0.30), 9000.0))
    disc.visible_shadow = False; disc.visible_diffuse = False; disc.visible_glossy = False; disc.visible_transmission = False; disc.visible_volume_scatter = False

def terrain_material():
    m = bpy.data.materials.new("Terrain"); nt = nodes_new(m)
    tc = N(nt, "ShaderNodeTexCoord"); sep = N(nt, "ShaderNodeSeparateXYZ"); nt.links.new(tc.outputs["Object"], sep.inputs[0])
    geo = N(nt, "ShaderNodeNewGeometry")
    def noise(scale, detail=6):
        n = N(nt, "ShaderNodeTexNoise", noise_dimensions="3D"); n.inputs["Scale"].default_value = scale; n.inputs["Detail"].default_value = detail
        nt.links.new(tc.outputs["Object"], n.inputs["Vector"]); return n.outputs["Fac"]
    nlo, nmid, nhi = noise(0.0012), noise(0.012), noise(0.09)
    nsep = N(nt, "ShaderNodeSeparateXYZ"); nt.links.new(geo.outputs["Normal"], nsep.inputs[0])
    flat = maprange(nt, nsep.outputs[2], 0.5, 0.82, 0.0, 1.0, True)
    height = sep.outputs[2]
    hn = mathn(nt, "ADD", height, mathn(nt, "MULTIPLY", mathn(nt, "SUBTRACT", nmid, 0.5), 420.0))
    snow = mathn(nt, "MULTIPLY", maprange(nt, hn, 950.0, 1250.0, 0.0, 1.0, True), maprange(nt, nsep.outputs[2], 0.35, 0.65, 0.35, 1.0, True))
    # strata: banded rock colour that follows the height
    band = mathn(nt, "ADD", mathn(nt, "MULTIPLY", mathn(nt, "SINE", mathn(nt, "MULTIPLY", hn, 0.11)), 0.5), 0.5)
    rock = N(nt, "ShaderNodeMix", data_type="RGBA"); rock.inputs[6].default_value = (0.20, 0.16, 0.13, 1); rock.inputs[7].default_value = (0.09, 0.085, 0.09, 1)
    nt.links.new(maprange(nt, mathn(nt, "ADD", mathn(nt, "MULTIPLY", band, 0.6), mathn(nt, "MULTIPLY", nhi, 0.5)), 0.2, 0.9), rock.inputs[0])
    scrub = N(nt, "ShaderNodeMix", data_type="RGBA"); scrub.inputs[6].default_value = (0.17, 0.15, 0.06, 1); scrub.inputs[7].default_value = (0.07, 0.11, 0.05, 1)
    nt.links.new(maprange(nt, nmid, 0.35, 0.65), scrub.inputs[0])
    veg = mathn(nt, "MULTIPLY", flat, maprange(nt, hn, 250.0, 750.0, 1.0, 0.0, True))
    m1 = N(nt, "ShaderNodeMix", data_type="RGBA"); nt.links.new(veg, m1.inputs[0]); nt.links.new(rock.outputs[2], m1.inputs[6]); nt.links.new(scrub.outputs[2], m1.inputs[7])
    m2 = N(nt, "ShaderNodeMix", data_type="RGBA"); m2.inputs[7].default_value = (0.82, 0.82, 0.88, 1); nt.links.new(snow, m2.inputs[0]); nt.links.new(m1.outputs[2], m2.inputs[6])
    b = N(nt, "ShaderNodeBsdfPrincipled"); nt.links.new(m2.outputs[2], b.inputs["Base Color"]); b.inputs["Roughness"].default_value = 0.88
    cam = N(nt, "ShaderNodeCameraData")
    dd = mathn(nt, "DIVIDE", cam.outputs["View Z Depth"], 7500.0)
    fog = mathn(nt, "SUBTRACT", 1.0, mathn(nt, "EXPONENT", mathn(nt, "MULTIPLY", dd, -1.0)))
    emi = N(nt, "ShaderNodeEmission"); emi.inputs[1].default_value = 1.0
    hz = N(nt, "ShaderNodeMix", data_type="RGBA"); hz.inputs[6].default_value = (0.78, 0.55, 0.45, 1); hz.inputs[7].default_value = (0.50, 0.55, 0.72, 1)
    nt.links.new(maprange(nt, cam.outputs["View Z Depth"], 1500.0, 14000.0, 0.0, 1.0), hz.inputs[0]); nt.links.new(hz.outputs[2], emi.inputs[0])
    mixs = N(nt, "ShaderNodeMixShader"); nt.links.new(mathn(nt, "MULTIPLY", fog, 0.95), mixs.inputs[0]); nt.links.new(b.outputs[0], mixs.inputs[1]); nt.links.new(emi.outputs[0], mixs.inputs[2])
    o = N(nt, "ShaderNodeOutputMaterial"); nt.links.new(mixs.outputs[0], o.inputs[0])
    return m

# ------------------------------------------------------------------------------------------------ world, sun, volumes
def build_world():
    w = bpy.data.worlds.new("World"); sc.world = w; w.use_nodes = True; nt = w.node_tree; nt.nodes.clear()
    sky = N(nt, "ShaderNodeTexSky", sky_type="MULTIPLE_SCATTERING")
    sky.sun_elevation = math.radians(SUN_EL); sky.sun_rotation = math.radians((180.0 - SUN_AZ) % 360.0)
    sky.sun_disc = False; sky.air_density = 1.4; sky.aerosol_density = 2.2; sky.ozone_density = 1.0; sky.altitude = 200.0
    bg = N(nt, "ShaderNodeBackground"); bg.inputs["Strength"].default_value = float(arg("--world", 0.07))      # low ambient fill: keep shadows deep
    nt.links.new(sky.outputs[0], bg.inputs[0])
    out = N(nt, "ShaderNodeOutputWorld"); nt.links.new(bg.outputs[0], out.inputs[0])
    ld = bpy.data.lights.new("Sun", "SUN"); ld.energy = float(arg("--sun", 5.0)); ld.color = (1.0, 0.56, 0.26); ld.angle = math.radians(float(arg("--sunangle", 5.0)))
    lo = link(bpy.data.objects.new("Sun", ld)); lo.rotation_euler = (-sun_dir()).to_track_quat("-Z", "Y").to_euler()

def volume_box(name, center, size, density, aniso=0.45, col=(1, 1, 1), height_falloff=None):
    bm = bmesh.new(); bmesh.ops.create_cube(bm, size=1.0)
    ob = mesh_from_bm(name, bm, None); ob.location = center; ob.scale = size
    ob.visible_shadow = False
    m = bpy.data.materials.new(name); nt = nodes_new(m)
    vs = N(nt, "ShaderNodeVolumeScatter"); vs.inputs["Color"].default_value = (*col, 1); vs.inputs["Anisotropy"].default_value = aniso
    if height_falloff:
        geo = N(nt, "ShaderNodeNewGeometry"); sp = N(nt, "ShaderNodeSeparateXYZ"); nt.links.new(geo.outputs["Position"], sp.inputs[0])
        d = mathn(nt, "MULTIPLY", mathn(nt, "EXPONENT", mathn(nt, "MULTIPLY", sp.outputs[2], -1.0 / height_falloff)) if False else maprange(nt, sp.outputs[2], 0.0, height_falloff, 1.0, 0.1), density)
        nt.links.new(d, vs.inputs["Density"])
    else:
        vs.inputs["Density"].default_value = density
    o = N(nt, "ShaderNodeOutputMaterial"); nt.links.new(vs.outputs[0], o.inputs["Volume"])
    ob.data.materials.append(m)
    return ob

# ------------------------------------------------------------------------------------------------ the aircraft
PAINT = {
    "MI_Drone_PaintGrey": ((0.30, 0.32, 0.35), 0.38, 0.0, None, 0, 0.3),
    "MI_Drone_PaintGreyWorn": ((0.24, 0.26, 0.29), 0.5, 0.0, None, 0, 0.1),
    "MI_Drone_ShellBlack": ((0.018, 0.018, 0.02), 0.35, 0.0, None, 0, 0.2),
    "MI_Drone_Seam": ((0.01, 0.01, 0.012), 0.8, 0.0, None, 0, 0),
    "MI_Drone_HiVisOrange": ((0.9, 0.13, 0.004), 0.42, 0.0, (1.0, 0.12, 0.0), 0.25, 0.2),
    "MI_Drone_AnoBlack": ((0.03, 0.03, 0.035), 0.3, 1.0, None, 0, 0),
    "MI_Drone_AnoGunmetal": ((0.16, 0.17, 0.19), 0.3, 1.0, None, 0, 0),
    "MI_Drone_Exhaust": ((0.05, 0.04, 0.04), 0.4, 1.0, (1.0, 0.45, 0.12), 3.0, 0),
    "MI_Drone_Soot": ((0.025, 0.023, 0.022), 0.7, 0.0, None, 0, 0),
    "MI_Drone_SootLight": ((0.07, 0.065, 0.06), 0.7, 0.0, None, 0, 0),
    "MI_Drone_TapeBlack": ((0.01, 0.01, 0.01), 0.6, 0.0, None, 0, 0),
    "MI_Steel_Dark": ((0.11, 0.11, 0.12), 0.35, 1.0, None, 0, 0),
    "MI_Steel_Bare": ((0.62, 0.63, 0.65), 0.3, 1.0, None, 0, 0),
    "MI_Plastic_White": ((0.62, 0.63, 0.65), 0.38, 0.0, None, 0, 0.35),
    "MI_Rubber": ((0.02, 0.02, 0.02), 0.85, 0.0, None, 0, 0),
    "MI_Glass_Dark": ((0.01, 0.014, 0.02), 0.05, 0.0, None, 0, 1.0),
    "MI_LED_Red": ((1, 0.02, 0.01), 0.3, 0.0, (1, 0.03, 0.01), 40.0, 0),
    "MI_LED_Green": ((0.02, 1, 0.1), 0.3, 0.0, (0.05, 1, 0.1), 40.0, 0),
    "MI_LED_White": ((1, 1, 1), 0.3, 0.0, (1, 1, 1), 60.0, 0),
}
def import_glb(path):
    before = set(bpy.data.objects)
    bpy.ops.import_scene.gltf(filepath=path)
    new = [o for o in bpy.data.objects if o not in before]
    meshes = [o for o in new if o.type == "MESH"]
    for o in new:
        if o.type != "MESH": bpy.data.objects.remove(o)
    return meshes[0]

def assign_materials(ob):
    for slot in ob.material_slots:
        n = slot.material.name.split(".")[0] if slot.material else ""
        if n in PAINT:
            c, r, mtl, em, es, coat = PAINT[n]
            slot.material = pbr("HA_" + n, c, r, mtl, em, es, coat=coat)
        else:
            print("UNMAPPED MATERIAL", n)

# ------------------------------------------------------------------------------------------------ the aircraft
WHEELS = {"WL": ((-1.25, 0.66, -1.04), 0.25), "WR": ((-1.25, -0.66, -1.04), 0.25), "WN": ((1.425, 0.0, -1.09), 0.19)}
NOSE_PIVOT = Vector((1.425, 0.0, -0.32))

def split_gear(ob, root):
    """Split the one-piece gear mesh into wheels (spinning), a nose strut (steering) and the rest (fixed)."""
    bm = bmesh.new(); bm.from_mesh(ob.data); bm.verts.ensure_lookup_table()
    comps, seen = [], set()
    for v in bm.verts:
        if v.index in seen: continue
        st, comp = [v], []; seen.add(v.index)
        while st:
            x = st.pop(); comp.append(x.index)
            for e in x.link_edges:
                o = e.other_vert(x)
                if o.index not in seen: seen.add(o.index); st.append(o)
        comps.append(comp)
    groups = {"WL": set(), "WR": set(), "WN": set(), "NS": set(), "REST": set()}
    for comp in comps:
        co = [bm.verts[i].co for i in comp]
        mn = Vector((min(c.x for c in co), min(c.y for c in co), min(c.z for c in co))); mx = Vector((max(c.x for c in co), max(c.y for c in co), max(c.z for c in co)))
        cen = (mn + mx) / 2; g = "REST"
        for k, (wc, r) in WHEELS.items():
            if math.hypot(cen.x - wc[0], cen.z - wc[2]) < 0.06 and abs(cen.y - wc[1]) < 0.2 and (mx.x - mn.x) <= 2 * r + 0.03 and (mx.z - mn.z) <= 2 * r + 0.03 and mn.z > wc[2] - r - 0.02 and mx.z < wc[2] + r + 0.02:
                g = k; break
        if g == "REST" and cen.x > 1.0 and abs(cen.y) < 0.2: g = "NS"
        if "--measure" in argv and g in WHEELS: print("WHEELCOMP", g, "n", len(comp), "size", tuple(round(c, 3) for c in (mx - mn)), "cen", tuple(round(c, 3) for c in cen), "dy_from_axle", round(cen.y - WHEELS[g][0][1], 3))
        groups[g].update(comp)
    mats = [s.material for s in ob.material_slots]
    out = {}
    for g, idx in groups.items():
        if not idx: continue
        b2 = bm.copy(); b2.verts.ensure_lookup_table()
        bmesh.ops.delete(b2, geom=[v for v in b2.verts if v.index not in idx], context="VERTS")
        org = Vector((0, 0, 0))
        if g in WHEELS: org = Vector(WHEELS[g][0])
        elif g == "NS": org = NOSE_PIVOT
        for v in b2.verts: v.co -= org
        me = bpy.data.meshes.new("Gear_" + g); b2.to_mesh(me); b2.free()
        for m in mats: me.materials.append(m)
        for p in me.polygons: p.use_smooth = True
        o = bpy.data.objects.new("Gear_" + g, me); link(o); o.parent = root; o.location = org
        out[g] = o
    for k in ("WL", "WR"): pass
    if "WN" in out and "NS" in out:
        out["WN"].parent = out["NS"]; out["WN"].location = Vector(WHEELS["WN"][0]) - NOSE_PIVOT
    bm.free(); bpy.data.objects.remove(ob)
    return out

# ------------------------------------------------------------------------------------------------ engine (NO exhaust flame: petals, turbine, pilot flame, heat distortion in post)
XN = -4.93                                                                     # exit plane of the fuselage tail (model frame)
AXZ = -0.045                                                                   # nozzle axis height (body-local)
NPET = 16
NOZ_K = 0.73                                                                   # whole nozzle assembly scaled to the model's real engine bay (rear skin radius ~0.26-0.28 m, see --measure)
PET_L = 0.24                                                                   # petal length (compact convergent-divergent nozzle)
PET_W0 = 0.105                                                                 # base petal width (scaled per pose)
HINGE_X = XN - 0.06                                                            # rear edge of the nozzle ring
RING_R = (0.345, 0.318)                                                        # hinge radius of the outer (master) / inner (slave) layer
def petal_width(phi, ring):
    hr = RING_R[ring]; return 0.91 * 2 * math.tan(math.pi / NPET) * min(hr, hr + PET_L * math.sin(phi))
def spool(t): return sstep(5.9, 8.4, t) ** 1.3                                 # turbine speed 0..1
def ignite(t): return sstep(6.9, 7.6, t)                                       # pilot flame lights
def kick(t):                                                                   # afterburner kick: fast open, decays to a warm run state
    return sstep(8.35, 8.75, t) * (1.0 - 0.62 * sstep(8.95, 10.6, t))
def run_state(t): return sstep(8.35, 8.75, t)                                  # engine is lit from here on
def petal_phi(t):                                                              # petal tilt: +out (flared) / -in (constricted)
    base = lerp(0.0, -0.14, sstep(6.0, 8.2, t))                              # closed (flush with the housing) at rest, constricts for the start
    kp = sstep(8.35, 8.75, t) * (1.0 - 0.45 * sstep(9.2, 10.8, t))
    return lerp(base, 0.42, kp)
def heat_amt(t): return clampf(0.30 * sstep(6.9, 8.3, t) + 0.70 * kick(t) + 0.25 * run_state(t), 0.0, 1.0)

def exhaust_materials():
    X = {}
    # petals: dark titanium whose trailing edge heats up; local x runs 0 (hinge) .. -0.4 (tip)
    m = bpy.data.materials.new("NozzlePetal"); nt = nodes_new(m)
    tc = N(nt, "ShaderNodeTexCoord"); sp = N(nt, "ShaderNodeSeparateXYZ"); nt.links.new(tc.outputs["Object"], sp.inputs[0])
    heat = N(nt, "ShaderNodeValue"); heat.name = "Heat"; heat.outputs[0].default_value = 0.0
    ramp = N(nt, "ShaderNodeValToRGB")
    ramp.color_ramp.elements[0].color = (0.10, 0.10, 0.11, 1); ramp.color_ramp.elements[1].color = (0.17, 0.15, 0.15, 1)
    nt.links.new(maprange(nt, sp.outputs[0], -0.03, -PET_L, 0.0, 1.0), ramp.inputs[0])
    ao = N(nt, "ShaderNodeAmbientOcclusion"); ao.inputs["Distance"].default_value = 0.06; geo = N(nt, "ShaderNodeNewGeometry")
    wear = N(nt, "ShaderNodeValToRGB"); wear.color_ramp.elements[0].position = 0.48; wear.color_ramp.elements[1].position = 0.56; nt.links.new(geo.outputs["Pointiness"], wear.inputs[0])       # edge wear (strongest in Cycles; EEVEE returns a flat 0.5)
    nzp = N(nt, "ShaderNodeTexNoise"); nzp.inputs["Scale"].default_value = 40.0; nt.links.new(tc.outputs["Object"], nzp.inputs["Vector"])
    mixw = N(nt, "ShaderNodeMix"); mixw.data_type = "RGBA"; mixw.inputs[7].default_value = (0.42, 0.42, 0.45, 1); nt.links.new(wear.outputs[0], mixw.inputs[0]); nt.links.new(ramp.outputs[0], mixw.inputs[6])
    mixa = N(nt, "ShaderNodeMix"); mixa.data_type = "RGBA"; mixa.blend_type = "MULTIPLY"; mixa.inputs[0].default_value = 1.0; nt.links.new(mixw.outputs[2], mixa.inputs[6]); nt.links.new(ao.outputs["Color"], mixa.inputs[7])
    b = N(nt, "ShaderNodeBsdfPrincipled"); nt.links.new(mixa.outputs[2], b.inputs["Base Color"]); b.inputs["Metallic"].default_value = 0.95
    nt.links.new(maprange(nt, nzp.outputs["Fac"], 0.35, 0.7, 0.42, 0.6), b.inputs["Roughness"])
    em = N(nt, "ShaderNodeEmission"); em.inputs[0].default_value = (1.0, 0.36, 0.08, 1)
    nt.links.new(mathn(nt, "MULTIPLY", heat.outputs[0], maprange(nt, sp.outputs[0], -0.09, -PET_L, 0.0, 1.0)), em.inputs[1])
    ad = N(nt, "ShaderNodeAddShader"); nt.links.new(b.outputs[0], ad.inputs[0]); nt.links.new(em.outputs[0], ad.inputs[1])
    o = N(nt, "ShaderNodeOutputMaterial"); nt.links.new(ad.outputs[0], o.inputs[0]); X["petal"] = m
    # inner liner: ceramic tiles alternating with titanium panels, faintly emissive when lit
    m = bpy.data.materials.new("NozzleLiner"); nt = nodes_new(m)
    tc = N(nt, "ShaderNodeTexCoord"); sp = N(nt, "ShaderNodeSeparateXYZ"); nt.links.new(tc.outputs["Object"], sp.inputs[0])
    ang = mathn(nt, "MULTIPLY", mathn(nt, "ARCTAN2", sp.outputs[1], sp.outputs[2]), 24.0 / (2 * math.pi))
    ax = mathn(nt, "MULTIPLY", sp.outputs[0], 14.0)
    cx = N(nt, "ShaderNodeCombineXYZ"); nt.links.new(ang, cx.inputs[0]); nt.links.new(ax, cx.inputs[1])
    br = N(nt, "ShaderNodeTexBrick"); br.inputs["Scale"].default_value = 1.0; br.inputs["Mortar Size"].default_value = 0.025; br.inputs["Mortar Smooth"].default_value = 0.1
    br.inputs["Brick Width"].default_value = 1.0; br.inputs["Row Height"].default_value = 0.55; br.offset = 0.5
    br.inputs["Color1"].default_value = (0.22, 0.15, 0.09, 1); br.inputs["Color2"].default_value = (0.09, 0.095, 0.11, 1); br.inputs["Mortar"].default_value = (0.02, 0.02, 0.022, 1)
    nt.links.new(cx.outputs[0], br.inputs["Vector"])
    nz = N(nt, "ShaderNodeTexNoise"); nz.inputs["Scale"].default_value = 18.0; nt.links.new(tc.outputs["Object"], nz.inputs["Vector"])
    dirt = N(nt, "ShaderNodeMix"); dirt.data_type = "RGBA"; dirt.inputs[7].default_value = (0.03, 0.025, 0.02, 1); nt.links.new(maprange(nt, nz.outputs["Fac"], 0.45, 0.8, 0.0, 0.7), dirt.inputs[0]); nt.links.new(br.outputs["Color"], dirt.inputs[6])
    b = N(nt, "ShaderNodeBsdfPrincipled"); nt.links.new(dirt.outputs[2], b.inputs["Base Color"]); b.inputs["Roughness"].default_value = 0.6
    b.inputs["Metallic"].default_value = 0.2
    gl = N(nt, "ShaderNodeValue"); gl.name = "Glow"; gl.outputs[0].default_value = 0.0
    nz2 = N(nt, "ShaderNodeTexNoise", noise_dimensions="4D"); nz2.inputs["Scale"].default_value = 4.0; nt.links.new(tc.outputs["Object"], nz2.inputs["Vector"])
    dr2 = nz2.inputs["W"].driver_add("default_value"); dr2.driver.type = "SCRIPTED"; dr2.driver.expression = "frame * 0.4"
    cr2 = N(nt, "ShaderNodeValToRGB"); cr2.color_ramp.elements[0].color = (0.05, 0.2, 1.0, 1); cr2.color_ramp.elements[1].color = (1.0, 0.3, 0.03, 1); cr2.color_ramp.elements[0].position = 0.4; cr2.color_ramp.elements[1].position = 0.6
    nt.links.new(nz2.outputs["Fac"], cr2.inputs[0])
    em = N(nt, "ShaderNodeEmission"); nt.links.new(cr2.outputs[0], em.inputs[0])
    nt.links.new(mathn(nt, "MULTIPLY", gl.outputs[0], maprange(nt, sp.outputs[0], XN - 0.34, XN - 0.02, 0.15, 1.0)), em.inputs[1])
    ad = N(nt, "ShaderNodeAddShader"); nt.links.new(b.outputs[0], ad.inputs[0]); nt.links.new(em.outputs[0], ad.inputs[1])
    o = N(nt, "ShaderNodeOutputMaterial"); nt.links.new(ad.outputs[0], o.inputs[0]); X["liner"] = m
    # pilot flame (blue + orange tongues), strength keyed
    def flame_mat(name, strength_mult):
        fm = bpy.data.materials.new(name); nt = nodes_new(fm)
        tc = N(nt, "ShaderNodeTexCoord"); nz = N(nt, "ShaderNodeTexNoise", noise_dimensions="4D"); nz.inputs["Scale"].default_value = 9.0; nz.inputs["Detail"].default_value = 2.0
        nt.links.new(tc.outputs["Object"], nz.inputs["Vector"])
        dr = nz.inputs["W"].driver_add("default_value"); dr.driver.type = "SCRIPTED"; dr.driver.expression = "frame * 0.55"
        ig = N(nt, "ShaderNodeValue"); ig.name = "Ignite"; ig.outputs[0].default_value = 0.0
        cr = N(nt, "ShaderNodeValToRGB"); cr.color_ramp.elements[0].color = (0.02, 0.12, 1.0, 1); cr.color_ramp.elements[1].color = (1.0, 0.22, 0.01, 1); cr.color_ramp.elements[0].position = 0.42; cr.color_ramp.elements[1].position = 0.58
        nt.links.new(nz.outputs["Fac"], cr.inputs[0])
        em = N(nt, "ShaderNodeEmission"); nt.links.new(cr.outputs[0], em.inputs[0])
        nt.links.new(mathn(nt, "MULTIPLY", mathn(nt, "MULTIPLY", ig.outputs[0], maprange(nt, nz.outputs["Fac"], 0.25, 0.75, 0.5, 1.8)), strength_mult), em.inputs[1])
        o = N(nt, "ShaderNodeOutputMaterial"); nt.links.new(em.outputs[0], o.inputs[0]); return fm
    X["flame"] = flame_mat("PilotFlame", 9.0); X["flame_disc"] = flame_mat("PilotFlameDisc", 4.0)
    dm = bpy.data.materials.new("ShockDiamond"); nt = nodes_new(dm); dg = N(nt, "ShaderNodeValue"); dg.name = "Glow"; dg.outputs[0].default_value = 0.0
    em = N(nt, "ShaderNodeEmission"); em.inputs[0].default_value = (0.55, 0.75, 1.0, 1); nt.links.new(dg.outputs[0], em.inputs[1]); trd = N(nt, "ShaderNodeBsdfTransparent"); mxd = N(nt, "ShaderNodeMixShader")
    lwd = N(nt, "ShaderNodeLayerWeight"); lwd.inputs["Blend"].default_value = 0.5
    nt.links.new(mathn(nt, "MULTIPLY", mathn(nt, "MULTIPLY", dg.outputs[0], 0.05, True), mathn(nt, "POWER", lwd.outputs["Facing"], 0.35)), mxd.inputs[0]); nt.links.new(trd.outputs[0], mxd.inputs[1]); nt.links.new(em.outputs[0], mxd.inputs[2])
    o = N(nt, "ShaderNodeOutputMaterial"); nt.links.new(mxd.outputs[0], o.inputs[0]); dm.surface_render_method = "BLENDED"; X["diamond"] = dm
    # turbine: dark nickel blades + a translucent disc that fades in as the blades blur
    X["blade"] = pbr("TurbineBlade", (0.32, 0.33, 0.36), 0.3, 1.0)
    bm_ = bpy.data.materials.new("TurbineBlur"); nt = nodes_new(bm_)
    tcb = N(nt, "ShaderNodeTexCoord"); spb = N(nt, "ShaderNodeSeparateXYZ"); nt.links.new(tcb.outputs["Object"], spb.inputs[0])
    rad = mathn(nt, "POWER", mathn(nt, "ADD", mathn(nt, "POWER", spb.outputs[1], 2.0), mathn(nt, "POWER", spb.outputs[2], 2.0)), 0.5)
    bl = N(nt, "ShaderNodeValue"); bl.name = "Blur"; bl.outputs[0].default_value = 0.0
    tr = N(nt, "ShaderNodeBsdfTransparent"); dk = N(nt, "ShaderNodeBsdfPrincipled"); dk.inputs["Base Color"].default_value = (0.03, 0.03, 0.035, 1); dk.inputs["Metallic"].default_value = 0.9; dk.inputs["Roughness"].default_value = 0.4
    mx = N(nt, "ShaderNodeMixShader")
    nt.links.new(mathn(nt, "MULTIPLY", bl.outputs[0], maprange(nt, rad, 0.2, 0.06, 0.1, 0.5)), mx.inputs[0]); nt.links.new(tr.outputs[0], mx.inputs[1]); nt.links.new(dk.outputs[0], mx.inputs[2])
    o = N(nt, "ShaderNodeOutputMaterial"); nt.links.new(mx.outputs[0], o.inputs[0]); bm_.surface_render_method = "BLENDED"; X["blur"] = bm_
    return X

def build_exhaust(body):
    X = exhaust_materials()
    steel = pbr("NozzleSteel", (0.12, 0.12, 0.13), 0.35, 1.0)
    bm = bmesh.new()                                                                                       # housing ring: an open tube, so you can see into the nozzle
    bmesh.ops.create_cone(bm, cap_ends=False, segments=32, radius1=0.355, radius2=0.355, depth=0.22, matrix=Matrix.Translation((XN + 0.1, 0, AXZ)) @ Euler((0, math.pi / 2, 0)).to_matrix().to_4x4())
    bmesh.ops.create_cone(bm, cap_ends=False, segments=32, radius1=0.372, radius2=0.372, depth=0.03, matrix=Matrix.Translation((XN + 0.02, 0, AXZ)) @ Euler((0, math.pi / 2, 0)).to_matrix().to_4x4())
    mesh_from_bm("NozzleHousing", bm, steel, True).parent = body
    bm = bmesh.new()                                                                                       # liner tube behind the turbine
    bmesh.ops.create_cone(bm, cap_ends=False, segments=48, radius1=0.255, radius2=0.255, depth=0.36, matrix=Matrix.Translation((XN - 0.18, 0, AXZ)) @ Euler((0, math.pi / 2, 0)).to_matrix().to_4x4())
    mesh_from_bm("NozzleLiner", bm, X["liner"], True).parent = body
    # nozzle ring: the rear flange the petals hinge from (outer rim + a smaller inner lip), plus 32 hinge lugs that bridge ring and petal roots
    bm = bmesh.new()
    bmesh.ops.create_cone(bm, cap_ends=False, segments=48, radius1=0.337, radius2=0.337, depth=0.075, matrix=Matrix.Translation((XN - 0.0225, 0, AXZ)) @ Euler((0, math.pi / 2, 0)).to_matrix().to_4x4())
    mesh_from_bm("NozzleRing", bm, steel, True).parent = body
    bm = bmesh.new()
    bmesh.ops.create_cone(bm, cap_ends=False, segments=48, radius1=0.310, radius2=0.310, depth=0.07, matrix=Matrix.Translation((XN - 0.025, 0, AXZ)) @ Euler((0, math.pi / 2, 0)).to_matrix().to_4x4())
    mesh_from_bm("NozzleRingIn", bm, steel, True).parent = body
    for ring_ in (0, 1):
        bm = bmesh.new()
        for k in range(NPET):
            a_ = 2 * math.pi * (k + 0.5 * ring_) / NPET
            bm_cmat(bm, Matrix.Translation((0, 0, AXZ)) @ Matrix.Rotation(a_, 4, "X") @ Matrix.Translation((HINGE_X + 0.012, 0, RING_R[ring_] - 0.002)) @ Matrix.Diagonal((0.046, 0.032, 0.030, 1)))
        lg = mesh_from_bm(f"NozzleLugs{ring_}", bm, steel, True); lg.parent = body
        md_ = lg.modifiers.new("bev", "BEVEL"); md_.width = 0.003; md_.segments = 2; md_.limit_method = "ANGLE"
    # petals: two interleaved layers of 16 "turkey feathers" (outer master + inner slave), each a hinged object. The layers sit on different hinge radii
    # and every petal is as wide as its local circumference allows, so neighbours never interpenetrate in any pose (verified by check_petals()).
    petals = []
    bmp = bmesh.new(); bm_box(bmp, (-PET_L / 2, 0, 0), (PET_L, PET_W0, 0.012))
    pm = bpy.data.meshes.new("PetalMesh"); bmp.to_mesh(pm); bmp.free(); pm.materials.append(X["petal"])
    for p_ in pm.polygons: p_.use_smooth = True
    rj = random.Random(5)
    for ring in (0, 1):
        for k in range(NPET):
            a = 2 * math.pi * (k + 0.5 * ring) / NPET
            ob = bpy.data.objects.new(f"Petal_{ring}_{k}", pm); link(ob); ob.parent = body
            ob.location = Matrix.Rotation(a, 3, "X") @ Vector((HINGE_X, 0, RING_R[ring])) + Vector((0, 0, AXZ))
            md = ob.modifiers.new("bev", "BEVEL"); md.width = 0.0025; md.segments = 3; md.limit_method = "ANGLE"
            petals.append((ob, a, ring, rj.uniform(-0.004, 0.004)))                          # tiny per-petal yaw jitter (hand-built, not perfect)
    # turbine: 28 pitched blades on a hub (spins about the nozzle axis), tail cone, pilot flame ring, flame disc, blur disc
    bm = bmesh.new()
    for k in range(28):
        bm_cmat(bm, Matrix.Rotation(2 * math.pi * k / 28, 4, "X") @ Matrix.Translation((0, 0, 0.14)) @ Matrix.Rotation(0.65, 4, "Z") @ Matrix.Diagonal((0.05, 0.011, 0.15, 1)))
    bm_cyl(bm, (0, 0, 0), 0.075, 0.07, 20, rot=(0, math.pi / 2, 0))
    tur = mesh_from_bm("Turbine", bm, X["blade"], True); tur.parent = body; tur.location = (XN - 0.05, 0, AXZ)
    bm = bmesh.new(); bmesh.ops.create_cone(bm, cap_ends=True, segments=20, radius1=0.075, radius2=0.012, depth=0.22, matrix=Matrix.Translation((XN - 0.16, 0, AXZ)) @ Euler((0, math.pi / 2, 0)).to_matrix().to_4x4())
    mesh_from_bm("TailCone", bm, pbr("TailConeTi", (0.35, 0.36, 0.40), 0.25, 1.0), True).parent = body
    bm = bmesh.new()
    for k in range(40):                                                         # flame holder: 40 small tongues of flame leaning in toward the axis
        aa = 2 * math.pi * k / 40; rad = Vector((0.0, math.cos(aa), math.sin(aa)))
        base = Vector((XN - 0.17, 0, AXZ)) + rad * 0.215; dirv = (-rad * 0.8 + Vector((-0.6, 0, 0))).normalized()
        M = Matrix.Translation(base + dirv * 0.045) @ Vector((0, 0, 1)).rotation_difference(dirv).to_matrix().to_4x4()
        bmesh.ops.create_cone(bm, cap_ends=True, segments=6, radius1=0.016, radius2=0.002, depth=0.09, matrix=M)
    ring_ob = mesh_from_bm("PilotFlameRing", bm, X["flame"], True); ring_ob.parent = body; ring_ob.visible_shadow = False
    bm = bmesh.new(); bm_cyl(bm, (XN - 0.03, 0, AXZ), 0.24, 0.01, 36, rot=(0, math.pi / 2, 0))
    disc = mesh_from_bm("PilotFlameDisc", bm, X["flame_disc"], True); disc.parent = body; disc.visible_shadow = False
    bm = bmesh.new(); bm_cyl(bm, (XN - 0.115, 0, AXZ), 0.25, 0.004, 36, rot=(0, math.pi / 2, 0))
    blur = mesh_from_bm("TurbineBlurDisc", bm, X["blur"], True); blur.parent = body; blur.visible_shadow = False
    bm = bmesh.new()
    for xx, rr_, ll in ((XN - 0.36, 0.035, 0.07), (XN - 0.45, 0.027, 0.06)):
        bm_sphere(bm, (xx, 0, AXZ), 1.0, (ll, rr_, rr_), 10)
    dia = mesh_from_bm("ShockDiamonds", bm, X["diamond"], True); dia.parent = body; dia.visible_shadow = False
    lights = {}
    for nm, col, x_ in (("PilotBlue", (0.15, 0.35, 1.0), XN - 0.04), ("PilotOrange", (1.0, 0.42, 0.1), XN - 0.12)):
        ld = bpy.data.lights.new(nm, "POINT"); ld.energy = 0; ld.color = col; ld.shadow_soft_size = 0.04
        lo = link(bpy.data.objects.new(nm, ld)); lo.parent = body; lo.location = (x_, 0, AXZ); lights[nm] = ld
    ld = bpy.data.lights.new("EngineSpill", "POINT"); ld.energy = 0; ld.color = (1.0, 0.55, 0.25); ld.shadow_soft_size = 0.3
    lo = link(bpy.data.objects.new("EngineSpill", ld)); lo.parent = body; lo.location = (XN - 1.0, 0, 0.0); lights["EngineSpill"] = ld
    return {"X": X, "petals": petals, "turbine": tur, "lights": lights}

def build_jet():
    root = empty("HALCYON", (0, JET_Y0, 1.27)); root.rotation_euler = (0, 0, math.pi / 2)
    body = import_glb(os.path.join(AC, "glb", "SM_Drone_FlightJet.glb")); assign_materials(body)
    for c in list(body.users_collection):
        if c is not COLL: c.objects.unlink(body)
    if body.name not in COLL.objects: COLL.objects.link(body)
    body.parent = root; body.matrix_parent_inverse = Matrix.Identity(4); body.name = "HALCYON_Body"
    for p in body.data.polygons: p.use_smooth = True
    gear = import_glb(os.path.join(AC, "glb", "SM_Drone_FlightJet_Gear.glb")); assign_materials(gear)
    for c in list(gear.users_collection):
        if c is not COLL: c.objects.unlink(gear)
    if gear.name not in COLL.objects: COLL.objects.link(gear)
    gear.parent = root; gear.matrix_parent_inverse = Matrix.Identity(4)
    parts = split_gear(gear, root)
    _before = set(bpy.data.objects)
    EXH = build_exhaust(body)
    asm = empty("NozzleAssembly", (XN, 0, AXZ), body); asm.scale = (NOZ_K, NOZ_K, NOZ_K)            # everything nozzle-related shrinks about the exit-plane centre
    for o_ in set(bpy.data.objects) - _before:
        if o_ is asm: continue
        o_.parent = asm; o_.matrix_parent_inverse = Matrix.Translation((-XN, 0, -AXZ))
    return root, body, parts, EXH

def check_petals(EX):
    """Interpenetration test (BVH overlap) between every petal and its neighbours / the housing, liner, turbine, tail cone and fuselage, in 4 poses from constricted to full flare."""
    from mathutils.bvhtree import BVHTree
    pets = EX["petals"]; names = ("NozzleHousing", "NozzleRing", "NozzleRingIn", "NozzleLiner", "Turbine", "TailCone", "HALCYON_Body"); report = {}
    for phi in (-0.18, -0.09, 0.0, 0.1, 0.2, 0.35, 0.5):
        for ob, a, ring, jit in pets:
            ob.rotation_euler = (Matrix.Rotation(a, 3, "X") @ Matrix.Rotation(phi, 3, "Y") @ Matrix.Rotation(jit, 3, "Z")).to_euler(); ob.scale = (1.0, petal_width(phi, ring) / PET_W0, 1.0)
        bpy.context.view_layer.update(); dg = bpy.context.evaluated_depsgraph_get()
        def bvh(o):
            ev = o.evaluated_get(dg); me = ev.to_mesh(); mw = o.matrix_world
            t = BVHTree.FromPolygons([mw @ v.co for v in me.vertices], [tuple(q.vertices) for q in me.polygons]); ev.to_mesh_clear(); return t
        pb = [bvh(o) for o, *_ in pets]; hits_pp = 0; hits_o = {n: 0 for n in names}
        for i in range(len(pb)):
            for j in range(i + 1, len(pb)):
                if pb[i].overlap(pb[j]): hits_pp += 1
        for n in names:
            tb = bvh(bpy.data.objects[n])
            for t_ in pb:
                if t_.overlap(tb): hits_o[n] += 1
        report[phi] = (hits_pp, hits_o)
        # hinge check: every petal root must sit on its ring (position) and stay joined to its lug (BVH overlap) in every pose
        lugs = [bvh(bpy.data.objects[f"NozzleLugs{r}"]) for r in (0, 1)]
        lug_miss = sum(1 for (o, a, r, j), t_ in zip(pets, pb) if not t_.overlap(lugs[r]))
        print("PETAL_CHECK phi", phi, "petal-petal", hits_pp, "vs others", hits_o, "petals NOT joined to their hinge lug:", lug_miss)
    bodyo = bpy.data.objects["HALCYON_Body"]; bi = bodyo.matrix_world.inverted(); worst = 0.0
    for ob, a, ring, jit in pets:
        h = bi @ ob.matrix_world.translation; rad = math.hypot(h.y, h.z - AXZ)
        worst = max(worst, abs(rad - RING_R[ring] * NOZ_K), abs(h.x - (XN + (HINGE_X - XN) * NOZ_K)))
    print("HINGE_POINTS max deviation from ring radius / ring rear plane (m):", round(worst, 6))
    print("NOZZLE_FIT housing r %.3f  flange r %.3f  hinge r %.3f/%.3f  petal L %.3f  vs rear skin r 0.26-0.28 (measured)" % (0.355 * NOZ_K, 0.372 * NOZ_K, RING_R[0] * NOZ_K, RING_R[1] * NOZ_K, PET_L * NOZ_K))
    return report

SHIMMER = {}                                      # frame -> heat amount, exported for the screen-space distortion post
def animate_jet(root, body, parts, EX):
    random.seed(3)
    WR = {k: v[1] for k, v in WHEELS.items()}
    X, petals, tur, L = EX["X"], EX["petals"], EX["turbine"], EX["lights"]
    spin = 0.0; prev = None
    prev_eul = {}
    for f in range(F0, F1 + 1, 2):
        t = (f - 1) / FPS - TS
        jy = jy_c(t); dist = jy - JET_Y0
        root.location = (0, jy, 1.27); root.keyframe_insert("location", frame=f)
        for k, o in parts.items():
            if k in WR:
                o.rotation_euler = (0, dist / WR[k], 0); o.keyframe_insert("rotation_euler", frame=f)      # rolling: angle = distance / radius
        if "NS" in parts:
            st = 0.06 * sstep(T_ROLL + 0.5, T_ROLL + 2.0, t) * (1 - sstep(T_ROLL + 2.0, T_ROLL + 3.5, t)) - 0.04 * sstep(T_ROLL + 3.5, T_ROLL + 5.0, t) * (1 - sstep(T_ROLL + 5.0, T_ROLL + 6.5, t))
            parts["NS"].rotation_euler = (0, 0, st); parts["NS"].keyframe_insert("rotation_euler", frame=f)
        # body: a tiny, slow settle only (squat + a hair of pitch with the acceleration) - the taxi profile itself is smooth
        v = taxi_v(t); acc = (taxi_v(t + 0.25) - taxi_v(t - 0.25)) / 0.5
        body.location = (0, 0, -0.010 * v / V_TAXI); body.rotation_euler = (0, -0.0030 * acc, 0)
        body.keyframe_insert("location", frame=f); body.keyframe_insert("rotation_euler", frame=f)
        # engine
        sp, ig, kk, hm, rs = spool(t), ignite(t), kick(t), heat_amt(t), run_state(t)
        flick = 1.0 + 0.18 * (random.random() - 0.5) * 2
        if prev is not None: spin += 62.0 * (sp + prev) * 0.5 * (f - pf) / FPS
        prev, pf = sp, f
        tur.rotation_euler = (spin, 0, 0); tur.keyframe_insert("rotation_euler", frame=f)
        X["blur"].node_tree.nodes["Blur"].outputs[0].default_value = sstep(0.3, 0.8, sp); X["blur"].node_tree.nodes["Blur"].outputs[0].keyframe_insert("default_value", frame=f)
        gl = ig * (0.5 + 0.9 * kk + 0.25 * rs) * flick
        for nm in ("flame", "flame_disc"):
            n_ = X[nm].node_tree.nodes["Ignite"].outputs[0]; n_.default_value = gl * (1.0 + 0.7 * kk); n_.keyframe_insert("default_value", frame=f)
        n_ = X["liner"].node_tree.nodes["Glow"].outputs[0]; n_.default_value = gl * 0.7; n_.keyframe_insert("default_value", frame=f)
        n_ = X["petal"].node_tree.nodes["Heat"].outputs[0]; n_.default_value = 9.0 * (0.12 * ig + 0.9 * kk + 0.2 * rs) * flick; n_.keyframe_insert("default_value", frame=f)
        n_ = X["diamond"].node_tree.nodes["Glow"].outputs[0]; n_.default_value = 7.0 * kk * flick; n_.keyframe_insert("default_value", frame=f)
        L["PilotBlue"].energy = 7.0 * gl * (1.0 + 3.0 * kk); L["PilotBlue"].keyframe_insert("energy", frame=f)
        L["PilotOrange"].energy = 10.0 * gl * (1.0 + 2.5 * kk); L["PilotOrange"].keyframe_insert("energy", frame=f)
        L["EngineSpill"].energy = 150.0 * (0.3 * ig + 1.6 * kk + 0.3 * rs) * flick; L["EngineSpill"].keyframe_insert("energy", frame=f)
        phi = petal_phi(t)
        for ob, a, ring, jit in petals:
            M = Matrix.Rotation(a, 3, "X") @ Matrix.Rotation(phi, 3, "Y") @ Matrix.Rotation(jit, 3, "Z")
            e = M.to_euler("XYZ", prev_eul.get(ob.name, Euler((0, 0, 0))))
            prev_eul[ob.name] = e; ob.rotation_euler = e
            ob.scale = (1.0, petal_width(phi, ring) / PET_W0, 1.0)
            ob.keyframe_insert("rotation_euler", frame=f); ob.keyframe_insert("scale", frame=f)
        SHIMMER[f] = hm

# ------------------------------------------------------------------------------------------------ people
HIP_Z = 1.0
SKIN = [(0.62, 0.42, 0.30), (0.42, 0.26, 0.18), (0.80, 0.60, 0.47), (0.26, 0.15, 0.11), (0.56, 0.37, 0.27)]

def bevel(ob, w=0.02, seg=2):
    m = ob.modifiers.new("Bevel", "BEVEL"); m.width = w; m.segments = seg; m.limit_method = "ANGLE"
    for p in ob.data.polygons: p.use_smooth = True

def dome(bm, c, rx, ry, rz, seg=18):
    M = Matrix.Translation(c) @ Matrix.Diagonal((rx, ry, rz, 1))
    r = bmesh.ops.create_uvsphere(bm, u_segments=seg, v_segments=10, radius=1.0, matrix=M)
    bmesh.ops.delete(bm, geom=[v for v in r["verts"] if v.co.z < c[2] - 0.001], context="VERTS")

def bm_cmat(bm, M):
    bmesh.ops.create_cube(bm, size=1.0, matrix=M)


# ---------------------------------------------------------------------------------------------------------------
# Realistic crew (v5). Organic geometry: lofted superellipse sections (bmesh), Subdivision Surface + smooth shading,
# folds modelled into the sections, procedural fabric/skin/leather with AO + bump, micro-jitter on repeated parts.
# ---------------------------------------------------------------------------------------------------------------
def _interp(tbl, z):
    if z <= tbl[0][0]: return tbl[0][1:]
    for a, b in zip(tbl[:-1], tbl[1:]):
        if z <= b[0]:
            u = (z - a[0]) / max(1e-9, b[0] - a[0]); u = u * u * (3 - 2 * u)
            return tuple(lerp(x, y, u) for x, y in zip(a[1:], b[1:]))
    return tbl[-1][1:]

def _sg(v, e): return math.copysign(abs(v) ** (2.0 / e), v)

def _ring_xy(cx, cy, rx, ry, th, ex): return (cx + rx * _sg(math.cos(th), ex), cy + ry * _sg(math.sin(th), ex))

def bm_loft(bm, rings, n=16, ex=2.2, caps=(True, True), M=None, wob=0.0, seed=0):
    """rings = [(z, cx, cy, rx, ry), ...]: a closed tube through superellipse sections along local Z (outward normals)."""
    rows = []
    for (z, cx, cy, rx, ry) in rings:
        row = []
        for i in range(n):
            x, y = _ring_xy(cx, cy, rx, ry, 2 * math.pi * i / n, ex); v = Vector((x, y, z))
            if wob: v += Vector((math.sin(v.z * 91 + seed) * 0.5 + math.sin(v.x * 133 + v.y * 71 + seed * 1.7) * 0.5, 0, 0)) * wob
            row.append(bm.verts.new(M @ v if M is not None else v))
        rows.append(row)
    for a, b in zip(rows[:-1], rows[1:]):
        for i in range(n):
            j = (i + 1) % n; bm.faces.new((a[i], a[j], b[j], b[i]))
    if caps[0]: bm.faces.new(rows[0][::-1])
    if caps[1]: bm.faces.new(rows[-1])

def bm_patch(bm, fn, th0, th1, z0, z1, off, nz=7, nth=3, ex=2.2):
    """A strip that follows a loft surface: fn(z) -> (cx, cy, rx, ry); th in degrees (90 = front, +y). Raised by `off`."""
    g = []
    for i in range(nz):
        z = z0 + (z1 - z0) * i / (nz - 1); cx, cy, rx, ry = fn(z); row = []
        for j in range(nth):
            th = math.radians(th0 + (th1 - th0) * j / (nth - 1)); x, y = _ring_xy(cx, cy, rx + off, ry + off, th, ex)
            row.append(bm.verts.new((x, y, z)))
        g.append(row)
    for a, b in zip(g[:-1], g[1:]):
        for j in range(nth - 1): bm.faces.new((a[j], a[j + 1], b[j + 1], b[j]))

def fabric(name, col, rough=0.85, wrinkle=0.35, weave=0.12, sss=0.0, emit=None, es=0.0, ao=0.55, vary=0.12, wscale=7.0, coat=0.0, metal=0.0):
    """Procedural cloth: base colour x (noise variation) x AO crease darkening; bump = fine weave + stretched wrinkle noise."""
    if name in MATS: return MATS[name]
    m = bpy.data.materials.new(name); MATS[name] = m
    nt = nodes_new(m)
    tc = N(nt, "ShaderNodeTexCoord"); mp1 = N(nt, "ShaderNodeMapping"); mp2 = N(nt, "ShaderNodeMapping")
    mp1.inputs["Scale"].default_value = (1, 1, 1); mp2.inputs["Scale"].default_value = (1, 1, 4.0)
    nt.links.new(tc.outputs["Object"], mp1.inputs[0]); nt.links.new(tc.outputs["Object"], mp2.inputs[0])
    n1 = N(nt, "ShaderNodeTexNoise"); n1.inputs["Scale"].default_value = 650.0; n1.inputs["Detail"].default_value = 1.0
    n2 = N(nt, "ShaderNodeTexNoise"); n2.inputs["Scale"].default_value = wscale * 5.0; n2.inputs["Detail"].default_value = 3.0; n2.inputs["Roughness"].default_value = 0.6
    nt.links.new(mp1.outputs[0], n1.inputs["Vector"]); nt.links.new(mp2.outputs[0], n2.inputs["Vector"])
    mix = N(nt, "ShaderNodeMath"); mix.operation = "MULTIPLY_ADD"; mix.inputs[1].default_value = wrinkle * 0.4; mix.inputs[2].default_value = 0.0
    nt.links.new(n2.outputs["Fac"], mix.inputs[0])
    add = N(nt, "ShaderNodeMath"); add.operation = "MULTIPLY_ADD"; add.inputs[1].default_value = weave * 0.35
    nt.links.new(n1.outputs["Fac"], add.inputs[0]); nt.links.new(mix.outputs[0], add.inputs[2])
    bump = N(nt, "ShaderNodeBump"); bump.inputs["Strength"].default_value = 0.3; bump.inputs["Distance"].default_value = 0.012
    nt.links.new(add.outputs[0], bump.inputs["Height"])
    ramp = N(nt, "ShaderNodeValToRGB"); ramp.color_ramp.elements[0].position = 0.3; ramp.color_ramp.elements[1].position = 0.75
    ramp.color_ramp.elements[0].color = (1 - vary, 1 - vary, 1 - vary, 1); ramp.color_ramp.elements[1].color = (1 + vary * 0.4, 1 + vary * 0.4, 1 + vary * 0.4, 1)
    nt.links.new(n2.outputs["Fac"], ramp.inputs[0])
    aon = N(nt, "ShaderNodeAmbientOcclusion"); aon.inputs["Distance"].default_value = 0.05; aon.samples = 8
    aon.inputs["Color"].default_value = (*col, 1)
    c1 = N(nt, "ShaderNodeMix"); c1.data_type = "RGBA"; c1.blend_type = "MULTIPLY"; c1.inputs[0].default_value = 1.0
    nt.links.new(aon.outputs["Color"], c1.inputs[6]); nt.links.new(ramp.outputs[0], c1.inputs[7])
    c2 = N(nt, "ShaderNodeMix"); c2.data_type = "RGBA"; c2.blend_type = "MIX"; c2.inputs[0].default_value = 1.0
    c2.inputs[6].default_value = (*[c * 0.35 for c in col], 1)
    nt.links.new(c1.outputs[2], c2.inputs[7])
    b = N(nt, "ShaderNodeBsdfPrincipled"); b.inputs["Roughness"].default_value = rough; b.inputs["Metallic"].default_value = metal
    setin(b, "Coat Weight", coat)
    if sss: setin(b, "Subsurface Weight", sss); setin(b, "Subsurface Radius", (1.0, 0.35, 0.22)); setin(b, "Subsurface Scale", 0.012)
    if emit: setin(b, "Emission Color", (*emit, 1)); setin(b, "Emission Strength", es)
    nt.links.new(c2.outputs[2], b.inputs["Base Color"]); nt.links.new(bump.outputs[0], b.inputs["Normal"])
    o = N(nt, "ShaderNodeOutputMaterial"); nt.links.new(b.outputs[0], o.inputs[0])
    return m

def stubble(name, col):
    """Beard: hair colour that fades into the skin at its upper edge (alpha from object-space Z + noise), with short-hair bump."""
    if name in MATS: return MATS[name]
    m = bpy.data.materials.new(name); MATS[name] = m
    nt = nodes_new(m)
    tc = N(nt, "ShaderNodeTexCoord"); sp = N(nt, "ShaderNodeSeparateXYZ"); nt.links.new(tc.outputs["Object"], sp.inputs[0])
    nz = N(nt, "ShaderNodeTexNoise"); nz.inputs["Scale"].default_value = 260.0; nt.links.new(tc.outputs["Object"], nz.inputs["Vector"])
    ad = N(nt, "ShaderNodeMath"); ad.operation = "MULTIPLY_ADD"; ad.inputs[1].default_value = 0.012; ad.inputs[2].default_value = 0.0
    nt.links.new(nz.outputs["Fac"], ad.inputs[0])
    z2 = N(nt, "ShaderNodeMath"); z2.operation = "ADD"; nt.links.new(sp.outputs["Z"], z2.inputs[0]); nt.links.new(ad.outputs[0], z2.inputs[1])
    mr = N(nt, "ShaderNodeMapRange"); mr.inputs["From Min"].default_value = 0.010; mr.inputs["From Max"].default_value = 0.030
    mr.inputs["To Min"].default_value = 1.0; mr.inputs["To Max"].default_value = 0.0; mr.clamp = True
    nt.links.new(z2.outputs[0], mr.inputs["Value"])
    bp = N(nt, "ShaderNodeBsdfPrincipled"); bp.inputs["Base Color"].default_value = (*col, 1); bp.inputs["Roughness"].default_value = 0.6
    bu = N(nt, "ShaderNodeBump"); bu.inputs["Strength"].default_value = 0.5; bu.inputs["Distance"].default_value = 0.004
    n2 = N(nt, "ShaderNodeTexNoise"); n2.inputs["Scale"].default_value = 900.0; nt.links.new(tc.outputs["Object"], n2.inputs["Vector"]); nt.links.new(n2.outputs["Fac"], bu.inputs["Height"])
    nt.links.new(bu.outputs[0], bp.inputs["Normal"])
    tr = N(nt, "ShaderNodeBsdfTransparent"); mx = N(nt, "ShaderNodeMixShader")
    nt.links.new(mr.outputs["Result"], mx.inputs[0]); nt.links.new(tr.outputs[0], mx.inputs[1]); nt.links.new(bp.outputs[0], mx.inputs[2])
    o = N(nt, "ShaderNodeOutputMaterial"); nt.links.new(mx.outputs[0], o.inputs[0])
    return m

def subsurf(ob, lv=1):
    m = ob.modifiers.new("Sub", "SUBSURF"); m.levels = lv; m.render_levels = lv
    for p in ob.data.polygons: p.use_smooth = True

TORSO = [(0.00, 0.170, 0.108, 0.000), (0.10, 0.176, 0.111, 0.000), (0.22, 0.188, 0.117, 0.004), (0.36, 0.206, 0.127, 0.010),
         (0.46, 0.224, 0.123, 0.006), (0.525, 0.222, 0.108, 0.000), (0.565, 0.150, 0.085, 0.000), (0.60, 0.085, 0.066, 0.000)]
def torso_ring(z, k=1.0, off=0.0):
    rx, ry, cy = _interp(TORSO, z); return (0.0, cy, rx * k + off, ry * k + off)
def hips_ring(z, off=0.0):
    t = ((-0.09, 0.150, 0.104, 0.0), (-0.04, 0.176, 0.114, 0.004), (0.04, 0.182, 0.116, 0.004), (0.11, 0.172, 0.110, 0.0))
    rx, ry, cy = _interp(t, z); return (0.0, cy, rx + off, ry + off)

class Person:
    def __init__(self, name, vest=(0.72, 0.95, 0.02), helmet=(0.92, 0.92, 0.9), shirt=(0.05, 0.07, 0.13), pants=(0.06, 0.07, 0.10),
                 skin=0, glove=(0.05, 0.05, 0.055), scale=1.0, wand=False, tool=None, goggles=False, beard=False, cups=(0.9, 0.12, 0.03)):
        self.name = name; self.root = empty(name); R = self.root
        rnd = random.Random(name); J_ = lambda a=0.008: rnd.uniform(-a, a)             # +-0.46 deg micro-jitter on repeated parts
        sk_c = SKIN[skin % len(SKIN)]
        sk = fabric(f"skin_{name}", sk_c, 0.52, wrinkle=0.08, weave=0.05, sss=0.18, ao=0.8, vary=0.05, wscale=3.0)
        mv = fabric(f"vest_{name}", vest, 0.7, wrinkle=0.25, weave=0.1, emit=vest, es=0.18, ao=0.6)
        msh = fabric(f"shirt_{name}", shirt, 0.8, wrinkle=0.5, weave=0.1, ao=0.5)
        mpa = fabric(f"pants_{name}", pants, 0.82, wrinkle=0.55, weave=0.14, ao=0.5, wscale=9.0)
        mhe = pbr(f"helmet_{name}", helmet, 0.28, 0.0, coat=0.6)
        mgl = fabric(f"glove_{name}", glove, 0.65, wrinkle=0.3, weave=0.1, ao=0.5, coat=0.1)
        mbt = fabric("boot_leather", (0.045, 0.034, 0.028), 0.42, wrinkle=0.4, weave=0.08, ao=0.45, coat=0.25, wscale=12.0)
        msole = pbr("boot_sole", (0.012, 0.012, 0.012), 0.9, 0.0)
        mref = pbr("reflective", (0.72, 0.72, 0.7), 0.28, 0.6, emit=(0.8, 0.8, 0.75), es=0.45)
        mdk = fabric("leather_belt", (0.05, 0.035, 0.028), 0.5, wrinkle=0.3, ao=0.5)
        mmet = pbr("metal_small", (0.5, 0.5, 0.52), 0.3, 1.0)
        mcup = pbr(f"cups_{name}", cups, 0.4, 0.0, coat=0.4); mblk = pbr("black_plastic", (0.014, 0.014, 0.016), 0.45, 0.0)
        mfoam = fabric("ear_foam", (0.02, 0.02, 0.022), 0.9, wrinkle=0.1, ao=0.6)
        mwh = pbr("eye_white", (0.82, 0.8, 0.76), 0.2, 0.0, coat=0.5)
        iris_c = [(0.22, 0.13, 0.06), (0.12, 0.08, 0.05), (0.25, 0.3, 0.32), (0.05, 0.04, 0.03), (0.16, 0.1, 0.05)][skin % 5]
        mir = pbr(f"iris_{name}", iris_c, 0.15, 0.0, coat=1.0)
        mpup = pbr("eye_dark", (0.01, 0.008, 0.008), 0.1, 0.0)
        hair_c = [(0.06, 0.04, 0.03), (0.02, 0.016, 0.014), (0.15, 0.1, 0.06), (0.015, 0.012, 0.012), (0.1, 0.06, 0.035)][skin % 5]
        mhair = fabric(f"hair_{name}", hair_c, 0.55, wrinkle=0.6, weave=0.3, ao=0.5, vary=0.3, wscale=14.0)
        mlip = fabric(f"lip_{name}", tuple(min(1.0, c * 0.78 + (0.08 if i == 0 else 0.0)) for i, c in enumerate(sk_c)), 0.4, wrinkle=0.1, sss=0.1, ao=0.8)
        def part(nm, fn, mat, parent, bv=0.0, sub=0, jit=0.0):
            ob = one(f"{name}_{nm}", fn, mat, True); ob.parent = parent
            if bv: bevel(ob, bv)
            if sub: subsurf(ob, sub)
            if jit: ob.rotation_euler = (J_(jit), J_(jit), J_(jit))
            return ob
        # ----- pelvis / trousers upper (hips frame), belt, pouches
        self.hips = empty(name + "_hips", (0, 0, HIP_Z), R)
        part("pelvis", lambda bm: bm_loft(bm, [(z, *hips_ring(z)) for z in (-0.085, -0.05, -0.0, 0.04, 0.08, 0.11)], 20, 2.2, (True, False)), mpa, self.hips, sub=1)
        part("belt", lambda bm: (bm_loft(bm, [(z, *hips_ring(z, 0.006)) for z in (0.075, 0.115)], 20, 2.4, (False, False)), bm_box(bm, (0, 0.12, 0.095), (0.05, 0.012, 0.034))), mdk, self.hips, 0.004)
        part("pouch", lambda bm: (bm_box(bm, (-0.19, 0.03, 0.01), (0.05, 0.1, 0.12)), bm_box(bm, (0.19, -0.02, 0.02), (0.045, 0.075, 0.15))), mblk, self.hips, 0.012, jit=0.01)
        # ----- torso: shirt, hi-vis vest, reflective bands/strips, collar, neck
        self.spine = empty(name + "_spine", (0, 0, 0.08), self.hips)
        part("torso", lambda bm: bm_loft(bm, [(z, *torso_ring(z)) for z in [i * 0.06 for i in range(11)]], 24, 2.0, (True, True)), msh, self.spine, sub=1)
        part("vest", lambda bm: (bm_loft(bm, [(z, *torso_ring(z, 1.0, 0.014 + 0.003 * math.sin(z * 40))) for z in [0.03 + i * 0.04 for i in range(14)]], 24, 2.0, (False, False)),
                                 bm_loft(bm, [(z, *torso_ring(z, 1.0, 0.018)) for z in (0.025, 0.045)], 24, 2.0, (False, False))), mv, self.spine, 0.003, sub=1)
        part("bands", lambda bm: [bm_loft(bm, [(z, *torso_ring(z, 1.0, 0.0215)) for z in (z0, z0 + 0.025, z0 + 0.05)], 24, 2.0, (False, False)) for z0 in (0.12, 0.3)], mref, self.spine, jit=0.004)
        part("strips", lambda bm: [bm_patch(bm, lambda z: torso_ring(z, 1.0, 0.0)[:], th0, th1, 0.05, 0.50, 0.0215, 8, 3, 2.0) for th0, th1 in ((50, 64), (116, 130), (236, 250), (296, 310))], mref, self.spine, jit=0.004)
        part("zip", lambda bm: bm_patch(bm, lambda z: torso_ring(z, 1.0, 0.0), 88, 92, 0.03, 0.56, 0.0185, 6, 2, 2.0), mmet, self.spine)
        part("pockets", lambda bm: (bm_box(bm, (-0.115, 0.134, 0.17), (0.085, 0.018, 0.07)), bm_box(bm, (0.115, 0.134, 0.17), (0.085, 0.018, 0.07)), bm_box(bm, (-0.12, 0.138, 0.40), (0.065, 0.016, 0.06))), mv, self.spine, 0.006, jit=0.012)
        part("radio", lambda bm: (bm_box(bm, (0.13, 0.145, 0.42), (0.05, 0.034, 0.1)), bm_beam(bm, (0.14, 0.145, 0.47), (0.145, 0.145, 0.62), 0.008), bm_box(bm, (0.13, 0.15, 0.45), (0.034, 0.008, 0.03))), mblk, self.spine, 0.006)
        part("neck", lambda bm: bm_loft(bm, [(0.54, 0, 0.0, 0.058, 0.06), (0.60, 0, 0.004, 0.054, 0.056), (0.68, 0, 0.006, 0.05, 0.052)], 14, 2.0), sk, self.spine, sub=1)
        part("collar", lambda bm: bm_loft(bm, [(0.555, 0, -0.004, 0.092, 0.082), (0.575, 0, -0.002, 0.082, 0.074), (0.60, 0, 0.0, 0.073, 0.07), (0.625, 0, 0.004, 0.068, 0.068)], 22, 2.0, (False, False)), msh, self.spine, sub=0)
        # ----- head (face, ears, eyes, lids, brows, lips)
        self.head = empty(name + "_head", (0, 0, 0.64), self.spine)
        H = self.head
        HEAD = [(-0.012, 0.030, 0.0425, 0.0325), (0.012, 0.060, 0.076, 0.016), (0.040, 0.071, 0.0925, 0.0105), (0.075, 0.077, 0.097, 0.007),
                (0.110, 0.079, 0.0985, 0.0065), (0.145, 0.080, 0.099, 0.007), (0.180, 0.078, 0.095, 0.005), (0.215, 0.062, 0.0785, 0.0035), (0.240, 0.028, 0.040, 0.0)]
        hrings = lambda z, off=0.0: (0.0, _interp(HEAD, z)[2], _interp(HEAD, z)[0] + off, _interp(HEAD, z)[1] + off)
        part("skull", lambda bm: bm_loft(bm, [(z, *hrings(z)) for z in [-0.012 + i * 0.0253 for i in range(11)]], 22, 2.3), sk, H, sub=1)
        part("ears", lambda bm: [bm_sphere(bm, (s * 0.081, -0.004, 0.108), 1.0, (0.011, 0.024, 0.034), 10) for s in (-1, 1)], sk, H, sub=1)
        part("nose", lambda bm: (bm_loft(bm, [(0.128, 0, 0.100, 0.0075, 0.005), (0.105, 0, 0.109, 0.009, 0.0095), (0.082, 0, 0.114, 0.0105, 0.0115), (0.068, 0, 0.1115, 0.0095, 0.009)], 10, 2.0),
                                 [bm_sphere(bm, (s * 0.0125, 0.1105, 0.067), 1.0, (0.0065, 0.007, 0.0055), 8) for s in (-1, 1)]), sk, H, sub=1)
        part("eyes", lambda bm: [bm_sphere(bm, (s * 0.035, 0.0935, 0.118), 1.0, (0.0115, 0.0105, 0.0115), 12) for s in (-1, 1)], mwh, H)
        part("irises", lambda bm: [bm_sphere(bm, (s * 0.035, 0.1025, 0.118), 1.0, (0.0068, 0.0035, 0.0068), 10) for s in (-1, 1)], mir, H)
        part("pupils", lambda bm: [bm_sphere(bm, (s * 0.035, 0.1055, 0.118), 1.0, (0.0035, 0.0018, 0.0035), 8) for s in (-1, 1)], mpup, H)
        part("lids", lambda bm: [dome(bm, (s * 0.035, 0.0935, 0.1215), 0.0125, 0.0118, 0.0125, 12) for s in (-1, 1)], sk, H, sub=0)
        part("brows", lambda bm: [bm_beam(bm, (s * 0.056, 0.1025, 0.1335), (s * 0.016, 0.1055, 0.1395), 0.0085, 0.0055) for s in (-1, 1)], mhair, H, sub=0)
        part("lips", lambda bm: (bm_sphere(bm, (0, 0.1005, 0.0495), 1.0, (0.021, 0.0075, 0.0058), 12), bm_sphere(bm, (0, 0.0985, 0.0395), 1.0, (0.0195, 0.0075, 0.0068), 12)), mlip, H, sub=0)
        part("mouthline", lambda bm: bm_box(bm, (0, 0.1045, 0.0445), (0.036, 0.003, 0.0016)), pbr("mouth_line", (0.04, 0.015, 0.012), 0.6), H)
        part("nape", lambda bm: bm_patch(bm, lambda z: hrings(z), 168, 372, 0.085, 0.195, 0.0035, 6, 16, 2.3), mhair, H, sub=0)
        if beard:
            part("beard", lambda bm: (bm_patch(bm, lambda z: hrings(z), 14, 166, -0.012, 0.040, 0.004, 9, 14, 2.3), bm_beam(bm, (-0.017, 0.1035, 0.057), (0.017, 0.1035, 0.057), 0.016, 0.006)), stubble(f"beard_{name}", hair_c), H, sub=0)
        if goggles:
            gm = pbr("goggle_lens", (0.015, 0.025, 0.035), 0.05, 0.0, coat=1.0)
            part("goggles", lambda bm: ([bm_box(bm, (s * 0.04, 0.109, 0.118), (0.056, 0.007, 0.036), rot=(0, 0, -s * 0.28)) for s in (-1, 1)] + [bm_box(bm, (0, 0.111, 0.12), (0.018, 0.008, 0.007))]), gm, H, 0.003)
            part("goggle_arms", lambda bm: [bm_beam(bm, (s * 0.068, 0.1, 0.122), (s * 0.084, 0.02, 0.118), 0.008, 0.005) for s in (-1, 1)], mblk, H)
        # ----- hard hat, chin strap, ear defenders
        HELM = [(0.150, 0.089, 0.106, 0.007), (0.178, 0.091, 0.108, 0.006), (0.208, 0.088, 0.105, 0.004), (0.236, 0.071, 0.091, 0.0), (0.260, 0.042, 0.060, -0.002), (0.276, 0.012, 0.022, -0.002)]
        hel = lambda z, off=0.0: (0.0, _interp(HELM, z)[2], _interp(HELM, z)[0] + off, _interp(HELM, z)[1] + off)
        part("helmet", lambda bm: (bm_loft(bm, [(z, *hel(z)) for z in [0.150 + i * 0.0158 for i in range(9)]], 24, 2.4, (False, True)),
                                   bm_loft(bm, [(0.143, 0.0, 0.038, 0.096, 0.146), (0.1475, 0.0, 0.022, 0.094, 0.124), (0.152, 0.0, 0.007, 0.089, 0.106)], 24, 2.4, (False, False))), mhe, H, sub=1)
        part("ridges", lambda bm: [bm_patch(bm, hel, t0, t1, 0.16, 0.268, 0.0055, 8, 3, 2.4) for t0, t1 in ((86, 94), (266, 274))], mhe, H, sub=0, jit=0.003)
        part("strap", lambda bm: [bm_beam(bm, a, b, 0.004, 0.0018) for s in (-1, 1) for a, b in (((s * 0.086, -0.006, 0.15), (s * 0.075, 0.03, 0.03)), ((s * 0.075, 0.03, 0.03), (s * 0.018, 0.075, -0.012)))], mblk, H)
        part("cups", lambda bm: [bm_loft(bm, [(-0.022, 0, 0, 0.032, 0.040), (-0.014, 0, 0, 0.042, 0.048), (0.010, 0, 0, 0.045, 0.051), (0.022, 0, 0, 0.037, 0.042)], 18, 2.4, M=Matrix.Translation((s * 0.112, 0.0, 0.108)) @ Matrix.Rotation(s * math.pi / 2, 4, "Y")) for s in (-1, 1)], mcup, H, sub=1)
        part("cushions", lambda bm: [bm_loft(bm, [(-0.032, 0, 0, 0.032, 0.040), (-0.022, 0, 0, 0.036, 0.044)], 18, 2.4, M=Matrix.Translation((s * 0.098, 0.0, 0.108)) @ Matrix.Rotation(s * math.pi / 2, 4, "Y")) for s in (-1, 1)], mfoam, H, sub=1)
        part("cup_arms", lambda bm: [bm_beam(bm, (s * 0.088, 0.0, 0.2), (s * 0.118, 0.0, 0.15), 0.01, 0.01) for s in (-1, 1)], mblk, H, 0.003)
        self.J = {"spine": self.spine, "head": H, "hips": self.hips}
        # ----- arms and legs
        UA = [(0.06, 0.056, 0.056), (0.0, 0.064, 0.062), (-0.09, 0.062, 0.058), (-0.18, 0.052, 0.050), (-0.26, 0.044, 0.042), (-0.29, 0.045, 0.043)]
        FA = [(0.0, 0.046, 0.045), (-0.05, 0.044, 0.043), (-0.15, 0.038, 0.037), (-0.235, 0.033, 0.031), (-0.262, 0.037, 0.034)]
        TH = [(0.06, 0.094, 0.098), (-0.05, 0.092, 0.099), (-0.20, 0.079, 0.083), (-0.35, 0.065, 0.069), (-0.43, 0.058, 0.062)]
        SN = [(0.04, 0.062, 0.064), (-0.06, 0.062, 0.068), (-0.20, 0.052, 0.055), (-0.35, 0.043, 0.046), (-0.41, 0.045, 0.048)]
        def limb(tbl, z0, z1, k, fold=None, fcx=0.0, ex=2.1):
            out = []
            for i in range(k):
                z = z0 + (z1 - z0) * i / (k - 1); rx, ry = _interp(tbl, z)
                if fold: a, b, amp, fr = fold; f = 1.0 + amp * math.sin((z - a) * fr) * (1.0 if a <= z <= b else 0.0)
                else: f = 1.0
                out.append((z, fcx, 0.0, rx * f, ry * f))
            return out
        for side, sx in (("L", 1), ("R", -1)):
            sh = empty(f"{name}_sh{side}", (sx * 0.255, 0, 0.52), self.spine)
            part(f"ua{side}", lambda bm: (bm_loft(bm, limb(UA, 0.06, -0.29, 10, (-0.29, -0.2, 0.045, 38.0)), 14, 2.1), bm_sphere(bm, (0, 0, 0.005), 1.0, (0.062, 0.062, 0.062), 12)), msh, sh, sub=1)
            el = empty(f"{name}_el{side}", (0, 0, -0.29), sh)
            part(f"fa{side}", lambda bm: (bm_loft(bm, limb(FA, 0.0, -0.265, 9, (-0.04, 0.0, 0.05, 36.0)), 14, 2.1), bm_sphere(bm, (0, 0, 0), 1.0, (0.046, 0.046, 0.046), 12)), msh, el, sub=1)
            part(f"cuffF{side}", lambda bm: bm_loft(bm, [(-0.238, 0, 0, 0.0375, 0.0355), (-0.275, 0, 0, 0.0365, 0.0345)], 14, 2.1, (False, False)), mgl, el, sub=1)
            cl = 0.38 if (tool or wand) else 0.2
            def hand(bm, sx=sx, cl=cl):
                bm_loft(bm, [(-0.262, 0, 0, 0.026, 0.034), (-0.292, 0, 0, 0.023, 0.043), (-0.332, 0, 0, 0.021, 0.045), (-0.355, 0, 0, 0.02, 0.043)], 12, 2.3)
                for fy, fl, fr in ((0.0315, 0.068, 0.0098), (0.0105, 0.083, 0.0102), (-0.0105, 0.077, 0.0098), (-0.0315, 0.06, 0.0086)):
                    rings = []
                    for i in range(5):
                        u = i / 4.0; c = cl * (u ** 1.4) * 0.075
                        rings.append((-0.355 - fl * u, -sx * c, fy, fr * (1 - 0.2 * u) * 0.95, fr * (1 - 0.18 * u)))
                    bm_loft(bm, rings, 8, 2.0)
                bm_loft(bm, [(-0.02 * i, 0, 0, 0.0125 * (1 - 0.12 * i / 3), 0.0125 * (1 - 0.12 * i / 3)) for i in range(4)], 8, 2.0,
                        M=Matrix.Translation((-sx * 0.012, 0.034, -0.296)) @ Matrix.Rotation(sx * 0.25, 4, "Y") @ Matrix.Rotation(0.5 + 0.3 * cl, 4, "X"))
            part(f"gl{side}", hand, mgl, el, sub=1)
            hp = empty(f"{name}_hp{side}", (sx * 0.095, 0, -0.04), self.hips)
            part(f"th{side}", lambda bm: (bm_loft(bm, limb(TH, 0.06, -0.43, 12, (-0.43, -0.34, 0.03, 30.0)), 16, 2.1), bm_sphere(bm, (0, 0, 0.0), 1.0, (0.094, 0.094, 0.094), 12)), mpa, hp, sub=1)
            part(f"cargo{side}", lambda bm: (bm_box(bm, (sx * 0.083, 0.012, -0.22), (0.025, 0.1, 0.15)), bm_box(bm, (sx * 0.0865, 0.012, -0.155), (0.028, 0.105, 0.03))), mpa, hp, 0.008, jit=0.01)
            kn = empty(f"{name}_kn{side}", (0, 0, -0.43), hp)
            part(f"sn{side}", lambda bm: (bm_loft(bm, limb(SN, 0.04, -0.41, 10, (-0.41, -0.3, 0.05, 33.0)), 16, 2.1), bm_sphere(bm, (0, 0, 0.0), 1.0, (0.062, 0.062, 0.062), 12)), mpa, kn, sub=1)
            an = empty(f"{name}_an{side}", (0, 0, -0.41), kn)
            part(f"bt{side}", lambda bm: bm_loft(bm, [(0.13, 0, 0.0, 0.054, 0.056), (0.06, 0, 0.003, 0.055, 0.058), (0.0, 0, 0.008, 0.056, 0.062), (-0.035, 0, 0.018, 0.058, 0.07)], 16, 2.1, (False, False)), mbt, an, sub=1)
            part(f"ft{side}", lambda bm: bm_loft(bm, [(0.0, 0, 0, 0.040, 0.044), (0.08, 0, 0, 0.052, 0.048), (0.16, 0, 0, 0.056, 0.042), (0.24, 0, 0, 0.049, 0.032), (0.30, 0, 0, 0.034, 0.022), (0.325, 0, 0, 0.018, 0.012)], 16, 2.2, M=Matrix.Translation((0, -0.082, -0.058)) @ Matrix.Rotation(-math.pi / 2, 4, "X")), mbt, an, sub=1)
            part(f"toe{side}", lambda bm: bm_loft(bm, [(0.17, 0, 0, 0.0575, 0.0425), (0.22, 0, 0, 0.0535, 0.0375), (0.27, 0, 0, 0.0445, 0.0295), (0.30, 0, 0, 0.0325, 0.0215), (0.318, 0, 0, 0.0175, 0.0125)], 14, 2.2, M=Matrix.Translation((0, -0.082, -0.058 + 0.0015)) @ Matrix.Rotation(-math.pi / 2, 4, "X")), pbr("toecap", (0.13, 0.13, 0.14), 0.3, 0.85), an, sub=1)
            part(f"so{side}", lambda bm: bm_loft(bm, [(0.0, 0, 0, 0.043, 0.015), (0.08, 0, 0, 0.056, 0.016), (0.16, 0, 0, 0.0605, 0.016), (0.24, 0, 0, 0.0535, 0.016), (0.30, 0, 0, 0.038, 0.015), (0.328, 0, 0, 0.02, 0.012)], 14, 2.6, M=Matrix.Translation((0, -0.082, -0.0985)) @ Matrix.Rotation(-math.pi / 2, 4, "X")), msole, an, sub=1)
            part(f"lace{side}", lambda bm: [bm_box(bm, (0, 0.047 + 0.03 * i, 0.017 - 0.013 * i * 0.9 - 0.0), (0.075, 0.006, 0.004), rot=(0.5, 0, J_(0.06))) for i in range(4)], mblk, an, 0.001)
            part(f"cuffP{side}", lambda bm: bm_loft(bm, [(-0.34, 0, 0, 0.055, 0.058), (-0.375, 0, 0, 0.061, 0.063), (-0.402, 0, 0, 0.0535, 0.058)], 16, 2.1, (False, False)), mpa, kn, sub=1)
            self.J.update({"sh" + side: sh, "el" + side: el, "hp" + side: hp, "kn" + side: kn, "an" + side: an})
        if wand:
            wm_ = emissive("WandEmit", (1.0, 0.32, 0.02), 40.0)
            for side in ("L", "R"):
                part(f"wand{side}", lambda bm: (bm_cyl(bm, (0, 0.012, -0.55), 0.013, 0.46, 8), bm_cyl(bm, (0, 0.012, -0.84), 0.022, 0.2, 8, r2=0.01)), wm_, self.J["el" + side])
        if tool == "tablet":
            part("tablet", lambda bm: bm_box(bm, (0, 0.085, -0.31), (0.2, 0.012, 0.14)), mblk, self.J["elR"], 0.005)
            part("screen", lambda bm: bm_box(bm, (0, 0.092, -0.31), (0.18, 0.003, 0.12)), emissive(f"scr_{name}", (0.3, 0.7, 1.0), 2.5), self.J["elR"])
        elif tool == "wrench":
            part("wrench", lambda bm: (bm_box(bm, (0, 0.03, -0.5), (0.022, 0.03, 0.38)), bm_cyl(bm, (0, 0.03, -0.72), 0.04, 0.03, 6, rot=(math.pi / 2, 0, 0))), mmet, self.J["elR"], 0.003)
        elif tool == "clipboard":
            part("clip", lambda bm: bm_box(bm, (0, 0.075, -0.35), (0.2, 0.012, 0.27)), pbr("clip_wood", (0.35, 0.22, 0.1), 0.7, 0.0), self.J["elR"])
            part("paper", lambda bm: bm_box(bm, (0, 0.083, -0.36), (0.17, 0.003, 0.23)), pbr("paper", (0.85, 0.85, 0.8), 0.8, 0.0), self.J["elR"])
        elif tool == "ext":
            part("ext", lambda bm: (bm_cyl(bm, (0, 0.04, -0.5), 0.075, 0.45, 14), bm_sphere(bm, (0, 0.04, -0.27), 1.0, (0.075, 0.075, 0.05), 10), bm_beam(bm, (0, 0.04, -0.25), (0, 0.12, -0.2), 0.02)), pbr("ext_red", (0.7, 0.02, 0.02), 0.3, 0.3), self.J["elR"])
        R.scale = (scale, scale, scale)
        self.s = 0.0; self.lastxy = None
    def advance(self, x, y, facing_dot=1.0):
        if self.lastxy is not None: self.s += math.hypot(x - self.lastxy[0], y - self.lastxy[1]) * facing_dot
        self.lastxy = (x, y)
        return self.s * 2 * math.pi / 1.7
    def key(self, f, x, y, hdg, hz, pose, z=0.0):
        r = self.root
        r.location = (x, y, z); r.rotation_euler = (0, 0, hdg); self.hips.location.z = hz
        r.keyframe_insert("location", frame=f); r.keyframe_insert("rotation_euler", frame=f); self.hips.keyframe_insert("location", index=2, frame=f)
        check_joints(self.name, f, pose)
        for k, ob in self.J.items():
            v = pose.get(k, (0, 0, 0)); ob.rotation_euler = v; ob.keyframe_insert("rotation_euler", frame=f)

def lerp(a, b, t): return a + (b - a) * t
def sstep(a, b, t): t = min(max((t - a) / (b - a), 0.0), 1.0); return t * t * (3 - 2 * t)
def clampf(v, a, b): return max(a, min(b, v))

def idle(t, ph=0.0, sway=0.02):
    s = math.sin(t * 1.3 + ph) * sway
    return {"shL": (0.04 + s, -0.07, 0), "shR": (0.04 - s, 0.07, 0), "elL": (0.2, 0, 0), "elR": (0.2, 0, 0), "spine": (0.01 + s * 0.3, 0, 0), "head": (-0.03 * math.sin(t * 0.7 + ph), 0, 0.12 * math.sin(t * 0.43 + ph)), "hips": (0, 0, 0)}

def leg(phi, amp):
    hip = 0.5 * amp * math.sin(phi)
    knee = -(0.08 + 0.85 * amp * max(0.0, math.cos(phi)) ** 1.3)
    ank = clampf(-(hip + knee) - 0.8 * max(0.0, -math.sin(phi) - 0.5), -0.7, 0.6)
    return hip, knee, ank

def walk_pose(phi, amp=1.0, arms=1.0):
    p = idle(0)
    for side, ph in (("L", phi), ("R", phi + math.pi)):
        h, k, a = leg(ph, amp); p["hp" + side] = (h, 0, 0); p["kn" + side] = (k, 0, 0); p["an" + side] = (a, 0, 0)
    sL = -0.5 * math.sin(phi) * amp * arms; sR = -sL
    p["shL"] = (sL, -0.06, 0); p["shR"] = (sR, 0.06, 0)
    p["elL"] = (0.22 + 0.45 * max(0.0, sL) * 1.6, 0, 0); p["elR"] = (0.22 + 0.45 * max(0.0, sR) * 1.6, 0, 0)
    p["hips"] = (0, 0, 0.09 * math.sin(phi) * amp); p["spine"] = (0.05, 0, -0.1 * math.sin(phi) * amp); p["head"] = (-0.03, 0, 0.05 * math.sin(phi) * amp)
    return p

def walk_hz(phi, amp=1.0): return HIP_Z - 0.095 * abs(math.sin(phi)) * amp - 0.01

def blend(a, b, w):
    return {k: tuple(lerp(x, y, w) for x, y in zip(a.get(k, (0, 0, 0)), b.get(k, (0, 0, 0)))) for k in set(a) | set(b)}

def crouch_pose(c, base):
    p = dict(base)
    for s in ("L", "R"):
        p["hp" + s] = (1.35 * c, 0, 0); p["kn" + s] = (-2.45 * c, 0, 0); p["an" + s] = (0.95 * c, 0, 0)
    p["spine"] = (0.45 * c, 0, 0); p["head"] = (-0.25 * c, 0, 0)
    return p

def seg_pos(pts, t):
    if t <= pts[0][0]: return pts[0][1], pts[0][2], 0.0, 0.0
    for (t0, x0, y0), (t1, x1, y1) in zip(pts[:-1], pts[1:]):
        if t <= t1:
            u = (t - t0) / max(1e-6, (t1 - t0))
            return lerp(x0, x1, u), lerp(y0, y1, u), (x1 - x0) / (t1 - t0), (y1 - y0) / (t1 - t0)
    return pts[-1][1], pts[-1][2], 0.0, 0.0

def taxi_v(t): return V_TAXI * sstep(T_ROLL, T_ROLL + 4.0, t)
_JT = [0.0]
for _i in range(1, 6200): _JT.append(_JT[-1] + taxi_v((_i - 0.5) * 0.004) * 0.004)      # distance every 4 ms up to 24.8 s
def jy_c(t):
    x = min(max(t, 0.0), 24.7) / 0.004; i = int(x); return JET_Y0 + lerp(_JT[i], _JT[i + 1], x - i)

def heading(vx, vy): return math.atan2(-vx, vy)
T_DOOR = next(i * 0.01 for i in range(3000) if jy_c(i * 0.01) + 4.15 >= 0.0)      # the nose reaches the door wall (y=0)

def arm(side, d, bend, pole=(0.0, 1.0, 0.0)):
    """IK-style arm pose. d = direction of the upper arm in the figure's frame (x outward, y forward, z up),
    bend = elbow flexion in radians (>= 0, the forearm always folds toward `pole`, so an elbow can never bend backwards)."""
    sx = 1.0 if side == "L" else -1.0
    d = Vector((sx * d[0], d[1], d[2])).normalized(); p = Vector((sx * pole[0], pole[1], pole[2]))
    y = (p - d * p.dot(d)); y = y.normalized() if y.length > 1e-6 else Vector((0, 1, 0))
    z = -d; x = y.cross(z)
    M = Matrix(((x.x, y.x, z.x), (x.y, y.y, z.y), (x.z, y.z, z.z)))
    e = M.to_euler("XYZ")
    return {"sh" + side: (e.x, e.y, e.z), "el" + side: (bend, 0.0, 0.0)}

JOINT_BAD = []
def check_joints(name, f, pose):
    for s in ("L", "R"):
        el = pose.get("el" + s, (0, 0, 0)); kn = pose.get("kn" + s, (0, 0, 0))
        if el[0] < -0.02 or el[0] > 2.75 or abs(el[1]) > 1e-6 or abs(el[2]) > 1e-6: JOINT_BAD.append((name, f, "el" + s, el))
        if kn[0] > 0.02 or kn[0] < -2.65 or abs(kn[1]) > 1e-6 or abs(kn[2]) > 1e-6: JOINT_BAD.append((name, f, "kn" + s, kn))

def face_to(px, py, tx, ty): return heading(tx - px, ty - py)

STILL_HDG = {}
def animate_people():
    ppl = {}
    ppl["mar"] = Person("Marshaller", vest=(1.0, 0.33, 0.02), helmet=(0.95, 0.95, 0.93), wand=True, skin=1, goggles=True, cups=(0.1, 0.1, 0.1))
    ppl["wl"] = Person("WingWalkerL", vest=(0.72, 0.95, 0.02), helmet=(0.95, 0.75, 0.05), skin=2, tool="clipboard")
    ppl["wr"] = Person("WingWalkerR", vest=(0.9, 0.5, 0.02), helmet=(0.12, 0.35, 0.8), skin=3, scale=0.97, beard=True)
    ppl["ck"] = Person("ChockCrew", vest=(0.72, 0.95, 0.02), helmet=(0.9, 0.12, 0.05), skin=4, scale=1.03, glove=(0.5, 0.3, 0.04))
    ppl["cb"] = Person("CableCrew", vest=(0.95, 0.55, 0.02), helmet=(0.95, 0.95, 0.93), skin=0, scale=0.98, goggles=True)
    ppl["lad"] = Person("LadderTech", vest=(0.72, 0.95, 0.02), helmet=(0.95, 0.95, 0.93), skin=2, tool="wrench", beard=True)
    ppl["nose"] = Person("NoseTech", vest=(0.9, 0.5, 0.02), helmet=(0.15, 0.4, 0.75), skin=1, tool="tablet")
    ppl["eng"] = Person("EngineTech", vest=(0.72, 0.95, 0.02), helmet=(0.95, 0.95, 0.93), skin=4, cups=(0.1, 0.1, 0.1))
    ppl["bench"] = Person("TechBench", vest=(0.72, 0.95, 0.02), helmet=(0.9, 0.9, 0.9), skin=0, scale=1.02)
    ppl["cart"] = Person("TechCart", vest=(0.9, 0.5, 0.02), helmet=(0.95, 0.75, 0.05), skin=3)
    # step ladder (platform 0.8 m)
    lad = empty("StepLadder", (-1.55, -19.0, 0.0)); lad.rotation_euler[2] = 0.0
    bm = bmesh.new()
    for yy in (-0.26, 0.26):
        bm_beam(bm, (0.55, yy, 0.0), (0.06, yy * 0.8, 0.8), 0.045, 0.02); bm_beam(bm, (-0.55, yy, 0.0), (-0.06, yy * 0.8, 0.8), 0.045, 0.02)
    for h in (0.2, 0.4, 0.6): bm_box(bm, (0.55 - (0.55 - 0.06) * h / 0.8, 0, h), (0.14, 0.5 - 0.1 * h, 0.03))
    bm_box(bm, (0, 0, 0.8), (0.34, 0.56, 0.04))
    mesh_from_bm("StepLadderMesh", bm, pbr("LadderYellow", (0.9, 0.62, 0.03), 0.4, 0.4)).parent = lad
    # chocks (nose wheel is at y = JET_Y0 + 1.425; the mains at JET_Y0 - 1.25, x = +-0.66)
    yel = pbr("ChockYellow", (0.9, 0.6, 0.02), 0.5, 0.0)
    def wedge(bm):
        v = [bm.verts.new(p) for p in [(-0.1, -0.13, 0), (0.1, -0.13, 0), (0.1, 0.13, 0), (-0.1, 0.13, 0), (-0.1, -0.13, 0.12), (0.1, -0.13, 0.12)]]
        for f in [(0, 3, 2, 1), (0, 1, 5, 4), (3, 4, 5, 2)[:0] or (3, 0, 4), (1, 2, 5), (3, 2, 5, 4)]:
            bm.faces.new([v[i] for i in f])
    chR = one("ChockR", wedge, yel, False); chL = one("ChockL", wedge, yel, False)
    for c, x in ((chR, 0.66), (chL, -0.66)): c.location = (x, JET_Y0 - 1.25 + 0.38, 0.0)
    # crew paths: everyone walks at <= 1.5 m/s (stride 1.7 m per cycle)
    CART = (5.9, -22.4)
    ck_pts = [(0, 3.0, -15.8), (0.6, 3.0, -15.8), (4.3, 1.3, -20.7), (6.0, 1.3, -20.7), (11.1, 6.8, -16.0), (16.3, 9.0, -9.0), (30, 9.0, -9.0)]
    cb_pts = [(0, 1.35, -19.45), (2.0, 1.35, -19.45), (5.9, CART[0], CART[1]), (30, CART[0], CART[1])]
    nz_pts = [(0, -0.95, -18.2), (3.5, -0.95, -18.2), (5.3, -1.3, -20.7), (6.9, -1.3, -20.7), (9.8, -5.2, -20.9), (12.7, -5.0, -17.5), (30, -5.0, -17.5)]
    lad_pts = [(0, -1.45, -19.0), (5.4, -1.45, -19.0), (5.9, -1.6, -18.9), (11.9, -8.0, -15.0), (30, -8.0, -15.0)]
    t_side = next(i * 0.01 for i in range(3000) if jy_c(i * 0.01) + 4.15 >= -14.0)           # the nose is 5.6 m from the marshaller: he steps aside
    mar_pts = [(0, -1.8, -8.4), (t_side, -1.8, -8.4), (t_side + 2.9, -5.9, -8.4), (30, -5.9, -8.4)]
    cable_hand = {}
    for f in range(F0, F1 + 1, 3):
        t = (f - 1) / FPS - TS
        jy = jy_c(t); nose = jy + 4.15
        # ---------------- marshaller: ready stance, "come ahead" with the wands, steps clear, then waves the jet off
        p = ppl["mar"]; x, y, vx, vy = seg_pos(mar_pts, t); spd = math.hypot(vx, vy); mv = spd > 0.05
        phi = p.advance(x, y)
        pose = walk_pose(phi, 0.8, 0.0) if mv else idle(t, 0.3, 0.01)
        ready = {**arm("L", (0.3, 0.45, -0.85), 1.25, (0.2, 0.5, 0.85)), **arm("R", (0.3, 0.45, -0.85), 1.25, (0.2, 0.5, 0.85))}
        sw = 0.5 + 0.5 * math.sin(t * 2 * math.pi * 0.65)                                                # slow beckoning sweep, 0.65 Hz
        beck = {**arm("L", (0.95, 0.1, 0.45), 0.55 + 1.15 * sw, (0.0, 1.0, 0.25)), **arm("R", (0.95, 0.1, 0.45), 0.55 + 1.15 * sw, (0.0, 1.0, 0.25))}
        sw2 = 0.5 + 0.5 * math.sin(t * 2 * math.pi * 0.55 + 1.0)
        bye = {**arm("R", (0.7, 0.1, 0.72), 0.45 + 0.9 * sw2, (-0.6, 0.6, 0.3)), **arm("L", (0.12, 0.15, -1.0), 0.45, (0.0, 1.0, 0.2))}
        up = sstep(7.8, 8.6, t) * (1 - sstep(t_side - 0.3, t_side + 0.5, t))
        arm_pose = blend(ready, beck, up)
        if t > t_side: arm_pose = blend(arm_pose, bye, sstep(t_side + 1.2, t_side + 2.2, t))
        if mv: arm_pose = blend(arm_pose, {**arm("L", (0.15, 0.1, -1.0), 0.35), **arm("R", (0.15, 0.1, -1.0), 0.35)}, 0.0)
        pose = {**pose, **arm_pose}
        hd = math.pi - (math.pi / 2) * min(1.0, spd / 0.6)
        hd = hd if mv else (math.pi if t < t_side else face_to(x, y, 0.0, nose))
        if not mv and t > t_side: hd = lerp(math.pi, hd, sstep(t_side + 2.6, t_side + 3.6, t)) if t < t_side + 3.6 else hd
        p.key(f, x, y, hd, walk_hz(phi, 0.8) if mv else HIP_Z, pose)
        # ---------------- wing walkers: hold station at the wing tips, track the jet with their bodies, one raises a hand
        for key_, sgn, ph0 in (("wl", -1, 0.4), ("wr", 1, 1.7)):
            p = ppl[key_]
            wx, wy = sgn * 6.8, JET_Y0 - 1.0
            pose = idle(t, ph0, 0.012)
            if key_ == "wl":
                pose.update(arm("R", (0.2, 0.25, -0.9), 1.35, (0.0, 1.0, 0.3))); pose.update(arm("L", (0.1, 0.1, -1.0), 0.3))
            else:
                w2 = 0.5 + 0.5 * math.sin(t * 2 * math.pi * 0.5)
                up = sstep(8.0, 9.0, t)
                pose = blend(pose, {**arm("L", (0.55, 0.1, 0.85), 0.5 + 0.8 * w2, (-0.5, 0.7, 0.3)), **arm("R", (0.1, 0.1, -1.0), 0.3)}, up)
            hd = face_to(wx, wy, 0.0, lerp(JET_Y0 - 1.0, jy, 0.5)) if t < 8.5 else face_to(wx, wy, 0.0, jy - 0.5)
            p.key(f, wx, wy, hd, HIP_Z, pose)
        # ---------------- chock crew: walks to the right main wheel, crouches, pulls the chock, carries it clear
        p = ppl["ck"]; x, y, vx, vy = seg_pos(ck_pts, t)
        mv = math.hypot(vx, vy) > 0.05
        phi = p.advance(x, y)
        c = sstep(4.3, 4.8, t) * (1 - sstep(5.5, 5.95, t))
        pose = walk_pose(phi, 0.9) if mv else idle(t, 2.0, 0.015)
        if c > 0.01:
            pose = crouch_pose(c, idle(t, 0.0, 0.0))
            reach = sstep(4.7, 5.0, t) * (1 - sstep(5.2, 5.5, t))
            pose.update(arm("R", (0.2, 0.55, -0.7), 0.7 * c + 0.4 * reach, (0.0, 1.0, 0.2))); pose.update(arm("L", (0.2, 0.5, -0.8), 0.8, (0.0, 1.0, 0.2)))
        hz = HIP_Z - 0.46 * c if c > 0.01 else (walk_hz(phi, 0.9) if mv else HIP_Z)
        hd = heading(vx, vy) if mv else (math.pi / 2)
        carry = t > 5.9
        if carry and mv: pose.update(arm("R", (0.25, 0.35, -0.75), 1.3, (0.0, 1.0, 0.2)))
        p.key(f, x, y, hd, hz, pose)
        if t < 4.9: pass
        elif t < 5.9:
            u = sstep(4.9, 5.9, t); chR.location = (lerp(0.66, x - 0.45, u), lerp(JET_Y0 - 1.25 + 0.38, y, u), lerp(0.0, 0.2, u))
        else:
            chR.location = (x - 0.25 * math.cos(hd), y, 0.45)
        chR.keyframe_insert("location", frame=f)
        # ---------------- nose tech: kneels with the tablet, then pulls the left chock and walks clear
        p = ppl["nose"]; x, y, vx, vy = seg_pos(nz_pts, t); mv = math.hypot(vx, vy) > 0.05
        phi = p.advance(x, y)
        kneel = sstep(0.0, 0.6, t) * (1 - sstep(2.6, 3.2, t))
        c2 = sstep(5.3, 5.8, t) * (1 - sstep(6.4, 6.85, t))
        pose = walk_pose(phi, 1.0) if mv else idle(t, 1.0, 0.01)
        pose = crouch_pose(max(kneel * 0.85, c2), pose) if (kneel > 0.01 or c2 > 0.01) else pose
        if kneel > 0.5 and not mv:
            pose.update(arm("R", (0.25, 0.5, -0.8), 1.15 + 0.1 * math.sin(t * 2.0), (0.0, 1.0, 0.2))); pose.update(arm("L", (0.2, 0.5, -0.8), 1.0, (0.0, 1.0, 0.2))); pose["head"] = (0.25, 0, 0.3 * math.sin(t * 0.8))
        if c2 > 0.01: pose.update(arm("R", (0.2, 0.55, -0.7), 0.6, (0.0, 1.0, 0.2))); pose.update(arm("L", (0.2, 0.5, -0.8), 0.8, (0.0, 1.0, 0.2)))
        hz = HIP_Z - 0.46 * max(kneel * 0.85, c2) if (kneel > 0.01 or c2 > 0.01) else (walk_hz(phi, 1.0) if mv else HIP_Z)
        hd = heading(vx, vy) if mv else -math.pi / 2
        if mv and t > 6.9: pose.update(arm("R", (0.25, 0.35, -0.75), 1.3, (0.0, 1.0, 0.2)))
        p.key(f, x, y, hd, hz, pose)
        if t < 5.8: chL.location = (-0.66, JET_Y0 - 1.25 + 0.38, 0.0)
        elif t < 6.9: u = sstep(5.8, 6.9, t); chL.location = (lerp(-0.66, x + 0.4, u), lerp(JET_Y0 - 1.25 + 0.38, y, u), lerp(0, 0.2, u))
        else: chL.location = (x + 0.25, y, 0.45)
        chL.keyframe_insert("location", frame=f)
        # ---------------- cable crew: unplugs the ground power lead and walks it back to the cart
        p = ppl["cb"]; x, y, vx, vy = seg_pos(cb_pts, t); mv = math.hypot(vx, vy) > 0.05
        phi = p.advance(x, y)
        lean = sstep(0.5, 1.0, t) * (1 - sstep(1.7, 2.1, t))
        pose = walk_pose(phi, 0.85) if mv else idle(t, 3.0, 0.01)
        if lean > 0.01 and not mv:
            pose.update(arm("R", (0.2, 0.7, -0.5), 0.4 + 0.5 * lean, (0.0, 1.0, 0.3))); pose["spine"] = (0.25 * lean, 0, 0); pose["head"] = (0.2, 0, 0)
        if mv: pose.update(arm("R", (0.2, 0.4, -0.75), 1.1, (0.0, 1.0, 0.2))); pose.update(arm("L", (0.2, 0.3, -0.8), 1.2, (0.0, 1.0, 0.2)))
        if t > 5.9 and not mv:
            pose.update(arm("R", (0.2, 0.6, -0.6), 1.3, (0.0, 1.0, 0.3))); pose.update(arm("L", (0.2, 0.5, -0.7), 1.3, (0.0, 1.0, 0.3)))
        hd = heading(vx, vy) if mv else (math.pi / 2 if t < 3 else math.pi)
        p.key(f, x, y, hd, (walk_hz(phi, 0.85) if mv else HIP_Z - 0.12 * lean), pose)
        cable_hand[f] = (x, y, hd, mv)
        # ---------------- ladder tech: works at the intake, then carries the ladder off
        p = ppl["lad"]; x, y, vx, vy = seg_pos(lad_pts, t); mv = math.hypot(vx, vy) > 0.05
        phi = p.advance(x, y)
        onlad = 1 - sstep(4.8, 5.2, t)
        zlad = 0.8 * onlad
        pose = walk_pose(phi, 1.0) if mv else idle(t, 4.0, 0.01)
        if onlad > 0.5 and not mv:
            pose["spine"] = (0.4, 0, 0)
            pose.update(arm("R", (0.25, 0.8, 0.3), 1.0 + 0.1 * math.sin(t * 2.4), (0.0, 1.0, 0.5))); pose.update(arm("L", (0.25, 0.75, 0.0), 1.0 + 0.15 * math.sin(t * 1.6), (0.0, 1.0, 0.4))); pose["head"] = (0.3, 0, 0)
        if mv: pose.update(arm("L", (0.2, 0.35, -0.8), 1.2, (0.0, 1.0, 0.2)))
        hd = heading(vx, vy) if mv else -math.pi / 2
        p.key(f, x, y, hd, (walk_hz(phi, 1.0) if mv else HIP_Z), pose, z=zlad)
        if t < 5.5: lad.location = (-1.55, -19.0, 0.0)
        else: lad.location = (x - 0.5, y, 0.45 if mv else 0.0)
        lad.keyframe_insert("location", frame=f)
        lad.rotation_euler[2] = 0.0 if t < 5.5 else lerp(0.0, 1.57, sstep(5.5, 6.2, t)); lad.keyframe_insert("rotation_euler", frame=f)
        # ---------------- engine tech: stands clear behind the jet, thumbs up as the engine lights
        p = ppl["eng"]
        e = sstep(7.2, 7.9, t) * (1 - sstep(9.6, 10.2, t))
        pose = idle(t, 5.0, 0.012)
        th = {**arm("R", (0.2, 0.7, 0.65), 1.4, (0.0, 1.0, 0.1)), "head": (0.0, 0, 0.0)}
        pose = blend(pose, th, e) if e > 0 else pose
        p.key(f, -4.6, -31.5, math.radians(40), HIP_Z, pose)
        # ---------------- bench + cart techs (background life)
        p = ppl["bench"]; w2 = math.sin(t * 2.6)
        pose = idle(t, 6.0, 0.005)
        pose.update(arm("R", (0.2, 0.6, -0.7), 1.0 + 0.2 * w2, (0.0, 1.0, 0.3))); pose.update(arm("L", (0.2, 0.5, -0.8), 1.2, (0.0, 1.0, 0.3))); pose.update({"spine": (0.3, 0, 0), "head": (0.3, 0, 0)})
        p.key(f, -12.0, HY0 + 1.9, math.pi, HIP_Z, pose)
        p = ppl["cart"]
        pose = idle(t, 7.0, 0.005)
        pose.update(arm("L", (0.2, 0.7, -0.6), 1.0 + 0.1 * math.sin(t * 1.9), (0.0, 1.0, 0.3))); pose.update({"spine": (0.3, 0, 0), "head": (0.3, 0, 0)})
        p.key(f, -16.0, -34.3, 0.0, HIP_Z, pose)
    return ppl, cable_hand

def animate_cable(cable_hand):
    """Ground power lead: GPU cart -> plug at the belly; the cable crew carries the plug end back to the cart and coils it."""
    cu = bpy.data.curves.new("PowerCable", "CURVE"); cu.dimensions = "3D"; cu.bevel_depth = 0.032; cu.bevel_resolution = 3
    sp = cu.splines.new("NURBS"); NP = 10; sp.points.add(NP - 1); sp.order_u = 4; sp.use_endpoint_u = True
    ob = bpy.data.objects.new("PowerCable", cu); link(ob); cu.materials.append(pbr("CableOrange", (0.9, 0.3, 0.02), 0.5, 0.0))
    S = Vector((7.2 - 0.1, -23.0 - 0.5, 0.2)); plug = Vector((0.45, -19.7, 0.55))
    for f in range(F0, F1 + 1, 3):
        t = (f - 1) / FPS - TS
        hx, hy, hd, mv = cable_hand[f]
        if t < 1.8: E = plug; slack = 0.4
        elif t < 5.9:
            E = Vector((hx + 0.25, hy + 0.1, 0.85 if t < 3.0 else 0.7)); slack = 0.5
            E = plug.lerp(E, sstep(1.8, 2.4, t))
        else: E = Vector((hx + 0.2, hy, 0.7)); slack = 0.0
        for i in range(NP):
            u = i / (NP - 1)
            p = S.lerp(E, u)
            p.z = max(0.045, lerp(S.z, E.z, u ** 1.5))
            side = math.sin(u * math.pi) * slack * 1.4
            p.x += side * 0.8; p.y += math.sin(u * 6.28 + 1.0) * slack * 0.5
            if t >= 5.9:
                a = u * 4.0 * math.pi; r = 0.3 + 0.2 * (1 - u)
                p = Vector((6.15 + math.cos(a) * r, -22.7 + math.sin(a) * r, 0.05 + 0.03 * u)) if u > 0.25 else p
            sp.points[i].co = (p.x, p.y, p.z, 1.0)
            sp.points[i].keyframe_insert("co", frame=f)

# ------------------------------------------------------------------------------------------------ cameras
def ease_pos(keys, t):
    if t <= keys[0][0]: return Vector(keys[0][1])
    for (t0, p0), (t1, p1) in zip(keys[:-1], keys[1:]):
        if t <= t1:
            u = (t - t0) / (t1 - t0); u = u * u * (3 - 2 * u) * 0.35 + u * 0.65       # mostly linear with soft starts
            return Vector(p0).lerp(Vector(p1), u)
    return Vector(keys[-1][1])

T_A, T_B, T_CUT1, T_CUT2 = 2.0, 7.0, 7.0, 12.1       # real time: behind-the-jet (dark) | front of the jet (light pours in) | engine close-up | wide rollout
T_D2, T_D3, T_D4 = 16.2, 18.4, 19.8                      # wheel shot ends | tracking along the fuselage ends | brief crew close-up ends -> last shot: the jet rolls away into the light
def build_cameras():
    # A: behind the jet in the dark hangar, the doors at the far end sliding open, the jet a silhouette against the first sliver of warm light
    camA_keys = [(0.0, (-1.3, -34.6, 1.15)), (T_A, (-1.1, -33.4, 1.2))]
    tgtA_keys = [(0.0, (0.0, -3.0, 2.4)), (T_A, (0.0, -3.0, 2.2))]
    # B: close-up of the nose / cockpit / intake from the sun side, slow push-in; the door light sweeps in onto it
    camB_keys = [(T_A, (-1.9, -12.2, 0.85)), (T_B, (-1.1, -13.4, 1.0))]
    tgtB_keys = [(T_A, (0.0, -16.3, 1.15)), (T_B, (0.0, -16.2, 1.25))]
    cam2_keys = [(T_CUT1, (-2.35, -28.0, 0.95)), (T_CUT1 + 2.7, (-2.1, -27.5, 1.0)), (T_CUT2, (-1.8, -26.8, 1.05))]          # engine: rear three-quarter, creeping in
    camW_keys = [(T_CUT2, (1.5, -14.0, 0.30)), (T_D2, (1.3, -13.3, 0.36))]                     # wheels: camera ~0.3 m above the floor, wide lens, wheels roll right past
    camR_keys = [(T_D4, (-1.0, -14.0, 1.25)), (F1 / FPS + 0.5, (-1.0, -10.5, 1.45))]            # last shot: behind the jet, slowly pushing in while it rolls away
    def mkcam(name, lens, fstop):
        cd = bpy.data.cameras.new(name); cd.lens = lens; cd.sensor_width = 36; cd.clip_start = 0.1; cd.clip_end = 40000
        cd.dof.use_dof = True; cd.dof.aperture_fstop = fstop
        co = link(bpy.data.objects.new(name, cd)); return co
    cA, cB, c2, cW, cL, cC, cR = mkcam("CamBehind", 30, 2.8), mkcam("CamFront", 40, 2.8), mkcam("CamEngine", 55, 3.2), mkcam("CamWheels", 18, 8.0), mkcam("CamAlong", 28, 5.6), mkcam("CamCrew", 42, 2.8), mkcam("CamAway", 55, 5.6)
    cams = (cA, cB, c2, cW, cL, cC, cR)
    tg = [empty("Tgt" + c.name[3:]) for c in cams]
    mar = bpy.data.objects["Marshaller"]
    def key(c, t_, loc, tgt, foc):
        c.location = loc; t_.location = tgt
        c.keyframe_insert("location", frame=f); t_.keyframe_insert("location", frame=f)
        c.data.dof.focus_distance = max(0.4, (Vector(tgt) - Vector(loc)).length); c.data.dof.keyframe_insert("focus_distance", frame=f)
    for f in range(F0, F1 + 1):
        tr = (f - 1) / FPS; jy = jy_c(tr - TS)
        if tr < T_A:
            key(cA, tg[0], ease_pos(camA_keys, tr), ease_pos(tgtA_keys, tr), 0)
        if T_A - 0.1 <= tr < T_B:
            key(cB, tg[1], ease_pos(camB_keys, tr), ease_pos(tgtB_keys, tr), 0)
        if T_CUT1 - 0.1 <= tr < T_CUT2:
            nz = Vector((0.0, jy + XN - 0.12, 1.27 + AXZ))
            key(c2, tg[2], ease_pos(cam2_keys, tr), nz + Vector((0.0, 0.25, 0.0)), 0)
        if T_CUT2 - 0.1 <= tr < T_D2:
            u = sstep(14.2, 15.8, tr)                                                                     # look at the nose wheel, then follow the main wheels
            key(cW, tg[3], ease_pos(camW_keys, tr), (0.15, jy + lerp(1.425, -1.25, u), 0.40), 0)
        if T_D2 - 0.1 <= tr < T_D3:
            u = sstep(T_D2, T_D3, tr)                                                                     # tracks along the fuselage, from the nose back toward the tail
            key(cL, tg[4], (4.5, jy + lerp(3.4, -3.2, u), 0.85), (0.0, jy + lerp(1.8, -2.4, u), 1.25), 0)
        if T_D3 - 0.1 <= tr < T_D4:
            sc.frame_set(f); pw = mar.matrix_world.translation.copy()
            key(cC, tg[5], pw + Vector((-0.5, -3.1, 0.45)), pw + Vector((0.7, 0.0, 1.45)), 0)
        if tr >= T_D4 - 0.1:
            key(cR, tg[6], ease_pos(camR_keys, tr), (0.0, jy - 0.6, 1.5), 0)
    for c, tgt in zip(cams, tg):
        tc = c.constraints.new("TRACK_TO"); tc.target = tgt; tc.track_axis = "TRACK_NEGATIVE_Z"; tc.up_axis = "UP_Y"
    for n, fr, cm in (("behind", F0, cA), ("front", int(T_A * FPS) + 1, cB), ("engine", int(T_CUT1 * FPS) + 1, c2), ("wheels", int(T_CUT2 * FPS) + 1, cW),
                      ("along", int(T_D2 * FPS) + 1, cL), ("crew", int(T_D3 * FPS) + 1, cC), ("away", int(T_D4 * FPS) + 1, cR)):
        mk = sc.timeline_markers.new(n, frame=fr); mk.camera = cm
    sc.camera = cA
    return c2, cR

def scene_look(c2, cR):
    """Per-frame look, driven from a frame handler: dark hangar at first (work lamps come up before the engine shot), a dramatic low exposure + two shaped lights
    for the engine close-up, and the exported plume axis for shimmer_post.py."""
    f0, f1 = int(T_CUT1 * FPS) + 1, int(T_CUT2 * FPS)
    lamps = []
    for nm, col, loc, en, sz in (("EngRim", (0.55, 0.7, 1.0), (-1.2, -29.5, 3.4), float(arg("--rim", 12000)), 1.2), ("EngWarm", (1.0, 0.62, 0.35), (2.6, -27.6, 0.35), float(arg("--warm", 9000)), 0.8)):
        ld = bpy.data.lights.new(nm, "AREA"); ld.color = col; ld.size = sz; ld.energy = 0
        lo = link(bpy.data.objects.new(nm, ld)); lo.location = loc
        d = (Vector((0.0, -25.0, 1.2)) - Vector(loc)); lo.rotation_euler = d.to_track_quat("-Z", "Y").to_euler()
        lamps.append((ld, en))
    rim_ld = bpy.data.lights.new("StageRim", "AREA"); rim_ld.color = (0.7, 0.82, 1.0); rim_ld.size = 3.0; rim_ld.energy = 0; rim_ld.spread = math.radians(80)
    rim_o = link(bpy.data.objects.new("StageRim", rim_ld)); rim_o.location = (0.0, -32.0, 5.5); rim_o.rotation_euler = (Vector((0.0, -12.0, 1.5)) - rim_o.location).to_track_quat("-Z", "Y").to_euler()
    RIM_E = float(arg("--stagerim", 0))               # no light from the back of the hangar
    hang = [(o.data, o.data.energy) for o in bpy.data.objects if o.name.startswith("Lamp") and o.type == "LIGHT"]
    emis = []
    for mn in ("LampEmit", "TubeEmit"):
        m = bpy.data.materials.get(mn)
        for n_ in (m.node_tree.nodes if m else []):
            if n_.type == "EMISSION": emis.append((n_, n_.inputs[1].default_value))
    expo_eng = -0.3 - float(arg("--eng-expo", 3.0)); expo_norm = float(arg("--exposure", -0.7)); dark = float(arg("--dark", 0.035))
    def shot_look(scene, *a_):
        fr = scene.frame_current; tr = (fr - 1) / FPS
        on = f0 <= fr <= f1
        scene.view_settings.exposure = expo_eng if on else expo_norm
        for ld, en in lamps: ld.energy = en if on else 0.0
        lf = dark                                                                            # work lamps stay dim: the only bright source is the sunrise through the front doors
        if tr >= T_B: rim_ld.energy = 0.0 if tr < T_CUT2 - 0.1 else RIM_E                        # cool rim: off for the engine shot; before that door_light() eases it in
        for ld, en in hang: ld.energy = en * lf
        for n_, v in emis: n_.inputs[1].default_value = v * lf
    sun_ld = bpy.data.lights["Sun"]; SUN_E = float(arg("--sun", 5.0))
    hz_nodes = [n_ for n_ in bpy.data.materials["HazeDoor"].node_tree.nodes if n_.type == "VOLUME_SCATTER"]; HZ_D = float(arg("--haze", 0.0008))
    def door_light(scene, *a_):
        tr = (scene.frame_current - 1) / FPS
        w = door_open(tr) ** 0.7                                      # light strength follows the door-open fraction (the leaf edges also cast the moving shadow)
        sun_ld.energy = SUN_E * w
        for n_ in hz_nodes: n_.inputs["Density"].default_value = HZ_D * w
        if tr < T_CUT2 - 0.1: rim_ld.energy = RIM_E * w * (1.0 if tr >= T_A - 0.1 or True else 0.0)
    bpy.app.handlers.frame_change_pre.append(door_light)
    bpy.app.handlers.frame_change_pre.append(shot_look)
    shot_look(sc)
    # screen-space heat distortion parameters for shimmer_post.py: the plume axis projected into the camera, per frame
    from bpy_extras.object_utils import world_to_camera_view
    import json
    out = {}
    for f in list(range(f0, f1 + 1)) + list(range(int(T_D4 * FPS) + 1, F1 + 1)):
        sc.frame_set(f); t = (f - 1) / FPS - TS; jy = jy_c(t)
        cam = c2 if f <= f1 else cR; pts = []
        fpx = cam.data.lens / cam.data.sensor_width * W
        for s_ in (0.35, 0.8, 1.4, 2.1, 2.9, 3.8, 4.8):
            P = Vector((0.0, jy + XN - s_, 1.27 + AXZ + 0.06 * s_))
            u = world_to_camera_view(sc, cam, P); r = 0.10 + 0.11 * s_
            z = max(0.05, u.z); pts.append([u.x * W, (1.0 - u.y) * H, r * fpx / z, s_])
        out[f] = {"amt": heat_amt(t), "pts": pts}
    json.dump(out, open(os.path.join(HERE, "shimmer_params.json"), "w"))

DOOR_T0, DOOR_DUR = 0.3, 9.6
def door_open(t):
    return sstep(DOOR_T0, DOOR_T0 + DOOR_DUR, t)                      # 0 closed .. 1 fully open: slow (9.6 s), the same curve drives the leaves and the light

def animate_doors():
    for name, sgn in (("DoorLeafL", -1), ("DoorLeafR", 1)):
        d = bpy.data.objects[name]
        for f in range(F0, F1 + 1):
            t = (f - 1) / FPS
            u = door_open(t)
            d.location.x = sgn * lerp(7.0, 21.2, u); d.keyframe_insert("location", index=0, frame=f)

# ------------------------------------------------------------------------------------------------ main
def main():
    build_world()
    build_hangar(); build_props(); build_exterior()
    # clean air everywhere except a sunlit haze zone behind the doors: crisp shafts without a milky veil
    volume_box("HazeAll", (0, HY0 / 2, 8.5), (2 * HX - 0.4, -HY0 - 0.4, 17.0), 0.0006, aniso=0.6, col=(0.9, 0.93, 1.0))
    volume_box("HazeDoor", (0, -13.0, 7.0), (2 * HX - 0.4, 28.0, 14.0), float(arg("--haze", 0.0008)), aniso=0.6, col=(1.0, 0.92, 0.8))
    volume_box("HazeOutside", (0, 40.0, 14.0), (160.0, 160.0, 28.0), 0.0005, aniso=0.6, col=(1.0, 0.86, 0.7))
    root, body, parts, EX = build_jet()
    if "--measure" in argv:
        import numpy as _np
        mw = body.matrix_world; vs = _np.array([tuple(mw @ v.co) for v in body.data.vertices])      # world (jet root at origin: x = -Y_model...) -> report in body-local instead
        bi = body.matrix_world.inverted(); loc = _np.array([tuple(bi @ Vector(v)) for v in vs])
        print("BODY bbox local x", loc[:, 0].min().round(3), loc[:, 0].max().round(3), "y", loc[:, 1].min().round(3), loc[:, 1].max().round(3), "z", loc[:, 2].min().round(3), loc[:, 2].max().round(3))
        for x0 in (XN, XN + 0.15, XN + 0.3, XN + 0.5, XN + 0.8, XN + 1.2, XN + 1.8, XN + 2.5):
            m_ = (loc[:, 0] >= x0 - 0.05) & (loc[:, 0] <= x0 + 0.05)
            if m_.any(): print("SLAB x=%.2f  y[%.3f,%.3f] z[%.3f,%.3f]  halfwidth %.3f halfheight %.3f" % (x0, loc[m_, 1].min(), loc[m_, 1].max(), loc[m_, 2].min(), loc[m_, 2].max(), (loc[m_, 1].max() - loc[m_, 1].min()) / 2, (loc[m_, 2].max() - loc[m_, 2].min()) / 2))
        for x0 in (XN, XN + 0.1, XN + 0.25, XN + 0.5, XN + 0.9):
            m_ = (loc[:, 0] >= x0 - 0.06) & (loc[:, 0] <= x0 + 0.06) & (_np.abs(loc[:, 1]) < 1.0)
            ang = _np.degrees(_np.arctan2(loc[m_, 2] - AXZ, loc[m_, 1])); rad = _np.hypot(loc[m_, 1], loc[m_, 2] - AXZ); row = []
            for a0 in range(-180, 180, 30):
                mm = (ang >= a0) & (ang < a0 + 30); row.append("%d:%s" % (a0, ("%.2f" % rad[mm].min()) if mm.any() else "-"))
            print("RAD(min radius of skin verts per 30deg sector, |y|<1) x=%.2f" % x0, " ".join(row))
        m_ = (loc[:, 0] > 0.0) & (loc[:, 0] < 1.0); print("WING max |y| near x 0..1:", abs(loc[m_, 1]).max().round(2))
        for k, o in parts.items():
            print("PART", k, tuple(round(c, 2) for c in (root.matrix_world.inverted() @ o.matrix_world.translation)))
        return
    if "--check-petals" in argv:
        check_petals(EX); return
    for ms_ in body.data.materials:                                 # painted skin: less mirror-like so the low sun actually models the nose and canopy
        if ms_ and ms_.use_nodes:
            for n_ in ms_.node_tree.nodes:
                if n_.type == "BSDF_PRINCIPLED" and n_.inputs["Metallic"].default_value > 0.4 and not n_.inputs["Metallic"].is_linked:
                    n_.inputs["Metallic"].default_value = float(arg("--skinmetal", 0.3))
                    if not n_.inputs["Roughness"].is_linked: n_.inputs["Roughness"].default_value = max(n_.inputs["Roughness"].default_value, 0.4)
    animate_jet(root, body, parts, EX)
    ppl, cable_hand = animate_people()
    animate_cable(cable_hand)
    animate_doors()
    c2, cR = build_cameras()
    sc.frame_start, sc.frame_end = F0, F1; sc.render.fps = FPS
    sc.render.resolution_x, sc.render.resolution_y = W, H; sc.render.resolution_percentage = 100
    sc.render.engine = "BLENDER_EEVEE"
    ee = sc.eevee
    ee.taa_render_samples = SAMPLES
    ee.use_raytracing = True
    ee.ray_tracing_options.resolution_scale = arg("--rtscale", "2")
    ee.ray_tracing_options.use_denoise = True
    ee.use_shadows = True; ee.shadow_pool_size = "1024"
    ee.shadow_ray_count = 2; ee.shadow_step_count = 8
    ee.volumetric_tile_size = arg("--voltile", "2"); ee.volumetric_samples = 96; ee.use_volumetric_shadows = True; ee.volumetric_shadow_samples = 24
    ee.volumetric_start = 0.1; ee.volumetric_end = 90.0; ee.use_volume_custom_range = True
    ee.light_threshold = 0.005
    ee.gi_cubemap_resolution = "256"; ee.gi_irradiance_pool_size = "16"
    if "--lowmem" in argv:
        ee.shadow_pool_size = "1024"; ee.gi_cubemap_resolution = "128"; ee.volumetric_samples = 48           # keep VRAM small: the PC is shared with game builds
    sc.view_settings.view_transform = "AgX"
    print("LOOKS", [l.identifier for l in sc.view_settings.bl_rna.properties["look"].enum_items])
    for lk in ("AgX - Medium High Contrast", "Medium High Contrast", "AgX - High Contrast", "High Contrast"):
        try: sc.view_settings.look = lk; break
        except Exception: pass
    sc.view_settings.exposure = float(arg("--exposure", -0.7))
    try:
        sc.view_settings.use_curve_mapping = True
        cm = sc.view_settings.curve_mapping; cv = cm.curves[3]
        for i, (x, y) in enumerate([(0.0, 0.0), (0.25, 0.13), (0.5, 0.5), (0.78, 0.9), (1.0, 1.0)]):
            if i < len(cv.points): cv.points[i].location = (x, y)
            else: cv.points.new(x, y)
        cm.update()
    except Exception as e:
        print("CURVE FAIL", e)
    sc.render.image_settings.file_format = "PNG"; sc.render.image_settings.color_depth = "8"
    sc.render.filepath = os.path.join(FRAMES_DIR, "f_")
    sc.render.use_motion_blur = "--nomblur" not in argv
    sc.render.motion_blur_shutter = 0.35
    scene_look(c2, cR)
    print('JOINT_CHECK bad poses:', len(JOINT_BAD), JOINT_BAD[:6])
    if "--nocomp" not in argv: setup_compositor()
    if "--raycheck" in argv:                                      # is the nose in direct sun? ray from points on the nose toward the sun, per frame
        dg = bpy.context.evaluated_depsgraph_get(); sdir = sun_dir()
        for f in range(50, 241, 10):
            sc.frame_set(f); dg = bpy.context.evaluated_depsgraph_get(); row = []
            for dx, dz in ((-0.25, 0.0), (0.0, 0.0), (0.25, 0.0), (0.0, 0.25)):
                o = Vector((dx, jy_c((f - 1) / FPS - TS) + 4.15 + 0.03, 1.27 - 0.02 + dz))
                org_ = o; res_ = "sun"
                for _ in range(6):
                    rc = sc.ray_cast(dg, org_, sdir, distance=200.0)
                    if not rc[0]: break
                    if rc[4].name.startswith("Haze"): org_ = rc[1] + sdir * 0.01; continue
                    res_ = "%s@%.1f,%.1f,%.1f" % (rc[4].name, *rc[1]); break
                row.append(res_)
            print("RAYCHECK frame", f, "t=%.2f" % ((f - 1) / FPS), "door_open=%.2f" % door_open((f - 1) / FPS), row)
    if "--save-blend" in argv:
        bpy.ops.wm.save_as_mainfile(filepath=os.path.join(HERE, "halcyon_rollout.blend"))
    if "--stills" in argv:
        import time
        od = arg("--out", FRAMES_DIR); os.makedirs(od, exist_ok=True)
        for fr in [int(x) for x in arg("--stills", "1").split(",")]:
            t0 = time.time(); sc.frame_set(fr); sc.render.filepath = os.path.join(od, f"s{fr}.png")
            if "--person" in argv:                                    # debug close-up of one crew member: --person Marshaller --az 0 --dist 3.2
                pob = bpy.data.objects[arg("--person", "Marshaller")]; pw = pob.matrix_world.translation.copy()
                fw = pob.matrix_world.to_3x3() @ Vector((0, 1, 0)); az = math.radians(float(arg("--az", 0)))
                dv = Matrix.Rotation(az, 3, "Z") @ fw.normalized() * float(arg("--dist", 3.0))
                if "--dbgcam" not in bpy.data.objects:
                    cdd = bpy.data.cameras.new("--dbgcam"); cdd.lens = 40; cdd.dof.use_dof = False; dco = link(bpy.data.objects.new("--dbgcam", cdd))
                dco = bpy.data.objects["--dbgcam"]; dco.location = pw + dv + Vector((0, 0, float(arg("--camz", 1.25)))); tgt_ = pw + Vector((0, 0, float(arg("--tgtz", 1.15))))
                dco.data.lens = float(arg("--lens", 40))
                if "--dbglight" in argv:
                    kl = bpy.data.lights.new("dbgkey", "AREA"); kl.energy = float(arg("--dbglight", 400)); kl.size = 2.0; ko = link(bpy.data.objects.new("dbgkey", kl)); ko.location = pw + Matrix.Rotation(az + 0.7, 3, "Z") @ fw.normalized() * 2.5 + Vector((0, 0, 2.6)); ko.rotation_euler = (pw + Vector((0, 0, 1.4)) - ko.location).to_track_quat("-Z", "Y").to_euler()
                dco.rotation_euler = (tgt_ - dco.location).to_track_quat("-Z", "Y").to_euler(); sc.camera = dco; sc.render.use_motion_blur = False
                for mk_ in list(sc.timeline_markers): sc.timeline_markers.remove(mk_)
            bpy.ops.render.render(write_still=True); print("STILL", fr, round(time.time() - t0, 1), "s")
    if "--anim" in argv:
        os.makedirs(FRAMES_DIR, exist_ok=True)
        sc.render.use_overwrite = "--resume" not in argv          # --resume: skip frames already on disk
        bpy.ops.render.render(animation=True)


def setup_compositor():
    """Bloom + a touch of vignette and film-ish grade. Best effort across Blender versions."""
    try:
        sc.use_nodes = True
    except Exception:
        pass
    try:
        grp = getattr(sc, "compositing_node_group", None)
        if grp is None:
            grp = bpy.data.node_groups.new("Comp", "CompositorNodeTree"); sc.compositing_node_group = grp
        nt = grp
        nt.nodes.clear()
        rl = nt.nodes.new("CompositorNodeRLayers")
        gl = nt.nodes.new("CompositorNodeGlare")
        names = [i.name for i in gl.inputs]
        print("GLARE INPUTS", names)
        for n_, v_ in (("Type", "Fog Glow"), ("Quality", "High"), ("Threshold", 1.2), ("Strength", 0.55), ("Size", 0.6), ("Mix", -0.6), ("Smoothness", 0.5)):
            if n_ in gl.inputs:
                try: gl.inputs[n_].default_value = v_
                except Exception as e: print("glare", n_, e)
        if hasattr(gl, "glare_type"): gl.glare_type = "FOG_GLOW"
        nt.links.new(rl.outputs["Image"], gl.inputs["Image"])
        g2 = nt.nodes.new("CompositorNodeGlare")                                   # subtle horizontal anamorphic streak on the brightest highlights
        for n_, v_ in (("Type", "Streaks"), ("Quality", "High"), ("Threshold", 2.2), ("Strength", 0.35), ("Size", 0.9), ("Mix", -0.2), ("Streaks", 2), ("Streaks Angle", 0.0), ("Fade", 0.92), ("Color Modulation", 0.25), ("Saturation", 0.8), ("Tint", (0.6, 0.75, 1.0, 1.0))):
            if n_ in g2.inputs:
                try: g2.inputs[n_].default_value = v_
                except Exception as e: print("glare2", n_, e)
        nt.links.new(gl.outputs["Image"] if "Image" in [o.name for o in gl.outputs] else gl.outputs[0], g2.inputs["Image"])
        gl = g2
        out_name = "Image" if "Image" in [o.name for o in gl.outputs] else gl.outputs[0].name
        comp = nt.nodes.new("NodeGroupOutput") if False else nt.nodes.new("CompositorNodeComposite") if hasattr(bpy.types, "CompositorNodeComposite") else None
        if comp is None:
            if "Image" not in [i.name for i in nt.interface.items_tree] if hasattr(nt, "interface") else True:
                nt.interface.new_socket("Image", in_out="OUTPUT", socket_type="NodeSocketColor")
            comp = nt.nodes.new("NodeGroupOutput")
            nt.links.new(gl.outputs[out_name], comp.inputs[0])
        else:
            nt.links.new(gl.outputs[out_name], comp.inputs["Image"])
    except Exception as e:
        print("COMPOSITOR SETUP FAILED", repr(e))

main()
