#!/usr/bin/env bash
# Ground Truth (TERRAIN RUN): launch the PACKAGED Mac app for the booth.
#
#   Scripts/booth_launch_mac.sh [path/to/GroundTruth.app]        # default: Saved/Packaged/GroundTruth-Mac/GroundTruth.app
#
# The packaged app does not carry the Cesium ion token (it is never written into a build). This script reads it into the environment of the app
# process only, from CESIUM_ION_TOKEN or ~/.config/groundtruth/cesium_ion_token. It is never printed, logged or written anywhere.
# Run the binary directly: an app started with `open` does not inherit this shell's environment.
# Esc quits (staff exit; see Flow/GTInputLayer.h). Extra environment: BOOTH_RES=WxH (default 1920x1080), BOOTH_FULLSCREEN=1 for fullscreen.
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
APP="${1:-$HERE/../Saved/Packaged/GroundTruth-Mac/GroundTruth.app}"
BIN="$(ls "$APP"/Contents/MacOS/GroundTruth* 2>/dev/null | head -1 || true)"
if [ -z "$BIN" ] || [ ! -x "$BIN" ]; then echo "Refusing: no GroundTruth binary in $APP/Contents/MacOS"; exit 2; fi

if [ -z "${CESIUM_ION_TOKEN:-}" ]; then
  TOKEN_FILE="$HOME/.config/groundtruth/cesium_ion_token"
  if [ -r "$TOKEN_FILE" ]; then CESIUM_ION_TOKEN="$(tr -d '[:space:]' < "$TOKEN_FILE")"; export CESIUM_ION_TOKEN; fi
fi
if [ -z "${CESIUM_ION_TOKEN:-}" ]; then echo "Warning: no Cesium ion token found; terrain will not stream."; fi

RES="${BOOTH_RES:-1920x1080}"
MODE="-windowed"; if [ "${BOOTH_FULLSCREEN:-0}" = "1" ]; then MODE="-fullscreen"; fi
shift 2>/dev/null || true  # remaining arguments (QA flags such as -GTFlowAutopilot) go to the game
# 2026-11-19 freeze: the splat scan target is OFF for the booth (authored compound stays); BOOTH_SPLAT=1 turns it back on.
SPLAT_FLAG="-GTNoSplatTarget"; if [ "${BOOTH_SPLAT:-0}" = "1" ]; then SPLAT_FLAG=""; fi
exec "$BIN" $MODE "-ResX=${RES%x*}" "-ResY=${RES#*x}" -NoVSync $SPLAT_FLAG "$@"
