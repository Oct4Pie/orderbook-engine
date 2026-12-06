# Next steps

## Exact CPU pinning, hardware counters and Linux tail latency

Not yet measured. Use a Linux host whose CPU topology and allowed CPU mask you can inspect. Substitute two allowed physical cores in the same socket for `2` and `4`.

```sh
lscpu -e=CPU,CORE,SOCKET,NODE,ONLINE
taskset -pc $$
cmake -S . -B build/linux -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/linux --parallel
ctest --test-dir build/linux --output-on-failure
./scripts/measure.sh build/linux 2 4
taskset -c 2 perf stat -r 5 -e cycles,instructions,branches,branch-misses,cache-references,cache-misses \
  -- build/linux/ob_benchmark '--benchmark_filter=parse_apply<Layout::array>/4096$' --benchmark_min_time=2s
taskset -c 2 perf stat -r 5 -e cycles,instructions,branches,branch-misses,cache-references,cache-misses \
  -- build/linux/ob_benchmark '--benchmark_filter=parse_apply<Layout::tree>/4096$' --benchmark_min_time=2s
for shuffle in false true; do
  taskset -c 2 perf stat -r 5 -e cycles,instructions,branches,branch-misses \
    -- build/linux/ob_benchmark "--benchmark_filter=parse_dispatch<$shuffle>" --benchmark_min_time=2s
done
```

Repeat the handoff on different topology pairs and record the CPU mask, processor, and whether affinity succeeded. Use kernel performance-counter access already available to your account.

## Additional sessions and strategy sensitivity

Additional sessions and parameter sweeps are not yet measured. Repeat the same code on another Nasdaq date and keep each large capture in `data/` only as long as needed. The following uses the retained December capture and writes independently inspectable logs.

```sh
capture=$(./scripts/download_sample.sh)
for latency in 0 250000 1000000; do
  build/release/itch_replay "$capture" --require-day --ticker AAPL --latency-ns "$latency" \
    --fee 0.003 > "data/aapl-$latency.csv" 2> "data/aapl-$latency.log"
done
```

Try cost and latency sensitivity across sessions before tuning the strategy. A multi-venue execution model, hidden queue effects, trade busts, and an explicit liquidation model would each change the interpretation of the PnL.

## Hosted CI and live transport

The workflow is checked locally. Hosted Linux/macOS runners are not yet measured. From an authorized checkout with Actions enabled, trigger the **CI** workflow via `workflow_dispatch` or run the same commands in [the workflow](../.github/workflows/ci.yml) locally. The release job builds the benchmarks and runs the synthetic checks without retrieving the public day.

A live transport adapter would supply exchange sequence numbers and session identity to `SequenceGate`, recover gaps before mutating the book, and track resets. The integration suite currently covers the local BinaryFILE entry points. CME MDP 3.0 is an optional future adapter.
