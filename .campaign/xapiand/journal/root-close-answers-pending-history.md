# root-close-answers-pending: journal history

Doing entries trimmed from the journal, oldest first.

- Round 1 code done at Xapiand:12859fef2 (from Xapiand:0c0eea2bf and 202a45581, re-done on master after
  request-deadline). Evidence queued (below).

- Fix round 1 (correctness review CHANGES, F1 blocking) at Xapiand:6a1869a9f: F1, N2 (D245), N3, N4 fixed; N1
  answered below; a suite break the review missed fixed (Rulings 8). Evidence re-queued at the fixed head.

- Suite b0842c at 585904e15 failed 3: request_deadline_waits (failed at 139023fc9's 71257d too: on_loop's waits
  unnamed) fixed at Xapiand:e26b3cd50 with Server::unbind's unbounded quiesce (Rulings 10, 11); master merged
  (Xapiand:a9ad1603f). The two ca_replace failures: attribution jobs 1a617e (head), 5dc350 (139023fc9), 306f9c
  (master 710ede62d), each rotate-stall/slow-stream/stall-control/quorum-loss-trusting x8 at -j4 (Rulings 12).

- CI 52761171144 failed harness/async_check: node.cc's on_loop/drain waits (779, 785, 822, 850)
  unclassified, row 103's sleep count stale. Classifying them in harness/async_allowlist.tsv (lead's
  assignment; allowlist added to the file set).

- Classified (Rulings 13): row 103's sleep count 2 -> 1 (drain()'s one sleep_for); a new [wait] allow row,
  count 4, for on_loop's wait_until and drain's declaration and two calls. Local `async_check.sh --strict`
  and `--strict --owed` (CI's commands): 608 hits, unclassified 0, owed 0, no stale row.

- For the lead, seen in `campaign brief`, not examined (outside this assignment): 261230-083308-288abb
  (seed-rejoin x100 at the head, A4) failed and is in no journal; 261230-073837-c58d59 (teardown tests,
  A1-A3) failed at a00e4c9d7; the brief names 261230-083304-aa77ae for A1-A3.

- Fix round 2 (re-review CHANGES at ef1a2307d, F2 blocking): the stop's bound keeps unbind's slice
  (`Server::unbind_reserve`, `Server::before_unbind`), every step before unbind ends by it (Rulings 14, 15); test
  unbind-reserve; N6, N7 fixed; docs. Code at Xapiand:e15ef5331, master merged at Xapiand:4a9b40b93. Mutant
  branch mutant/root-close-answers-pending/unbind-reserve-reverted (Xapiand:de041755c: `before_unbind` returns
  `deadline`). Sizing: local runs below; ASan probes 261230-133437-c23963 (closed_unbind at 4bbb1b7d8, fast path).

## Round 1-2 review findings and sizing (moved from the live journal at round 3)

- F1: fixed in Xapiand:6a1869a9f (node.cc unbind: `root_->close(deadline)`, left -> `root_left_`, false).
  Class: every wait in `unbind(deadline)` ends by its deadline. Sites: the closed root's close (fixed, test
  unbind-bound-closed, mutant 914a50), the transport's drain per loop (unbind-bound, mutant d0b166), the parts
  step (writer join, two rounds per loop: waits only on steps already queued, no peer; stated in the doc, not
  bounded). Confirming jobs: 201b25 + 914a50.
- N2: manager.cc passes the stop's `deadline` to `unbind` (D245); stop.md, control-plane.md, shard-groups.md,
  node-teardown.md state one bound per stop. Confirmed by reading; the suite b0842c covers the stop tests.
- N1: not fixable as asked; see Rulings 9.
- N3: TSan job 1208bc uses `-DFETCHCONTENT_BASE_DIR=$PWD/.deps-tsan` and `build-tsan`.
- N4: node-teardown.md: the fallbacks' outcome is unknown (the work can still commit; a retried admission meets
  its pin, M4); the parts step's waits stated.
- N5 (nit, not assigned): unchanged; the stops are now posted, so none rethrows into `~Node`.
- N6, N7: fixed (Rulings 18).

F2 sizing (quiet light, local build-ninja, RelWithDebInfo, load ~30 on 16 CPUs; not evidence): an idle closed
root's unbind with no deadline takes 15-74 ms (once 739 ms) right after quiesce, but 414-589 ms (27 runs) once the
node has idled 200 ms to 6 s after quiesce. Instrumented (not committed): all of it is RootRecords::close's group
close (`spawned(g->close())`, the consensus group's close); the home step answers at 0 ms, the transport's drain
and the parts take under 10 ms. With a 250 ms reserve unbind-reserve failed 10 of 10 (answered false at its
deadline); at 1.5 s it passed 9 of 9, unbind 312-417 ms. Why the consensus close takes ~450 ms after idling is not
examined (the consensus library, outside this quest): a finding for the lead.

Local iteration (quiet light, not evidence): at Xapiand:12859fef2 cluster_server_closed_unbind failed 3 of 3
("quiesce 0, unbind 0"); at 6a1869a9f it passed 3 of 3, and unbind-bound-closed answered false in 501 ms,
unbind-bound in 504 ms, close-join's stop 2389 ms, close-run/close-record 1 answer before the work ended.

## Rulings 1-13 (moved from the live journal at round 3, unchanged)

1. Ported Xapiand:0c0eea2bf's root fix as is (pending_ fallbacks answered in close's home step; record() through
   run()). The class: a RootRecords call whose answer was guarded by `alive_`; its sites were `run` and `record`,
   the only two with a caller's `done` (join/drop/refresh/repair have none; `replica()` answers by promise).
2. Beyond the prototype: each wait on a loop (`on_loop` in node.cc) waits for its answer only until the deadline;
   the prototype checked the deadline only between polls, so a held loop hung `unbind(deadline)` in `r.get()`.
   quiesce's stop step uses it too. unbind-bound holds loop 0 (the cluster port's accepts and the join hook run
   there) with a step that does not end, while an accepted connection's Links task awaits its first byte.
3. unbind answers false, not true, while a quiesce that did not end left the node running (Xapiand:12859fef2).
4. The manager's unbind bound is `cluster::unrequested.deadline()` (30 s), one of WaitBound's makers, not a new
   `now + 10 s`: no request waits on the drain and the stop's deadline may be spent. Past it, a warning and the
   abandoned `_Exit(EX_TEMPFAIL)`. The seeds' drain shares quiesce's deadline (one bound per call).
5. `~Node` waits with no deadline (a holder shows as a hung test, not a crash). A root close left at its deadline
   before its home step (`changing_`) answers nothing: the node is left and the process exits, as documented.
6. A3's "process leaves through the abandoned path" is the manager line above, read not tested: a process test is
   outside this quest's file set.
7. Docs: node-teardown.md is the note; shard-groups.md and cluster-membership.md (the prototype's b5c33769e) are
   outside the file set and left for the lead.
8. The reviewed code broke `cluster_server_closed_unbind` (tests/cluster/test_cluster_node.cc, outside the file
   set) deterministically: `quiesce(t0)` with a spent deadline waited for the stops with `wait_until(t0)`, which
   answers timeout, so quiesce answered false and unbind refused. The stops are now posted unwaited: every later
   wait on the home loop (seeds' drain, the root's close, the transport's drain) is FIFO behind them, so the wait
   added no ordering. One wait fewer; the test passes unchanged. Its header comment ("whatever time the stop has
   left") still holds for its own calls; the manager's unbind now takes the stop's deadline (D245).
9. N1: the mutant deleting node.cc's free-loop check (`if (now >= deadline) return false;` in `drain`) is
   equivalent outside a race no test can force: the next poll's `on_loop` waits with `wait_until(deadline)`, which
   past the deadline answers timeout unless the loop ran the poll before the wait began. The check stays as the
   deterministic bound for that race. A free-loop hold is not constructible on Node's surface either: the only
   Links task that outlives `transport->stop()` is the join hook, whose answer runs on loop 0, which the drain
   polls first, and a closed or quiesced root answers it at once. Lead: accept as is (recommended), or rule a
   test hook in Node (a held join hook) to exercise the branch, which would still not kill the mutant.
10. Census (request-deadline.md): rows for on_loop's `answer.wait_until(deadline)` (the stop's deadline) and
   `return answer.get()` ×2 (after a ready wait, no wait; with no deadline, `stop()`/`~Node`'s choice of none,
   which in the process runs only after the manager's unbind(deadline) answered true and polls nothing); drain's
   `milliseconds(5)` is one site now; `return r.get()` is gone; the parts step's `p.get_future().get()` row states
   it takes no deadline (node-teardown.md "the parts"). The census passes locally (169 rows, 0 failures).
11. F1's class swept to Server: `Server::unbind(deadline)` quiesced with `quiesce()` (no deadline) when no quiesce
   ran first; it passes `deadline` now. Read, not tested: no test constructs a cluster::Server, every caller
   (manager, Server::stop) quiesces first, and the wait needs an open node's seeds or root held.
12. ca_replace attribution: Node::quiesce/unbind run only at the process stop (manager.cc 1527/1653), never during
   a rotation, so 139023fc9..585904e15's diff is not on the failing path. Measured: rotate-stall, slow-stream,
   stall-control and quorum-loss-trusting x8 each at -j4 passed 32 of 32 at the head a9ad1603f (1a617e), at
   139023fc9 (5dc350) and at master 710ede62d (306f9c). Not reproduced on any side, so not attributed: neither
   shown ours nor shown pre-existing. The suite rerun at the head is the check; if it fails these again, the
   failure is the lead's to route (a not_leader during a link rotation under the full suite's load).
13. async_check (CI 52761171144): node.cc's on_loop/drain waits and drain's sleep are allowed, not owed. Their
   only callers are Node::quiesce and Node::unbind, reached from XapiandManager::join (main.cc's ManagerScope,
   the main thread), Server::quiesce/unbind/stop, ~Server (cluster_server.reset() in join) and ~Node: never a
   loop, and a wait on the loop it posts to would deadlock. Bound: the caller's deadline, the stop's one bound
   from join (D16, D245); ~Node/~Server pass none (Rulings 5).
- Fix round 3 (round 2's suite fd7747: test_node's two stop-bound tests; TSan 4267bd: schema/restore_deadline):
  lifecycle table and class sweep in "Round 3" below, written before the fix. Fix at Xapiand:96698255b (Rulings 19).
  Mutants: mutant/root-close-answers-pending/abandon-at-reserve (Xapiand:b7c427e00: Stop 1's wait and Stop 3's join
  by `goes_on`), mutant/root-close-answers-pending/unbind-reserve-reverted-r3 (Xapiand:b117fd48b: `before_unbind`
  returns `deadline`). Local (quiet light, not evidence): test_node's seven stop tests and unbind-reserve,
  unbind-bound(-closed) pass at the fix.

- Round 3's two gaps (lead's assignment, 2026-12-31), fixed at Xapiand:fe34407a5. (1) Suite 77f9a6's
  request_deadline_waits: "`SHUTDOWN_GRACE_MIN` names 0 waits": `stop_bounds` builds the quiesce's bound from the
  `now` it is handed, so join has no `now() +` for the gate to match; the table's row named no wait and is removed
  (the checker passes, 225 matches, 168 rows). (2) Mutant b7cc49 survived: the test timed the process's exit, and
  Stop 3's join waits for the held index to D either way (at f74fcae9d locally: "left running" at 510 ms, exit at
  2003 ms). The test now times the "left running" warning, Stop 2's own end: 2005 ms at the head, and the same
  local mutant FAILs `drained_in >= 2000 - 100`. Mutants rebased on fe34407a5 as `<name>-r3b` (patch-ids equal).

