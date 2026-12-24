# log-full-turn review: correctness

Commit: Xapiand:dbdfaa30fcf272ffbc5e814e3d47880c24bc20bf
Verdict: CHANGES
Date: 2026-12-24

Scope: the code at Xapiand:d6aa064c0 (head dbdfaa30f, journal only past it): `git diff master...quest/xapiand/log-full-turn
-- src tests docs`, against strata 153f0d02 and consensus bc89f1a in the worktree's .deps. Lens correctness, carrying the
durability questions the lead named (1-5).

## Evidence I relied on

- 261224-135944-c77081 (A2 at the head, pass) with 261224-135946-688569 (no-owe mutant, fails as it must): every replica
  checkpoints past half under 40 MiB of documents and a 40 MiB stream in 4 s, the retained-log check bites.
- 261224-135948-852770 (D1's moved case, pass) with 261224-135951-101a73 (no-D1 mutant, fails: "consensus call rejected",
  the ex-leader closes with 8.8 MB owed).
- 261224-135954-f9b13b (A1: the head's test over the base's src, fails as it must).
- 261224-140002-991cf7 (TSan: test_shard_group, test_pool, both cluster cases, pass): the chore-side `owe`,
  `committer_commit` from the chore and loop, `peak_bytes`, the on_checkpoint hop raced under TSan with no report.
- 261224-140004-4d9a21 (build-test, failed only cluster_server_root_write_handoff; see question 5).

## What I checked myself

By reading, with file:line below, and one probe job:

- 261224-154359-84e4d5 (queued at writing): A2's test at the head with the first owed checkpoint turn per process
  failing once with a non-busy exception (the class `caught_up` raises on a lost lead). Scripts:
  `.scratch/xapiand/review-log-full-turn/{owed-latch.patch,build.sh,run.sh}`; build.sh restores pool.cc after the
  build so the slot stays clean. It shows what the latch (C1) costs once the follower's log fills: a pass means a
  merge's commit rescued it in both cases, a fail is the A1 stall coming back. C1 stands on file:line either way; the
  fix's test must pass this probe (or its in-tree equivalent).
- Question 5, by the build graph: `xapiand_cluster_test_server` (tests/cluster/CMakeLists.txt:74-80) links
  `xapiand_cluster_server` (src/cluster/CMakeLists.txt:35-37: membership_root.cc, node.cc, shard_map.cc, the cluster
  node/route/membership/rpc libraries, strata::group). None of them, nor test_cluster_node.cc, includes a `database/`
  header, and `git diff 7aa5fb300 dbdfaa30f -- src tests CMakeLists.txt` touches only src/database/{pool,shard,
  shard_group}.{h,cc} and test_replica_checkpoint.py. The failing binary is the same source at base and head.

## Answers to the named risks

1. **No durable claim the leader's log does not back.** A cut is at most `applied_`, and `applied_ <= durable commit`
   (consensus core.h:1032-1035, InvalidCheckpoint otherwise); an Applied past the durable commit fences
   (core.h:1115-1118); a follower truncates only from `replace_from`, above the committed prefix (core.h:1710-1716, the
   leader throws on a conflicting committed prefix). So a non-leader's checkpoint cuts committed, applied entries only.
   D1's skip changes only *where* the ex-leader cuts (possibly before its own ack=none entries applied), never past
   its commit; those entries stay in the retained log and `unapplied_` stays set for the next holder that leads. Lead
   change mid-checkpoint: the capture, syncs and publication are role-free (strata group.hh:1449-1499). Restore
   (install): consensus refuses Busy while one is pending (core.h:1033), a seal voided by it publishes nothing
   (group.hh:1407-1410, 1460). Crash mid-checkpoint: the last bundle and the whole log stand; the measure is not
   persisted and the replay recounts it through `advance` (shard_group.cc:463-465), then `settled()` at the open's end
   (shard.cc:615) re-fires an owed checkpoint. The measure is conservative: `applied_*` is read before the capture
   (shard_group.cc:876-882), so entries applied in between are cut but stay counted. A user COMMIT or FLUSH at an
   ex-leader (handler.cc:2544, pool.cc:2174) now checkpoints without the barrier; the group's log, not the
   checkpoint, holds those entries' durability, so nothing acknowledged is lost.
2. **The D1 skip** (pool.cc:390-398) skips `caught_up()` only when `unapplied_` is set, the turn is a checkpoint's
   (`commit()`, `settle_merges`, `checkpoint_in_turn`: shard.cc:862, 926, 936) and the replica does not lead at the check
   (`leadership_here`, term 0 unless Role::Leader, shard_group.cc:771-782). It does not clear `unapplied_`, so every
   later read or write turn still pays the barrier. The checkpoint's refresh (`on_checkpoint`) shows what applied, which
   is committed (point 1), so no reader sees an undecided state. `fresh()` returning before `take_turn` when the view
   is clean (pool.cc:413-418) is master's and unchanged.
3. **on_checkpoint on the chore**: one hop to `groups->chore(group)` (shard_group.cc:885, 956-959), the thread that
   applies and checkpoints, between two items, under the caller's turn; chore items and `advance` are synchronous and
   take no turn, so neither deadlock nor reorder against apply. Off the chore: `settled()` runs on the chore or the
   loop and calls `owe()`, which touches only atomics and `committer_commit` (run_detached), as app.freed's
   `schedule_autocommit` does at master. `closes_notice` reads the driver's state on the loop by run_blocking from the
   close payload, beside `close_blocking`, which needs the same. TSan 991cf7 is clean over these paths.
4. **XAPIAND_AUTOCOMMIT_DELAY_MS** is read once (shard.cc:2298-2306); unset or unparsable is 0 and `autocommit` skips
   the branch (shard.cc:2312). Only the moved case sets it, from its nodes' start, and pops it (test_replica_checkpoint.py:346,
   409). It masks no ordering bug in what it tests: it only keeps the RESTORE's own autocommit from clearing
   `unapplied_` while a leader is up, which is the state D1 needs. It does keep the moved case off the path where the
   owed autocommit fires at once at a leader with `unapplied_` and loses the lead during the barrier: that path is C1,
   and nothing covers it.
5. **cluster_server_root_write_handoff cannot be caused by this change**: its binary has no source this quest changes
   (above), so no checkpoint of a shard group runs in it. It is master's flake (hunt candidate, row M1). The x40 probes
   261224-142905-33a5c4 (head, running) and 261224-142913-ca1f98 (base, queued) had not ended; they measure the rate and
   do not change this answer.

## Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| C1 | yes | defect | this branch | An owed checkpoint whose autocommit ends before its checkpoint, for a non-busy reason, latches `owed` with nothing scheduled, and a replica that does not lead never owes again. `owed` is cleared only by `settled()` (shard_group.cc:948), run only inside `checkpoint()` (:893) and at the open (shard.cc:615); `counted()` fires `owe` only when `owed` was clear (shard_group.cc:939). The owed autocommit's `commit()` takes the turn before its try (shard.cc:862): at a replica that leads with `unapplied_` set, `caught_up()` (pool.cc:395) raises consensus's raw `rejected` when the lead is lost during the read (core.h:807 refuses pending reads NotLeader; shard_group.cc:1110-1125 does not map it). `autocommit` counts only errc::busy as pending (shard.cc:2330), so `autocommit_and_rearm` does not re-arm (handler.cc:4126-4131). The ex-leader then follows with its log past half and `owed` set: no apply schedules a checkpoint again, and only an unrelated merge output's commit, a freed file or a user's COMMIT/FLUSH can rescue it (a stream's chunks make no merges). With two copies its log fills and the A1 stall returns, permanently. The A3 table has no row for this exit ("the leader changes: `owed` and the task stand"). | file:line above; the no-D1 mutant 101a73 shows the same terminal state (raw "consensus call rejected", log left owed); probe 261224-154359-84e4d5 measures the cost | Every end of the owed autocommit leaves the scheduler armed: a failure before or in the checkpoint clears `owed` and re-arms debounced while `owes()` holds (one place, e.g. the autocommit's error path, or `owed` settled by the owed task's end rather than by `checkpoint()`); a table row for it. Test (fails without): the owed checkpoint's first turn fails once with a non-busy error (a test switch, as the probe's patch does), and A2's case still passes with both copies' logs cut. | the owed checkpoint always runs or stays scheduled | "" |
| C2 | no | defect | this branch | A failed checkpoint while owed re-fires at once: `settled()` calls `owe()` → `committer_commit` with no debounce (shard_group.cc:946-951, shard.cc:603). A failure that persists spins turn, capture and rejection, one L_INFO and one L_WARNING per round: e.g. a follower whose install is pending (`busy()` = `install_`, core.h:252, 1033; strata rethrows a Busy with no flight at once, group.hh:1488-1492). It ends when the install activates (the overcounted measure then publishes nothing fresh and the cut rises) or the index is fenced and replaced. | file:line | The same fix as C1: a failed owed checkpoint retries on the debounce (`schedule_autocommit`), a published one that left `owes()` true at once. | the owed checkpoint always runs or stays scheduled | "" |
| N1 | no | nit | this branch | `closes_notice` adds a blocking loop round trip and an L_INFO line to every group close in production (shard.cc:733, shard_group.cc:1002-1015), for the test's observable; with many indexes per host that is one more loop hop per close. | file:line | Keep, or emit the same line only at L_INFO when the log is past a threshold. Owner's call. | | |
| M1 | no | gap | main | cluster_server_root_write_handoff failed once in 4d9a21 ("replace unknown at node 2 in 2001 ms", test_cluster_node.cc:2319), in a binary that is the same source at base and head. | 261224-140004-4d9a21 log; build graph above | Hunt row for the lead (33a5c4 and ca1f98 give its rate). | | |

## Not run

- Probe 261224-154359-84e4d5 had not started (queued behind the x40 handoff probes in the quest's slot); its result
  sizes C1's consequence and is the rerun the fix's test must match.
- The x40 handoff probes 261224-142905-33a5c4 and 261224-142913-ca1f98 had not ended; question 5 does not depend on them.
- No live reproduction of the lead lost during the owed autocommit's barrier (C1's natural trigger); the probe
  injects the same exception class at the same site instead.
- C2's spin was not run; its trigger (an owed follower whose install is pending) is argued from consensus and strata.
- CI at dbdfaa30f was running; platforms are CI's.
