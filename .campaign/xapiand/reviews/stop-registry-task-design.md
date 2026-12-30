# Review: stop-registry-task, design lens

## Design check: converge ruling (Commit 22ad6cdda)

Commit: 22ad6cdda
Verdict: APPROVE

Scope: the lead's converge ruling of 2026-12-24 (quest file, Lead line 34). Read: the worktree journal at
22ad6cdda, the correctness review (accepted at 553d60b36), `git diff 553d60b36..22ad6cdda -- . ':!.campaign'`, the
merge's combined diff, and the a1 logs of 261224-100151-db8e20, -101720-82f936, -101721-bd2512, -101723-ab6936.

### 1. The master merge and the accepted fix

The merge leaves the fix as reviewed.
1. `src/database/pool.cc`, `src/cluster/shard_map.{h,cc}`, `src/cluster/node.cc` and
   `tests/cluster/test_shard_map.cc` are byte-identical at 553d60b36 and 22ad6cdda (`git diff --quiet`), and
   `git show --cc e052561fd` has no conflict hunks in them. `must_not_block()` (pool.cc:178, used at :293, :1221)
   and the quiesce registry (shard_map.cc:315-350, the redirect skip at :421) are the approved code.
2. What the merge changes near them: `membership_root.*` (root-pin-index: the pin and name index, a `scans`
   counter, and `admit` returning whether it applied a write), `shard.cc`/`pool.h` (RESTORE turns, deferred writes,
   test counters), `handler.cc` (`DocIndexer::commit`, a bulk path), `groups.*` (a test IO hook). None touches
   `RootRecords::run`'s `*alive` continuation or the root's close, so R1's description (a lookup at the root leader)
   holds unchanged.
3. `docs/mechanisms/stop.md` changed through master (10b1c28a7): the registry task list and Stop 2's deadline
   leaving tasks running (the correctness review's R3). Its "Root lookups at the stop" section is unchanged and
   still describes the quiesce.

### 2. The read-back failure in db8e20

On the evidence it is independent of the fix; that is not proven.
1. In the failing round (log:8326-8367) the fix's own checks pass: the frozen stop exits 0 in 1.15 s, and no
   registry task outlives the drain. The failure is in node3's next life: d0 and d1 each ran their 30 s `landed`
   bound, then d2..d19 read at once (the journal's timing, log:8403, 8441). A dropped replica would lose all 20.
2. The fix acts only in a quiescing process (`quiesced_`, set by `quiesce()` and fresh in each process) and in
   `~IndexChores`' choice of reap thread. The read runs in a new process that has not quiesced, through
   `Node::route`'s holder-in-place read (node.cc:701-703) and `DB_OPEN` (search_views.cc:2476-2480). I found no
   path from either change to that read.
3. What the 48 rounds prove: at the head's code (78bf2f21a and 14359d120 differ only in the test's prints) it is 1 of
   20 frozen rounds; at 553d60b36 it is 0 of 16, and at master 0 of 16. A rate of 25% or more at the head is
   excluded (0.75^16 ≈ 1%). A rate near 5% is not (0.95^16 ≈ 44%). 1 of 20 against 0 of 32 is no difference
   (one-sided p ≈ 0.38). So the probes rule out a frequent regression. They do not show the flake is pre-existing,
   and they do not tell the merge from the fix (F1, F2).

### 3. The evidence plan

It is enough to land, with one disposition set in advance (F3).
1. build-test and A3 (the suite) must rerun: the merge brings new tests (test_root_pin_index, test_root_admit_rate,
   test_indexing_restructure_*) and code outside the fix.
2. A1's fails-without (1ef543, mutant 5c141ee47 with `Node::quiesce` minus the map's quiesce) can be reused. The
   mutant reverts only fix lines that the merge did not touch, and 14359d120 adds prints only, with no verdict
   change. A1 at the head reruns as stop_quorum.
3. A2 reruns stop_quorum, 4 rounds beside 4 busy loops: at a ~5% rate per frozen round, it recurs about one run in
   five (1 - 0.95^4 ≈ 19%).
4. 14359d120 is right and sufficient to classify a recurrence: node3's last status and body, node1's answer (node1
   never restarts, so its replica is the reference), and the logs' lines naming kept. `http_get(port, path,
   timeout)` returns `(status, body)` and catches HTTPError (tests/cluster/test_cluster_process.py:1957-1964), so the
   print cannot replace the FAIL with an exception on an HTTP error. A sharper filter is F4, not needed to land.

### Findings

| ID | Blocking | Kind | Class | Regression | Where | Finding |
|---|---|---|---|---|---|---|
| F1 | no | gap | attribution | no | 261224-101723-ab6936 a1/log, every round | Master is no control for the fix: its frozen stop fails every round at 27.5-29.6 s, so node3 restarts on another schedule (node1 alone ~27 s longer). Only bd2512 (553d60b36) controls the merge, and the head's 1 of 20 against its 0 of 16 is not significant. The hunt row should say this, not "0 of 16 on master" as a like-for-like control. |
| F2 | no | gap | attribution | unknown | src/cluster/membership_root.cc (merge hunk @@ -1557 → +1631, `admit`) | The merge changes node3's restart path, and the journal's list ("no change on a PUT or a GET's path") omits it: a renewal admission (a known pin) writes nothing and no longer refreshes the root's copy. node3's restart is such a renewal. Name it in the hunt row as a candidate beside "pre-existing". |
| F3 | no | gap | process | no | quest file Lead 2026-12-24; journal Next 1 | The ruling does not say what happens if the read-back fails in the rerun (~19% at a 5% rate). Set it now: classify the recurrence with 14359d120's print. Unless node3's log ties the fault to the frozen life (the stop, the quiesce, a leave cut short), file it in the hunt row and do not loop the quest. A 404 at both nodes (a lost acknowledged write) goes to the owner as a durability defect, outside this quest. |
| F4 | no | nit | diagnostics | no | tests/test_stop_quorum.py:150-154 at 14359d120 | The "kept" filter misses lines that name a group by its id (e.g. "group 0000000000000008", db8e20 log:8381) and skips node2, a holder that may lead kept after the restart. To widen it, add kept's group id (the test's `group_holders` marker) and node2's log. |

Not run: no builds and no probe jobs, by design (every fact here was settled by reading). Not checked: every
caller of a quiesced lookup's `unknown` answer for a persisted decision (the correctness review's scope); the
merge's root-pin-index renewal path as a cause of a 503 at node3 (F2).
