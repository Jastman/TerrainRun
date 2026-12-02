#!/bin/bash
# Builds and runs the plain-C++ tests of the UI (WS6): formatting, margin and gauge rules, capability-card filtering, layout and
# easing helpers, the logo downscale and the gallery sample data. No Unreal, no editor. It borrows the test harness and main() of
# Source/GroundTruthTests (read only) and compiles the flight core files that the UI headers link against.
#   run_ui_tests.sh              build and run everything
#   run_ui_tests.sh <filter>     only tests whose name contains <filter>
# Output goes to a temporary directory (set GT_UI_BUILD to choose it), not into the project.
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
SRC="$HERE/../.."
TESTS="$SRC/../GroundTruthTests"
BUILD="${GT_UI_BUILD:-$(mktemp -d "${TMPDIR:-/tmp}/gt_ui_tests.XXXXXX")}"
CXX="${CXX:-$(command -v clang++ || command -v g++)}"
mkdir -p "$BUILD"
FLAGS=(-std=c++20 -O1 -Wall -Wextra -Wshadow -Wundef -Werror -I"$SRC" -I"$TESTS")
echo "compiler: $("$CXX" --version | head -1)"
"$CXX" "${FLAGS[@]}" -x c++ "$HERE/Test_UI.inc" \
  -x c++ "$SRC/UI/GTUILogic.cpp" "$SRC/UI/GTUIGallerySamples.cpp" \
  "$SRC"/Flight/*.cpp "$SRC"/Radar/GTRadar.cpp "$SRC"/Scoring/*.cpp \
  "$TESTS/GTTestMain.cpp" -o "$BUILD/gt_ui_tests"
"$BUILD/gt_ui_tests" "$@"
