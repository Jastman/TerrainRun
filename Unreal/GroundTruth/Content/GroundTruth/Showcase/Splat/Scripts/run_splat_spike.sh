#!/usr/bin/env bash
# Ground Truth WS14 (gt-splat): one-command run of spike S in a STANDALONE game session (-game), not PIE.
# TEST STAND-IN, NOT FOR BOOTH: the tilesets it loads are test-only stand-ins.
#
# Usage (the orchestrator runs this; sessions do not):
#   run_splat_spike.sh [tileset_id] [site_id] [extra Unreal args...]
#   run_splat_spike.sh standin_6136402 PETREL_placeholder
#   run_splat_spike.sh standin_5011045 PETREL_placeholder -GTSplatNoOcclusion
#   run_splat_spike.sh standin_6136402 PETREL_placeholder_hole -GTSplatScale=0.05 -GTSplatUp=-Y
# Environment:
#   GT_SPLAT_MAP   map to open (default /Engine/Maps/Entry; any map works, the director spawns via -GTSplatSpike)
#   GT_SPLAT_RES   resolution WxH (default 1920x1080)
#   GT_SPLAT_DRY=1 print the command (token never printed) and exit
#
# The Cesium ion token comes from CESIUM_ION_TOKEN, or (if unset) from Jake's file outside the repo, read into the
# environment of this process only. It is never printed, logged or written anywhere.
set -euo pipefail

PROJ_DIR="/Users/jake.steinerman/Developer/projects/IITSEC-DroneProtectFOB-Unreal/Unreal/GroundTruth"
PROJ="$PROJ_DIR/GroundTruth.uproject"
UE="/Users/Shared/Epic Games/UE_5.8"
EDITOR="$UE/Engine/Binaries/Mac/UnrealEditor.app/Contents/MacOS/UnrealEditor"
TOKEN_FILE="/Users/jake.steinerman/.config/groundtruth/cesium_ion_token"

TILESET="${1:-standin_6136402}"
SITE="${2:-PETREL_placeholder}"
shift $(( $# >= 2 ? 2 : $# )) || true
MAP="${GT_SPLAT_MAP:-/Engine/Maps/Entry}"
RES="${GT_SPLAT_RES:-1920x1080}"
RESX="${RES%x*}"
RESY="${RES#*x}"
STAMP="$(date -u +%Y%m%d-%H%M%S)"
LOG="$PROJ_DIR/Saved/Logs/GTSplatSpike-$STAMP.log"

echo "== Ground Truth spike S (TEST STAND-IN, NOT FOR BOOTH) =="
echo "tileset=$TILESET site=$SITE map=$MAP res=${RESX}x${RESY}"
df -h "$PROJ_DIR" | tail -1

if pgrep -f "MacOS/UnrealEditor( |$)|MacOS/UnrealEditor-Cmd|UnrealBuildTool|dotnet.*Build" >/dev/null 2>&1; then
  echo "Refusing: an UnrealEditor, UnrealBuildTool or dotnet build process is running (Copilot or another session)."
  pgrep -fl "MacOS/UnrealEditor( |$)|MacOS/UnrealEditor-Cmd|UnrealBuildTool|dotnet.*Build" | sed -E 's/(-[A-Za-z]*[Tt]oken[^ ]*)/<redacted>/g' || true
  exit 2
fi

ARGS=(
  "$PROJ" "$MAP" -game -windowed "-ResX=$RESX" "-ResY=$RESY" -log "-abslog=$LOG"
  -NoVSync "-ExecCmds=t.MaxFPS 0" -NoSound
  -GTSplatSpike "-GTSplatTileset=$TILESET" "-GTSplatSite=$SITE" -GTSplatQuit
)
ARGS+=("$@")

echo "command: \"$EDITOR\" ${ARGS[*]}"
if [ "${GT_SPLAT_DRY:-0}" = "1" ]; then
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
echo "exit code: $CODE"
echo "log: $LOG"
grep -E "GTSPLAT|LogCesium: (Error|Warning)" "$LOG" | grep -viE "token|access_token|Authorization" | tail -n 80 || true
python3 -I "$PROJ_DIR/Content/GroundTruth/Showcase/Splat/Scripts/summarize_splat_spike.py" --latest || true
exit $CODE
