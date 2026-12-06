# Design

```mermaid
flowchart LR
  Capture[BinaryFILE or gzip] --> Decode[ITCH decoder]
  Decode --> Book[Book]
  Decode --> Ring[SPSC ring] --> Book
  Book --> Snapshots
  Book --> Strategy[Shadow strategy]
  Capture --> Python[Python replay] --> Snapshots
  Log[Command log] --> Matcher[Matcher] --> FIFO[Single-symbol book]
```

## Decisions

- Borrow a span for decoding and pass decoded events by value. A queued view could outlive a refill. BinaryFILE uses a two-byte big-endian length and supplies frame order. The sequence gate can also reject transport duplicates and gaps without advancing on a gap.
- Share preallocated order and level slabs, a half-full ID index with backward-shift deletion, and intrusive FIFO queues. This keeps cancellation independent of queue length and allocator churn out of the layout comparison.
- Store inline price/index pairs in the array, with the best price at the tail on both sides. Search stays in the array and a new best only appends. The array reserves a fixed slice per symbol and side, 2 GiB of address space at the default depth. AVL nodes share the pool and avoid shifts. A dense tick ladder wastes space on sparse prices.
- Give the book one writer. The SPSC ring transfers slot ownership with acquire/release in both directions, so no book lock is needed. The consumer joins the producer before releasing storage. A stop request lets the producer leave a full ring on failure. Linux supports exact CPU binding. macOS affinity is advisory and can fail.
- Check snapshots during the session against a Python replay built on dictionary insertion order. The closing book is empty, so a closing digest alone misses intraday errors. Each checkpoint compares order and level counts and a 64-bit digest over locate, side, best-first price, and FIFO order.
- Preflight FOK against the same price and self-trade boundaries as execution. Filling first could leave trades on a rejected order. A limit that hits capacity keeps its fills and cancels its remainder. The sink is synchronous, nonthrowing, and cannot reenter the matcher.

## Feed and fills

ITCH order IDs span the session and stock locate identifies the instrument. Adds, both execution types, cancels, deletes, and replacements update displayed state. Replacing an order loses priority. A priced execution leaves the resting price intact. Full-day replay requires `O S Q M E C` in order. zlib accepts concatenated gzip members and may accept trailing non-member bytes. The sample downloader checks the entire compressed file.

The strategy sends one passive quote at a time, with at most one pending cancel or replacement. Entry and cancel use the same latency. At acknowledgement the quote joins behind the displayed tail. The arrival cutoff handles reused or out-of-order IDs. Only reductions of earlier orders advance the queue. Once clear, an ordinary `E` execution against a newer order can fill the quote. `C` executions can deplete the queue but award no fills.

A missing or crossing opposing touch drops the quote. Halts and market close clear quotes and pending changes. The mark is the last uncrossed continuous-session midpoint. Fees are per share. The simulation covers one symbol on one venue. It omits hidden liquidity, cross-venue interaction, strategy impact, busted-trade corrections, and liquidation. The matcher takes caller-supplied owner IDs and has no account authentication.

## Commands

```sh
./scripts/verify_day.sh
build/release/itch_replay data/12302019.NASDAQ_ITCH50.gz --require-day --ticker AAPL
./scripts/test.sh build/release -DOB_BENCHMARKS=ON
./scripts/measure.sh
build/demo/match_log examples/orders.log.txt
```

The verifier uses the [Nasdaq sample archive](https://emi.nasdaq.com/ITCH/Nasdaq%20ITCH/) and writes three checkpoint CSVs to `data/`. The replay columns are `event,frame,orders,levels,digest`. `P` marks a periodic checkpoint and `F` marks final state. Strategy options are `--latency-ns`, `--fee` (USD/share), `--size`, `--inventory`, and `--threshold`.

The matcher reads commands up to 256 bytes per line. Prices are in units of $0.0001. Use zero for market orders. See [the sample commands](../examples/orders.log.txt). Open the [measurement notebook](../notebooks/measurements.ipynb) in Jupyter with Matplotlib to read the benchmark files.
