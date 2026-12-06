# Next steps

## Exact CPU pinning, hardware counters and Linux tail latency

The Linux affinity API was verified inside Colima. Use a bare-metal Linux host whose CPU topology and allowed CPU mask you can inspect. Substitute two allowed physical cores in the same socket for `2` and `4`.

```sh
lscpu -e=CPU,CORE,SOCKET,NODE,ONLINE
taskset -pc $$
./scripts/test.sh build/linux -DOB_BENCHMARKS=ON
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
./scripts/test.sh build/release
capture=$(./scripts/download_sample.sh)
for latency in 0 250000 1000000; do
  build/release/itch_replay "$capture" --require-day --ticker AAPL --latency-ns "$latency" \
    --fee 0.003 > "data/aapl-$latency.csv" 2> "data/aapl-$latency.log"
done
```

Try cost and latency sensitivity across sessions before tuning the strategy. A multi-venue execution model, hidden queue effects, trade busts, and an explicit liquidation model would each change the interpretation of the PnL.

## Hosted CI

The workflow passed actionlint and the test runner passed on macOS and in Ubuntu 24.04 on this machine. Run it on hosted runners from an authorized checkout with GitHub Actions enabled. The following commands run the release job's tests and benchmark smoke checks locally.

```sh
./scripts/test.sh build/release -DOB_BENCHMARKS=ON
build/release/ob_benchmark --benchmark_min_time=0.01s
```

From an authorized checkout with the branch already on GitHub, use `gh workflow run ci.yml --ref BRANCH` and `gh run watch RUN_ID`, substituting the branch and run ID.

## Live transport

A live transport adapter would supply exchange sequence numbers and session identity to `SequenceGate`, recover gaps before mutating the book, and track resets. The integration suite currently covers the local BinaryFILE entry points. CME MDP 3.0 is an optional adapter. To run the local sequence and shutdown contract before connecting a transport, use `./scripts/test.sh && ctest --test-dir build/test -R 'Sequence|threaded_shutdown' --output-on-failure`. A live integration needs an authorized feed or recorded packet capture with session and recovery data.
