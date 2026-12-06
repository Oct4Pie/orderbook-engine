#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
build_dir=${1:-build/release}
cmake -S . -B "$build_dir" -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build "$build_dir" --parallel
ctest --test-dir "$build_dir" --output-on-failure
mkdir -p data
python3 scripts/generate.py data/demo.itch
python3 scripts/reference.py data/demo.itch --require-day --checkpoint 5000 > data/demo-reference.csv
"$build_dir/itch_replay" data/demo.itch --threaded --require-day --checkpoint 5000 --ticker TEST1 \
  > data/demo-engine.csv
diff -u data/demo-reference.csv data/demo-engine.csv
printf 'Synthetic snapshots match. Matching-log output follows.\n'
"$build_dir/match_log" examples/orders.log.txt
