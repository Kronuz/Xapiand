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

## Re-check (fix round 1)

Commit: 1c9f2a659
Verdict: APPROVE
Date: 2026-12-21

Scope: `git diff 1e043d242..1c9f2a659 -- src tests docs`, questions 1-3 of the lead's re-check. The round's jobs ran at
Xapiand:72415125a, which differs from 1c9f2a659 only in the journal (`git diff --stat 72415125a 1c9f2a659 -- src tests
docs` is empty). I wrote no probe: neither question left a suspicion that code reading and the jobs below do not settle.

Evidence I relied on:

- 261221-193326-b152cd (plain): `close_home_late: close answered 0 in 201 ms; records fds 1 before, 1 after the home
  step ran`; `closed_unbind: quiesce 1, unbind 1 in 54 ms; records fds 1 before, -1 after`.
- 261221-193330-44d40c (mutant Xapiand:bc31d1b3a, the home step moves a `unique_ptr<Group>` into the promise again):
  FAIL test_cluster_node.cc:1917 `CHECK(after == before)`, fds 1 to -1. It reverts exactly F1's fix.
- 261221-193335-c8f3b3 (mutant Xapiand:bf55528c9, unbind closes the closed root with `now()`): FAIL
  test_cluster_node.cc:1943 `CHECK(after == -1)`, fds 1 to 1. It reverts exactly F2's fix.
- 261221-193338-d81e68 (TSan): held_learner x3 exits 75 in 7.1 to 7.2 s, tokens kept, no sanitizer report in any node
  log; root_close_in_flight x3 exits 0 in 2.1 to 2.4 s; close_home_late and closed_unbind pass.
- 261221-193322-3b1c3f (held_learner, plain): `node1 exits 75 ... (75 in 5.9 s)`; `the root keeps what it committed
  before the stop (['1', '2'], then ['1', '2'])`.
- 261221-195603-6f6ed7 (build and full ctest at 1c9f2a659): 238 of 238 passed.

### Status of the findings

| ID | Status | Evidence | Class | Regression |
|---|---|---|---|---|
| F1 | closed | membership_root.cc:1394-1407: the home step hands `group_.release()` through a shared `promise<Group*>`; a waiter that left drops only the future, so nothing owns the Group and it stays on its loop. The other left paths, read at membership_root.cc:1385-1428: the `changing_` path leaves before posting the home step, so `*alive_` stays true and a join's late home step installs its group in `group_` (1232-1240), which RootRecords keeps for the life of the process. A drop under way destroys its group only after its own `close(true)`, as on main (1250-1270). The strata-close path (1412-1415) and the `inflight` path (1421-1424) `release()`. A second close answers false (1366-1367). Fails-without: close_home_late, b152cd against 44d40c. | a left close never destroys what still runs on the loops | close_home_late |
| F2 | closed | node.cc:530-541, server.cc:762-768, manager.cc:1652-1654. A closed node is node 1 with no `open` file (server.cc:722); `listen()` sets `closed_` false before any joiner can dial (node.cc:71-85), and quiesce stops the control socket first, so no token create runs during the stop. A closed node's root is therefore a lone voter with no learner and no install flight. Its close without a deadline waits only for local work: no join is under way (`group_` is set at open), the home loop runs, and strata's checkpoint is local I/O. This is the quest base's own `root_->close()` call in unbind (Xapiand:8c0c37eaf), restored. Fails-without: closed_unbind, b152cd against c8f3b3. | no caller passes an expired deadline to the root's close | closed_unbind |
| F3 | closed | tests/cluster/test_root_close.py, test_held_learner: `code == EX_TEMPFAIL and took < STOP_BUDGET`. Passed at 3b1c3f and under TSan at d81e68. | the left stop's exit is the abandoned one, 75 | held_learner |
| F4 | open, on its ruling | tests/cluster/CMakeLists.txt:78 and 105 at 1c9f2a659 register neither held_learner nor the new close_home_late and closed_unbind. The ruling defers registration to one-zstd's landing. The journal's step for it (Blocked on 2) names `cluster_server_close_expired_idle`, a case that no longer exists. test_cluster_node.cc's `main` runs nothing for an unknown name and returns 0 ("OK: 0 checks passed"), so that ctest would pass vacuously while closed_unbind stayed out of the suite. The registration must name `close_home_late` and `closed_unbind`. | a fix's test runs in the suite | |
| N1 | closed | manager.cc:1518-1520 and 1549-1551 now say that the close and the control drain share the slice ahead of the graces, and that Stop 1 sizes the graces from what is left. | | |
| N2 | open (main) | The closed root's close in unbind now takes no deadline. Its other waits are unchanged: the transport drain (up to 10 s per loop, then a throw), the writer join and the loop barriers (node.cc:542-575), all on the quest base too. | | |
| N3 | closed | held_learner compares `token list` before the SIGTERM and after the restart (3b1c3f, d81e68). | | |
| N4 | open | Under TSan root_close_in_flight closes in 2.1 to 2.4 s, against its bound of about 5 s. Not measured under load. | | |

On question 2 (the Stop's overall budget): the deadline still bounds quiesce (an open node's root) and Stops 1 to 3.
After Stop 3, a closed node's unbind is bounded as on the quest base: by local I/O for its own root's checkpoint, then
by the drains' 10 s throws (N2). This round adds no wait that the base lacks. The round-0 deadline on that call was
what turned an idle close into exit 75 (F2).

New findings: none blocking.

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| N5 | no | gap | this branch | The journal's F4 step registers a case name that does not exist. This is a note on F4's closure, folded into its row above. | journal Blocked on 2; test_cluster_node.cc `main` | Name `close_home_late` and `closed_unbind` in the cluster_server foreach | a fix's test runs in the suite | |

Not run:

- The `changing_` left path (a join or drop under way at the deadline): argued from membership_root.cc:1232-1270, not
  probed.
- ASan of close_home_late and closed_unbind: the TSan run (d81e68) and the descriptor counts are all I have.
- held_learner and root_close_in_flight under load (N4).

## Re-check (F4)

Commit: 8ee57d3dc465
Verdict: APPROVE
Date: 2026-12-22

Scope: `git diff 1c9f2a659 8ee57d3dc -- harness/async_allowlist.tsv tests/cluster/CMakeLists.txt
tests/cluster/test_cluster_process.py tests/cluster/test_root_close.py`. The quest's own commits in that range are
Xapiand:aaafffbaa (the allowlist row) and Xapiand:1c69b4453 (registrations and the move). The rest of the diff came
from master: the `LZ4_OBJ` removals (Xapiand:a9ee01905, one-zstd) and the `pool.cc sleep_until` allowlist row. The final
merge Xapiand:8ee57d3dc changes only tests/cluster/test_node.cc against 1c69b4453, and none of these files. I wrote no
probe; reading the code and the jobs below settle all three questions.

Evidence I relied on:

- 261222-024758-d076b5 (build and full ctest at 1c69b4453, exit 0): 246 of 246 passed, including
  `cluster_server_close_home_late` (0.53 s), `cluster_server_closed_unbind` (0.35 s), `cluster_root_close_in_flight`
  (16.35 s) and `cluster_root_close_held_learner` (86.43 s, inside its TIMEOUT 300).
- CI run 51014070540 at 1c69b4453: success (build, unit, sanitizers; ci.yml runs `async_check`).

### Status of the findings

| ID | Status | Evidence | Class | Regression |
|---|---|---|---|---|
| F4 | closed | tests/cluster/CMakeLists.txt:78 adds `close_home_late closed_unbind` to the cluster_server foreach (TIMEOUT 120, SKIP_RETURN_CODE 77). Both names are in test_cluster_node.cc's case table (test_cluster_node.cc:2063, defined at 1901 and 1932), and `close_expired_idle` appears nowhere, so neither test passes vacuously (N5 closed). tests/cluster/CMakeLists.txt:111-114 registers `cluster_root_close_held_learner` and `cluster_root_close_in_flight` through test_root_close.py, with TIMEOUT 300, SKIP_RETURN_CODE 77 and CLUSTER_TEST_SERVER. Both names are keys of its `cases` dict. `root_close_in_flight` is gone from the cluster_process foreach, together with its TIMEOUT override. | a fix's test runs in the suite | close_home_late, closed_unbind, held_learner, in_flight |
| N5 | closed | As F4: the registration names the existing cases. | a fix's test runs in the suite | closed_unbind |

On question 2 (the move): test_root_close.py's `test_in_flight` matches the removed `test_root_close_in_flight` line
for line. The differences are the `t.` prefix on `ROUNDS`, `held_install`, `hung`, `ROOT_CLOSE_LEFT` and `check`, and
the label `in_flight` in its messages and in `held_install`'s `case` argument, which held_install uses only in its
prints. All five names are defined at module level in test_cluster_process.py: `ROUNDS` and `ROOT_CLOSE_LEFT` at
3402-3403, `held_install` at 3417, `hung` at 145 and `check` at 173. `signal` and `time` are imported by
test_root_close.py at 24 and 27. `ROUNDS` is never reassigned. `t.check` and `t.hung` write to `t.FAILURES` and
`t.HUNG`, which `t.run_case` and `t.rounds` read, so the failure accounting is unchanged. One thing is added:
test_root_close.py's harness, the same `t.run_case` and `t.rounds` path. `git grep root_close_in_flight` at 8ee57d3dc,
outside .campaign/, returns nothing: the docstring entry, the function and the `cases` key are all removed from
test_cluster_process.py.

On question 3 (the allowlist): harness/async_allowlist.tsv:90 is the journal's row (Blocked on 1), and it matches the
same text once whitespace is normalized. Its count is 5. async_check strips comments before it matches (async_check.py:69,
128), so the `<future>` include comment at membership_root.cc:29 is not a hit. The `wait` rule's hits in
membership_root.cc are `std::promise` at 60, 1177 and 1394, `f.wait()` at 1376 and `f.wait_until(deadline)` at 1379.
That is 5, all covered by the anchor, and the file has no other `wait`-rule hit (no `std::future`, `.join()`,
`condition_variable` or `drain(`). The note's "close() for its home step and the group's close up to its deadline"
fits 1376-1394. CI's strict check passed at 1c69b4453, and the merge after it does not touch the file.

New findings: none.

Not run: nothing new. N2 (main) and N4 (in_flight under load) stay as recorded above.
