# indexing-throughput: journal history

Doing entries trimmed from the journal, oldest first.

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


- T3 measured (exclusive, 5 rounds, both arms as S): A/B a5a81a C-logs 21,780 against T2 18,760 docs/s (1.161,
  A/A 885206 1.004), CPU-s/1k 0.117 / 0.113 (1.035, A/A 1.014); fbf2d0 C-wiki 9,731 / 8,325 (1.169, A/A b93e92 0.983),
  CPU 0.2245 / 0.2215 (1.014, A/A 0.998). Short of the plan's 1.41x / 1.29x. Mutant b112f6 killed (FAIL
  test_indexing_restructure_turn.cc:409 `reported`). T2 rows from probes 0103b1 / 4ac0e0 (1.466 / 1.257; CPU not
  captured; T3's X arm gives T2's). Rows: docs/perf/indexing-restructure.md "indexing-throughput T2", "T3"; note in
  docs/mechanisms/indexing-pipeline.md "The write turn of a RESTORE slice".


- 84561c killed (FAIL test_indexing_restructure_turn.cc:409 `reported`, `cancelled` run alone); TSan b653ab passed
  (459 checks, no report). Every T3 job has ended. Branch pushed at Xapiand:b770b51fb.


- msg-1 (lead, T2 approved; shard.cc and pool.h in the set): done; T2 is Xapiand:b0ed1f27c, measured above and in
  docs/perf/indexing-restructure.md.

- msg-3 (lead: T3 lands as measured; profile it, rank the next step): master merged (Xapiand:1be5ac975, records-view).
  Profile 261223-033350-0782d5 (strict, prof.sh, T1's method) at the merge: C-logs 20,685 / 21,365 docs/s, request
  p50 181 ms. The turn now holds about 57% of the wall (T1: 93%): apply on JC02 22.1%, the commit's F_FULLFSYNC
  14.0% (one per request), log F_FULLFSYNC 5.2%, JL 3.5%, ordering 3.5%, encode 33.6% busy on 4 workers (about 8.4%
  wall). The load is now latency-bound per request (4 x 1,000 / 0.181 s = 22,100). Rank, with upper bounds: apply
  after the turn 1.28x, commit fsync 1.16x (both change visibility/ordering or durability: design checks, the
  lead's); option 2 up to 1.09x (identical bytes, order, durability); A3 and the UUID/get_node mutexes off the turn
  (CPU, latency). Rows: docs/perf/indexing-restructure.md "What the turn holds after T3".

- T4 plan (option 2, buildable without a stop: no log byte, entry order or durability changes):
  - Mechanism: `write_document`'s batched path, before `take_turn`, runs `finalise_write` with a predicted
    `_version` of 1 and `command_write` on a copy of the request's document, off the turn, on the request's own
    worker; the ordering pass compares the turn's decided version (and the issued `_id`, for integer-id indexes)
    with the prediction; on a match it keeps the pre-encoded bytes, on a miss it falls back to T3's deferred encode
    for that write. C-logs and C-wiki RESTOREs of new keys all hit.
  - Identical: the same functions on the same inputs (the prediction is used only when equal to the decision).
    The docid is set in the turn: `command_write`'s output must not depend on it, or the docid is patched where
    the entry encodes it; check this first (T3's tap clears the docid: it is in the bytes).
  - Expected: up to 1.09x C-logs docs/s, less on this latency-bound load; CPU per document about the same.
  - Proof as T3: `entries` gains a fourth arm (pre-encoded) on keys, numeric ids, replaces (all misses) and both
    corpora; a hit/miss count per RESTORE as a value test; a mutant that keeps a mispredicted encode (replaces
    must fail `entries`); exclusive A/B against T3 with A/A, 5 rounds, both corpora.

- msg-4 (lead: step 2 is strata's group-commit-flush quest, step 1 waits for it; build T4 option 2, then T5 if the
  profile still shows the two mutexes; not ready for review: A3, A5, A6 remain): T4 built as below; T5 follows its
  profile. The Blocked-on design checks are ruled, so that section is cleared.

- T4 check first (the plan's docid question): the docid prepare decides is not in `command_write`'s document bytes.
  `CommandWrite::did`/`key`/`expected` are the command's own fields (encode_entry, in the batching chore);
  `StrataDocument::serialize` holds format, version, key, key wdf, data, values, fields. The bytes' turn inputs are
  the version (stamp, the version slot, and `_version` in the record: Schema::index always gives the record a `_version`
  placeholder) and the key (set by Schema::index already). The stamp is the engine's (`StrataDocument::stamp`, not in
  `engine::Document::Native`; src/engine/strata is outside the set), so the speculation is the record, not the serialize:
  `finalise_write` is 22.0% of the encode's 33.6% busy (zstd 10.3% within it), `command_write` 5.0% stays in the turn.

- T4 code: `finalise_write` = `finalised_record(Data&, version)` + `finalise_with(doc, record)`. `speculate()` (shard.cc)
  runs before `restore_slice` takes the turn, in K chores like the encode: for each write from `at` with no placed
  docid, not NEW_NUMERIC_KEY and naming no stored blob, the record finalised at version 1; the docs are not touched.
  The encode chore keeps it when prepare decided version 1 (`speculated_hits`), else finalises as T3 (`speculated_misses`).
  A failed write or chore is left unspeculated. Seam `ShardEndpoint::speculate` (on). Tests: a fourth `entries` arm
  ("speculated, 4 chores") on all inputs plus a new key written twice in one RESTORE (`NEW_TWICE`); `guess` counts
  kept/redone: 300 new 300/0; 200 replaces + 100 new + e1 twice 102/200 (a one-shard index places nothing, so its
  replaces are the misses; prepare decides version 1 for both e1 writes, as T3 did, and e1 lands at 2); issued ids 0/0;
  off 0. Local (quiet light, build-t2): all turn tests pass, 4 arms identical (keys 604, numeric 602, C-logs 2,000,
  C-wiki 2,000 writes); guess 14 checks.

- T4 jobs at Xapiand:ae14bbd6d: turn tests 261223-041557-163dcf (A4, both corpora); mutant M1 261223-041559-e9b510
  (version check dropped: replaces keep a version-1 record, `entries` must fail); mutant M2 261223-041601-3fdef7
  (issued-id writes speculated: the record misses its issued `_id`, `entries` must fail); TSan 261223-041603-ec2f02
  (--cpus 4); suite 261223-041605-cc0bb0 (campaign verify). Exclusive, S = T4, X = T3 at Xapiand:55f81c9ad (T3 with
  master merged, T4's parent), 5 rounds, both arms as S, out the home's .scratch/xapiand/indexing-throughput/ab-t4/:
  A/B C-logs 261223-041623-a6dd25, C-wiki 261223-041624-041a4a; A/A C-logs 261223-041625-e9f66a, C-wiki
  261223-041626-652549. Profile 261223-041641-01c0ff (strict, prof.sh, out prof-t4/). An invalid (exit 124) strict or
  exclusive round is rerun once.

- msg-2 (lead: T3 option 1 approved with conditions; merge master, build it): done in T3 (Xapiand:9bf6c55c5, master
  merged at c5fc7a941); its conditions' jobs are in the history (76d84a, ad87c0, b112f6, 84561c, b653ab, a5a81a,
  fbf2d0, 885206, b93e92).

- msg-5 (lead: why does each RESTORE checkpoint, when the journal is the WAL?): every ending RESTORE calls
  `indexer->commit()` (src/server/search_views.cc:2343; :2386 after a failure), opened with DB_DISABLE_AUTOCOMMIT
  (:2278): DocIndexer::commit (handler.cc:3815), ShardEndpoint::commit (shard.cc:631), commit_group,
  checkpoint(*group_) (shard.cc:703), its sync_and_commit. The driver sends `?commit` on its last batch only
  (harness/loadtest.py), so the checkpoint is implicit: a Xapian-era closing commit. An acknowledged write is durable
  through the log (answer.hh:18; replay past the checkpoint), and LogFull checkpoints on its own
  (shard_group.cc:1026-1042). Design note S7 drafted (drop the implicit commit when `?commit` is absent; the autocommit
  covers it; crash test with SIGKILL before the autocommit, both ack levels, a mutant): the worktree's
  .scratch/indexing-throughput/s7-restore-checkpoint.md, for the lead's check. It goes into docs/design/
  indexing-pipeline.md with the T4 rows, so the queued A4 jobs keep counting; src/server/search_views.cc would join
  the set. No turn is released early, so B2's hazards are not touched.


- msg-6 (lead: S7 approved with three conditions; build it on the branch): building S7 below, after T4's rows and
  revert. T4's TSan 261223-041603-ec2f02 and suite 261223-041605-cc0bb0 ran (or run) at Xapiand:ae14bbd6d, code now
  reverted: moot, not waited on and not cited.

- T4 measured loser (lead's Decision 2026-12-23): rows in docs/perf/indexing-restructure.md ("indexing-throughput
  T4"): C-logs 1.006 docs/s, 1.005 CPU/1k, 0.989 peak (A/A e9f66a 1.020, 0.969, 0.962); C-wiki 1.031, 1.078, 1.023
  (A/A 652549 1.010, 0.997, 0.972). Code reverted with `git revert` of Xapiand:ae14bbd6d (no fixups followed it):
  src/ is T3's (55f81c9ad) again. Kept: `entries`'s input of a new key written twice in one RESTORE (it tests T3's
  prepare); dropped: the speculated arm and `guess` (T4 only). Local: turn tests 459 checks pass (quiet light).

- T5 plan from profile 261223-041641-01c0ff (perf doc, T4 section): `UUIDGenerator`'s mutex and `Node::get_node`'s
  still show on C-logs only (C-wiki names its ids): 76 busy + 203 waiting and 26 + 69 samples, about 1.2% and 0.4%
  of request time. Expected gain at most about 1.016x C-logs docs/s, 0 on C-wiki, 0.5% CPU: below the A/A's noise.
  Plan: a per-thread UUID generator state (cuuid_v6 node and clock sequence per worker, no shared mutex) and the
  local node read once per request (an atomic shared pointer load instead of `get_node`'s lock). Built only after
  S7 and only if S7's profile raises their share; otherwise it joins A3's allocation work as CPU per document.


- S7 code: `restore_database_view` closes with the checkpoint only for `?commit` or a refresh level (`closing`), else
  opens without DB_DISABLE_AUTOCOMMIT; `DocIndexer::commit` writes what is pending and checkpoints only with the
  autocommit off. `ShardEndpoint::group_checkpoints` counts commit_group's checkpoints (tests). `Groups::set_journal_io`
  puts the journal host on another IO (faultfs). Design section "S7" in docs/design/indexing-pipeline.md (the draft
  in .scratch is gone) with the per-platform table. Verified on T3's profile: `sync_and_commit` calls
  `PosixIO::flush_device` twice (F_FULLFSYNC, 985 samples); `settle` is an ordering point only on one device.
  Tests: tests/test_indexing_restructure_crash.cc (`survive`: full and Linux arms, all 250 acknowledged writes past
  the checkpoint at their versions, both ack levels; `prefix`: macOS plain, an ordered prefix, count reported);
  turn test `closing` and `failed`. CMakeLists.txt links faultlab into the crash test.


- S7 local (quiet light, build-t2) at Xapiand:aa02789cc: crash test 10,610 checks pass: full and Linux arms 250 of 250
  acknowledged writes past the checkpoint survive at their versions, ack=quorum and ack=none; macOS plain 0 of 250
  (barrier-synced, flushed by nothing before the cut: the table's honest row), the checkpoint whole. Turn tests 481
  checks pass, `closing` and `failed` included (`failed`: 1 checkpoint by the answer, from the stale index's
  replacement after the seam's failed write).


- S7 jobs at Xapiand:2f2e8cf60: turn tests 261223-063750-66b12e (A4, both corpora, closing, failed); crash test
  261223-063753-071bd3; M-replay 261223-063756-978de9 (`survive` must FAIL); M-close 261223-063759-bf119c (`closing`
  must FAIL); TSan 261223-063801-0b4fee (turn + crash, --cpus 4); suite 261223-063804-7a5905 (campaign verify).
  Exclusive, S = S7, X = T3 (Xapiand:55f81c9ad), 5 rounds, in-set harness, out the home's
  .scratch/xapiand/indexing-throughput/ab-s7/: A/B C-logs 261223-063814-70228d, C-wiki 261223-063815-1fc3d0; A/A
  C-logs 261223-063817-f00e56, C-wiki 261223-063818-13f9d1. An invalid (exit 124) round is rerun once.


- S7 results (lead's step, 2026-12-23): exclusive A/B against T3 (Xapiand:55f81c9ad): C-logs 261223-074624-eb3a74
  (valid rerun of 70228d, which hit the CPU limit, exit 124) docs/s 1.228, CPU/1k 0.965, peak 1.335 (A/A f00e56
  1.013, 0.986, 0.968); C-wiki 1fc3d0 1.087, 0.994, 1.114 (A/A 13f9d1 1.007, 1.000, 1.006). Code jobs: turn tests
  66b12e passed, suite 7a5905 passed, crash test 071bd3 passed (survive 250/250 full and Linux at both acks; macOS
  plain 0/250 with the checkpoint whole; 10,610 checks).

- S7 peak, first read of the footprint timelines (100 Hz, eb3a74 r1-r5): the peak is a transient 0.30-0.35 s after
  the load starts in every round of both arms (S 145 MiB at 2.02 s, X 108 MiB); both jump 10 -> 90 MiB in the
  load's first 30 ms; S then climbs to its peak and drops at 2.04 s, then sawtooths every ~0.3 s at lower crests
  (119, 101, 96 MiB) and settles near 80 MiB, under X's 95-100 MiB at 3-4 s. The bound I read in the code: the
  group log's pressure checkpoint (shard_group.cc:1053, `pressed()`: LOG_BYTES / 2 = 8 MiB placed or 32,768
  entries, per shard, every in-turn proposal, PUT and RESTORE alike); no strata buffer budget is configured
  (engine/strata/shard.cc `index_options`: no `budget`, `buffer_share` unlimited), and the autocommit debounce is
  1 s (busy 3 s, forced 8-10 s), so within a run the log's bound is what cuts. Breakdown queued: 261223-082301-63f097
  (MallocStackLogging, the high-water mark's live allocations, S7 and T3 on C-logs 200000, light).


- S7 peak named (perf doc, "indexing-throughput S7"): heap at the high-water mark, job 261223-091833-aef7cf
  (63f097 failed on relative binary paths, rerun as aef7cf): S7 - T3 = write buffer +9.7 MiB, consensus log
  +3.4 MiB, merges +3.0, the rest -0.3 (full MSL slows the server 40-80x, so composition, not size). Bound: the
  log's pressure checkpoint, 8 MiB placed per shard (or 32,768 entries), PUT and RESTORE alike; about 30 MiB
  per written shard at the cut (the 38 MiB drop at the first cut); scales with shards written at once, not
  RESTORE size. So lead's step 2's condition (unbounded or RESTORE-sized) does not hold; the trade is stated.

- Probe of the bound (causal check and the trade's slope): commit Xapiand:68add0d80 on branch
  probe/indexing-throughput/log-quarter (never landed; `log_bytes_(LOG_BYTES / 4)`: pressure at 2 MiB), exclusive
  against T3, 5 rounds: A/B C-logs 261223-095114-9415e7, C-wiki 261223-095117-446ce8; A/A C-logs
  261223-095120-0b9b07, C-wiki 261223-095122-0ff9d0.


- Probe measured, a loser as a setting, a proof as a cause (perf doc, "The bound's probe"): C-logs 0.987 docs/s,
  1.030 CPU/1k, 1.114 peak (A/A 0b9b07 0.996, 1.008, 0.965); C-wiki 0.907, 1.091, 0.912 (A/A 0ff9d0 0.972, 1.006,
  0.967). The peak tracks the pressure point (C-logs extra 36.4 -> 12.6 MiB); so does the checkpoint rate, and
  with it T3's throughput. No pressure point keeps both; the trade is stated at 8 MiB. Branch
  probe/indexing-throughput/log-quarter is the probe's only home (the lead may delete it).


- S7 evidence rerun at Xapiand:917da32c5 (the docs and hwm_buckets.py count as the set's code): T2 turn test
  261223-105601-58e17f, suite 261223-105601-aacd25 (027dae's and 7a5905's), turn tests 261223-105602-1085a3, crash
  test 261223-105602-cef47c, TSan 261223-105602-2cf8c8; mutants (--fails-without, --for A6) M-replay
  261223-105612-79ca14, M-close 261223-105615-9ddfec.


- Master merged (Xapiand:ef3d3113e, clean, 35 files, none in src/database or src/engine). Profile at S7 queued at
  ef3d3113e, out the home's .scratch/xapiand/indexing-throughput/: counts (light) S7 261223-114651-4bf78f
  (counts-s7), master fda5726eb 261223-114700-822810 (counts-master, A3's baseline); prof.sh (strict)
  261223-114711-7a865f (prof-s7); S7 against X (exclusive, 5 rounds, sx-s7) C-logs 261223-114712-384506, C-wiki
  261223-114714-7ed86f (after 384506).


- Profile at S7 measured (perf doc, "the profile at S7 and the ranked plan"): S/X docs/s 3.445 C-logs (384506), 4.256
  C-wiki (7ed86f), CPU 0.451 / 0.374 of X's: 2x holds on macOS. Allocations per doc: master 295.2 / 455.3 (822810,
  A3's baseline; 5x = 59.0 / 91.1), S7 278.3 / 418.4 (4bf78f). CPU (7a865f): MsgPack map index 10.8% + teardown 8.0%
  of C-logs busy; JC02 apply 11.4% (its allocation/free ~4.2%); finalise_write's tree 4.1%; UUID + get_node 0.7% busy,
  3.0% of request time. Load latency-bound: a request's CPU is 78% of its latency.

- F1 built (Xapiand:d5c831e67): finalise_write splices `_version` into the packed object (shortest uint, as the packer
  writes it); objects the tree would rewrite (repeated or non-string keys, non-shortest forms, float32, bin, ext)
  take the tree. `seam_finalise_tree` forces the tree; the turn test's entries gain that arm, byte-compared with the
  patched arms over keys, numeric ids, a key written by 300 RESTOREs and both corpora. Local (quiet light, build-t2):
  `entries` 1,259 checks pass, every arm identical (versions 300 writes, logs and wiki 2,000 each).


- F1 jobs at Xapiand:89e543902: turn tests 261223-124222-9746d6 (A4, both corpora); mutant 261223-124224-d4fb19
  (`pack_fix_uint64`, `entries` must FAIL); TSan 261223-124227-2b85f0; suite 261223-124229-07a710 (campaign verify);
  counts 261223-124242-6f6203 (counts-f1). Exclusive, S = F1, X = S7 merged (Xapiand:ef3d3113e), 5 rounds, out the
  home's .scratch/xapiand/indexing-throughput/ab-f1, chained: A/B C-logs 261223-124243-3df372, C-wiki
  261223-124244-a7edd9; A/A C-logs 261223-124246-194913, C-wiki 261223-124247-02325a.

- F1 results (all passed): turn tests 9746d6, mutant d4fb19 killed (test_indexing_restructure_turn.cc:349), TSan
  2b85f0, suite 07a710. A/B against S7 merged: C-logs 3df372 docs/s 1.007, CPU/1k 0.978, peak 0.984 (A/A 194913 1.005,
  0.999, 0.983); C-wiki a7edd9 0.994, 0.993, 1.027 (A/A 02325a 0.998, 0.999, 0.952). Counts 6f6203: 250.7 / 396.6
  allocations per document (S7 278.3 / 418.4). Rows in the perf doc, "indexing-throughput F1".

- CI at 6c9e8a348 (run 51409928867): (1) async check: shard.cc's entry-mutex row covered 7 hits for 6. The new hit is
  T3's `seam_tap_mtx` (shard.cc:1620, the identity seam's tap): taken only while `seam_tap` is set (tests), in a slice's
  flush chore on a WorkPool worker, around the push_backs of one command's writes. It cannot block a reactor. A
  lock-free shape (a per-endpoint vector under the turn) still needs a lock for the test thread's read, so it got its
  own row (harness/async_allowlist.tsv, before row 35). harness/** is closing-benchmark's set: the row is on this
  branch for the lead to widen. Local `async_check.sh --strict` and `--strict --owed`: 0 unclassified, exit 0.
  (2) Unit tests under TSan: test_indexing_restructure_crash aborted in `prefix` plain_macos ack=none, strata
  owner.hh:55 owner_break (assert, `what` not printed). The 3 earlier CI runs with the crash test passed TSan (1 in 4).
  No local repro: 8 runs with asserts (RelWithDebInfo ASSERTS=ON) and 20 under the slot's macOS TSan build all pass.
  The test now sets TSan's handle_abort=1, so a recurrence prints the aborting stack (checked on a small asserting
  program). See Blocked on.


## Evidence, earlier steps

T3 jobs at Xapiand:96b64deb4: turn tests 261222-235535-76d84a passed; mutant 261222-235537-ad87c0 killed;
mutant 261222-235543-84561c killed; TSan 261222-235554-b653ab passed; suite 261222-235556-832b56
passed. Exclusive at Xapiand:4cc0fdab7, all measured: A/B 261223-023454-a5a81a (C-logs), 261223-023455-fbf2d0 (C-wiki);
A/A 261223-023456-885206 (C-logs), 261223-023458-b93e92 (C-wiki). Mutant 261222-235540-b112f6 killed. Dry round 261223-022157-aa187e passed; a30a55 failed
(no 5,000 sample).

T4 step evidence (exclusive, S = T4, X = Xapiand:55f81c9ad), measured, in the perf doc: A/B 261223-041623-a6dd25
(C-logs), 261223-041624-041a4a (C-wiki); A/A 261223-041625-e9f66a, 261223-041626-652549; profile 261223-041641-01c0ff.
T4 code jobs at Xapiand:ae14bbd6d, moot after the revert: 163dcf, e9b510, 3fdef7, ec2f02, cc0bb0.

Step evidence (cited by suffix in docs/perf/indexing-restructure.md, never A6's row): T2 turn test 7c6673 passed;
mutant a39fa6 failed as it must (802 reads for 400 writes, the check `taken <= 8`); suite 027dae passed; A/B 5529ec
(C-logs) running; probes 0103b1, 4ac0e0. Cancelled by the head move, not rerun (lead): 74f737, daed1c, 9e43ba. My
requeues of those (8204c9, 8a1fa4, 9f5e46) and the T3 A/Bs that waited on them (a18451, 8a6839, 4f8897, 3aa1b1) I
cancelled on the lead's word; 0ab502, 90701f, 9ce98e, 4bbaf5 were skipped for the same reason. T3: as in Next 2.

- A5 (Xapiand:2760c2fb1): the prerequisite is met (cluster landed; Decision 2026-12-22). Documents for different
  shards already index concurrently on master: a RESTORE's apply runs `min(n_shards, workers / 2)` children, each
  holding one shard's turn (handler.cc:3349-3397, since Xapiand:3c3cf24c4); test_loop_yield's
  `test_a_restore_prepares_and_writes_its_objects_off_its_loop` checks peak children > 1 at 5 shards (local: 5 at
  once). Built: the crash test's `shards` arm, two indexes written from two threads at once on one pool and journal
  host, power cut, reopen: 500 of 500 acknowledged writes past the checkpoint survive at their versions, each shard's
  order and checkpoint whole, ack=quorum and ack=none (local asserts build: 9,216 checks pass). Jobs at
  Xapiand:5f37f5c1a: crash test 261223-152158-9ded3f; TSan (crash test + loop_yield restore) 261223-152200-0e8a1c;
  mutant 261223-152203-9c37f4 (n_kids 1: loop_yield's peak check must FAIL, --fails-without); suite
  261223-152205-0bfcc8 (campaign verify --for A4,A5).

- A6 final table at Xapiand:f86ba3cdb (the head under review), against master's merge-base Xapiand:fda5726eb.
  macOS (exclusive, 5 rounds, S X X S, speed-floor's driver; drivers in the home's .scratch/xapiand/indexing-throughput:
  ab.sh, sx.sh; dry run at 1,000 docs passed, a6/dry-mac.log): ab logs 261223-180317-00f6b4, aa logs
  261223-180320-69c646, sx logs 261223-180323-09f2bf, ab wiki 261223-180327-c2245b, aa wiki 261223-180332-7e5eac, sx
  wiki 261223-180335-a48981; outputs a6/mac (ab, aa) and a6/mac-sx. Linux (document-gate's VM, D105; driver
  a6/linux/job.sh, guest dir ~/it, memory-floor-linux's recipe with arms S, B = merge-base, X = its ~/mf/build-X and A
  = S again, S B X A in odd rounds, A X B S in even): VM builds 261223-180059-dfdc66 (S), 261223-180105-8e8737 (B),
  light, chained. Dry run 261223-180449-89d0db (light probe, `job.sh measure logs 1000 1`, after the B build), then
  ten exclusive measure jobs after it, rows in a6/linux/out/CORPUS-LIMIT-rK/rows.tsv (docs/s, CPU per 1,000 docs,
  cgroup cpu.stat us per doc, memory.peak, anon/file maxima, disk bytes): logs r1 261223-180453-afe0a5, wiki r1
  261223-180456-9a6f3b, logs r2 261223-180459-f5bcfb, wiki r2 261223-180502-206ae9, logs r3 261223-180505-2eb7b0,
  wiki r3 261223-180508-23fd25, logs r4 261223-180511-e4b372, wiki r4 261223-180515-642b15, logs r5
  261223-180518-a1986c, wiki r5 261223-180522-a21ed2. A failed dry run skips them: fix a6/linux/vm/ (not part of the
  jobs' identity; job.sh is) and resubmit.



## Rulings, T2-T4

- T4: the speculation is the record (`finalised_record`), not the whole `command_write`: the serialize needs the
  engine's stamp (`StrataDocument::stamp`), which `engine::Document::Native` does not offer and src/engine/strata is
  outside the set. It moves `finalise_write` (22.0% of the encode's 33.6% busy) off the turn; `command_write` (5.0%)
  stays in the turn's encode chores.
- T4: speculated are writes with no placed docid, not NEW_NUMERIC_KEY, naming no stored blob: the turn changes no
  other write's record before finalising it (issue_id, stage_blobs), so the version is the one input compared in the
  turn. The stored-blob guard has no mutant: no RESTORE test input names a stored blob.
- T4: the A/B baseline is Xapiand:55f81c9ad (T3 with master merged, T4's parent), not 9bf6c55c5, so master's merge
  is in both arms.

- T3: K = min(4, n/32 rounded up), contiguous runs; one batching chore after the encode. If the batching chore fails,
  every encoded write fails with its error and no command is proposed; the trailing id counter still logs the ids.
- T3: `entries` compares each batched write encoded alone with its docid cleared, not whole entries (whose bounds
  and prepare's docids follow the slices' timing: an A/A of one arm differs there).
- T2: a term moved since the turn's ready point fails the slice's writes with NotLeader, unproposed, as a refusal
  at the proposal would; the ready point runs again at the next turn's `ensure_ready()`.
- T2: the per-turn flag is cleared before the proposals, so only the prepare's writes skip the check.

## Messages, T3-S7

- msg-2 (T3 option 1 with conditions): done in T3 (Xapiand:9bf6c55c5, master merged); rows in the perf doc's T3 section.
- msg-4 (design checks ruled; build T4, T5 if the mutexes show): T4 built, measured a loser and reverted (Decision
  2026-12-23); T5 planned above, built only if S7's profile raises the mutexes' share.
- msg-5 (why each RESTORE checkpoints when the journal is the WAL): answered by S7's design section in
  docs/design/indexing-pipeline.md (the Xapian path's closing commit) and built as S7 after the lead's check.

## Blocked on, A6 Linux host (acted on)

3. Lead (A6's Linux half, information): there is a Linux host for us: document-gate's Ubuntu 24.04 qemu VM (D105,
   `~/.scratch/vm-document-gate/vm.sh linux`, 4 vCPUs, hvf, virtio disk cache=none), used by memory-floor-linux
   (docs/perf/memory-floor.md, "Linux: cgroup v2 memory.peak"; scripts in the home's
   .scratch/xapiand/memory-floor-linux/: job.sh build|measure, one exclusive host job per round, VM stopped on every
   exit). Not Detent's (18762/18763) or strata's (18772/18774). Plan: adapt job.sh to S = the landing head, X =
   speed-floor's X, rounds 1-5 alternated, plus an S-against-S A/A, recording docs/s, CPU per document (the cgroup's
   cpu.stat usage_usec over documents), memory.peak and index bytes; one build job (light, long: -j2 in the 6 GiB VM),
   then one exclusive job per round (under 30 min). Its numbers are a VM's, stated as such (memory-floor-linux found
   S at 0.645 of X on C-logs there, a virtio disk miss not investigated).
- Fix round 1 (correctness review C1-C6), code at Xapiand:d3ba2eb3a. C1: the seam adds one to the term the slice's
  leadership read answers (shard.cc restore_slice), so `lead.term != entry.ready_term_` is what fails it; `moved`'s
  checks unchanged. Locally: `moved` passes at the fix (6 checks); the mutant without the compare fails it (2 of 6:
  the reply and the count). C5: apply_slice schedules the autocommit before rethrowing a cut. C3: the S7 table and
  its proof paragraph state macOS plain as measured (0 of 250 kept). C6: the three .scratch harness edits were
  formatter-only reflows (88 columns), reverted; lapsed mutants resubmitted at the head (below). The local commit
  moved the quest head and the tool cancelled the reviewer's probe 0e824c (and A6's queued jobs): resubmitted at the
  head (below); A6's are the lead's.


S7 step evidence at Xapiand:917da32c5 (all passed or killed): T2 turn test 261223-105601-58e17f, crash test
261223-105602-cef47c, M-replay 261223-105612-79ca14 and M-close 261223-105615-9ddfec killed (--for A6, step evidence).
Earlier at Xapiand:2f2e8cf60: crash test 261223-063753-071bd3 passed (10,610 checks); M-replay
261223-063756-978de9 killed (`survive`: 0 of 250 at full and Linux, 4 of 6,008 checks failed); M-close
261223-063759-bf119c killed (`closing`: group_checkpoints moved, 2 of 16 failed).

## Result, T1-T3

T1 (docs/perf/indexing-restructure.md, "indexing-throughput T1"): S/X docs/s 1.575 on C-logs and 2.832 on C-wiki
(exclusive, 5 rounds, b35464 and 9f2fc2), CPU per document 0.588 and 0.430 of X's; C-logs short of 2x by 27% while
using under 2 of 16 threads. open_for: forwarding changes neither concurrency (at most 2 background items, one build,
never at the slot cap) nor docs/s at 16, 8 or 4 workers (0ef2a2, 1be2b8). Ranked steps: the serial stage capping
C-logs first; allocation churn, one encode, builds and merges, open_for after it. Other jobs examined: 414319 (build
and smoke, passed); 4e8cb4 and 29353f failed in the harness (`closing_floor` not on the profiler's path), requeued as
17372c and a132a6.

T2 and T3 (docs/perf/indexing-restructure.md; docs/mechanisms/indexing-pipeline.md): one leadership check per turn
1.466x C-logs, 1.257x C-wiki docs/s (strict probes 0103b1, 4ac0e0); the slice's encode in K parallel chores 1.161x
and 1.169x over T2 (exclusive a5a81a, fbf2d0; A/A 885206 1.004, b93e92 0.983), CPU per document +3.5% / +1.4%.
Cross-job against X: about 2.69x C-logs, 4.02x C-wiki. Open: T3 short of plan; what the turn holds now.

