# indexing-throughput: journal

State: ready for review
Quest: .campaign/xapiand/quests/indexing-throughput.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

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

## Next

1. T4: local turn tests (all five + guess) and the three mutants locally once; commit, State "ready for review", then
   jobs: turn tests (both corpora), mutants M1 (version check) and M2 (issued-id guard), TSan, the suite, the
   exclusive A/B against T3 (Xapiand:9bf6c55c5) with A/A, both corpora, 5 rounds.
2. Profile at T4 (T1's method); T5 plan for UUIDGenerator's and Node::get_node's mutexes if they still show.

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
| A6 | <no evidence yet: the final table at the landing code, macOS and Linux (Decision 2026-12-22)> |

T3 jobs at Xapiand:96b64deb4: turn tests 261222-235535-76d84a passed; mutant 261222-235537-ad87c0 killed;
mutant 261222-235543-84561c killed; TSan 261222-235554-b653ab passed; suite 261222-235556-832b56
passed. Exclusive at Xapiand:4cc0fdab7, all measured: A/B 261223-023454-a5a81a (C-logs), 261223-023455-fbf2d0 (C-wiki);
A/A 261223-023456-885206 (C-logs), 261223-023458-b93e92 (C-wiki). Mutant 261222-235540-b112f6 killed. Dry round 261223-022157-aa187e passed; a30a55 failed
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

T2 and T3 (docs/perf/indexing-restructure.md; docs/mechanisms/indexing-pipeline.md): one leadership check per turn
1.466x C-logs, 1.257x C-wiki docs/s (strict probes 0103b1, 4ac0e0); the slice's encode in K parallel chores 1.161x
and 1.169x over T2 (exclusive a5a81a, fbf2d0; A/A 885206 1.004, b93e92 0.983), CPU per document +3.5% / +1.4%.
Cross-job against X: about 2.69x C-logs, 4.02x C-wiki. Open: T3 short of plan; what the turn holds now.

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
