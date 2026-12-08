"""TERRAIN RUN key art: Lauterbrunnen at golden hour, all five aircraft flying out of the valley at the camera.

Reproducible:  blender.exe -b --python build_key_art.py -- --out <png> [--w 3840 --h 2160 --samples 256 --pass beauty|mask|bg --no-aircraft --save-blend]
then           python post_key_art.py                 (speed blur, bloom, flare, grade, JPEG 4K + 1080)

Terrain: the real 20 m Lauterbrunnen DEM (Content/GroundTruthData/RadarFloor/real/lauterbrunnen_cwt_20000m_20m.fobhgt, USGS/Copernicus data
via Cesium ion; attribution on the screens that show this picture), shaded procedurally (rock / forest / alpine meadow / snow by slope and height).
Aircraft: the game's own meshes (HALCYON SM_Drone_FlightJet, PETREL SM_Drone_FlightWing, LANTERN SM_Drone_FriendlyISR + SM_Prop_Hex, WREN SM_Wren_Body + props,
ANTIPODE SM_Jet_Nightjar). The GLBs carry no colours, so the paint (greys, white, hi-vis orange, black) is authored here by material slot name.
Sizes and distances are art-directed (the small drones are scaled up) so the five read as a staggered formation.
No text, logos or UI. The Wall draws the title in the left half and the leaderboard top right, so the heroes sit centre and right.
"""
import bpy, bmesh, math, json, sys, random, struct, os
import numpy as np
from mathutils import Vector, Matrix, Euler

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))          # Unreal/GroundTruth
AC = os.path.join(ROOT, "ArtSource", "Aircraft")
DEM = os.path.join(ROOT, "Content", "GroundTruthData", "RadarFloor", "real", "lauterbrunnen_cwt_20000m_20m.fobhgt")

argv = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
def arg(n, d):
    return argv[argv.index(n) + 1] if n in argv else d
OUT = arg("--out", os.path.join(HERE, "render_beauty.png"))
W, H = int(arg("--w", 1280)), int(arg("--h", 720))
SAMPLES = int(arg("--samples", 48))
PASS = arg("--pass", "beauty")
NO_AIR = "--no-aircraft" in argv
SAVE_BLEND = "--save-blend" in argv

random.seed(7)
bpy.ops.wm.read_factory_settings(use_empty=True)
sc = bpy.context.scene

# ------------------------------------------------------------------------------------------------ terrain
def load_dem():
    raw = open(DEM, "rb").read()
    magic, cols, rows, west, south, east, north = struct.unpack_from("<8sIIdddd", raw)
    a = np.frombuffer(raw, dtype="<f4", offset=struct.calcsize("<8sIIdddd")).reshape(rows, cols)
    return a.astype(np.float32), (east - west) * 111320 * math.cos(math.radians((north + south) / 2)), (north - south) * 110574

dem, wm, hm = load_dem()
ROWS, COLS = dem.shape
DX, DY = wm / (COLS - 1), hm / (ROWS - 1)
COL0, ROW0 = 401, 432                                           # Lauterbrunnen village = world origin x/y
VEX = 1.25                                                      # vertical exaggeration (a little drama)

def resize2d(g, nh, nw, _unused, wl, smooth=True):
    """Bilinear (smoothstep-eased for noise) resample of g. With wl: g is a noise lattice, one cell = wl output pixels. Without: g spans the whole output."""
    gh, gw = g.shape
    if wl:
        yy = np.arange(nh, dtype=np.float32) / wl
        xx = np.arange(nw, dtype=np.float32) / wl
    else:
        yy = np.linspace(0, gh - 1, nh, dtype=np.float32)
        xx = np.linspace(0, gw - 1, nw, dtype=np.float32)
    y0 = np.floor(yy).astype(int); x0 = np.floor(xx).astype(int)
    fy = (yy - y0)[:, None]; fx = (xx - x0)[None, :]
    if smooth:
        fy = fy * fy * (3 - 2 * fy); fx = fx * fx * (3 - 2 * fx)
    y1 = np.minimum(y0 + 1, gh - 1); x1 = np.minimum(x0 + 1, gw - 1)
    y0 = np.minimum(y0, gh - 1); x0 = np.minimum(x0, gw - 1)
    a = g[y0][:, x0]; b = g[y0][:, x1]; c = g[y1][:, x0]; d = g[y1][:, x1]
    return (a * (1 - fx) + b * fx) * (1 - fy) + (c * (1 - fx) + d * fx) * fy

def fbm_field(shape, wavelengths_px, amps, seed, ridged=0.0):
    """Value-noise fBm on a (rows, cols) grid: random grids at each wavelength, bicubic-upsampled (PIL, float), summed. ridged 0..1 blends in sharp ridges."""
    rng = np.random.default_rng(seed)
    out = np.zeros(shape, np.float32)
    for wl, amp in zip(wavelengths_px, amps):
        gh, gw = int(shape[0] / wl) + 3, int(shape[1] / wl) + 3
        g = rng.random((gh, gw)).astype(np.float32)
        up = resize2d(g, shape[0], shape[1], gh - 3 + 1.0 if False else None, wl)
        up = up * 2.0 - 1.0
        if ridged > 0.0:
            r = 1.0 - np.abs(up)
            up = up * (1.0 - ridged) + (r * r * 2.0 - 1.0) * ridged
        out += up * amp
    return out

R0, R1, C0, C1 = 90, 930, 80, 740                               # the part of the DEM the camera can see (north end of the valley looking south)
UP = 2                                                          # DEM upsample (20 m -> 10 m)

def build_terrain():
    sub = dem[R0:R1, C0:C1]
    h, w = sub.shape
    big = resize2d(sub.astype(np.float32), (h - 1) * UP + 1, (w - 1) * UP + 1, None, None, smooth=False)
    gy, gx = np.gradient(big, DX / UP)
    slope = np.clip(np.hypot(gx, gy), 0, 3)                      # rise/run
    steep = np.clip((slope - 0.35) / 0.9, 0.0, 1.0)             # 0 meadow .. 1 cliff
    n1 = fbm_field(big.shape, [96, 48, 24, 12, 6, 3], [1.4, 1.0, 0.55, 0.3, 0.16, 0.08], 11, ridged=0.75)
    n2 = fbm_field(big.shape, [20, 10, 5], [1.0, 0.5, 0.25], 5)
    big = big + n1 * (8.0 + 48.0 * steep) + n2 * 2.5
    rows, cols = big.shape
    ys, xs = np.mgrid[0:rows, 0:cols]
    X = ((xs / UP + C0) - COL0) * DX
    Y = (ROW0 - (ys / UP + R0)) * DY
    Z = (big - 700.0) * VEX
    verts = np.stack([X, Y, Z], -1).reshape(-1, 3).astype(np.float32)
    me = bpy.data.meshes.new("Terrain")
    me.vertices.add(len(verts))
    me.vertices.foreach_set("co", verts.ravel())
    idx = np.arange(rows * cols).reshape(rows, cols)
    quads = np.stack([idx[:-1, :-1], idx[:-1, 1:], idx[1:, 1:], idx[1:, :-1]], -1).reshape(-1, 4)
    nf = len(quads)
    me.loops.add(nf * 4)
    me.loops.foreach_set("vertex_index", quads.ravel())
    me.polygons.add(nf)
    me.polygons.foreach_set("loop_start", np.arange(nf, dtype=np.int32) * 4)
    me.polygons.foreach_set("use_smooth", np.ones(nf, dtype=bool))
    me.update(calc_edges=True)
    me.flip_normals()
    ob = bpy.data.objects.new("Terrain", me)
    sc.collection.objects.link(ob)
    return ob

def nodes_new(mat):
    mat.use_nodes = True
    nt = mat.node_tree
    nt.nodes.clear()
    return nt

def N(nt, t, **kw):
    n = nt.nodes.new(t)
    for k, v in kw.items():
        if k == "loc":
            n.location = v
        else:
            setattr(n, k, v)
    return n

def mathn(nt, op, a=None, b=None, clamp=False):
    n = nt.nodes.new("ShaderNodeMath")
    n.operation = op
    n.use_clamp = clamp
    for i, v in ((0, a), (1, b)):
        if v is None:
            continue
        if isinstance(v, (int, float)):
            n.inputs[i].default_value = v
        else:
            nt.links.new(v, n.inputs[i])
    return n.outputs[0]

def maprange(nt, v, a0, a1, b0=0.0, b1=1.0, ease=False):
    n = nt.nodes.new("ShaderNodeMapRange")
    n.interpolation_type = "SMOOTHSTEP" if ease else "LINEAR"
    n.clamp = True
    n.inputs[1].default_value, n.inputs[2].default_value = a0, a1
    n.inputs[3].default_value, n.inputs[4].default_value = b0, b1
    nt.links.new(v, n.inputs[0])
    return n.outputs[0]

def terrain_material():
    mat = bpy.data.materials.new("Terrain")
    nt = nodes_new(mat)
    geo = N(nt, "ShaderNodeNewGeometry")
    sep = N(nt, "ShaderNodeSeparateXYZ")
    nt.links.new(geo.outputs["Normal"], sep.inputs[0])
    nz = sep.outputs[2]
    sepp = N(nt, "ShaderNodeSeparateXYZ")
    nt.links.new(geo.outputs["Position"], sepp.inputs[0])
    elev = mathn(nt, "ADD", sepp.outputs[2], 700.0 * 1.0)         # back to metres above sea level (roughly, VEX folded in below)
    def noise(scale, detail=6, rough=0.55, vec=None):
        n = N(nt, "ShaderNodeTexNoise", noise_dimensions="3D")
        n.inputs["Scale"].default_value = scale
        n.inputs["Detail"].default_value = detail
        n.inputs["Roughness"].default_value = rough
        nt.links.new(vec or geo.outputs["Position"], n.inputs["Vector"])
        return n.outputs["Fac"]
    nA = noise(0.0016, 7)           # large patches (~600 m)
    nB = noise(0.012, 6)            # ~80 m
    nC = noise(0.15, 5)             # ~6 m, grain
    nD = noise(1.6, 4)              # ~60 cm bump
    # slope: nz 1 flat .. 0 vertical. Rock where steep, with ragged edge
    nzj = mathn(nt, "ADD", nz, mathn(nt, "MULTIPLY", mathn(nt, "SUBTRACT", nB, 0.5), 0.35))
    rock = maprange(nt, nzj, 0.88, 0.62, 0.0, 1.0, True)       # 1 = rock
    snowline = mathn(nt, "ADD", 2900.0, mathn(nt, "MULTIPLY", mathn(nt, "SUBTRACT", nA, 0.5), 700.0))
    hz = mathn(nt, "MULTIPLY", elev, 1.0)
    snow_h = maprange(nt, mathn(nt, "SUBTRACT", hz, snowline), -120.0, 220.0, 0.0, 1.0, True)
    snow_slope = maprange(nt, mathn(nt, "ADD", nz, mathn(nt, "MULTIPLY", mathn(nt, "SUBTRACT", nC, 0.5), 0.3)), 0.40, 0.66, 0.0, 1.0, True)
    snow = mathn(nt, "MULTIPLY", snow_h, snow_slope)
    # forest: below ~1900 m, not too steep
    treeline = mathn(nt, "ADD", 1850.0, mathn(nt, "MULTIPLY", mathn(nt, "SUBTRACT", nA, 0.5), 600.0))
    forest_h = maprange(nt, mathn(nt, "SUBTRACT", hz, treeline), -250.0, 120.0, 1.0, 0.0, True)
    forest_blob = maprange(nt, nB, 0.22, 0.38, 0.0, 1.0, True)
    forest = mathn(nt, "MULTIPLY", mathn(nt, "MULTIPLY", forest_h, forest_blob), maprange(nt, nzj, 0.62, 0.8, 0.0, 1.0, True))
    meadow_h = maprange(nt, hz, 2450.0, 2100.0, 0.0, 1.0, True)

    def rgb(c):
        n = N(nt, "ShaderNodeRGB"); n.outputs[0].default_value = (*c, 1); return n.outputs[0]
    def mix(fac, a, b):
        n = N(nt, "ShaderNodeMix", data_type="RGBA")
        nt.links.new(fac, n.inputs[0]); nt.links.new(a, n.inputs[6]); nt.links.new(b, n.inputs[7])
        return n.outputs[2]
    # rock: warm grey-brown with strata-ish bands
    band = N(nt, "ShaderNodeTexNoise", noise_dimensions="3D")
    band.inputs["Scale"].default_value = 0.02; band.inputs["Detail"].default_value = 3
    mp = N(nt, "ShaderNodeMapping"); mp.inputs["Scale"].default_value = (1.0, 1.0, 9.0)
    nt.links.new(geo.outputs["Position"], mp.inputs[0]); nt.links.new(mp.outputs[0], band.inputs["Vector"])
    rock_c = mix(band.outputs["Fac"], rgb((0.09, 0.075, 0.065)), rgb((0.27, 0.24, 0.21)))
    rock_c = mix(maprange(nt, nC, 0.35, 0.7), rock_c, rgb((0.36, 0.33, 0.29)))
    grass_c = mix(maprange(nt, nB, 0.3, 0.7), rgb((0.10, 0.17, 0.035)), rgb((0.26, 0.27, 0.06)))
    forest_c = mix(maprange(nt, nC, 0.3, 0.7), rgb((0.008, 0.022, 0.009)), rgb((0.03, 0.055, 0.02)))
    snow_c = rgb((0.86, 0.90, 0.97))
    base = mix(meadow_h, rock_c, grass_c)                       # high flat ground = rock/scree, lower = meadow
    base = mix(maprange(nt, rock, 0.25, 0.65), base, rock_c)
    base = mix(forest, base, forest_c)
    base = mix(snow, base, snow_c)
    bsdf = N(nt, "ShaderNodeBsdfPrincipled")
    nt.links.new(base, bsdf.inputs["Base Color"])
    rough = mix(snow, rgb((0.9, 0.9, 0.9)), rgb((0.55, 0.55, 0.55)))
    bsdf.inputs["Roughness"].default_value = 0.88
    bump = N(nt, "ShaderNodeBump")
    bump.inputs["Strength"].default_value = 0.35
    bump.inputs["Distance"].default_value = 0.6
    nt.links.new(nD, bump.inputs["Height"])
    nt.links.new(bump.outputs[0], bsdf.inputs["Normal"])
    out = N(nt, "ShaderNodeOutputMaterial")
    nt.links.new(bsdf.outputs[0], out.inputs[0])
    return mat

# ------------------------------------------------------------------------------------------------ world: golden hour sky + valley haze
SUN_EL, SUN_AZ = float(arg("--sunel", 13.0)), float(arg("--sunaz", 30.0))         # elevation degrees; azimuth degrees clockwise from north (205 = south-south-west, ahead and to the right of a camera looking south)

def world():
    w = bpy.data.worlds.new("World")
    sc.world = w
    w.use_nodes = True
    nt = w.node_tree
    nt.nodes.clear()
    sky = N(nt, "ShaderNodeTexSky", sky_type="MULTIPLE_SCATTERING")
    sky.sun_elevation = math.radians(SUN_EL)
    sky.sun_rotation = math.radians((180.0 - SUN_AZ) % 360.0)   # Blender: rotation measured from +Y (north) counter-clockwise? corrected by test render
    sky.sun_size = math.radians(1.6)
    sky.sun_disc = False
    sky.sun_intensity = 1.0
    sky.air_density = 1.6
    sky.aerosol_density = 2.6
    sky.ozone_density = 1.0
    sky.altitude = 1500.0
    bg = N(nt, "ShaderNodeBackground")
    bg.inputs["Strength"].default_value = float(arg("--sky", 0.3))
    nt.links.new(sky.outputs[0], bg.inputs[0])
    out = N(nt, "ShaderNodeOutputWorld")
    nt.links.new(bg.outputs[0], out.inputs[0])
    if PASS != "mask":
        sun_lamp()
    if PASS != "mask" and "--novol" not in argv:
        haze_box()

def sun_vector():
    az, el = math.radians(SUN_AZ), math.radians(SUN_EL)
    return Vector((math.sin(az) * math.cos(el), math.cos(az) * math.cos(el), math.sin(el)))     # x east, y north, towards the sun

def sun_lamp():
    ld = bpy.data.lights.new("Sun", "SUN")
    ld.energy = float(arg("--sun", 6.0))
    ld.color = (1.0, 0.60, 0.30)
    ld.angle = math.radians(1.2)
    lo = bpy.data.objects.new("Sun", ld)
    sc.collection.objects.link(lo)
    lo.rotation_euler = (-sun_vector()).to_track_quat("-Z", "Y").to_euler()

def haze_box():
    """Valley haze: a big box of scattering volume around the scene (a world volume rendered black here), thicker low down."""
    bm = bmesh.new()
    bmesh.ops.create_cube(bm, size=1.0)
    me = bpy.data.meshes.new("HazeBox"); bm.to_mesh(me); bm.free()
    ob = bpy.data.objects.new("HazeBox", me)
    sc.collection.objects.link(ob)
    ob.scale = (40000.0, 40000.0, 9000.0)
    ob.location = (0, 0, 2500.0)
    ob.visible_shadow = False
    m = bpy.data.materials.new("KA_Haze")
    nt = nodes_new(m)
    pos = N(nt, "ShaderNodeNewGeometry")
    sp = N(nt, "ShaderNodeSeparateXYZ"); nt.links.new(pos.outputs["Position"], sp.inputs[0])
    dens = maprange(nt, sp.outputs[2], 0.0, 3200.0, 1.0, 0.18, False)
    d2 = mathn(nt, "MULTIPLY", dens, float(arg("--haze", 0.00003)))
    vs = N(nt, "ShaderNodeVolumeScatter")
    vs.inputs["Color"].default_value = (0.80, 0.85, 1.0, 1)
    vs.inputs["Anisotropy"].default_value = 0.62
    nt.links.new(d2, vs.inputs["Density"])
    o = N(nt, "ShaderNodeOutputMaterial"); nt.links.new(vs.outputs[0], o.inputs["Volume"])
    ob.data.materials.append(m)

# ------------------------------------------------------------------------------------------------ aircraft
def pbr(name, col, rough=0.5, metal=0.0, emit=None, emit_strength=0.0, alpha=1.0, coat=0.0, trans=0.0, ior=1.45):
    m = bpy.data.materials.get(name)
    if m:
        return m
    m = bpy.data.materials.new(name)
    nt = nodes_new(m)
    b = N(nt, "ShaderNodeBsdfPrincipled")
    b.inputs["Base Color"].default_value = (*col, 1)
    b.inputs["Roughness"].default_value = rough
    b.inputs["Metallic"].default_value = metal
    b.inputs["Coat Weight"].default_value = coat
    b.inputs["Coat Roughness"].default_value = 0.08
    if trans:
        b.inputs["Transmission Weight"].default_value = trans
    if emit:
        b.inputs["Emission Color"].default_value = (*emit, 1)
        b.inputs["Emission Strength"].default_value = emit_strength
    o = N(nt, "ShaderNodeOutputMaterial")
    nt.links.new(b.outputs[0], o.inputs[0])
    return m

PAINT = {  # slot name -> (base colour, rough, metal, emit, emit strength, coat)
    "MI_Drone_PaintGrey": ((0.30, 0.32, 0.35), 0.38, 0.0, None, 0, 0.3),
    "MI_Drone_PaintGreyWorn": ((0.24, 0.26, 0.29), 0.5, 0.0, None, 0, 0.1),
    "MI_Drone_ISRGrey": ((0.36, 0.38, 0.41), 0.4, 0.0, None, 0, 0.25),
    "MI_Drone_GimbalGrey": ((0.18, 0.18, 0.2), 0.4, 0.3, None, 0, 0),
    "MI_Drone_ShellBlack": ((0.018, 0.018, 0.02), 0.35, 0.0, None, 0, 0.2),
    "MI_Drone_ShellCharcoal": ((0.07, 0.07, 0.08), 0.4, 0.0, None, 0, 0.1),
    "MI_Drone_GlossBlack": ((0.01, 0.01, 0.012), 0.15, 0.0, None, 0, 0.5),
    "MI_Drone_Seam": ((0.01, 0.01, 0.012), 0.8, 0.0, None, 0, 0),
    "MI_Drone_HiVisOrange": ((0.9, 0.13, 0.004), 0.42, 0.0, (1.0, 0.12, 0.0), 0.25, 0.2),
    "MI_Drone_AnoOrange": ((1.0, 0.3, 0.03), 0.3, 0.9, None, 0, 0),
    "MI_Drone_AnoBlack": ((0.03, 0.03, 0.035), 0.3, 1.0, None, 0, 0),
    "MI_Drone_AnoGunmetal": ((0.16, 0.17, 0.19), 0.3, 1.0, None, 0, 0),
    "MI_Drone_Gold": ((1.0, 0.7, 0.25), 0.25, 1.0, None, 0, 0),
    "MI_Drone_Copper": ((0.9, 0.45, 0.28), 0.3, 1.0, None, 0, 0),
    "MI_Drone_BatteryGrey": ((0.2, 0.2, 0.22), 0.5, 0.0, None, 0, 0),
    "MI_Drone_Exhaust": ((0.05, 0.04, 0.04), 0.4, 1.0, (1.0, 0.45, 0.12), 3.0, 0),
    "MI_Drone_Soot": ((0.025, 0.023, 0.022), 0.7, 0.0, None, 0, 0),
    "MI_Drone_SootLight": ((0.07, 0.065, 0.06), 0.7, 0.0, None, 0, 0),
    "MI_Drone_TapeBlack": ((0.01, 0.01, 0.01), 0.6, 0.0, None, 0, 0),
    "MI_Drone_PropBlack": ((0.02, 0.02, 0.024), 0.35, 0.0, None, 0, 0),
    "MI_Drone_PropCarbon": ((0.025, 0.025, 0.03), 0.3, 0.0, None, 0, 0.3),
    "MI_Drone_IRWindow": ((0.05, 0.04, 0.06), 0.1, 0.5, None, 0, 0),
    "MI_Steel_Dark": ((0.11, 0.11, 0.12), 0.35, 1.0, None, 0, 0),
    "MI_Steel_Bare": ((0.62, 0.63, 0.65), 0.3, 1.0, None, 0, 0),
    "MI_Metal_White": ((0.85, 0.86, 0.88), 0.35, 0.8, None, 0, 0),
    "MI_Plastic_White": ((0.62, 0.63, 0.65), 0.38, 0.0, None, 0, 0.35),
    "MI_Plastic_Black": ((0.015, 0.015, 0.017), 0.4, 0.0, None, 0, 0),
    "MI_Plastic_Grey": ((0.35, 0.36, 0.38), 0.45, 0.0, None, 0, 0),
    "MI_Plastic_Red": ((0.7, 0.04, 0.03), 0.4, 0.0, None, 0, 0),
    "MI_Rubber": ((0.02, 0.02, 0.02), 0.85, 0.0, None, 0, 0),
    "MI_Carbon": ((0.03, 0.03, 0.035), 0.3, 0.0, None, 0, 0.5),
    "MI_Lens": ((0.005, 0.006, 0.01), 0.05, 0.0, None, 0, 1.0),
    "MI_Glass_Dark": ((0.01, 0.014, 0.02), 0.05, 0.0, None, 0, 1.0),
    "MI_LED_Red": ((1, 0.02, 0.01), 0.3, 0.0, (1, 0.03, 0.01), 40.0, 0),
    "MI_LED_Green": ((0.02, 1, 0.1), 0.3, 0.0, (0.05, 1, 0.1), 40.0, 0),
    "MI_LED_White": ((1, 1, 1), 0.3, 0.0, (1, 1, 1), 60.0, 0),
    # NIGHTJAR / ANTIPODE: matte black, glowing throats
    "MI_Jet_SkinBlack": ((0.006, 0.006, 0.008), 0.36, 0.2, None, 0, 0.4),
    "MI_Jet_PanelGraphite": ((0.035, 0.036, 0.042), 0.35, 0.3, None, 0, 0.3),
    "MI_Jet_EdgeCarbon": ((0.02, 0.02, 0.025), 0.3, 0.2, None, 0, 0),
    "MI_Jet_Seam": ((0.003, 0.003, 0.004), 0.8, 0.0, None, 0, 0),
    "MI_Jet_HeatWarm": ((0.18, 0.05, 0.02), 0.4, 0.5, (1.0, 0.35, 0.08), 2.0, 0),
    "MI_Jet_HeatHot": ((0.5, 0.12, 0.03), 0.4, 0.5, (1.0, 0.4, 0.1), 8.0, 0),
    "MI_Jet_IntakeDark": ((0.002, 0.002, 0.003), 0.6, 0.0, None, 0, 0),
    "MI_Jet_NozzleMetal": ((0.1, 0.1, 0.11), 0.35, 1.0, None, 0, 0),
    "MI_Jet_NozzleGlow": ((1.0, 0.45, 0.15), 0.4, 0.0, (1.0, 0.5, 0.2), 40.0, 0),
    "MI_Jet_NozzleCore": ((1.0, 0.9, 0.7), 0.4, 0.0, (1.0, 0.85, 0.6), 120.0, 0),
}

def wren_materials():
    tex = os.path.join(AC, "wren", "textures")
    def tmat(name, d, rough, metal=0.0, coat=0.0):
        m = bpy.data.materials.new(name)
        nt = nodes_new(m)
        b = N(nt, "ShaderNodeBsdfPrincipled")
        t = N(nt, "ShaderNodeTexImage")
        t.image = bpy.data.images.load(os.path.join(tex, d))
        nt.links.new(t.outputs[0], b.inputs["Base Color"])
        b.inputs["Roughness"].default_value = rough
        b.inputs["Coat Weight"].default_value = coat
        o = N(nt, "ShaderNodeOutputMaterial")
        nt.links.new(b.outputs[0], o.inputs[0])
    tmat("KA_Wren_Body", "T_Wren_Body_D.png", 0.42, coat=0.3)
    pbr("KA_Wren_Lens", (0.004, 0.006, 0.012), 0.05, coat=1.0)

def assign_materials(ob):
    # the GLB slot names ARE the material names (MI_*): swap each for the authored paint
    for i, slot in enumerate(ob.material_slots):
        n = slot.material.name.split(".")[0] if slot.material else ""
        base = n
        if base in PAINT:
            c, r, mtl, em, es, coat = PAINT[base]
            slot.material = pbr("KA_" + base, c, r, mtl, em, es, coat=coat)
        elif base.startswith("MI_Wren"):
            slot.material = bpy.data.materials["KA_Wren_Body"] if base == "MI_Wren_Body" else bpy.data.materials["KA_Wren_Lens"]
        else:
            print("UNMAPPED MATERIAL", base)

def import_glb(path):
    before = set(bpy.data.objects)
    bpy.ops.import_scene.gltf(filepath=path)
    new = [o for o in bpy.data.objects if o not in before]
    meshes = [o for o in new if o.type == "MESH"]
    for o in new:
        if o.type != "MESH":
            bpy.data.objects.remove(o)
    return meshes[0]

def make_disc(radius, name, axis="Z", alpha=0.16):
    me = bpy.data.meshes.new(name)
    bm = bmesh.new()
    bmesh.ops.create_circle(bm, cap_ends=True, cap_tris=True, segments=48, radius=radius)
    bm.to_mesh(me); bm.free()
    ob = bpy.data.objects.new(name, me)
    sc.collection.objects.link(ob)
    if axis == "X":
        ob.rotation_euler = (0, math.radians(90), 0)
    m = bpy.data.materials.get("KA_PropDisc")
    if not m:
        m = bpy.data.materials.new("KA_PropDisc")
        nt = nodes_new(m)
        tr = N(nt, "ShaderNodeBsdfTransparent")
        df = N(nt, "ShaderNodeBsdfDiffuse"); df.inputs["Color"].default_value = (0.55, 0.57, 0.6, 1)
        mx = N(nt, "ShaderNodeMixShader"); mx.inputs[0].default_value = alpha
        nt.links.new(tr.outputs[0], mx.inputs[1]); nt.links.new(df.outputs[0], mx.inputs[2])
        o = N(nt, "ShaderNodeOutputMaterial"); nt.links.new(mx.outputs[0], o.inputs[0])
    ob.data.materials.append(m)
    return ob

def parent_all(children, parent):
    for c in children:
        c.parent = parent
        c.matrix_parent_inverse = Matrix.Identity(4)

def ue_to_bl(p_cm):
    return Vector((p_cm[0] / 100.0, -p_cm[1] / 100.0 if False else p_cm[1] / 100.0, p_cm[2] / 100.0))

def quat_xyzw_to_z(q):
    # the UE yaw-only rotations of the hex rotors: only the yaw matters to a spinning disc
    return 0.0

def build_aircraft(key):
    """Returns (root empty, info) with the aircraft in its own frame: nose +X, up +Z, in metres of the real model."""
    root = bpy.data.objects.new("AC_" + key, None)
    sc.collection.objects.link(root)
    info = {}
    if key == "HALCYON":
        b = import_glb(os.path.join(AC, "glb", "SM_Drone_FlightJet.glb"))
        assign_materials(b)
        parent_all([b], root)
        info.update(tips=[(-3.3, 3.24, -0.12), (-3.3, -3.24, -0.12)], exhaust=[(-4.9, 0.0, -0.05)], length=9.1)
    elif key == "PETREL":
        b = import_glb(os.path.join(AC, "glb", "SM_Drone_FlightWing.glb"))
        assign_materials(b)
        parent_all([b], root)
        d = make_disc(0.36, "disc_pusher", "X", 0.08); d.location = (-0.8147, 0, 0.015)
        pr = import_glb(os.path.join(AC, "glb", "SM_Prop_FlightPusher.glb")); assign_materials(pr)
        pr.location = (-0.8147, 0, 0.015)
        parent_all([d, pr], root)
        info.update(tips=[(0.15, 1.19, 0.1), (0.15, -1.19, 0.1)], length=1.47)
    elif key == "LANTERN":
        b = import_glb(os.path.join(AC, "glb", "SM_Drone_FriendlyISR.glb"))
        assign_materials(b)
        parts = [b]
        rot = json.load(open(os.path.join(HERE, "rotors.json")))["LANTERN"]
        for mesh, loc, quat, spin in rot:
            p = import_glb(os.path.join(AC, "glb", mesh + ".glb")); assign_materials(p)
            p.location = ue_to_bl(loc)
            p.rotation_mode = "QUATERNION"
            p.rotation_quaternion = (quat[3], quat[0], quat[1], quat[2])
            p.rotation_mode = "XYZ"
            d = make_disc(0.28, "disc", "Z", 0.1); d.location = ue_to_bl(loc)
            parts += [p, d]
        parent_all(parts, root)
        info.update(tips=[], length=1.2)
    elif key == "WREN":
        wren_materials()
        b = import_glb(os.path.join(AC, "wren", "SM_Wren_Body.glb"))
        assign_materials(b)
        parts = [b]
        rot = json.load(open(os.path.join(HERE, "rotors.json")))["WREN"]
        for mesh, loc, quat, spin in rot:
            p = import_glb(os.path.join(AC, "wren", mesh + ".glb")); assign_materials(p)
            p.location = ue_to_bl(loc)
            d = make_disc(0.058, "disc", "Z", 0.035); d.location = ue_to_bl(loc)
            parts += [p, d]
        parent_all(parts, root)
        info.update(tips=[], length=0.27)
    elif key == "ANTIPODE":
        b = import_glb(os.path.join(AC, "Nightjar", "export", "SM_Jet_Nightjar.glb"))
        assign_materials(b)
        parent_all([b], root)
        info.update(tips=[(-7.0, 4.5, -0.2), (-7.0, -4.5, -0.2)], exhaust=[(-9.17, 0.6, -0.3), (-9.17, -0.6, -0.3)], length=20.7)
    return root, info

# ------------------------------------------------------------------------------------------------ effects: trails, plumes, streaks
def trail_material():
    m = bpy.data.materials.get("KA_Trail")
    if m:
        return m
    m = bpy.data.materials.new("KA_Trail")
    nt = nodes_new(m)
    uv = N(nt, "ShaderNodeUVMap")
    sp = N(nt, "ShaderNodeSeparateXYZ"); nt.links.new(uv.outputs[0], sp.inputs[0])
    fade = mathn(nt, "POWER", mathn(nt, "SUBTRACT", 1.0, sp.outputs[0]), 1.6)
    lw = N(nt, "ShaderNodeLayerWeight"); lw.inputs["Blend"].default_value = 0.35
    edge = mathn(nt, "SUBTRACT", 1.0, lw.outputs["Facing"])
    edge = mathn(nt, "POWER", mathn(nt, "SUBTRACT", 1.0, edge), 0.9)
    nzt = N(nt, "ShaderNodeTexNoise"); nzt.inputs["Scale"].default_value = 0.5; nzt.inputs["Detail"].default_value = 5
    tcg = N(nt, "ShaderNodeNewGeometry"); nt.links.new(tcg.outputs["Position"], nzt.inputs["Vector"])
    a = mathn(nt, "MULTIPLY", mathn(nt, "MULTIPLY", fade, edge), mathn(nt, "ADD", mathn(nt, "MULTIPLY", nzt.outputs["Fac"], 0.7), 0.12))
    tr = N(nt, "ShaderNodeBsdfTransparent")
    em = N(nt, "ShaderNodeEmission"); em.inputs["Color"].default_value = (1.0, 0.97, 0.92, 1); em.inputs["Strength"].default_value = 1.0
    df = N(nt, "ShaderNodeBsdfDiffuse"); df.inputs["Color"].default_value = (0.95, 0.95, 0.98, 1)
    mx0 = N(nt, "ShaderNodeMixShader"); mx0.inputs[0].default_value = 0.5
    nt.links.new(em.outputs[0], mx0.inputs[1]); nt.links.new(df.outputs[0], mx0.inputs[2])
    mx = N(nt, "ShaderNodeMixShader")
    nt.links.new(a, mx.inputs[0]); nt.links.new(tr.outputs[0], mx.inputs[1]); nt.links.new(mx0.outputs[0], mx.inputs[2])
    o = N(nt, "ShaderNodeOutputMaterial"); nt.links.new(mx.outputs[0], o.inputs[0])
    return m

def tube(name, pts, radii, mat, sides=10):
    """A tapered tube along pts; UV.x runs 0..1 along it."""
    bm = bmesh.new()
    uvl = bm.loops.layers.uv.new("UVMap")
    n = len(pts)
    rings = []
    for i, p in enumerate(pts):
        t = (pts[min(i + 1, n - 1)] - pts[max(i - 1, 0)]).normalized()
        a = Vector((0, 0, 1)) if abs(t.z) < 0.9 else Vector((1, 0, 0))
        u = t.cross(a).normalized(); v = t.cross(u).normalized()
        rings.append([bm.verts.new(p + (u * math.cos(2 * math.pi * k / sides) + v * math.sin(2 * math.pi * k / sides)) * radii[i]) for k in range(sides)])
    for i in range(n - 1):
        for k in range(sides):
            k2 = (k + 1) % sides
            f = bm.faces.new((rings[i][k], rings[i][k2], rings[i + 1][k2], rings[i + 1][k]))
            for l, vv in zip(f.loops, (i, i, i + 1, i + 1)):
                l[uvl].uv = (vv / (n - 1), 0.5)
    me = bpy.data.meshes.new(name)
    bm.to_mesh(me); bm.free()
    for p in me.polygons:
        p.use_smooth = True
    ob = bpy.data.objects.new(name, me)
    ob.data.materials.append(mat)
    ob.visible_shadow = False
    sc.collection.objects.link(ob)
    return ob

def make_trail(name, start, heading, length, r0, r1, wobble, seed, curve=Vector((0, 0, 0)), steps=90):
    """A wingtip-vortex contrail: a thin core near the tip that swells and twists into a soft helix, fading out."""
    rnd = random.Random(seed)
    ph = rnd.uniform(0, 6.28)
    side = heading.cross(Vector((0, 0, 1))).normalized()
    up = side.cross(heading).normalized()
    pts, rad = [], []
    for i in range(steps):
        t = i / (steps - 1)
        a = wobble * (t ** 0.7)
        ang = ph + 14.0 * t
        p = start - heading * (length * t) + curve * (t * t) + side * math.cos(ang) * a + up * math.sin(ang) * a * 0.8
        pts.append(p); rad.append(r0 + (r1 - r0) * t ** 0.9)
    return tube(name, pts, rad, trail_material(), 12)

def vapor_cone(name, root, x0, length, r0, r1, density=0.5):
    """Prandtl-Glauert style condensation: a soft white cone of vapour opening behind the wings, bright at its edges."""
    me = bpy.data.meshes.new(name)
    bm = bmesh.new()
    bmesh.ops.create_cone(bm, cap_ends=False, segments=48, radius1=r0, radius2=r1, depth=length)
    for v in bm.verts:
        v.co = Vector((x0 - (v.co.z + length / 2.0), v.co.x, v.co.y * 0.8 + 0.2))
    bm.to_mesh(me); bm.free()
    for q in me.polygons:
        q.use_smooth = True
    ob = bpy.data.objects.new(name, me)
    sc.collection.objects.link(ob)
    m = bpy.data.materials.new(name + "_m")
    nt = nodes_new(m)
    tc = N(nt, "ShaderNodeTexCoord")
    sp = N(nt, "ShaderNodeSeparateXYZ"); nt.links.new(tc.outputs["Object"], sp.inputs[0])
    tt = maprange(nt, sp.outputs[0], x0, x0 - length, 0.0, 1.0)
    lw = N(nt, "ShaderNodeLayerWeight"); lw.inputs["Blend"].default_value = 0.4
    edge = mathn(nt, "SUBTRACT", 1.0, lw.outputs["Facing"])
    nz = N(nt, "ShaderNodeTexNoise"); nz.inputs["Scale"].default_value = 0.6; nz.inputs["Detail"].default_value = 6
    nt.links.new(tc.outputs["Object"], nz.inputs["Vector"])
    a = mathn(nt, "MULTIPLY", mathn(nt, "MULTIPLY", mathn(nt, "POWER", edge, 1.5), mathn(nt, "SUBTRACT", 1.0, mathn(nt, "POWER", tt, 1.3))), mathn(nt, "ADD", nz.outputs["Fac"], 0.35))
    a = mathn(nt, "MULTIPLY", a, density)
    tr = N(nt, "ShaderNodeBsdfTransparent")
    df = N(nt, "ShaderNodeBsdfDiffuse"); df.inputs["Color"].default_value = (0.97, 0.97, 1.0, 1)
    mx = N(nt, "ShaderNodeMixShader")
    nt.links.new(a, mx.inputs[0]); nt.links.new(tr.outputs[0], mx.inputs[1]); nt.links.new(df.outputs[0], mx.inputs[2])
    o = N(nt, "ShaderNodeOutputMaterial"); nt.links.new(mx.outputs[0], o.inputs[0])
    ob.data.materials.append(m)
    ob.visible_shadow = False
    ob.parent = root; ob.matrix_parent_inverse = Matrix.Identity(4)
    return ob

def plume(name, root, pos, length, radius, strength=1.0, hot=False):
    """Afterburner: a long cone behind the nozzle, emissive white-blue core fading to orange and out."""
    me = bpy.data.meshes.new(name)
    bm = bmesh.new()
    bmesh.ops.create_cone(bm, cap_ends=False, segments=32, radius1=radius, radius2=radius * 0.05, depth=length)
    for v in bm.verts:
        v.co = Vector((-(v.co.z + length / 2.0), v.co.x, v.co.y))     # cone axis (Z) -> X; x from -length..0 ... flip so it extends to -X from pos
    bm.to_mesh(me); bm.free()
    for p in me.polygons:
        p.use_smooth = True
    ob = bpy.data.objects.new(name, me)
    sc.collection.objects.link(ob)
    ob.location = pos + Vector((-length / 2.0 * 0.0, 0, 0))
    # object local x spans [-length, 0] after the shift: cone starts at radius1 at -X end ... set so the wide end is at the nozzle
    for v in me.vertices:
        pass
    m = bpy.data.materials.new(name + "_m")
    nt = nodes_new(m)
    tc = N(nt, "ShaderNodeTexCoord")
    sp = N(nt, "ShaderNodeSeparateXYZ"); nt.links.new(tc.outputs["Object"], sp.inputs[0])
    tt = maprange(nt, sp.outputs[0], 0.0, -length, 0.0, 1.0)         # 0 at nozzle, 1 at tip
    lw = N(nt, "ShaderNodeLayerWeight"); lw.inputs["Blend"].default_value = 0.5
    face = lw.outputs["Facing"]
    cr = N(nt, "ShaderNodeValToRGB")
    cr.color_ramp.elements[0].position = 0.0; cr.color_ramp.elements[0].color = (0.85, 0.9, 1.0, 1) if hot else (1.0, 0.95, 0.9, 1)
    e1 = cr.color_ramp.elements.new(0.3); e1.color = (0.55, 0.7, 1.0, 1) if hot else (1.0, 0.55, 0.18, 1)
    e2 = cr.color_ramp.elements.new(1.0); e2.color = (1.0, 0.45, 0.15, 1) if hot else (0.9, 0.2, 0.05, 1)
    nt.links.new(tt, cr.inputs[0])
    em = N(nt, "ShaderNodeEmission"); em.inputs["Strength"].default_value = 90.0 * strength
    nt.links.new(cr.outputs[0], em.inputs["Color"])
    if hot:
        dia = mathn(nt, "ADD", 0.55, mathn(nt, "MULTIPLY", mathn(nt, "MAXIMUM", mathn(nt, "SINE", mathn(nt, "MULTIPLY", tt, 52.0)), 0.0), 1.1))
        nt.links.new(mathn(nt, "MULTIPLY", dia, 90.0 * strength), em.inputs["Strength"])
    a = mathn(nt, "MULTIPLY", mathn(nt, "POWER", face, 0.8), mathn(nt, "SUBTRACT", 1.0, mathn(nt, "POWER", tt, 1.1)))
    tr = N(nt, "ShaderNodeBsdfTransparent")
    mx = N(nt, "ShaderNodeMixShader")
    nt.links.new(a, mx.inputs[0]); nt.links.new(tr.outputs[0], mx.inputs[1]); nt.links.new(em.outputs[0], mx.inputs[2])
    o = N(nt, "ShaderNodeOutputMaterial"); nt.links.new(mx.outputs[0], o.inputs[0])
    ob.data.materials.append(m)
    ob.visible_shadow = False
    ob.parent = root
    ob.matrix_parent_inverse = Matrix.Identity(4)
    # glow light
    ld = bpy.data.lights.new(name + "_l", "POINT")
    ld.color = (1.0, 0.55, 0.22); ld.energy = 2500.0 * strength * (radius / 0.45) ** 2; ld.shadow_soft_size = radius
    lo = bpy.data.objects.new(name + "_l", ld)
    sc.collection.objects.link(lo)
    lo.parent = root; lo.matrix_parent_inverse = Matrix.Identity(4)
    lo.location = pos + Vector((-radius * 3, 0, 0))
    return ob

# ------------------------------------------------------------------------------------------------ camera and formation
CAM_LOC = Vector(((395 - COL0) * DX, (ROW0 - 300) * DY, float(arg('--camz', 950.0))))     # in the Lauterbrunnen gorge's north end, valley floor ~700 m below
CAM_YAW = 180.0        # looking south (-Y)
CAM_PITCH = 2.5
CAM_ROLL = -7.0        # Dutch angle
LENS = 32.0
FOCUS_OBJ = None

def setup_camera():
    cd = bpy.data.cameras.new("Cam")
    cd.lens = LENS
    cd.sensor_width = 36.0
    cd.clip_start, cd.clip_end = 0.5, 80000.0
    cam = bpy.data.objects.new("Cam", cd)
    sc.collection.objects.link(cam)
    sc.camera = cam
    cam.location = CAM_LOC
    # camera looks down -Z with +Y up. Build the rotation: forward = south
    yaw = math.radians(CAM_YAW); pit = math.radians(CAM_PITCH)
    fwd = Vector((math.sin(math.radians(CAM_YAW)) * -1.0 * 0 + 0.0, -1.0, 0.0))
    fwd = Vector((0.0, -math.cos(pit), math.sin(pit)))
    right = Vector((-1.0, 0.0, 0.0))                         # looking south: east (+X) is on the LEFT of the picture
    up = right.cross(fwd).normalized()
    R = Matrix(((right.x, up.x, -fwd.x), (right.y, up.y, -fwd.y), (right.z, up.z, -fwd.z))).to_4x4()
    roll = Matrix.Rotation(math.radians(CAM_ROLL), 4, "Z")      # about the camera's own view axis
    cam.matrix_world = Matrix.Translation(CAM_LOC) @ R @ roll
    return cam

def cam_frame(cam):
    return cam.matrix_world.to_3x3()

# aircraft placement: (u, v) = picture position in [-1, 1] (u right, v up), dist metres from the camera, scale, yaw/pitch/roll in degrees (relative to "flying straight at the camera")
FORMATION = {
    "HALCYON":  dict(u=0.36, v=-0.20, dist=38.0, scale=3.3, yaw=-26, pitch=6,  roll=-32),
    "WREN":     dict(u=-0.10, v=-0.30, dist=38.0, scale=31.0, yaw=60, pitch=6, roll=46),
    "PETREL":   dict(u=0.34, v=0.42, dist=75.0, scale=6.5, yaw=-24, pitch=3,  roll=-16),
    "LANTERN":  dict(u=0.84, v=0.30, dist=100.0, scale=9.0, yaw=30,  pitch=-8, roll=12),
    "ANTIPODE": dict(u=0.10, v=0.64, dist=190.0, scale=2.8, yaw=-24,  pitch=9, roll=-14),
}

def place(cam, key, root, info):
    f = FORMATION[key]
    R = cam_frame(cam)
    hf = math.tan(math.atan(18.0 / LENS))              # half tan, horizontal
    vf = hf * H / W
    p_cam = Vector((f["u"] * f["dist"] * hf, f["v"] * f["dist"] * vf, -f["dist"]))
    pos = cam.matrix_world @ p_cam
    base = Matrix(((0, 1, 0), (0, 0, 1), (1, 0, 0)))       # aircraft +X (nose)->cam +Z (toward camera), +Z (up)->cam +Y, +Y (left)->cam +X
    # columns are the images of the aircraft axes: X->(0,0,1), Y->(1,0,0), Z->(0,1,0)
    base = Matrix(((0, 1, 0), (0, 0, 1), (1, 0, 0)))
    base = Matrix(((0, 1, 0), (0, 0, 1), (1, 0, 0))).transposed().transposed()
    base = Matrix([[0, 1, 0], [0, 0, 1], [1, 0, 0]])
    # the matrix above maps column vectors: image of X = column 0 = (0,0,1)  OK; image of Y = column 1 = (1,0,0); image of Z = column 2 = (0,1,0)
    Ry = Matrix.Rotation(math.radians(f["yaw"]), 3, "Y")
    Rx = Matrix.Rotation(math.radians(f["pitch"]), 3, "X")
    Rr = Matrix.Rotation(math.radians(f["roll"]), 3, "X")  # roll about the aircraft's own nose axis (X)
    M3 = R @ Ry @ Rx @ base @ Rr
    root.matrix_world = Matrix.Translation(pos) @ M3.to_4x4() @ Matrix.Scale(f["scale"], 4)
    return M3, pos

def sphere_lookup():
    pass

# ------------------------------------------------------------------------------------------------ assemble
def main():
    t = build_terrain()
    tm = terrain_material()
    t.data.materials.append(tm)
    world()
    cam = setup_camera()

    if not NO_AIR:
        roots = {}
        for key in FORMATION:
            root, info = build_aircraft(key)
            M3, pos = place(cam, key, root, info)
            roots[key] = (root, info, M3, pos)
        # focus on HALCYON
        global FOCUS_OBJ
        FOCUS_OBJ = roots["HALCYON"][0]
        cam.data.dof.use_dof = True
        cam.data.dof.focus_object = FOCUS_OBJ
        cam.data.dof.aperture_fstop = float(arg("--fstop", 0.15))
        # effects (not in the mask pass)
        if PASS != "mask":
            for key, (root, info, M3, pos) in roots.items():
                s = FORMATION[key]["scale"]
                heading = (M3 @ Vector((1, 0, 0))).normalized()          # nose direction in the world
                cols = {"HALCYON": 1, "ANTIPODE": 1, "PETREL": 1, "LANTERN": 0, "WREN": 0}
                for i, tip in enumerate(info.get("tips", [])):
                    wp = root.matrix_world @ Vector(tip)
                    make_trail(f"trail_{key}_{i}", wp, heading, {"HALCYON": 300, "ANTIPODE": 520, "PETREL": 240}[key], 0.05 * s, 1.1 * s, 0.5 * s, 5 + i * 9)
                for i, ex in enumerate(info.get("exhaust", [])):
                    if key == "HALCYON":
                        plume(f"plume_{key}_{i}", root, Vector(ex), 6.5, 0.36)
                    else:
                        plume(f"plume_{key}_{i}", root, Vector(ex), 22.0, 0.55, 1.0, True)
            vapor_cone("vapor_ANTIPODE", roots["ANTIPODE"][0], -1.5, 18.0, 2.2, 8.5, 1.4)
            speed_streaks(cam)

    if PASS == "mask":
        # white aircraft on black: terrain and world black, everything else white emission
        wm = bpy.data.materials.new("mask_w"); nt = nodes_new(wm)
        e = N(nt, "ShaderNodeEmission"); o = N(nt, "ShaderNodeOutputMaterial"); nt.links.new(e.outputs[0], o.inputs[0])
        bm_ = bpy.data.materials.new("mask_b"); nt = nodes_new(bm_)
        e = N(nt, "ShaderNodeEmission"); e.inputs["Color"].default_value = (0, 0, 0, 1); o = N(nt, "ShaderNodeOutputMaterial"); nt.links.new(e.outputs[0], o.inputs[0])
        for ob in bpy.data.objects:
            if ob.type == "MESH":
                ob.data.materials.clear()
                ob.data.materials.append(bm_ if ob.name == "Terrain" else wm)
        sc.world.node_tree.nodes.clear()
        bgn = sc.world.node_tree.nodes.new("ShaderNodeBackground"); bgn.inputs[0].default_value = (0, 0, 0, 1)
        wo = sc.world.node_tree.nodes.new("ShaderNodeOutputWorld"); sc.world.node_tree.links.new(bgn.outputs[0], wo.inputs[0])
        sc.view_settings.view_transform = "Standard"
    else:
        sc.view_settings.view_transform = "AgX"
        sc.view_settings.look = "AgX - Punchy" if "AgX - Punchy" in [i.identifier for i in sc.view_settings.bl_rna.properties["look"].enum_items] else "None"
        sc.view_settings.exposure = float(arg("--exposure", -1.0))

    # render settings
    sc.render.engine = "CYCLES"
    cy = sc.cycles
    cy.device = "GPU"
    cy.samples = SAMPLES if PASS != "mask" else max(16, SAMPLES // 4)
    cy.use_denoising = True
    cy.denoiser = "OPENIMAGEDENOISE"
    cy.max_bounces = 6
    cy.volume_bounces = 1
    cy.volume_step_rate = 1.2
    cy.volume_max_steps = 256
    prefs = bpy.context.preferences.addons["cycles"].preferences
    prefs.compute_device_type = "OPTIX"
    prefs.get_devices()
    for d in prefs.devices:
        d.use = d.type == "OPTIX"
    sc.render.resolution_x, sc.render.resolution_y = W, H
    sc.render.resolution_percentage = 100
    sc.render.image_settings.file_format = "PNG"
    sc.render.image_settings.color_depth = "16" if PASS != "mask" else "8"
    sc.render.filepath = OUT
    sv = sun_vector(); pc = cam.matrix_world.inverted() @ (cam.location + sv * 1000.0)
    hf = 18.0 / LENS
    json.dump({"sun_u": pc.x / -pc.z / hf, "sun_v": pc.y / -pc.z / (hf * H / W), "front": pc.z < 0}, open(os.path.join(HERE, "sun_screen.json"), "w"))
    if SAVE_BLEND:
        bpy.ops.wm.save_as_mainfile(filepath=os.path.join(HERE, "TerrainRun_KeyArt.blend"))
    bpy.ops.render.render(write_still=True)

def speed_streaks(cam):
    """A few thin tapered light streaks flying past the camera, radiating from the vanishing point (a sense of speed). Subtle: the post pass does the main motion blur."""
    rnd = random.Random(3)
    R = cam_frame(cam)
    m = trail_material()
    for i in range(26):
        u = rnd.uniform(-1.3, 1.3); v = rnd.uniform(-1.1, 1.1)
        if abs(u) < 0.25 and abs(v) < 0.25:
            continue
        d0 = rnd.uniform(35, 90)
        hf = 18.0 / LENS
        p0 = cam.matrix_world @ Vector((u * d0 * hf, v * d0 * hf * H / W, -d0))
        L = rnd.uniform(30, 110)
        d1 = d0 + L
        p1 = cam.matrix_world @ Vector((u * d1 * hf, v * d1 * hf * H / W, -d1))
        dirv = (p1 - p0)
        pts = [p0 + dirv * (k / 11.0) for k in range(12)]
        rr = [0.01 + 0.05 * (k / 11.0) * 0 + 0.015 * (1 - k / 11.0) for k in range(12)]
        ob = tube(f"streak{i}", [Vector(p) for p in pts], [r * 0.5 for r in rr], m, 5)

main()
