# root-close-answers-pending review: design

Commit: Xapiand:96698255bc3029ab407e1ea06687f0f77d728c8c
Verdict: CHANGES
Date: 2026-12-30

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
