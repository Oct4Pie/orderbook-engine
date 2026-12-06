# Order Book Engine

A C++20 project for trading-systems engineers that reconstructs Nasdaq’s displayed order book from TotalView-ITCH 5.0. It compares two allocation-free price indexes, runs a price-time matcher, and simulates passive fills with queue position, latency, and fees.

![Recorded CLI demo showing matching synthetic ITCH checkpoints and price-time fills](docs/media/demo.gif)

## Run it

```sh
./scripts/demo.sh
```

The demo generates a synthetic session, checks the threaded replay against Python, and runs the sample matching log. You'll need a C++20 compiler, CMake 3.24+, Ninja, zlib development headers, and Python 3.10+.

## Test it

```sh
./scripts/test.sh
```

CI uses the same runner. The first test build downloads checksum-pinned GoogleTest.

## Architecture

A span-based decoder feeds a single book owner directly or through a lock-free SPSC ring. Both books use preallocated order slabs and intrusive FIFO queues. The price index is either a sorted array or a pooled AVL tree. [Design and replay commands](docs/DESIGN.md) · [Code walkthrough](docs/REVIEW_GUIDE.md)

## Measured results

- **268,744,780 frames** from one real Nasdaq day. Both books matched an independent Python model at all **17 checkpoints**.
- **292 ns p99** for parse plus AVL update at 4,096 resting price levels versus **583 ns** for the sorted array, measured on an M5 Max.
- The AAPL imbalance strategy lost **$753.94 after fees** on that session, marking the remaining position at midpoint.

[Benchmark latencies, hardware, and backtest assumptions](docs/RESULTS.md)

## How this was built

I built this with AI coding agents and verified it with unit and CLI tests, an independent Python replay, ASan/UBSan, libFuzzer, allocation counting, code review, and local benchmarks. The CME alpha engine in Rust and the Polymarket signal lab are related research projects.
