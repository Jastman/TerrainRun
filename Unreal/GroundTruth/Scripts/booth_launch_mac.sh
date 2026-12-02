#!/usr/bin/env bash
# Ground Truth (TERRAIN RUN): launch the PACKAGED Mac app for the booth.
#
#   Scripts/booth_launch_mac.sh [path/to/GroundTruth.app]        # default: Saved/Packaged/GroundTruth-Mac/GroundTruth.app
#
# The packaged app does not carry the Cesium ion token (it is never written into a build). This script reads it into the environment of the app
# process only, from CESIUM_ION_TOKEN or ~/.config/groundtruth/cesium_ion_token (finale splat: GT_SPLAT_ION_TOKEN or
# ~/.config/groundtruth/cesium_ion_splat_token). Neither is ever printed, logged or written anywhere.
# Run the binary directly: an app started with `open` does not inherit this shell's environment.
# Esc quits (staff exit; see Flow/GTInputLayer.h). Extra environment: BOOTH_RES=WxH (default 1920x1080), BOOTH_FULLSCREEN=1 for fullscreen.
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
APP="${1:-$HERE/../Saved/Packaged/GroundTruth-Mac/GroundTruth.app}"
BIN="$(ls "$APP"/Contents/MacOS/GroundTruth* 2>/dev/null | head -1 || true)"
if [ -z "$BIN" ] || [ ! -x "$BIN" ]; then echo "Refusing: no GroundTruth binary in $APP/Contents/MacOS"; exit 2; fi

# The Recap QR (terrainrun.netlify.app/f/<code>) only finds a flight that Tools/followup/booth_followup.py uploaded: start it in the
# background (one copy only; it keeps running after the game quits so queued uploads still land). BOOTH_FOLLOWUP=0 skips it.
# It reads the booth key from ~/.config/groundtruth/booth_key itself; started before the ion token is read, and without it in its environment.
if [ "${BOOTH_FOLLOWUP:-1}" != "0" ]; then
  FOLLOWUP_LOG="$HOME/Library/Logs/TerrainRun/booth_followup.log"
  mkdir -p "$(dirname "$FOLLOWUP_LOG")"
  if pgrep -f 'followup/booth_followup.py' >/dev/null 2>&1; then
    echo "Follow-up uploader already running (log: $FOLLOWUP_LOG)"
  elif [ ! -s "$HOME/.config/groundtruth/booth_key" ] && [ -z "${BOOTH_KEY:-}" ]; then
    echo "WARNING: no booth key (~/.config/groundtruth/booth_key): flights will NOT upload and the Recap QR will not find them."
  else
    nohup env -u CESIUM_ION_TOKEN python3 -u "$HERE/../Tools/followup/booth_followup.py" >> "$FOLLOWUP_LOG" 2>&1 < /dev/null &
    disown || true
    echo "Follow-up uploader started (log: $FOLLOWUP_LOG)"
  fi
fi

if [ -z "${CESIUM_ION_TOKEN:-}" ]; then
  TOKEN_FILE="$HOME/.config/groundtruth/cesium_ion_token"
  if [ -r "$TOKEN_FILE" ]; then CESIUM_ION_TOKEN="$(tr -d '[:space:]' < "$TOKEN_FILE")"; export CESIUM_ION_TOKEN; fi
fi
if [ -z "${CESIUM_ION_TOKEN:-}" ]; then echo "Warning: no Cesium ion token found; terrain will not stream."; fi
# The finale splat target streams from a second token (GT_SPLAT_ION_TOKEN). The game's own fallback reads $HOME/.config/..., but the packaged
# app runs sandboxed with HOME in its container, so the file is never found there (2026-11-28: every packaged finale showed the placeholder
# boxes). Read it here, like the terrain token: into the app's environment only, never printed, logged or written.
if [ -z "${GT_SPLAT_ION_TOKEN:-}" ]; then
  SPLAT_TOKEN_FILE="$HOME/.config/groundtruth/cesium_ion_splat_token"
  if [ -r "$SPLAT_TOKEN_FILE" ]; then GT_SPLAT_ION_TOKEN="$(tr -d '[:space:]' < "$SPLAT_TOKEN_FILE")"; export GT_SPLAT_ION_TOKEN; fi
fi
if [ -z "${GT_SPLAT_ION_TOKEN:-}" ] && [ "${BOOTH_SPLAT:-1}" != "0" ]; then echo "Warning: no splat ion token found; the finale target shows placeholder boxes."; fi

RES="${BOOTH_RES:-1920x1080}"
MODE="-windowed"; if [ "${BOOTH_FULLSCREEN:-0}" = "1" ]; then MODE="-fullscreen"; fi
shift 2>/dev/null || true  # remaining arguments (QA flags such as -GTFlowAutopilot) go to the game
# 2026-11-19 (Jake: yes): the splat scan target is ON for the booth. BOOTH_SPLAT=0 turns it off (adds -GTNoSplatTarget).
SPLAT_FLAG=""; if [ "${BOOTH_SPLAT:-1}" = "0" ]; then SPLAT_FLAG="-GTNoSplatTarget"; fi
exec "$BIN" $MODE "-ResX=${RES%x*}" "-ResY=${RES#*x}" -NoVSync $SPLAT_FLAG "$@"
