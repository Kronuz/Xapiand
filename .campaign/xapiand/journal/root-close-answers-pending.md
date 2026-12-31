# root-close-answers-pending: journal

State: working: fix round 3 (round 2's suite fd7747 and TSan 4267bd failed): lifecycle table, class sweep, attribution of the TSan failures
Quest: .campaign/xapiand/quests/root-close-answers-pending.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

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
- Fix round 3 (round 2's suite fd7747: test_node's two stop-bound tests; TSan 4267bd: schema/restore_deadline).
  Lifecycle table and class sweep below, written before any fix (the owner's third-round rule).

### Round 3: the stop's lifecycle (XapiandManager::join), D = the stop's bound, S = D - unbind_reserve (1.5 s)

"Ends at its bound" says what the stop does when the step is still running at its bound: *abandons* (the process
exits 75 after it, unbind never runs) or *goes on* (the next step runs). Before = round 1 (ef1a2307d; master for
every step but unbind); after = e15ef5331.

| Phase | Reads the bound | Before e15 | After e15 | Ends at its bound |
|---|---|---|---|---|
| quiesce (seeds' drain, open root's close) | `Server::quiesce(q)` | q = min(D, max(D - http_stop, now + 250 ms)) | same with S | abandons (root_left: Stop 1-3 run, no unbind, exit 75) |
| control pre-drain | `drain_control(.., false)` | D - http_stop | S - http_stop | goes on (Stop 2 drains the rest) |
| Stop 1 graces | `http_shutdown_grace(left)` | left = D - now | left = S - now | goes on (requests cut, destroyed) |
| Stop 1 wait | `shutdown_wait::wait(left)` | D - now | S - now | abandons ("unfinished item") |
| chores' cancel | `IndexChores::cancel_all` | D | S | goes on (a warning) |
| Stop 2 drains | `drain_control` x2, then the running check | D | S | abandons ("left running") |
| Stop 3 pool join | `database_pool->join` loop | D | S | abandons ("Shutdown abandoned the indexes") |
| unbind | `Server::unbind(D)` | D | D | abandons (exit 75, nothing unbound) |

What the reserve buys, step by step: a step that *goes on* and runs to S instead of D leaves the steps after it
the reserve: a real 75 -> 0 for a closed cluster of one (F2). A step that *abandons* and stops at S instead of D
only abandons 1.5 s earlier: unbind does not run after an abandon, so the reserve it kept is spent on nothing, and
a step that would have finished in (S, D) is abandoned where before it finished and unbind ran with what was left
(an idle closed root closes in 20-590 ms). So e15 is dominated at every abandoning step: no outcome it turns from
75 into 0, and two it makes worse (75 earlier than the bound; an abandon where the work would have finished). Both
failing tests are exactly these: the HTTP wait cut to its two 250 ms graces (S - now = 0.5 s in a 2 s bound) leaves
no time for the service's join ("unfinished item", so Stop 3 never names the index); Stop 3 abandons at 0.5 s, not
the bound ("stopped_in >= bound - 100"). F2's own scenario (Stop 3's join ending at D) exits 75 under e15 too:
only a floor past the bound (review option b, refused by Rulings 14) changes it.

Decision (Rulings 19): the tests' contract stands, "the stop ends at its bound, abandoning what it cannot finish";
the code is fixed. The reserve shapes only the steps that go on: the pre-drain, Stop 1's graces, the chores'
cancel end by S; every step that abandons (quiesce, Stop 1's wait, Stop 2's drains, Stop 3's join, unbind) keeps
D, as on master. unbind then has at least the reserve whenever the abandoning steps finished by S, which is all
e15 guaranteed too (past S, e15 abandoned).

### Round 3: class sweep, "a step that abandons the stop at its bound abandons at D, never earlier"

grep bound/stopped_in/unbind_reserve/before_unbind over src, tests, harness, docs:
- src/manager.cc join: the eight rows above; src/cluster/server.h: `unbind_reserve`, `before_unbind` (unchanged).
- tests/test_node.cc (outside the file set), bound 2 s unless noted: `shutdown_abandons...` (Stop 1 wait, Stop 3)
  FAILS at e15, passes with D; `registry_that_cannot_close...` (Stop 3) FAILS at e15 (stopped ~0.5 s), D: ~2 s;
  `autocommit_during_the_shutdown_drain` (pre-drain, Stop 2): http_in <= 1.8 s and stopped < 2.8 s hold in both,
  it does not check Stop 2 abandons at D (gap, below); `http_grace_follows...` arithmetic only; `write_waiting...`
  and `turn_comes_after_its_deadline` (25 s): graces 9.25 s at e15 vs 10 s, both pass (turn at 5 s / 503 at 8 s);
  `second_signal` (60 s), `stop_runs_in_its_stated_order`: unaffected.
- tests/cluster/test_cert_renewal.cc `unbind-reserve`: Node-level, quiesce(before_unbind(D)), unbind(D): still the
  contract for a stop whose steps end by S. `unbind-bound`, `unbind-bound-closed`: their own deadlines, unaffected.
- tests/cluster/test_cluster_node.cc closed_unbind: unbind() with no deadline; comments per Rulings 17.
- tests/test_stop_quorum.py, tests/cluster/test_root_close.py (STOP_BUDGET 35 s), test_cluster_process.py:278,
  harness/lua_bounds.py:148: the default 35 s bound, exit 0 well inside it; e15 moved quiesce's bound 1.5 s earlier
  (asked + 3.5 s instead of + 5 s), the fix moves it back.
- docs: stop.md, control-plane.md, node-teardown.md, shard-groups.md, request-deadline.md state "every step before
  unbind ends by before_unbind": rewritten to the table's split.
Value tests per abandoning site: Stop 1 wait and Stop 3, test_node's two failing tests; unbind, unbind-bound-closed;
quiesce and Stop 2's drains: none checks the abandon point's time, and test_node.cc is outside the file set (Next).

## Next

1. Lead: when the round-2 jobs pass, a re-review of F2's fix (correctness); add tests/cluster/test_cluster_node.cc
   to the file set (Rulings 17).
2. Lead: confirm the fixes with the jobs below (`campaign accept root-close-answers-pending correctness --confirm
   F1=261230-015457-914a50 ...`, the suite 261230-015426-b0842c); rule N1 (Rulings 9).

## Blocked on

Nothing. The lead opened the evidence round with a truthful waiting State (campaign-v3 msg-1577) and queued
the jobs: suite a652b6; teardown tests c58d59 (A1-A3) and seed-rejoin x100 e6d5be (A4) after it; mutants at
their commits in slot xapiand-root-close-mutants: ab2100 (A3, 43af7f428), 979c10 (A1), 3f951b and 6d878a (A2),
4c7971 (A3) at 5d7719049. TSan 1208bc (A5) unchanged.

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

Round 2 (head 01f6cac67, code Xapiand:4a9b40b93): teardown tests 261230-141634-6144d0 (A1-A3, with unbind-reserve);
unbind-reserve at the mutant Xapiand:de041755c 261230-141638-0cfbb2 (must fail, A3); suite build-test
261230-141650-fd7747; TSan 25x 261230-141700-4267bd (f5604d rerun at the head; the lead cancelled f5604d). Probes:
ASan unbind-reserve x20 261230-141708-87c492 (the reserve's margin), ASan closed_unbind x20 261230-133437-c23963.
The rows below are round 1's; they move to these ids once the jobs pass.

| Criterion | Evidence |
|---|---|
| A1 | 261230-015449-201b25 (close-join passes at the head); 261230-015509-1cadbc (close-join at mutant Xapiand:5d7719049, fix reverted: must fail) |
| A2 | 261230-015449-201b25 (close-run, close-record pass); 261230-015515-7587ca (close-run at the mutant), 261230-015520-6f3ff3 (close-record at the mutant); the join hook's kind is A1's close-join |
| A3 | 261230-015449-201b25 (unbind-bound, unbind-bound-closed, cluster_server_closed_unbind pass); 261230-015526-d0b166 (unbind-bound at Xapiand:5d7719049); 261230-015457-914a50 (unbind-bound-closed at Xapiand:43af7f428, F1's fix alone reverted: must fail) |
| A4 | 261230-015541-e145ba (seed-rejoin x100 at the head); 261230-010311-07a688 (x60, master's test with the 500 ms mutant Xapiand:b72dca61f: must fail; its commit is unchanged) |
| A5 | [ci] CI on the pushed branch; build-test 261230-015426-b0842c; TSan 25x of the teardown suites 261230-101820-f5604d (1208bc moved to the head) (own dependency tree `.deps-tsan`, N3; a --long probe) |
| A6 | `docs/mechanisms/node-teardown.md` |

Mutant branches (pushed): mutant/root-close-answers-pending/fix-reverted-r1 (Xapiand:5d7719049: 9a22aa524's master
bodies of membership_root.* and Node::quiesce/unbind on the fixed head, the deadline kept and ignored),
mutant/root-close-answers-pending/closed-close-no-deadline (Xapiand:43af7f428: the head with the closed root's
`close(deadline)` back to `close()`), mutant/root-close-answers-pending/save-reload-500ms (Xapiand:b72dca61f).
Superseded: round 0's jobs at a13cf7de7 (94014e, 435208, 4e4f81, 03b6f6, b2d2f8, 0fdd5c, 71257d, b4daf7).

Review findings, by id:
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
- F2 (round 2): fixed in Xapiand:e15ef5331 (Rulings 14-15). Class: every step before unbind ends by
  `Server::before_unbind(deadline)`, so unbind(deadline) has the reserve. Sites: Stop 3's pool join, the quiesce's
  bound, the control drain ahead of the HTTP stop, the HTTP stop's `left`, `IndexChores::cancel_all`, Stop 2's
  autocommit and control drains (all through `stops` in `XapiandManager::join`). Test: unbind-reserve (the
  process-level stop is not testable in the file set, Rulings 6); its fails-without at the mutant above. Each site
  shares the one `stops` value, so one test covers the computation; the per-site ordering is read, not tested.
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

## Result

<When the round's jobs pass: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Rulings I made

(14 is the lead's, recorded here.)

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
14. Lead ruling (fix round 2, F2): keep D16's one bound and reserve a slice of it for unbind. Stop 3 joins the pool
   by `deadline - unbind_reserve` and unbind gets `deadline` itself, so unbind always has at least the reserve and
   nothing runs past the one bound. The reserve is sized from measurement, a named constant, no floor past the bound.
15. F2's class, "every step before unbind ends by `before_unbind(deadline)`", swept to its sites: Stop 3's pool join
   (the ruling's), and with it the quiesce's bound, the control drain ahead of the HTTP stop, the HTTP stop's
   `left`, `IndexChores::cancel_all`, and Stop 2's two drains. Each took `deadline`, so any of them ending late (a
   drain whose last task ends at the deadline) left unbind nothing, as Stop 3 did. One name, `stops` in
   `XapiandManager::join`, is `before_unbind(deadline)` with a cluster and `deadline` without one (no unbind, no
   reserve). The HTTP stop's two graces lose the 250 ms in cluster mode; D16's 35 s total is unchanged.
16. The reserve lives on `cluster::Server` (`unbind_reserve`, `before_unbind`): the manager's interface to the
   stop, and server.h is already the manager's include; node.h is not. The test calls Node directly
   (test_cert_renewal.cc, beside unbind-bound-closed), sharing a new `closed_founder` child-process helper.
17. closed_unbind's two comments (tests/cluster/test_cluster_node.cc, outside the file set) fixed as the lead's
   assignment directs: the lead adds that file to the file set, or reverts that hunk.
18. N7: the quiesce warning names "the seeds' drain or the root's close". N6: node-teardown.md's unbind-stop row
   names the closed root's `index->close()` (local disk work, no deadline).

