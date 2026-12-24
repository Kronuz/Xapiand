# indexing-throughput: journal

State: ready for review (fix round 1b, code at Xapiand:49d498507, master merged)
Quest: .campaign/xapiand/quests/indexing-throughput.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- Fix round 1b (lead: TSan 62a55f, T4 M1/M2). TSan failed 1 of 1,708 at turn.cc:486: under TSan the 300-document
  RESTORE outlasts the 1 s autocommit debounce, so the autocommit's own checkpoint moved the global
  `group_checkpoints` inside the request (no TSan report; soak 8359e4 and until-fail 11ced2 passed). Fix: a second
  test counter, `requested_checkpoints` (pool.h), bumped in `Shard::commit` when it checkpointed or joined one;
  every request-side commit goes through `Shard::commit` (DocIndexer::commit, DatabaseHandler::commit,
  finish_write), the autocommit calls `ShardEndpoint::commit` directly, so the count is the request's alone.
  `closing` checks it unchanged by both non-closing RESTOREs and +1 by each closing one; `group_checkpoints` still
  proves the autocommit ran. T4 M1/M2: moot, dropped (Rulings).

## Next

1. Fix round 1b's jobs (Evidence) at the final head: the suite, TSan (turn, crash, loop_yield) as 62a55f, the turn
   tests, the crash test, and the mutants C1, F1, T3 x3, A5, T2, M-replay, M-close (must stay killed at `closing`).
2. A6 (the lead's resubmission): the final table in docs/perf/indexing-restructure.md when its jobs end.

## For the lead

The ranked plan after S7 is in the perf doc ("the profile at S7 and the ranked plan", "Ranked steps"): F1 was the one
step inside this quest's files (now measured); MsgPack map index, strata term views, the StrataDocument arena and T5
belong to other quests or files. A3's 5x is indexing-allocations'.

## Blocked on

1. Lead: C2, the CI TSan abort (owner_break, owner.hh:55, crash test's plain_macos ack=none arm; cause unknown).
   The reviewer's soak is resubmitted at this round's head (Evidence); its result decides the next step (Next 1).
2. Lead: A5's reading. I read A5 as its text: different shards write concurrently (master's per-shard children) with
   one shard's order, durability and commit row unchanged, proved by the jobs above. The design's S5 ("the turn only
   orders": pipelining one shard's chain past the quorum wait) is a different mechanism, a durability and ordering
   change that needs a design check and strata group API (placement index before the verdict, `applied_at`); if you
   want it, it is a quest of its own. On speed-floor's `--shards 1` loads neither moves docs/s (perf doc, T1 step 4).

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A4 | queued at Xapiand:6e874cb67 (fix round 1): turn tests 261223-181832-b4cac7, TSan (turn, crash, loop_yield) 261223-181835-62a55f, suite 261223-181917-079d39; fails without: C1 compare 261223-181828-29ed59 (`moved`), F1 261223-181904-3cdc57, T3 261223-181904-da0a6f, 261223-181905-581c98, 261223-181905-19b6d7, T4 261223-181906-1e871d, 261223-181906-7b3f9e |
| A5 | queued at Xapiand:6e874cb67: crash test 261223-181838-427521, TSan 261223-181835-62a55f, suite 261223-181917-079d39; fails without: one child 261223-181907-f985b0 |
| A6 | the lead's to resubmit (its f86ba3cdb jobs were cancelled when the head moved). Step mutants refreshed at Xapiand:6e874cb67: T2 261223-181907-ac0c65, M-replay 261223-181907-8e57d5, M-close 261223-181907-4572cc |

C2 probe (the reviewer's TSan soak, resubmitted at this head with 0e824c's build and command; untagged: `--for` takes
criteria only): 261223-181927-8359e4. Cancelled by the head move: 0e824c and A6's queued jobs. Suite 0bfcc8 failed
only cluster_parity_delete_writers (main's, per the review).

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

- msg (lead, fix round 1: the probe cancelled): the head moved by my local commit Xapiand:d3ba2eb3a (no push had
  happened yet); I pushed only once the round was complete, and resubmitted the reviewer's TSan soak at the final head
  with its exact build and command (id in Evidence). A6's jobs left to the lead.

- msg-6 (S7 approved with three conditions; build on the branch): built and measured as S7 (history: "S7 code", "S7
  results"); the three conditions are met in docs/design/indexing-pipeline.md "S7" (per-platform table), the crash
  test (faultfs power cut, both acks, M-replay killed) and the turn test `failed`; the lead ruled its memory trade.

- msg-2, msg-4, msg-5: answered; in indexing-throughput-history.md, "Messages, T3-S7".

## Rulings I made

- Round 1b, T4 M1 and M2: not rebuilt. Both cut T4's speculation (`guess`, the speculated arm), which T4's revert
  (Xapiand:16104062e, the lead's measured-loser Decision) removed; neither line exists at the head. M1's guard grep
  failed the build; M2's sed matched nothing and its guard `if (write.shard_did != 0) {` matched shard.cc:1555's
  unrelated `} else if (...)`, so it built the unmutated code: a vacuous pass, not a survivor. Resubmitting them in
  round 1 was my error (they were moot since the revert, history "T4 measured loser"); dropped from A4's row.
- Round 1b, the request counter: costs one relaxed `fetch_add` on a static atomic per request commit that
  checkpointed (`?commit`, refresh levels, PUT `?commit`), each already a group checkpoint (ms); none per write,
  slice or autocommit. Counted where the request's commits converge (`Shard::commit`), not per endpoint: the
  autocommit's checkpoint is on the same endpoint.
- C1: the seam moves the term the compare reads (`++lead.term` once), not `ready_term_`: lowering `ready_term_`
  would also rerun the next turn's ready point, a different path than a moved term at the proposal.
- C5: no test. The cut needs a later prepare chore to throw within one slice, and the handler retries the rest in a
  new slice that schedules the autocommit itself, so the difference is unobservable outside teardown without a new
  seam and a handler change; the fix is one call before the rethrow.
- C6: the harness edits were a formatter's 88-column reflow of committed scripts, no behavior: reverted, not
  committed.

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
- T2-T4 rulings: in indexing-throughput-history.md, "Rulings, T2-T4".
