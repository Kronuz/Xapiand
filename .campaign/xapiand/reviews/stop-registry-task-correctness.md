# stop-registry-task review: correctness

Commit: 277bf2db7
Verdict: CHANGES
Date: 2026-12-24

## Evidence I relied on

- A2: 261223-210015-b44931 (test_stop_quorum, 5 rounds beside 4 busy loops at 6cf876ff2; stops 1.48 to 1.98 s
  against 7 s). 277bf2db7 differs from it only by the master merge, outside the test's inputs; CI is green on the
  branch head 77439a497 (run 51496507022), which differs from 277bf2db7 only in the journal.
- Fails-without: 261223-210020-b44608 at the mutant 2d0f4c64d (the two `Node::quiesce` lines removed, nothing
  else: `git diff 277bf2db7 2d0f4c64d`): `FAIL: node3's stop ends in its own work: 27.62 s, under 7 s`, a FAIL
  line, not a timeout or a crash.
- A3: 261223-210024-057a48 (build-test at 6cf876ff2).
- A1: the journal's -vvv probe log (`index_delete::reconcile`, manager.cc:1275). afd0ca run 16 has the same shape
  (first drain to its 5 s limit, Stop 2 to the 35 s deadline), and reconcile is the only detached task a start posts
  before Ready (src/manager.cc:1273-1275).

## What I checked myself

Scripts in `.scratch/xapiand/review-stop-registry-task-correctness/` (`run.sh MODE...` runs `early_stop.py`, a
variant of test_stop_quorum's cluster: 12 tombstones naming node3, node2 down, node3 restarted beside node1):

- 261224-024407-06abc5 at 277bf2db7, FAILED (exit 1):
  - `ready` (SIGTERM within 1 ms of node3's "Ready to Rock": msg-1's case): `FAIL: node3's ready stop exits 0
    (-6)`. The stop itself took 0.11 s and no registry task outlived the drain (the quiesce works: gone2 to gone11
    answered unknown at once), but node3 aborted in the drain (S1). Then `FAIL: node3 starts again`.
  - `admitted` (SIGTERM at "admitted node 3", before Ready): the same abort, `FAIL: ... exits 0 (-6)`.
  - `acked` (20 writes acknowledged by node3 itself after its restart, then the test's frozen-node1 stop): 3 of 3
    passed; every acknowledged write read back at node1 and node3.
- 261224-024409-55be09 at the mutant 2d0f4c64d (the base's behavior: no map quiesce), failed as expected:
  `ready` reproduced msg-1's stall in round 4 (`exits 0 (75)`, `36.11 s`, a registry task outlived the drain),
  and `admitted` aborted (-6) in round 1, as at the head: S1 is there without this branch's change.
- 261224-034722-97e8c6 at the quest's base 12d5de49a (`ready`, `admitted`): the attribution run for S1, queued.

Question 1 (read: shard_map.cc:291-410, node.cc:586-611, manager.cc:1514-1590, server.cc:757-859): on the
remote path, a lookup begun before the quiesce ends within its ask (2 s, shard_map.cc:381) and `again` answers
unknown (361), the redirect skipped (396); one begun after answers unknown in `Server::read`/`tombstones`
(server.cc:843-856) or in `lookup_from` (shard_map.cc:323); one on a backoff timer answers unknown when it fires
(at most 1 s); reconcile's own retry sleep is cut by `stopping()` (index_delete.cc:843-846). The leading-replica
path is the exception (R1).

Question 2: no root lookup runs after a write's acknowledgment on these paths; a create or attributes write whose
lookup is cut answers unknown and is not acknowledged, and `again` takes a write only where `again_after` says the
root did not take it. The `acked` runs (3 of 3) are the evidence.

Question 3: not covered. The lookup half is (the 0.11 s stop above), but a SIGTERM at Ready or at admission
aborts the node (S1): reconcile's first leave read its record before the quiesce and is in `drop_holding`'s
`in_chore` when the drain resumes it.

Question 4: the 7 s is `ASK_BOUND + SHUTDOWN_GRACE`, named after `ask_bound` (shard_map.cc:261) and
`SHUTDOWN_GRACE` (manager.cc:389), copied as literals; the mutant dies on a FAIL line.

## Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| S1 | yes | defect | main, inside this quest's outcome (msg-1) | A stop right after a start aborts the node in Stop's drain (ASSERTS builds; a blocking wait on the drain thread otherwise). `drain_control` resumes the registry's tasks on the join thread through `run_control` (manager.cc:1471-1492), which runs the control io without marking the thread `reactor::inside_run()` (only `_rx->reactor.run()` does, manager.cc:837). A task that ends an `in_chore` there (index_delete.cc:384-388; here `drop_holding`'s write_intent, 614) destroys its `IndexChores`, whose destructor reaps the group on a worker only `if (group_ && reactor::inside_run())` (pool.cc:279) and otherwise destroys it inline: `~WorkGroup` waits, `check_may_block` (engine/sync.cc:48-63) sees a task on a scheduler thread and aborts. The branch does not cause it (its flag only turns unanswered lookups into unknown, and the drop runs after a present answer), but its outcome ("ends every index registry task inside the drain") and msg-1 ("if not, add the case") are this case. 97e8c6 at the base settles whether master aborts the same way. | 261224-024407-06abc5 log lines ~400-430 (stack: WorkGroup::wait < ~WorkGroup < ~IndexChores < in_chore<drop_holding> < asio_scheduler::post < run_control < join) | Run the drain's tasks as on the loop (mark the join thread inside_run for `run_control`, or reap whenever a task scheduler's thread destroys it); test: test_stop_quorum gains the SIGTERM-at-Ready case (`early_stop.py ready`), failing at 277bf2db7 (06abc5 is that run) | a registry task ended by the stop's drain runs as on the control loop | "" |
| R1 | no | gap | main | A lookup at a node that leads the root goes to `answer()` (shard_map.cc:327-341), whose root op completes through `RootRecords::run`; its continuation runs only `if (*alive)` (membership_root.cc:1415), and the root's close sets `*alive_ = false` (membership_root.cc:1504) before the group's close fails its pending reads. A lookup in that path at `Node::quiesce`'s root close is never answered: its task never ends and Stop 2 drains to 35 s, the quest's symptom at a stopping root leader whose read waits on a lost quorum. docs/mechanisms/stop.md's "A lookup in flight ends within its current ask's bound" overstates it. Not shown by a run. | file:line above | `run` answers its fallback once the root closed instead of dropping it; test: a leading map's read pending at the root's close answers unknown. Hunt candidate. | a root lookup in flight at an open node's quiesce ends within one ask | "" |
| R2 | no | nit | this branch | The `quiesce` unit case covers only the no-leader backoff; its "begun after" check passes without the `lookup_from` check, and the redirect skip has no test. The process test covers the change as a whole. | tests/cluster/test_shard_map.cc:407-430 | a case with a known leader whose ask is in flight | same as R1 | "" |
| R3 | no | nit | this branch | stop.md says local index work a detached task waits on is ended by Stop 3, but Stop 2's drain runs to the deadline before Stop 3. | docs/mechanisms/stop.md, "Root lookups at the stop", last paragraph | say what bounds that wait | doc accuracy | "" |

## Not run

- After S1's abort node3 did not start again within 30 s (`FAIL: node3 starts again`, 06abc5): the restart after
  an abort mid-`drop_holding` (an intent written, its drop not done) is unprobed; rerun `early_stop.py ready` on
  S1's fix and, if it still fails there, probe a kill -9 at the same point.
- R1 as a run (a stopping root leader with a read pending on a lost quorum).
- The registry's other detached tasks (manager.cc:185-292 replica steps and moves; pool.cc:1755 wakes) stopped
  mid-step; a SIGTERM before `Node` runs (`Node::quiesce` returns at `!running_`, node.cc:587).
- TSan on `quiesced_` (a plain bool, home loop only by reading).
