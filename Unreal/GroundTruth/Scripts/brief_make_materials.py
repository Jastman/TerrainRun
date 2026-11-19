"""Ground Truth: author the Mission Brief hologram materials in the editor (2026-11-12).

Run in the FULL editor (no tiles needed), orchestrator only:
  UnrealEditor GroundTruth.uproject -unattended -nosplash -stdout -FullStdOutLogOutput -ExecutePythonScript=<this file>

Creates (rebuilds in place when present; nothing is deleted):
  /Game/GroundTruth/Materials/MPC_GT_BriefHolo       material parameter collection written by AGTBriefHoloActor each frame
        SlabBox   (minX, minY, maxX, maxY)  world centimetres of the clipped slab footprint
        SlabZ     (baseZ, rangeZ, contourInterval, reveal 0..1.2)
        Sweep     (sweepV 0..1, sweepWidth, unused, unused)
  /Game/GroundTruth/Materials/M_GT_BriefHoloTerrain  Cesium tileset material for the Brief slab: masked, unlit, two sided. The footprint is cut per
        pixel from the slab box (so only a clipped piece of the real terrain shows), shaded as a hologram: height tint, contour lines every
        interval (bold every fifth), a faint map grid, a facet hill-shade, a bright border at the cut, a reveal front and a travelling sweep band.
Log lines start with [GT-BRIEF]; the last is RESULT OK or RESULT FAIL.
"""
import traceback

import unreal

MEL = unreal.MaterialEditingLibrary
EAL = unreal.EditorAssetLibrary
MAT_DIR = "/Game/GroundTruth/Materials"
MPC_NAME = "MPC_GT_BriefHolo"
NOTES = []


def log(msg):
    unreal.log("[GT-BRIEF] " + msg)


def note(msg):
    NOTES.append(msg)
    unreal.log_warning("[GT-BRIEF] " + msg)


def expr(m, cls, x, y, **props):
    e = MEL.create_material_expression(m, cls, x, y)
    for k, v in props.items():
        e.set_editor_property(k, v)
    return e


def const(m, v, x, y):
    return expr(m, unreal.MaterialExpressionConstant, x, y, r=float(v))


def col(m, rgb, x, y):
    return expr(m, unreal.MaterialExpressionConstant3Vector, x, y, constant=unreal.LinearColor(rgb[0], rgb[1], rgb[2], 1.0))


def link(a, a_out, b, b_in):
    if not MEL.connect_material_expressions(a, a_out, b, b_in):
        note("connect failed: %s.%r -> %s.%r" % (type(a).__name__, a_out, type(b).__name__, b_in))


def to_emissive(m, colour, x, y):
    """The project uses an extended luminance range: an emissive goes through EyeAdaptationInverse to display at the colour it says (see hud_make_cue_material.py)."""
    adapt = expr(m, unreal.MaterialExpressionEyeAdaptationInverse, x, y)
    names = [str(n) for n in MEL.get_material_expression_input_names(adapt)]
    link(colour, "", adapt, names[0])
    link(const(m, 1.0, x - 200, y + 80), "", adapt, names[1])
    if not MEL.connect_material_property(adapt, "", unreal.MaterialProperty.MP_EMISSIVE_COLOR):
        note("emissive connect failed")


def binop(m, cls, a, b, x, y):
    e = expr(m, cls, x, y)
    link(a, "", e, "A")
    link(b, "", e, "B")
    return e


def add(m, a, b, x, y):
    return binop(m, unreal.MaterialExpressionAdd, a, b, x, y)


def sub(m, a, b, x, y):
    return binop(m, unreal.MaterialExpressionSubtract, a, b, x, y)


def mul(m, a, b, x, y):
    return binop(m, unreal.MaterialExpressionMultiply, a, b, x, y)


def div(m, a, b, x, y):
    return binop(m, unreal.MaterialExpressionDivide, a, b, x, y)


def un(m, cls, a, x, y):
    e = expr(m, cls, x, y)
    link(a, "", e, "")
    return e


def sat(m, a, x, y):
    return un(m, unreal.MaterialExpressionSaturate, a, x, y)


def mask(m, src, x, y, r=False, g=False, b=False, a=False):
    e = expr(m, unreal.MaterialExpressionComponentMask, x, y, r=r, g=g, b=b, a=a)
    link(src, "", e, "")
    return e


def vec_params():
    out = []
    for name, rgba in (("SlabBox", (0.0, 0.0, 100000.0, 100000.0)), ("SlabZ", (0.0, 60000.0, 2500.0, 1.2)), ("Sweep", (0.0, 0.02, 0.0, 0.0))):
        p = unreal.CollectionVectorParameter()
        p.set_editor_property("parameter_name", name)
        p.set_editor_property("default_value", unreal.LinearColor(*rgba))
        out.append(p)
    return out


def make_collection():
    path = MAT_DIR + "/" + MPC_NAME
    if EAL.does_asset_exist(path):
        mpc = unreal.load_asset(path)
        log("rebuilding " + path)
    else:
        mpc = unreal.AssetToolsHelpers.get_asset_tools().create_asset(MPC_NAME, MAT_DIR, unreal.MaterialParameterCollection, unreal.MaterialParameterCollectionFactoryNew())
        log("creating " + path)
    mpc.set_editor_property("vector_parameters", vec_params())
    if not EAL.save_loaded_asset(mpc):
        raise RuntimeError("could not save " + path)
    return mpc


def cparam(m, mpc, name, x, y):
    return expr(m, unreal.MaterialExpressionCollectionParameter, x, y, collection=mpc, parameter_name=name)


def line_from(m, v, x, y, width=1.2):
    """A thin line where v (a continuous value) crosses an integer: 1 on the line, 0 away, about 'width' pixels wide whatever the slope."""
    f = un(m, unreal.MaterialExpressionFrac, v, x, y)
    d = binop(m, unreal.MaterialExpressionMin, f, sub(m, const(m, 1.0, x, y + 60), f, x + 100, y + 60), x + 200, y)
    dx = un(m, unreal.MaterialExpressionAbs, un(m, unreal.MaterialExpressionDDX, v, x, y + 120), x + 100, y + 120)
    dy = un(m, unreal.MaterialExpressionAbs, un(m, unreal.MaterialExpressionDDY, v, x, y + 180), x + 100, y + 180)
    fw = add(m, dx, dy, x + 250, y + 150)
    px = mul(m, fw, const(m, width, x + 250, y + 210), x + 380, y + 150)
    px = binop(m, unreal.MaterialExpressionMax, px, const(m, 0.0001, x + 380, y + 210), x + 500, y + 150)
    return sat(m, sub(m, const(m, 1.0, x + 500, y + 60), div(m, d, px, x + 620, y + 100), x + 700, y + 100), x + 820, y + 100)


def make_terrain(mpc):
    path = MAT_DIR + "/M_GT_BriefHoloTerrain"
    if EAL.does_asset_exist(path):
        m = unreal.load_asset(path)
        MEL.delete_all_material_expressions(m)
        log("rebuilding " + path)
    else:
        m = unreal.AssetToolsHelpers.get_asset_tools().create_asset("M_GT_BriefHoloTerrain", MAT_DIR, unreal.Material, unreal.MaterialFactoryNew())
        log("creating " + path)
    for k, v in (("blend_mode", unreal.BlendMode.BLEND_MASKED), ("shading_model", unreal.MaterialShadingModel.MSM_UNLIT), ("two_sided", True)):
        try:
            m.set_editor_property(k, v)
        except Exception as exc:
            note("%s not set: %s" % (k, exc))

    box = cparam(m, mpc, "SlabBox", -2400, -600)
    zp = cparam(m, mpc, "SlabZ", -2400, -300)
    sw = cparam(m, mpc, "Sweep", -2400, 0)
    min_x = mask(m, box, -2200, -700, r=True)
    min_y = mask(m, box, -2200, -640, g=True)
    max_x = mask(m, box, -2200, -580, b=True)
    max_y = mask(m, box, -2200, -520, a=True)
    base_z = mask(m, zp, -2200, -380, r=True)
    range_z = mask(m, zp, -2200, -320, g=True)
    interval = mask(m, zp, -2200, -260, b=True)
    reveal = mask(m, zp, -2200, -200, a=True)
    sweep_v = mask(m, sw, -2200, -80, r=True)
    sweep_w = mask(m, sw, -2200, -20, g=True)

    wp = expr(m, unreal.MaterialExpressionWorldPosition, -2400, 300)
    wx = mask(m, wp, -2200, 240, r=True)
    wy = mask(m, wp, -2200, 300, g=True)
    wz = mask(m, wp, -2200, 360, b=True)
    u = div(m, sub(m, wx, min_x, -2000, 240), sub(m, max_x, min_x, -2000, 300), -1800, 240)
    v = div(m, sub(m, wy, min_y, -2000, 400), sub(m, max_y, min_y, -2000, 460), -1800, 400)
    h = sub(m, wz, base_z, -2000, 540)
    t = sat(m, div(m, h, range_z, -1800, 540), -1600, 540)

    # ---- the cut: a hard rectangle, opened along v by the reveal
    k = const(m, 1000.0, -1600, 700)
    def edge(a, y):
        return sat(m, mul(m, a, k, -1450, y), -1300, y)
    cut = edge(u, 640)
    for a, y in ((sub(m, const(m, 1.0, -1600, 760), u, -1600, 760), 700), (v, 760), (sub(m, const(m, 1.0, -1600, 820), v, -1600, 820), 820), (sub(m, reveal, v, -1600, 880), 880)):
        cut = mul(m, cut, edge(a, y), -1100, y)
    MEL.connect_material_property(cut, "", unreal.MaterialProperty.MP_OPACITY_MASK)

    # ---- the lines: contours every interval (bold each fifth), a faint grid every 500 m
    hi = div(m, h, interval, -1400, 1100)
    minor = line_from(m, hi, -1200, 1000)
    major = line_from(m, div(m, hi, const(m, 5.0, -1400, 1200), -1300, 1200), -1200, 1200, 1.8)
    grid = binop(m, unreal.MaterialExpressionMax,
                 line_from(m, div(m, wx, const(m, 50000.0, -1400, 1500), -1300, 1500), -1200, 1450, 0.8),
                 line_from(m, div(m, wy, const(m, 50000.0, -1400, 1700), -1300, 1700), -1200, 1650, 0.8), 0, 1550)

    # ---- the body: dark teal at the base, brighter cyan up high, with a facet shade so the relief reads
    body = expr(m, unreal.MaterialExpressionLinearInterpolate, -800, 0)
    link(col(m, (0.005, 0.010, 0.020), -1000, -40), "", body, "A")
    link(col(m, (0.030, 0.055, 0.085), -1000, 40), "", body, "B")
    link(t, "", body, "Alpha")
    # 2026-11-13: a faceted normal from the screen-space derivatives of the world position (the Cesium tiles have no usable pixel normal in an unlit
    # material, which made the first version a flat teal fill). Flipped to face up, so the slope lighting reads as relief.
    fn = un(m, unreal.MaterialExpressionNormalize, binop(m, unreal.MaterialExpressionCrossProduct, un(m, unreal.MaterialExpressionDDX, wp, -1700, -420), un(m, unreal.MaterialExpressionDDY, wp, -1700, -360), -1600, -390), -1500, -390)
    fn_z = mask(m, fn, -1450, -330, b=True)
    fn_sign = un(m, unreal.MaterialExpressionSign, fn_z, -1350, -330)
    nrm = mul(m, fn, fn_sign, -1300, -300)
    light = expr(m, unreal.MaterialExpressionConstant3Vector, -1400, -200, constant=unreal.LinearColor(-0.45, 0.35, 0.82, 0.0))
    dot_node = expr(m, unreal.MaterialExpressionDotProduct, -1200, -150)
    link(nrm, "", dot_node, "A")
    link(light, "", dot_node, "B")
    shade = sat(m, dot_node, -1000, -150)
    # 2026-11-13 (round 4, Top Gun look): a dark charcoal-blue rock with strong key light (squared, so slopes facing away go nearly black) and a cool rim
    # light from the opposite side, so ridges separate from valleys. The bright colour comes only from the thin lines and the cut edge.
    shade2 = mul(m, shade, shade, -900, -120)
    rim_dir = expr(m, unreal.MaterialExpressionConstant3Vector, -1400, -100, constant=unreal.LinearColor(0.70, -0.40, 0.25, 0.0))
    rim_dot = expr(m, unreal.MaterialExpressionDotProduct, -1200, -60)
    link(nrm, "", rim_dot, "A")
    link(rim_dir, "", rim_dot, "B")
    rim = sat(m, rim_dot, -1000, -60)
    key = add(m, const(m, 0.15, -800, -220), add(m, mul(m, shade2, const(m, 1.6, -900, -180), -800, -180), mul(m, rim, const(m, 0.50, -900, -100), -800, -100), -700, -150), -700, -200)
    lit = mul(m, body, key, -600, -50)

    cyan = col(m, (0.55, 1.15, 1.45), -600, 300)
    amber = col(m, (1.60, 0.90, 0.20), -600, 400)
    lines = add(m, mul(m, minor, const(m, 0.14, -700, 1000), -500, 1000),
                add(m, mul(m, major, const(m, 0.75, -700, 1200), -500, 1200), mul(m, grid, const(m, 0.07, -700, 1550), -500, 1550), -400, 1300), -300, 1100)
    surface = add(m, lit, mul(m, cyan, lines, -300, 300), -150, 100)

    # ---- the cut border (bright), the reveal front and the sweep band
    edge_d = binop(m, unreal.MaterialExpressionMin,
                   binop(m, unreal.MaterialExpressionMin, u, sub(m, const(m, 1.0, -1300, 1900), u, -1200, 1900), -1000, 1900),
                   binop(m, unreal.MaterialExpressionMin, v, sub(m, const(m, 1.0, -1300, 1960), v, -1200, 1960), -1000, 1960), -800, 1930)
    border = sat(m, sub(m, const(m, 1.0, -800, 2010), mul(m, edge_d, const(m, 150.0, -900, 2010), -700, 2010), -600, 2010), -500, 2010)
    front = sat(m, sub(m, const(m, 1.0, -800, 2100), mul(m, binop(m, unreal.MaterialExpressionMax, sub(m, reveal, v, -1000, 2100), const(m, 0.0, -1000, 2160), -900, 2100), const(m, 60.0, -900, 2200), -800, 2100), -700, 2100), -600, 2100)
    band = sat(m, sub(m, const(m, 1.0, -800, 2300), div(m, un(m, unreal.MaterialExpressionAbs, sub(m, v, sweep_v, -1000, 2300), -900, 2300), sweep_w, -800, 2300), -700, 2300), -600, 2300)
    glow = add(m, add(m, mul(m, border, const(m, 1.3, -500, 2060), -300, 2060), mul(m, front, const(m, 1.5, -500, 2160), -300, 2160), -200, 2110),
               mul(m, band, const(m, 0.15, -500, 2330), -300, 2330), -100, 2200)
    surface = add(m, surface, mul(m, mul(m, cyan, glow, 0, 250), const(m, 1.0, -100, 300), 100, 250), 250, 150)

    # ---- a fresnel rim and fine screen scan lines
    fres = expr(m, unreal.MaterialExpressionFresnel, -300, -500)
    surface = add(m, surface, mul(m, mul(m, cyan, fres, -100, -450), const(m, 0.05, -300, -420), 0, -450), 400, 0)
    sp = expr(m, unreal.MaterialExpressionScreenPosition, -800, -700)
    sy = mask(m, sp, -600, -700, g=True)
    scan = add(m, const(m, 0.92, -300, -700), mul(m, un(m, unreal.MaterialExpressionFrac, mul(m, sy, const(m, 540.0, -450, -740), -300, -740), -150, -740), const(m, 0.08, -150, -700), 0, -720), 100, -700)
    to_emissive(m, mul(m, surface, scan, 600, 0), 800, 0)

    MEL.recompile_material(m)
    if not EAL.save_loaded_asset(m):
        raise RuntimeError("could not save " + path)
    log("saved " + path)


def make_backdrop(mpc):
    """M_GT_BriefBackdrop: an opaque inside-out dome. Dark blue-black sky with a thin horizon glow, and below the horizon a ground plane (a flat
    grid with rings round the slab) so the clipped terrain sits on a table, as in a briefing room. Unlit, two sided; placed by AGTBriefHoloActor."""
    path = MAT_DIR + "/M_GT_BriefBackdrop"
    if EAL.does_asset_exist(path):
        m = unreal.load_asset(path)
        MEL.delete_all_material_expressions(m)
        log("rebuilding " + path)
    else:
        m = unreal.AssetToolsHelpers.get_asset_tools().create_asset("M_GT_BriefBackdrop", MAT_DIR, unreal.Material, unreal.MaterialFactoryNew())
        log("creating " + path)
    for k, v in (("blend_mode", unreal.BlendMode.BLEND_OPAQUE), ("shading_model", unreal.MaterialShadingModel.MSM_UNLIT), ("two_sided", True)):
        try:
            m.set_editor_property(k, v)
        except Exception as exc:
            note("%s not set: %s" % (k, exc))
    box = cparam(m, mpc, "SlabBox", -2600, -400)
    zp = cparam(m, mpc, "SlabZ", -2600, -100)
    min_x = mask(m, box, -2400, -500, r=True)
    min_y = mask(m, box, -2400, -440, g=True)
    max_x = mask(m, box, -2400, -380, b=True)
    max_y = mask(m, box, -2400, -320, a=True)
    base_z = mask(m, zp, -2400, -200, r=True)
    cx = mul(m, add(m, min_x, max_x, -2200, -500), const(m, 0.5, -2200, -440), -2000, -500)
    cy = mul(m, add(m, min_y, max_y, -2200, -380), const(m, 0.5, -2200, -320), -2000, -380)
    span = binop(m, unreal.MaterialExpressionMax, sub(m, max_x, min_x, -2200, -260), sub(m, max_y, min_y, -2200, -200), -2000, -230)
    cell = div(m, span, const(m, 8.0, -2000, -150), -1800, -230)

    cam = expr(m, unreal.MaterialExpressionCameraPositionWS, -2600, 300)
    cam_x = mask(m, cam, -2400, 240, r=True)
    cam_y = mask(m, cam, -2400, 300, g=True)
    cam_z = mask(m, cam, -2400, 360, b=True)
    wp = expr(m, unreal.MaterialExpressionWorldPosition, -2600, 560)
    d = un(m, unreal.MaterialExpressionNormalize, sub(m, wp, cam, -2400, 560), -2200, 560)
    dx = mask(m, d, -2000, 500, r=True)
    dy = mask(m, d, -2000, 560, g=True)
    dz = mask(m, d, -2000, 620, b=True)
    dzn = binop(m, unreal.MaterialExpressionMin, dz, const(m, -0.002, -2000, 700), -1800, 640)
    plane_z = sub(m, base_z, const(m, 60.0, -1800, 720), -1600, 720)
    t = div(m, sub(m, plane_z, cam_z, -1600, 640), dzn, -1400, 640)
    gx = add(m, cam_x, mul(m, dx, t, -1400, 500), -1200, 500)
    gy = add(m, cam_y, mul(m, dy, t, -1400, 580), -1200, 580)
    rx = sub(m, gx, cx, -1000, 500)
    ry = sub(m, gy, cy, -1000, 580)
    rad = un(m, unreal.MaterialExpressionSquareRoot, add(m, mul(m, rx, rx, -800, 500), mul(m, ry, ry, -800, 580), -600, 540), -400, 540)
    grid = binop(m, unreal.MaterialExpressionMax,
                 line_from(m, div(m, rx, cell, -1000, 900), -800, 800, 0.9),
                 line_from(m, div(m, ry, cell, -1000, 1100), -800, 1000, 0.9), -200, 900)
    rings = line_from(m, div(m, rad, cell, -600, 1300), -400, 1250, 1.4)
    fade = sat(m, sub(m, const(m, 1.0, -200, 1400), div(m, rad, mul(m, span, const(m, 3.0, -400, 1450), -200, 1450), -100, 1440), 0, 1400), 100, 1400)
    below = sat(m, mul(m, sub(m, const(m, 0.0, -1800, 800), dz, -1700, 800), const(m, 14.0, -1700, 860), -1500, 800), -1300, 800)

    cyan = col(m, (0.10, 0.80, 1.00), -200, 1600)
    ground_c = mul(m, mul(m, cyan, add(m, mul(m, grid, const(m, 0.07, -100, 1500), 0, 1500), mul(m, rings, const(m, 0.09, -100, 1560), 0, 1560), 100, 1530), 200, 1550), fade, 300, 1550)
    ground_base = mul(m, col(m, (0.002, 0.006, 0.010), 300, 1700), fade, 400, 1700)
    sky = expr(m, unreal.MaterialExpressionLinearInterpolate, 200, 1900)
    link(col(m, (0.006, 0.030, 0.048), 0, 1900), "", sky, "A")
    link(col(m, (0.000, 0.002, 0.006), 0, 1960), "", sky, "B")
    link(sat(m, mul(m, dz, const(m, 2.2, 0, 2020), 100, 2020), 200, 2020), "", sky, "Alpha")
    glow = mul(m, mul(m, col(m, (0.10, 0.60, 0.80), 200, 2100), sat(m, sub(m, const(m, 1.0, 100, 2100), mul(m, un(m, unreal.MaterialExpressionAbs, dz, 0, 2160), const(m, 22.0, 0, 2200), 100, 2160), 200, 2160), 300, 2160), 400, 2120), const(m, 0.3, 400, 2200), 500, 2160)
    ground = add(m, ground_base, ground_c, 500, 1600)
    body = expr(m, unreal.MaterialExpressionLinearInterpolate, 700, 1900)
    link(sky, "", body, "A")
    link(ground, "", body, "B")
    link(below, "", body, "Alpha")
    to_emissive(m, add(m, body, glow, 900, 1900), 1100, 1900)
    MEL.recompile_material(m)
    if not EAL.save_loaded_asset(m):
        raise RuntimeError("could not save " + path)
    log("saved " + path)


def main():
    ok = True
    try:
        mpc = make_collection()
        make_terrain(mpc)
        make_backdrop(mpc)
    except Exception:
        ok = False
        unreal.log_error("[GT-BRIEF] ERROR:\n%s" % traceback.format_exc())
    for n in NOTES:
        log("note: " + n)
    log("RESULT %s" % ("OK" if ok else "FAIL"))


main()
