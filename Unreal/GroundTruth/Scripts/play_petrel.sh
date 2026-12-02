#!/usr/bin/env bash
# Ground Truth: ONE-COMMAND PLAYTEST of a PETREL mission for Jake (2026-11-09, gt-flow2). Development mode, windowed, mouse and keyboard (a gamepad
# works too), ESC quits. Flies the chosen PETREL mission with its optional gates and NO height assist (2026-11-10: Off is the default; crashes are on).
#
#   Scripts/play_petrel.sh                         # vr_petrel_kauai_waimea (Waimea Canyon, Kauai; PLAN v0.8.8), assist Off, crashes on, gates on
#   Scripts/play_petrel.sh vr_petrel_kauai_waimea Guard # the same with the ground guard (or Hug); the guard and the hug are options now, not the default
#   Scripts/play_petrel.sh vr_petrel_napali        # Na Pali, once its box fix lands and it is back in missions.json (PLAN v0.8.8)
#   Scripts/play_petrel.sh real_petrel_snake       # the Snake River variant (hidden mission, loads by id; its gates are a test fixture)
#   Scripts/play_petrel.sh <mission_id> [Guard|Hug|Off]
#
# Environment (all optional):
#   PLAY_AUTO=1       unattended check: the scripted autopilot flies the run, screenshots go to Saved/GroundTruth/FlowShots/<stamp>/, and the
#                     game quits by itself when the session returns to the Wall (no window is left open)
#   PLAY_NO_GATES=1   fly without gates;  PLAY_NO_RINGS=1  gates score but the rings are not drawn
#   PLAY_RES=WxH      window size (default 1600x900)
#   PLAY_INPUT_SCRIPT=<file>  the scripted gamepad pilot (2026-11-10, gt-input): timed pad buttons, keys, stick and trigger values from the file are laid
#                     over the real devices (the visitor's own input path), with named screenshots; the file's quit line ends the game. Example:
#                     PLAY_INPUT_SCRIPT=Scripts/input_gamepad_check.txt Scripts/play_petrel.sh   (format: Flow/GTInputScript.h)
# It warns under 10 GiB free disk, refuses with a Cesium request-cache WAL over 2 GB, and always passes -FOBDisableRequestCache.
# It wraps Scripts/world_run_flow.sh, which refuses to start while another Unreal editor, game or build is running, checks that the module is built
# and that Config/missions.json validates, and reads the Cesium ion token into its own environment only (never printed). Fictional aircraft,
# illustrative radar.
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
MISSION="${1:-vr_petrel_kauai_waimea}"
ASSIST="${2:-Off}"
case "$(echo "$ASSIST" | tr '[:upper:]' '[:lower:]')" in
  guard|hug|off|auto) ;;
  *) echo "Assist must be Guard, Hug, Off or Auto (got '$ASSIST')."; exit 2 ;;
esac
AIRCRAFT="$(python3 -B - "$HERE/../Config/missions.json" "$MISSION" <<'PY'
import json, sys
for m in json.load(open(sys.argv[1]))["missions"]:
    if m["mission_id"] == sys.argv[2]:
        print(m["aircraft_id"]); break
PY
)"
if [ -z "$AIRCRAFT" ]; then echo "No mission '$MISSION' in Config/missions.json."; exit 2; fi
if [ "$AIRCRAFT" != "PETREL" ]; then echo "Note: '$MISSION' is a $AIRCRAFT mission, not PETREL; the controls below are PETREL's."; fi

GATES_TEXT="on"
if [ -n "${PLAY_NO_GATES:-}" ]; then GATES_TEXT="off"; fi
cat <<EOF
== Ground Truth playtest: $MISSION ($AIRCRAFT), assist $ASSIST, gates $GATES_TEXT ==
Wall and screens: A (gamepad), ENTER or SPACE (or a click) starts, launches and continues; sticks never do. ESC quits (development mode).
Flying PETREL (fixed wing: it banks to turn and never hovers):
  Steer (bank)        A / D  or  LEFT / RIGHT           gamepad: left stick left and right
  Climb / descend     W / S  or  UP / DOWN              gamepad: left stick up and down
  Faster (held)       SHIFT or E                         gamepad: right trigger   (cruise 28 m/s; held up to 35, released back to 28)
  Slower (held)       CTRL or Q                          gamepad: left trigger    (held down to 21; never below 17, never a stall)
  Brief screen        X cycles the lens, T shows or hides the radar floor
What to try: stay under the red ceiling (the HUD margin reads HIDDEN +n m), fly the amber rings (gates: optional, they only score; the counter is
top right), sit close under the ceiling or a wall while hidden, and beat par. Hitting the ground or a canyon wall is a CRASH (the run ends; the Debrief
shows CRASHED and A flies again). A red TERRAIN or WALL warning with the seconds to impact shows when you are about 1.5 s from it. The guard is off (Guard
is an option).
Switch the assist: relaunch with  Scripts/play_petrel.sh $MISSION Guard  (or Hug, or Off), or open the console (~) and type
  gt.Flight.Assist Hug     (read when the next run starts; gt.Flight.Gates 0 / gt.Flight.GateRings 0 turn the gates or their rings off;
  gt.Flight.Crash 0 brings back the old bounce, gt.Flight.PullUp 1 a light pull-up before a predicted terrain impact)
EOF

# Disk guard (orchestrator rule, 2026-11-09): refuse when the Cesium request-cache WAL is over 2 GB; never delete a cache
# file. Every launch passes -FOBDisableRequestCache (the patched Cesium plugin then skips the request cache for this process).
FREE_GIB="$(df -g "$HERE/.." | awk 'NR==2 {print $4}')"
WAL="$HERE/../cesium-request-cache.sqlite-wal"
WAL_BYTES=0
if [ -f "$WAL" ]; then WAL_BYTES="$(stat -f %z "$WAL")"; fi
if [ "${FREE_GIB:-0}" -lt 10 ]; then echo "Warning: only ${FREE_GIB} GiB free; delete old Saved/Packaged, StagedBuilds and logs (Jake 2026-11-28: no disk minimum, just build)."; fi
if [ "$WAL_BYTES" -gt 2000000000 ]; then echo "Refusing: cesium-request-cache.sqlite-wal is $((WAL_BYTES / 1000000)) MB (the limit is 2 GB). Do not delete it; ask the orchestrator."; exit 3; fi

EXTRA=("-GTAssist=$ASSIST" -GTNoKiosk -FOBDisableRequestCache)
if [ -n "${PLAY_NO_GATES:-}" ]; then EXTRA+=(-GTNoGates); fi
if [ -n "${PLAY_NO_RINGS:-}" ]; then EXTRA+=(-GTNoGateRings); fi
if [ -n "${PLAY_EXTRA:-}" ]; then read -r -a EXTRA_MORE <<<"$PLAY_EXTRA"; EXTRA+=("${EXTRA_MORE[@]}"); fi   # PLAY_EXTRA="-GTCueShots ...": more Unreal arguments (gt-hud 2026-11-10)
export GT_FLOW_RES="${PLAY_RES:-1600x900}"
if [ "${PLAY_AUTO:-0}" = "1" ]; then export GT_FLOW_AUTO=1; fi
if [ -n "${PLAY_INPUT_SCRIPT:-}" ]; then
  SCRIPT_PATH="$(cd "$(dirname "$PLAY_INPUT_SCRIPT")" && pwd)/$(basename "$PLAY_INPUT_SCRIPT")"
  if [ ! -f "$SCRIPT_PATH" ]; then echo "No input script at $PLAY_INPUT_SCRIPT."; exit 2; fi
  if ! grep -qE '^[^#]*[[:space:]]quit([[:space:]]|$)' "$SCRIPT_PATH"; then echo "Refusing: $PLAY_INPUT_SCRIPT has no quit line (the game must end itself)."; exit 2; fi
  EXTRA+=("-GTInputScript=$SCRIPT_PATH" -GTFlowShots)
fi
exec "$HERE/world_run_flow.sh" "$MISSION" "${EXTRA[@]}"
