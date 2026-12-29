# group-commit-flush review: design

Commit: strata:3ff312c95
Verdict: CHANGES
Date: 2026-12-23

## Evidence I relied on

No jobs: A1 is a design note, and none of A2-A5 has run. I read the note
(docs/design/group-commit-flush.md at strata:3ff312c95), and the code it cites at that commit:
include/strata/group/group.hh (`checkpoint` :438-441, `close` :463-506, `checkpoint_work`
:1361-1398, `complete_work` :1405-1421, `checkpoint_held` :1449-1500, `sync_and_commit`
:1508-1535, `commit_at`/`settle`/`settle_journal` :1541-1562, the fields :2300-2336);
journal:811d0cec include/journal/turn_driver.h:23-28, :363-380, :511; completion:92897966
include/completion/posix_sync.h:60-90; test/group/refound_mutants.py and refound_test.cc:2080-2100
(the two-disk cut harness and its journal-cache mutants). On the Xapiand side,
Xapiand:090f245e5 src/database/shard.cc:584-685, pool.h:218-243, shard_group.cc (indexing-throughput)
:867-891, and indexing-restructure.md "What the turn holds after T3".

## What I checked myself

- Probe job 261223-040907-27fcc2: `.scratch/xapiand/review-group-commit-flush-design/model.py`
  (home checkout), a discrete-event model of D3's strict rule against one checkpoint per call:
  K closed-loop committers, think T off the chore, apply A on the group's FIFO chore, a
  checkpoint's chore item Cc (both flushes) then its publication Cp. The job ended done, exit 0,
  7.5 s; flushes per call (own -> shared):
  - bench (T = 0, Cc = 20 ms): K=1 2.00 -> 2.00; K=2 2.00 -> **2.00**; K=3 -> 1.33; K=4 -> **1.00**;
    K=8 -> 0.60. With T = 5 ms +-50% the same.
  - C-logs after Q1(a) (4 in flight, T 160 ms +-30%, apply 10.5 ms, Cc 6.7 ms from 14.0% of a
    9.5 s wall over 200 requests): 2.00 -> **1.98**, calls/s 1.000x. With Cc = 21.8 ms
    (group-close.md's per-checkpoint figure): 1.99, 1.001x.
- D2/D3 by reading: the ticket/increment ordering under `mu_`, the serializer's holders (only
  `checkpoint` :439 and `close` :469), the close's uncounted checkpoints, the two-item form's
  entries applied between items, a runner whose frame ends before `ended_` is set.
- Q1 by reading Xapiand's `commit()`/`commit_group()` as they would run with the turn released.

Settled without findings:

1. **Ordering rule (Q1 of the prompt).** Sufficient. A covered caller's entries are applied
   before its call, so their log records were written before it; the checkpoint's capture follows
   the increment, which follows the ticket under `mu_`; `commit_at` (group.hh:1541-1544) settles
   the journal's device before an edit that moves the head, and `settle(files_.io())` (:1530) the
   index's after it, both after the capture. C3 is the point between the journal flush and the
   edit. A torn edit is strata's commit atomicity, unchanged by this quest (nit N3).
2. **D1.** Right: `checkpoints_` serializes every checkpoint and the flushes run in chore items,
   so no two flushes of one group overlap and the only shareable unit is the checkpoint. Sharing
   changes no coverage: entries applied between item 1 and item 2 (:1347-1352) belong to callers
   with ticket n, who wait for n + 1 even when n's P_H includes them.
3. **D3.** No lost wake-up (every waiter queues on the async mutex; no condition variable); no
   answer from a checkpoint that began before the call (`ended_ > ticket` with the increment
   under `mu_` before `checkpoint_held` queues its capture); a runner that throws or is cancelled
   releases the serializer through its guard, and a waiter whose covering answer is missing or
   unshared runs its own. A waiter behind a close with ticket < n takes n's answer (success),
   where today it would meet `closed`: correct, since n's capture followed its call.

## Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| B1 | yes | gap | this branch | The expected gain is a formula without a model of k, and A4's predictions are wrong. With closed-loop committers whose next call comes during the next checkpoint, the strict rule splits them into two cohorts served by alternate checkpoints: flushes per call are about 4/K, not 2/K, and **K = 2 shares nothing** (2.00). On C-logs after Q1(a), 4 in flight, a request's cycle (~180 ms) dwarfs the checkpoint (7-22 ms), so commits rarely overlap: 1.98 flushes per request, no measurable gain from sharing. The gain Xapiand would see at A4's Xapiand half comes from releasing the turn (the checkpoint leaves the turn's critical path), not from this quest; A4 as planned cannot tell the two apart. | note :149-169 ("Per request the flushes drop from 2 to 2/k", "about 2/K after"); probe 261223-040907-27fcc2; indexing-restructure.md "What the turn holds after T3" (4 in flight, latency-bound) | In the note: state the model and the expected value per A4 row (bench K=1,2,4,8: 2.0, 2.0, 1.0, ~0.6; C-logs ~2.0), so A4 compares measured against predicted; split A4's Xapiand half into turn-released at the old strata pin against turn-released at this quest's pin, so each step's share is measured. The lead decides, with these numbers, whether the quest's value case (1.16x on C-logs) still ranks it ahead of apply-after-the-turn; that is not a code change. | value of the shared flush | |
| B2 | yes | gap | this branch | Q1(a) is described as releasing the turn with `CommitFlight` "still covering the running one"; Xapiand's commit protocol assumes one commit at a time under the turn and breaks once two overlap. (1) `commit_group`'s `modified.store(applied_.load() != covers)` is a load then a store; a write resuming on another thread between them (`applied_.fetch_add; modified.store(true)`) loses its `modified`, and that write's request then returns from `commit()` as "no changes" with no checkpoint covering it: **acknowledged before durable**. (2) `committed_` is a plain `uint64_t` read under the turn and written after the checkpoint, off it: a data race, and it can move backwards. (3) `commit_flight_` is one slot; the older flight's `reset()` clears the newer one. No write is reordered (log order is still turn order). | Xapiand:090f245e5 shard.cc:674 against :941-942, :601-604, :625, :638, :647; pool.h:219, :243; note :173-177 | The note's Q1 names these as preconditions of the Xapiand step (indexing-throughput's release-the-turn step), each with a test there (the lost-`modified` interleaving forced, TSan on overlapping commits). Simpler alternative for that step, recommended: delete `CommitFlight`/`committed_` and let strata's D3 be the one coalescing (Q3 decided now instead of later), since the step must rewrite that protocol anyway; one mechanism in one place. | durability of an acknowledgement across the pair | |
| N1 | no | gap | this branch | D4 shares a `Busy` refusal. A Busy rethrown with `closing_` false is the "no flight explains it" case (group.hh:1484-1488), transient: a covered waiter running its own later may publish, so "what a covered caller would meet running after it" (:104-105) does not hold for it. | note :103-105; group.hh:1478-1489 | Share Busy only when `closing_`; otherwise treat it as the cancel case (the next waiter runs). | which answers are shared | |
| N2 | no | nit | this branch | C1-C5's oracle "no caller acknowledged by n + 1" is about cuts during n; the invariant to check at each cut is "every caller acknowledged before the cut has its documents; none of n's callers is acknowledged". A2's "no commit acknowledged before its flush" is shown only through the join-running mutant's crash; a by-value check (each answer's sequence number after the covering checkpoint's flush start, from `counted_io`) would show it on one disk too, where plain mode has no device flush and the crash cannot. | note :126-138 | Restate the oracle once for every cut; add the by-value ordering check to `share`. | crash oracle | |
| N3 | no | nit | this branch | No cut tears the edit; the harness cuts at mutation boundaries. Unchanged by this quest; cite where strata's commit tests tear the manifest edit, or say it is out of scope. | note :120-134; refound_test.cc:2080-2100 | One line in the note. | crash points | |
| N4 | no | nit | this branch | "both its flushes begin after its capture" (D2) is not literal: `commit_at` skips the journal flush when the head does not move (group.hh:1542), where an earlier head-moving commit's flush followed those entries' log writes. The conclusion holds; the sentence does not. | note :59-60 | Reword. | ordering rule text | |
| N5 | no | nit | this branch | The Xapiand A4 bullet still says "With Q1 unresolved"; the lead ruled Q1 (a). A4's rows are APFS only; on Linux `flush_device` is `syncfs` (posix_sync.h:60-90), a different cost per flush (the cross-platform rule). | note :167-169 | Update to the ruling; add a Linux row (local VM) or say why not. | A4 plan | |

## Not run

No crash, TSan or bench run: none exists yet (T2). The model is a model: its C-logs inputs are
derived from the T3 profile's shares and 4 in flight, not measured inter-arrival times; A4 settles
the numbers. I did not check whether Xapiand's write and commit coroutines resume on different
threads in practice (B2's race needs that; single-threaded resumption makes (1) safe but not (2)'s
TSan report under the release). I did not read the consensus driver's `checkpoint` to confirm which
Busy reasons reach the rethrow (N1). Session is a subagent, not titled per the campaign rule.
