# Measured results

Measured locally on December 5, 2026, on an Apple M5 Max with 18 CPU cores, 128 GiB of RAM and 128-byte cache lines, running macOS 27.0.1 on arm64. The release binary used Apple Clang 21 and CMake Release optimization.

## Full Nasdaq capture

NASDAQ TotalView-ITCH from December 30, 2019, compressed size **3,524,013,057 bytes**, SHA-256 **ef03df46a27e6bda4dead017f84c2e3979df7211f02c7868b51d53fceb99c689**. The sample came from the [Nasdaq public archive](https://emi.nasdaq.com/ITCH/Nasdaq%20ITCH/).

The inline AVL book, threaded array book, and independent Python model matched at all **17 checkpoints** over **268,744,780 frames**. That includes the open, periodic intraday checkpoints, and the final state. Peak live state was **1,924,078 orders** and **784,060 price levels**. The matching empty final book is a weaker check than the intraday comparisons below.

| Checkpoint | Frame | Orders | Levels | Identical digest |
|---|---:|---:|---:|---|
| Market hours start | 6,696,722 | 414,433 | 255,862 | `8d356165d2ec2f94` |
| Periodic | 100,000,000 | 1,759,999 | 746,526 | `3713ba600fd48c2b` |
| Market hours end | 265,920,782 | 1,758,807 | 724,322 | `98d0484c13efcda8` |
| Final | 268,744,780 | 0 | 0 | `cbf29ce484222325` |

The replay comparison uses gzip input and writes checkpoints for both layouts. Inline AVL and threaded array use different execution topologies, so the timed in-memory benchmark below is the controlled layout comparison.

## Parser, book and queue

Google Benchmark reports the median throughput of five CPU-time repetitions. The in-memory mix cycles through `A E X U D F D` against one symbol and uses randomized price changes across the resting levels. Parser-only throughput on this mix was **187.40 million frames/s**. Grouping the same frames by type yielded **188.05 million frames/s** in the dispatch control. Shuffling them yielded **94.35 million frames/s**. This is consistent with a dispatch predictability cost. The grouped and shuffled runs also change instruction locality.

Single-message latency measured 700,000 warmed operations per row. It includes the two clock reads and excludes gzip, I/O, snapshots, and handoff. Nearest-rank p50/p99/p99.9 for a back-to-back clock pair were **0/42/42 ns**. That quantization limits how finely you can compare fast medians.

| Resting price levels | Layout | Million frames/s | p50 ns | p99 ns | p99.9 ns |
|---:|---|---:|---:|---:|---:|
| 32 | Array | 28.77 | 42 | 166 | 167 |
| 32 | AVL | 32.89 | 42 | 125 | 209 |
| 512 | Array | 14.36 | 42 | 209 | 292 |
| 512 | AVL | 18.41 | 42 | 208 | 250 |
| 4,096 | Array | 6.69 | 83 | 583 | 750 |
| 4,096 | AVL | 12.19 | 42 | 292 | 417 |

At 4,096 levels the AVL processed about 1.8× as many frames per second and cut p99 from 583 ns to 292 ns. In separate Instruments Time Profiler captures of that workload, `_platform_memmove` was the leaf in **1,009 of 1,782** timed array stacks, while AVL balancing was the leaf in **902 of 2,026** tree stacks. These are sampled stacks under each benchmark function. Hardware branch-miss and cache-miss counts are still open.

The queue hop timed delivery of a normalized event from immediately before enqueue to immediately after dequeue. An acknowledgement kept the queue at one message in flight. Each row used 250,000 samples after warm-up, without affinity hints.

| Ring cursor layout | p50 ns | p99 ns | p99.9 ns |
|---|---:|---:|---:|
| Padded, separate lines | 208 | 500 | 584 |
| Packed, same line | 417 | 542 | 625 |

The padded cursor had a lower median in this run. The M5 Max figures include scheduling and clock costs. Linux affinity succeeded inside Colima, while dedicated-core topology remains a bare-metal experiment.

## AAPL imbalance backtest

The strategy used a 60% imbalance threshold, 250 µs entry and cancel latency, 100-share orders, a 500-share inventory limit, and $0.003 per filled share. These are simulation inputs. Measured outputs from the December 30 capture follow.

| Measure | Result |
|---|---:|
| Accepted shadow quotes | 84,173 |
| Fill events | 1,063 |
| Shares filled | 66,520 |
| Final inventory | −66 shares |
| Last continuous-session midpoint | $291.68 |
| Gross marked PnL | −$554.38 |
| Fees | $199.56 |
| Net marked PnL | **−$753.94** |

The strategy lost money before fees. The result marks the remaining short position at midpoint and reflects one historical day and one set of assumptions.

## Local verification

CTest counts each parameterized layout separately. The Linux run used Ubuntu 24.04 arm64 and GCC 13 in the local Colima VM.

| Suite | First pass | Second pass | Third pass |
|---|---:|---:|---:|
| C++ unit, model, and allocation tests | 14 | 26 | 29 |
| CLI and script integration entries | 1 | 6 | 9 |
| Default runner total | **15** | **32** | **38** |
| Benchmark-enabled runner total | | | **40 macOS / 39 Ubuntu** |

- The macOS Release, ASan/UBSan and ThreadSanitizer runs each passed **38** tests. Release with benchmarks enabled passed **40** on macOS and **39** on Ubuntu. macOS additionally tests an injected failure on the second worker launch. The fresh-clone demo and suite passed from a temporary clone with no custom environment variables.
- LLVM reported **95.80% line** and **88.33% branch** coverage for mapped project C++ in `src/` and `include/ob/`. The merged report warned about **10** functions with mismatched records across binaries.
- The counting allocator recorded **zero** calls to global `operator new` in the warmed parser, ring, book and matching loops for each layout.
- Homebrew Clang 23.1.7 libFuzzer with ASan and UBSan completed **1,000,000** executions with seed 7331 and a 2,048-byte size limit, without a crash.
- Ruff, mypy, ShellCheck and actionlint passed locally.

Run `./scripts/verify_day.sh` to compare the full day. For benchmarks, run `./scripts/test.sh build/release -DOB_BENCHMARKS=ON` and `./scripts/measure.sh`. [Fuzzer reproduction](REVIEW_GUIDE.md#run-the-parser-fuzzer)

Capture both deep price-index profiles with Instruments from the same release build.

```sh
for layout in array tree; do
  xcrun xctrace record --template 'Time Profiler' --time-limit 6s \
    --output "$PWD/data/profile-$layout.trace" --launch -- "$PWD/build/release/ob_benchmark" \
    "--benchmark_filter=parse_apply<Layout::$layout>/4096$" --benchmark_min_time=6s
  xcrun xctrace export --input "data/profile-$layout.trace" \
    --xpath '/trace-toc/run[@number="1"]/data/table[@schema="time-profile"]' \
    --output "data/profile-$layout.xml"
done
```
