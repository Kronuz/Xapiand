# root-close-deadline review: correctness

Commit: 1e043d242
Verdict: CHANGES
Date: 2026-12-21

Code reviewed: Xapiand:0b3098fa6 (code) and Xapiand:c7d65a89d (test); 1e043d242 and the probe's head
Xapiand:5f1e922b6 differ from them only in the journal.

## Evidence I relied on

- 261221-170714-ef8b95 (held_learner, plain): node1 exited 75 in 5.9 s with node3 stopped; node3 a voter after
  node1's restart (A1, A2 at the strata-close path).
- 261221-170717-d74d02 (mutant 0a8fccd1e, `in_time` without a deadline): FAIL "node1 exits within the 35 s stop
  budget (None in 45.0 s)". The mutant reverts the deadline the test depends on, so this result holds.
- 261221-170725-18b446 (TSan): held_learner x3 exits 75 in 7.1 s; root_close_in_flight x3 exits 0 in 1.7 to 3.2 s;
  no sanitizer reports in the node logs.
- 261221-170727-193548 (build and full ctest at 179a56c65): green.

Together these cover the strata-close left path (`!in_time(done)`, which releases the Group) and the clean path
(exit 0). They do not reach the other three left paths in `RootRecords::close`.

## What I checked myself

- Probe job 261221-184722-c34de7, scripts in
  `/Users/kronuz/code/Kronuz/Xapiand/.scratch/xapiand/review-root-close-deadline-correctness/`. `build.sh` builds
  `xapiand_cluster_test_server` from a copy of `$JOB_SRC` with `probe_cases.inc` added, in that directory's own
  build tree. `run.sh` runs two cases. Each case opens a lone-voter `RootRecords` through the test's `Standin` and
  writes one record. It counts the descriptors open on `records/`; the Group's `PosixIO` holds one for as long as
  the Group lives. The process then `_Exit`s, as a left stop does.
  - `close_home_late`: the home loop is held, then `close(now + 200 ms)` is called. It answered false in 200 ms.
    Once the home step ran, the records descriptors went from 1 to 0, so the Group was destroyed. FAIL.
  - `close_expired_idle`: an idle root (no learner, nothing in flight) closed with an already-passed deadline. It
    answered false (left), and the Group was destroyed again (1 to 0). FAIL.
- Read every wait in `RootRecords::close` (membership_root.cc:1361-1426). These are bounded by the deadline: the
  `changing_` loop, the home step, strata's close and the `inflight` loop. `g->index->close()` and the waits in
  Node::quiesce/unbind that come before or after it do not take the deadline (N2).
- manager.cc:1514-1531 and 1650-1667, the budget arithmetic: `root_by = min(deadline, max(deadline - http_stop,
  now + 250 ms))`. With the default 35 s bound, `http_stop` is 2 x 15 s, so `root_by` is asked + 5 s. The floor
  never goes past the deadline. With no HTTP service, `root_by` is the deadline. These are correct.
- Every left path goes to `abandoned_`, which runs `_Exit(EX_TEMPFAIL)`. No destructor of Server, Node or RootRecords
  runs between the leave and the exit (manager.cc has no `cluster_server` reset before line 1666). Exit 75 is the
  existing abandoned-stop code (docs/mechanisms/control-plane.md:70,80). Nothing in-tree supervises the process
  (no systemd, launchd or rc unit in contrib/). The process harness restarts node1 after 75 (held_learner A2).
- Callers that pass a deadline: only manager.cc:1528 (quiesce) and 1652 (unbind). Node::stop, Server::stop and the
  destructors keep the infinite default, as before.

## Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| F1 | yes | defect | this branch | A close left while the home step is still queued destroys the Group instead of leaving it on its loop. The home step moves `group_` into the shared promise (membership_root.cc:1397). After `!in_time(at_home)` (1399), the future is gone, so the shared state dies with the handler and runs `~Group` on the home loop. That happens without `close()`, while the transport still serves the raw `g` stored at membership_root.cc:565 and strata's loop still has the group attached ("destroyed with its chore idle and no call in flight", strata group.hh:229). The process then keeps running Stops 1 to 3 (up to about 30 s) before `_Exit`, so frames, an install request or a chore step can reach freed memory. The header and the journal both say the group "is left on its loop". | probe 261221-184722-c34de7 `close_home_late`: close answered 0 in 200 ms; records fds 1 before, 0 after the home step ran | When the waiter has left, the home step must keep the Group alive: release it, or have the step see a shared `left` flag and `release()`, as the strata-close path already does. Add a fails-without test in the suite: `close_home_late` above (fds unchanged after the home step), as a `cluster_server_*` case. | a left close never destroys what still runs on the loops | |
| F2 | yes | defect | this branch | The closed node's own root gets the raw stop deadline, with no floor (manager.cc:1652 → node.cc:539), and that deadline may already have passed. Stop 3's loop still breaks on a successful `join` after the deadline, because the clamp is at least 1 ms (manager.cc:1634). A closed node serves no cluster port, so it has no learner and no install flight, yet its idle close is left. The stop then exits 75 where it exited 0 before, and through F1 its Group is destroyed. | probe 261221-184722-c34de7 `close_expired_idle`: an idle root closed with a passed deadline answered 0 and its Group was destroyed (fds 1 to 0) | Either give unbind's close the same floor as quiesce's (`max(deadline, now + SHUTDOWN_GRACE_MIN)`), or have `close()` wait at least the shortest grace for the home step when nothing else is in flight. Test: `close_expired_idle` (an expired deadline on an idle root closes, answering true). | no caller passes an expired deadline to the root's close | |
| F3 | yes | gap | this branch | held_learner accepts any exit code within the budget (`code is not None and took < STOP_BUDGET`). A crash on the left path, for example a SIGSEGV from F1's class, passes A1 as long as the warning line was logged first. The ruled contract is exit 75. | tests/cluster/test_root_close.py, the `t.check(code is not None and took < STOP_BUDGET ...)` in test_held_learner | Check `code == 75` (EX_TEMPFAIL). | the left stop's exit is the abandoned one, 75 | |
| F4 | yes | gap | this branch | held_learner is not registered with ctest (tests/cluster/CMakeLists.txt:105-111 lists root_close_in_flight only), so A1's test is not in the suite or CI. Proof standard 2 asks for the failing test in the suite. The journal's Blocked on already asks the lead for this registration. | tests/cluster/CMakeLists.txt:105 | Register `cluster_root_close_held_learner` (the lead's file-set ruling first). | a fix's test runs in the suite | |
| N1 | no | nit | this branch | The manager.cc comment and the doc row say the root close "leaves the HTTP stop its two graces". In fact Stop 1 recomputes its grace from what is left (`http_shutdown_grace(left)`, manager.cc:1567), so a 5 s root close shrinks each grace from 15 s to 12.5 s, and `drain_control` shares the same first 5 s slice. The total stays within the budget. | manager.cc:1521-1531, 1552, 1566-1567 | Reword: the close and the control drain share the slice ahead of the graces. | | |
| N2 | no | gap | main | `Node::quiesce/unbind(deadline)` still have waits that ignore the deadline: `at_home` and the seeds drain (up to 10 s, then a throw) before the close, and the transport drain (up to 10 s per loop), the writer join and the shard-map and loop barriers after it (node.cc:510-520, 544-575). These predate this quest and do not involve the install flight. | node.cc:518-520, 545-556 | Hunt candidate: bound them by the deadline or rename. | the stop ends by its deadline | |
| N3 | no | gap | this branch | held_learner does not check that the root write made just before the SIGTERM (`one.create(...)`) survives the left close and restart. The design covers it (strata's journal is flushed in full, a left close writes nothing past the refused checkpoint, and `_Exit` there is a crash), but the test does not show it. | tests/cluster/test_root_close.py, test_held_learner | After the restart, read the root version, or the token, and compare it with the value before SIGTERM. | a left close loses nothing committed | |
| N4 | no | nit | this branch | root_close_in_flight's clean close took up to 3.2 s under TSan against a root bound of about 5 s. On a loaded runner it may flip to 75, and its check would then fail as a flake. Not measured under load. | 261221-170725-18b446 | Watch it in CI. If it flips, run its rounds with hogs. | | |

## Not run

- held_learner and root_close_in_flight under load (`ROUNDS HOGS`): not run; the TSan x3 timings are all I have (N4).
- Left close in the `changing_` path (a join or drop under way at the deadline) and in the `inflight` path: not probed.
  Both release or keep the Group by code reading (the join's late home step installs it; `inflight` releases it).
- ASan or TSan of the probes: the fds count shows F1's destruction directly. The use-after-free that follows it in a
  process is argued from membership_root.cc:565 and strata group.hh:229, not run.
- A process-level reproduction of F2 (a closed cluster of one whose Stop 1 uses the whole budget).
