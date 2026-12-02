"""Glass Canyon (real_lantern_manhattan) street scene assets, 2026-11-30: East River water, street ground, street props. INSIDE the editor:

    windows\\Run-EditorScript.ps1 -Cmd -NoStylus -Script Unreal\\GroundTruth\\Scripts\\look_street_scene.py -ScriptArgs "--water --quit"
    (--water, --props, --ground; any combination)

Everything lands in /Game/GroundTruth/StreetScene (cooked always: Config/DefaultGame.ini DirectoriesToAlwaysCook), because the game spawns these at
run time from Look/GTFlyLookSubsystem.cpp (EnsureManhattanScenery) and no map references them.

  M_GT_RiverWater       opaque water, one Custom HLSL node: 14 directional wind waves with analytic normals (wavelengths 0.4 to 9 m, faded with
                        distance so nothing aliases), calm slicks, sparse foam on crests and boat-wake streaks; deep green-grey East River colour;
                        low roughness so Lumen/screen reflections show the skyline and the bridge. Every look value is a parameter.
  SM_GT_RiverWater      Tools/river_water/gen_water.py (6 x 6 km grid at -34.10 m ellipsoidal, curvature-following).
  M_GT_PropVC           street props: base colour = vertex colour RGB, roughness = vertex colour A (Tools/street_props/gen_props.py).
  SM_GT_Prop_<name>     every glb in Content/GroundTruthData/StreetProps (props_index.json).
  M_GT_StreetGround     the painted OSM ground texture (Tools/street_scene/build_street_scene.py) with close-range grain.
  SM_GT_StreetGround_*, T_GT_StreetGround_*   the ground mesh tile(s) and textures.
Picture only: nothing here collides; the flight reads the baked rasters.
"""
import json
import os
import sys

sys.dont_write_bytecode = True
HERE = os.path.dirname(os.path.abspath(__file__))
if HERE not in sys.path:
    sys.path.insert(0, HERE)

MISSION = "real_lantern_manhattan"
DEST = "/Game/GroundTruth/StreetScene"

# 2026-11-30 second pass (first packaged stills: too cyan, straight "corduroy" stripes, paper-like foam): domain-warped waves, darker grey-green, water F0 0.02.
WATER_SCALARS = [("WaveScale", 1.0), ("WaveStrength", 0.85), ("WindDirDeg", 215.0), ("WindSpeed", 1.0), ("SlickAmt", 0.5), ("FoamAmt", 0.12),
                 ("RoughNear", 0.045), ("RoughFar", 0.11), ("Spec", 0.25), ("FadeDistM", 900.0), ("WarpM", 7.0)]
WATER_VECTORS = [("DeepCol", (0.005, 0.014, 0.016)), ("ShallowCol", (0.012, 0.026, 0.025)), ("FoamCol", (0.42, 0.45, 0.45))]

WATER_HLSL = r"""
struct W {
  float h(float2 p){ p = fmod(p, 977.0); return frac(sin(dot(p, float2(127.1, 311.7))) * 43758.5453); }
  float vn(float2 p){ float2 i = floor(p); float2 f = frac(p); f = f*f*(3.0-2.0*f);
    return lerp(lerp(h(i), h(i+float2(1,0)), f.x), lerp(h(i+float2(0,1)), h(i+float2(1,1)), f.x), f.y); }
};
W w;
float2 p = P.xy / 100.0 / max(WaveScale, 0.05);
float dist = length(P - CP) / 100.0;
float t = Time * WindSpeed;
float wa = radians(WindDirDeg);
float2 wind = float2(sin(wa), -cos(wa));          // world X = east, world Y = south
float slick = smoothstep(0.35, 0.75, w.vn(p / 85.0 + t * 0.004 * wind)) * SlickAmt;
float2 grad = float2(0.0, 0.0);
float crest = 0.0;
// domain warp: bends every wave train so no straight crest lines survive (the first pass read as corduroy)
float2 warp = float2(w.vn(p / 23.0 + t * 0.02), w.vn(p / 23.0 + float2(7.3, 1.9) - t * 0.02)) - 0.5;
warp += 0.5 * (float2(w.vn(p / 7.0 + 3.1), w.vn(p / 7.0 + 5.7)) - 0.5);
float2 pw = p + warp * WarpM;
[unroll] for (int i = 0; i < 16; i++) {
  float fi = (float)i;
  float lambda = 7.0 * pow(0.78, fi);               // 7 m down to about 0.2 m
  float k = 6.2831853 / lambda;
  float ang = wa + (w.h(float2(fi, 3.7)) - 0.5) * 2.8;
  float2 d = float2(sin(ang), -cos(ang));
  float amp = lambda * 0.008 * (0.55 + 0.9 * w.h(float2(fi, 1.3))) * (1.0 - 0.75 * slick * saturate(1.2 - lambda / 4.0));
  float speed = sqrt(9.81 / k);
  float ph = k * dot(d, (fi < 6.0 ? pw : p + warp * WarpM * 0.4)) - speed * k * t * 0.35 + w.h(float2(fi, 9.1)) * 6.2831853;
  float fade = saturate(1.0 - dist / (FadeDistM * lambda / 3.0));
  float c = cos(ph);
  grad += d * (amp * k * c) * fade;
  crest += sin(ph) * fade * saturate(lambda / 3.0);
}
// fine capillary noise close up
float nz = w.vn(p * 1.9 + t * 0.35 * wind) - w.vn(p * 1.9 + float2(0.37, 0.0) + t * 0.35 * wind);
float nzy = w.vn(p * 1.9 + t * 0.35 * wind) - w.vn(p * 1.9 + float2(0.0, 0.37) + t * 0.35 * wind);
grad += float2(nz, nzy) * 0.30 * saturate(1.0 - dist / 120.0) * (1.0 - slick);
grad *= WaveStrength;
float3 nrm = normalize(float3(-grad.x, -grad.y, 1.0));
// foam: sparse crest caps and long boat-wake streaks
float wake = smoothstep(0.88, 0.98, w.vn(float2(dot(pw, wind) / 90.0, dot(pw, float2(-wind.y, wind.x)) / 1.6) + t * 0.01));
float cap = smoothstep(3.0, 4.2, crest) * smoothstep(0.6, 0.95, w.vn(p / 3.0 + t * 0.05));
float foam = saturate((cap + wake * 0.6) * FoamAmt * (1.0 - slick));
float depthTone = w.vn(p / 240.0 + 3.0);
float3 base = lerp(DeepCol, ShallowCol, 0.35 + 0.4 * depthTone);
base = lerp(base, FoamCol, foam);
OutNormal = nrm;
OutRough = lerp(lerp(RoughNear, RoughFar, saturate(dist / 2500.0)) * lerp(1.0, 0.55, slick), 0.6, foam);
OutSpec = Spec;
return base;
"""

PROP_NOTE = "vertex colour RGB = linear base colour, A = roughness"


def custom_node(wc, unreal, m, code, inputs, outputs, x=200, y=0, ret=None):
    MEL = unreal.MaterialEditingLibrary
    node = wc._expr(m, unreal.MaterialExpressionCustom, x, y)
    node.set_editor_property("output_type", ret or unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    node.set_editor_property("code", code)
    ins = []
    for name in inputs:
        ci = unreal.CustomInput()
        ci.set_editor_property("input_name", name)
        ins.append(ci)
    node.set_editor_property("inputs", ins)
    outs = []
    for name, typ in outputs:
        co = unreal.CustomOutput()
        co.set_editor_property("output_name", name)
        co.set_editor_property("output_type", typ)
        outs.append(co)
    node.set_editor_property("additional_outputs", outs)
    for name, src in inputs.items():
        if not MEL.connect_material_expressions(src, "", node, name):
            raise RuntimeError("could not connect Custom input " + name)
    return node


def fresh_material(wc, unreal, name):
    EAL = unreal.EditorAssetLibrary
    MEL = unreal.MaterialEditingLibrary
    EAL.make_directory(DEST)
    path = "%s/%s" % (DEST, name)
    exists = EAL.does_asset_exist(path)
    m = unreal.load_asset(path) if exists else wc._new_material(path)
    if m is None:
        raise RuntimeError("could not create " + path)
    if exists:
        MEL.delete_all_material_expressions(m)
    return m, path


def finish(wc, unreal, m, path):
    MEL = unreal.MaterialEditingLibrary
    errors = MEL.recompile_material(m)
    if errors:
        raise RuntimeError("%s failed to compile: %s" % (path, "; ".join(str(e) for e in errors)))
    if not unreal.EditorAssetLibrary.save_loaded_asset(m):
        raise RuntimeError("could not save " + path)
    wc.log("saved", path)


def vec_inputs(wc, unreal, m, vectors, inputs, k0):
    MEL = unreal.MaterialEditingLibrary
    k = k0
    for name, rgb in vectors:
        v = wc._vparam(m, name, rgb, -1400, -400 + 80 * k)
        mask = wc._expr(m, unreal.MaterialExpressionComponentMask, -1200, -400 + 80 * k)
        for ch, on in zip("rgba", (True, True, True, False)):
            mask.set_editor_property(ch, on)
        MEL.connect_material_expressions(v, "", mask, "")
        inputs[name] = mask
        k += 1
    return k


def make_water(wc, unreal):
    MEL = unreal.MaterialEditingLibrary
    m, path = fresh_material(wc, unreal, "M_GT_RiverWater")
    wc.set_props(m, required=("blend_mode",), blend_mode=unreal.BlendMode.BLEND_OPAQUE)
    try:
        m.set_editor_property("tangent_space_normal", False)       # the Custom node writes a world-space normal
    except Exception as exc:  # noqa: BLE001
        wc.warn("tangent_space_normal not set: %s" % exc)
    inputs = {"P": wc._expr(m, unreal.MaterialExpressionWorldPosition, -1400, -600),
              "CP": wc._expr(m, unreal.MaterialExpressionCameraPositionWS, -1400, -540),
              "Time": wc._expr(m, unreal.MaterialExpressionTime, -1400, -480)}
    k = 0
    for name, value in WATER_SCALARS:
        inputs[name] = wc._sparam(m, name, value, -1600, -400 + 80 * k)
        k += 1
    vec_inputs(wc, unreal, m, WATER_VECTORS, inputs, k)
    node = custom_node(wc, unreal, m, WATER_HLSL, inputs,
                       [("OutNormal", unreal.CustomMaterialOutputType.CMOT_FLOAT3), ("OutRough", unreal.CustomMaterialOutputType.CMOT_FLOAT1),
                        ("OutSpec", unreal.CustomMaterialOutputType.CMOT_FLOAT1)])
    MEL.connect_material_property(node, "", unreal.MaterialProperty.MP_BASE_COLOR)
    MEL.connect_material_property(node, "OutNormal", unreal.MaterialProperty.MP_NORMAL)
    MEL.connect_material_property(node, "OutRough", unreal.MaterialProperty.MP_ROUGHNESS)
    MEL.connect_material_property(node, "OutSpec", unreal.MaterialProperty.MP_SPECULAR)
    finish(wc, unreal, m, path)
    return m


def import_mesh(wc, unreal, glb, name):
    mesh = wc._import_glb(glb, DEST, name, True)
    return mesh


def set_mesh_material(unreal, mesh, material):
    try:
        mesh.set_material(0, material)
    except Exception:  # noqa: BLE001
        mats = mesh.get_editor_property("static_materials")
        if mats:
            mats[0].set_editor_property("material_interface", material)
            mesh.set_editor_property("static_materials", mats)
    unreal.EditorAssetLibrary.save_loaded_asset(mesh)


def water(wc, unreal):
    m = make_water(wc, unreal)
    glb = os.path.join(wc.project_dir(), "Content", "GroundTruthData", "RiverWater", MISSION + "_water.glb")
    if not os.path.isfile(glb):
        raise RuntimeError("missing %s (run Tools/river_water/gen_water.py)" % glb)
    mesh = import_mesh(wc, unreal, glb, "SM_GT_RiverWater")
    set_mesh_material(unreal, mesh, m)
    return {"material": m.get_path_name(), "mesh": mesh.get_path_name()}


def make_prop_material(wc, unreal):
    MEL = unreal.MaterialEditingLibrary
    m, path = fresh_material(wc, unreal, "M_GT_PropVC")
    vc = wc._expr(m, unreal.MaterialExpressionVertexColor, -600, 0)
    # The glb colours are LINEAR bytes, but Unreal stores vertex colours as sRGB bytes and the node decodes them: re-encode (exact sRGB curve) to get the
    # intended linear albedo back (first packaged stills: trees and dark paints came out near-black).
    enc = custom_node(wc, unreal, m, "float3 c = saturate(VC.rgb); return lerp(1.055 * pow(c, 1.0 / 2.4) - 0.055, c * 12.92, step(c, 0.0031308));",
                      {"VC": vc}, [], -300, 0)
    MEL.connect_material_property(enc, "", unreal.MaterialProperty.MP_BASE_COLOR)
    MEL.connect_material_property(vc, "A", unreal.MaterialProperty.MP_ROUGHNESS)
    MEL.connect_material_property(wc._sparam(m, "Spec", 0.45, -600, 200), "", unreal.MaterialProperty.MP_SPECULAR)
    finish(wc, unreal, m, path)
    return m


def props(wc, unreal):
    folder = os.path.join(wc.project_dir(), "Content", "GroundTruthData", "StreetProps")
    index = json.load(open(os.path.join(folder, "props_index.json")))
    m = make_prop_material(wc, unreal)
    done = []
    entries = index.get("files") or index.get("meshes") or index
    for e in entries:
        f = e["file"] if isinstance(e, dict) else e
        if not f.endswith(".glb") or (isinstance(e, dict) and int(e.get("lod", 0)) != 0):
            continue                                      # LOD0 only: the game draws them with hierarchical instancing and distance culling
        name = "SM_GT_Prop_" + os.path.splitext(os.path.basename(f))[0]
        mesh = import_mesh(wc, unreal, os.path.join(folder, f), name)
        set_mesh_material(unreal, mesh, m)
        done.append(mesh.get_path_name())
    return {"material": m.get_path_name(), "meshes": done}


GROUND_HLSL = r"""
float2 g = P.xy / 100.0;
float n1 = frac(sin(dot(floor(g * 9.0), float2(12.9898, 78.233))) * 43758.5453);
float aa = fwidth(g.x) * 9.0;
float grain = lerp(0.92 + 0.16 * n1, 1.0, saturate(aa));
OutRough = saturate(Rough * (0.9 + 0.2 * n1));
return Albedo * grain;
"""


def ground(wc, unreal):
    EAL = unreal.EditorAssetLibrary
    MEL = unreal.MaterialEditingLibrary
    folder = os.path.join(wc.project_dir(), "Content", "GroundTruthData", "StreetScene", MISSION)
    manifest = json.load(open(os.path.join(folder, "manifest.json")))
    tex_png = os.path.join(folder, "ground_albedo.png")
    task = unreal.AssetImportTask()
    for key, value in (("filename", tex_png), ("destination_path", DEST), ("destination_name", "T_GT_StreetGround_Albedo"), ("automated", True),
                       ("replace_existing", True), ("save", False)):
        task.set_editor_property(key, value)
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    tex = unreal.load_asset(DEST + "/T_GT_StreetGround_Albedo")
    wc.set_props(tex, srgb=True, never_stream=False)
    try:
        tex.set_editor_property("power_of_two_mode", unreal.TexturePowerOfTwoSetting.STRETCH_TO_POWER_OF_TWO)   # 4000 x 5600: mips need a power of two
        tex.set_editor_property("max_texture_size", 8192)
        tex.set_editor_property("lod_group", unreal.TextureGroup.TEXTUREGROUP_WORLD)
    except Exception as exc:  # noqa: BLE001
        wc.warn("ground texture settings: %s" % exc)
    EAL.save_loaded_asset(tex)
    m, path = fresh_material(wc, unreal, "M_GT_StreetGround")
    ts = wc._expr(m, unreal.MaterialExpressionTextureSampleParameter2D, -900, 0)
    ts.set_editor_property("parameter_name", "GroundAlbedo")
    ts.set_editor_property("texture", tex)
    inputs = {"P": wc._expr(m, unreal.MaterialExpressionWorldPosition, -900, -200), "Albedo": None, "Rough": wc._sparam(m, "Rough", 0.86, -900, 200)}
    rgb = wc._expr(m, unreal.MaterialExpressionComponentMask, -700, 0)
    for ch, on in zip("rgba", (True, True, True, False)):
        rgb.set_editor_property(ch, on)
    MEL.connect_material_expressions(ts, "RGB", rgb, "")
    inputs["Albedo"] = rgb
    node = custom_node(wc, unreal, m, GROUND_HLSL, inputs, [("OutRough", unreal.CustomMaterialOutputType.CMOT_FLOAT1)])
    MEL.connect_material_property(node, "", unreal.MaterialProperty.MP_BASE_COLOR)
    MEL.connect_material_property(node, "OutRough", unreal.MaterialProperty.MP_ROUGHNESS)
    finish(wc, unreal, m, path)
    meshes = []
    glbs = sorted(f for f in os.listdir(folder) if f.startswith("ground") and f.endswith(".glb"))
    for f in glbs:
        name = "SM_GT_StreetGround_" + os.path.splitext(f)[0].replace("ground", "").strip("_") if f != "ground.glb" else "SM_GT_StreetGround"
        mesh = import_mesh(wc, unreal, os.path.join(folder, f), name)
        set_mesh_material(unreal, mesh, m)
        meshes.append(mesh.get_path_name())
    return {"material": m.get_path_name(), "texture": tex.get_path_name(), "meshes": meshes, "manifest_extent": manifest.get("extent")}


def main(argv=None):
    args = list(sys.argv[1:] if argv is None else argv)
    import unreal
    import world_common as wc
    result = {"ok": True}
    try:
        if "--water" in args:
            result["water"] = water(wc, unreal)
        if "--props" in args:
            result["props"] = props(wc, unreal)
        if "--ground" in args:
            result["ground"] = ground(wc, unreal)
    except Exception as exc:  # noqa: BLE001
        result = {"ok": False, "error": str(exc)}
        wc.warn("look_street_scene failed: %s" % exc)
    wc.write_result("look_street_scene", result)
    wc.log("RESULT", "OK" if result.get("ok") else "FAILED", json.dumps(result)[:600])
    if "--quit" in args:
        wc.quit_editor()
    return 0 if result.get("ok") else 1


if __name__ == "__main__":
    main()
