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

The inline AVL replay with AAPL strategy, gzip, and checkpoint output took **57.71 s** in the first full run with an expanded pool. The threaded array run with the same strategy and checkpoint settings took **196.67 s**. Both macOS affinity requests in the threaded run failed. These runs used different replay topologies and pool settings. The isolated comparison below times the two books with identical input and no worker hop.

## Parser, book and queue

Google Benchmark reports the median throughput of five CPU-time repetitions. The in-memory mix cycles through `A E X U D F D` against one symbol and uses randomized price changes across the resting levels. Parser-only throughput on this mix was **253.48 million frames/s**. Grouping the same frames by type yielded **195.33 million frames/s** in the dispatch control. Shuffling them yielded **93.33 million frames/s**. This is consistent with a dispatch predictability cost. The grouped and shuffled runs also change instruction locality.

Single-message latency measured 700,000 warmed operations per row. It includes the two clock reads and excludes gzip, I/O, snapshots, and handoff. Nearest-rank p50/p99/p99.9 for a back-to-back clock pair were **0/42/42 ns**. That quantization limits how finely you can compare fast medians.

| Resting price levels | Layout | Million frames/s | p50 ns | p99 ns | p99.9 ns |
|---:|---|---:|---:|---:|---:|
| 32 | Array | 27.11 | 42 | 167 | 209 |
| 32 | AVL | 28.90 | 42 | 125 | 209 |
| 512 | Array | 14.32 | 42 | 250 | 375 |
| 512 | AVL | 16.92 | 42 | 209 | 292 |
| 4,096 | Array | 6.66 | 83 | 708 | 833 |
| 4,096 | AVL | 11.23 | 42 | 334 | 417 |

The AVL gained the most at depth 4,096, where moving array indices was expensive. Instruments Time Profiler sampled **4,812** stacks inside the deep-array benchmark, with **2,935** leaves in `_platform_memmove`. The recording ended before the deep AVL case. Instruments also produced a CPU Counters trace of the dispatch benchmark. Per-layout cache-miss rates and a matched branch-miss comparison are not yet measured.

The queue hop timed delivery of a normalized event from immediately before enqueue to immediately after dequeue. An acknowledgement kept the queue at one message in flight. Each row used 250,000 samples after warm-up, without affinity hints.

| Ring cursor layout | p50 ns | p99 ns | p99.9 ns |
|---|---:|---:|---:|
| Padded, separate lines | 125 | 583 | 584 |
| Packed, same line | 125 | 583 | 584 |

Both layouts landed in the same clock buckets in this test. Exact pinning and topology effects are not yet measured.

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

The table compares a fresh Release build of the first pass with the expanded suite on the same Apple M5 Max. Counts are CTest entries, with each parameterized book layout counted separately. The original CLI entry already ran several checks in one Python process.

| Suite | First pass | Second pass |
|---|---:|---:|
| C++ unit, model, and allocation tests | 14 | 26 |
| CLI integration entries | 1 | 6 |
| Total passing | **15** | **32** |

- All **32** entries passed with Apple Clang 21 and GCC 16 in Release and with Apple Clang ASan/UBSan and ThreadSanitizer. The four seeded book workloads per layout checked **16,000** mutations in total. The CLI suite used synthetic captures, including a 4,000-step generated session.
- LLVM reported **95.76% line** and **86.22% branch** coverage in `src/` and `include/ob/` across the test binary and both CLIs, up from the first pass's **94.13%** and **80.06%**. The merged report warned about nine missing zero-hash records for inline definitions shared across binaries. These percentages are the totals LLVM reported for the mapped code.
- The counting allocator recorded **zero** calls to global `operator new` during each layout's parser, ring, book, and matching loop.
- Homebrew Clang 23.1.7 libFuzzer completed **100,000** executions of the strengthened cursor and event checks with ASan and UBSan, seed 7331, and a 2,048-byte size limit. The first pass ran **1,000,000** executions with the original checks. Neither run reported a crash.
- After fixing the sell threshold comparison, inline AVL replay of the December 30 capture matched the retained Python checkpoint CSV byte for byte. The AAPL backtest produced the same figures shown above.
- Ruff, mypy, ShellCheck and actionlint passed locally. Hosted runners and the Linux pinning measurements remain in [NEXT_STEPS.md](NEXT_STEPS.md).

Reproduce the primary measurements with `./scripts/verify_day.sh`, `./scripts/measure.sh`, and the AAPL replay command in the [README](../README.md).

A macOS profile of the deep workloads can be reproduced from a Release build with Instruments.

```sh
xctrace record --template 'Time Profiler' --time-limit 6s \
  --output "$PWD/data/profile-recheck.trace" --launch -- "$PWD/build/release/ob_benchmark" \
  '--benchmark_filter=parse_apply.*4096' --benchmark_min_time=4s
xctrace export --input data/profile-recheck.trace \
  --xpath '/trace-toc/run[@number="1"]/data/table[@schema="time-profile"]' \
  --output data/profile-recheck.xml
```
