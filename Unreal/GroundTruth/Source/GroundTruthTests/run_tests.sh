#!/bin/bash
# Builds and runs the Ground Truth plain-C++ flight tests. No Unreal, no editor, no third-party code: just a C++20
# compiler (clang++ or g++). Output stays inside Source/GroundTruthTests/_build (a few MB).
#   run_tests.sh              build and run everything
#   run_tests.sh <filter>     only tests whose name contains <filter>
#   CXX=g++ run_tests.sh      pick the compiler;  SAN=1 run_tests.sh   adds address and undefined-behaviour sanitizers
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
SRC="$HERE/../GroundTruth"
BUILD="$HERE/_build"
CXX="${CXX:-$(command -v clang++ || command -v g++)}"
mkdir -p "$BUILD"
FLAGS=(-std=c++20 -O2 -Wall -Wextra -Wshadow -Wundef -Werror -I"$SRC" -I"$HERE")
if [[ "${SAN:-0}" == "1" ]]; then FLAGS+=(-O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer); fi
CORE=("$SRC"/Flight/*.cpp "$SRC"/Radar/*.cpp "$SRC"/Scoring/*.cpp)
TESTS=("$HERE"/*.cpp)
echo "compiler: $("$CXX" --version | head -1)"
"$CXX" "${FLAGS[@]}" "${CORE[@]}" "${TESTS[@]}" -o "$BUILD/gt_tests"
"$BUILD/gt_tests" "$@"
