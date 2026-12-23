# indexing-throughput: journal

State: waiting on jobs 261223-023454-a5a81a 261223-023455-fbf2d0 261223-023456-885206 261223-023458-b93e92 261222-235540-b112f6 261222-235543-84561c 261222-235554-b653ab
Quest: .campaign/xapiand/quests/indexing-throughput.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- T1 (performance, measurement only) at Xapiand:dcebf9f8f (master + campaign start). Scripts in the home's
  .scratch/xapiand/indexing-throughput/ (sx.sh/run.sh/capture.py/sx_summary.py from memory-floor-wiki, capture
  extended with the server's user+system CPU at the stop; prof.sh and counts.sh over closing_profile.py from
  indexing-restructure, stage list gains `run_build` and `run_merge`; lanes.sh with lanes.patch, a probe of
  PoolExecutor: per-kind item counts, wait and run time, max running, env switches for open_for forwarding and the
  work pool's thread count). Jobs: 414319 build + smoke (light); b35464 S/X C-logs 5 rounds and 9f2fc2 C-wiki
  (exclusive); 4e8cb4 profile (strict); 29353f allocation counts (light); 0ef2a2 / 1be2b8 lane probe C-logs /
  C-wiki (strict, slot xapiand-indexing-throughput-probe).
- open_for from code (strata be39b21bc, workpool 406d2f37c): build_group_ is its own group (index_merge.hh:117);
  work_pool_executor's per_group (1 in pool.cc:742) caps it at one build per index either way; the class only orders
  picks when the background slots (threads - reserve 1) are full. The work pool has hardware_concurrency workers
  (manager.cc:531 passes 0), not --processors.

- T1 rows filled (17372c, a132a6 passed at dcebf9f8f): the serial stage is the index's write turn, not a thread
  (busiest thread JL at 25% running). `Shard::restore_slice` (shard.cc:1355) holds `take_turn` through the slice's
  prepare on one worker and through each proposal's quorum and apply; parts sum to about 93% of C-logs' wall:
  finalise_write's log encoding 16.8%, its zstd 11.0%, per-write leadership() hops 20.4% blocked + 4.6% busy, JL 9.0%,
  log F_FULLFSYNC 4.6%, JC02 apply 13.9%, commit F_FULLFSYNC 7.8%. Allocations: 292.6/doc C-logs, 484.9 C-wiki.
  Re-ranked: one leadership check per turn first, the stored record finished outside the turn second.
- T2 plan, one leadership check per turn:
  - Mechanism: `ensure_ready()` returns at once when the endpoint's current turn already ran it (a turn-scoped flag set
    by `restore_slice` after its own `ensure_ready()`, cleared when the slice's turn ends). Today
    `do_replace_term` and `write_document` each await `leadership()` per write: two schedule_on round trips to the
    group's loop. Only RESTORE's slice sets the flag; single writes keep their check.
  - Identical: documents, ids, terms, index bytes, log entries (no byte is computed differently; only a read of the
    leader term is skipped). Leadership lost mid-slice is still refused at the proposal (propose/propose_entry at a
    non-leader), as a loss between today's last check and the proposal is; to keep a re-election in a new term from
    proposing writes prepared before its ready point, the slice compares `leadership().term` with `ready_term_` once
    before proposing and fails the slice not_leader on a change (one hop per slice, not two per write).
  - Expected (T1 shares): up to 1.33x C-logs docs/s (12,730 to about 16,900, 2x is 16,170), up to 1.19x C-wiki.
    Probe jobs 0103b1 (C-logs) and 4ac0e0 (C-wiki) measure it with an env switch (one_ready.patch), 3 rounds each.
  - Proof: identity by the existing identity checks (tests/test_indexing_restructure*) plus a value test that counts
    `leadership()` calls in one RESTORE slice of N writes (1 with the fix, 2N+1 without: `--fails-without` on it);
    a test that a term change mid-slice fails the slice not_leader; exclusive A/B with A/A beside it, 5 rounds, both
    corpora, at named commits (master merge and the fix).

- msg-1 (lead): T2 approved as planned, shard.cc and pool.h in the set; master merged. T2 code: `ready_in_turn_`
  (pool.h) set by `restore_slice` after its `ensure_ready()`, cleared before the proposals; one `leadership()` term
  comparison before proposing (a moved term fails every batch unproposed with NotLeader and skips the trailing id
  counter command); `ShardEndpoint::leadership_reads` and `seam_term_moves` for tests. Test:
  tests/test_indexing_restructure_turn.cc (reads per N-write RESTORE; a moved term fails the slice unwritten).

- Probes 0103b1 / 4ac0e0 (strict, one_ready.patch env switch, S only, rounds 2-3 per arm; round 1's default line
  missing from the log): C-logs default 12,723 / 12,500, one check per turn 19,090 / 18,653 / 18,557 (about 1.48x);
  C-wiki 6,821 / 6,499 against 8,184 / 7,851 / 8,168 (about 1.22x). Above T1's 1.33x bound on C-logs: the hops'
  far side on JL also shortened the proposals.
- T2 code Xapiand:b0ed1f27c (base for the A/B: the master merge Xapiand:7de01410f). Local turn test (quiet light,
  Release, LTO off): 2 leadership reads for a 400-write RESTORE; a moved term fails the slice unwritten, the next
  RESTORE writes; 11 checks pass.

- 7c6673 passed at Xapiand:d9c80c016 (2 leadership reads for 400 writes; a moved term fails the slice unwritten;
  11 checks). Master merged (Xapiand:b8daa937f: the quest file's A6 Decision).
- T3 plan, the stored record finished outside the write turn. Finding from code (shard.cc:99, index.cc:356-381,
  strata/shard.cc:917-944, handler.cc:3323): the stored record cannot be finished before the turn with identical
  bytes. Every document's record holds `_version: nil` (Schema::index adds it), which `finalise_write` sets to
  prepare's `stored + 1`, read from the index under the turn; a new numeric id (`NEW_NUMERIC_KEY`, all of C-logs:
  its lines carry no `_id`, the closing harness adds one only for an `id_field`, i.e. C-wiki) is issued into `_id`
  under the turn from `id_high_`. zstd compresses the whole record, so neither value can be patched in afterwards.
  A speculative encode before the turn (predict version 1 for a key placement did not find) would hit on C-wiki
  and miss on every C-logs write, the corpus short of 2x.
  - What the turn must decide is cheap: key lookup, docid, version, issued id. What it encodes is not: finalise_write
    (decode, set `_version`, encode, zstd) 21.3% of T1's C-logs wall (2,633 of 12,355 ticks, zstd 1,359) and the
    command's `Document::serialize` 4.8% (597). Mechanism (parallel encode in the turn): the slice's ordering pass
    stays as today but defers the encode: `write_document`'s batched path passes no `finalise` to `eng.prepare`
    and hands back the PreparedWrite, the document and its blobs; then the deferred writes, split into K contiguous
    runs, encode concurrently as K chores of the index's own WorkGroup (width 0: any free worker, under the pool's
    flush cap), each `finalise_write(doc, prepared.result)` then `command_write(prepared, &doc)`; then one pass in
    input order adds them to the RestoreBatcher and closes the commands (as `close` does now), and the proposals run
    as today. `task::when_all` over the K `chores.run` tasks; no new pool or state.
  - Identical by construction: the same two functions on the same inputs, assembled in input order. The deferral only
    moves finalise_write after the engine's `set_key` and `stamp_version`; they touch disjoint fields (finalise:
    `data_` and slot DB_SLOT_SHARDS; stamp: `version_` and slot DB_SLOT_VERSION; set_key: `key_`) and
    `StrataDocument::serialize` reads `values_`, a std::map, in slot order, so the bytes do not depend on the order.
    Ids, docids, versions and the id counter are decided in the ordering pass as now; entries are proposed in the
    same order after the whole prepare, as now, so a crash mid-slice loses or keeps the same entries. Census builds
    count the document before finalise (diagnostic only).
  - Where it can differ (both off the success path): (1) finalise_write throws for write i (bad_alloc; a malformed
    record our own handler never builds): today the write fails before `do_replace_term`'s tail, so an explicit
    numeric key does not raise `id_high_`; deferred, the tail ran, so the slice's carried id counter can be higher
    than today's (never lower: no id is reused); (2) an encode chore cancelled at teardown (IndexChores::cancel_all):
    the slice proposes the encoded prefix up to it (today the cut falls at an ordering chore), and its writes'
    issued ids stay taken, as a failed write's are. Raising the counter only after the encode would change the ids
    later auto-id writes in the same slice get, so it stays in the ordering pass.
  - Expected (T1 shares, after T2's measured 1.48x / 1.22x): the encode is about 39% of C-logs' wall after T2 and
    30% of C-wiki's; at K = 4 the turn keeps a quarter of it: about 1.41x C-logs (about 26,000 docs/s from T2's
    18,700; 2x X is 16,170) and 1.29x C-wiki; at most 1.63x / 1.43x as K grows. CPU per document about the same
    (the same work on other threads, plus K chore hand-offs per slice).
  - Proof: a value test that encodes one RESTORE sub-run both ways (K = 1 serial, today's order, and K = 4) and
    compares every log entry byte for byte, with auto ids, explicit numeric ids, replaces of existing keys and a
    repeated key (the identity tests do not pin entry bytes today); `--fails-without` on a mutant that skips the
    deferred finalise_write (records left raw); the identity tests; the exclusive A/B with A/A, 5 rounds, both
    corpora, at named commits (T2's head and T3's).

- msg-2 (lead, T3 option 1 approved with conditions): master merged (Xapiand's quest-file Decision). Correction to
  the plan: C-logs does not take new numeric ids. Its index has no `_id` type, so Schema::index mints a UUID per
  document outside the turn (index.cc:195-218); only an index whose `_id` is integer, positive or floating issues
  ids under the turn. Option 2 (a speculative encode before the turn) would therefore hit on both corpora on this
  load and miss only on replaces and issued ids. Option 1 stays: it is identical for every write, replaces and
  issued ids included, and needs no prediction. Option 2 goes to the lead only if option 1 measures short.
- T3 code: `DeferredWrite` (shard.cc; declared in pool.h). `do_replace_term` with a deferred write passes no
  `finalise` to prepare, and `write_document` keeps the prepared write and blobs. `restore_slice` runs the ordering
  chores, then `encode_chore` x K (K = min(encode_chores = 4, n/32 rounded up); contiguous runs; `task::when_all` in
  the turn's coroutine, so no loop thread blocks), then one chore that batches in input order and closes the commands.
  Seams for tests: `seam_finalise_in_prepare` (finalise inside prepare, the order before T3),
  `seam_encode_throws_at`, `seam_encode_chore_fails` (throws task::cancelled, which is what a cancelled chore's
  awaiter gets), `seam_tap` (copies every entry). Tests in tests/test_indexing_restructure_turn.cc: `entries`
  checks byte-identical entries across in-prepare, 1 chore and 4 chores, on keys (replaces, a repeated key), numeric
  ids (issued and explicit), and the C-logs and C-wiki first 2,000 lines via XAPIAND_IR_LOGS/WIKI. `throws` and
  `cancelled`: the failed writes are reported, the count drops by the failed ones, every id is written once at
  version 1, and the next RESTORE's ids lie above every id issued before.

- T3 code Xapiand:9bf6c55c5. Local (quiet light, build-t2 Release): turn tests 491 checks pass. `entries` compares
  writes, not whole entries: an A/A of the in-prepare arm showed entry bounds differ between two runs of the same arm
  (590,119 against 707,180 bytes for entry 0 of C-logs: the slices' bounds follow timing), so the tap encodes each
  batched write alone with its docid cleared. Every write matches across the three arms: keys 602, numeric 602,
  C-logs 2,000, C-wiki 2,000.

- A/B harness broken for strata against strata: run.sh hands ab.sh's second binary to closing_floor.py as arm X,
  which it starts with `--solo`; strata's xapiand rejects the flag (exit 109 in 0.6 s). It failed T2's A/B 5529ec and
  T3's e5dd56; the lead cancelled 0d1e81, 413444, cac367. Fix: run.sh takes RUN_AS_S=1 (ab.sh exports it): each arm
  runs as the harness's S with its own capture wrapper and --out, then moves to X's place for sx_summary.py. The jobs
  use the home's .scratch/xapiand/indexing-throughput/ (ab.sh, run.sh, capture.py, sx_summary.py); the committed
  copy is this branch's .scratch/indexing-throughput/harness/.

- Harness fix proved: dry round 261223-022157-aa187e (strict, C-wiki 50,000, 1 round; 5,000 is not a prepared
  sample, a30a55 failed on that) ran both arms: S = T3 9,463 docs/s, X = T2 8,095 (1.169), CPU-s/1k 0.2215 / 0.2208.
  T3 jobs: turn tests 76d84a passed (491 checks, both corpora); mutant ad87c0 killed (8 FAIL at
  test_indexing_restructure_turn.cc:343, `entries`). Exclusive at Xapiand:4cc0fdab7 (src as 9bf6c55c5), 5 rounds,
  S = T3, X = T2 d9c80c016, out the home's .scratch/xapiand/indexing-throughput/ab-t3/: A/B C-logs a5a81a, C-wiki
  fbf2d0; A/A C-logs 885206, C-wiki b93e92.

## Next

1. T2 (step evidence, cited by suffix): 7c6673 passed, a39fa6 killed (802 reads), suite 027dae passed at
   Xapiand:d9c80c016; A/B C-logs 5529ec running. 74f737, daed1c and 9e43ba were cancelled by the tool when the T3
   commit moved the head. On the lead's word they are not rerun: T2's rows are the strict probes 0103b1 / 4ac0e0
   plus 5529ec. When 5529ec ends: T2's rows in docs/perf/indexing-restructure.md (S and X docs/s, CPU per doc, both
   corpora from the probes, the A/B on C-logs).
2. T3 jobs at Xapiand:96b64deb4 (code 9bf6c55c5): turn tests 76d84a (--for A4, both corpora); mutants with
   --fails-without: ad87c0 (deferred finalise skipped: `entries` must fail), b112f6 (a throwing encode's error
   dropped: `throws`), 84561c (a failed chore's error dropped: `cancelled`); TSan b653ab (--cpus 4); suite 832b56;
   exclusive, after 5529ec, S = T3 against X = T2 (Xapiand:d9c80c016), 5 rounds: A/B C-logs ea6013, C-wiki fe233e;
   A/A C-logs a895d8, C-wiki 78a8ab (outputs in the home's .scratch/xapiand/indexing-throughput/ab-t3/).
   When they end: T3's rows in docs/perf/indexing-restructure.md; a failure is root-caused. No code commit while the
   exclusive jobs are queued (it cancels them); journal-only commits are safe.
3. Afterwards: T3's measured effect against the plan's 1.41x / 1.29x; if it falls short, option 2 (encode before the
   turn, which hits on both corpora: see msg-2) goes to the lead with numbers.

## Blocked on

- Nothing. msg-2 ruled T3 option 1 (it settled the mechanism question below, kept for the record; its C-logs
  premise is corrected under msg-2 in Doing). The record cannot be finished before the turn with identical bytes
  (its `_version` and, on C-logs, its issued `_id` are decided in the turn; zstd covers both). Options: (a) parallel encode in the turn
  (plan above): identical on every success path; differs only in the two failure edges named there (a counter left
  higher, never lower); (b) speculative encode before the turn: identical, but misses every C-logs write; (c) (a)
  with the throwing half (decode) kept serial in the ordering pass: no edge (1), about half the gain. Recommend
  (a). I stop T3 here until the ruling.

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A6 | <no evidence yet: the final table at the landing code, macOS and Linux (Decision 2026-12-22)> |

T3 jobs at Xapiand:96b64deb4: turn tests 261222-235535-76d84a passed; mutant 261222-235537-ad87c0 killed;
queued: mutants 261222-235540-b112f6, 261222-235543-84561c; TSan 261222-235554-b653ab; suite 261222-235556-832b56
passed. Exclusive at Xapiand:4cc0fdab7: A/B 261223-023454-a5a81a (C-logs), 261223-023455-fbf2d0 (C-wiki); A/A
261223-023456-885206 (C-logs), 261223-023458-b93e92 (C-wiki). Dry round 261223-022157-aa187e passed; a30a55 failed
(no 5,000 sample).

Step evidence (cited by suffix in docs/perf/indexing-restructure.md, never A6's row): T2 turn test 7c6673 passed;
mutant a39fa6 failed as it must (802 reads for 400 writes, the check `taken <= 8`); suite 027dae passed; A/B 5529ec
(C-logs) running; probes 0103b1, 4ac0e0. Cancelled by the head move, not rerun (lead): 74f737, daed1c, 9e43ba. My
requeues of those (8204c9, 8a1fa4, 9f5e46) and the T3 A/Bs that waited on them (a18451, 8a6839, 4f8897, 3aa1b1) I
cancelled on the lead's word; 0ab502, 90701f, 9ce98e, 4bbaf5 were skipped for the same reason. T3: as in Next 2.

## Result

T1 (docs/perf/indexing-restructure.md, "indexing-throughput T1"): S/X docs/s 1.575 on C-logs and 2.832 on C-wiki
(exclusive, 5 rounds, b35464 and 9f2fc2), CPU per document 0.588 and 0.430 of X's; C-logs short of 2x by 27% while
using under 2 of 16 threads. open_for: forwarding changes neither concurrency (at most 2 background items, one build,
never at the slot cap) nor docs/s at 16, 8 or 4 workers (0ef2a2, 1be2b8). Ranked steps: the serial stage capping
C-logs first; allocation churn, one encode, builds and merges, open_for after it. Other jobs examined: 414319 (build
and smoke, passed); 4e8cb4 and 29353f failed in the harness (`closing_floor` not on the profiler's path), requeued as
17372c and a132a6.

<When the round's jobs pass: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Rulings I made

- T3: K = min(4, n/32 rounded up), contiguous runs; one batching chore after the encode. If the batching chore fails,
  every encoded write fails with its error and no command is proposed; the trailing id counter still logs the ids.
- T3: `entries` compares each batched write encoded alone with its docid cleared, not whole entries (whose bounds
  and prepare's docids follow the slices' timing: an A/A of one arm differs there).
- T2: a term moved since the turn's ready point fails the slice's writes with NotLeader, unproposed, as a refusal
  at the proposal would; the ready point runs again at the next turn's `ensure_ready()`.
- T2: the per-turn flag is cleared before the proposals, so only the prepare's writes skip the check.
