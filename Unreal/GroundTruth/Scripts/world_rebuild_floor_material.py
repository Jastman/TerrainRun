"""Rebuild /Game/GroundTruth/Maps/Materials/M_GT_FloorGreybox (the radar ceiling look) in place, so every map keeps its reference.

  UnrealEditor GroundTruth.uproject -unattended -nosplash -stdout -FullStdOutLogOutput -ExecutePythonScript="<abs path>/world_rebuild_floor_material.py"

Graph and parameters: world_common.build_floor_material_graph. Log lines start with [GT-WORLD]; the last is RESULT OK or RESULT FAIL.
"""
import os
import sys
import traceback

sys.dont_write_bytecode = True
HERE = os.path.dirname(os.path.abspath(__file__))
if HERE not in sys.path:
    sys.path.insert(0, HERE)

import unreal  # noqa: E402
import world_common as wc  # noqa: E402

try:
    wc.ensure_floor_material(rebuild=True)
    wc.log("RESULT OK")
except Exception:  # noqa: BLE001
    unreal.log_error("[GT-WORLD] ERROR rebuilding the floor material:\n" + traceback.format_exc())
    wc.log("RESULT FAIL")
