# memory-floor-wiki review: design

Commit: Xapiand:75f155258
Verdict: APPROVE
Date: 2026-12-22

The converge ruling's mechanism is right: the pending writes are bounded by what they hold, counted per write from
the document's exact `held_bytes()` plus per-write constants, which is one engine-neutral mechanism (a virtual on
`Document::Native`) and the right lever for DocIndexer's share of the peak. The 8 MiB constant is a measured
compromise, not a derived limit, and one of its two levers sits in DocIndexer itself (D1); none of the findings
blocks the landing.

## Evidence I relied on

- Code since the 8 MiB commit: `git diff 062c21e26 75f155258 -- src tests` touches only
  `tests/test_memory_floor_restore.cc` (F1's test), so the 8 MiB A2 jobs (261222-101354-8839d0 C-wiki,
  261222-101356-8e326e C-logs) and A3 jobs (261222-101358-8d9456, -101400-5991b0, -8a4040, -9aefb1) measured this
  src. The A3 reruns queued now (d4c31a, 780eba, 8e1906, 6baca6) are the tool's same-commit bookkeeping, not a
  design question.
- The bound sweep (261222-082853-3bc990 C-logs, -082854-04b0be C-wiki), the pipelined-flush probe
  (261222-093337-16c6be) and the profile (261222-101755-1d25d9), read as recorded in docs/perf/memory-floor.md on the
  branch; not rerun (the lead's instruction).
- Correctness review F1: test 261222-130734-55b2bc passed, fails-without 261222-130841-25523a ended with exit 8 at
  mutant Xapiand:80d91a6db. `held_bytes()` equals live heap bytes byte for byte (correctness probe 261222-123833-f1d5d8).

## What I checked myself

By reading; no probe was needed for a design question that the recorded numbers and the code settle. No scratch
scripts.

1. **Does held_bytes() bound the real peak?** It bounds DocIndexer's staged share, and as a floor (the body zone's
   later chunks and msgpack's per-map key index are not counted, handler.cc:3485-3487). The rest of what grows with a
   request has its own mechanism: parsed bodies are freed round by round (fix 1b, handler.cc:3531-3537, body chunks
   hold a few objects); results are tens of bytes an object; strata's write buffer flushes on its own trigger
   (strata `index_apply.hh:39-40`, `needs_flush` in `index_buffer.hh:97-104`, `log_due` at the turn log's share with
   a 1 MiB floor, `index_turns.hh:225-229`, `index.hh:855`); consensus staging is bounded by `LOG_BYTES`
   (shard_group.h:164). So the count is not the proof of the peak: A2's footprint is, and A2's lite snapshot
   (261222-052552-77c418) shows strata's write path, not the pending writes, as the top site now. That is the right
   division: the bound owns only what DocIndexer holds.
2. **Is 8 MiB load-bearing?** Yes, as a two-sided measured bound per child: below it the flushes per request cost
   C-logs docs/s (4 MiB: 7.9%), above it C-wiki misses X (16 MiB: 137.7 vs 131.2 MiB). The "at least the largest of
   Lucene/Tantivy/Xapian" rule does not bind it: it refuses nothing, it only flushes, and it sits a layer above the
   engines' buffers. For scale: Lucene's `IndexWriterConfig` RAM buffer is 16 MB per writer, shared by every
   indexing thread; Tantivy's memory budget is the caller's per writer, split across threads with a 15 MB per-thread
   floor; Xapian flushes at 10,000 documents (`XAPIAN_FLUSH_THRESHOLD`); Elasticsearch's closest analog to DocIndexer's
   staging is the node-wide `indexing_pressure.memory.limit` (10% of heap). All of those are per writer or per node;
   this one is per request times children (D4). The code comment names a second mechanism that does not hold (D3).
3. **The profile's attribution.** Solid enough to open the hunt row, not to call the whole cost strata's (D5). The
   hunt row ("strata merges per small apply batch") is the right follow-up for the per-flush cost; it is not the
   only path back to 4 MiB (D1, D2).
4. **What a return to 4 MiB needs.** Nothing structural: one constant, `test_memory_floor_restore` case 5 (which
   pins the default at 8 MiB on purpose: its 4 MiB mutant fails), and the comment's numbers. Two couplings: the
   constant is written in log-entry units (D3), and the meaning of "4 MiB" moves with what a write holds (D1), so the
   return should be a fresh sweep, not a revert.

## Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| D1 | no | gap | main | A pending write keeps its whole prepared body (`std::get<2>` of the tuple, its own msgpack zone, counted as `MSGPACK_ZONE_CHUNK_SIZE` = 8 KiB) only so `record` can read `_id` from it; for the counted writes (non-empty term) nothing else reads it (the pack at :3175 is the empty-term path, which is not counted). On C-logs that is about 8.3 of the 13.0 KiB counted per write, so it, not the document, sets the objects per flush: without it a write counts about 5 KiB, about 800 per 4 MiB flush and about 1,600 per 8 MiB (one flush per 1,000-document request, the unbounded arm's docs/s), with C-wiki's real held bytes falling by at least 11 KiB a write (the zone plus the uncounted 2.9 KiB `_init_map`), and the count becoming near exact. Hunt candidate, to run before or beside the strata row. | handler.cc:3101-3117, :3162-3175, :3492; perf note "Held per object" column | Keep the packed `_id` bytes (a short string) or nothing when the id comes from the term, drop the body at `pend`; then sweep the bound again (A2 both corpora, A3 C-logs) | what a pending write holds | "" |
| D2 | no | nit | this branch | The perf note's "Nothing in `DocIndexer::take` pays it, so no change in the quest's files removes it at 4 MiB", and the hunt row's "Fixing it lets memory-floor-wiki's bound go back from 8 to 4 MiB", read as if strata were the only lever. The per-flush cost is strata's; the flushes per request at a given bound are DocIndexer's (D1). | docs/perf/memory-floor.md, end of "What a flush costs, profiled"; .campaign/xapiand/hunt.md:745 | One sentence in each naming both levers | the cost's attribution | "" |
| D3 | no | nit | this branch | `PENDING_BYTES = 8 * COMMAND_ENTRY_BYTES` writes a bound on in-memory held bytes in a wire-entry unit, and its comment's "still a log entry's worth or more of batch commands per shard" contradicts the perf note (94 KiB of data per C-logs flush at 8 MiB, 509 KiB on C-wiki; "far less than a log entry"). Changing `COMMAND_ENTRY_BYTES` would silently move the memory bound. | handler.cc:2983-2987; command.h:43 | `8 << 20` named for what it bounds; the comment names the measured trade (C-wiki's A2 margin against C-logs' flushes per request) | the bound's named mechanism | "" |
| D4 | no | gap | main | The bound scales with the request's children (`min(shards, workers / 2)`), and each concurrent request has its own: an 8-shard index stages up to 64 MiB per request. Lucene, Tantivy and Elasticsearch bound this per writer or per node. A2 measured one shard, one child. This branch only tightens main's shape (main counted stored data). | handler.cc:3035, :3489 | Hunt candidate: one host- or group-wide budget for staged writes, or at least a multi-shard footprint row in memory-floor-linux | the bound's scope | "" |
| D5 | no | gap | this branch | The attribution is a share of on-CPU samples, and the merges run in the background while docs/s is wall time: the profile does not show merges on the critical path (an apply waiting on them), nor why more batches give more merge input when the note says the buffer is written at checkpoints with the same bytes (`log_due` counts logged bytes). 23% of the extra (malloc and memcmp self) is unattributed, and macOS only. Enough to open the hunt row; not proof that the whole 4 MiB cost is strata's. | perf note "What a flush costs, profiled"; strata index_turns.hh:225-229 | The hunt row's first step: segments flushed and merges per load in both arms, and time applies wait on a merge or a full buffer | the cost's attribution | "" |

## Not run

- No probe: D1's arithmetic is from the perf note's own measured "Held per object" and objects per flush, with the
  code read; its speed and footprint effect is a measurement for whoever takes the hunt row.
- The strata merge mechanism behind D5 (why a smaller apply batch makes more merge work) was not traced past
  `log_due` and `needs_flush`.
- Multi-shard (children > 1) peak (D4) and Linux `memory.peak` (memory-floor-linux's) are unmeasured here.
