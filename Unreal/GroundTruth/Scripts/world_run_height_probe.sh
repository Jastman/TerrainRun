#!/usr/bin/env bash
# Ground Truth WS4 (gt-world): one-command run of the terrain height probe in a STANDALONE game session (-game), not the editor.
# It asks Cesium for Unreal what Cesium World Terrain (ion asset 1) renders at a list of points and compares it with a FOBHGT1 raster.
#
# Usage (the orchestrator runs this; sessions do not):
#   world_run_height_probe.sh [points.json] [raster.fobhgt] [extra Unreal args...]
#   world_run_height_probe.sh                     # builds the default Milford point list and compares with the Milford raster
#   GT_PROBE_MISSION=real_lantern_zion world_run_height_probe.sh     # a mission of Config/missions.json: its start, goal, relay and radar, a 6 x 6 grid and
#                                                                    # 20 route points, compared with that mission's own ground raster
# Environment:
#   GT_PROBE_MAP   map to open (default /Engine/Maps/Entry; any map works, the probe spawns itself through -GTHeightProbe)
#   GT_PROBE_TIMEOUT  seconds to wait for the samples (default 180)
#   GT_PROBE_DRY=1 print the command (token never printed) and exit
#   GT_PROBE_SKIP_BUILD_CHECK=1  do not refuse when the module binary is older than Source/GroundTruth/World
#
# Needs the editor target built after the World/ sources were added:  Build.sh GroundTruthEditor Mac Development -project=... (BUILD.md section 6).
# The Cesium ion token comes from CESIUM_ION_TOKEN, or (if unset) from Jake's file outside the repo, read into the environment of this
# process only. It is never printed, logged or written anywhere.
set -euo pipefail

PROJ_DIR="/Users/jake.steinerman/Developer/projects/IITSEC-DroneProtectFOB-Unreal/Unreal/GroundTruth"
PROJ="$PROJ_DIR/GroundTruth.uproject"
UE="/Users/Shared/Epic Games/UE_5.8"
EDITOR="$UE/Engine/Binaries/Mac/UnrealEditor.app/Contents/MacOS/UnrealEditor"
TOKEN_FILE="/Users/jake.steinerman/.config/groundtruth/cesium_ion_token"
SCRIPTS="$PROJ_DIR/Scripts"
MODULE_DYLIB="$PROJ_DIR/Binaries/Mac/libUnrealEditor-GroundTruth.dylib"

STAMP="$(date -u +%Y%m%d-%H%M%S)"
SAVED="$PROJ_DIR/Saved/GroundTruth"
POINTS="${1:-}"
PROBE_MISSION="${GT_PROBE_MISSION:-}"
if [ -n "$PROBE_MISSION" ]; then
  # The mission's ground raster (what the flight uses); the second argument still overrides it.
  MISSION_RASTER="$(python3 -B - "$PROJ_DIR/Config/missions.json" "$PROBE_MISSION" <<'PY'
import json, os, sys
doc = json.load(open(sys.argv[1]))
for m in doc["missions"]:
    if m["mission_id"] == sys.argv[2]:
        print(os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(sys.argv[1]))), m["floor"]["dir"], m["floor"]["ground_raster"]))
        break
PY
)"
  if [ -z "$MISSION_RASTER" ]; then echo "Refusing: GT_PROBE_MISSION '$PROBE_MISSION' is not in Config/missions.json."; exit 2; fi
  RASTER="${2:-$MISSION_RASTER}"
else
  RASTER="${2:-$PROJ_DIR/Content/GroundTruthData/RadarFloor/real/milford_cwt_8km_10m.fobhgt}"
fi
shift $(( $# >= 2 ? 2 : $# )) || true
MAP="${GT_PROBE_MAP:-/Engine/Maps/Entry}"
TIMEOUT="${GT_PROBE_TIMEOUT:-180}"
OUT="$SAVED/height_probe_${PROBE_MISSION:+${PROBE_MISSION}_}$STAMP.json"
LOG="$PROJ_DIR/Saved/Logs/GTHeightProbe-$STAMP.log"

echo "== Ground Truth height probe (Cesium World Terrain as rendered, standalone game) =="
df -h "$PROJ_DIR" | tail -1

if pgrep -f "MacOS/UnrealEditor( |$)|MacOS/UnrealEditor-Cmd|UnrealBuildTool|dotnet.*Build" >/dev/null 2>&1; then
  echo "Refusing: an UnrealEditor, UnrealBuildTool or dotnet build process is running (Copilot or another session)."
  pgrep -fl "MacOS/UnrealEditor( |$)|MacOS/UnrealEditor-Cmd|UnrealBuildTool|dotnet.*Build" | sed -E 's/(-[A-Za-z]*[Tt]oken[^ ]*)/<redacted>/g' || true
  exit 2
fi

if [ ! -f "$RASTER" ]; then
  echo "Refusing: raster not found: $RASTER"
  exit 2
fi

if [ "${GT_PROBE_SKIP_BUILD_CHECK:-0}" != "1" ]; then
  if [ ! -f "$MODULE_DYLIB" ]; then
    echo "Refusing: $MODULE_DYLIB is missing; build the GroundTruthEditor target first."
    exit 2
  fi
  NEWEST="$(find "$PROJ_DIR/Source/GroundTruth/World" -name '*.cpp' -o -name '*.h' | xargs ls -t | head -1 || true)"
  if [ "$NEWEST" -nt "$MODULE_DYLIB" ]; then
    echo "Refusing: $NEWEST is newer than the module binary. Build the GroundTruthEditor target first (BUILD.md section 6)."
    exit 2
  fi
fi

mkdir -p "$SAVED" "$PROJ_DIR/Saved/Logs"
if [ -z "$POINTS" ]; then
  POINTS="$SAVED/height_probe_points_$STAMP.json"
  if [ -n "$PROBE_MISSION" ]; then
    python3 -B "$SCRIPTS/world_make_probe_points.py" make --mission-id "$PROBE_MISSION" --grid 6 --out "$POINTS"
  else
    python3 -B "$SCRIPTS/world_make_probe_points.py" make --raster "$RASTER" --out "$POINTS"
  fi
fi
echo "points: $POINTS"
echo "raster: $RASTER"
echo "results: $OUT"

ARGS=(
  "$PROJ" "$MAP" -game -windowed -ResX=640 -ResY=360 -log "-abslog=$LOG" -NoVSync -NoSound
  "-GTHeightProbe=$POINTS" "-GTHeightProbeRaster=$RASTER" "-GTHeightProbeOut=$OUT" "-GTHeightProbeTimeout=$TIMEOUT"
)
ARGS+=("$@")

echo "command: \"$EDITOR\" ${ARGS[*]}"
if [ "${GT_PROBE_DRY:-0}" = "1" ]; then
  echo "dry run: not launching"
  exit 0
fi

if [ -z "${CESIUM_ION_TOKEN:-}" ]; then
  if [ -r "$TOKEN_FILE" ]; then
    CESIUM_ION_TOKEN="$(tr -d '\r\n' < "$TOKEN_FILE")"
    export CESIUM_ION_TOKEN
    echo "token: read from Jake's token file into this process environment (value not shown)"
  else
    echo "token: CESIUM_ION_TOKEN is not set and the token file is not readable; ion streaming will fail."
  fi
else
  echo "token: CESIUM_ION_TOKEN already set (value not shown)"
fi

set +e
"$EDITOR" "${ARGS[@]}"
CODE=$?
set -e
echo "exit code: $CODE (0 = every point sampled, 3 = see the results file)"
echo "log: $LOG"
grep -E "GTHEIGHTPROBE|LogCesium: (Error|Warning)" "$LOG" | grep -viE "token|access_token|Authorization" | tail -n 40 || true
if [ -f "$OUT" ]; then
  python3 -B "$SCRIPTS/world_make_probe_points.py" summarize --results "$OUT" --raster "$RASTER" || true
else
  echo "no results file was written: $OUT"
fi
exit $CODE
