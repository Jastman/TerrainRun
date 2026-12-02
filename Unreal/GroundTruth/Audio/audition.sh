#!/bin/bash
# Play every prepared Ground Truth sound effect once, in order, with its name printed first.
# Usage: Audio/audition.sh            (all)      Audio/audition.sh gate_pass ui_move   (only these)
cd "$(dirname "$0")/elevenlabs_wav" || exit 1
list=("$@"); [ ${#list[@]} -eq 0 ] && list=(ui_move ui_confirm ui_back ui_error autolaunch_tick gate_pass gate_bullseye radar_beep lock_acquired break_lock relay_reached debrief_tick boost_cue slow_cue acquire_start acquire_input_ok acquire_fail acquire_success scan_wave data_tag_pop)
for n in "${list[@]}"; do
  echo "== $n"; afplay "$n.wav"; sleep 0.6
done
