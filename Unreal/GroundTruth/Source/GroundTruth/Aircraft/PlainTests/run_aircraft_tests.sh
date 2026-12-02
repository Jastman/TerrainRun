#!/bin/bash
# Builds and runs the plain-C++ tests of the aircraft visuals (gt-assets): the aircraft_visuals.json parsing and validation, the
# shipped data file, and the prop-speed rules. No Unreal, no editor. It borrows the harness and main() of Source/GroundTruthTests
# (read only) and compiles the flight core files that GTGreyboxMission.h (the JSON reader) links against.
#   run_aircraft_tests.sh              build and run everything
#   run_aircraft_tests.sh <filter>     only tests whose name contains <filter>
# Output goes to a temporary directory (set GT_AIRCRAFT_BUILD to choose it), not into the project.
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
SRC="$HERE/../.."
TESTS="$SRC/../GroundTruthTests"
BUILD="${GT_AIRCRAFT_BUILD:-$(mktemp -d "${TMPDIR:-/tmp}/gt_aircraft_tests.XXXXXX")}"
CXX="${CXX:-$(command -v clang++ || command -v g++)}"
mkdir -p "$BUILD"
FLAGS=(-std=c++20 -O1 -Wall -Wextra -Wshadow -Wundef -Werror -I"$SRC" -I"$TESTS")
echo "compiler: $("$CXX" --version | head -1)"
"$CXX" "${FLAGS[@]}" -x c++ "$HERE/Test_AircraftVisual.inc" \
  -x c++ "$SRC"/Flight/*.cpp "$SRC"/Radar/GTRadar.cpp "$SRC"/Scoring/*.cpp \
  "$TESTS/GTTestMain.cpp" -o "$BUILD/gt_aircraft_tests"
"$BUILD/gt_aircraft_tests" "$@"
