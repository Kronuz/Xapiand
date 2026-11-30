# master-rows-after-jrw review: durability

Commit: Xapiand:65e8b8b35286
Verdict: APPROVE
Date: 2026-11-30

APPROVE: lands as is, at this commit's code, with no blocking finding. CHANGES: lands once each
blocking finding's fix and its test pass the suite at the fixed commit; with only nits, an APPROVE.
REJECT: the approach is wrong; the quest is re-planned.

Scope: `git diff master...65e8b8b35 -- src tests docs harness` (freshness.h, engine and database
shard.cc, shard_group.{h,cc}, pool.h, test_pool.cc, journal-durability.md, stored_stream.sh). The
quest's question: does the fix change what a write acknowledges, or hide an overload refusal the 7c
rows exist to catch? No to both.

Condition: my crash probe 261130-111005-490300 was still queued (behind an exclusive A/B) at
handback. If it fails, R2 becomes blocking until it is root-caused (rule 3); the lead reads it.

## Evidence I relied on

- 261130-093538-068009 (full revert of the fixes, 88598de) against 261130-101947-66fca4 (146d5ad91,
  code as at the head for these paths): the revert gives t1 17 and t8 4 light "other" errors and the
  leaver's volume leak (7 -> 8). The fix gives 0 other in t8 twice, par1-4 byte-equal and the leak
  gone. That is the end-to-end fails-without for freshness and freed.
- 261130-093517-9b021e (mutant fresh-cleared-at-start fails the Freshness unit test) and
  261130-093518-ec9c52 (the freed fix reverted fails test_an_aborted_upload_frees_its_volume...).
- Overload: in 66fca4, t8's held rounds still show "refused [500, 500, ...] (enforced)" and the
  in-flight cap's 503s ("Service Unavailable" 2500 and "every hazard" 9703). The rows' overload
  refusal is the HTTP admission cap and the hazard limit, not the log, and it still fires.
- Still queued, not relied on: 261130-110043-cfa808 (par3 fails-without), 261130-110026-73b68a
  (close mutant), 261130-110030-c8e906 (A1 tests at 5537c8206). A2 and A3 (CI, build-test at the
  head) are not mine.

## What I checked myself

By reading (file:line at 65e8b8b35):

1. Freshness. `applied()` is counted in `advance` after `ix_->apply` returns. The order in strata
   group.hh:872-899 is effects, write, advance, then `answer_waiter`, so the count comes before the
   quorum acknowledgement. Every refresh site reads `target` before `index->refresh()` and publishes
   after it: engine/strata/shard.cc:307-310, 325-336, 786-788, 1499-1502. `index::refresh` holds the
   writer lease (strata core/index.hh:1222), so refreshes and applies are serialized and the view
   never regresses. Overlapping targets only raise the count (`published` uses CAS max).
   `ShardEndpoint::fresh` (pool.cc:382) reads `dirty()` and then the view, with seq_cst atomics. No
   interleaving publishes a view missing a counted apply. A double count only causes an extra
   refresh. Acknowledgement points are unchanged.
2. freed. `resolved_` is reset per entry (shard_group.cc:245). `freed()` only marks the endpoint
   modified and touches the autocommit (database/shard.cc:263-267). It unlinks nothing, and retire
   decisions are unchanged, so it cannot free a live volume. Volume numbers come from `s.next++` and
   are never reused, so a retry of an upload gets a new volume. An abort after its id committed finds
   no open command and retires nothing (shard_group.cc:269-271). A commit final after an abort applies
   nothing and answers `not_available`, not success (engine/strata/shard.cc:1071-1073).
   `commit_group` keeps `modified` set when `applied_` moved during the checkpoint (shard.cc:508-514).
   After a crash, replay re-runs the abort's effects and `freed()` again during open, because the
   hook is set before `open_blocking` and `modified` is reset only before the group opens
   (shard.cc:246). So the crash leaks only.
3. Full-log wait. The open's bounds (consensus core.h:146-147) and TooLarge before LogFull
   (core.h:1035 vs 1039) hold. `validate_policy` makes retained >= operating limits
   (retained_state.h:50-55), so the waiting entry fits `min(limits, retained)`. A checkpoint with
   nothing newly applied returns at once (group.hh:1101-1103). Its capture queues behind the chore's
   applies (`on_chore_step`, not front), so it waits for the backlog and does not spin. `step` retires
   first (core.h:398). The waiter runs the checkpoint itself, so there is no armed wait to lose.
   `close()` sets `closing_` before taking the checkpoint lock (group.hh:361-362), so a racing
   checkpoint or the next proposal answers `closed`, which maps to 503. A pinned waiter's
   `checkpoint_in_turn` keeps the turn's deadline (pool.cc:344).

Probe (crash model): `.scratch/xapiand/review-master-rows-after-jrw-durability/`
(`probe_freed_crash.cc`, `run.sh`, which injects it into test_pool.cc in `$JOB_SRC`, builds
RelWithDebInfo+ASSERTS and runs it 3x). Job 261130-111005-490300 at 65e8b8b35. The child commits an
uploaded blob, aborts a second upload, waits for `freed` (modified), and SIGKILLs before any
checkpoint. The parent reopens and checks:

1. The blob reads back byte-equal.
2. The reopen owes a checkpoint.
3. Its commit unlinks the leaked volume.
4. An abort for an already-committed id retires nothing.
5. Both blobs survive a second reopen.

Not yet run at handback.

## Findings

| ID | Blocking | Kind | file:line | Finding | Evidence | Fix |
|---|---|---|---|---|---|---|
| R1 | no | gap | tests/test_pool.cc:637 | The suite tests `Freshness`'s values only. The five Core call sites' order (target before `index->refresh()`, publish after) is proven only by the rows (068009 vs 66fca4). An edit reading `target` after the refresh passes the suite. | reading; journal ruling 2 | Optional: a Core-level test with a hook between `target()` and `index->refresh()`. |
| R2 | no (blocking if 490300 fails) | gap | src/database/shard.cc:263-267 | Crash after `freed` and before a checkpoint is leak-only by reading (replay re-fires `freed`). The crash probe that shows it had not run at handback. | 261130-111005-490300 (queued) | None, if it passes. |
| R3 | no | defect (leak only) | src/database/shard.cc:397-422, 563 | The catalog's commit chore (`commit_blocking` then `do_commit`) clears `modified` unconditionally and commits the index, not the group's checkpoint. In a demotion with only merge output unsynced (catalog.hh:2001-2004), it can drop a `freed` mark: the retired volume then waits for the next write's checkpoint or the group's close. It is never lost. | reading | Keep the `covers` check there too, or route group shards to `commit_group`. |
| R4 | no | nit | docs/mechanisms/journal-durability.md (The log's bound, item 2) | "a proposal fits right after its cut" is not strictly true. `RetirementBudget` (retirement.h:33-43) frees one about-1 MiB entry per step when entries are about 1 MiB, so a proposal can meet LogFull again and wait on a no-op checkpoint. The loop handles it. | reading | Reword: "fits within a few steps of its cut". |
| R5 | no | owner's call | src/database/shard_group.cc:850-879 | A full log no longer answers 503. A writer that others keep outpacing waits without bound (no fairness, as the doc says). Still bounded: the in-flight cap (t8 enforced in 66fca4), the turn's deadline for a pinned waiter, and consensus Busy. | 66fca4 | Options: keep (my recommendation), or give the full-log wait the turn's deadline and answer 503. |

Non-blocking notes:
- Under ENOSPC, a waiter's checkpoint queues behind the stalled chore with the turn held. The old
  first attempt did the same, so this is not new.
- `begin_close` reads `target()` after its commit (engine/strata/shard.cc:1547), the same window
  `dirty = false` had. The index is retiring and serves no reads.

## Not run

- The crash probe (queued at handback).
- TSan on the new tests.
- arm64 and FreeBSD rows; CI is A2 and A3's job.
- A starvation measurement of concurrent full-log writers.

## Re-check

Commit: Xapiand:c0eae01d5835
Verdict: APPROVE
Date: 2026-11-30

Scope: `git diff 65e8b8b35286 c0eae01d5835 -- src tests harness`, which covers R3's fix (shard.cc,
pool.h, test_pool.cc), the journal thread names (shard_group.{h,cc}, test_shard_group.cc,
gate7c_rows.sh) and master's write_route allow-list row. The earlier sections stand; R2's probe
490300 passed at 65e8b8b35, so R2 stays non-blocking.

### Evidence I relied on

- 261130-113447-4be5bd: the mutant 5bf2e63fa ("the catalog's commit drops a freed volume's mark")
  fails test_the_catalogs_commit_keeps_a_freed_volume_owed, as required.
- 261130-132918-150eae at 3a7b0fb7f passed test_shard_group, including
  test_the_journal_threads_carry_their_names. 261130-132923-46b3a4 (fails-without) exits 1.
- arm64 46517376114 and CI 46517381464 at 8046fb3ca both succeeded; the log shows `t1_census gate 0`
  and `gate7c_rows: PASS`. `git diff 8046fb3ca c0eae01d5835 -- src tests harness` is empty, so this
  is the head's code.

### What I checked

1. R3's fix keeps every freed mark.
   - The `freed` hook bumps `freed_` before `applied_` (shard.cc:264-265). `commit_group` reads
     `covers` before `freed` (shard.cc:513-514). The checkpoint queues behind the chore's applies.
   - A hook that fires between the two reads is covered by the checkpoint, and `applied_ != covers`
     keeps `modified` set, which costs one extra checkpoint. A hook that fires after both reads
     leaves `freed_covered_` behind, so the mark stays owed.
   - `freed_covered_` is written only in `commit_group`, under the turn (`commit` takes it before
     shard.cc:484). It is read only in `commit_blocking`, under the turn (try_lock, shard.cc:411).
   - The comparison is `!=`, so any mismatch errs toward an extra checkpoint and never toward a
     dropped mark.
   - The early return also skips `committed_ = applied_`, so the next `commit` does not stop at
     shard.cc:472 and reaches `commit_group`.
   - The autocommit that `freed` touches runs `commit` under a resident `pin_chore`
     (shard.cc:1727-1736, pool.cc:944-950). A demoted index is still resident and gets woken, so
     the mark is paid without a later write.
2. No double free. The change moves only flags. Unlinking stays with the group's checkpoint.
3. A crash between the fix's steps leaks nothing. Probe 261130-143743-f7aeab, run 3 times at
   c0eae01d5835, all passed. The child commits an upload, aborts a second upload and waits for
   `freed`. It then runs the catalog's commit chore (`commit_blocking`: the engine commit, mark
   kept, `is_modified` still 1) and SIGKILLs before any group checkpoint. On reopen, the index still
   owes a checkpoint, because replay fires `freed` again even though the engine committed past
   the abort. The reopen's first commit unlinks the volume (2 -> 1). The committed blob reads back
   byte-equal across both reopens.
4. Thread names. `set_thread_name` is the first statement of each driven thread, before `drive`
   (shard_group.cc:546-549). Nothing runs on those schedulers before `drive`.
   - `Driven::begin` has exactly two call sites, both in the one `ShardGroups` constructor
     (shard_group.cc:604-606), and `ShardGroups` is built only by `set_journal` (pool.cc:752).
   - A group open or reopen runs as tasks on these threads and starts none of its own.
   - So every start path names its threads, including a pool rebuilt on restart.
5. The census swap is exact.
   - thread_census.sh:65 strips trailing digits, so `Xapiand:JC00..` counts as `Xapiand:JC`.
   - check_json tests exact set membership (gate7c_rows.sh:56), not a prefix match.
   - `Xapiand:JL` and `Xapiand:JC` are exactly the names the test reads.
   - `WL` and `FS` are gone from src, and nothing else gained an allowance.
   - The write_route row in async_allowlist.tsv is master's (98b62425b), outside this lens.

Probe: `.scratch/xapiand/review-master-rows-after-jrw-durability-recheck/`
(`probe_commit_chore_crash.cc`, `run.sh`).

### Findings

| ID | Blocking | Kind | file:line | Finding | Evidence | Fix |
|---|---|---|---|---|---|---|
| R6 | no | nit | src/database/shard.cc:528-532, 368 | `checkpoint_in_turn`, the group's own log-bound checkpoints and `close_group` discharge freed files without advancing `freed_covered_`. A mark they already paid costs one more `commit_group`, a checkpoint with nothing new that returns at once. This is conservative and leaks nothing. | reading | None needed. Optional: advance `freed_covered_` in `checkpoint_in_turn` too. |

Non-blocking notes:
- A1's test job 7a3944 ran at 9d47ffc2e (R3's fix), not at the head. The head adds the thread names
  and master's merge. build-test at c0eae01d5835 (A3) has not run; that is the lead's.
- My probe drives `commit_blocking` through PoolTestAccess rather than through a demotion the
  catalog runs. The catalog's hook calls the same function (pool.cc:703-705).
