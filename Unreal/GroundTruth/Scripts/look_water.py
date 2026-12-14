"""Real water for TERRAIN RUN ARCADE (2026-12-08). Builds, INSIDE the editor (windows\\Run-EditorScript.ps1 -Cmd -NoStylus -Script Unreal\\GroundTruth\\Scripts\\look_water.py -ScriptArgs "--quit"):

  /Game/GroundTruth/Materials/Water/M_GT_TerrainWater   a COPY of the plugin's M_CesiumBaseMaterial with the same Custom node as M_GT_TerrainDetail PLUS a water block driven by Cesium's
                                                        water mask (MF_CesiumWaterMaskSample, OnlyWater / OnlyLand): wave normals, deep/shallow tint over the imagery, shoreline foam,
                                                        distance-aware roughness (the waves that are too small for a pixel become roughness, so the sun glitter path survives)
  /Game/GroundTruth/Materials/Water/MI_GT_TerrainWater  a COPY of MI_CesiumThreeOverlaysAndClippingAndWater re-parented to it (the tileset's "water material": tiles that touch water)
  /Game/GroundTruth/Materials/Water/M_GT_Sea            opaque sea for the Free Fly sea plane (Look/GTSeaPlane.cpp): same waves, world position offset that bends the plane with the
                                                        Earth's curve, dithered fade at the far edge

Picture only: no geometry, flight, collision or radar-floor change. /Game/GroundTruth/Materials is in DirectoriesToAlwaysCook. --rebuild re-creates the three assets.
"""
import os
import sys

sys.dont_write_bytecode = True
HERE = os.path.dirname(os.path.abspath(__file__))
if HERE not in sys.path:
    sys.path.insert(0, HERE)

FOLDER = "/Game/GroundTruth/Materials/Water"
BASE_SRC = "/CesiumForUnreal/Materials/M_CesiumBaseMaterial"
MI_SRC = "/CesiumForUnreal/Materials/Instances/MI_CesiumThreeOverlaysAndClippingAndWater"
MASK_FN = "/CesiumForUnreal/Materials/CesiumWaterMaterialFunctions/MF_CesiumWaterMaskSample"
M_TERRAIN = FOLDER + "/M_GT_TerrainWater"
MI_TERRAIN = FOLDER + "/MI_GT_TerrainWater"
M_SEA = FOLDER + "/M_GT_Sea"

# Scalar and vector parameters shared by both materials (tune the instance / MID, no rebuild).
WATER_SCALARS = [
    ("WaveStrength", 1.0),     # slope scale of the seven waves
    ("WaterRoughNear", 0.05),  # roughness of a calm patch up close
    ("FoamAmount", 0.35),      # whitecaps (steep crests) and the shore line
    ("WindDirDeg", 35.0),
    ("WaterOn", 1.0),          # 0 = the plain land shading everywhere (a switch for A/B and the fast tier)
]
WATER_VECTORS = [
    ("DeepColor", (0.004, 0.026, 0.040)),
    ("ShallowColor", (0.020, 0.085, 0.095)),
]

# Shared block: needs P (world cm), VN, CamP (world cm), Time, WaveStrength, WaterRoughNear, FoamAmount, WindDirDeg, DeepColor, ShallowColor, bcIn (the colour to tint).
# Leaves wN (world normal), wBC, wR, wFoam.
WATER_BLOCK = r"""
float2 wp = P.xy * 0.01;
float wpix = max(length(ddx(wp)), length(ddy(wp))) + 1e-4;
// 2026-12-11: the seven sines used to line up in a cross-hatch lattice (perpendicular pairs of near-equal wavelength read as boxy tiles on the water). Now: wavelengths with an irrational-ish ratio (about
// 2.1), directions spread within +-60 deg of the wind with no mirrored pairs, each phase warped by a low-frequency value noise (rotated and offset per wave, so no two waves share a lattice),
// and the amplitude modulated by a 600 m gust field. Three noise evaluations in all, shared by the seven waves.
const float WL[7] = { 91.0, 43.3, 20.1, 9.3, 4.4, 2.05, 0.97 };
const float WS[7] = { 0.050, 0.060, 0.070, 0.075, 0.075, 0.065, 0.055 };
const float WA[7] = { 0.05, 0.71, -0.62, 1.03, -0.28, -1.04, 0.41 };
float2 wq1 = wp / 170.0 + float2(11.3, 5.7); float2 wi1 = floor(wq1); float2 wf1 = frac(wq1); wf1 = wf1 * wf1 * (3.0 - 2.0 * wf1);
float wn1 = lerp(lerp(frac(sin(dot(wi1, float2(127.1, 311.7))) * 43758.5453), frac(sin(dot(wi1 + float2(1, 0), float2(127.1, 311.7))) * 43758.5453), wf1.x),
                 lerp(frac(sin(dot(wi1 + float2(0, 1), float2(127.1, 311.7))) * 43758.5453), frac(sin(dot(wi1 + float2(1, 1), float2(127.1, 311.7))) * 43758.5453), wf1.x), wf1.y);
float2 wq2 = float2(wp.x * 0.8 - wp.y * 0.6, wp.x * 0.6 + wp.y * 0.8) / 47.0 + float2(3.1, 17.9); float2 wi2 = floor(wq2); float2 wf2 = frac(wq2); wf2 = wf2 * wf2 * (3.0 - 2.0 * wf2);
float wn2 = lerp(lerp(frac(sin(dot(wi2, float2(269.5, 183.3))) * 43758.5453), frac(sin(dot(wi2 + float2(1, 0), float2(269.5, 183.3))) * 43758.5453), wf2.x),
                 lerp(frac(sin(dot(wi2 + float2(0, 1), float2(269.5, 183.3))) * 43758.5453), frac(sin(dot(wi2 + float2(1, 1), float2(269.5, 183.3))) * 43758.5453), wf2.x), wf2.y);
float2 wq3 = float2(wp.x * 0.5 + wp.y * 0.866, -wp.x * 0.866 + wp.y * 0.5) / 600.0 + float2(29.4, 2.2); float2 wi3 = floor(wq3); float2 wf3 = frac(wq3); wf3 = wf3 * wf3 * (3.0 - 2.0 * wf3);
float wn3 = lerp(lerp(frac(sin(dot(wi3, float2(419.2, 371.9))) * 43758.5453), frac(sin(dot(wi3 + float2(1, 0), float2(419.2, 371.9))) * 43758.5453), wf3.x),
                 lerp(frac(sin(dot(wi3 + float2(0, 1), float2(419.2, 371.9))) * 43758.5453), frac(sin(dot(wi3 + float2(1, 1), float2(419.2, 371.9))) * 43758.5453), wf3.x), wf3.y);
float2 wg = float2(0, 0); float wlost = 0.0; float wfar = 0.0;
[unroll] for (int wi = 0; wi < 7; wi++) {
  float k = 6.2831853 / WL[wi];
  float ang = radians(WindDirDeg) + WA[wi];
  float2 dir = float2(cos(ang), sin(ang));
  float warp = (wn1 - 0.5) * 5.0 + (wn2 - 0.5) * 2.6 * (1.0 + 0.25 * float(wi));
  float ph = dot(dir, wp) * k + Time * sqrt(9.81 * k) * 0.5 + float(wi) * 1.7 + warp;
  float aa = saturate(1.0 - wpix * 2.0 / WL[wi]);
  float s = WS[wi] * WaveStrength * (0.55 + 0.9 * wn3);
  wg += dir * (s * aa * cos(ph));
  wlost += 0.5 * s * s * (1.0 - aa * aa);
  wfar += (WL[wi] > 12.0 ? aa * 0.5 * (0.5 + 0.5 * sin(ph * 0.37 + 2.0)) : 0.0);
}
float3 wn0 = normalize(VN);
float3 wN = normalize(wn0 + float3(-wg.x, -wg.y, 0.0));
float wr0 = WaterRoughNear;
float wR = clamp(sqrt(sqrt(wr0 * wr0 * wr0 * wr0 + 2.0 * wlost)), 0.02, 0.5);
float wsteep = length(wg);
float wFoam = saturate((wsteep - 0.20 * max(WaveStrength, 0.2)) * 9.0) * saturate(1.0 - wlost * 40.0) * FoamAmount;
float tintMix = saturate(0.35 + 0.5 * wfar);
float3 wBC = lerp(DeepColor.rgb, ShallowColor.rgb, tintMix * 0.6);
"""

TERRAIN_WATER_TAIL = r"""
float wmask = saturate(OnlyW + (1.0 - OnlyW) * (1.0 - OnlyL) * Mask) * WaterOn;
// 2026-12-11: at globe-picker distance (kilometres per pixel) the water mask is a coarse low-LOD raster that differs tile to tile, so the shading showed as bright blue squares over the ocean.
// The water is faded out by pixel footprint (full under 150 m/pixel, gone by 1500 m/pixel), leaving the plain ocean imagery.
float2 wpf = P.xy * 0.01; float wpixf = max(length(ddx(wpf)), length(ddy(wpf)));
wmask *= 1.0 - smoothstep(150.0, 1500.0, wpixf);
if (wmask > 0.003) {
""" + WATER_BLOCK + r"""
  float shore = 4.0 * wmask * (1.0 - wmask);                    // peaks mid-transition: the line where the mask goes from land to water
  float deep = smoothstep(0.55, 1.0, wmask);
  float3 col = lerp(bc * 0.55 + ShallowColor.rgb * 0.8, lerp(wBC, bc * 0.35 + wBC * 0.65, 0.45), deep);   // keeps a little of the imagery (reefs, shallows) under the tint
  col = lerp(col, float3(0.85, 0.9, 0.92), saturate(wFoam + shore * FoamAmount * 1.4));
  float rr = lerp(0.6, wR, saturate(1.0 - (wFoam + shore * FoamAmount)));
  float wa = smoothstep(0.1, 0.9, wmask);
  bc = lerp(bc, col, wa);
  OutNormal = normalize(lerp(OutNormal, wN, wa));
  OutRough = lerp(OutRough, rr, wa);
  OutAO = lerp(OutAO, 1.0, wa);
}
"""

SEA_CODE = r"""
float3 VN = float3(0.0, 0.0, 1.0);
float3 bcIn = ShallowColor.rgb;
""" + WATER_BLOCK + r"""
float2 dd = (P.xy - CamP.xy) * 0.01;
float fade = 1.0 - smoothstep(FadeStartM, max(FadeEndM, FadeStartM + 1.0), length(dd));
float3 col = lerp(wBC, float3(0.85, 0.9, 0.92), wFoam);
if (DebugTint > 0.5) { col = float3(1.0, 0.0, 1.0); }
OutNormal = wN;
OutRough = lerp(wR, 0.6, wFoam);
OutAlpha = fade;   // not wired: an opaque sea (a masked one drew nothing on the dynamic-mesh plane); kept so the node's pins stay as built
return col;
"""

SEA_WPO_CODE = r"""
float3 d = P - SeaO.xyz;
float zs = SeaO.z - (d.x * d.x + d.y * d.y) / (2.0 * SeaR);
return float3(0.0, 0.0, zs - P.z);
"""


def _norm(s):
    return str(s).replace(" ", "").lower()


def _custom(wc, unreal, m, name, code, inputs, outputs, x, y, out_type=None):
    node = wc._expr(m, unreal.MaterialExpressionCustom, x, y)
    node.set_editor_property("description", name)
    node.set_editor_property("output_type", out_type or unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    node.set_editor_property("code", code)
    cins = []
    for n in inputs:
        ci = unreal.CustomInput()
        ci.set_editor_property("input_name", n)
        cins.append(ci)
    node.set_editor_property("inputs", cins)
    couts = []
    for out_name, out_type_x in outputs:
        co = unreal.CustomOutput()
        co.set_editor_property("output_name", out_name)
        co.set_editor_property("output_type", out_type_x)
        couts.append(co)
    node.set_editor_property("additional_outputs", couts)
    return node


def _water_params(wc, unreal, m, inputs, pos):
    for name, value in WATER_SCALARS:
        inputs[name] = (wc._sparam(m, name, value, *pos()), "")
        try:
            inputs[name][0].set_editor_property("group", "GT Water")
        except Exception:  # noqa: BLE001
            pass
    for name, rgb in WATER_VECTORS:
        e = wc._vparam(m, name, rgb, *pos())
        try:
            e.set_editor_property("group", "GT Water")
        except Exception:  # noqa: BLE001
            pass
        inputs[name] = (e, "")


def build_terrain_graph(wc, unreal, m):
    import look_terrain_detail as td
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
    overridden = {"basecolor", "normal", "roughness", "ambientocclusion"}
    pins = {}
    for o in outs:
        k = _norm(o)
        if k in overridden:
            pins[k] = o
            continue
        if k in in_by:
            MEL.connect_material_expressions(brk, o, mk, in_by[k])
    if not overridden <= set(pins) or not all(k in in_by for k in overridden):
        raise RuntimeError("pin names not found: break %s, make %s" % (outs, ins))

    inputs = {}
    k = [0]

    def pos():
        k[0] += 1
        return 300, 500 + 70 * k[0]
    inputs["BC"] = (brk, pins["basecolor"])
    inputs["R"] = (brk, pins["roughness"])
    inputs["AO"] = (brk, pins["ambientocclusion"])
    inputs["P"] = (wc._expr(m, unreal.MaterialExpressionWorldPosition, *pos()), "")
    inputs["VN"] = (wc._expr(m, unreal.MaterialExpressionVertexNormalWS, *pos()), "")
    inputs["D"] = (wc._expr(m, unreal.MaterialExpressionPixelDepth, *pos()), "")
    for name, value in td.SCALARS:
        e = wc._sparam(m, name, value, *pos())
        try:
            e.set_editor_property("group", "GT Terrain Detail")
        except Exception:  # noqa: BLE001
            pass
        inputs[name] = (e, "")
    # water
    inputs["CamP"] = (wc._expr(m, unreal.MaterialExpressionCameraPositionWS, *pos()), "")
    inputs["Time"] = (wc._expr(m, unreal.MaterialExpressionTime, *pos()), "")
    for pname, iname, dflt in (("OnlyWater", "OnlyW", 0.0), ("OnlyLand", "OnlyL", 1.0)):
        inputs[iname] = (wc._sparam(m, pname, dflt, *pos()), "")   # the plugin sets both on every tile (global parameters)
    fn = wc._expr(m, unreal.MaterialExpressionMaterialFunctionCall, *pos())
    fn.set_material_function(unreal.load_asset(MASK_FN))
    inputs["Mask"] = (fn, "Result")
    # the plugin sets the mask texture and its UV transform as GLOBAL parameters named WaterMask / WaterMaskTranslationScale: the function declares them
    _water_params(wc, unreal, m, inputs, pos)

    code = td.CODE
    tail = "return bc;\n"
    if code.count(tail) != 1:
        raise RuntimeError("the terrain detail code no longer ends with a single 'return bc;'")
    code = code.replace(tail, TERRAIN_WATER_TAIL + tail)
    node = _custom(wc, unreal, m, "GT_TerrainWater", code, list(inputs.keys()),
                   (("OutNormal", unreal.CustomMaterialOutputType.CMOT_FLOAT3), ("OutRough", unreal.CustomMaterialOutputType.CMOT_FLOAT1), ("OutAO", unreal.CustomMaterialOutputType.CMOT_FLOAT1)), 750, 300)
    for name, (src, pin) in inputs.items():
        if not MEL.connect_material_expressions(src, pin, node, name):
            raise RuntimeError("could not connect Custom input %s (source %s pin %r)" % (name, src.get_class().get_name(), pin))
    for src_pin, dst in (("", "basecolor"), ("OutNormal", "normal"), ("OutRough", "roughness"), ("OutAO", "ambientocclusion")):
        if not MEL.connect_material_expressions(node, src_pin, mk, in_by[dst]):
            raise RuntimeError("could not connect Custom output %r to %s" % (src_pin, in_by[dst]))
    if not MEL.connect_material_property(mk, "", unreal.MaterialProperty.MP_MATERIAL_ATTRIBUTES):
        raise RuntimeError("could not connect MakeMaterialAttributes to the output")


def build_sea_graph(wc, unreal, m, variant="C"):
    MEL = unreal.MaterialEditingLibrary
    wc.set_props(m, required=("blend_mode",), blend_mode=(unreal.BlendMode.BLEND_OPAQUE if variant == "C" else unreal.BlendMode.BLEND_MASKED), tangent_space_normal=False, two_sided=True)
    code = SEA_CODE.replace("OutAlpha = fade > noise ? 1.0 : 0.0;", "OutAlpha = 1.0;") if variant in ("C", "D") else SEA_CODE
    inputs = {}
    k = [0]

    def pos():
        k[0] += 1
        return -900, 100 + 70 * k[0]
    inputs["P"] = (wc._expr(m, unreal.MaterialExpressionWorldPosition, *pos()), "")
    inputs["CamP"] = (wc._expr(m, unreal.MaterialExpressionCameraPositionWS, *pos()), "")
    inputs["Time"] = (wc._expr(m, unreal.MaterialExpressionTime, *pos()), "")
    _water_params(wc, unreal, m, inputs, pos)
    for name, value in (("FadeStartM", 30000.0), ("FadeEndM", 46000.0), ("DebugTint", 0.0)):
        inputs[name] = (wc._sparam(m, name, value, *pos()), "")
    node = _custom(wc, unreal, m, "GT_Sea", code, list(inputs.keys()),
                   (("OutNormal", unreal.CustomMaterialOutputType.CMOT_FLOAT3), ("OutRough", unreal.CustomMaterialOutputType.CMOT_FLOAT1), ("OutAlpha", unreal.CustomMaterialOutputType.CMOT_FLOAT1)), -300, 100)
    for name, (src, pin) in inputs.items():
        if not MEL.connect_material_expressions(src, pin, node, name):
            raise RuntimeError("could not connect Sea input %s" % name)
    MEL.connect_material_property(node, "", unreal.MaterialProperty.MP_BASE_COLOR)
    MEL.connect_material_property(node, "OutNormal", unreal.MaterialProperty.MP_NORMAL)
    MEL.connect_material_property(node, "OutRough", unreal.MaterialProperty.MP_ROUGHNESS)
    spec = wc._expr(m, unreal.MaterialExpressionConstant, -300, 300)
    spec.set_editor_property("r", 0.5)
    MEL.connect_material_property(spec, "", unreal.MaterialProperty.MP_SPECULAR)
    if variant != "C":
        MEL.connect_material_property(node, "OutAlpha", unreal.MaterialProperty.MP_OPACITY_MASK)
    # world position offset: the plane is flat in its own space; the material bends it with the Earth's curve around the sea tangent point (set by GTSeaPlane.cpp each tick)
    wpo_in = {}
    wpo_in["P"] = (wc._expr(m, unreal.MaterialExpressionWorldPosition, -900, 800), "")
    so = wc._vparam(m, "SeaO", (0.0, 0.0, 0.0), -900, 880)
    wpo_in["SeaO"] = (so, "")
    wpo_in["SeaR"] = (wc._sparam(m, "SeaR", 637813700.0, -900, 960), "")
    wnode = _custom(wc, unreal, m, "GT_SeaWPO", SEA_WPO_CODE, list(wpo_in.keys()), (), -300, 800)
    for name, (src, pin) in wpo_in.items():
        if not MEL.connect_material_expressions(src, pin, wnode, name):
            raise RuntimeError("could not connect Sea WPO input %s" % name)
    MEL.connect_material_property(wnode, "", unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET)


def ensure_assets(wc, unreal, rebuild=False):
    EAL = unreal.EditorAssetLibrary
    MEL = unreal.MaterialEditingLibrary
    report = {}
    if rebuild:
        for p in (MI_TERRAIN, M_TERRAIN, M_SEA):
            if EAL.does_asset_exist(p):
                EAL.delete_asset(p)
    if not EAL.does_asset_exist(M_TERRAIN):
        m = EAL.duplicate_asset(BASE_SRC, M_TERRAIN)
        if m is None:
            raise RuntimeError("could not duplicate " + BASE_SRC)
        build_terrain_graph(wc, unreal, m)
        wc.set_props(m, required=("tangent_space_normal",), tangent_space_normal=False)
        errors = MEL.recompile_material(m)
        if errors:
            raise RuntimeError("terrain water material failed to compile: %s" % "; ".join(str(e) for e in errors))
        if not EAL.save_loaded_asset(m):
            raise RuntimeError("could not save " + M_TERRAIN)
        wc.log("created", M_TERRAIN)
    m = unreal.load_asset(M_TERRAIN)
    if not EAL.does_asset_exist(MI_TERRAIN):
        mi = EAL.duplicate_asset(MI_SRC, MI_TERRAIN)
        if mi is None:
            raise RuntimeError("could not duplicate " + MI_SRC)
        MEL.set_material_instance_parent(mi, m)
        try:
            MEL.update_material_instance(mi)
        except Exception as exc:  # noqa: BLE001
            wc.warn("update_material_instance:", exc)
        if not EAL.save_loaded_asset(mi):
            raise RuntimeError("could not save " + MI_TERRAIN)
        wc.log("created", MI_TERRAIN)
    mi = unreal.load_asset(MI_TERRAIN)
    report["mi_parent"] = mi.get_editor_property("parent").get_path_name()
    report["mi_user_data"] = [u.get_class().get_name() for u in (mi.get_editor_property("asset_user_data") or []) if u]
    report["mi_textures"] = [str(n) for n in MEL.get_texture_parameter_names(mi)]
    report["mi_scalars"] = [str(n) for n in MEL.get_scalar_parameter_names(mi)]
    if "CesiumMaterialUserData" not in report["mi_user_data"]:
        raise RuntimeError("MI_GT_TerrainWater has no CesiumMaterialUserData: overlays would not bind")
    if not EAL.does_asset_exist(M_SEA):
        s = wc._new_material(M_SEA)
        build_sea_graph(wc, unreal, s, "C")
        errors = MEL.recompile_material(s)
        if errors:
            raise RuntimeError("sea material failed to compile: %s" % "; ".join(str(e) for e in errors))
        if not EAL.save_loaded_asset(s):
            raise RuntimeError("could not save " + M_SEA)
        wc.log("created", M_SEA)
    return report


def main(argv=None):
    args = list(sys.argv[1:] if argv is None else argv)
    import unreal
    import world_common as wc
    ok = True
    try:
        if "--clean-probes" in args:
            for suffix in "ABCD":
                if unreal.EditorAssetLibrary.does_asset_exist(M_SEA + "Probe" + suffix):
                    unreal.EditorAssetLibrary.delete_asset(M_SEA + "Probe" + suffix)
        if "--rebuild-sea" in args and unreal.EditorAssetLibrary.does_asset_exist(M_SEA):
            unreal.EditorAssetLibrary.delete_asset(M_SEA)
        report = ensure_assets(wc, unreal, rebuild="--rebuild" in args)
        report.update({"ok": True})
        wc.write_result("look_water", report)
    except Exception as exc:  # noqa: BLE001
        import traceback
        wc.error(str(exc))
        wc.error(traceback.format_exc())
        wc.write_result("look_water", {"ok": False, "error": str(exc)})
        ok = False
    wc.log("DONE", "ALL OK" if ok else "FAILED")
    if "--quit" in args:
        wc.quit_editor()
    return 0 if ok else 1


if __name__ == "__main__":
    main()
