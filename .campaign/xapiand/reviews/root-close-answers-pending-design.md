# root-close-answers-pending review: design

Commit: Xapiand:01d39ec9ae42210d0dedd966f52de96818f03c9c
Verdict: APPROVE
Date: 2026-12-31

APPROVE: lands as is, at this commit's code, with no blocking finding. CHANGES: lands once each
blocking finding's fix and its test pass the suite at the fixed commit; with only nits, an APPROVE.
REJECT: the approach is wrong; the quest is re-planned. APPROVE pending J1 J2: an APPROVE once the
named jobs pass (a fails-without job by failing); the tool settles it, CHANGES naming a job that does
not pass, and reads it pending until then. A job still running is never a gap, nor a CHANGES. A
re-check after an APPROVE covers the diff since that APPROVE's commit; a new class outside the diff is
a new quest or a hunt row, not a CHANGES.

Design review of the converge ruling (Xapiand:f588fe905, quest file "Lead, 2026-12-30 (converge)") and its code,
Xapiand:96698255b. The branch head Xapiand:b422daeaa differs from it only in the journal. Scope: the stop's lifecycle in
`XapiandManager::join` (all eight rows of the journal's "Round 3" table and every step between them), read against
`git diff e15ef5331 96698255b -- src tests` and `git diff origin/master...96698255b -- src`.

## Evidence I relied on

None at this code is terminal. 261230-224748-9dd97c (teardown tests and test_node at b1080e179) is still queued. The
suite, TSan 25x and the two round-3 mutants (Xapiand:b7c427e00, Xapiand:b117fd48b) are not queued. CI at b422daeaa
could not be read (gh TLS timeout in `campaign status`). Round 2's failures (fd7747: test_node :1435-1436, :2126)
are the e15ef5331 behavior the table explains. The findings below rest on the code at the cited lines, not on a run.

## What I checked myself

No probe job: each finding is settled by `file:line`. The scripts directory was not needed.

1. The model. "The reserve shapes only the steps that go on; every step that abandons keeps D" is right for the
   abandoning steps. Giving one of them D instead of S never turns an exit 0 into 75: at S it abandons for certain,
   and from S to D it may still finish and leave unbind something. For the going-on steps, S leaves unbind the
   reserve only when every abandoning step after them also ends by S. node-teardown.md:55-56 says so, and the
   ruling's contract is exactly that. A general rule fits every row: a step's bound is D less the shares of the
   steps that still run after it ends at that bound. That is why the quiesce keeps master's `D - http_stop`
   (Stop 1-3 run after a left quiesce, unbind does not) and why Stop 1's wait, Stop 2 and Stop 3 keep D.
2. Classification. Row by row, the "ends at its bound" column matches what the code does next. But for the chores'
   cancel, going on is not safe, so the table puts that step in the wrong class (D1).
3. Bounds. No step overshoots D by more than a poll. `drain_control` overshoots by at most 10 ms (manager.cc:1472).
   Stop 3's join overshoots by at most 10 ms (manager.cc:1640), and unbind is then handed a spent deadline, which it
   answers false at once (node.cc:776-782). No abandoning step ends before D except the quiesce, whose earlier end
   is master's by design (N1). After a successful unbind, its tail, Stop 4 and the destructors take no deadline
   (N4, master's).
4. Tests against the table's rows (G1).

## Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| D1 | yes | defect | this branch | The table puts the chores' cancel among the steps that go on, but going on from its bound is not safe. `cancel_all` returns false while a chore still runs on the worker pool. The stop then warns and goes on to `http_service->close()` and `destroy_roots()`, which destroy the HTTP tasks still suspended on chores. Stop 1's wait ends when the reactors' `stop()` returns, not when the pinned work is done (shutdown_wait.h:71-93), so such a task can still exist at that point. A suspended task's frame holds the `ChoreAwaiter` the worker is executing: `co_await ChoreAwaiter{...}` in `IndexChores::run` (pool.cc:306). After `fn` returns, the worker writes `error` and reads `handle`/`sched` from that frame (pool.cc:145-169). Stop 2 abandons for this same reason ("awaiters its frame may not outlive", manager.cc:1611-1614). Master has this path at D, and there `_Exit` follows within milliseconds. Round 2 (e15ef5331) moved the bound to S and round 3 kept it. Now the stop runs Stop 2, Stop 3 and unbind live for up to `unbind_reserve` (1.5 s) after destroying those frames. A chore that ends in that window resumes into freed memory, and the stop may still exit 0. By the table's own rule the chores' cancel is an abandoning step. | manager.cc:1594-1598; pool.cc:145-169, 226-259, 306; pool.h:130-132; shutdown_wait.h:71-93; control-plane.md:54-55 | The chores' cancel keeps `deadline`. When it returns false, the stop abandons (`abandoned_ = true`, skipping `close`/`destroy_roots`, as after an abandoned HTTP stop), and the table row and docs move to "abandons". Test: hold an index chore running past `before_unbind(deadline)` and release it before the deadline. Expect no "Index chores were still running" and no destroyed frame; this fails at 96698255b. Run it once under ASan. If the abandon part is judged outside this quest, it is a hunt row (master has it at D), but the S bound is this branch's. | the D16 stop bound shared by sequential steps: goes on vs abandons | round 2 (Xapiand:e15ef5331) |
| G1 | yes | gap | this branch | The ruling says "Tests assert the table's rows". Three rows have value tests: Stop 1's wait (test_node `shutdown_abandons`, via "unfinished item" absent), Stop 3 (`registry_that_cannot_close`, stopped_in >= bound - 100) and the reserve's size at Node level (`unbind-reserve`). The missing rows follow. (1) Control pre-drain by `S - http_stop`, changed from master. `autocommit_during_the_shutdown_drain` checks `http_in <= 1800` ms, which holds at both 0 and 1500 ms (test_node.cc:1575). (2) Stop 1's graces from S, changed from master. At the 2 s bound both S and D floor to 250 ms (manager.cc:409-411, SHUTDOWN_RESERVE 5 s), and at 25 s both pass (journal sweep). (3) The chores' cancel (D1). (4) Stop 2's drains abandon at D. The autocommit test asserts 75, "left running" and `stopped_in < 2800`, but never `stopped_in >= 2000 - 100`, so Stop 2 at S passes it (test_node.cc:1566-1577). (5) The manager hands unbind D: only the Node-level `unbind-bound-closed` tests unbind's bound, so `unbind(goes_on)` would pass every test. (6) The F2 row, unbind has the reserve once the going-on steps used theirs: `unbind-reserve` computes `before_unbind` itself (test_cert_renewal.cc:642-646). Mutant b117fd48b fails it through the test's own sleep, not through the manager. No test fails if the manager's `goes_on` were `deadline` (master's pre-drain, graces and cancel). | test_node.cc:1419-1440, 1561-1578, 2117-2130; test_cert_renewal.cc:640-656; manager.cc:1516, 1556, 1572, 1594, 1607-1608, 1659 | Put the table in code: one pure helper (like `http_shutdown_grace`) returns each step's bound from `(deadline, now, cluster, http_stop)`. `join` reads every row from it, and a unit test asserts each row's value, with and without a cluster (S for the pre-drain, graces and, unless D1 changes it, the cancel; D for the wait, Stop 2, Stop 3 and unbind). Add `CHECK_GE(stopped_in, 2000 - 100)` to the autocommit test for row 4. One mutant per changed row (or one per helper field), each `--for A3 --fails-without`. | the D16 stop bound shared by sequential steps: goes on vs abandons | |
| N1 | no | nit | this branch | The ruling, stop.md:10 and node-teardown.md:52-53 say every abandoning step "abandons at the bound itself", the quiesce included. The quiesce's bound is master's `min(D, max(D - http_stop, now + 250 ms))` (manager.cc:1531, node-teardown.md:59-61): about asked + 5 s at the default bound, because Stop 1-3 still run after it is left. The code is right; the text should name the quiesce's slice. | manager.cc:1531; node-teardown.md:52-53, 59-61; stop.md:8-11 | Reword: "the quiesce keeps master's slice ahead of the graces; the others abandon at D". | the D16 stop bound shared by sequential steps: goes on vs abandons | |
| N2 | no | nit | this branch | Once the quiesce is left (`root_left`), no unbind follows, yet `goes_on` still holds back the reserve for one. The pre-drain, the graces and the chores' cancel then end 1.5 s early for nothing, the same waste Rulings 19 removed from the abandoning steps. | manager.cc:1516, 1531 | Compute `goes_on` after the quiesce: `cluster_server && !root_left ? before_unbind(deadline) : deadline`. | the D16 stop bound shared by sequential steps: goes on vs abandons | |
| N3 | no | nit | this branch | There are two tail reserves. `http_shutdown_grace` already leaves `SHUTDOWN_RESERVE` (5 s, "the rest of the shutdown") after the graces, and that exceeds `unbind_reserve` (1.5 s). Sizing the graces from S therefore cuts each grace by 0.75 s at the default bound without changing what unbind can get: the graces end by D - 5 s or at their 250 ms floor either way. | manager.cc:391-392, 409-411, 1572; server.h:145 | Either keep the graces on D and let SHUTDOWN_RESERVE name unbind as part of "the rest", or keep both and say why. Owner's call. Either way, one reserve per mechanism. | | |
| N4 | no | gap | main | Some steps after the drains take no deadline. Inside a successful unbind, the writer's join and the two rounds on every loop run after the drain (node.cc:855-865; node-teardown.md:42 says "not bounded"). After unbind, Stop 4's table commit and the destructors (manager.cc:1675-1700) do the same. The same holds on master. | node.cc:855-865; manager.cc:1675-1700 | Hunt candidate: a bound, or a statement in D16 that these steps fall outside it. | | |
| N5 | no | nit | this branch | F2's literal case is an abandoning step, such as Stop 3's join, that finishes after S. It still exits 75 where master exits 0 (unbind gets what is left). The ruling and node-teardown.md:55-56 state it, but PLAN's D245 row does not record that it reverses root-close-deadline F2's closure (F2's option (c)). This narrows user-visible behavior. | PLAN.md:445; node-teardown.md:55-56 | Owner's call. Keep (record it in D245), or floor unbind past D (F2 option b, refused by Rulings 14). | | |

## Not run

1. No probe for D1's reachability on the real request path (an HTTP request suspended on an index chore that runs
   past `before_unbind(deadline)`), and no ASan run. The fix's test is that probe, and the next round requires it.
2. No run of any test at 96698255b. 9dd97c is queued, and the suite, TSan 25x and both round-3 mutants are not
   queued.
3. Branch CI not read.
4. Not re-checked: the Node-level unbind/quiesce paths that the correctness lens owns (F1, A1-A3), and the
   `unbind_reserve` sizing measurement (Rulings 14).

## Re-check after the converge ruling (Commit: Xapiand:fe34407a574ef43e6794cc59519eff87cd47aa4b)

Commit: Xapiand:fe34407a574ef43e6794cc59519eff87cd47aa4b
Verdict: CHANGES
Date: 2026-12-31

The round above reviewed Xapiand:96698255b. This one reviews D1 and G1's fixes (Xapiand:af0737909, Xapiand:fe34407a5;
journal Rulings 20) against `git diff 96698255b fe34407a5 -- src tests docs`, and the whole stop in
`XapiandManager::join` (manager.cc:1525-1693) again, every row and the abandon exit, since the fix lands in that
lifecycle. The approved model for the abandoning steps is not re-opened.

### Evidence I relied on

None is terminal yet: the suite f74231, the targeted run b3619d and the seven mutants (9a8366 ed6a85 e40595 e85e83
df5e12 aaaa27 5a0f40) are queued at fc36e8230; TSan 7c2c0d and the ASan pair 603042/3bb24c are queued at 3f8e649b6.
CI at 3f9b27056 is running. Every finding below rests on `file:line`, not on a run. 3f8e649b6 and fe34407a5 have
the same src; they differ only in test_node.cc's autocommit test, so 7c2c0d (whose regex runs no test_node) and the
ASan pair (the held-chore test, unchanged) stand for this head's code once they pass.

### What I checked myself

No probe job: each question is settled by reading, and the one survivor below is deterministic (the test's chore
ends 1.25 s before the cancel's bound).

1. D1, the code: correct. `cancel_all(bounds.cancel)` takes D (manager.cc:424, 1612). On false the stop sets
   `abandoned_` and skips `close()`/`destroy_roots()` (manager.cc:1612-1618), and every later step that frees a frame
   is guarded by `!abandoned_`: Stop 2, the control loop's `destroy_roots` (manager.cc:1624-1647), and the resets
   after `_Exit(EX_TEMPFAIL)` (manager.cc:1686-1692). Stop 3 still runs, as after Stop 1's abandon (master's), and
   at a spent bound it makes one 1 ms join. Nothing is freed under a running chore. On true, the chores are idle:
   the HTTP loops are joined, so no HTTP task posts a new one before `destroy_roots`. A chore's resume only posts the
   handle (pool.cc:162-170) to a scheduler that is still alive.
2. D1, the test: it proves the bound row, not the abandon. The child releases the chore at bound - reserve + 250 ms
   (test_node.cc:1652, 1666), 1.25 s before D, so `cancel_all(D)` returns true and the false branch never runs
   there. Both cancel mutants (b34158942, a3c5f4b48) change the bound and the abandon together. They fail through the
   bound, at S: the "Index chores were still running" line, and under ASan the destroyed frame. A mutant that keeps D
   but goes on at false (master's code at D) passes every test (G2).
3. G1, the table: closed. `stop_bounds` (manager.cc:414-429, manager.h:157-173) holds all eight rows, and join reads
   every bound from it: quiesce :1547, pre-drain :1573, graces and wait :1588-1589, cancel :1612, Stop 2 :1627-1628,
   Stop 3 :1659/1663, unbind :1679. No other `deadline` or `goes_on` is left in join. `left` and the graces are
   measured from the call, as before. `test_the_stop_bounds_follow_the_lifecycle_table` checks each field's value
   with and without an unbind, at 35 s and 2 s, plus three literal 35 s values (quiesce at 5 s, pre-drain at 3.5 s,
   graces at 33.5 s). Its expected `goes_on` is `deadline - reserve`, written out rather than via `before_unbind`,
   so the F2 row (G1 (6)) is now checked at the manager's level. N2 is fixed (manager.cc:1550).
4. G1, the mutants, each against its own row. pre-drain (4909b591e), graces (090d41f42) and unbind (36e75f273) fail
   the unit test on their field. The cancel fails through its warning (point 2). Stop 2 (694130a84) fails through
   `drained_in >= 1900` (test_node.cc:1607), timed at the "left running" warning that Stop 2's drains end on. That is
   its own row, not the exit, which Stop 3's join holds to D either way. Stop 3 (7fe316e92) fails through
   `registry_that_cannot_close`'s exit time: nothing but `_Exit` follows Stop 3's abandon, so the time is its own
   row. `before_unbind` (1e04d64fa) fails through the unit test's pre-drain and graces values. Two job commands
   blur this (N6, N7). The quiesce row has no mutant: it is master's formula, and the unit test checks its value.
5. The docs (question 3): not a gap. The removed request-deadline.md row named `SHUTDOWN_GRACE_MIN`, a constant at
   no wait site. The quiesce's waits are the node's drain polls, and request-deadline.md:205-206 still names their
   bound ("its slice ahead of the HTTP stop's graces for quiesce, whole for unbind"). stop.md's new table gives the
   formula, `min(D, max(D - http_stop, start + 250 ms))`, and node-teardown.md:59-61 gives its floor and ceiling.
   control-plane.md:54-55 and 64-66, node-teardown.md:50-57 and stop.md:20-48 agree with the code. N1 is fixed.
6. Classification and bounds (question 4): every row's class matches what the code does next. No step overshoots D
   by more than a poll (cancel 1 ms, Stop 3 10 ms, `drain_control` 10 ms). No abandoning step ends before D except
   the quiesce's slice, which is master's by design. N3, N4 and N5 are unchanged and remain the owner's calls or
   the hunt row.

### Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| G2 | yes | gap | this branch | D1's fix has two halves: the cancel keeps D, and at false it abandons with nothing destroyed. Only the first has a fails-without test. The held chore ends before D, so the abandon branch never runs in any test (no test logs "Index chores were still running"). Reverting just that branch, so the stop goes on to `close()`/`destroy_roots()` at D as master does, destroys a suspended task's frame under a running chore and passes the suite. The round above asked for only the in-bound case; that is this gap's source. | manager.cc:1612-1618; test_node.cc:1652, 1666, 1685-1695; mutants b34158942/a3c5f4b48 change both halves at once | Add a second held-chore case whose chore runs past D (released at bound + 500 ms, or never). Its `Frame` destructor writes a line to unbuffered stderr, since `_Exit` ends the child before `CHORE_FRAME` prints. Expect exit 75, "Index chores were still running", and no frame-destroyed line. Mutant: `bounds.cancel = deadline` kept, the false branch going on to `close()`/`destroy_roots()`, `--for A3 --fails-without`. Run it once under ASan with the pair. | the D16 stop bound shared by sequential steps: goes on vs abandons | round 3 (Xapiand:af0737909) |
| N6 | no | nit | this branch | df5e12's command is `registry_that_cannot && shutdown_abandons`. When the join row fails first, the wait row's integration check never runs, so the job shows only the join row. The unit test still checks `wait == D`. | job 261231-060831-df5e12 spec | Split it into two jobs, or run both and fail if either fails. | | |
| N7 | no | nit | this branch | 5a0f40's command is `ctest unbind-reserve; test_node ...`, so its status is the unit test's alone and unbind-reserve's result is dropped. | job 261231-060839-5a0f40 spec | Join them so either failing fails the command, or drop the ctest. | | |
| N8 | no | nit | this branch | Nothing tests that join recomputes the bounds after a left quiesce (N2's fix). A mutant that drops manager.cc:1550 survives; it costs a left quiesce 1.5 s of grace and pre-drain, nothing worse. | manager.cc:1546-1551 | Optional: a case with the quiesce held past its slice that checks the graces are sized from D. | | |

### Not run

1. No probe: G2's surviving mutant was not built and run. The test's timing (test_node.cc:1652, 1666) settles it.
   Its fix test is the next round's required probe.
2. None of this round's queued jobs (suite f74231, b3619d, the seven mutants, TSan 7c2c0d, ASan 603042/3bb24c) had
   ended when I read them. This verdict does not stand in for them, and CI at 3f9b27056 was still running.
3. Not re-checked: the correctness lens's Node-level paths (F1, A1-A3), the `unbind_reserve` sizing, N3, N4 and N5
   (owner's calls or hunt).

## Re-check at 01d39ec9a (Commit: Xapiand:01d39ec9ae42210d0dedd966f52de96818f03c9c)

Commit: Xapiand:01d39ec9ae42210d0dedd966f52de96818f03c9c
Verdict: APPROVE
Date: 2026-12-31

The round above reviewed Xapiand:fe34407a5 and left G2. This one reviews G2's fix (Xapiand:01d39ec9a, tests only:
`git diff fe34407a5..01d39ec9a -- src tests docs` is tests/test_node.cc alone) and, since the fix closes a branch of
the stop's lifecycle, the whole stop in `XapiandManager::join` again (manager.cc:1515-1700 at 01d39ec9a) against the
converge ruling. The branch head Xapiand:7e29102fc differs from 01d39ec9a only in the journal.

### Evidence I relied on

- 261231-062414-d7776a: the suite at fb590772c (code = 01d39ec9a), 347 of 347.
- 261231-062418-8379ce: test_node (190 s, both held-chore tests and the stop_bounds unit test among its cases),
  unbind-reserve, unbind-bound(-closed), close-run/record/join and cluster_server_closed_unbind, all pass.
- 261231-062459-50a13e: G2's mutant Xapiand:4aed84ec0 (the cancel keeps D; at false it warns and goes on to
  `close()`/`destroy_roots()`), FAIL `tests/test_node.cc:1718: CHECK(!destroyed)`. I read the mutant's diff: it
  reverts only the abandon half (manager.cc:1612-1618), the bound unchanged.
- 261231-083516-2744ba: the chore-past-the-bound test 3x under ASan+UBSan at fb590772c, in its own tree
  (build-asan, .deps-asan), 5 checks pass each time. 261231-083518-c80873: the same at 4aed84ec0, FAIL
  `CHECK(!destroyed)` and `AddressSanitizer: use-after-poison`.
- The per-row mutants b2a206 (pre-drain), 3f55e5 (graces), 50717f (cancel at `before_unbind`), 9528a3 (Stop 2),
  242451 (wait and join), f98699 (unbind), 7e1224 (no reserve): each done, exit 1.
- CI at 7e29102fc failed only on cluster_ca_replace_process_cold-resigning "0 rounds judged" under ASan, recorded
  in hunt.md:877 (the ca_replace sampling-race family); test_ca_replace.py's one change on this branch is master's
  8f2e0a87e.

### What I checked myself

No probe job: the jobs above settle each question, and the rest is `file:line`.

1. G2, closed. D1's class has two halves, and each now has a test that fails without it.
   - The bound half (the cancel keeps D). The unit test checks `b.cancel == deadline` with and without an unbind
     at 35 s and 2 s (test_node.cc:1468-1492), and the in-bound test (chore released at S + 250 ms, expects exit 0
     and no chores' warning) fails when the cancel ends at S: 50717f.
   - The abandon half (at false, nothing is destroyed). `test_a_chore_running_past_the_bound_abandons_the_stop`
     releases the chore at D + 500 ms (test_node.cc:1706-1722). The frame's own destructor writes "CHORE_FRAME
     destroyed under its chore" while `running` is set (test_node.cc:1633-1638), so the line survives `_Exit`. The
     test expects 75, the warning and no such line. At 4aed84ec0 it fails (50a13e) and ASan sees the freed frame
     (c80873); at the head it passes 3x under ASan (2744ba). The 500 ms margin makes the mutant's failure
     deterministic: `cancel_all` returns false at D (pool.cc:243-260, 1 ms polls) and `destroy_roots` runs while
     the chore still sleeps.
2. The other seven rows and their branches.
   - pre-drain and graces: no branch (they go on); unit-tested values, mutants b2a206 and 3f55e5.
   - Stop 1's wait: finished, abandoned (`shutdown_abandons`), interrupted (`second_signal`).
   - Stop 2: abandons at D (`autocommit_during_the_shutdown_drain`, `drained_in`), mutant 9528a3.
   - Stop 3: abandons at D (`registry_that_cannot_close`), mutant 242451.
   - unbind: true in every cluster test; false at Node level only (`unbind-bound`, `unbind-bound-closed`). The
     manager's `abandoned_ = root_left || !unbind(...)` (manager.cc:1678-1683) is master's line (master
     manager.cc:1653), run by no process test (journal history Rulings 6): N11.
   - quiesce: true everywhere; its false branch (`root_left`: the warning, the bounds' recompute, exit 75 without
     unbind, manager.cc:1544-1551) is reached by no process test either. The branch is master's, the recompute is
     this branch's (N8). The only process checks that name it look for an old text (N9).
3. The table is one mechanism. `stop_bounds` (manager.cc:414-429, manager.h:157-173) is the only source: join reads
   `bounds.quiesce` :1547, `pre_drain` :1573, `wait` and `graces` :1588-1589, `cancel` :1612, `drains` :1627-1628,
   `join` :1659/1663, `unbind` :1679. `deadline` appears in join only as stop_bounds' argument (:1541, :1550), and
   `before_unbind` only inside stop_bounds (:418). `http_stop`, its one other input, comes from the full bound
   (:1539), as on master.
4. The abandon path does not free under the chore. After the cancel's false, `abandoned_` skips `close()`,
   `destroy_roots()`, Stop 2 and the control loop's `destroy_roots`, and `_Exit(EX_TEMPFAIL)` comes before every
   reset (manager.cc:1618-1647, 1686-1692). Stop 3 still runs, as after Stop 1's abandon on master, and with
   `bounds.join` = D already reached it makes one 1 ms join. Overshoot past D: 1 ms at the cancel, 10 ms at Stop 3.

### Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| G2 | no | gap | this branch | Closed. The abandon half of the chores' cancel has its own fails-without test, and the bound half keeps its unit and in-bound tests. | test_node.cc:1706-1722; 50a13e (FAIL), c80873 (ASan FAIL), 2744ba (ASan pass 3x), 50717f; manager.cc:1611-1619 | done | the D16 stop bound shared by sequential steps: goes on vs abandons | round 3 (Xapiand:af0737909) |
| N8 | no | nit | this branch | Carried: no test drops the bounds' recompute after a left quiesce. | manager.cc:1548-1551 | Optional, as above. | the D16 stop bound shared by sequential steps: goes on vs abandons | |
| N9 | no | nit | this branch | Round 0 (Xapiand:c334b93bf) reworded the quiesce's warning to "The cluster's quiesce (the seeds' drain or the root's close) did not end by the stop's deadline". `ROOT_CLOSE_LEFT` still holds the old "The cluster's root close did not end ...", so test_root_close.py's two "node1 leaves no root close" checks can no longer fail. harness_selftest.py's DEADLINES list "as it logs it" keeps the old line too. Nothing is lost today: run_case fails every case on any line matching DEADLINE_LINE's "did not end by the stop's deadline", which the new text has. | test_cluster_process.py:398-400, 3711, 3943-3945; test_root_close.py:81, 140; harness_selftest.py:46; manager.cc:1549 | Point `ROOT_CLOSE_LEFT` and the selftest's line at the new text. | | |
| N10 | no | nit | this branch | cluster-membership.md's `close()` row still says a closed node's own root closes at unbind "with no deadline ... must not be cut by a stop deadline already spent", and names the old warning. This branch passes the stop's deadline to that close (D245, F1). Rulings 7 left the file to the lead. | docs/mechanisms/cluster-membership.md:106; node.cc unbind's `root_->close(deadline)` | Reword to D245 and the reserve (node-teardown.md's text). | | |
| N11 | no | gap | main | The manager's two cluster abandon branches, a left quiesce and an unbind that answers false, end in exit 75 by reading. No process test reaches either; their Node-level halves are tested. Master has both lines. | manager.cc:1544-1551, 1678-1683; journal history Rulings 6 | Hunt candidate: a process test that holds the root's close (quiesce) and one that holds a loop at unbind, each expecting 75. | | |
| N3, N4, N5 | no | as above | as above | Unchanged: two tail reserves (owner's call), the unbounded tail after the drains (hunt), and an abandoning step that finishes in (S, D) exiting 75 where master exits 0, still not recorded in D245 (owner's call). | as above | as above | | |

### Not run

1. No probe job, so `.scratch/xapiand/review-root-close-answers-pending-design/` was not created.
2. TSan 25x (261230-234241-7c2c0d, A5) is still queued at af0737909, and the older ASan pair 603042/3bb24c is
   queued too. This verdict does not stand in for A5. Branch CI at 7e29102fc is red on the ca_replace flake only.
3. No process-level run of the manager's quiesce or unbind abandon (N11).
4. This session is a subagent of the lead, not a session titled `xapiand · reviewer root-close-answers-pending design`.
