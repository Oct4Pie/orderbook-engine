# Design

Reconstruct Nasdaq's displayed orders from an ITCH capture, independently check the reconstructed state, and measure the cost of processing it. Keep exchange reconstruction distinct from the matching engine and from hypothetical strategy fills.

```mermaid
flowchart LR
  File[BinaryFILE or gzip stream] --> Decode[ITCH decoder]
  Decode --> Sequence[Sequence gate]
  Sequence --> Queue[SPSC ring]
  Sequence --> Replay[Inline replay]
  Queue --> Replay
  Replay --> Book[Multi-symbol FIFO book]
  Book --> Snapshot[Canonical snapshots]
  Book --> Strategy[Shadow strategy]
  File --> Oracle[Python reference replay]
  Oracle --> Snapshot
  Log[Order command log] --> Match[Matching engine]
  Match --> Single[Single-symbol FIFO book]
```

## Wire and replay

BinaryFILE uses a two-byte big-endian size prefix. The decoder borrows a span, checks frame lengths and decodes scalar fields with byte loads. A normalized event owns its fields, so buffered replay can recycle input immediately. BinaryFILE has no transport sequence number. Replay assigns frame ordinals, and the sequence gate separately exposes duplicate and gap detection for callers with transport sequence numbers. Gaps leave the expected sequence unchanged. Full-day mode requires the six system events `O S Q M E C` in order, with `O` first and `C` last. Gzip input uses zlib's streaming reader, including concatenated members. The public sample is checksum-verified before replay.

ITCH IDs are global within the session. Stock locate identifies the instrument, including for events that do not carry the stock name. Displayed additions, both execution variants, cancellations, deletions and replacements mutate the book. Other messages still count in the sequence. Replacement loses priority. Historical execution prices do not rewrite displayed limit prices.

## Book and matching

Both book designs share the same order slab, preallocated ID index and intrusive FIFO. The ordered-array design sorts compact level indices per symbol and side, with binary search and contiguous shifts. The ordered-tree design uses a pooled AVL tree per symbol and side, with logarithmic insertion and deletion and no per-level heap allocation. Prices and sizes are integers. Capacities are explicit and exhausted capacity produces an error instead of silently dropping state. This isolates the level-index tradeoff and avoids the allocator behavior of a baseline using std::map and std::list. A dense direct-price ladder was rejected for sparse prices spanning many ticks and symbols.

The standalone matching engine walks best price then queue head. It cancels the incoming remainder at a self-trade barrier. FOK checks the same reachable liquidity before mutation. Match output uses a caller-owned sink with a nonthrowing contract. The command log replays the same input through the same engine.

## Thread boundary

The SPSC producer publishes initialized slots with a release store. The consumer acquires publication and releases reclaimed slots after copying. The producer acquires reclamation before reuse. Producer and consumer own separate cache lines. The caller consumes and one worker produces. The caller joins the worker before destroying the ring or input storage. On a consumer failure, the worker observes a stop request before attempting its next push. Linux supports exact CPU affinity. macOS exposes advisory affinity groups rather than exact core binding.

## Backtest and checks

A shadow order joins behind displayed orders once modeled entry latency has elapsed. Changes to earlier IDs reduce shares ahead, while later orders cannot advance the queue by cancellation. Only qualifying visible executions generate passive fills. The quote model is a one-sided top-of-book imbalance strategy with inventory controls, delayed cancellation and configurable fees. The historical feed remains unchanged. An independent Python replay uses dictionaries and insertion-ordered FIFO state and compares full-state snapshots at intermediate and final checkpoints. A final-day empty book alone is a weak check.

## Capacity and ownership

The parser borrows a contiguous input buffer until it returns. The queue transfers a normalized event by value. The receive side owns the book and strategy. The book owns its slabs and ID table, and integer indices stay valid across AVL rotations. Returning a slab slot to its free list invalidates references to that slot. Each live price level owns a head and tail index and an aggregate share count. Each resting order stores both neighbor indices, so a cancel of a known order unlinks it without scanning the queue.

The ID hash table uses linear probing at a maximum load no higher than half. Backward-shift deletion preserves the probe chain and avoids tombstones accumulating across a day. Replacement validates the incoming ID, symbol, size, and level capacity before removing the old ID. A sole occupant frees a price level that replacement can reuse. The array layout reserves a per-symbol, per-side slice of indices with a fixed depth. On sparse books this can reserve much more address space than it touches. Tree nodes share the level pool across symbols.

Exact Linux affinity requests use the calling thread's CPU set. On Apple Silicon the advisory policy can be declined at runtime. In either case the application reports the result of the request. The allocation test scopes tracking to slice decode, ring operations, book mutations, and matching with an in-memory sink. Capture opening, zlib buffering, logging, snapshot emission, and thread startup occur outside those operations.

## Matching contract

A limit remainder rests if capacity allows. If a partially filled limit hits a resting capacity limit, its executions stand and the engine reports the canceled remainder as `capacity`. Market orders can sweep the book. IOC and FOK are price-limited. A market, limit, or IOC stops at the first resting order from the same owner, with preceding third-party fills kept. An FOK that reaches that barrier in its preflight cancels in full. The immediate trade callback is nonthrowing, synchronous, and must never reenter the matcher. The CLI accepts up to 256 bytes per command or comment line, excluding the newline.

## Backtest assumptions

Market-hours events and symbol trading status control eligibility. The model permits one active shadow quote and one in-flight replace or cancel. The same deterministic latency applies in both directions. At acknowledgement, a passive order joins behind the displayed tail at its price. The order's arrival cutoff distinguishes old references from later additions and replacements, even when references are reused or numerically out of order. Reductions of an ahead order consume its displayed shares. After the queue clears, an eligible execution against a newer order can fill the quote, up to the smaller of the execution size and the remaining shadow size.

The model uses ordinary `E` executions to award fills. It accounts for `C` executions in displayed queue depletion. To model post-only order behavior, it drops a shadow quote if the historical opposing touch crosses it or disappears. Market close and halts clear active and pending quotes. Open inventory is marked at the last uncrossed continuous-session midpoint. PnL includes configurable per-share fees. Hidden liquidity, order interaction across venues, strategy market impact, correction of busted fills, and a price-taking liquidation are outside the simulation.

## Checkpoint format

Within each checkpoint, traverse symbols by locate, bids before asks, prices in best-first order, and orders in FIFO. For each order, mix the packed symbol/side/price word, the reference number, and remaining shares into a 64-bit hash. The comparison includes active-order and price-level counts. The Python model derives FIFO from dictionary insertion order and a stable sort. Periodic checkpoints catch wrong state well before the empty closing snapshot.

## Run a capture or benchmark

```sh
./scripts/verify_day.sh
build/release/itch_replay data/12302019.NASDAQ_ITCH50.gz --require-day --ticker AAPL
build/demo/match_log examples/orders.log.txt
./scripts/test.sh build/release -DOB_BENCHMARKS=ON
./scripts/measure.sh
```

The verifier checks the SHA-256 of the 3.53 GB compressed Nasdaq sample, builds the replay executable, then compares the inline AVL and threaded array against the Python oracle. It writes the three CSVs under gitignored `data/` and prints strategy results to stderr. The demo builds the standalone matcher into `build/demo`. The measurement script writes Google Benchmark JSON and latency CSV under `data/`. Open [the measurements notebook](../notebooks/measurements.ipynb) in Jupyter with Matplotlib. [Nasdaq sample archive](https://emi.nasdaq.com/ITCH/Nasdaq%20ITCH/) · [TotalView-ITCH 5.0 specification](https://www.nasdaqtrader.com/content/technicalsupport/specifications/dataproducts/NQTVITCHSpecification_5.0.pdf)

Replay writes `event,frame,orders,levels,digest` to stdout. `P` marks a periodic checkpoint and `F` marks the final state. The strategy accepts `--latency-ns`, `--fee` in dollars per share, `--size`, `--inventory`, and `--threshold`. Matching accepts `LIMIT`, `MARKET`, `IOC`, `FOK`, and `CANCEL` in a local command log. Use integer price units of $0.0001 and price zero for market orders. See the [sample log](../examples/orders.log.txt).
