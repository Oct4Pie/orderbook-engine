# Order book engine

This C++20 project rebuilds Nasdaq's displayed book from TotalView-ITCH 5.0. It also runs a standalone price-time matcher and a passive-fill backtest.

A price index has to find levels quickly while prices come and go. This project isolates that choice by running the same feed and FIFO storage through two indexes, then checking both books against a Python replay. [ITCH 5.0 specification](https://www.nasdaqtrader.com/content/technicalsupport/specifications/dataproducts/NQTVITCHSpecification_5.0.pdf)

![Synthetic replay and sample matching log](docs/media/demo.gif)

Trade prices in the demo are fixed-point x10^4 (10000 means $1).

## Quick start

Install a C++20 compiler, CMake 3.24+, Ninja, zlib development headers, and Python 3.10+.

```sh
./scripts/demo.sh
./scripts/test.sh
```

The demo compares synthetic replay checkpoints with Python and runs the sample matching log. The first test build downloads checksum-pinned GoogleTest. [Capture and benchmark commands](docs/DESIGN.md#commands)

## Results

The array searches inline prices and shifts contiguous entries. The AVL follows pool indices and rebalances when levels change. In the bid-side benchmark, the array led at 32 levels, the two were close at 512, and the AVL led at 4,096.

Both books matched Python at 17 checkpoints across 268,744,780 frames from one Nasdaq session. The simulated AAPL strategy lost $753.94 after fees, with remaining inventory marked at midpoint. [Measurements and workload](docs/RESULTS.md)

## How it was built

I used an independent replay to check feed reconstruction, then tested matching and queue position with small deterministic cases. Allocation counting, sanitizer runs, fuzzing, and local benchmarks checked the hot path.

## License

The repository has no license file.
