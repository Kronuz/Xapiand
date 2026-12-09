# memory-floor: journal

State: waiting on jobs 261208-180126-e9d38d 261208-180143-05319b 261208-180149-fba765 261208-180151-7dbc9d 261208-180314-0d16e1 261208-180315-a260c0 261208-180317-5b1814
Quest: .campaign/xapiand/quests/memory-floor.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

A2 round 1 (lead's step, file set widened at Xapiand:6e8c8db69; master merged at d6fc06a3d):
- c1 Xapiand:515107216: StrataDocument's fixed first reserves (192 terms, 1 KiB bytes, 64 fields, 128 positions)
  removed; vectors grow from what the document adds. Mutant `mutant/memory-floor/c1-reserves` (158c98935).
- c2 Xapiand:2f002d1c9: engine::Document's deque + unordered_map -> a vector found by name compare up to 16
  fields, an open-addressing id table past that. Mutant `mutant/memory-floor/c2-field-table` (cbc3b25d2).
- tests/test_memory_floor.cc: heap bytes a log line's StrataDocument holds (<= 4 KiB; ~11 KiB with the reserves),
  Document's own field-table bytes (<= 512 B; ~4.5 KiB with deque + map), field ids past the table threshold.
- Tooling (home `.scratch/xapiand/memory-floor/`): `build.sh NAME [TEST...]` (Release LTO xapiand into bins/NAME,
  tests in a CI-flag build), `ab.sh CORPUS LIMIT ROUNDS A B PORT` (run.sh plain, A/B interleaved, ab_summary.py:
  vmmap footprint peak, lifetime max, docs/s, B/A of medians).

Jobs: builds base 261208-180126-e9d38d, c1 261208-180143-05319b (+tests), c2 261208-180314-0d16e1 (+tests);
rows base/c1 logs 261208-180149-fba765, wiki 261208-180151-7dbc9d; rows c1/c2 logs 261208-180315-a260c0, wiki
261208-180317-5b1814. Snapshot rows 261208-172943-7113ff, 261208-172946-d5ee2d (Open 1) still pending.

## Next

1. Read the rows; record each change in docs/perf/memory-floor.md (footprint and docs/s per corpus, spread,
   losses as losses). A loser is reverted; stop at the third loser in a row.
2. If c1 loses on C-wiki (2x growth past 256 terms holds more than the old 192->384), try sizing by the
   document's need (a seal call after the prepare is a handler.cc change: next round).
3. Evidence round: State ready for review, then `--fails-without --for A2` at the two mutants
   (build.sh - memory_floor), `campaign verify memory-floor --for A2`.
4. Fold the two snapshot rows into Open 1 when they finish.

## Blocked on

Lead: the file-set widening above (A2 starts there), and whether the Outcome's 79.9 MB baseline is restated.

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A1 | [artifact] `docs/perf/memory-floor.md`; footprint rows 261208-153956-0e3494, 261208-153958-55a5da, 261208-161141-1b020f, 261208-161143-6becd3, 261208-161145-c57bb2, 261208-161147-0eeb56; site snapshots 261208-161853-d6231c, 261208-161856-65b737 |
| A2 | not started (needs the file set) |
| A3 | not started |

Other jobs: smoke 261208-152819-16f40c (full MallocStackLogging, cancelled: too slow), 261208-152635-004c29 and
261208-152649-b2860a (cancelled, script fixes), 261208-153954-4cded3 (failed: port held by the cancelled full-MSL
smoke's server, killed by hand; capture.py now has a watchdog), 261208-155035-36ee9d (lite smoke, passed),
261208-152829-eaadbc, -152834-203bec, -152839-13f08e, -152844-d740df (cancelled with that smoke), -g builds
261208-152512-a1d465 (done, unused) and 261208-152516-51c24f (cancelled: symbols suffice).

## Result

<When the round's jobs pass: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Rulings I made

1. Attribution by `MallocStackLogging=lite` snapshots with the server stopped, not full logging's high-water
   mark: full logging slowed S's requests to 15 s and changed what the load holds at once.
2. Footprint read from `proc_pid_rusage` (phys_footprint and its lifetime max) at 20-100 Hz and `vmmap`'s peak:
   the same number `footprint` reports, checked against it on a 200 MB test process.
3. Lines cited by reading the source at the measured commits from symbolized frames (Release without debug
   info); each named function has one definition. The -g builds were not needed.
4. Scripts stay in the home's `.scratch/xapiand/memory-floor/` (outside the file set); the doc names them.
