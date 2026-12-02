#!/usr/bin/env bash
# Ground Truth WS7 (gt-look): run the look check, one standalone game per variant (Docs/GroundTruth/LOOK.md).
#
#   Scripts/look_run_check.sh                          # all variants, in the order below
#   Scripts/look_run_check.sh baseline baseline_floor  # just these
#   GT_LOOK_DRY=1 Scripts/look_run_check.sh            # print the commands only
#   GT_LOOK_SSE=8 Scripts/look_run_check.sh water      # the flying game's detail setting instead of 2
#   GT_LOOK_EXTRA="-GTLookShots=2" Scripts/look_run_check.sh baseline
#
# Pictures and results.json land in Saved/GroundTruth/LookCheck/<variant>/<UTC stamp>/. The ion token is read from
# CESIUM_ION_TOKEN or Jake's token file into this process environment only and never printed.
set -euo pipefail

PROJ_DIR="/Users/jake.steinerman/Developer/projects/IITSEC-DroneProtectFOB-Unreal/Unreal/GroundTruth"
PROJ="$PROJ_DIR/GroundTruth.uproject"
UE="/Users/Shared/Epic Games/UE_5.8"
EDITOR="$UE/Engine/Binaries/Mac/UnrealEditor.app/Contents/MacOS/UnrealEditor"
TOKEN_FILE="/Users/jake.steinerman/.config/groundtruth/cesium_ion_token"
MODULE_DYLIB="$PROJ_DIR/Binaries/Mac/libUnrealEditor-GroundTruth.dylib"
MAP_NAME="${GT_LOOK_MAP:-GT_Petrel_Milford_R2}"
MAP_FILE="$PROJ_DIR/Content/GroundTruth/Maps/$MAP_NAME.umap"
# A plain game mode: no flow, no UI, no greybox pawn in the pictures.
MAP_URL="/Game/GroundTruth/Maps/$MAP_NAME?game=/Script/Engine.GameModeBase"
DATA="$PROJ_DIR/Content/GroundTruth/Look/milford_look.json"
SSE="${GT_LOOK_SSE:-2}"
MAX_S="${GT_LOOK_MAX_S:-900}"
RES="${GT_LOOK_RES:-1920x1080}"

if [ "$#" -gt 0 ]; then VARIANTS=("$@"); else
  VARIANTS=(baseline baseline_floor floor_hologram water_plane_only water water_detail water_bathy google)
fi

echo "== Ground Truth look check =="
echo "map=$MAP_NAME sse=$SSE variants=${VARIANTS[*]}"
df -h "$PROJ_DIR" | tail -1

if pgrep -f "MacOS/UnrealEditor( |$)|MacOS/UnrealEditor-Cmd|UnrealBuildTool|dotnet.*Build" >/dev/null 2>&1; then
  echo "Refusing: an UnrealEditor, UnrealBuildTool or dotnet build process is running."
  exit 2
fi
[ -f "$MAP_FILE" ] || { echo "Refusing: map missing: $MAP_FILE"; exit 2; }
[ -f "$DATA" ] || { echo "Refusing: $DATA missing; run: python3 -B $PROJ_DIR/Scripts/look_terrain_diag.py"; exit 2; }
if [ "${GT_LOOK_SKIP_BUILD_CHECK:-0}" != "1" ]; then
  [ -f "$MODULE_DYLIB" ] || { echo "Refusing: $MODULE_DYLIB missing; build GroundTruthEditor first."; exit 2; }
  NEWEST="$(find "$PROJ_DIR/Source/GroundTruth" \( -name '*.cpp' -o -name '*.h' \) -print0 | xargs -0 ls -t | head -1 || true)"
  if [ "$NEWEST" -nt "$MODULE_DYLIB" ]; then
    echo "Refusing: $NEWEST is newer than the module binary. Build GroundTruthEditor first."; exit 2
  fi
fi

if [ "${GT_LOOK_DRY:-0}" != "1" ] && [ -z "${CESIUM_ION_TOKEN:-}" ]; then
  if [ -r "$TOKEN_FILE" ]; then
    CESIUM_ION_TOKEN="$(tr -d '\r\n' < "$TOKEN_FILE")"; export CESIUM_ION_TOKEN
    echo "token: read into this process environment (value not shown)"
  else
    echo "token: not available; ion streaming will fail"
  fi
fi

mkdir -p "$PROJ_DIR/Saved/Logs"
OVERALL=0
for V in "${VARIANTS[@]}"; do
  STAMP="$(date -u +%Y%m%d-%H%M%S)"
  LOG="$PROJ_DIR/Saved/Logs/GTLook-$V-$STAMP.log"
  ARGS=("$PROJ" "$MAP_URL" -game -windowed "-ResX=${RES%x*}" "-ResY=${RES#*x}" -log "-abslog=$LOG" -NoVSync -FOBDisableRequestCache
        -GTLookCheck "-GTLookVariant=$V" "-GTLookSSE=$SSE")
  # shellcheck disable=SC2206
  if [ -n "${GT_LOOK_EXTRA:-}" ]; then ARGS+=(${GT_LOOK_EXTRA}); fi
  echo "-- $V: \"$EDITOR\" ${ARGS[*]}"
  if [ "${GT_LOOK_DRY:-0}" = "1" ]; then continue; fi
  set +e
  "$EDITOR" "${ARGS[@]}" &
  PID=$!
  ( sleep "$MAX_S"; kill "$PID" 2>/dev/null && echo "watchdog: killed $V after $MAX_S s" ) &
  WD=$!
  wait "$PID"; CODE=$?
  kill "$WD" 2>/dev/null; wait "$WD" 2>/dev/null
  set -e
  echo "exit code: $CODE  log: $LOG"
  grep -E "GTLOOK|LogCesium: (Error|Warning)" "$LOG" | grep -viE "token|access_token|Authorization" | tail -n 30 || true
  grep -q "GTLOOK RESULT OK" "$LOG" || OVERALL=1
done
exit $OVERALL
