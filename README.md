# Order book engine

The C++20 replay rebuilds Nasdaq's displayed order book from TotalView-ITCH 5.0. The same project includes a price-time matcher and a passive-fill backtest.

![Synthetic replay and sample matching log](docs/media/demo.gif)

## Quick start

Install a C++20 compiler, CMake 3.24+, Ninja, zlib development headers, and Python 3.10+. On macOS, use Xcode 26 or later.

```sh
./scripts/demo.sh
./scripts/test.sh
```

The demo compares a synthetic replay with Python. In a separate Nasdaq session replay, the sorted-array and AVL books both matched Python at 17 checkpoints across 268.7 million frames. The simulated AAPL strategy lost $753.94 after fees. [Measurements](docs/RESULTS.md)

[Design and benchmark commands](docs/DESIGN.md#commands) · [MIT](LICENSE)

I used AI coding tools and checked both book layouts against a Python reference. The tests also check matching and queue position.
