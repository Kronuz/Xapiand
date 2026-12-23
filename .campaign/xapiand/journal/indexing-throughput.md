# indexing-throughput: journal

State: waiting on jobs 66b12e 071bd3 978de9 bf119c 0b4fee 7a5905 70228d 1fc3d0 f00e56 13f9d1
Quest: .campaign/xapiand/quests/indexing-throughput.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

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

## Next

1. When S7's jobs end: rows in docs/perf/indexing-restructure.md ("indexing-throughput S7": docs/s, CPU per
   document, peak, A/A beside), the A4 row from 66b12e, 0b4fee, 7a5905; a loser is reverted as T4 was.
2. Then a profile at S7 decides T5 (plan above) against A3's allocation work.

## Blocked on

- Lead: src/server/search_views.cc (held by query-floor-wiki), src/database/handler.{h,cc} (`DocIndexer::commit`
  honors the autocommit flag: `take` is private, so the view cannot write pending alone), CMakeLists.txt (one
  faultlab link line) and src/cluster/groups.{h,cc} (a test seam: the journal host on another IO, a test's faultfs,
  as DatabasePool::set_index_io does for index files) join the set. Built on
  the branch meanwhile (gates decide landing). Recommend yes: faultfs under the journal is the only way to drop the
  log's unsynced writes, which condition 2 requires.

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A4 | 261223-063750-66b12e (turn tests), 261223-063801-0b4fee (TSan), 261223-063804-7a5905 (suite): queued at Xapiand:2f2e8cf60 |
| A6 | <no evidence yet: the final table at the landing code, macOS and Linux (Decision 2026-12-22)> |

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

- S7: refresh=true and wait_for keep the closing checkpoint: it is what refreshes a RESTORE before its answer; making
  them the slices' own refresh is a separate step. `?commit` RESTOREs keep DB_DISABLE_AUTOCOMMIT, as before.
- S7: `DocIndexer::commit` honors the autocommit flag rather than a new method: `take` is private, every other caller
  opens with DB_DISABLE_AUTOCOMMIT (unchanged), and one closing call serves both.
- S7: the failed RESTORE is a server-side write failure (T3's encode seam): an object the schema rejects is an item
  error answered 200, and a malformed NDJSON line is dropped, neither fails the request. Its test does not require
  no checkpoint by the answer: the failed write's stale index is replaced, and that close may checkpoint.
- S7: the crash test runs at the Shard level (apply_slice, the RESTORE's own write path) with the autocommit off,
  the window before the autocommit; a node cannot restart in one process, and faultfs lives in memory.
- S7: mutants: M-replay (strata group.hh: an entry above strata's durable head skips its strata write at a
  recovered open, `head_.index != 0`), built from a copy of .deps/strata-src via FETCHCONTENT_SOURCE_DIR_STRATA in
  its own build dir, so the slot's .deps stays clean; M-close (search_views.cc: DB_DISABLE_AUTOCOMMIT on every
  RESTORE again): `closing` must fail. Tagged --for A6 as T2's mutant was; step evidence, not A6's row.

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
