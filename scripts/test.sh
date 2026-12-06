#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."

build_dir=${1:-build/test}
if (($#)); then shift; fi

cmake -S . -B "$build_dir" -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DBUILD_TESTING=ON -DOB_BENCHMARKS=OFF "$@"
cmake --build "$build_dir" --parallel
ctest --test-dir "$build_dir" --output-on-failure --no-tests=error
