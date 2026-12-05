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

BinaryFILE uses a two-byte big-endian size prefix. The decoder borrows a span, checks frame lengths and decodes scalar fields with byte loads. A normalized event owns its fields, so buffered replay can recycle input immediately. BinaryFILE has no transport sequence number. Replay assigns frame ordinals, and the sequence gate separately exposes duplicate and gap detection for callers with transport sequence numbers. Gaps leave the expected sequence unchanged. No live socket or retransmitter is required for file replay.

ITCH IDs are global within the session. Stock locate identifies the instrument, including for events that do not carry the stock name. Displayed additions, both execution variants, cancellations, deletions and replacements mutate the book. Other messages still count in the sequence. Replacement loses priority. Historical execution prices do not rewrite displayed limit prices.

## Book and matching

Both book designs share the same order slab, preallocated ID index and intrusive FIFO. The ordered-array design sorts compact level indices per symbol and side, with binary search and contiguous shifts. The ordered-tree design uses a pooled AVL tree per symbol and side, with logarithmic insertion and deletion and no per-level heap allocation. Prices and sizes are integers. Capacities are explicit and exhausted capacity produces an error instead of silently dropping state. This isolates the level-index tradeoff and avoids the allocator behavior of a baseline using std::map and std::list. A dense direct-price ladder was rejected for sparse prices spanning many ticks and symbols.

The standalone matching engine walks best price then queue head. It cancels the incoming remainder at a self-trade barrier. FOK checks the same reachable liquidity before mutation. Match output uses a caller-owned sink with a nonthrowing contract. The command log replays the same input through the same engine.

## Thread boundary

The SPSC producer publishes initialized slots with a release store. The consumer acquires publication and releases reclaimed slots after copying. The producer acquires reclamation before reuse. Producer and consumer own separate cache lines. The application joins both threads before destroying the ring or input storage. Linux supports exact CPU affinity. macOS exposes advisory affinity groups rather than exact core binding.

## Backtest and checks

A shadow order joins behind displayed orders once modeled entry latency has elapsed. Changes to earlier IDs reduce shares ahead, while later orders cannot advance the queue by cancellation. Only qualifying visible executions generate passive fills. The quote model is a one-sided top-of-book imbalance strategy with inventory controls, delayed cancellation and configurable fees. The historical feed remains unchanged. An independent Python replay uses dictionaries and insertion-ordered FIFO state and compares full-state snapshots at intermediate and final checkpoints. A final-day empty book alone is a weak check.
