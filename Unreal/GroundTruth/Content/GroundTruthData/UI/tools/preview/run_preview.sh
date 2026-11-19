#!/bin/bash
# Layout preview of every UI gallery frame WITHOUT Unreal: compiles the real screen code (GTUIScreens.cpp, GTUIScreensFlight.cpp,
# GTUILogic.cpp, GTUIGallerySamples.cpp) against a recording mock of the painter and a few Unreal types, then renders the recorded
# draw calls to PNG with Pillow and checks text overlap, size, canvas bounds and the credits strip.
# It is NOT Unreal's renderer: fonts are the engine placeholders drawn by Pillow, blur is not simulated, and kerning is ignored.
#   run_preview.sh [name-filter]     pictures go to $GT_PREVIEW_OUT (default: a new temp folder; the path is printed)
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
SRC="$HERE/../../../../../Source/GroundTruth"
OUT="${GT_PREVIEW_OUT:-$(mktemp -d "${TMPDIR:-/tmp}/gt_ui_preview.XXXXXX")}"
mkdir -p "$OUT/ops" "$OUT/png"
CXX="${CXX:-$(command -v clang++ || command -v g++)}"
"$CXX" -std=c++20 -O1 -Wall -Wextra -Wno-unused-parameter -I"$HERE" -I"$SRC" "$HERE/mock_main.cpp" \
  "$SRC/UI/GTUIScreens.cpp" "$SRC/UI/GTUIScreensFlight.cpp" "$SRC/UI/GTUILogic.cpp" "$SRC/UI/GTUIGallerySamples.cpp" \
  "$SRC"/Flight/*.cpp "$SRC/Radar/GTRadar.cpp" "$SRC"/Scoring/*.cpp -o "$OUT/preview_run"
"$OUT/preview_run" "$OUT/ops"
python3 "$HERE/render_preview.py" "$OUT/ops" "$OUT/png" "${1:-}"
echo "pictures: $OUT/png"
