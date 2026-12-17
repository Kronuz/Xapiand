# memory-floor: journal

State: waiting on jobs 261216-174613-d9939e 261216-174617-afec94 (lead, 2026-12-16: c3's A/B reruns after the build 2695d1 timed out at 30 min and was resumed as 87cd63; fails-without 6e555f and build-test e0efef passed). C-wiki's batch-scaling residual is indexing-restructure phase 4's (msg-2, quest Decisions).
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

Round 2 (2026-12-16, resumed after cluster landed at Xapiand:04ccb164d):
- Round 1's jobs read: fails-without 261208-215352-3c0baf (c1 reverted: StrataDocument holds 11,112 B, bound 4,096)
  and -215354-fd5465 (c2 reverted: Document 6,328 B, bound 512) failed as they must; build-test -215356-49ad0f
  passed but ran no tests ("No tests were found", the gap D215 closed). c1+c2 landed as an increment at 255eab750.
- master merged (fast-forward to Xapiand:9679ebbe1).
- Where the rest is owned: sites 2, 5, 6 are in handler.cc (one-delete active holds src/database/handler.*);
  site 3 in search_views.cc (request-deadline planned, split-xapiand-core blocked hold it). indexing-restructure's
  design (its branch, docs/design/indexing-pipeline.md) plans S1 Xapiand side (decode into the batch's zone: site 3,
  the per-object zones) and S4/S5 (the prepare ends with bytes, not a live document: site 2's tuple) as its phase 4
  in search_views.cc and handler.*, and its phase 3 in memory-floor's document.* files. That is why memory-floor is
  after=indexing-restructure: the same mechanism must not be built twice.
- Not covered by any quest: every msgpack::zone mallocs an 8 KiB first chunk at construction
  (Kronuz/msgpack cpp11_zone.hpp, eager `chunk_list(size_t)`, unchanged on msgpack main 38e58a0), so every default,
  nil or scalar MsgPack (site 2's empty `prepared` MsgPack, the ~20 MsgPack temporaries per document the design
  counts) and each parsed object (site 3) pays 8.2 KiB. Prototype: lazy first chunk, 512 B, doubling to 8 KiB
  (branch proto/memory-floor/lazy-zone in the home's `.scratch/xapiand/memory-floor/msgpack-proto`, from the pin
  1e9aaaf). Its numbers decide whether to propose it as a Kronuz/msgpack quest.
- Jobs at master 9679ebbe1 (Release LTO, the slot's build-ninja; X = speed-floor's build-X): S vs X rows
  261216-130305-407011 (C-logs, with the build) and -130335-87bb4e (C-wiki); lite snapshot rows -130337-cacc01
  (C-logs, from 80 MiB) and -130338-f6cab4 (C-wiki, from 110 MiB). The snapshot jobs name the binary through the
  worktree's untracked `build-ninja` symlink to the slot's (a submit slip; never committed, removed at the end).
  Scripts: `sx.sh`, `sx_summary.py` (new: S and X in one job, alternating order).
- Lazy-zone prototype msgpack-proto ecced94: msgpack's 11 tests pass under ASan+UBSan (Debug, quiet light, local).
  A/B probe jobs, base build-ninja vs build-mp (FETCHCONTENT_SOURCE_DIR_MSGPACK at the prototype), 3 rounds
  rotated: 261216-131532-8f6016 (C-logs, with the build-mp build) and -131537-519a6f (C-wiki). Script `abp.sh`.
- Results (docs/perf/memory-floor.md, "At master after cluster, and the msgpack zone"): S/X at master 0.76 C-logs
  (407011), 1.17 C-wiki (87bb4e). Snapshots (cacc01, f6cab4): sites 2 and 3 are ~35 MB each, both the zone's eager
  8 KiB chunk. 8f6016/519a6f exited 125 (stamp: the MP ref makes it other code; each job now builds every dir it
  reads). Resubmitted C-logs 261216-134937-8c4783: lazy 512 B doubling leaves the peak at 103.0 vs 103.3 MiB: the
  spike falls, but freed small chunks stay dirty and the footprint climbs to 89-94 MiB at the load's end (89%
  fragmented): not a fix. Its C-wiki row 261216-134939-10cd95 exited 125 (same stamp), not rerun.
- Variant d14c3b2 (branch proto/memory-floor/lazy-zone-8k): lazy first chunk at the full 8 KiB, today's sizes.
  Three-arm rows h0 / mp / mp8 (`abp.sh`, every build in each job's --build): 261216-142322-385174 (C-logs),
  -142325-984669 (C-wiki). Also `timeline.py` (peak time, footprint at fixed times).
- 385174 timed out in its build (exit 124: `--build` runs under light, at most 30 minutes; three Release LTO dirs
  with configures of 100-260 s at load 33, build-mp8 from scratch reached 229/319); 984669 skipped behind it. A
  harness limit, not a regression. 8f6016 (exit 125, stamp) was the same kind and 8c4783 its rerun. Split: build job
  261216-145451-afc1d1 (build-mp8 alone), then rows 261216-145503-451232 (C-logs) and -145506-5c39e9 (C-wiki) after
  it, each with the three-dir `--build` (now incremental). The slot runs one job at a time, so port 18975 is safe.
- Results 451232 (C-logs) / 5c39e9 (C-wiki), peak medians h0 / mp / mp8: 102.1 / 107.3 / 106.0 and 147.9 / 134.1 /
  149.4 MiB; mp8 = h0 at every time mark (timeline.py): the zones at the spike are used, so deferring the 8 KiB chunk
  saves nothing (loser 2 of this round after lazy-512). Doc: "The zone's first chunk, deferred: a probe".
- c3 Xapiand:988fb69e0 (+ bound d8fde2e8f): DocTerm 36 -> 24 B (no stored hash: rebuild and table lookups hash the
  bytes; no `last`: the position chain runs newest first, positions_into reverses). Why: the C-wiki snapshot f6cab4
  holds 37.8 MB in StrataDocument at the spike, ~19.5 MB of it DocTerm vectors (16.1 under add_posting, 2.4 + 0.6 +
  0.4 under add_term), 8.9 nodes_, 4.1 table_, 3.2 bytes_, 1.2 fields_/slot_. Expected -6.5 MB on C-wiki, about 4%:
  inside C-wiki's 12% A/A band, so the A/B runs 8 rounds. test_memory_floor (local, quiet light): an article (400
  terms x 3 positions) holds 36,124 B (bound 39,936; ~42 KiB at 36 B), log line 1,728 B (was 1,856), 3384 checks.
  Mutant `mutant/memory-floor/c3-docterm` (document.{h,cc} of 988fb69e0^ with the new test).
- c3 evidence at edceaa5a4: fails-without 261216-163527-6e555f (mutant c3-docterm), verify build-test
  261216-163533-e0efef, base build 261216-163536-2695d1 (build-base from 5127a1d38), then A/B rows base vs c3
  261216-163554-de3fd1 (C-logs, 7 rounds) and -163559-2aa1d3 (C-wiki, 8 rounds), `abp.sh`, port 18976.

## Next

1. Read the c3 round's jobs (fails-without, verify, A/B base vs c3 both corpora): A2 row if the A/B does not lose.
2. Then stop experimenting in the file set: what is left is the number of documents prepared at once (Blocked on).
3. A3 (speed-floor's driver, strict) once A2's fixes are final: the lead's call when.
4. Linux cgroup memory.peak (Open 2) not measured.

## Blocked on

Lead: C-wiki misses by 17% (S/X 1.17 at master, 87bb4e) and what is left is outside the file set: the spike holds
every document of a request prepared at once (sites 2, 3 and the term table all scale with it). Options:
(a) wait for indexing-restructure (the recorded after=; its phase 4 makes the prepare end in bytes and decodes into
the batch's zone), then measure what is left; (b) widen memory-floor to handler.cc for site 6 (prepare in
PENDING_BYTES slices), which indexing-restructure does not name (held by one-delete today). Recommendation: (b) once
one-delete lands, unless indexing-restructure's phase 4 is close: it is the only lever left the size of the miss.
Dropped: a Kronuz/msgpack lazy zone (mp8 equals the pin, 451232 / 5c39e9; 512 B chunks trade the spike for a plateau,
8c4783), and site 2's `prepared` as optional (its zone is used, so it holds its chunk either way).

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A1 | [artifact] `docs/perf/memory-floor.md`; at master after cluster: S/X rows 261216-130305-407011, 261216-130335-87bb4e, snapshots 261216-130337-cacc01, 261216-130338-f6cab4; at Dec 8: footprint rows 261208-153956-0e3494, 261208-153958-55a5da, 261208-161141-1b020f, 261208-161143-6becd3, 261208-161145-c57bb2, 261208-161147-0eeb56; site snapshots 261208-161853-d6231c, 261208-161856-65b737 |
| A2 | [artifact] `docs/perf/memory-floor.md` (A2 section); c3: fails-without 261216-163527-6e555f, build-test 261216-163533-e0efef, A/B 261216-163554-de3fd1, 261216-163559-2aa1d3 (pending); c1, c2: row 261208-212522-3b5ded, A/A 261208-182610-fa9282, 261208-182611-5f1032; fails-without 261208-215352-3c0baf, 261208-215354-fd5465; build-test 261208-215356-49ad0f |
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
