# indexing-throughput: journal

State: blocked on lead: T3 measured short of plan (1.16x / 1.17x against 1.41x / 1.29x); a profile of T3 before a T4, or option 2 (msg-2)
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

## Next

1. T3 falls short of its plan (1.16x / 1.17x against 1.41x / 1.29x): a fresh profile of T3 on C-logs names what the
   turn holds now before a T4; option 2 (encode before the turn, msg-2) goes to the lead with those numbers if the
   encode is still the turn's largest share.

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
