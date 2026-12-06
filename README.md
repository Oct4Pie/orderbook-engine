# Order Book Engine

A C++20 NASDAQ TotalView-ITCH 5.0 replay engine, two preallocated FIFO order books, a standalone matcher, and a queue-position backtest. The books share storage and differ in how they index prices, so their benchmark measures the effect of that choice.

## Run the tests

Install a C++20 compiler, CMake 3.24+, Ninja, zlib development files, and Python 3.10 or newer. Run this from the repository root.

```sh
./scripts/test.sh
```

This builds and runs the C++ and CLI suites using the same entry point as CI. CMake fetches checksum-pinned GoogleTest on the first build. The suite generates its own captures and needs no services or environment variables. See the [review guide](docs/REVIEW_GUIDE.md#tests) for coverage and limits.

## Run the demo

```sh
./scripts/demo.sh
```

The command builds the project, runs the tests, generates a synthetic session, compares threaded C++ replay against Python, and prints fills from [the example matching log](examples/orders.log.txt). CMake downloads checksum-pinned GoogleTest and Google Benchmark sources on the first build.

## Replay a real Nasdaq session

```sh
./scripts/verify_day.sh
build/release/itch_replay data/12302019.NASDAQ_ITCH50.gz --require-day --ticker AAPL
```

The verification command downloads the December 30, 2019 NASDAQ sample, checks the local copy on first download, and streams it through both implementations. Budget 3.53 GB of disk space for the compressed capture. The download, generated fixtures, and measurements live in the gitignored `data/` directory. [Nasdaq public sample archive](https://emi.nasdaq.com/ITCH/Nasdaq%20ITCH/) · [TotalView-ITCH 5.0 specification](https://www.nasdaqtrader.com/content/technicalsupport/specifications/dataproducts/NQTVITCHSpecification_5.0.pdf)

Replay writes checkpoint CSV to stdout and diagnostics and strategy results to stderr. CSV columns are event code, frame ordinal, active orders, active price levels, and hash. `P` means periodic checkpoint and `F` means final state. The strategy accepts `--latency-ns`, `--fee` in dollars per share, `--size`, `--inventory`, and `--threshold`.

```sh
build/release/itch_replay data/12302019.NASDAQ_ITCH50.gz \
  --require-day --array --flat-depth 8192 --threaded
build/release/match_log examples/orders.log.txt
./scripts/measure.sh
```

The matcher takes `LIMIT`, `MARKET`, `IOC`, `FOK`, and `CANCEL` commands. Priced orders use integer units of $0.0001. Market orders use price zero. Owner IDs drive self-trade prevention. The match log writes fills, command outcomes, and a deterministic final book digest.

The measurement command saves Google Benchmark JSON and latency CSV in `data/`. Open [the measurements notebook](notebooks/measurements.ipynb) with Jupyter and Matplotlib to plot the book comparison.

## Run the parser fuzzer

Use Linux Clang with its libFuzzer runtime or install LLVM on macOS with `brew install llvm`. On this Mac I used Homebrew LLVM for the fuzz target and Apple Clang for the main build.

```sh
# On Linux, replace the compiler path with clang++.
cmake -S . -B build/fuzz -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo \
  -DCMAKE_CXX_COMPILER="$(brew --prefix llvm)/bin/clang++" \
  -DOB_FUZZ=ON -DBUILD_TESTING=OFF -DOB_BENCHMARKS=OFF
cmake --build build/fuzz --target fuzz_itch
python3 scripts/fuzz_corpus.py build/fuzz/corpus
build/fuzz/fuzz_itch build/fuzz/corpus -runs=1000000 -max_len=2048 -artifact_prefix=build/fuzz/
```

## How it was built and verified

This project was built with AI coding agents. Verification used GoogleTest, CLI integration tests, counting `operator new` hooks, ASan and UBSan, libFuzzer, and an independent Python replay of the complete Nasdaq capture. The CME alpha engine in Rust and Polymarket signal lab are related research projects.

Start with the [design](docs/DESIGN.md) and [review guide](docs/REVIEW_GUIDE.md). The [results](docs/RESULTS.md) give the measured replay, benchmark, and AAPL strategy outcomes. [Next steps](docs/NEXT_STEPS.md) has commands for the remaining hardware and data experiments.
