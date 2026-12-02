#!/usr/bin/env bash
# Ground Truth WS4 (gt-world): launch the flow game (GTGreyboxGameMode) on a mission map in a STANDALONE game session (-game), 1920x1080 windowed.
#
# Usage (the orchestrator runs this; sessions do not):
#   world_run_flow.sh [mission_id | map_name] [extra Unreal args...]
#   world_run_flow.sh                          # real_petrel_snake: PETREL on the Snake River, Hells Canyon (map GT_Petrel_Snake)
#   world_run_flow.sh real_lantern_zion        # LANTERN in the Zion slot canyon (map GT_Lantern_Zion)
#   world_run_flow.sh real_petrel_milford_r2   # a superseded (hidden) mission still runs by its exact id; so does a map name:
#   world_run_flow.sh GT_Petrel_Milford_R2     #   GT_Petrel_Milford, GT_Petrel (synthetic), GT_Lantern, GT_Halcyon, GT_Petrel_Snake, GT_Lantern_Zion
#   world_run_flow.sh real_lantern_zion -GTForceOffline
# The mission id and the map come from Config/missions.json (a mission id or its map name selects the pair). The script also passes -GTFinished=<aircraft>
# so the flow offers exactly that aircraft (the Choose screen is skipped) and -GTMission=<id> to pin the mission.
# Environment:
#   GT_FLOW_MISSION  mission id to pin with the gt.Mission console variable (default: the mission that belongs to the map or id given; empty string = do
#                    not pin). Without a pin the greybox picks the first visible REAL mission for the aircraft.
#   GT_FLOW_AUTO=1   unattended run with screenshots: adds -GTFlowShots -GTFlowAutopilot -GTFlowQuit (the editor quits by itself when the first session
#                    returns to the Wall) and, for a mission with a lock block, -GTAutopilotHug = its start height and -GTAutopilotSpeed=1.0
#                    (the scripted pilot that wins it hidden; Test_RealMissions.cpp, WORLD.md section 15). Pictures: Saved/GroundTruth/FlowShots/<stamp>/.
#   GT_FLOW_VISITS=N with GT_FLOW_AUTO: N autopilot visits (-GTFlowVisits), each taking the next finished aircraft in turn (LANTERN, PETREL, HALCYON); quits after the last
#   GT_FLOW_SPEED=x  with GT_FLOW_AUTO: autopilot speed as a fraction of cruise (default 1.0)
#   GT_FLOW_HUG      with GT_FLOW_AUTO: the autopilot's height above ground in metres instead of the mission's start height
#   GT_FLOW_BOTH=1   offer ALL THREE finished aircraft (-GTFinished=LANTERN,PETREL,HALCYON) and do not pin a mission, so the Choose screen appears (and is photographed by
#                    GT_FLOW_AUTO). The autopilot takes the default aircraft, PETREL, so run it on the PETREL map (GT_Petrel_Snake). Added 2026-11-09 (gt-ui).
#   GT_FLOW_EXEC     extra console commands, for example "gt.Flow.WallAutoSeconds 5" (appended to -ExecCmds, comma separated)
#   GT_FLOW_RES      resolution WxH (default 1920x1080)
#   GT_FLOW_DRY=1    print the command (token never printed) and exit
#   GT_FLOW_SKIP_BUILD_CHECK=1  do not refuse when the module binary is older than the C++ sources
#
# The map must exist (Scripts/world_build_map.py --mission real_petrel_milford_r2, see Docs/GroundTruth/WORLD.md section 13) and the editor target
# must be built (BUILD.md section 6). The Cesium ion token comes from CESIUM_ION_TOKEN, or (if unset) from Jake's file outside the repo, read into
# the environment of this process only. It is never printed, logged or written anywhere.
set -euo pipefail

PROJ_DIR="/Users/jake.steinerman/Developer/projects/IITSEC-DroneProtectFOB-Unreal/Unreal/GroundTruth"
PROJ="$PROJ_DIR/GroundTruth.uproject"
UE="/Users/Shared/Epic Games/UE_5.8"
EDITOR="$UE/Engine/Binaries/Mac/UnrealEditor.app/Contents/MacOS/UnrealEditor"
TOKEN_FILE="/Users/jake.steinerman/.config/groundtruth/cesium_ion_token"
MODULE_DYLIB="$PROJ_DIR/Binaries/Mac/libUnrealEditor-GroundTruth.dylib"

FIRST_ARG="${1:-real_petrel_snake}"
shift $(( $# >= 1 ? 1 : $# )) || true
RES="${GT_FLOW_RES:-1920x1080}"
RESX="${RES%x*}"
RESY="${RES#*x}"
# Resolve the argument (a mission id or a map name) against Config/missions.json: "mission_id AIRCRAFT map_name lock_start_agl_or_dash".
LOOKUP="$(python3 -B - "$PROJ_DIR/Config/missions.json" "$FIRST_ARG" <<'PY'
import json, sys
doc = json.load(open(sys.argv[1]))
for m in doc["missions"]:
    if m["mission_id"] == sys.argv[2] or m["map"].rsplit("/", 1)[-1] == sys.argv[2]:
        print(m["mission_id"], m["aircraft_id"], m["map"].rsplit("/", 1)[-1], m["start"]["agl_m"] if "lock" in m else "-")
        break
PY
)"
if [ -z "$LOOKUP" ]; then
  echo "Refusing: '$FIRST_ARG' is neither a mission_id nor a map name in Config/missions.json."
  exit 2
fi
read -r LOOKUP_MISSION AIRCRAFT MAP_NAME LOCK_AGL <<<"$LOOKUP"
if [ -z "${GT_FLOW_MISSION+x}" ]; then
  MISSION="$LOOKUP_MISSION"        # pinned: otherwise the greybox would prefer the REAL mission of the aircraft, also on a synthetic map
else
  MISSION="$GT_FLOW_MISSION"
fi
STAMP="$(date -u +%Y%m%d-%H%M%S)"
LOG="$PROJ_DIR/Saved/Logs/GTFlow-$STAMP.log"
MAP_FILE="$PROJ_DIR/Content/GroundTruth/Maps/$MAP_NAME.umap"
MAP_URL="/Game/GroundTruth/Maps/$MAP_NAME?game=/Script/GroundTruth.GTGreyboxGameMode"

echo "== Ground Truth flow game =="
echo "map=$MAP_NAME mission=${MISSION:-(auto)} aircraft=$AIRCRAFT res=${RESX}x${RESY}"
df -h "$PROJ_DIR" | tail -1

if pgrep -f "MacOS/UnrealEditor( |$)|MacOS/UnrealEditor-Cmd|UnrealBuildTool|dotnet.*Build" >/dev/null 2>&1; then
  echo "Refusing: an UnrealEditor, UnrealBuildTool or dotnet build process is running (Copilot or another session)."
  pgrep -fl "MacOS/UnrealEditor( |$)|MacOS/UnrealEditor-Cmd|UnrealBuildTool|dotnet.*Build" | sed -E 's/(-[A-Za-z]*[Tt]oken[^ ]*)/<redacted>/g' || true
  exit 2
fi

if [ ! -f "$MAP_FILE" ]; then
  echo "Refusing: the map does not exist: $MAP_FILE"
  echo "Build it first: python3 -B Scripts/world_build_map.py --mission $LOOKUP_MISSION --plan, then the editor run in Docs/GroundTruth/WORLD.md section 15."
  exit 2
fi

if [ "${GT_FLOW_SKIP_BUILD_CHECK:-0}" != "1" ]; then
  if [ ! -f "$MODULE_DYLIB" ]; then
    echo "Refusing: $MODULE_DYLIB is missing; build the GroundTruthEditor target first (BUILD.md section 6)."
    exit 2
  fi
  NEWEST="$(find "$PROJ_DIR/Source/GroundTruth" \( -name '*.cpp' -o -name '*.h' -o -name '*.cs' \) -print0 | xargs -0 ls -t | head -1 || true)"
  if [ "$NEWEST" -nt "$MODULE_DYLIB" ]; then
    echo "Refusing: $NEWEST is newer than the module binary. Build the GroundTruthEditor target first (BUILD.md section 6)."
    exit 2
  fi
fi

# missions.json must validate before the game reads it (hashes skipped for speed; the game does not check them).
python3 -B "$PROJ_DIR/Scripts/world_missions_schema.py" --no-hash | head -3
if ! python3 -B "$PROJ_DIR/Scripts/world_missions_schema.py" --no-hash >/dev/null; then
  echo "Refusing: Config/missions.json does not validate."
  exit 2
fi

# The mission pin, the offered aircraft and the autopilot's height and speed are read ONCE at startup, before -ExecCmds run, so they go on the command
# line (-GTMission, -GTFinished, -GTAutopilotHug, -GTAutopilotSpeed; GTGreyboxSettings.cpp). -GTFinished offers exactly this mission's aircraft
# (the flow's default is PETREL only).
EXEC=""
EXTRA_FLAGS=("-GTFinished=$AIRCRAFT")
if [ -n "$MISSION" ]; then EXTRA_FLAGS+=("-GTMission=$MISSION"); fi
# both aircraft, no mission pin: the Choose screen is shown (the value is quoted because an unquoted one stops at the comma)
if [ "${GT_FLOW_BOTH:-0}" = "1" ]; then EXTRA_FLAGS=('-GTFinished="LANTERN,PETREL,HALCYON"'); fi
if [ "${GT_FLOW_AUTO:-0}" = "1" ]; then
  EXTRA_FLAGS+=(-GTFlowShots -GTFlowAutopilot -GTFlowQuit "-GTFlowVisits=${GT_FLOW_VISITS:-1}")
  # HALCYON (tuned on Wadi Rum; NOT re-checked on Lauterbrunnen, 2026-11-28, whose Wengen climb is steep) had a forced ridge exposure of about 5 s at 160 m/s, equal to its lock time: its scripted pilot hugs at 40 m and flies 1.3 x cruise
  # (about the 211 m/s design speed), which clears it with about 4.5 s seen (run 2026-11-17, board row HALCYON 14320). Override with GT_FLOW_HUG / GT_FLOW_SPEED.
  if [ "$AIRCRAFT" = "HALCYON" ]; then : "${GT_FLOW_HUG:=40}"; : "${GT_FLOW_SPEED:=1.3}"; fi
  # LANTERN (multirotor): the route pilot's speed is MaxSpeed (14 m/s) x fraction, but the corridor and gates are designed for 10 m/s
  # (valley_cruise_mps). At 1.0 it hit the wall at 18.6 s, 14.5 m/s (runs 2026-11-28 20:55 and 18:25); 0.7 = 9.8 m/s.
  if [ "$AIRCRAFT" = "LANTERN" ]; then : "${GT_FLOW_SPEED:=0.7}"; fi
  if [ -n "${GT_FLOW_HUG:-}" ]; then LOCK_AGL="$GT_FLOW_HUG"; fi      # a higher value makes the scripted pilot visible to the radar (red track in the Debrief)
  if [ "$LOCK_AGL" != "-" ]; then EXTRA_FLAGS+=("-GTAutopilotHug=$LOCK_AGL" "-GTAutopilotSpeed=${GT_FLOW_SPEED:-1.0}"); fi
fi
if [ -n "${GT_FLOW_EXEC:-}" ]; then EXEC="${EXEC:+$EXEC,}$GT_FLOW_EXEC"; fi

mkdir -p "$PROJ_DIR/Saved/Logs"
ARGS=("$PROJ" "$MAP_URL" -game -windowed "-ResX=$RESX" "-ResY=$RESY" -log "-abslog=$LOG" -NoVSync)
if [ -n "$EXEC" ]; then ARGS+=("-ExecCmds=$EXEC"); fi      # only GT_FLOW_EXEC now
if [ "${#EXTRA_FLAGS[@]}" -gt 0 ]; then ARGS+=("${EXTRA_FLAGS[@]}"); fi      # bash 3.2 (macOS) treats an empty array as unbound under set -u
ARGS+=("$@")

echo "command: \"$EDITOR\" ${ARGS[*]}"
if [ "${GT_FLOW_DRY:-0}" = "1" ]; then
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
grep -E "Greybox:|GTFlow|LogGroundTruth|LogCesium: (Error|Warning)" "$LOG" | grep -viE "token|access_token|Authorization" | tail -n 40 || true
exit $CODE
