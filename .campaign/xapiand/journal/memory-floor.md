# memory-floor: journal

State: waiting on jobs 261208-215352-3c0baf 261208-215354-fd5465 261208-215356-49ad0f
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

Jobs, first try: 261208-180126-e9d38d (failed: deps copied from deps-S, CMake refused them) and its chain (skipped).
The lead's rerun 261208-1826xx ran every job at the head Xapiand:890cefca9, so bins/base and bins/c1 were both
c1+c2: builds 261208-182610-f4b473, -e8c2fc (tests passed: test_memory_floor 3374 checks, a log line's
StrataDocument 1,856 B, Document 2,112 B; test_engine_document, test_engine_fields), rows -fa9282 and
-182611-5f1032 are an A/A of the head (kept as `ab/aa-head`, A/A spread below); c2 build -182611-dbd77a exit 125
(slot moved), rows -6131e0, -9c46c7 skipped.

A/A at the head, 3 rounds each arm (vmmap footprint peak MiB; docs/s): C-logs 102.5, 102.9, 104.5 | 103.2, 102.0,
99.1; 22,966, 22,935, 22,829 | 23,167, 22,982, 22,933. C-wiki 159.8, 142.2, 148.3 | 147.0, 143.6, 150.0; 9,023,
9,001, 9,361 | 9,227, 9,308, 9,318. Spread: C-logs peak 5%, docs/s 1.5%; C-wiki peak 12%, docs/s 3.5%.

Snapshot rows 261208-172943-7113ff, 261208-172946-d5ee2d done: folded into the doc's Open 1 (Xapiand:1657884e4).

Now (msg from lead, one call, --fresh): 261208-212522-3b5ded builds m0 (base d6fc06a3d), m1 (c1 515107216), m2 (c2
2f002d1c9) in `src/`, a shared clone of the home repo, so builds stay incremental across slots (`build3.sh`), then
`ab.sh` rows of the three arms rotated, 3 rounds, C-logs then C-wiki.

Result of 261208-212522-3b5ded (docs/perf/memory-floor.md, "A2: the fixes, measured"):
footprint peak median base/c1/c2 C-logs 146.1/116.0/104.3 MiB, C-wiki 178.9/165.5/149.5; docs/s C-logs
22,424/21,880/23,006, C-wiki 9,118/8,961/9,178. Neither change loses beyond the A/A band; none reverted. S/X now
~0.73 on C-logs, 1.03-1.22 on C-wiki.

Evidence round at Xapiand:9a1e666c1: fails-without at mutant c1-reserves 261208-215352-3c0baf and c2-field-table
261208-215354-fd5465 (build.sh - COMMIT memory_floor, in src/), verify build-test 261208-215356-49ad0f.

## Next

1. Read the three evidence jobs; paste `campaign brief`'s Evidence table. A failing verify: show whether it fails
   at master's commit too (pre-existing) before touching anything.
2. A3 (speed-floor's driver, strict, query and indexing classes) is not run yet: the lead's call when.
3. C-wiki still misses (S/X up to 1.22): the rest is sites 2, 3, 5, 6 in handler.cc / search_views.cc (after
   cluster lands) and Kronuz/msgpack; inside the set, an exact-size seal of StrataDocument needs a handler call.
4. Linux cgroup memory.peak (Open 2) not measured.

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
| A2 | [artifact] `docs/perf/memory-floor.md` (A2 section); row 261208-212522-3b5ded, A/A 261208-182610-fa9282, 261208-182611-5f1032; fails-without 261208-215352-3c0baf, 261208-215354-fd5465; build-test 261208-215356-49ad0f |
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
