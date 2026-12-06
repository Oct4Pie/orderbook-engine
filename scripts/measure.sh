#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
build_dir=${1:-build/release}
if [[ $# -gt 0 ]]; then shift; fi
mkdir -p data
"$build_dir/ob_benchmark" --benchmark_repetitions=5 --benchmark_min_time=0.25s \
  --benchmark_out=data/throughput.json --benchmark_out_format=json
"$build_dir/ob_latency" "$@" > data/latency.csv 2> data/queue.log
cat data/latency.csv data/queue.log
