# Results

Apple M5 Max, 18 cores, 128 GiB RAM, 128-byte cache lines, macOS 27.0.1 arm64, Apple Clang 21, CMake Release. Local measurements from December 5–6, 2026.

## Price indexes

The December 6 run used one symbol with resting bids and a randomized price choice in an `A E X U D F D` cycle. Both layouts saw the same frames. Throughput is the median of five CPU-time runs. Latency uses 700,000 warmed operations per row and includes two clock reads. It excludes gzip, I/O, snapshots, and the queue. The back-to-back clock readings were 0/42/42 ns at p50/p99/p99.9.

| Resting levels | Index | Million frames/s | p50 ns | p99 ns | p99.9 ns |
|---:|---|---:|---:|---:|---:|
| 32 | Array | 49.48 | 41 | 125 | 208 |
| 32 | AVL | 41.50 | 41 | 125 | 167 |
| 512 | Array | 23.16 | 42 | 167 | 250 |
| 512 | AVL | 22.67 | 42 | 167 | 333 |
| 4,096 | Array | 7.51 | 42 | 792 | 2,083 |
| 4,096 | AVL | 14.59 | 42 | 291 | 625 |

The array led on throughput at 32 levels. At 512, throughput and p99 were close. At 4,096, the AVL processed 1.94 times as many frames per second and had lower tail latency. This single bid-side mix creates and removes levels throughout the array, where shifts still cost time.

Parser-only throughput was 294.09 million frames/s. Grouped and shuffled dispatch controls ran at 293.63 and 127.28 million frames/s. Shuffling changes predictability and instruction locality. Hardware counter measurements remain open.

## Queue

The timer spans enqueue to dequeue, with an acknowledgement keeping one event in flight. Each row used 250,000 samples after warm-up, with affinity disabled. The timings include scheduling and clock cost.

| Run | Cursor placement | p50 ns | p99 ns | p99.9 ns |
|---|---|---:|---:|---:|
| Dec 5 | Separate lines | 208 | 500 | 584 |
| Dec 5 | Same line | 417 | 542 | 625 |
| Dec 6 | Separate lines | 167 | 459 | 2,917 |
| Dec 6 | Same line | 84 | 417 | 500 |

The median flipped between runs, so these unpinned runs give no stable ranking. The queue tests cover slot reuse and shutdown. Full-width cursor rollover and all scheduling interleavings remain untested.

## Nasdaq replay

December 30, 2019 TotalView-ITCH capture, 3,524,013,057 compressed bytes. SHA-256 `ef03df46a27e6bda4dead017f84c2e3979df7211f02c7868b51d53fceb99c689`. [Nasdaq archive](https://emi.nasdaq.com/ITCH/Nasdaq%20ITCH/)

Inline AVL and threaded array matched the Python replay at all 17 checkpoints over 268,744,780 frames. Peak live state was 1,924,078 orders and 784,060 levels. This checks state with different replay topologies. The in-memory benchmark above controls for topology.

| Checkpoint | Frame | Orders | Levels | Digest |
|---|---:|---:|---:|---|
| Market opens | 6,696,722 | 414,433 | 255,862 | `8d356165d2ec2f94` |
| Periodic | 100,000,000 | 1,759,999 | 746,526 | `3713ba600fd48c2b` |
| Market closes | 265,920,782 | 1,758,807 | 724,322 | `98d0484c13efcda8` |
| Final | 268,744,780 | 0 | 0 | `cbf29ce484222325` |

## AAPL backtest

60% imbalance threshold, 250 µs entry and cancel latency, 100 shares per order, 500-share inventory limit, $0.003/share in fees.

84,173 accepted quotes, 1,063 fill events, 66,520 shares filled. Final inventory was short 66 shares, marked at the last continuous-session midpoint of $291.68. Gross marked PnL was −$554.38. Fees of $199.56 brought net marked PnL to −$753.94. These are simulated fills for one session and one parameter set.

## Local checks

- Release, ASan/UBSan, and ThreadSanitizer each passed 38 tests on macOS in the December 5 runs. Benchmark-enabled Release passed 40 on macOS and 39 on Ubuntu 24.04 arm64 with GCC 13 in Colima. macOS also injects a worker-launch failure. The default suite uses synthetic captures.
- LLVM reported 95.80% line and 88.33% branch coverage, with 10 mismatched function records in the merged report.
- The warmed decoder, ring, book, and matcher loops recorded zero calls to global `operator new` for both layouts. Capture setup, gzip, startup, logging, and snapshots are outside those loops.
- Clang 23.1.7 libFuzzer with ASan/UBSan completed 1,000,000 inputs (seed 7331, up to 2,048 bytes) without a crash.

To reproduce the fuzz run, configure with Clang and `-DOB_FUZZ=ON`, build `fuzz_itch`, and seed its corpus:

```sh
cmake -S . -B build/fuzz -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo \
  -DCMAKE_CXX_COMPILER=clang++ -DOB_FUZZ=ON -DBUILD_TESTING=OFF
cmake --build build/fuzz --target fuzz_itch
python3 scripts/fuzz_corpus.py build/fuzz/corpus
build/fuzz/fuzz_itch build/fuzz/corpus -runs=1000000 -max_len=2048 -seed=7331
```

Use a Clang installation that includes libFuzzer. [Replay and benchmark commands](DESIGN.md#commands)
