# indexing-throughput: journal

State: waiting on jobs (fix round 1b, at Xapiand:20772d649) 8e1951 a5f5b5 2f412f 80aec3 fc464d 4146e7 bd7abd 15fe3b 8a0efe 641fd6 855504 066814 705ec9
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
- C2 root-caused (lead's assignment, 2026-12-24): main's, a teardown race; no code changed on the branch. Details
  and repro under "Blocked on" 1.

## Next

1. Fix round 1b's jobs (Evidence) at the final head: the suite, TSan (turn, crash, loop_yield) as 62a55f, the turn
   tests, the crash test, and the mutants C1, F1, T3 x3, A5, T2, M-replay, M-close (must stay killed at `closing`).
2. A6 (the lead's resubmission): the final table in docs/perf/indexing-restructure.md when its jobs end.

## For the lead

The ranked plan after S7 is in the perf doc ("the profile at S7 and the ranked plan", "Ranked steps"): F1 was the one
step inside this quest's files (now measured); MsgPack map index, strata term views, the StrataDocument arena and T5
belong to other quests or files. A3's 5x is indexing-allocations'.

## Blocked on

1. Lead: C2 is main's, to file in Xapiand (master). The break: strata `write_lease::check_read`
   (.deps/strata-src/include/strata/core/owner.hh:100, "a read while another thread's check-in runs chores"), on the
   group's chore thread (`Xapiand:JC01`/`JC02`, leases=0), in `ShardApplication::transaction`
   (src/database/shard_group.cc:386, the lease-less `index_->find_key(write.key)` of an unconditional replace by key)
   <- `group::apply_entry` (group.hh:1130) <- `range_work::run` <- `drain`. The chore bit's holder: the pool's
   shutdown close, `catalog::run_close(close_mode::shutdown)`'s `chore_scope` (catalog_transitions.hh:493, which then
   runs `h_.commit`) on a work-pool worker (`Xapiand:T15`), posted by `DatabasePool::begin_shutdown`
   (src/database/pool.cc:1882). Cause: writes placed at ack=none are still applying on the group's chore when the
   Node's pool shuts down; nothing catches the group up first (`unapplied_` makes only the next turn holder wait,
   pool.cc:390; the shutdown takes no turn), and the group's close (`close_payload` -> `close_group`, which stops the
   applies) runs only after run_close's chore section. strata documents the contract this breaks (index.hh:998-1003:
   a check-in off the owner's thread is safe only while no thread reads lease-less). Both sites are on master
   (shard_group.cc:386 since 2026-11-21; the shutdown close since the x-pool catalog).
   Repro (local, macOS TSan RelWithDebInfo+ASSERTS, strata be39b21b with owner_break patched to log `what`, the
   thread and both stacks without aborting: .scratch/indexing-throughput/c2/owner-probe.diff): the crash test as CI
   ran it (Xapiand:6c9e8a348's shape: the Shard destroyed after `power_off_after(0)`; c2/probe_crash_old.cc). At
   master Xapiand:79410fdd2 plus test plumbing only (groups `set_journal_io`, the CMake faultlab link, the test file:
   c2/master-test-plumbing.patch; binary c2/probe_old_master): 6 breaks in 6 runs (c2/runs-master-old/hit-*.log),
   all in ack=none arms (linux, plain_macos), all this site and holder. At the branch (c2/probe_old): 2 in 53 runs
   (c2/runs-old-all). The current test shape (Shard destroyed before the power cut) hit none: branch 123 prefix + 218
   survive runs, master 64 full runs, so CI's TSan job no longer exercises it; the race stays in main. Fix candidate
   (main's files, not this quest's): catch each grouped index up (`caught_up`) before the shutdown's close chore, or
   run the close's commit after `close_group`; its test: the old-shape arm under TSan with abort on (aborts at master).
   The c2/ builds (build, build-master, ~1.8 GB) are kept for the lead's filing; delete them after.
2. Lead: waive the moot T4 mutants 261223-181906-1e871d and 261223-181906-7b3f9e (A4 lists them failed; Rulings).
3. Lead: A5's reading. I read A5 as its text: different shards write concurrently (master's per-shard children) with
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
| A4 | queued at Xapiand:20772d649 (fix round 1b): turn tests 261224-025111-2f412f, TSan (turn, crash, loop_yield) 261224-025111-a5f5b5, suite 261224-025110-8e1951; fails without: C1 compare 261224-025124-fc464d (`moved`), F1 261224-025124-4146e7, T3 261224-025125-bd7abd, 261224-025125-15fe3b, 261224-025126-8a0efe |
| A5 | queued at Xapiand:20772d649: crash test 261224-025112-80aec3, TSan 261224-025111-a5f5b5, suite 261224-025110-8e1951; fails without: one child 261224-025126-641fd6 |
| A6 | the lead's to resubmit. Step mutants at Xapiand:20772d649: T2 261224-025127-855504, M-replay 261224-025127-066814, M-close 261224-025128-705ec9 (killed locally at `closing`'s new count, 2 of 19) |

Round 1 (Xapiand:6e874cb67), examined: TSan 62a55f failed 1 of 1,708 (turn.cc:486, the autocommit's checkpoint inside a
RESTORE: fixed in 1b); suite 079d39 failed (exit 8), 7a0057 at 3d6626a7f passed, until-fail 11ced2 passed; T4 M1
1e871d (no build) and M2 7b3f9e (vacuous pass): moot since T4's revert (Rulings), need the lead's waiver; the rest
passed or killed (b4cac7, 427521, 29ed59, 3cdc57, da0a6f, 581c98, 19b6d7, f985b0, ac0c65, 8e57d5, 4572cc). C2 probe
(the reviewer's TSan soak): 261223-181927-8359e4 passed (no repro). Suite 0bfcc8 failed only
cluster_parity_delete_writers (main's, per the review).

F1 measurements (measured, at Xapiand:89e543902, in the perf doc): 261223-124242-6f6203, 261223-124243-3df372,
261223-124244-a7edd9, 261223-124246-194913, 261223-124247-02325a.

Profile at S7 (measured, at Xapiand:ef3d3113e, in the perf doc): 261223-114651-4bf78f, 261223-114700-822810,
261223-114711-7a865f, 261223-114712-384506, 261223-114714-7ed86f.

S7 step evidence (917da32c5, 2f2e8cf60): moved to indexing-throughput-history.md with T2-T4's.

Earlier step evidence (T2, T3, T4): moved to indexing-throughput-history.md, "Evidence, earlier steps".

## Result

T1-T3 results: in docs/perf/indexing-restructure.md and indexing-throughput-history.md, "Result, T1-T3".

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
