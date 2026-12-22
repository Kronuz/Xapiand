# memory-floor-wiki: journal

State: waiting on jobs 261222-052527-ceef20 261222-052530-e5c583 261222-052534-fa7fbe 261222-052537-c1767a 261222-052540-dcb1f3 261222-052544-857d1a 261222-052547-79b579 261222-052550-04c675 261222-052552-77c418 261222-052554-dacf41
Quest: .campaign/xapiand/quests/memory-floor-wiki.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- 2026-12-21 Step 1, the residual at master 4ea4527c7 (indexing-restructure landed): harness copied from
  memory-floor's scratch to the home's `.scratch/xapiand/memory-floor-wiki/` (`sx.sh`, `run.sh`, `capture.py`,
  `lite.sh`, `sites.py`, ...). Jobs at abfd7c7ea (code = master): 261221-233258-a93591 C-wiki S vs X 5 rounds;
  261221-233307-dc6b30 C-logs S vs X 3 rounds; 261221-233306-7c837f C-wiki lite attribution (2 snapshots from 110 MiB).
- a93591 exit 124 in 241.6 s (not the 30-minute cap: its 5 rounds ran to the end; quiet: "met CPU speed limit 68% at
  23:56:00; its result is invalid"); 7c837f and dc6b30 skipped behind it. Its rows, informative only: S peak 151.7,
  152.4, 160.0, 150.0, 151.1 (median 151.7) MiB at 2.0 s; X 141.8, 143.1, 127.8, 130.8, 134.9 (134.9) at 4.1-4.8 s;
  S/X 1.125. Resubmitted at abfd7c7ea, none chained (msg from the coordinator): 261221-235858-1de0e0 attribution,
  261221-235900-8701e5 C-wiki 5 rounds (about 4 minutes, well under the cap), 261221-235901-2101d1 C-logs 3 rounds.
- Results (all exit 0, at abfd7c7ea): C-wiki S 151.5 vs X 134.5 MiB median, S/X 1.126 (8701e5); C-logs S 97.6 vs X
  139.3, 0.701 (2101d1). Attribution (1de0e0, 160.4 MB live at 4.83 s, 4,000 objects, 3,715 prepared): parse zone
  35.5 MB, default `prepared` tuple zone holding a copy 35.5, StrataDocument 39.1 (10.5 KiB/doc), key index 9.2,
  data 4.4. Cause: `pend`'s bound counts stored data only (1.2 KiB/object vs ~40 KiB held), so every 1,000-doc
  request keeps its whole batch pending until close; and `one.prepared = prepare_plain(...)` copies into the default
  MsgPack's zone (msgpack `_assignment`). Written up in docs/perf/memory-floor.md "At master after
  indexing-restructure".

- 2026-12-22 Step 2, fix 1 (lead extended the file set to handler.cc/h, option 1 first). Checked first: the prepared
  body does not point into the parse zone (`Schema::index` builds `data_obj` fresh; every stored value is assigned
  through msgpack's `object_with_zone<msgpack::object>`, a deep copy into the destination zone, `.deps` msgpack 1e9aaaf
  `msgpack/object.hpp:269`; term and document are owned). Xapiand:c6d0e3343: `Admitted::prepared` an optional the
  prepare emplaces (no default zone, no copy); `Admitted::obj` an optional `pend` leaves empty: the body stays in the
  run (freed in the run's chore at each chunk's end) or the loop-prepared update. Test
  `tests/test_memory_floor_restore.cc` (300 plain, 300 updates pending: `pending_bodies()` 0) passes in build-dev
  (Debug); at mutant Xapiand:c3aea8a0e (branch memory-floor-wiki-mutant-pend, never land: pend moves the whole
  Admitted) it fails 300 of 300 both cases. A3 harness: `.scratch/.../a3.sh`, `a3_compare.py` (head and master as S
  against one X run per round, D198 table per arm, head/master per metric).
- Jobs at Xapiand:417c9252a (code = c6d0e3343): A2 test e7a0fd (light), mutant 5d23bd (at c3aea8a0e,
  --fails-without); A2 footprint, strict, 3 rounds each: e0bf87 C-wiki, b9745b C-logs (before rows: 8701e5, 2101d1);
  A3 strict, ref M = abfd7c7ea built in the slot's build-master: 54b702 C-wiki rounds 1-3 x 10 runs, 1c4611 / 311492 /
  fb587c C-logs rounds 1 / 2 / 3 x 5 runs (strict jobs cap at 10 minutes: one round per job); attribution 9c65ae
  (lite, C-wiki, no --for); gate b48b8f (campaign verify).
- Results at 417c9252a: test e7a0fd passed, mutant 5d23bd failed as it must (300 of 300 bodies held, exit 8).
  C-wiki e0bf87: S 140.5, 142.4, 144.6 vs X 132.8, 133.5, 142.0 MiB, S/X 1.067 (before 1.126): 9 MiB, not the ~40
  expected. C-logs b9745b: S 107.6, 106.0, 106.8 vs X 146.8, 143.6, 143.3, 0.744 (before 0.701 at 97.6 vs 139.3: a
  cross-job comparison; the next rows put master in the same job). Cause of the shortfall: a body under the buffered
  cap arrives whole (`Request::feed_whole_body`) and parses into one batch, so a 1,000-doc request is one run, and
  freeing bodies at the run's end leaves them all alive while it prepares.
- Step 3, fix 1b, Xapiand:bac9641ce: the chores of a run's next round free the bodies pended before it
  (`Round::free_next/free_to`, `DocIndexerStats::freed_in_rounds`); test case 3 (300 objects, one per chore: 285 of
  300 freed by later rounds, bound `objects - pool threads`) passes in build-dev. Mutants (never land), branches in
  the scratch worktree `.scratch/xapiand/memory-floor-wiki/mutant`: Xapiand:4510dd881 (pend keeps the body),
  Xapiand:f6106b6d5 (no round frees). The A3 jobs queued at 417c9252a (54b702, 1c4611, 311492, fb587c) and lite
  9c65ae measure fix 1a and are superseded by the ones below; the lead's rule here is never to cancel, so they stay:
  lead, cancel them if the machine is short. A2 now uses `abx.sh` (head, master abfd7c7ea and X in one job, order
  rotating by round; `abx_summary.py`).
- Jobs at Xapiand:724bde5b5 (code = bac9641ce): test 9c5e21; mutants e6c439 (4510dd881), 508652 (f6106b6d5);
  A2 footprint 9d7f34 C-wiki, 6c35fa C-logs (abx, 3 rounds); A3 0e7ab1 C-wiki rounds 1-3 x 10 runs, 7ae7ab /
  1cbbd7 / 6c9add C-logs rounds 1 / 2 / 3 x 5 runs; lite ff02e5 (no --for); gate 2c7dbc. The tool cancelled lite
  9c65ae and gate b48b8f at the move; 54b702 (running), 1c4611, 311492, fb587c stay at 417c9252a.

- Step 4 (resumed by a fresh contributor, 2026-12-22): fix 1b's jobs all ended. Passed: test 9c5e21, A3 0e7ab1 /
  7ae7ab / 1cbbd7 / 6c9add, attribution ff02e5, gate 2c7dbc; mutants e6c439, 508652 exit 8 as they must. A2
  footprint 9d7f34 and 6c35fa failed without measuring: abx.sh wrote `abx/b1/<corpus>/<arm>/r1.log` into a
  directory it never made. abx.sh line 19 now makes it (`mkdir -p`); run.sh takes `ABX_DATA` (default unchanged)
  so a dry run can use a 200-doc sample (`.scratch/.../dry-data`). Dry run under quiet light, slot's head and
  master binaries, 3 rounds: every arm measured, summary printed. Resubmitted, same level, bounds and refs:
  261222-043131-8c6742 C-wiki, 261222-043133-0644ee C-logs.
- A3 at fix 1b (C-logs rounds combined in `.scratch/.../a3/b-logs`, report `a3/b-logs.report.txt`): every class
  that meets D198 at master meets it at head on both corpora; the classes that miss at head miss at master too
  (C-wiki p50 `and`, p50/p99 `phrase`, peak_rss on both). C-wiki head/master: docs/s 1.008, peak_rss 0.895;
  p99 phrase/search 1.121 (1.078-1.143), the one cell above 1 in every round (a class already missing at master,
  0.913 -> 1.045 S/X; the index bytes are equal, disk 1.000). C-logs head/master: docs/s 1.028, peak_rss 0.977; no
  class past 0.8 at head.
- Attribution ff02e5 (lite, C-wiki, snapshot 9 at 134.0 MiB footprint, 140.4 MB live; 1de0e0 at master had 160.4):
  the parse zone is gone; what remains per pending object is the prepared body's zone (35.5 MB in 12,000 blocks,
  `Schema::index`), StrataDocument (intern 23.9 + add_posting 9.3 + integer terms 3.4 + fields 1.3 + values 0.7,
  about 38.6 MB), data maps (`_init_map` 9.6 + hash 1.9) and `engine::Document` 2.0: about 22 KiB per object at
  some 4,000 pending, against the 1.2 KiB of data the bound counts. That is option 2's lever.

- Step 5 (fresh contributor, 2026-12-22): 8c6742 / 0644ee passed (rows in docs/perf/memory-floor.md "Fix 1b,
  measured"). C-wiki head 138.4 / master 143.3 / X 133.5 MiB: head/X 1.037, misses by 5 MiB. C-logs head 108.0 /
  master 101.0 / X 133.5: head/X 0.809, head/master 1.069 (head above master in each paired round by 6.6-7.6 MiB;
  A3's driver saw C-logs peak_rss head/master 0.977). Next: an A/A (master as both S arms, abx shape) and C-logs
  lite attribution at head and master, then option 2. Probes at Xapiand:2d19334b6 (code = bac9641ce), no --for:
  261222-051232-319669 A/A (abx.sh, master as both S arms, C-logs 3 rounds), 261222-051235-b9a465 C-logs lite
  attribution head then master (from 80 MiB, step 8, at most 4 snapshots; `.scratch/.../peak-l1/{head,master}`).
- Option 2 (in the worktree): `Document::Native::held_bytes()` (the heap bytes a document holds, itself included),
  `StrataDocument::held_bytes()` (capacities of its vectors and strings, map nodes), `Document::held_bytes()` (native
  + field table); `pend` counts `sizeof(Admitted)` + the document's held bytes + its key + the body zone's first
  chunk (`MSGPACK_ZONE_CHUNK_SIZE`); `DocIndexer::pending_held_bytes()`. Tests: test_memory_floor (held_bytes equals
  live heap bytes, byte for byte), test_memory_floor_restore case 4 (300 objects under a 1 MiB bound: fewer pend,
  each counts at least a zone chunk + a StrataDocument).

- Option 2 committed, Xapiand:e919e09bc; master (Xapiand:ac16a313c, no change to handler.cc or engine/) merged,
  Xapiand:7ceaf7f21. In build-dev (Debug): test_memory_floor held_bytes() 1,856 = live 1,856; restore case 4: 62
  pending of 300 under 1 MiB, 1,044,112 bytes held, at least 8,440 each. Mutant Xapiand:557eea09f (branch
  memory-floor-wiki-mutant-held in the scratch mutant worktree, never land): pend counts stored data only.
  Perf note: "Fix 2: the pending bound counts what a write holds".

- Jobs at Xapiand:7b894bae8 (code = 7ceaf7f21), M = master Xapiand:ac16a313c: test ceef20 (light, both
  test_memory_floor*); mutant e5c583 (557eea09f, --fails-without); A2 footprint fa7fbe C-wiki, c1767a C-logs (abx,
  3 rounds, `.scratch/.../abx/b2`); A3 dcb1f3 C-wiki rounds 1-3 x 10, 857d1a / 79b579 / 04c675 C-logs rounds 1 / 2 / 3
  x 5 (`a3/c-*`); lite 77c418 C-wiki (no --for, `peak-b2`); gate dacf41. Probes 319669 (A/A) and b9a465 (C-logs
  attribution) still at 2d19334b6.

- C-logs probes (both exit 0): A/A 319669: master as both arms 99.1, 103.9, 96.0 vs 105.5, 100.9, 100.8 MiB,
  0.982, paired -6.4 / +3.0 / -4.8; fix 1b's +6.6..+7.6 in every round is likely real, at the band's edge. Lite
  b9a465: snapshots never landed on the peak and their phases differ (head 85.9 MB allocated at 95.8 MiB; master
  16.4 MB + 68 MB dirty free at 90.9): no site names the gap. Option 2 changes what C-logs keeps pending, so
  c1767a's head/master decides it at the landing code. Note: "C-logs at fix 1b: head above master".

## Next

1. When the jobs end: option 2's rows (fa7fbe, c1767a) against X and master, A3's D198 table per corpus (`a3_compare.py`, as
   for `a3/b-logs`), fill the perf note's "Fix 2" with them; if C-wiki still misses X, read 77c418's sites. If
   C-logs head > master by more than the A/A band (319669: 0.982, paired within 6.4 MiB), attribute it with a
   snapshot that lands on the peak (capture at the footprint's peak, not at fixed steps) before review.
2. Linux memory.peak: pending (lead); no VM started here.

## Blocked on

Nothing. (Was: lead, the 17 MiB C-wiki gap is in `src/database/handler.cc`, outside the file set (document.cc/h, tests, the note).
Inside it, StrataDocument exact sizing saves about 11 MiB at best and needs a "built" call from the handler anyway.
Options (numbers from 1de0e0's snapshot, 4,000 pending objects):
1. `Admitted::prepared` as `std::optional`, emplaced by the prepare (moved, not copied into a default zone), and
   `one.obj` released once prepared: one 8.9 KiB zone per object, about 35 MiB at the spike, if the prepared body
   does not point into the parse zone (to check). Smallest change; no batching change, so A3 risk is low.
2. `pend` counts what a pending object holds (data + document + zones; a `held_bytes()` on the Native, which adds
   src/engine/document.h) instead of its data: bounds the peak by `PENDING_BYTES` whatever the batch size, but makes
   batch commands smaller than a log entry, an A3 risk to measure.
Recommendation: 1, with handler.cc (and tests/test_memory_floor*.cc) in the set; 2 only if 1 leaves a gap. Answered:
the lead added handler.cc/h and asked for option 1 first.)

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A2 | pending at 7b894bae8: 261222-052527-ceef20 (test), 261222-052530-e5c583 (mutant), 261222-052534-fa7fbe (C-wiki head/master/X), 261222-052537-c1767a (C-logs head/master/X); before rows at fix 1b: 261222-043131-8c6742 (C-wiki head/X 1.037), 261222-043133-0644ee (C-logs head/X 0.809, head/master 1.069); Linux: pending (lead) |
| A3 | pending at 7b894bae8: 261222-052540-dcb1f3 (C-wiki), 261222-052544-857d1a, 261222-052547-79b579, 261222-052550-04c675 (C-logs rounds 1-3); at fix 1b: 261222-015706-0e7ab1, -015709-7ae7ab, -015711-1cbbd7, -015714-6c9add (every class meeting D198 at master met it) |

Other jobs: gate 261222-052554-dacf41, attribution 261222-052552-77c418 (option 2); fix 1b test 261222-015654-9c5e21, mutants 261222-015657-e6c439, 261222-015659-508652 (passed, superseded by option 2's code); probes for C-logs head/master 261222-051232-319669 (A/A), 261222-051235-b9a465 (attribution); fix 1b A2 footprint 261222-015701-9d7f34, 261222-015704-6c35fa (failed: abx.sh made no per-arm directory; nothing measured), attribution 261222-015715-ff02e5, gate 261222-015717-2c7dbc (passed). Fix 1a at 417c9252a: 261222-010727-e7a0fd (test, passed), 261222-010732-5d23bd (mutant, failed as it
must), 261222-010759-e0bf87 (C-wiki 1.067), 261222-010803-b9745b (C-logs 0.744), A3 261222-010807-54b702,
261222-010812-1c4611, 261222-010816-311492, 261222-010820-fb587c (superseded, left to run). Earlier: 261221-233258-a93591 (exit 124: CPU speed limit 68%, rows informative), 261221-233306-7c837f and
261221-233307-dc6b30 (skipped behind it), 261221-235858-1de0e0 (attribution, exit 0).

## Result

<When the round's jobs pass: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Rulings I made

- No StrataDocument change this round: its best in-set saving (exact sizing, ~11 MiB) cannot close 17 MiB and needs
  a handler hook; spent no experiment on it.
- The coordinator's note on a93591 said it hit the 30-minute cap; its log shows the 5 rounds finished in 241.6 s and
  quiet invalidated it for the CPU speed limit. Kept 5 rounds in one ~4-minute job (8701e5 passed).
- Fix 1 frees the parsed body in the run's chore rather than at the prepare: an object prepared in a round can be
  prepared again (a schema change earlier in the round, a refused offer, a schema that gained a script), so its body
  is needed until it is accepted; a body chunk holds a few objects, so the run's end comes soon. The update path
  (prepared on the loop) frees its one body on the loop, beside its loop-run prepare.
- A3 compares head with master (abfd7c7ea) in the same jobs, each against the same X run, so a class's change is
  attributed to fix 1 or to master; C-logs at 5 latency runs (not the driver's 10) to fit one round in a 10-minute
  strict job.
- Session: a subagent of the lead, not a titled session of its own.
