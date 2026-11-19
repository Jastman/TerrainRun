"""OSM Buildings look for the Manhattan canyon (TR-01): the authored facade material, its instances, the hero landmark actor and the mask texture.

  Used by world_build_map.py for --variant osm / osm_landmarks (apply()). Standalone, INSIDE the editor, to (re)build only the material
  and its instances without touching any map:

    UnrealEditor GroundTruth.uproject -ExecutePythonScript="<abs>/look_osm.py --rebuild-material --quit"

Material  /Game/GroundTruth/Maps/Materials/M_GT_OSMBuildings   (blend Masked, two-sided, default lit; three Custom HLSL nodes share one block)
  OUT: BaseColor/AO (node 1), Roughness/Metallic/Specular/OpacityMask (node 2), Emissive through EyeAdaptationInverse (node 3, the extended
  luminance range makes a plain emissive draw black in daylight; same fix as the markers).
  Facade logic (world space, no UVs on the OSM tiles): wall tangent u = dot(P.xy, normalize(cross(N, up))), height h = P.z - GroundZ.
  A module of WindowW (masonry) or 0.6 WindowW (curtain wall) by FloorH; storefront band below 4.6 m; spandrels, mullion framing, a
  coarse-cell building hash picks glass versus masonry (GlassBase + GlassHeightBias * height), a wall hash varies palette and lit windows;
  roofs (normal up) get tar/gravel with plant boxes; streak weathering; ground darkening (AOAmt over ~14 m); lit windows at Dusk.
  Landmark meshes add: parapet coping/shadow line and the crown zone from TEXCOORD_0.x (metres below the roof / 1000).
Instances MI_GT_OSM_Buildings (no clip), MI_GT_OSM_Buildings_Clipped (landmark footprints discarded through the mask texture), MI_GT_Landmark.
Every look value is a parameter: edit the instance, no rebuild.  Tile metadata / feature ids are NOT used (the OSM tiles carry none in schema).
"""
import json
import os
import sys

sys.dont_write_bytecode = True
HERE = os.path.dirname(os.path.abspath(__file__))
if HERE not in sys.path:
    sys.path.insert(0, HERE)

OSM_MATERIAL_NAME = "M_GT_OSMBuildings"

# (name, default) scalars, then vector (colour) parameters. Order is the Custom node input order.
SCALARS = [
    ("WindowW", 3.0), ("FloorH", 3.9), ("GlassBase", 0.35), ("GlassHeightBias", 0.5), ("WeatherAmt", 0.55), ("AOAmt", 0.55),
    ("GroundZ", 0.0), ("Dusk", 0.0), ("LitFraction", 0.45), ("EmissiveStrength", 1.6), ("Landmark", 0.0), ("ClipOn", 0.0),
    ("MaskHalfM", 750.0), ("GlassRough", 0.06), ("MasonryRough", 0.78), ("WindowFill", 1.0),
]
VECTORS = [
    ("MasonryA", (0.46, 0.36, 0.28)), ("MasonryB", (0.55, 0.52, 0.47)), ("GlassTint", (0.06, 0.09, 0.12)),
    ("SpandrelCol", (0.22, 0.25, 0.27)), ("RoofCol", (0.17, 0.17, 0.16)), ("CopingCol", (0.55, 0.53, 0.50)),
    ("LitCol", (1.0, 0.72, 0.4)),
]

SHARED = r"""
struct F {
  float h11(float2 p){ p = fmod(p, 977.0); return frac(sin(dot(p, float2(127.1, 311.7))) * 43758.5453); }
  float vn(float2 p){ float2 i = floor(p); float2 f = frac(p); f = f*f*(3.0-2.0*f);
    return lerp(lerp(h11(i), h11(i+float2(1,0)), f.x), lerp(h11(i+float2(0,1)), h11(i+float2(1,1)), f.x), f.y); }
};
F fx;
float3 n = normalize(N);
bool lm = Landmark > 0.5;
float h = (P.z - GroundZ) / 100.0;
float dTop = lm ? UV.x * 1000.0 : 1.0e4;
float roofness = saturate((n.z - 0.55) * 4.0);
float2 tdir = normalize(float2(-n.y, n.x) + float2(1e-4, 0.0));
float u = dot(P.xy, tdir) / 100.0;
float plane = dot(P.xy, n.xy) / 100.0;
float2 cid = floor(P.xy / 3500.0);
float bld = lm ? VC.r : fx.h11(cid * 1.37 + 3.1);
float wh = fx.h11(float2(round(plane * 2.0), round(atan2(n.y, n.x) * 6.0)) + cid * 1.7);
float gl = (lm ? VC.g : GlassBase) + GlassHeightBias * saturate(h / 180.0);
float glass = (frac(bld * 13.7 + 0.31) < gl) ? 1.0 : 0.0;
if (wh > 0.86) glass = 1.0 - glass;
float store = (h < 4.6) ? 1.0 : 0.0;
float ww = (glass > 0.5 ? WindowW * 0.6 : WindowW);
float fh = store > 0.5 ? 4.6 : FloorH;
float2 g = float2(u / ww, store > 0.5 ? h / 4.6 : (h - 4.6) / fh);
float2 cellId = floor(g);
float2 fr = frac(g);
float aa = max(fwidth(g.x), fwidth(g.y));
float fillU = store > 0.5 ? 0.82 : (glass > 0.5 ? 0.90 : 0.46);
float fillV = store > 0.5 ? 0.72 : (glass > 0.5 ? 0.66 : 0.52);
float vOff  = store > 0.5 ? 0.10 : (glass > 0.5 ? 0.18 : 0.26);
float2 d2 = float2(abs(fr.x - 0.5) - fillU * 0.5, abs(fr.y - (vOff + fillV * 0.5)) - fillV * 0.5);
float inside = 1.0 - smoothstep(-aa * 0.5, aa * 0.5 + 1e-4, max(d2.x, d2.y));
float lod = saturate((aa - 0.12) / 0.4);
inside = lerp(inside, fillU * fillV, lod);
inside *= WindowFill;
float wall = 1.0 - roofness;
float winMask = inside * wall;
if (h < 0.75) winMask = 0.0;
float wallBig = fx.vn(P.xy / 3700.0 + P.z / 9000.0);
float3 masonry = lerp(MasonryA, MasonryB, frac(bld * 3.7 + wh * 0.3)) * (0.82 + 0.36 * wallBig);
masonry *= 0.93 + 0.14 * fx.vn(float2(u * 9.0, h * 9.0));
float3 spandrel = glass > 0.5 ? lerp(masonry, SpandrelCol, 0.85) : masonry;
if (h < 0.75) spandrel = masonry * 0.55;
float gv = fx.h11(cellId * 1.7 + wh * 41.0);
float3 glassCol = GlassTint * lerp(0.7, 1.5, gv) * lerp(1.0, 2.2, saturate(h / 220.0));
float3 wallCol = lerp(spandrel, glassCol, winMask);
float coping = (lm && dTop < 1.0) ? 1.0 : 0.0;
float shadowLine = (lm && dTop >= 1.0 && dTop < 1.6) ? 1.0 : 0.0;
wallCol = lerp(wallCol, CopingCol, coping * wall);
wallCol *= lerp(1.0, 0.55, shadowLine * wall);
float2 rcell = floor(P.xy / 700.0);
float plant = step(0.78, fx.h11(rcell + 5.0));
float3 roofCol = RoofCol * (0.7 + 0.6 * fx.vn(P.xy / 170.0)) * lerp(1.0, 1.9, plant * step(0.5, fx.vn(P.xy / 520.0)));
float3 albedo = lerp(wallCol, roofCol, roofness);
float streak = fx.vn(float2(u * 2.2, h * 0.05 + bld * 9.0));
float weather = WeatherAmt * streak * streak * (1.0 - 0.6 * winMask);
albedo *= 1.0 - 0.45 * weather;
albedo *= lerp(0.78, 1.0, saturate(h / 6.0));
float ao = lerp(1.0 - AOAmt, 1.0, smoothstep(0.0, 14.0, h));
ao = lerp(ao, 1.0, roofness);
ao *= lerp(1.0, 0.8, winMask * (1.0 - glass) * saturate(fr.y * 2.0 - 0.9));
float rough = lerp(MasonryRough, GlassRough, winMask * (glass > 0.5 ? 1.0 : 0.85));
rough = lerp(rough, 0.9, roofness);
float spec = lerp(0.35, 0.85, winMask);
float keep = 1.0;
if (ClipOn > 0.5 && !lm) {
  float2 muv = float2((P.x / 100.0 + MaskHalfM) / (2.0 * MaskHalfM), (MaskHalfM + P.y / 100.0) / (2.0 * MaskHalfM));
  keep = MaskTex.SampleLevel(MaskTexSampler, muv, 0).r > 0.5 ? 0.0 : 1.0;
}
float litHash = fx.h11(cellId * 1.31 + wh * 57.0 + bld * 91.0);
float lit = step(litHash, LitFraction) * saturate(Dusk) * winMask;
float3 warm = lerp(LitCol, LitCol * float3(0.78, 0.92, 1.25), step(0.7, fx.h11(cellId + 3.3)));
float3 emissive = warm * EmissiveStrength * lit;
"""
TAILS = {
    "albedo": "return float4(albedo, ao);",
    "surface": "return float4(rough, 0.0, spec, keep);",
    "emissive": "return float4(emissive, 0.0);",
}


def build_graph(wc, unreal, m, mask_texture):
    MEL = unreal.MaterialEditingLibrary
    inputs = {}   # name -> expression feeding a Custom input

    def pos(i):
        return -1400, -400 + 80 * i

    k = 0
    inputs["P"] = wc._expr(m, unreal.MaterialExpressionWorldPosition, *pos(k)); k += 1
    inputs["N"] = wc._expr(m, unreal.MaterialExpressionPixelNormalWS, *pos(k)); k += 1
    inputs["VC"] = wc._expr(m, unreal.MaterialExpressionVertexColor, *pos(k)); k += 1
    inputs["UV"] = wc._expr(m, unreal.MaterialExpressionTextureCoordinate, *pos(k)); k += 1
    tex = wc._expr(m, unreal.MaterialExpressionTextureObjectParameter, *pos(k)); k += 1
    tex.set_editor_property("parameter_name", "LandmarkMask")
    if mask_texture is not None:
        tex.set_editor_property("texture", mask_texture)
    inputs["MaskTex"] = tex
    for name, value in SCALARS:
        inputs[name] = wc._sparam(m, name, value, *pos(k)); k += 1
    for name, rgb in VECTORS:
        v = wc._vparam(m, name, rgb, *pos(k)); k += 1
        mask = wc._expr(m, unreal.MaterialExpressionComponentMask, pos(k)[0] + 200, pos(k)[1])
        mask.set_editor_property("r", True)
        mask.set_editor_property("g", True)
        mask.set_editor_property("b", True)
        mask.set_editor_property("a", False)
        MEL.connect_material_expressions(v, "", mask, "")
        inputs[name] = mask

    def custom(tag, x, y):
        c = wc._expr(m, unreal.MaterialExpressionCustom, x, y)
        c.set_editor_property("description", "GT_OSM_" + tag)
        c.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT4)
        c.set_editor_property("code", SHARED + TAILS[tag])
        ins = []
        for name in inputs:
            ci = unreal.CustomInput()
            ci.set_editor_property("input_name", name)
            ins.append(ci)
        c.set_editor_property("inputs", ins)
        for name, src in inputs.items():
            if not MEL.connect_material_expressions(src, "", c, name):
                raise RuntimeError("could not connect Custom input %s (%s)" % (name, tag))
        return c

    def mask_out(src, x, y, **chan):
        e = wc._expr(m, unreal.MaterialExpressionComponentMask, x, y)
        for ch in "rgba":
            e.set_editor_property(ch, bool(chan.get(ch, False)))
        MEL.connect_material_expressions(src, "", e, "")
        return e

    a = custom("albedo", 200, -300)
    s = custom("surface", 200, 0)
    em = custom("emissive", 200, 300)
    MEL.connect_material_property(mask_out(a, 500, -320, r=True, g=True, b=True), "", unreal.MaterialProperty.MP_BASE_COLOR)
    MEL.connect_material_property(mask_out(a, 500, -240, a=True), "", unreal.MaterialProperty.MP_AMBIENT_OCCLUSION)
    MEL.connect_material_property(mask_out(s, 500, -40, r=True), "", unreal.MaterialProperty.MP_ROUGHNESS)
    MEL.connect_material_property(mask_out(s, 500, 40, g=True), "", unreal.MaterialProperty.MP_METALLIC)
    MEL.connect_material_property(mask_out(s, 500, 120, b=True), "", unreal.MaterialProperty.MP_SPECULAR)
    MEL.connect_material_property(mask_out(s, 500, 200, a=True), "", unreal.MaterialProperty.MP_OPACITY_MASK)
    adapt = wc._expr(m, unreal.MaterialExpressionEyeAdaptationInverse, 700, 300)
    pins = [str(n) for n in MEL.get_material_expression_input_names(adapt)]
    MEL.connect_material_expressions(mask_out(em, 500, 300, r=True, g=True, b=True), "", adapt, pins[0])
    MEL.connect_material_expressions(wc._expr(m, unreal.MaterialExpressionConstant, 500, 400), "", adapt, pins[1])
    MEL.connect_material_property(adapt, "", unreal.MaterialProperty.MP_EMISSIVE_COLOR)


def ensure_mask_texture(wc, unreal, replace=False):
    """Import the landmark mask PNG as /Game/GroundTruth/Maps/Materials/T_GT_LandmarkMask (linear, no mips)."""
    EAL = unreal.EditorAssetLibrary
    dest = wc.MATERIAL_DIR + "/T_GT_LandmarkMask"
    src = os.path.join(wc.project_dir(), "Content", "GroundTruthData", "OsmLandmarks", "real_lantern_manhattan_landmark_mask.png")
    if EAL.does_asset_exist(dest):
        if not replace:
            return unreal.load_asset(dest)
        EAL.delete_asset(dest)
    if not os.path.isfile(src):
        raise RuntimeError("missing %s (run Tools/osm_landmarks/gen_landmarks.py)" % src)
    task = unreal.AssetImportTask()
    for key, value in (("filename", src), ("destination_path", wc.MATERIAL_DIR), ("destination_name", "T_GT_LandmarkMask"), ("automated", True),
                       ("replace_existing", True), ("save", False)):
        task.set_editor_property(key, value)
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    tex = unreal.load_asset(dest)
    if tex is None:
        raise RuntimeError("mask texture import failed")
    wc.set_props(tex, srgb=False, compression_settings=unreal.TextureCompressionSettings.TC_MASKS,
                 mip_gen_settings=unreal.TextureMipGenSettings.TMGS_NO_MIPMAPS, never_stream=True)
    EAL.save_loaded_asset(tex)
    return tex


def ensure_material(wc, unreal, rebuild=False):
    EAL = unreal.EditorAssetLibrary
    MEL = unreal.MaterialEditingLibrary
    path = "%s/%s" % (wc.MATERIAL_DIR, OSM_MATERIAL_NAME)
    tex = ensure_mask_texture(wc, unreal, replace=rebuild)
    exists = EAL.does_asset_exist(path)
    if exists and not rebuild:
        return unreal.load_asset(path), tex
    m = unreal.load_asset(path) if exists else wc._new_material(path)
    if m is None:
        raise RuntimeError("could not create " + path)
    if exists:
        MEL.delete_all_material_expressions(m)
    wc.set_props(m, required=("blend_mode", "two_sided"), blend_mode=unreal.BlendMode.BLEND_MASKED, two_sided=True)
    build_graph(wc, unreal, m, tex)
    errors = MEL.recompile_material(m)
    if errors:
        raise RuntimeError("OSM material failed to compile: %s" % "; ".join(str(e) for e in errors))
    if not EAL.save_loaded_asset(m):
        raise RuntimeError("could not save " + path)
    wc.log("created" if not exists else "rebuilt", path)
    return m, tex


def ensure_instances(wc, unreal, parent, ground_z_cm):
    EAL = unreal.EditorAssetLibrary
    MEL = unreal.MaterialEditingLibrary
    tools = unreal.AssetToolsHelpers.get_asset_tools()
    out = {}
    for name, overrides in (("MI_GT_OSM_Buildings", {"ClipOn": 0.0}), ("MI_GT_OSM_Buildings_Clipped", {"ClipOn": 1.0}),
                            ("MI_GT_Landmark", {"Landmark": 1.0})):
        path = "%s/%s" % (wc.MATERIAL_DIR, name)
        mi = unreal.load_asset(path) if EAL.does_asset_exist(path) else \
            tools.create_asset(name, wc.MATERIAL_DIR, unreal.MaterialInstanceConstant, unreal.MaterialInstanceConstantFactoryNew())
        MEL.set_material_instance_parent(mi, parent)
        MEL.set_material_instance_scalar_parameter_value(mi, "GroundZ", float(ground_z_cm))
        for key, value in overrides.items():
            MEL.set_material_instance_scalar_parameter_value(mi, key, float(value))
        EAL.save_loaded_asset(mi)
        out[name] = mi
    return out


def import_landmarks(wc, unreal, replace_assets):
    src = os.path.join(wc.project_dir(), "Content", "GroundTruthData", "OsmLandmarks", "real_lantern_manhattan_landmarks.glb")
    if not os.path.isfile(src):
        raise RuntimeError("missing %s (run Tools/osm_landmarks/gen_landmarks.py)" % src)
    # the landmark mesh is this variant's own script-generated asset: always re-imported (never the shared floor mesh)
    return wc._import_glb(src, wc.GAME_ROOT + "/Meshes/OsmLandmarks", "SM_OsmLandmarks_real_lantern_manhattan", True)


def place_landmarks(wc, unreal, mission, georef, mesh, material):
    eas = wc.eas()
    actor = eas.spawn_actor_from_object(mesh, unreal.Vector(0, 0, 0), unreal.Rotator(0, 0, 0))
    wc.label(actor, "OsmLandmarks_" + mission["mission_id"], "GroundTruth/Landmarks", [wc.T_WORLD, "gt:landmarks", "gt:picture-only", "gt:real"])
    comp = actor.get_editor_property("static_mesh_component")
    wc.set_props(comp.get_owner().get_editor_property("root_component"), mobility=unreal.ComponentMobility.MOVABLE)
    comp.set_material(0, material)
    comp.set_collision_enabled(unreal.CollisionEnabled.NO_COLLISION)   # picture only: the flight reads the baked raster
    anchor_component = wc.add_component(actor, unreal.CesiumGlobeAnchorComponent)
    wc.set_props(anchor_component, georeference=georef)
    anchor = mission["floor"]["anchor"]
    anchor_component.move_to_longitude_latitude_height(unreal.Vector(anchor["lon"], anchor["lat"], anchor["height_m"]))
    anchor_component.snap_to_east_south_up()
    return actor


def apply(wc, unreal, doc, mission, georef, osm_tileset, ground_grid, landmarks, replace_assets):
    """Called by world_build_map for the osm variants. Returns a report dict."""
    origin = mission["origin"]
    ground = ground_grid.sample(origin["lon"], origin["lat"])
    ground_z_cm = (ground - origin["height_m"]) * 100.0 if ground is not None else 0.0
    parent, _tex = ensure_material(wc, unreal, rebuild=bool(os.environ.get("GT_OSM_REBUILD_MATERIAL")))
    mis = ensure_instances(wc, unreal, parent, ground_z_cm)
    tile_mi = mis["MI_GT_OSM_Buildings_Clipped" if landmarks else "MI_GT_OSM_Buildings"]
    notes = []
    for prop in ("material",):
        try:
            osm_tileset.set_editor_property(prop, tile_mi)
        except Exception as exc:  # noqa: BLE001
            notes.append("tileset.%s not set: %s" % (prop, exc))
            wc.warn(notes[-1])
    for prop, value in (("cast_dynamic_shadow", True),):
        try:
            osm_tileset.set_editor_property(prop, value)
        except Exception as exc:  # noqa: BLE001
            notes.append("tileset.%s not set: %s" % (prop, exc))
    report = {"material": parent.get_path_name(), "ground_z_cm": round(ground_z_cm, 1), "tile_instance": tile_mi.get_path_name(), "notes": notes}
    if landmarks:
        mesh = import_landmarks(wc, unreal, replace_assets)
        actor = place_landmarks(wc, unreal, mission, georef, mesh, mis["MI_GT_Landmark"])
        report["landmark_actor"] = actor.get_actor_label()
        sidecar = os.path.join(wc.project_dir(), "Content", "GroundTruthData", "OsmLandmarks", "real_lantern_manhattan_landmarks.json")
        report["landmarks"] = {k: v for k, v in json.load(open(sidecar)).items() if k in ("buildings", "triangles", "glb_sha256")}
    return report


def main(argv=None):
    args = list(sys.argv[1:] if argv is None else argv)
    import unreal
    import world_common as wc
    ok = True
    try:
        parent, _tex = ensure_material(wc, unreal, rebuild="--rebuild-material" in args)
        ensure_instances(wc, unreal, parent, 0.0)
        wc.write_result("look_osm_material", {"ok": True, "material": parent.get_path_name()})
    except Exception as exc:  # noqa: BLE001
        import traceback
        wc.error(str(exc))
        wc.error(traceback.format_exc())
        wc.write_result("look_osm_material", {"ok": False, "error": str(exc)})
        ok = False
    wc.log("DONE", "ALL OK" if ok else "FAILED")
    if "--quit" in args:
        wc.quit_editor()
    return 0 if ok else 1


if __name__ == "__main__":
    main()
