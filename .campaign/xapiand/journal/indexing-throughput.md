# indexing-throughput: journal

State: waiting on jobs (A6, at Xapiand:f86ba3cdb) 00f6b4 69c646 09f2bf c2245b 7e5eac a48981 dfdc66 8e8737 89d0db afe0a5 9a6f3b f5bcfb 206ae9 2eb7b0 23fd25 e4b372 642b15 a1986c a21ed2
Quest: .campaign/xapiand/quests/indexing-throughput.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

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

## Next

1. A5's jobs: crash test 9ded3f, TSan 0e8a1c, mutant 9c37f4 (must FAIL), suite 0bfcc8. Then CI at the pushed head
   (the async check, and the TSan job's crash test: a recurrence now prints its stack).
2. A6: when the jobs above end, the final table in docs/perf/indexing-restructure.md (macOS: ab/aa/sx summaries in
   the jobs' logs; Linux: medians of the rows.tsv per arm; S/B with A/A beside it, S/X), losses stated.

## For the lead

The ranked plan after S7 is in the perf doc ("the profile at S7 and the ranked plan", "Ranked steps"): F1 was the one
step inside this quest's files (now measured); MsgPack map index, strata term views, the StrataDocument arena and T5
belong to other quests or files. A3's 5x is indexing-allocations'.

## Blocked on

1. Lead: the CI TSan abort (owner_break in the crash test's plain_macos ack=none arm, 1 of 4 Linux TSan runs, no
   local repro in 28). Cause unknown; my hypothesis is teardown at ack=none with the group's apply still in flight
   while the power-off fails the group's close (strata group.hh close: checkpoint fails, then the index closes), so
   the index close meets a lease another thread holds. Options: (a) wait for the next CI TSan run, which now prints
   the stack (cheapest; recommended), (b) a Linux TSan repro in document-gate's VM, (c) make the arm wait for the
   group to apply before the cut, which hides a possible library race (not recommended). Fixing it may need
   src/engine or strata files outside the set.
2. Lead: A5's reading. I read A5 as its text: different shards write concurrently (master's per-shard children) with
   one shard's order, durability and commit row unchanged, proved by the jobs above. The design's S5 ("the turn only
   orders": pipelining one shard's chain past the quorum wait) is a different mechanism, a durability and ordering
   change that needs a design check and strata group API (placement index before the verdict, `applied_at`); if you
   want it, it is a quest of its own. On speed-floor's `--shards 1` loads neither moves docs/s (perf doc, T1 step 4).
3. Lead (A6's Linux half, information): there is a Linux host for us: document-gate's Ubuntu 24.04 qemu VM (D105,
   `~/.scratch/vm-document-gate/vm.sh linux`, 4 vCPUs, hvf, virtio disk cache=none), used by memory-floor-linux
   (docs/perf/memory-floor.md, "Linux: cgroup v2 memory.peak"; scripts in the home's
   .scratch/xapiand/memory-floor-linux/: job.sh build|measure, one exclusive host job per round, VM stopped on every
   exit). Not Detent's (18762/18763) or strata's (18772/18774). Plan: adapt job.sh to S = the landing head, X =
   speed-floor's X, rounds 1-5 alternated, plus an S-against-S A/A, recording docs/s, CPU per document (the cgroup's
   cpu.stat usage_usec over documents), memory.peak and index bytes; one build job (light, long: -j2 in the 6 GiB VM),
   then one exclusive job per round (under 30 min). Its numbers are a VM's, stated as such (memory-floor-linux found
   S at 0.645 of X on C-logs there, a virtio disk miss not investigated).

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A4 | 261223-152426-6d9ff3 (turn tests), 261223-152426-649cc2 (TSan), 261223-152205-0bfcc8 (suite): reruns queued at Xapiand:9ff44cdd4 (the crash test changed); fails without: 261223-124224-d4fb19 (F1's mutant, holds). At Xapiand:89e543902 9746d6, 2b85f0, 07a710 passed |
| A5 | 261223-152158-9ded3f (crash test, shards arm), 261223-152200-0e8a1c (TSan), 261223-152205-0bfcc8 (suite); fails without: 261223-152203-9c37f4 (one child): queued at Xapiand:5f37f5c1a |
| A6 | queued at Xapiand:f86ba3cdb: macOS 261223-180317-00f6b4, 261223-180320-69c646, 261223-180323-09f2bf, 261223-180327-c2245b, 261223-180332-7e5eac, 261223-180335-a48981; Linux VM builds 261223-180059-dfdc66, 261223-180105-8e8737, measure 261223-180453-afe0a5, 261223-180456-9a6f3b, 261223-180459-f5bcfb, 261223-180502-206ae9, 261223-180505-2eb7b0, 261223-180508-23fd25, 261223-180511-e4b372, 261223-180515-642b15, 261223-180518-a1986c, 261223-180522-a21ed2 (after the dry-run probe 261223-180449-89d0db) |

F1 measurements (measured, at Xapiand:89e543902, in the perf doc): 261223-124242-6f6203, 261223-124243-3df372,
261223-124244-a7edd9, 261223-124246-194913, 261223-124247-02325a.

Profile at S7 (measured, at Xapiand:ef3d3113e, in the perf doc): 261223-114651-4bf78f, 261223-114700-822810,
261223-114711-7a865f, 261223-114712-384506, 261223-114714-7ed86f.

S7 step evidence at Xapiand:917da32c5 (all passed or killed): T2 turn test 261223-105601-58e17f, crash test
261223-105602-cef47c, M-replay 261223-105612-79ca14 and M-close 261223-105615-9ddfec killed (--for A6, step evidence).
Earlier at Xapiand:2f2e8cf60: crash test 261223-063753-071bd3 passed (10,610 checks); M-replay
261223-063756-978de9 killed (`survive`: 0 of 250 at full and Linux, 4 of 6,008 checks failed); M-close
261223-063759-bf119c killed (`closing`: group_checkpoints moved, 2 of 16 failed). Measurements: as in Doing.

Earlier step evidence (T2, T3, T4): moved to indexing-throughput-history.md, "Evidence, earlier steps".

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

- msg-6 (S7 approved with three conditions; build on the branch): built and measured as S7 (history: "S7 code", "S7
  results"); the three conditions are met in docs/design/indexing-pipeline.md "S7" (per-platform table), the crash
  test (faultfs power cut, both acks, M-replay killed) and the turn test `failed`; the lead ruled its memory trade.

- msg-2 (T3 option 1 with conditions): done in T3 (Xapiand:9bf6c55c5, master merged); rows in the perf doc's T3 section.
- msg-4 (design checks ruled; build T4, T5 if the mutexes show): T4 built, measured a loser and reverted (Decision
  2026-12-23); T5 planned above, built only if S7's profile raises the mutexes' share.
- msg-5 (why each RESTORE checkpoints when the journal is the WAL): answered by S7's design section in
  docs/design/indexing-pipeline.md (the Xapian path's closing commit) and built as S7 after the lead's check.

## Rulings I made

- A6 Linux: the VM builds are their own light jobs (the build is inside the VM, not the job's checkout), chained;
  each measure job checks the guest's stamps (S, B trees and SF/CH refs) and refuses a mismatch, as memory-floor-linux
  did. X is memory-floor-linux's ~/mf/build-X (Xapiand:cfc2a5b80), checked against its stamp, not rebuilt. One
  exclusive job per corpus and round (memory-floor's two-arm C-logs job took 204 s; four arms fit 10 minutes).
- A6 macOS: one exclusive job per mode (ab, aa, sx) and corpus, 5 rounds each (an F1 five-round ab took about 3
  minutes of load), so rounds stay in one job and keep speed-floor's S X X S alternation.

- CI async check: `seam_tap_mtx` gets its own allowlist row rather than a lock-free tap: the test thread reads the tap
  after the RESTOREs, and only a lock (or the turn, which the test does not take) orders that read for TSan.
- A5's crash arm runs at the Shard level from two threads with inline chores, as S7's arms do (a node cannot restart
  in one process); the handler's children are what test_loop_yield and the mutant check. The writers return results
  and the main thread checks them: the harness's counters are plain ints.
- The crash test's TSan default options add handle_abort=1 (with die_after_fork=0, as CI sets): a diagnostic, kept.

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
