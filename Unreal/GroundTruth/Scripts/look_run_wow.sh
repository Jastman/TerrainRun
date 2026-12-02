#!/usr/bin/env bash
# Ground Truth WS7 (gt-look): run the WOW REVIEW (Docs/GroundTruth/LOOK.md section 8).
#
#   Scripts/look_run_wow.sh                                  # new UTC-stamped folder, both variants, all sites
#   GT_WOW_OUT=<existing folder> Scripts/look_run_wow.sh     # resume: finished views (PNG + JSON) are skipped
#   GT_WOW_VARIANTS="cwt" GT_WOW_SITES="milford,bigsur" Scripts/look_run_wow.sh
#   GT_WOW_DRY=1 Scripts/look_run_wow.sh                     # print the commands only
#
# One standalone game per variant (it quits itself when done; an in-game watchdog thread forces the exit after
# GT_WOW_MAX_MIN minutes); up to 3 attempts per variant while views remain. Then Scripts/look_wow_compose.py builds the
# contact sheets and index.html in the same folder. The ion token is read into this process environment only, never printed.
set -uo pipefail

PROJ_DIR="/Users/jake.steinerman/Developer/projects/IITSEC-DroneProtectFOB-Unreal/Unreal/GroundTruth"
PROJ="$PROJ_DIR/GroundTruth.uproject"
UE="/Users/Shared/Epic Games/UE_5.8"
EDITOR="$UE/Engine/Binaries/Mac/UnrealEditor.app/Contents/MacOS/UnrealEditor"
TOKEN_FILE="/Users/jake.steinerman/.config/groundtruth/cesium_ion_token"
MAP_NAME="${GT_WOW_MAP:-GT_WowReview}"
MAP_URL="/Game/GroundTruth/Maps/$MAP_NAME?game=/Script/Engine.GameModeBase"
VIEWS="${GT_WOW_VIEWS:-$PROJ_DIR/Content/GroundTruth/Look/wow_views.json}"
OUT="${GT_WOW_OUT:-$PROJ_DIR/Saved/GroundTruth/WowReview/$(date -u +%Y%m%d-%H%M%S)}"
VARIANTS="${GT_WOW_VARIANTS:-cwt google}"
SSE="${GT_WOW_SSE:-4}"
MAX_MIN="${GT_WOW_MAX_MIN:-150}"

echo "== Ground Truth wow review =="
echo "out=$OUT variants=$VARIANTS sse=$SSE sites=${GT_WOW_SITES:-all}"
df -h "$PROJ_DIR" | tail -1
if pgrep -f "MacOS/UnrealEditor( |$)|MacOS/UnrealEditor-Cmd|UnrealBuildTool|dotnet.*Build" >/dev/null 2>&1; then
  echo "Refusing: an UnrealEditor, UnrealBuildTool or dotnet build process is running."; exit 2
fi
[ -f "$PROJ_DIR/Content/GroundTruth/Maps/$MAP_NAME.umap" ] || { echo "Refusing: map $MAP_NAME missing (run Scripts/look_make_wow_map.py)"; exit 2; }
[ -f "$VIEWS" ] || { echo "Refusing: $VIEWS missing (run Scripts/look_wow_views.py)"; exit 2; }
mkdir -p "$OUT" "$PROJ_DIR/Saved/Logs"
cp -n "$VIEWS" "$OUT/wow_views.json" 2>/dev/null || true

if [ "${GT_WOW_DRY:-0}" != "1" ] && [ -z "${CESIUM_ION_TOKEN:-}" ]; then
  if [ -r "$TOKEN_FILE" ]; then
    CESIUM_ION_TOKEN="$(tr -d '\r\n' < "$TOKEN_FILE")"; export CESIUM_ION_TOKEN
    echo "token: read into this process environment (value not shown)"
  else
    echo "token: not available; ion streaming will fail"
  fi
fi

expected() {  # views expected for this variant (respecting GT_WOW_SITES)
  python3 -B -c "
import json,sys; d=json.load(open('$OUT/wow_views.json')); f=set(s for s in '${GT_WOW_SITES:-}'.split(',') if s)
print(sum(len(s['views']) for s in d['sites'] if not f or s['id'] in f))"
}
done_count() { find "$OUT" -name "$1"'_*.json' | wc -l | tr -d ' '; }

# Disk and Cesium request-cache guard (orchestrator rule, 2026-11-09: a run's cesium-request-cache.sqlite-wal grew to
# 10.9 GB). Every launch uses -FOBDisableRequestCache (the patched plugin then keeps no request cache for that process);
# the guard still refuses to launch, and while a game runs it writes <out>/STOP (the director quits within about 1 s),
# when free space is under GT_WOW_MIN_FREE_GIB (22) or the WAL is over GT_WOW_MAX_WAL_GB (2). No cache file is deleted.
MIN_FREE_GIB="${GT_WOW_MIN_FREE_GIB:-5}"  # was 22; Jake 2026-11-28 "just build", this only stops a run about to fill the disk
MAX_WAL_BYTES=$(( ${GT_WOW_MAX_WAL_GB:-2} * 1024 * 1024 * 1024 ))
WAL="$PROJ_DIR/cesium-request-cache.sqlite-wal"
guard_reason() {
  local free_kb wal
  free_kb="$(df -k "$PROJ_DIR" | tail -1 | awk '{print $4}')"
  if [ "$free_kb" -lt $(( MIN_FREE_GIB * 1024 * 1024 )) ]; then echo "free space $(( free_kb / 1024 / 1024 )) GiB < $MIN_FREE_GIB GiB"; return; fi
  wal=0; [ -f "$WAL" ] && wal="$(stat -f %z "$WAL")"
  if [ "$wal" -gt "$MAX_WAL_BYTES" ]; then echo "cesium-request-cache.sqlite-wal $(( wal / 1024 / 1024 )) MB > ${GT_WOW_MAX_WAL_GB:-2} GB"; return; fi
}

for V in $VARIANTS; do
  for ATTEMPT in 1 2 3; do
    EXP="$(expected)"; DONE="$(done_count "$V")"
    echo "-- $V attempt $ATTEMPT: $DONE of $EXP views done"
    [ "$DONE" -ge "$EXP" ] && break
    R="$(guard_reason)"; if [ -n "$R" ]; then echo "GUARD: not launching: $R"; exit 3; fi
    if pgrep -f "MacOS/UnrealEditor( |$)|UnrealBuildTool" >/dev/null 2>&1; then echo "GUARD: another Unreal process is running; not launching"; exit 2; fi
    [ -f "$OUT/STOP" ] && { echo "GUARD: $OUT/STOP exists (left by a guard stop); remove it by hand after checking disk"; exit 3; }
    STAMP="$(date -u +%Y%m%d-%H%M%S)"
    LOG="$PROJ_DIR/Saved/Logs/GTWow-$V-$STAMP.log"
    ARGS=("$PROJ" "$MAP_URL" -game -windowed -ResX=1920 -ResY=1080 -ForceRes -log "-abslog=$LOG" -NoVSync -FOBDisableRequestCache -GTWowReview
          "-GTWowVariant=$V" "-GTWowViews=$OUT/wow_views.json" "-GTWowOut=$OUT" "-GTWowSSE=$SSE" "-GTWowTimeout=${GT_WOW_TIMEOUT:-60}" "-GTWowMaxMinutes=$MAX_MIN")
    [ -n "${GT_WOW_SITES:-}" ] && ARGS+=("-GTWowSites=$GT_WOW_SITES")
    [ -n "${GT_WOW_EXTRA:-}" ] && ARGS+=(${GT_WOW_EXTRA})   # e.g. "-GTWowNoFog -GTWowStars -GTWowEV=13" (globe spike flags)
    echo "\"$EDITOR\" ${ARGS[*]}"
    [ "${GT_WOW_DRY:-0}" = "1" ] && break
    "$EDITOR" "${ARGS[@]}" &
    GPID=$!
    while ps -p "$GPID" >/dev/null 2>&1; do
      R="$(guard_reason)"
      if [ -n "$R" ] && [ ! -f "$OUT/STOP" ]; then echo "GUARD: $R; asking the game to quit (STOP file)"; echo "$R" > "$OUT/STOP"; fi
      sleep 10
    done
    wait "$GPID"; echo "exit code: $?  log: $LOG"
    [ -f "$OUT/STOP" ] && { echo "GUARD stop: $(cat "$OUT/STOP")"; break 2; }
    grep -E "GTWOW (RESULT|FAIL|load failure|warning|failure seen|watchdog)" "$LOG" | grep -viE "token|Authorization" | tail -n 40 || true
  done
done
[ "${GT_WOW_DRY:-0}" = "1" ] && exit 0
python3 -B "$PROJ_DIR/Scripts/look_wow_compose.py" "$OUT" || echo "compose failed"
du -sh "$OUT"
echo "WOW OUT $OUT"
