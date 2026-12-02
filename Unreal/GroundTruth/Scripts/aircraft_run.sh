#!/usr/bin/env bash
# Ground Truth (gt-assets): run the aircraft import or the aircraft showcase capture (Docs/GroundTruth/AIRCRAFT_ASSETS.md).
#
#   Scripts/aircraft_run.sh import                 import the glb meshes, textures and materials into /Game/GroundTruth/Aircraft (editor, Python)
#   Scripts/aircraft_run.sh showcase [extra args]  take the pictures in a standalone game; they land in Saved/GroundTruth/AircraftShowcase/<stamp>/
#   GT_AIRCRAFT_DRY=1 Scripts/aircraft_run.sh ...  print the command only
# Examples of extra args: -GTAvisIds=PETREL,MOTH  -GTAvisSettle=1.0  -GTAvisKeepOpen
#
# One editor or game process at a time: refuses if an editor, UnrealBuildTool or a dotnet build is running, or if
# the Cesium request cache WAL is over 2 GB. Both modes quit by themselves (the Python script ends the editor, the director requests exit).
# No ion token is needed or read. Every game launch passes -FOBDisableRequestCache.
set -euo pipefail
MODE="${1:-}"; shift || true
PROJ_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
PROJ="$PROJ_DIR/GroundTruth.uproject"
UE="/Users/Shared/Epic Games/UE_5.8"
EDITOR="$UE/Engine/Binaries/Mac/UnrealEditor.app/Contents/MacOS/UnrealEditor"
STAMP="$(date -u +%Y%m%d-%H%M%S)"
mkdir -p "$PROJ_DIR/Saved/Logs"
LOG="$PROJ_DIR/Saved/Logs/GTAircraft-${MODE:-none}-$STAMP.log"

case "$MODE" in
  import)   ARGS=("$PROJ" -unattended -nosplash -FOBDisableRequestCache "-abslog=$LOG" "-ExecutePythonScript=$PROJ_DIR/Scripts/aircraft_import.py") ;;
  showcase) ARGS=("$PROJ" "/Engine/Maps/Entry?game=/Script/Engine.GameModeBase" -game -windowed -ResX=1920 -ResY=1080 -log "-abslog=$LOG" -NoVSync
                  -FOBDisableRequestCache -GTAircraftShowcase "$@") ;;
  *) echo "usage: $0 import | showcase [args]"; exit 2 ;;
esac
echo "mode=$MODE log=$LOG"
echo "\"$EDITOR\" ${ARGS[*]}"
[ "${GT_AIRCRAFT_DRY:-0}" = "1" ] && exit 0

if ps -axo args | grep -E "MacOS/UnrealEditor( |$)|MacOS/UnrealEditor-Cmd|UnrealBuildTool|dotnet.*Build" | grep -v -E "grep|UnrealEditorServices" >/dev/null; then
  echo "Refusing: an Unreal editor, UnrealBuildTool or dotnet build process is running."; exit 2
fi
FREE_GIB="$(df -g "$PROJ_DIR" | awk 'NR==2 {print $4}')"
if [ "$FREE_GIB" -lt 10 ]; then echo "Warning: only $FREE_GIB GiB free; delete old Saved/Packaged, StagedBuilds and logs (Jake 2026-11-28: no disk minimum, just build)."; fi
WAL="$PROJ_DIR/cesium-request-cache.sqlite-wal"
if [ -f "$WAL" ] && [ "$(stat -f %z "$WAL")" -gt 2000000000 ]; then echo "Refusing: $WAL is over 2 GB."; exit 2; fi
[ -f "$PROJ_DIR/Binaries/Mac/libUnrealEditor-GroundTruth.dylib" ] || { echo "Refusing: module binary missing; build GroundTruthEditor first."; exit 2; }

"$EDITOR" "${ARGS[@]}" > /dev/null 2>&1 || true
echo "log: $LOG"
grep -E "GT-AIRCRAFT|GTAVIS" "$LOG" | grep -v -E "imported objects" | cut -c1-300 | tail -n 40 || true
if [ "$MODE" = "import" ]; then grep -q "RESULT OK" "$LOG"; else grep -q "GTAVIS RESULT OK" "$LOG"; fi
