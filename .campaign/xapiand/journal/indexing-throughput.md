# indexing-throughput: journal

State: waiting on jobs 9746d6 d4fb19 2b85f0 07a710 6f6203 3df372 a7edd9 194913 02325a
Quest: .campaign/xapiand/quests/indexing-throughput.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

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

## Next

1. F1's jobs: turn tests (A4), the mutant (`pack_fix_uint64`: `entries` must FAIL), TSan, suite; counts at F1; exclusive
   A/B against S7 merged (Xapiand:ef3d3113e) with A/A, both corpora. Then F1's rows in the perf doc.

## For the lead

The ranked plan from the profile at S7 (perf doc, "Ranked steps"; upper bounds, C-logs / C-wiki):

1. MsgPack map index without per-key bodies: a Kronuz/msgpack quest. -57 / -42 allocations per doc, up to -15% / -7.7%
   CPU, up to 1.18x / 1.08x docs/s. `_init_map` makes two `make_shared<Body>` and a hash node per key searched.
2. strata op viewing term bytes and positions: a strata quest, then src/engine/strata `fill`. -30 / -91 allocations
   (`positions_into`'s vector per term is 82.8 per C-wiki article), -4.2% / -4.6% CPU on JC02, up to 1.04x / 1.05x.
3. StrataDocument arena: src/engine/strata/document.cc (outside the set). -53 / -51 allocations.
4. F1 (built, this quest): -28 / -22 allocations, -4.1% / -2.4% CPU, up to 1.043x / 1.025x docs/s.
5. T5: Kronuz/cuuid (`UUIDGenerator`'s mutex is the library's) plus src/node.h: 0 allocations, -0.7% CPU, up to 1.031x
   C-logs, nothing on C-wiki. Smallest; neither half in the set.

All five leave about 131 / 227 allocations per doc: 2.2x / 2.0x below master, short of A3's 5x (59.0 / 91.1). A3 needs
rows 1-3 (two other-repository quests and a file-set extension) plus string copies (34 / 44) and the zone and record
(23). docs/s is 3.4x / 4.3x X on macOS already; A6's Linux row is the open throughput question.

## Blocked on

- Nothing. S7's memory trade ruled by the lead (2026-12-23: land as measured); the files joined the set.

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A4 | 261223-124222-9746d6 (turn tests), 261223-124227-2b85f0 (TSan), 261223-124229-07a710 (suite); fails without: 261223-124224-d4fb19 (F1's mutant): queued at Xapiand:89e543902 (S7's 1085a3, 2cf8c8, aacd25 passed at 917da32c5) |
| A6 | <no evidence yet: the final table at the landing code, macOS and Linux (Decision 2026-12-22)> |

F1 measurements (pending, at Xapiand:89e543902): 261223-124242-6f6203, 261223-124243-3df372, 261223-124244-a7edd9,
261223-124246-194913, 261223-124247-02325a.

Profile at S7 (measured, at Xapiand:ef3d3113e, in the perf doc): 261223-114651-4bf78f, 261223-114700-822810,
261223-114711-7a865f, 261223-114712-384506, 261223-114714-7ed86f.

S7 step evidence at Xapiand:917da32c5 (all passed or killed): T2 turn test 261223-105601-58e17f, crash test
261223-105602-cef47c, M-replay 261223-105612-79ca14 and M-close 261223-105615-9ddfec killed (--for A6, step evidence).
Earlier at Xapiand:2f2e8cf60: crash test 261223-063753-071bd3 passed (10,610 checks); M-replay
261223-063756-978de9 killed (`survive`: 0 of 250 at full and Linux, 4 of 6,008 checks failed); M-close
261223-063759-bf119c killed (`closing`: group_checkpoints moved, 2 of 16 failed). Measurements: as in Doing.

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

## Messages

- msg-2 (T3 option 1 with conditions): done in T3 (Xapiand:9bf6c55c5, master merged); rows in the perf doc's T3 section.
- msg-4 (design checks ruled; build T4, T5 if the mutexes show): T4 built, measured a loser and reverted (Decision
  2026-12-23); T5 planned above, built only if S7's profile raises the mutexes' share.
- msg-5 (why each RESTORE checkpoints when the journal is the WAL): answered by S7's design section in
  docs/design/indexing-pipeline.md (the Xapian path's closing commit) and built as S7 after the lead's check.

## Rulings I made

- Profile at S7: the ranking counts Kronuz/msgpack, strata and Kronuz/cuuid changes as other quests (the quest file says
  so for msgpack), so F1 is the top step inside this quest's files, and the one built.
- F1: the tree stays as the fallback for every object the packed patch cannot prove the tree would write back as it
  is; the seam forces it for the identity arm. No unit test of bin, ext or float32 objects: they take the tree path.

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
