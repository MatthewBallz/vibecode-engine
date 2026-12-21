#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"
preset=${1:-linux-clang-release}
cmake --preset "$preset"
cmake --build --preset "$preset" --parallel "${JOBS:-3}"
ctest --test-dir "build/$preset" --output-on-failure
