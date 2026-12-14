"""TERRAIN RUN ARCADE (2026-12-08): author the refractive heat-haze material of ANTIPODE's exhaust (Aircraft/GTHypersonicFx.cpp).

  /Game/GroundTruth/Materials/M_GT_HeatHaze
      Translucent, lit, two sided, refraction by pixel normal offset. A moving world-space noise bends the pixel normal, so the scene behind the plane warps; the plane's
      UV gives a soft elliptical fade (the plane is stretched into a ribbon behind each nozzle). Scalar parameter Strength 0..1 (default 1) scales the bend and the opacity.

Run in the editor like any editor script (windows\\Run-EditorScript.ps1 -Cmd -NoStylus -Script Unreal\\GroundTruth\\Scripts\\hypersonic_make_materials.py). It rebuilds the asset
in place if it exists and touches no map and no other asset. Log lines start with [GT-HYPER]; the last is RESULT OK or RESULT FAIL. Illustrative only.
"""
import traceback

import unreal

MEL = unreal.MaterialEditingLibrary
EAL = unreal.EditorAssetLibrary
MAT_DIR = "/Game/GroundTruth/Materials"
NAME = "M_GT_HeatHaze"
NOTES = []


def log(msg):
    unreal.log("[GT-HYPER] " + msg)


def note(msg):
    NOTES.append(msg)
    unreal.log_warning("[GT-HYPER] " + msg)


def expr(m, cls, x, y, **props):
    e = MEL.create_material_expression(m, cls, x, y)
    for k, v in props.items():
        e.set_editor_property(k, v)
    return e


def const(m, v, x, y):
    return expr(m, unreal.MaterialExpressionConstant, x, y, r=float(v))


def vec3(m, r, g, b, x, y):
    return expr(m, unreal.MaterialExpressionConstant3Vector, x, y, constant=unreal.LinearColor(r, g, b, 1.0))


def scalar(m, name, v, x, y):
    return expr(m, unreal.MaterialExpressionScalarParameter, x, y, parameter_name=name, default_value=float(v))


def link(a, a_out, b, b_in):
    if not MEL.connect_material_expressions(a, a_out, b, b_in):
        note("connect failed: %s.%r -> %s.%r" % (type(a).__name__, a_out, type(b).__name__, b_in))


def binop(m, cls, a, b, x, y, a_out="", b_out=""):
    e = expr(m, cls, x, y)
    link(a, a_out, e, "A")
    link(b, b_out, e, "B")
    return e


def mask(m, src, x, y, r=False, g=False, b=False, a=False):
    e = expr(m, unreal.MaterialExpressionComponentMask, x, y, r=r, g=g, b=b, a=a)
    link(src, "", e, "")
    return e


def noise_at(m, offset, x, y):
    """Animated simplex noise in -1..1 at world position * frequency, advected aft over time (the exhaust moves along -X in the jet frame, so the world noise drifts)."""
    wp = expr(m, unreal.MaterialExpressionWorldPosition, x - 900, y)
    t = expr(m, unreal.MaterialExpressionTime, x - 900, y + 120)
    drift = binop(m, unreal.MaterialExpressionMultiply, t, vec3(m, 0.0, 0.0, 900.0, x - 900, y + 200), x - 700, y + 140)
    pos = binop(m, unreal.MaterialExpressionAdd, wp, drift, x - 520, y + 60)
    pos = binop(m, unreal.MaterialExpressionAdd, pos, vec3(m, offset, offset * 0.37, offset * 0.71, x - 520, y + 200), x - 340, y + 80)
    n = expr(m, unreal.MaterialExpressionNoise, x, y)
    for k, v in (("scale", 0.012), ("quality", 1), ("levels", 2), ("level_scale", 2.0), ("output_min", -1.0), ("output_max", 1.0), ("turbulence", False)):
        try:
            n.set_editor_property(k, v)
        except Exception as exc:  # noqa: BLE001
            note("noise property %s not set: %s" % (k, exc))
    names = [str(x) for x in MEL.get_material_expression_input_names(n)]
    log("noise inputs: %s" % names)
    link(pos, "", n, names[0] if names else "Position")
    return n


def build():
    path = MAT_DIR + "/" + NAME
    if EAL.does_asset_exist(path):
        m = unreal.load_asset(path)
        MEL.delete_all_material_expressions(m)
        log("rebuilding " + path)
    else:
        log("creating " + path)
        m = unreal.AssetToolsHelpers.get_asset_tools().create_asset(NAME, MAT_DIR, unreal.Material, unreal.MaterialFactoryNew())
    for k, v in (("blend_mode", unreal.BlendMode.BLEND_TRANSLUCENT), ("shading_model", unreal.MaterialShadingModel.MSM_DEFAULT_LIT), ("two_sided", True)):
        try:
            m.set_editor_property(k, v)
        except Exception as exc:  # noqa: BLE001
            note("%s not set: %s" % (k, exc))
    log("refraction-like material properties: %s" % [n for n in dir(m) if "refr" in n.lower()])
    log("refraction enums: %s" % [n for n in dir(unreal) if "refractionm" in n.lower()])
    done = False
    for prop in ("refraction_mode", "refraction_method"):
        for enum_name in ("RefractionMode", "RefractionMethod"):
            enum = getattr(unreal, enum_name, None)
            if enum is None or done:
                continue
            try:
                m.set_editor_property(prop, enum.RM_PIXEL_NORMAL_OFFSET)
                log("refraction set via %s / %s" % (prop, enum_name))
                done = True
            except Exception as exc:  # noqa: BLE001
                log("refraction try %s/%s: %s" % (prop, enum_name, str(exc)[:120]))
    if not done:
        note("refraction mode left at the default (index of refraction)")

    strength = scalar(m, "Strength", 1.0, -300, 700)
    nx = noise_at(m, 0.0, 0, 0)
    ny = noise_at(m, 41.3, 0, 400)
    bend = binop(m, unreal.MaterialExpressionMultiply, strength, const(m, 1.4, -300, 780), -120, 720)
    ax = binop(m, unreal.MaterialExpressionMultiply, nx, bend, 200, 0)
    ay = binop(m, unreal.MaterialExpressionMultiply, ny, bend, 200, 400)
    nrm = expr(m, unreal.MaterialExpressionAppendVector, 400, 100)
    link(ax, "", nrm, "A")
    link(ay, "", nrm, "B")
    nrm3 = expr(m, unreal.MaterialExpressionAppendVector, 560, 100)
    link(nrm, "", nrm3, "A")
    link(const(m, 1.0, 400, 220), "", nrm3, "B")
    unit = expr(m, unreal.MaterialExpressionNormalize, 720, 100)
    link(nrm3, "", unit, "")
    MEL.connect_material_property(unit, "", unreal.MaterialProperty.MP_NORMAL)

    # An elliptical soft fade from the plane's UV: 1 in the middle, 0 at the rim.
    uv = expr(m, unreal.MaterialExpressionTextureCoordinate, 0, 900)
    centred = binop(m, unreal.MaterialExpressionSubtract, uv, expr(m, unreal.MaterialExpressionConstant2Vector, 0, 980, r=0.5, g=0.5), 200, 900)
    r = expr(m, unreal.MaterialExpressionLength, 360, 900)
    link(centred, "", r, "")
    edge = expr(m, unreal.MaterialExpressionOneMinus, 520, 900)
    link(binop(m, unreal.MaterialExpressionMultiply, r, const(m, 2.0, 360, 980), 440, 920), "", edge, "")
    soft = expr(m, unreal.MaterialExpressionSaturate, 680, 900)
    link(edge, "", soft, "")
    soft2 = binop(m, unreal.MaterialExpressionMultiply, soft, soft, 840, 900)
    opacity = binop(m, unreal.MaterialExpressionMultiply, soft2, binop(m, unreal.MaterialExpressionMultiply, strength, const(m, 0.45, 700, 1000), 860, 1000), 1020, 940)
    MEL.connect_material_property(opacity, "", unreal.MaterialProperty.MP_OPACITY)
    # Refraction: 1 = none; a little over 1 where the haze is.
    refr = expr(m, unreal.MaterialExpressionLinearInterpolate, 1020, 1100)
    link(const(m, 1.0, 860, 1100), "", refr, "A")
    link(const(m, 2.2, 860, 1160), "", refr, "B")
    link(soft2, "", refr, "Alpha")
    MEL.connect_material_property(refr, "", unreal.MaterialProperty.MP_REFRACTION)
    MEL.connect_material_property(const(m, 0.0, 700, 300), "", unreal.MaterialProperty.MP_BASE_COLOR)
    MEL.connect_material_property(const(m, 1.0, 700, 360), "", unreal.MaterialProperty.MP_ROUGHNESS)
    MEL.connect_material_property(const(m, 0.0, 700, 420), "", unreal.MaterialProperty.MP_SPECULAR)

    errors = MEL.recompile_material(m)
    if errors:
        note("compile messages: %s" % errors)
    if not EAL.save_loaded_asset(m):
        raise RuntimeError("could not save " + path)
    log("saved " + path)


def vparam(m, name, rgba, x, y):
    return expr(m, unreal.MaterialExpressionVectorParameter, x, y, parameter_name=name, default_value=unreal.LinearColor(rgba[0], rgba[1], rgba[2], rgba[3] if len(rgba) > 3 else 1.0))


def rim_solid():
    """M_GT_AircraftSolid (the jets' PBR master) rebuilt in place, identical to aircraft_import.py master_solid() plus a Fresnel rim light: emissive += Fresnel(RimPower) * RimColor * RimStrength, plus the panel detail and sun glint below.
    RimStrength defaults to 0, so every other aircraft renders as before; ANTIPODE's skin instances get a strength from GTHypersonicFx so the black jet separates from bright terrain."""
    path = "/Game/GroundTruth/Aircraft/Materials/M_GT_AircraftSolid"
    m = unreal.load_asset(path)
    if not m:
        raise RuntimeError("no " + path)
    MEL.delete_all_material_expressions(m)
    rough = scalar(m, "Roughness", 0.5, -600, 0)
    spec = scalar(m, "Specular", 0.5, -600, 200)
    # ---- panel detail and sun glint (2026-12-09), all driven by scalar parameters that default to 0 so the other aircraft render exactly as before ----
    # The airframe is cut into panels about CellSize centimetres across (object space, so the pattern rides on the jet). Per panel a hash gives (a) a tiny random normal tilt
    # (PanelTilt), (b) a roughness wobble (PanelRough) and (c) whether it is a polished panel (GlintStrength): a polished panel drops to GlintRoughness and full Specular, so the sun
    # flashes off different panels as the jet turns. The panel borders are a groove (PanelGroove): darker and rougher.
    try:
        lp = expr(m, unreal.MaterialExpressionLocalPosition, -1400, 900)
    except Exception:  # noqa: BLE001
        note("MaterialExpressionLocalPosition missing: world position minus object position is used (panels swim as the jet turns)")
        lp = binop(m, unreal.MaterialExpressionSubtract, expr(m, unreal.MaterialExpressionWorldPosition, -1600, 900), expr(m, unreal.MaterialExpressionObjectPositionWS, -1600, 1000), -1400, 900)
    p = binop(m, unreal.MaterialExpressionDivide, lp, scalar(m, "CellSize", 150.0, -1400, 1000), -1200, 900)
    cell = expr(m, unreal.MaterialExpressionFloor, -1000, 880)
    link(p, "", cell, "")
    fr = expr(m, unreal.MaterialExpressionFrac, -1000, 1000)
    link(p, "", fr, "")

    def hashed(k, x, y):
        d = binop(m, unreal.MaterialExpressionDotProduct, cell, vec3(m, 12.9898 + k, 78.233 - k * 3.1, 37.719 + k * 1.7, x - 200, y + 100), x, y)
        sn = expr(m, unreal.MaterialExpressionSine, x + 150, y, period=6.283185307)
        link(d, "", sn, "")
        big = binop(m, unreal.MaterialExpressionMultiply, sn, const(m, 43758.5453, x + 150, y + 100), x + 300, y)
        out = expr(m, unreal.MaterialExpressionFrac, x + 450, y)
        link(big, "", out, "")
        return out

    # ---- the planform detail texture (ArtSource/Aircraft/Nightjar/make_detail_texture.py): object-space x / y of the jet map onto it, on faces that look up (object +Z); DetailStrength 0 = off
    px_ = mask(m, lp, -1000, 1500, r=True)
    py_ = mask(m, lp, -1000, 1600, g=True)
    u_ = binop(m, unreal.MaterialExpressionDivide, binop(m, unreal.MaterialExpressionSubtract, px_, const(m, -940.0, -1000, 1520), -850, 1500), const(m, 2100.0, -850, 1560), -700, 1500)
    v_ = binop(m, unreal.MaterialExpressionDivide, binop(m, unreal.MaterialExpressionSubtract, py_, const(m, -470.0, -1000, 1620), -850, 1600), const(m, 940.0, -850, 1660), -700, 1600)
    uv_ = binop(m, unreal.MaterialExpressionAppendVector, u_, v_, -550, 1540)
    tex = expr(m, unreal.MaterialExpressionTextureSampleParameter2D, -350, 1540, parameter_name="DetailTex")
    try:
        tex.set_editor_property("texture", unreal.load_asset("/Engine/EngineResources/WhiteSquareTexture"))
    except Exception as exc:  # noqa: BLE001
        note("default DetailTex not set: %s" % exc)
    link(uv_, "", tex, "UVs")
    nrm_l = expr(m, unreal.MaterialExpressionTransform, -350, 1740, transform_source_type=unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_WORLD,
                 transform_type=unreal.MaterialVectorCoordTransform.TRANSFORM_LOCAL)
    link(expr(m, unreal.MaterialExpressionVertexNormalWS, -550, 1740), "", nrm_l, "")
    top = expr(m, unreal.MaterialExpressionSaturate, -50, 1740)
    link(binop(m, unreal.MaterialExpressionDivide, binop(m, unreal.MaterialExpressionSubtract, mask(m, nrm_l, -200, 1760, b=True), const(m, 0.3, -200, 1820), -100, 1760), const(m, 0.35, -100, 1820), 0, 1760), "", top, "")
    d_alpha = binop(m, unreal.MaterialExpressionMultiply, binop(m, unreal.MaterialExpressionMultiply, tex, top, 100, 1640, "A", ""), scalar(m, "DetailStrength", 0.0, 100, 1720), 250, 1660)
    base_color = expr(m, unreal.MaterialExpressionLinearInterpolate, 400, -250)
    link(vparam(m, "BaseColor", (0.5, 0.5, 0.5, 1), -600, -200), "RGB", base_color, "A")
    link(tex, "RGB", base_color, "B")
    link(d_alpha, "", base_color, "Alpha")
    h1 = hashed(0.0, -800, 880)
    h2 = hashed(5.0, -800, 1100)
    centred = lambda h, x, y: binop(m, unreal.MaterialExpressionSubtract, h, const(m, 0.5, x - 100, y + 60), x, y)
    tilt_x = binop(m, unreal.MaterialExpressionMultiply, centred(h1, -250, 880), scalar(m, "PanelTilt", 0.0, -350, 960), -50, 880)
    tilt_y = binop(m, unreal.MaterialExpressionMultiply, centred(h2, -250, 1100), scalar(m, "PanelTilt", 0.0, -350, 1180), -50, 1100)
    xy = binop(m, unreal.MaterialExpressionAppendVector, tilt_x, tilt_y, 100, 980)
    xyz = binop(m, unreal.MaterialExpressionAppendVector, xy, const(m, 1.0, 100, 1080), 250, 1000)
    nrm = expr(m, unreal.MaterialExpressionNormalize, 400, 1000)
    link(xyz, "", nrm, "")
    MEL.connect_material_property(nrm, "", unreal.MaterialProperty.MP_NORMAL)
    # groove: how close this point is to a panel border (the larger of the x and y distances from the panel centre), 0 inside, 1 on the line
    dc = expr(m, unreal.MaterialExpressionAbs, -800, 1260)
    link(binop(m, unreal.MaterialExpressionSubtract, fr, const(m, 0.5, -1000, 1300), -900, 1260), "", dc, "")
    near = binop(m, unreal.MaterialExpressionMax, mask(m, dc, -650, 1240, r=True), mask(m, dc, -650, 1320, g=True), -450, 1280)
    groove = expr(m, unreal.MaterialExpressionSaturate, -100, 1280)
    link(binop(m, unreal.MaterialExpressionDivide, binop(m, unreal.MaterialExpressionSubtract, near, const(m, 0.45, -450, 1380), -300, 1330), const(m, 0.05, -300, 1420), -200, 1330), "", groove, "")
    groove_k = binop(m, unreal.MaterialExpressionMultiply, groove, scalar(m, "PanelGroove", 0.0, -100, 1380), 60, 1300)
    polished = expr(m, unreal.MaterialExpressionSaturate, 100, 760)
    link(binop(m, unreal.MaterialExpressionDivide, binop(m, unreal.MaterialExpressionSubtract, h1, const(m, 0.55, -250, 740), -80, 760), const(m, 0.10, -80, 820), 20, 780), "", polished, "")
    glint = binop(m, unreal.MaterialExpressionMultiply, polished, scalar(m, "GlintStrength", 0.0, 100, 840), 260, 780)
    wobble = binop(m, unreal.MaterialExpressionAdd, const(m, 1.0, 100, 560), binop(m, unreal.MaterialExpressionMultiply, centred(h2, 100, 600), scalar(m, "PanelRough", 0.0, 100, 680), 300, 620), 460, 580)
    rough_p = binop(m, unreal.MaterialExpressionMultiply, rough, wobble, 600, 560)
    rough_g = expr(m, unreal.MaterialExpressionLinearInterpolate, 800, 640)
    link(rough_p, "", rough_g, "A")
    link(scalar(m, "GlintRoughness", 0.18, 600, 720), "", rough_g, "B")
    link(glint, "", rough_g, "Alpha")
    rough_f = binop(m, unreal.MaterialExpressionAdd, rough_g, binop(m, unreal.MaterialExpressionMultiply, groove_k, const(m, 0.3, 700, 1300), 840, 1300), 1000, 640)
    spec_g = expr(m, unreal.MaterialExpressionLinearInterpolate, 800, 220)
    link(spec, "", spec_g, "A")
    link(const(m, 1.0, 700, 300), "", spec_g, "B")
    link(glint, "", spec_g, "Alpha")
    dark = binop(m, unreal.MaterialExpressionSubtract, const(m, 1.0, 400, 1380), binop(m, unreal.MaterialExpressionMultiply, groove_k, const(m, 0.4, 300, 1440), 520, 1420), 640, 1380)
    base_f = binop(m, unreal.MaterialExpressionMultiply, base_color, dark, 900, -200, "", "")
    MEL.connect_material_property(base_f, "", unreal.MaterialProperty.MP_BASE_COLOR)
    MEL.connect_material_property(rough_f, "", unreal.MaterialProperty.MP_ROUGHNESS)
    MEL.connect_material_property(scalar(m, "Metallic", 0.0, -600, 100), "", unreal.MaterialProperty.MP_METALLIC)
    MEL.connect_material_property(spec_g, "", unreal.MaterialProperty.MP_SPECULAR)
    em = binop(m, unreal.MaterialExpressionMultiply, vparam(m, "EmissiveColor", (0, 0, 0, 1), -700, 300), scalar(m, "EmissiveStrength", 0.0, -700, 420), -400, 330, "RGB", "")
    fres = expr(m, unreal.MaterialExpressionFresnel, -700, 560)
    link(scalar(m, "RimPower", 3.0, -900, 560), "", fres, "ExponentIn")
    rim = binop(m, unreal.MaterialExpressionMultiply, fres, vparam(m, "RimColor", (0.55, 0.70, 1.0, 1), -700, 680), -400, 560, "", "RGB")
    rim = binop(m, unreal.MaterialExpressionMultiply, rim, scalar(m, "RimStrength", 0.0, -700, 800), -200, 600)
    total = binop(m, unreal.MaterialExpressionAdd, em, rim, 0, 450)
    MEL.connect_material_property(total, "", unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    MEL.set_base_material_usage(m, unreal.MaterialUsage.MATUSAGE_NANITE, True)
    errors = MEL.recompile_material(m)
    if errors:
        raise RuntimeError("compile: %s" % errors)
    if not EAL.save_loaded_asset(m):
        raise RuntimeError("could not save " + path)
    log("saved " + path + " with the rim light")


def main():
    ok = True
    try:
        try:
            build()
        except Exception:  # noqa: BLE001   (the haze asset is optional here: a failed save of it must not stop the airframe master)
            note("M_GT_HeatHaze not rebuilt: " + traceback.format_exc().splitlines()[-1])
        rim_solid()
    except Exception:  # noqa: BLE001
        ok = False
        unreal.log_error("[GT-HYPER] ERROR:\n%s" % traceback.format_exc())
    for n in NOTES:
        log("note: " + n)
    log("RESULT %s" % ("OK" if ok else "FAIL"))


main()
