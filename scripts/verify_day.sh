#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
build_dir=${1:-build/release}
capture=${2:-$(./scripts/download_sample.sh)}
mkdir -p data
./scripts/test.sh "$build_dir"
"$build_dir/itch_replay" "$capture" --require-day --ticker AAPL > data/day-tree.csv
python3 scripts/reference.py "$capture" --require-day > data/day-reference.csv
diff -u data/day-reference.csv data/day-tree.csv
"$build_dir/itch_replay" "$capture" --require-day --ticker AAPL --array \
  --flat-depth 8192 --threaded > data/day-array.csv
diff -u data/day-reference.csv data/day-array.csv
printf 'Both books matched Python at %s checkpoints, including final state.\n' \
  "$(wc -l < data/day-reference.csv | tr -d ' ')"
