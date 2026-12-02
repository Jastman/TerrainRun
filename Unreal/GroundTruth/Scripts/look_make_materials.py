"""Ground Truth WS7 (gt-look): author the look-check materials and the slope-mask texture in the editor.

Run in the FULL editor (no tiles needed), orchestrator only:
  UnrealEditor GroundTruth.uproject -unattended -nosplash -stdout -FullStdOutLogOutput -ExecutePythonScript=<this file>

Creates (or rebuilds in place: existing graphs are cleared with delete_all_material_expressions, no asset is deleted):
  /Game/GroundTruth/Materials/M_GT_LookWater          opaque fjord water: dark green-black, glossy, slow world-space ripples
  /Game/GroundTruth/Materials/M_GT_LookRock           rock for the curtain walls: world-projected (no stretch) grey-brown
  /Game/GroundTruth/Materials/M_GT_LookCliffDecal     deferred decal: rock colour where the baked slope mask says cliff
  /Game/GroundTruth/Materials/M_GT_LookFloorHologram  radar-floor greybox look: unlit translucent, fresnel edge, scan lines,
                                                      depth fade at the terrain, amber where the floor is low, cyan where high
  /Game/GroundTruth/Look/T_GT_MilfordSlopeMask        imported from Content/GroundTruth/Look/milford_slope_mask.png
Touches no map and no other workstream's asset. Log lines start with [GT-LOOK]; the last is RESULT OK or RESULT FAIL.
"""
import os
import traceback

import unreal

MEL = unreal.MaterialEditingLibrary
EAL = unreal.EditorAssetLibrary
MAT_DIR = "/Game/GroundTruth/Materials"
LOOK_DIR = "/Game/GroundTruth/Look"
PROJ = unreal.Paths.convert_relative_path_to_full(unreal.Paths.project_dir())
SLOPE_PNG = os.path.join(PROJ, "Content", "GroundTruth", "Look", "milford_slope_mask.png")
NOISE = "/Engine/EngineMaterials/Good64x64TilingNoiseHighFreq.Good64x64TilingNoiseHighFreq"
WATER_N = "/Engine/Functions/Engine_MaterialFunctions02/ExampleContent/Textures/water_n.water_n"

NOTES = []


def log(msg):
    unreal.log("[GT-LOOK] " + msg)


def note(msg):
    NOTES.append(msg)
    unreal.log_warning("[GT-LOOK] " + msg)


def material(name):
    path = MAT_DIR + "/" + name
    if EAL.does_asset_exist(path):
        m = unreal.load_asset(path)
        MEL.delete_all_material_expressions(m)
        log("rebuilding " + path)
        return m
    log("creating " + path)
    return unreal.AssetToolsHelpers.get_asset_tools().create_asset(name, MAT_DIR, unreal.Material, unreal.MaterialFactoryNew())


def expr(m, cls, x, y, **props):
    e = MEL.create_material_expression(m, cls, x, y)
    for k, v in props.items():
        e.set_editor_property(k, v)
    return e


def const(m, v, x, y):
    return expr(m, unreal.MaterialExpressionConstant, x, y, r=float(v))


def col(m, rgb, x, y):
    return expr(m, unreal.MaterialExpressionConstant3Vector, x, y, constant=unreal.LinearColor(rgb[0], rgb[1], rgb[2], 1.0))


def scalar(m, name, v, x, y):
    return expr(m, unreal.MaterialExpressionScalarParameter, x, y, parameter_name=name, default_value=float(v))


def link(a, a_out, b, b_in):
    MEL.connect_material_expressions(a, a_out, b, b_in)


def binop(m, cls, a, b, x, y, a_out="", b_out=""):
    e = expr(m, cls, x, y)
    link(a, a_out, e, "A")
    link(b, b_out, e, "B")
    return e


def mask(m, src, x, y, r=False, g=False, b=False, a=False, out=""):
    e = expr(m, unreal.MaterialExpressionComponentMask, x, y, r=r, g=g, b=b, a=a)
    link(src, out, e, "")
    return e


def rock_colour(m, x, y):
    """Grey-brown rock from a noise texture projected on the world (X+Y, Z) plane: does not stretch on vertical faces."""
    wp = expr(m, unreal.MaterialExpressionWorldPosition, x - 900, y)
    wx = mask(m, wp, x - 700, y - 80, r=True)
    wy = mask(m, wp, x - 700, y, g=True)
    z = mask(m, wp, x - 700, y + 80, b=True)
    sum_xy = binop(m, unreal.MaterialExpressionAdd, wx, wy, x - 550, y)  # X + Y: a diagonal vertical projection plane
    uv = binop(m, unreal.MaterialExpressionAppendVector, sum_xy, z, x - 400, y)
    uv = binop(m, unreal.MaterialExpressionDivide, uv, const(m, 2500.0, x - 400, y + 120), x - 250, y)
    tex = expr(m, unreal.MaterialExpressionTextureSample, x - 100, y, texture=unreal.load_asset(NOISE))
    link(uv, "", tex, "UVs")
    lerp = expr(m, unreal.MaterialExpressionLinearInterpolate, x + 150, y)
    link(col(m, (0.035, 0.034, 0.030), x, y - 120), "", lerp, "A")
    link(col(m, (0.16, 0.15, 0.13), x, y - 60), "", lerp, "B")
    link(tex, "R", lerp, "Alpha")
    return lerp


def finish(m, path):
    MEL.recompile_material(m)
    if not EAL.save_loaded_asset(m):
        raise RuntimeError("could not save " + path)
    log("saved " + path)


def make_water():
    m = material("M_GT_LookWater")
    MEL.connect_material_property(col(m, (0.010, 0.030, 0.034), -300, -200), "", unreal.MaterialProperty.MP_BASE_COLOR)
    MEL.connect_material_property(const(m, 0.5, -300, -100), "", unreal.MaterialProperty.MP_SPECULAR)
    MEL.connect_material_property(scalar(m, "Roughness", 0.07, -300, 0), "", unreal.MaterialProperty.MP_ROUGHNESS)
    wp = expr(m, unreal.MaterialExpressionWorldPosition, -1100, 200)
    xy = mask(m, wp, -950, 200, r=True, g=True)
    uv = binop(m, unreal.MaterialExpressionDivide, xy, const(m, 4000.0, -950, 300), -800, 200)
    pan = expr(m, unreal.MaterialExpressionPanner, -650, 200, speed_x=0.004, speed_y=0.002)
    link(uv, "", pan, "Coordinate")
    tex = expr(m, unreal.MaterialExpressionTextureSample, -450, 200, texture=unreal.load_asset(WATER_N))
    try:
        tex.set_editor_property("sampler_type", unreal.MaterialSamplerType.SAMPLERTYPE_NORMAL)
    except Exception as exc:  # the sampler follows the texture's own compression otherwise
        note("water normal sampler type not set: %s" % exc)
    link(pan, "", tex, "UVs")
    flat = expr(m, unreal.MaterialExpressionLinearInterpolate, -200, 200)
    link(col(m, (0.0, 0.0, 1.0), -350, 380), "", flat, "A")
    link(tex, "RGB", flat, "B")
    link(scalar(m, "RippleStrength", 0.35, -350, 460), "", flat, "Alpha")
    MEL.connect_material_property(flat, "", unreal.MaterialProperty.MP_NORMAL)
    finish(m, MAT_DIR + "/M_GT_LookWater")


def make_rock():
    m = material("M_GT_LookRock")
    MEL.connect_material_property(rock_colour(m, 0, 0), "", unreal.MaterialProperty.MP_BASE_COLOR)
    MEL.connect_material_property(const(m, 0.9, 0, 200), "", unreal.MaterialProperty.MP_ROUGHNESS)
    finish(m, MAT_DIR + "/M_GT_LookRock")


def import_slope_mask():
    if not os.path.isfile(SLOPE_PNG):
        raise RuntimeError("slope mask missing: run Scripts/look_terrain_diag.py first (%s)" % SLOPE_PNG)
    task = unreal.AssetImportTask()
    task.set_editor_property("filename", SLOPE_PNG)
    task.set_editor_property("destination_path", LOOK_DIR)
    task.set_editor_property("destination_name", "T_GT_MilfordSlopeMask")
    task.set_editor_property("automated", True)
    task.set_editor_property("replace_existing", True)
    task.set_editor_property("save", False)
    unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
    tex = unreal.load_asset(LOOK_DIR + "/T_GT_MilfordSlopeMask")
    if not tex:
        raise RuntimeError("slope mask import failed")
    for k, v in (("srgb", False), ("compression_settings", unreal.TextureCompressionSettings.TC_GRAYSCALE),
                 ("address_x", unreal.TextureAddress.TA_CLAMP), ("address_y", unreal.TextureAddress.TA_CLAMP)):
        try:
            tex.set_editor_property(k, v)
        except Exception as exc:
            note("slope mask property %s not set: %s" % (k, exc))
    EAL.save_loaded_asset(tex)
    log("imported " + LOOK_DIR + "/T_GT_MilfordSlopeMask")
    return tex


def make_decal(slope_tex):
    m = material("M_GT_LookCliffDecal")
    try:
        m.set_editor_property("material_domain", unreal.MaterialDomain.MD_DEFERRED_DECAL)
        m.set_editor_property("blend_mode", unreal.BlendMode.BLEND_TRANSLUCENT)
    except Exception as exc:
        note("decal domain or blend mode not set: %s" % exc)
    wp = expr(m, unreal.MaterialExpressionWorldPosition, -1300, 300)
    x = mask(m, wp, -1150, 260, r=True)
    y = mask(m, wp, -1150, 360, g=True)
    u = binop(m, unreal.MaterialExpressionDivide,
              binop(m, unreal.MaterialExpressionSubtract, x, scalar(m, "MaskOriginX", 0.0, -1150, 440), -1000, 260),
              scalar(m, "MaskSizeX", 1.0, -1000, 440), -850, 260)
    v = binop(m, unreal.MaterialExpressionDivide,
              binop(m, unreal.MaterialExpressionSubtract, y, scalar(m, "MaskOriginY", 0.0, -1150, 520), -1000, 360),
              scalar(m, "MaskSizeY", 1.0, -1000, 520), -850, 360)
    uv = binop(m, unreal.MaterialExpressionAppendVector, u, v, -700, 300)
    s = expr(m, unreal.MaterialExpressionTextureSampleParameter2D, -550, 300, parameter_name="SlopeMask", texture=slope_tex)
    try:
        s.set_editor_property("sampler_type", unreal.MaterialSamplerType.SAMPLERTYPE_GRAYSCALE)
    except Exception as exc:
        note("slope sampler type not set: %s" % exc)
    link(uv, "", s, "UVs")
    op = binop(m, unreal.MaterialExpressionMultiply, s, scalar(m, "Strength", 0.85, -400, 420), -300, 300, a_out="R")
    MEL.connect_material_property(op, "", unreal.MaterialProperty.MP_OPACITY)
    MEL.connect_material_property(rock_colour(m, 0, 0), "", unreal.MaterialProperty.MP_BASE_COLOR)
    MEL.connect_material_property(const(m, 0.9, 0, 200), "", unreal.MaterialProperty.MP_ROUGHNESS)
    finish(m, MAT_DIR + "/M_GT_LookCliffDecal")


def make_floor_hologram():
    m = material("M_GT_LookFloorHologram")
    try:
        m.set_editor_property("blend_mode", unreal.BlendMode.BLEND_TRANSLUCENT)
        m.set_editor_property("shading_model", unreal.MaterialShadingModel.MSM_UNLIT)
        m.set_editor_property("two_sided", True)
    except Exception as exc:
        note("hologram blend, shading or two-sided not set: %s" % exc)
    # colour: amber where the floor is close to the ground (vertex colour R = floor height above ground / 100 m), cyan above
    vc = expr(m, unreal.MaterialExpressionVertexColor, -900, 0)
    tint = expr(m, unreal.MaterialExpressionLinearInterpolate, -650, 0)
    link(col(m, (1.0, 0.62, 0.12), -850, -160), "", tint, "A")
    link(col(m, (0.18, 0.85, 0.85), -850, -80), "", tint, "B")
    link(vc, "R", tint, "Alpha")
    # scan lines every 25 m of height, thin and bright
    wp = expr(m, unreal.MaterialExpressionWorldPosition, -1100, 300)
    z = mask(m, wp, -950, 300, b=True)
    frac = expr(m, unreal.MaterialExpressionFrac, -650, 300)
    link(binop(m, unreal.MaterialExpressionDivide, z, const(m, 2500.0, -950, 380), -800, 300), "", frac, "")
    scan = expr(m, unreal.MaterialExpressionPower, -500, 300)
    link(frac, "", scan, "Base")
    link(const(m, 24.0, -650, 380), "", scan, "Exponent")
    fres = expr(m, unreal.MaterialExpressionFresnel, -650, 150)
    glow = binop(m, unreal.MaterialExpressionAdd,
                 binop(m, unreal.MaterialExpressionMultiply, fres, const(m, 0.9, -650, 230), -500, 150),
                 binop(m, unreal.MaterialExpressionAdd, scan, const(m, 0.12, -500, 380), -350, 300), -250, 150)
    MEL.connect_material_property(binop(m, unreal.MaterialExpressionMultiply, tint, glow, -100, 0), "", unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    opacity = binop(m, unreal.MaterialExpressionMultiply, glow, scalar(m, "Opacity", 0.22, -250, 260), -100, 200)
    fade = expr(m, unreal.MaterialExpressionDepthFade, 50, 200)
    try:
        fade.set_editor_property("fade_distance_default", 600.0)
    except Exception as exc:
        note("depth fade distance not set: %s" % exc)
    link(opacity, "", fade, "InOpacity")
    MEL.connect_material_property(fade, "", unreal.MaterialProperty.MP_OPACITY)
    finish(m, MAT_DIR + "/M_GT_LookFloorHologram")


def main():
    ok = True
    for step in (make_water, make_rock, make_floor_hologram):
        try:
            step()
        except Exception:
            ok = False
            unreal.log_error("[GT-LOOK] ERROR in %s:\n%s" % (step.__name__, traceback.format_exc()))
    try:
        make_decal(import_slope_mask())
    except Exception:
        ok = False
        unreal.log_error("[GT-LOOK] ERROR in decal:\n%s" % traceback.format_exc())
    for n in NOTES:
        log("note: " + n)
    log("RESULT %s" % ("OK" if ok else "FAIL"))


main()
