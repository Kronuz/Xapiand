# msgpack-map-pool-footprint: journal

State: ready for review
Quest: .campaign/xapiand/quests/msgpack-map-pool-footprint.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- Mechanism (measured, MSL job 261229-224449-abafa4 re-read with ~/.scratch/xapiand/msgpack-map-pool-footprint/hist.py):
  at C-wiki's peak every live `_init_map` allocation is one 5,632-byte first chunk (2,113 pools; 2,257 in r2),
  the 8-key minimum, for maps of about 5.3 keys (main at 908c7f7bc: 10,640 keys in about 2,000 maps, 21,280
  control blocks of 240 B, 10,640 nodes of 96 B, 6.0 MiB). No chained chunk is live. On this host malloc's small
  zone takes requests up to 32 KiB (`zone.c` probe), so these chunks are small-zone; the medium growth is not
  placed yet: probe job 261229-235456-59fd31 (malloc requests over 32 KiB by caller, DYLD interposer
  `medlog.dylib`) queued.
- Fix drafted: the pool follows the map's capacity (first chunk for max(capacity, size) keys, no 8-key floor;
  one chunk per capacity growth, for the keys it adds and the new bucket array; an unforeseen request gets a
  chunk of its own and the bump keeps its room). A1 test `pool_bound_after_document` in test/alloc_test.cc.

## Next

1. Build and run alloc/map_pool tests and the sizes probe (queued light hold); read the medium probe.
2. Commit; mutant branch restoring the 8-key floor; queue A1 (+fails-without), A2 strict bench at c3a7b36 and head, A3 suite.
3. Docs (map-pool.md, ARCHITECTURE.md, CHANGELOG.md).

## Blocked on

Nothing.

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| <A1> | <from `campaign brief`> |

## Result

<When the round's jobs pass: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Rulings I made

<Decisions inside the quest's scope, so the reviewer can check them.>
