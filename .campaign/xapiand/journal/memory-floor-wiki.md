# memory-floor-wiki: journal

State: blocked on lead: option 2's pending bound costs C-logs 4-8% indexing and maybe a p99 class; no bound value meets both corpora (options under Blocked on)
Quest: .campaign/xapiand/quests/memory-floor-wiki.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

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

- Step 6 (fresh contributor, 2026-12-22): option 2's jobs all ended. A2 footprint (lead's reading): C-wiki fa7fbe
  head 109.4 / master 144.8 / X 131.9 MiB (head/X 0.829); C-logs c1767a 91.5 / 104.1 / 138.6 (0.660), docs/s
  head/master 0.921. Test ceef20 passed, mutant e5c583 exit 8. Gate dacf41 failed: test_index_delete_http's
  "foreign-schema writers racing a DELETE" ([204, 503]), a PUT path (DocIndexer serves RESTORE only); the same check
  failed at flake-hunt 261217-065318-8f1959 and query-floor 261217-101231-cb65fe: pre-existing, the lead's.
- A3 at option 2 (`a3/c-logs` combined from c-logs-r1..3, reports `a3/c-{logs,wiki}.report.txt`): C-logs p99
  agg_terms/search misses at head (S/X 0.897, head/master 1.284 in 2 of 3 rounds) and meets at master (0.692): a lost
  verdict. C-logs docs/s head/master 0.923 (0.922-0.925; head 13.4-13.6k, master 14.55-14.7k every round; at fix 1b
  1.028): real, the A2 driver's 0.921 agrees, well past the A/A band. C-wiki: no lost verdict (head meets p99
  and/search, term/count where master misses), docs/s 1.027, peak_rss 0.725, but disk_bytes 1.150 (0.586 S/X).
  Hypothesis: the held-bytes bound flushes a 1,000-doc request in several small batches (master: one at close).
  Probe Xapiand:d4fc7bc8e (branch memory-floor-wiki-probe-bound in the scratch mutant worktree, never land): bound
  from `XAPIAND_PROBE_PENDING_BYTES`, a line per flush in `XAPIAND_PROBE_LOG`. `bound.sh` (dry run passed): master and
  the probe at 4, 8, 16 MiB and no bound, load only, 2 rounds, rotating: 261222-082853-3bc990 C-logs,
  261222-082854-04b0be C-wiki (`.scratch/.../bound/<corpus>`).

- Probes done (exit 0). Sweep 3bc990 / 04b0be (load only, 2 rounds; docs/s, flushes per load):
  C-logs master 14,840 / 14,477; 4 MiB 13,384 / 13,482 (595 flushes, 362 lines, 54 KiB data each, 13.0 KiB held a
  line); 8 MiB 13,889 / 13,721 (400); 16 MiB 14,822 / 14,029 (200); none 14,856 / 14,295 (200 = one per request,
  master's shape). C-wiki (18.3 KiB held a doc): 4 MiB 6,937 / 7,008 (222), 8 MiB 7,316 / 7,410 (141), 16 MiB
  7,012 / 7,120 (95), none 7,158 / 7,332 (50), master 7,192 / 7,208: no speed cost. Cause: the flush count (each a
  proposal waiting on the group's syncs, ~3 ms wall each at 4 clients), not the held count. Mid-request flushes
  left 220-223 vs 191 MB disk in 4 of 6 C-wiki runs (A3's disk 1.150). Footprint at 8 vs 16 MiB (abx, 3 rounds,
  `abx/p816`): C-wiki 261222-085432-edc790 8 MiB 116.8 (X 131.2: 0.890), 16 MiB 137.7 (1.050, misses); C-logs
  261222-085433-03be71 8 MiB 110.6, 16 MiB 111.1 (X 135.5), docs/s 14,068 vs 14,605. Perf note: "Fix 2, measured",
  "The bound's flushes cost C-logs 8% of its indexing" (Xapiand:e03090cf7).

## Next

1. The lead's ruling under Blocked on; then the round it picks (code, a test that fails without it, A2 + A3 + gate
   at the new code; the perf note's Fix 2 rows replaced by them).
2. Linux memory.peak: pending (lead); no VM started here.

## Blocked on

Lead: option 2 (Xapiand:e919e09bc, bound 4 MiB per child of held bytes) meets A2 on both corpora (C-wiki head/X
0.829, C-logs 0.660) but costs C-logs indexing 7.7% against master (A3 0.923, every round; A2 0.921) and C-logs p99
`agg_terms`/search loses its D198 verdict (head S/X 0.897, master 0.692; 2 of 3 rounds at 1.28-1.30 head/master,
5 latency runs a round, so possibly noise, but A3 forbids it). The cost is the number of flushes per request (sweep
above). No bound value meets both: 16 MiB restores C-logs (one flush a request) and fails C-wiki (137.7 vs X 131.2);
8 MiB meets C-wiki (0.890) and keeps about 4-6% of the C-logs loss (13.8-14.1k vs 14.6k). Options:
1. Pipeline the flush (recommended): at the bound, start the pending writes' apply and keep preparing; await it only
   at the next bound, before an update of a pending id or any stored read, and at the close (at most two bounds'
   worth held). Hides the syncs' wait that each flush adds in series; keeps 4 MiB (8 in flight). A state machine in
   `DocIndexer::take` (handler.cc, in the set): lifecycle table first, design check, then code; a probe of it on the
   probe branch first to prove the wait is the cost (one C-logs sweep job).
2. Bound 8 MiB: one constant; C-wiki 116.8 MiB (0.890 of X), C-logs still about 5% slower than master; A3 at it decides
   the `agg_terms` class.
3. Keep 4 MiB and accept the loss: docs/s still meets D198 (1.664 S/X against 1.25) but A3 says no class may regress
   past its margin, and `agg_terms` p99 would need an A3 rerun showing it is noise.
Gate dacf41 failed on test_index_delete_http's foreign-schema DELETE race (a PUT path, not DocIndexer), the same
check as flake-hunt 261217-065318-8f1959 and query-floor 261217-101231-cb65fe: pre-existing, the lead's.

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A2 | at 7b894bae8 (code 7ceaf7f21): 261222-052527-ceef20 (test, passed), 261222-052534-fa7fbe (C-wiki head/X 0.829), 261222-052537-c1767a (C-logs head/X 0.660); fails without: 261222-052530-e5c583; Linux: pending (lead) |
| A3 | at 7b894bae8: 261222-052540-dcb1f3 (C-wiki, no verdict lost), 261222-052544-857d1a, 261222-052547-79b579, 261222-052550-04c675 (C-logs: p99 agg_terms/search lost, docs/s 0.923): not met; blocked on the lead's ruling |

Other jobs: probes 261222-082853-3bc990, 261222-082854-04b0be (bound sweep), 261222-085432-edc790, 261222-085433-03be71 (footprint at 8 and 16 MiB); gate 261222-052554-dacf41 (failed: pre-existing test_index_delete_http race), attribution 261222-052552-77c418 (option 2); fix 1b test 261222-015654-9c5e21, mutants 261222-015657-e6c439, 261222-015659-508652 (passed, superseded by option 2's code); probes for C-logs head/master 261222-051232-319669 (A/A), 261222-051235-b9a465 (attribution); fix 1b A2 footprint 261222-015701-9d7f34, 261222-015704-6c35fa (failed: abx.sh made no per-arm directory; nothing measured), attribution 261222-015715-ff02e5, gate 261222-015717-2c7dbc (passed). Fix 1a at 417c9252a: 261222-010727-e7a0fd (test, passed), 261222-010732-5d23bd (mutant, failed as it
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
