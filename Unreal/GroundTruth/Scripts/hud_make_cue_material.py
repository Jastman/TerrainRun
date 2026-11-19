"""Ground Truth gt-hud (2026-11-10): author the material of the in-world flight cues in the editor.

  /Game/GroundTruth/Materials/M_GT_RadarCueBand
      Translucent, unlit, two sided. Colour and opacity come from the VERTEX COLOUR of the cue mesh (UGTCueMeshComponent): RGB is the glow colour,
      A the opacity, so one material draws the local radar-floor patch (red where the aircraft is above the floor, cyan where it is below it), the radar
      beacon, the gate rings and the pass bursts. Texture coordinate 0 of the patch carries X = floor height minus aircraft height (metres) and Y = 1: the
      material draws a bright 3 m line where the floor meets the aircraft's height and keeps the rest faint. Faint grid lines every 25 m of world distance
      make the patch read as a surface and show motion; a depth fade softens the edge where it meets the terrain.
      Scalar parameters: Boost (glow strength, default 1.5), GridStrength (default 0.55), FadeDistance (depth fade in cm, default 400).
      THE EMISSIVE GOES THROUGH EyeAdaptationInverse: this project uses an extended luminance range (r.DefaultFeature.AutoExposure.ExtendDefaultLuminanceRange),
      so a plain emissive of 1.0, or even 60, is invisible against a sunlit scene (measured: 60 gave a faint purple tint on a translucent sheet). The inverse
      keeps the cue at the colour the vertex says whatever the exposure.
  Pin names that failed silently in an earlier draft (Scripts/look_make_materials.py still uses the first two): DepthFade's input is "Opacity" (not
  "InOpacity"), Power's is "Exp" (not "Exponent"), VertexColor's outputs are "", "R", "G", "B", "A" ("" is RGB, three components; there is no "RGB" or
  "RGBA" output, and a component mask of A on it fails to compile). `link` below reports every connection that fails.

Run in the FULL editor (no tiles needed), no other editor or build running:
  UnrealEditor GroundTruth.uproject -unattended -nosplash -ExecutePythonScript=<this file>
It creates the asset, or clears and rebuilds it in place if it exists (no asset is deleted), and touches no map and no other asset. The editor closes by
itself when the script returns. Log lines start with [GT-HUD]; the last is RESULT OK or RESULT FAIL. After it, grep the editor log for "Failed to compile
Material" (a failed compile is saved anyway and the game then draws the default material). Debugging environment variables (leave unset): GT_HUD_MAT_VARIANT
(const, constall, vc, novfade), GT_HUD_CONST, GT_HUD_BLEND (a BlendMode name). Illustrative only.
"""
import os
import traceback

import unreal

MEL = unreal.MaterialEditingLibrary
EAL = unreal.EditorAssetLibrary
MAT_DIR = "/Game/GroundTruth/Materials"
NAME = "M_GT_RadarCueBand"
NOTES = []


def log(msg):
    unreal.log("[GT-HUD] " + msg)


def note(msg):
    NOTES.append(msg)
    unreal.log_warning("[GT-HUD] " + msg)


def expr(m, cls, x, y, **props):
    e = MEL.create_material_expression(m, cls, x, y)
    for k, v in props.items():
        e.set_editor_property(k, v)
    return e


def const(m, v, x, y):
    return expr(m, unreal.MaterialExpressionConstant, x, y, r=float(v))


def scalar(m, name, v, x, y):
    return expr(m, unreal.MaterialExpressionScalarParameter, x, y, parameter_name=name, default_value=float(v))


def link(a, a_out, b, b_in):
    ok = MEL.connect_material_expressions(a, a_out, b, b_in)
    if not ok:
        note("connect failed: %s.%r -> %s.%r" % (type(a).__name__, a_out, type(b).__name__, b_in))


def binop(m, cls, a, b, x, y, a_out="", b_out=""):
    e = expr(m, cls, x, y)
    link(a, a_out, e, "A")
    link(b, b_out, e, "B")
    return e


def mask(m, src, x, y, r=False, g=False, b=False, a=False, out=""):
    e = expr(m, unreal.MaterialExpressionComponentMask, x, y, r=r, g=g, b=b, a=a)
    link(src, out, e, "")
    return e


def grid_line(m, coord, x, y):
    """1 on the cell edge, falling to 0 inside the cell: pow(abs(frac(c / 2500) * 2 - 1), 14)."""
    scaled = binop(m, unreal.MaterialExpressionDivide, coord, const(m, 2500.0, x, y + 60), x + 150, y)
    frac = expr(m, unreal.MaterialExpressionFrac, x + 300, y)
    link(scaled, "", frac, "")
    twice = binop(m, unreal.MaterialExpressionMultiply, frac, const(m, 2.0, x + 300, y + 60), x + 450, y)
    centred = binop(m, unreal.MaterialExpressionSubtract, twice, const(m, 1.0, x + 450, y + 60), x + 600, y)
    ab = expr(m, unreal.MaterialExpressionAbs, x + 750, y)
    link(centred, "", ab, "")
    p = expr(m, unreal.MaterialExpressionPower, x + 900, y)
    link(ab, "", p, "Base")
    link(const(m, 14.0, x + 750, y + 60), "", p, "Exp")
    return p


def build():
    path = MAT_DIR + "/" + NAME
    if EAL.does_asset_exist(path):
        m = unreal.load_asset(path)
        MEL.delete_all_material_expressions(m)
        log("rebuilding " + path)
    else:
        log("creating " + path)
        m = unreal.AssetToolsHelpers.get_asset_tools().create_asset(NAME, MAT_DIR, unreal.Material, unreal.MaterialFactoryNew())
    try:
        m.set_editor_property("blend_mode", getattr(unreal.BlendMode, os.environ.get("GT_HUD_BLEND", "BLEND_TRANSLUCENT")))
        m.set_editor_property("shading_model", unreal.MaterialShadingModel.MSM_UNLIT)
        m.set_editor_property("two_sided", True)
    except Exception as exc:  # noqa: BLE001
        note("blend mode, shading model or two sided not set: %s" % exc)

    vc = expr(m, unreal.MaterialExpressionVertexColor, -1100, 0)
    wp = expr(m, unreal.MaterialExpressionWorldPosition, -1500, 400)
    wx = mask(m, wp, -1300, 360, r=True)
    wy = mask(m, wp, -1300, 460, g=True)
    gx = grid_line(m, wx, -1200, 600)
    gy = grid_line(m, wy, -1200, 760)
    grid = expr(m, unreal.MaterialExpressionMax, -250, 650)
    link(gx, "", grid, "A")
    link(gy, "", grid, "B")
    grid_s = binop(m, unreal.MaterialExpressionMultiply, grid, scalar(m, "GridStrength", 0.55, -250, 730), -50, 650)

    # Emissive: the vertex colour, brighter on the grid lines, times the boost.
    one_plus = binop(m, unreal.MaterialExpressionAdd, const(m, 1.0, -50, 560), grid_s, 150, 600)
    lit = binop(m, unreal.MaterialExpressionMultiply, vc, one_plus, 350, 0)
    boosted = binop(m, unreal.MaterialExpressionMultiply, lit, scalar(m, "Boost", 1.5, 350, 120), 550, 0)
    variant = os.environ.get("GT_HUD_MAT_VARIANT", "")     # debugging only: "const" = magenta emissive, "vc" = the vertex colour alone
    if variant in ("const", "constall"):
        boosted = expr(m, unreal.MaterialExpressionConstant3Vector, 550, 0, constant=unreal.LinearColor(float(os.environ.get("GT_HUD_CONST", "1")), 0.0, float(os.environ.get("GT_HUD_CONST", "1")), 1.0))
    elif variant == "vc":
        boosted = vc
    # The project uses an extended luminance range, so a plain emissive of 1.0 is invisible in daylight (about 1/600 of a displayed white): the eye
    # adaptation inverse keeps the cue at the colour the vertex says, whatever the exposure.
    adapt = expr(m, unreal.MaterialExpressionEyeAdaptationInverse, 750, 0)
    names = [str(n) for n in MEL.get_material_expression_input_names(adapt)]
    log("eye adaptation inverse inputs: %s" % names)
    link(boosted, "", adapt, names[0])
    link(const(m, 1.0, 550, 80), "", adapt, names[1])
    boosted = adapt
    if not MEL.connect_material_property(boosted, "", unreal.MaterialProperty.MP_EMISSIVE_COLOR):
        note("emissive connect failed")

    # Opacity: the vertex alpha, softened at the terrain by a depth fade.
    fade = expr(m, unreal.MaterialExpressionDepthFade, 550, 260)
    try:
        fade.set_editor_property("fade_distance_default", 400.0)
    except Exception as exc:  # noqa: BLE001
        note("depth fade distance not set: %s" % exc)
    # The radar-floor patch (texture coordinate 0: X = floor minus aircraft height in metres, Y = 1): faint everywhere, a bright line (3 m wide) where the floor meets
    # the aircraft's height. Every other cue has Y = 0 and keeps its own vertex opacity.
    uv = expr(m, unreal.MaterialExpressionTextureCoordinate, 150, 420)
    gap = mask(m, uv, 350, 420, r=True)
    flag = mask(m, uv, 350, 500, g=True)
    gap_abs = expr(m, unreal.MaterialExpressionAbs, 520, 420)
    link(gap, "", gap_abs, "")
    near = expr(m, unreal.MaterialExpressionOneMinus, 680, 420)
    link(binop(m, unreal.MaterialExpressionDivide, gap_abs, const(m, 3.0, 520, 480), 600, 420), "", near, "")
    sat = expr(m, unreal.MaterialExpressionSaturate, 820, 420)
    link(near, "", sat, "")
    contour = binop(m, unreal.MaterialExpressionMultiply, sat, sat, 960, 420)
    patch_factor = binop(m, unreal.MaterialExpressionAdd, const(m, 0.35, 960, 500), binop(m, unreal.MaterialExpressionMultiply, contour, const(m, 2.2, 960, 560), 1100, 500), 1240, 450)
    factor = expr(m, unreal.MaterialExpressionLinearInterpolate, 1380, 450)
    link(const(m, 1.0, 1240, 520), "", factor, "A")
    link(patch_factor, "", factor, "B")
    link(flag, "", factor, "Alpha")
    shaped = expr(m, unreal.MaterialExpressionSaturate, 1520, 450)
    link(binop(m, unreal.MaterialExpressionMultiply, vc, factor, 1450, 500, a_out="A"), "", shaped, "")
    link(shaped, "", fade, "Opacity")
    link(scalar(m, "FadeDistance", 400.0, 350, 340), "", fade, "FadeDistance")
    if variant == "constall":
        MEL.connect_material_property(const(m, 0.8, 550, 400), "", unreal.MaterialProperty.MP_OPACITY)
    elif variant == "novfade":
        MEL.connect_material_property(vc, "A", unreal.MaterialProperty.MP_OPACITY)
    else:
        MEL.connect_material_property(fade, "", unreal.MaterialProperty.MP_OPACITY)

    MEL.recompile_material(m)
    if not EAL.save_loaded_asset(m):
        raise RuntimeError("could not save " + path)
    log("saved " + path)


def main():
    ok = True
    try:
        build()
    except Exception:  # noqa: BLE001
        ok = False
        unreal.log_error("[GT-HUD] ERROR:\n%s" % traceback.format_exc())
    for n in NOTES:
        log("note: " + n)
    log("RESULT %s" % ("OK" if ok else "FAIL"))


main()
