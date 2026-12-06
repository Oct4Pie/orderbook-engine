#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
build_dir=${1:-build/demo}
cmake -S . -B "$build_dir" -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DBUILD_TESTING=OFF -DOB_BENCHMARKS=OFF >&2
cmake --build "$build_dir" --parallel >&2
mkdir -p data
python3 scripts/generate.py data/demo.itch
python3 scripts/reference.py data/demo.itch --require-day --checkpoint 5000 > data/demo-reference.csv
"$build_dir/itch_replay" data/demo.itch --threaded --require-day --checkpoint 5000 --ticker TEST1 \
  > data/demo-engine.csv
diff -u data/demo-reference.csv data/demo-engine.csv
printf '\nSynthetic replay matched Python at %s checkpoints.\n' \
  "$(wc -l < data/demo-reference.csv | tr -d ' ')"
printf 'event,frame,orders,price_levels,digest\n'
awk -F, '$1 == "Q" || $1 == "F"' data/demo-engine.csv
printf '\nMatching log (prices are fixed-point x10^4)\n'
printf '%s\n' 'trade,maker,taker,price,quantity' 'order,id,outcome,filled,remaining' \
  'cancel,id,status' 'final,orders,price_levels,digest' ''
"$build_dir/match_log" examples/orders.log.txt
