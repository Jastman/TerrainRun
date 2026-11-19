"""Ground Truth (2026-11-19): route/start/goal/relay/radar markers drew BLACK in Fly (diagnosed with 'viewmode unlit': the discs turn cyan).
Cause: /Game/GroundTruth/Maps/Materials/M_GT_MarkerUnlit fed its Color parameter straight into Emissive; with
r.DefaultFeature.AutoExposure.ExtendDefaultLuminanceRange a plain emissive of 1.0 is about 1/600 of a displayed white in daylight. Fix: route the Color
through EyeAdaptationInverse (same as M_GT_RadarCueBand, see hud_make_cue_material.py). Touches only that one material, in place; no asset deleted.

Run in the FULL editor, no other editor or build running:
  UnrealEditor GroundTruth.uproject -unattended -nosplash -ExecutePythonScript=<this file>
Log lines start with [GT-MARKER]; the last is RESULT OK or RESULT FAIL. Idempotent: it rebuilds the 4-node graph each time. The instances' Color values are untouched.
"""
import traceback

import unreal

MEL = unreal.MaterialEditingLibrary
PATH = "/Game/GroundTruth/Maps/Materials/M_GT_MarkerUnlit"


def log(msg):
    unreal.log("[GT-MARKER] " + msg)


def main():
    ok = False
    try:
        m = unreal.load_asset(PATH)
        if m is None:
            raise RuntimeError("missing " + PATH)
        MEL.delete_all_material_expressions(m)       # rebuild the whole (tiny) graph: idempotent
        color = MEL.create_material_expression(m, unreal.MaterialExpressionVectorParameter, -400, 0)
        color.set_editor_property("parameter_name", "Color")
        color.set_editor_property("default_value", unreal.LinearColor(1.0, 1.0, 1.0, 1.0))
        if True:
            adapt = MEL.create_material_expression(m, unreal.MaterialExpressionEyeAdaptationInverse, -200, 0)
            pins = [str(n) for n in MEL.get_material_expression_input_names(adapt)]
            log("eye adaptation inverse inputs: %s" % pins)
            one = MEL.create_material_expression(m, unreal.MaterialExpressionConstant, -400, 80)
            one.set_editor_property("r", 1.0)
            c1 = MEL.connect_material_expressions(color, "", adapt, pins[0])
            c2 = MEL.connect_material_expressions(one, "", adapt, pins[1])
            c3 = MEL.connect_material_property(adapt, "", unreal.MaterialProperty.MP_EMISSIVE_COLOR)
            log("connected: %s %s %s" % (c1, c2, c3))
            errors = MEL.recompile_material(m)
            if errors:
                raise RuntimeError("compile errors: %s" % "; ".join(errors))
            ok = bool(c1 and c2 and c3) and unreal.EditorAssetLibrary.save_loaded_asset(m)
    except Exception:  # noqa: BLE001
        unreal.log_error("[GT-MARKER] ERROR:\n%s" % traceback.format_exc())
    log("RESULT %s" % ("OK" if ok else "FAIL"))


main()
