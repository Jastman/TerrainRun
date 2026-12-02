"""Close-range detail for Cesium World Terrain (2026-12-01, Jake: low missions such as PETREL Waimea "look kinda flat").

Builds, INSIDE the editor (Windows: windows\\Run-EditorScript.ps1 -Cmd -NoStylus -Script Unreal\\GroundTruth\\Scripts\\look_terrain_detail.py -ScriptArgs "--quit"):

  /Game/GroundTruth/Materials/Terrain/M_GT_TerrainDetail      a COPY of the plugin's M_CesiumBaseMaterial (the plugin asset is never edited) with one
                                                               Custom HLSL node between its MaterialAttributeLayers node and the output
  /Game/GroundTruth/Materials/Terrain/MI_GT_TerrainDetail     a COPY of MI_CesiumThreeOverlaysAndClipping (same layer stack: glTF, Overlay0..2, Clipping,
                                                               and its CesiumMaterialUserData) re-parented to the copy above

/Game/GroundTruth/Materials is in DirectoriesToAlwaysCook, so the packaged game can load the instance by path. GTFlyLookSubsystem puts it on the
Cesium World Terrain tileset at world start (gt.Look.TerrainDetail, -GTNoTerrainDetail for an A/B).

What the node does (picture only: no geometry changes, flight, collision and the radar floor never see it):
  - classifies each pixel from the imagery colour (green -> vegetation, otherwise rock / soil) and the mesh slope;
  - adds four octaves of world-space value noise (24 m, 6 m, 1.6 m, 0.45 m) as a bump (perturbed world normal) and as albedo variation:
    canopy clumps on vegetation, grain plus horizontal strata bands on steep rock;
  - cavity darkening (ambient occlusion) and a roughness split by class;
  - every octave fades out once it is under ~3 pixels (no shimmer), and the whole effect fades with distance (FadeStartM .. FadeEndM), so from altitude
    the terrain looks exactly as before and the imagery keeps the colour.
Every value is a scalar parameter on MI_GT_TerrainDetail: tune the instance, no rebuild. --rebuild re-creates both assets.
"""
import os
import sys

sys.dont_write_bytecode = True
HERE = os.path.dirname(os.path.abspath(__file__))
if HERE not in sys.path:
    sys.path.insert(0, HERE)

FOLDER = "/Game/GroundTruth/Materials/Terrain"
BASE_SRC = "/CesiumForUnreal/Materials/M_CesiumBaseMaterial"
MI_SRC = "/CesiumForUnreal/Materials/Instances/MI_CesiumThreeOverlaysAndClipping"
M_PATH = FOLDER + "/M_GT_TerrainDetail"
MI_PATH = FOLDER + "/MI_GT_TerrainDetail"

# v2 2026-12-01 (Jake: "turn it up" after the first A/B moved pixels by only 1-4 / 255): stronger bump, albedo, canopy, strata and cavity, later fade.
SCALARS = [
    ("DetailStrength", 1.0),   # master 0..1
    ("FadeStartM", 300.0),     # full detail nearer than this (metres from the camera)   v1 150
    ("FadeEndM", 3000.0),      # no detail beyond this                                   v1 1800
    ("BumpStrength", 2.2),     # v1 1.0
    ("AlbedoVar", 0.6),        # albedo variation from the noise height                   v1 0.35
    ("CanopyClump", 1.8),      # extra relief and shadowing on vegetation                v1 1.0
    ("StrataStrength", 0.9),   # horizontal bands on steep rock                          v1 0.5
    ("StrataSpacingM", 3.2),
    ("CavityAO", 0.7),         # v1 0.45
    ("HueVar", 0.7),           # yellow-green / blue-green drift on vegetation           v1 0.5
    ("GreenGain", 6.0),        # how quickly a green pixel counts as vegetation
    ("RoughVeg", 0.92),
    ("RoughRock", 0.78),
]

CODE = r"""
struct GTD {
  float hash(float3 p) { p = frac(p * 0.1031); p += dot(p, p.zyx + 31.32); return frac((p.x + p.y) * p.z); }
  // value noise with analytic derivatives: (value 0..1, d/dx, d/dy, d/dz)
  float4 vnd(float3 x) {
    float3 i = floor(x); float3 f = frac(x);
    float3 u = f * f * (3.0 - 2.0 * f); float3 du = 6.0 * f * (1.0 - f);
    float a = hash(i);                      float b = hash(i + float3(1, 0, 0));
    float c = hash(i + float3(0, 1, 0));    float d = hash(i + float3(1, 1, 0));
    float e = hash(i + float3(0, 0, 1));    float f1 = hash(i + float3(1, 0, 1));
    float g = hash(i + float3(0, 1, 1));    float h = hash(i + float3(1, 1, 1));
    float k1 = b - a, k2 = c - a, k3 = e - a, k4 = a - b - c + d, k5 = a - c - e + g, k6 = a - b - e + f1, k7 = -a + b + c - d + e - f1 - g + h;
    float v = a + k1 * u.x + k2 * u.y + k3 * u.z + k4 * u.x * u.y + k5 * u.y * u.z + k6 * u.z * u.x + k7 * u.x * u.y * u.z;
    float3 dv = du * float3(k1 + k4 * u.y + k6 * u.z + k7 * u.y * u.z,
                            k2 + k5 * u.z + k4 * u.x + k7 * u.z * u.x,
                            k3 + k6 * u.x + k5 * u.y + k7 * u.x * u.y);
    return float4(v, dv);
  }
};
GTD g;
float3 n0 = normalize(VN);
float3 bc = BC;
OutNormal = n0;
OutRough = R;
OutAO = AO;
float fade = saturate(DetailStrength) * (1.0 - smoothstep(FadeStartM, max(FadeEndM, FadeStartM + 1.0), D / 100.0));
if (fade > 0.002) {
  float3 pm = P / 100.0;
  float pix = max(length(ddx(pm)), length(ddy(pm))) + 1e-4;     // metres per pixel
  float green = saturate((bc.g - max(bc.r, bc.b)) * GreenGain + 0.1);
  float slope = saturate((1.0 - n0.z) * 2.2);
  float veg = saturate(green * (1.0 - 0.7 * slope));
  float rock = 1.0 - veg;
  const float S[4] = { 24.0, 6.0, 1.6, 0.45 };
  const float A[4] = { 2.0, 0.6, 0.18, 0.05 };                  // relief per octave, metres
  float h = 0.0; float3 gr = float3(0, 0, 0); float wsum = 0.0;
  [unroll] for (int o = 0; o < 4; o++) {
    float aa = saturate(1.0 - pix * 2.0 / S[o]);                  // v2: keep an octave down to ~2 px (v1 3 px)
    float amp = A[o] * aa * (o > 0 && o < 3 ? lerp(1.0, 1.0 + CanopyClump, veg) : 1.0);
    float4 nz = g.vnd(pm / S[o] + float(o) * 17.31);
    h += amp * nz.x; gr += amp * nz.yzw / S[o]; wsum += amp;
  }
  float hn = wsum > 1e-4 ? h / wsum - 0.5 : 0.0;                  // -0.5..0.5
  // bump: tilt the normal against the noise gradient (tangential part only)
  float3 gt = gr - dot(gr, n0) * n0;
  float3 nd = normalize(n0 - BumpStrength * gt);
  // albedo
  float m = exp2(AlbedoVar * 2.0 * hn * lerp(0.6, 1.0 + 0.5 * CanopyClump, veg));   // v2: exp2 keeps it positive and symmetric in stops
  float4 hz = g.vnd(pm / 12.0 + 3.7);
  float3 tint = lerp(float3(1.07, 1.04, 0.86), float3(0.90, 1.0, 1.08), hz.x);
  float3 c = bc * m * lerp(float3(1, 1, 1), tint, veg * HueVar);
  float warp = g.vnd(pm / 9.0 + 11.1).x;
  float band = sin(6.2831853 * (pm.z + warp * 4.0) / max(StrataSpacingM, 0.3));
  float bandAA = saturate(1.0 - pix * 4.0 / max(StrataSpacingM, 0.3));
  c *= 1.0 + StrataStrength * 0.22 * band * slope * rock * bandAA;
  float ao = lerp(1.0, saturate(0.55 + 1.3 * (hn + 0.5) * 0.7), CavityAO * lerp(0.6, 1.0, veg));
  float rg = saturate(lerp(RoughRock, RoughVeg, veg) + 0.1 * hn);
  bc = lerp(bc, max(c, 0.0), fade);
  OutNormal = normalize(lerp(n0, nd, fade));
  OutRough = lerp(R, rg, fade);
  OutAO = AO * lerp(1.0, ao, fade);
}
return bc;
"""


def _norm(s):
    return str(s).replace(" ", "").lower()


def build_graph(wc, unreal, m):
    MEL = unreal.MaterialEditingLibrary
    layers = MEL.get_material_property_input_node(m, unreal.MaterialProperty.MP_MATERIAL_ATTRIBUTES)
    if layers is None or layers.get_class().get_name() != "MaterialExpressionMaterialAttributeLayers":
        raise RuntimeError("the copied base material has no MaterialAttributeLayers node on its output (found %r)" % (layers,))
    MEL.disconnect_material_property(m, unreal.MaterialProperty.MP_MATERIAL_ATTRIBUTES)
    brk = wc._expr(m, unreal.MaterialExpressionBreakMaterialAttributes, 300, 0)
    mk = wc._expr(m, unreal.MaterialExpressionMakeMaterialAttributes, 1100, 0)
    if not MEL.connect_material_expressions(layers, "", brk, ""):
        raise RuntimeError("could not connect the layer stack to BreakMaterialAttributes")
    outs = [str(n) for n in MEL.get_material_expression_output_names(brk)]
    ins = [str(n) for n in MEL.get_material_expression_input_names(mk)]
    in_by = {_norm(n): n for n in ins}
    wc.log("break outputs:", outs)
    wc.log("make inputs:", ins)
    overridden = {"basecolor", "normal", "roughness", "ambientocclusion"}
    pins = {}
    passed = []
    for o in outs:
        k = _norm(o)
        if k in overridden:
            pins[k] = o
            continue
        if k in in_by and MEL.connect_material_expressions(brk, o, mk, in_by[k]):
            passed.append(o)
    missing = overridden - set(pins)
    if missing or not all(k in in_by for k in overridden):
        raise RuntimeError("pin names not found: break %s, make %s" % (outs, ins))

    inputs = {}
    k = 0

    def pos(i):
        return 300, 500 + 70 * i
    inputs["BC"] = (brk, pins["basecolor"])
    inputs["R"] = (brk, pins["roughness"])
    inputs["AO"] = (brk, pins["ambientocclusion"])
    inputs["P"] = (wc._expr(m, unreal.MaterialExpressionWorldPosition, *pos(k)), ""); k += 1
    inputs["VN"] = (wc._expr(m, unreal.MaterialExpressionVertexNormalWS, *pos(k)), ""); k += 1
    inputs["D"] = (wc._expr(m, unreal.MaterialExpressionPixelDepth, *pos(k)), ""); k += 1
    for name, value in SCALARS:
        inputs[name] = (wc._sparam(m, name, value, *pos(k)), ""); k += 1
        try:
            inputs[name][0].set_editor_property("group", "GT Terrain Detail")
        except Exception:  # noqa: BLE001
            pass

    node = wc._expr(m, unreal.MaterialExpressionCustom, 750, 300)
    node.set_editor_property("description", "GT_TerrainDetail")
    node.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    node.set_editor_property("code", CODE)
    cins = []
    for name in inputs:
        ci = unreal.CustomInput()
        ci.set_editor_property("input_name", name)
        cins.append(ci)
    node.set_editor_property("inputs", cins)
    couts = []
    for out_name, out_type in (("OutNormal", unreal.CustomMaterialOutputType.CMOT_FLOAT3),
                               ("OutRough", unreal.CustomMaterialOutputType.CMOT_FLOAT1),
                               ("OutAO", unreal.CustomMaterialOutputType.CMOT_FLOAT1)):
        co = unreal.CustomOutput()
        co.set_editor_property("output_name", out_name)
        co.set_editor_property("output_type", out_type)
        couts.append(co)
    node.set_editor_property("additional_outputs", couts)
    for name, (src, pin) in inputs.items():
        if not MEL.connect_material_expressions(src, pin, node, name):
            raise RuntimeError("could not connect Custom input %s" % name)
    for src_pin, dst in (("", "basecolor"), ("OutNormal", "normal"), ("OutRough", "roughness"), ("OutAO", "ambientocclusion")):
        if not MEL.connect_material_expressions(node, src_pin, mk, in_by[dst]):
            raise RuntimeError("could not connect Custom output %r to %s" % (src_pin, in_by[dst]))
    if not MEL.connect_material_property(mk, "", unreal.MaterialProperty.MP_MATERIAL_ATTRIBUTES):
        raise RuntimeError("could not connect MakeMaterialAttributes to the output")
    return passed


def ensure_assets(wc, unreal, rebuild=False):
    EAL = unreal.EditorAssetLibrary
    MEL = unreal.MaterialEditingLibrary
    report = {}
    if rebuild:
        for p in (MI_PATH, M_PATH):           # only the two assets this script creates
            if EAL.does_asset_exist(p):
                EAL.delete_asset(p)
    if not EAL.does_asset_exist(M_PATH):
        m = EAL.duplicate_asset(BASE_SRC, M_PATH)
        if m is None:
            raise RuntimeError("could not duplicate " + BASE_SRC)
        report["passed_through"] = build_graph(wc, unreal, m)
        # The Custom node writes a WORLD-space normal (the terrain tiles carry no useful tangents); the copied glTF layer's flat tangent normal is replaced.
        wc.set_props(m, required=("tangent_space_normal",), tangent_space_normal=False)
        errors = MEL.recompile_material(m)
        if errors:
            raise RuntimeError("terrain detail material failed to compile: %s" % "; ".join(str(e) for e in errors))
        if not EAL.save_loaded_asset(m):
            raise RuntimeError("could not save " + M_PATH)
        wc.log("created", M_PATH)
    m = unreal.load_asset(M_PATH)
    if not EAL.does_asset_exist(MI_PATH):
        mi = EAL.duplicate_asset(MI_SRC, MI_PATH)
        if mi is None:
            raise RuntimeError("could not duplicate " + MI_SRC)
        before = sorted(str(n) for n in MEL.get_scalar_parameter_names(mi))
        MEL.set_material_instance_parent(mi, m)
        try:
            MEL.update_material_instance(mi)
        except Exception as exc:  # noqa: BLE001
            wc.warn("update_material_instance:", exc)
        after = sorted(str(n) for n in MEL.get_scalar_parameter_names(mi))
        report["mi_scalars_before"] = before
        report["mi_scalars_after"] = after
        lost = [n for n in before if n not in after]
        if lost:
            raise RuntimeError("re-parenting lost the Cesium layer parameters %s (layer stack not kept)" % lost)
        if not EAL.save_loaded_asset(mi):
            raise RuntimeError("could not save " + MI_PATH)
        wc.log("created", MI_PATH)
    mi = unreal.load_asset(MI_PATH)
    report["mi_parent"] = mi.get_editor_property("parent").get_path_name()
    report["mi_user_data"] = [u.get_class().get_name() for u in (mi.get_editor_property("asset_user_data") or []) if u]
    report["mi_textures"] = [str(n) for n in MEL.get_texture_parameter_names(mi)]
    if "CesiumMaterialUserData" not in report["mi_user_data"]:
        raise RuntimeError("MI_GT_TerrainDetail has no CesiumMaterialUserData: overlays would not bind")
    return report


def main(argv=None):
    args = list(sys.argv[1:] if argv is None else argv)
    import unreal
    import world_common as wc
    ok = True
    try:
        report = ensure_assets(wc, unreal, rebuild="--rebuild" in args)
        report.update({"ok": True, "material": M_PATH, "instance": MI_PATH})
        wc.write_result("look_terrain_detail", report)
    except Exception as exc:  # noqa: BLE001
        import traceback
        wc.error(str(exc))
        wc.error(traceback.format_exc())
        wc.write_result("look_terrain_detail", {"ok": False, "error": str(exc)})
        ok = False
    wc.log("DONE", "ALL OK" if ok else "FAILED")
    if "--quit" in args:
        wc.quit_editor()
    return 0 if ok else 1


if __name__ == "__main__":
    main()
