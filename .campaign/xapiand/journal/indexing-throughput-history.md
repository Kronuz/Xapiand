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


