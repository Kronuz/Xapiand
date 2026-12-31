# root-close-answers-pending: journal

State: waiting on jobs 261231-062414-d7776a 261231-062418-8379ce 261231-062423-b2a206 261231-062428-3f55e5 261231-062433-50717f 261231-062438-9528a3 261231-062443-242451 261231-062449-f98699 261231-062453-7e1224 261231-062459-50a13e 261231-062502-c2ad95 261231-062505-2fc768 261230-234241-7c2c0d 261230-234259-603042 261230-234309-3bb24c (evidence round at fb590772c)
Quest: .campaign/xapiand/quests/root-close-answers-pending.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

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
- Design re-check at fe34407a5 (reviews/...-design.md, Xapiand:ddb27794a): CHANGES, G2. Fixed at Xapiand:01d39ec9a:
  test_node `a_chore_running_past_the_bound_abandons_the_stop` (the held chore released at D + 500 ms in a 4 s
  bound; exit 75, the chores' warning, no "CHORE_FRAME destroyed under its chore", which the frame's destructor
  writes itself). Local (quiet light): passes at the head (warning and exit at D + 1 ms / + 26 ms); at the
  abandon-only mutant (mutant/root-close-answers-pending/r3-cancel-abandon-reverted, Xapiand:4aed84ec0) FAIL
  `CHECK(!destroyed)`: the frame is destroyed under the running chore. Mutants rebased on 01d39ec9a as `<name>-r3c`.

## Next

1. Lead: when the round's jobs pass, the design re-review of af0737909 (D1, G1); add src/manager.h and
   tests/test_node.cc to the file set (Rulings 20) and tests/cluster/test_cluster_node.cc (Rulings 17).
2. Lead: confirm F1 with 201b25 + 914a50; rule N1 (Rulings 9); design N3, N5 (owner's calls), N4 (hunt row).

## Round 3: the stop's lifecycle and class sweep

### The stop's lifecycle (XapiandManager::join), D = the stop's bound, S = D - unbind_reserve (1.5 s)

"Ends at its bound" says what the stop does when the step is still running at its bound: *abandons* (the process
exits 75 after it, unbind never runs) or *goes on* (the next step runs). Before = round 1 (ef1a2307d; master for
every step but unbind); after = e15ef5331.

| Phase | Reads the bound | Before e15 | After e15 | 96698255b | af0737909 (`stop_bounds`) | Ends at its bound |
|---|---|---|---|---|---|---|
| quiesce (seeds' drain, open root's close) | `Server::quiesce(q)` | q = min(D, max(D - http_stop, now + 250 ms)) | same with S | D (before) | quiesce: same | abandons (root_left: Stop 1-3 run, no unbind, exit 75) |
| control pre-drain | `drain_control(.., false)` | D - http_stop | S - http_stop | S - http_stop | pre_drain: S - http_stop | goes on (Stop 2 drains the rest) |
| Stop 1 graces | `http_shutdown_grace(left)` | left = D - now | left = S - now | S - now | graces: S | goes on (requests cut, destroyed) |
| Stop 1 wait | `shutdown_wait::wait(left)` | D - now | S - now | D - now | wait: D | abandons ("unfinished item") |
| chores' cancel | `IndexChores::cancel_all` | D | S | S | cancel: D | goes on (a warning) until af0737909; abandons there (D1: no task is destroyed under a running chore) |
| Stop 2 drains | `drain_control` x2, then the running check | D | S | D | drains: D | abandons ("left running") |
| Stop 3 pool join | `database_pool->join` loop | D | S | D | join: D | abandons ("Shutdown abandoned the indexes") |
| unbind | `Server::unbind(D)` | D | D | D | unbind: D | abandons (exit 75, nothing unbound) |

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

With S = D when no unbind follows: no cluster, or a left quiesce (af0737909, review N2).

Decision (Rulings 19, the lead's converge ruling; D1 moved the cancel to the abandoning steps, Rulings 20): the tests' contract stands, "the stop ends at its bound, abandoning what it cannot finish";
the code is fixed. The reserve shapes only the steps that go on: the pre-drain, Stop 1's graces, the chores'
cancel end by S; every step that abandons (quiesce, Stop 1's wait, Stop 2's drains, Stop 3's join, unbind) keeps
D, as on master. unbind then has at least the reserve whenever the abandoning steps finished by S, which is all
e15 guaranteed too (past S, e15 abandoned).


### Class sweep, "a step that abandons the stop at its bound abandons at D, never earlier"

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

## Blocked on

Nothing for this round: the converge ruling is the lead's (quest file, 2026-12-30) and waits for a design APPROVE
after af0737909.

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here. A row cites only
what proves its criterion. Name the other jobs examined below the table; answer each message by its id (msg-N).

Round 3c (code Xapiand:01d39ec9a, evidence round at fb590772c; G2): suite build-test 261231-062414-d7776a; teardown
+ test_node 261231-062418-8379ce (A1-A3, with the new past-the-bound case); mutants on 01d39ec9a (`<name>-r3c`, same
patch-ids), each `--for A3 --fails-without` (must FAIL): b2a206 pre-drain (dcfe1abf2), 3f55e5 graces (2a34bf6ae),
50717f cancel at S (0d0c489ca), 9528a3 Stop 2 at S (b78b860be), 242451 wait and join at S (7fbd4adc1; N6: both
tests run, either failing fails it), f98699 unbind at S (bbba8b9a0), 7e1224 no reserve (4c08857d1; N7: both
counted), 50a13e abandon-only, G2's mutant (r3-cancel-abandon-reverted, 4aed84ec0). Probes (--long): ASan
past-the-bound 3x at the head 261231-062502-c2ad95 (must pass), at 4aed84ec0 261231-062505-2fc768 (must FAIL or
show the use-after-free). 7c2c0d, 603042, 3bb24c still queued and left (src unchanged since af0737909). Superseded
by 01d39ec9a, not cancelled (contributors cancel nothing here; the lead's call): round 3b's f74231 (running),
b3619d and the seven -r3b mutants 9a8366 ed6a85 e40595 e85e83 df5e12 aaaa27 5a0f40.
Design re-check nits: N6, N7 fixed in the job commands above. N8 (no test of join's recompute after a left
quiesce, manager.cc:1550; a mutant dropping it costs a left quiesce 1.5 s of grace): not done, optional per the
review; it needs a quiesce held past its slice in a process test, not trivial.

Round 3b (code Xapiand:fe34407a5, evidence round at fc36e8230): suite build-test 261231-060749-f74231; teardown +
test_node 261231-060806-b3619d (A1-A3); the seven mutants rebased on fe34407a5 (`<name>-r3b`), each `--for A3
--fails-without` (must FAIL): 9a8366 pre-drain at master's bound (4909b591e), ed6a85 graces from D (090d41f42),
e40595 cancel goes on at S (b34158942), e85e83 Stop 2 at S (694130a84, b7cc49's survivor), df5e12 wait and join at
S (7fe316e92), aaaa27 unbind at S (36e75f273), 5a0f40 no reserve (1e04d64fa). Probes still queued from round 3,
left as they are: TSan 25x 7c2c0d, ASan held-chore 603042 (head, must pass) and 3bb24c (cancel mutant, must fail);
they ran at af0737909, whose src the round 3b code does not change (tests/test_node.cc and a doc only).

Round 3 (code Xapiand:af0737909, evidence round at 3f8e649b6): suite build-test 261230-234110-77f9a6; teardown +
test_node 261230-234116-7115e3 (A1-A3); mutants, each `--for A3 --fails-without` (must fail): 98844e pre-drain at
master's bound (a6df15601), 2842ab graces from D (27dc63775), 03d4f8 cancel goes on at S (a3c5f4b48), b7cc49 Stop 2
at S (f74fcae9d), 91eb0e wait and join at S (4730a73a6), 5340a6 unbind at S (7b4f2c9f7), 2c7146 no reserve
(06dc83ed3: unbind-reserve and the table). Probes (--long, no criterion): TSan 25x 261230-234241-7c2c0d; ASan
held-chore 3x at the head 261230-234259-603042 (must pass), at mutant a3c5f4b48 261230-234309-3bb24c (expected to
fail: ASan's use-after-free, or the test's FAIL). Superseded by af0737909: 261230-224748-9dd97c passed at 96698255b
(teardown + test_node); the 96698255b mutants b7c427e00 and b117fd48b were never queued.

| Criterion | Evidence |
|---|---|
| A1 | <8379ce (close-join)>; fails without: 261230-073845-979c10 |
| A2 | <8379ce (close-run, close-record)>; fails without: 261230-073849-3f951b, 261230-073852-6d878a |
| A3 | <8379ce (unbind-bound, unbind-bound-closed, unbind-reserve, closed_unbind, test_node)>; fails without: 261230-073842-ab2100, 261230-073855-4c7971, <b2a206, 3f55e5, 50717f, 9528a3, 242451, f98699, 7e1224, 50a13e> |
| A4 | <none passed: 288abb failed (seed-rejoin x100, lead's, not examined)>; 261230-010311-07a688 (500 ms mutant) |
| A5 | [ci] CI on the pushed branch; suite <d7776a>; TSan 25x <7c2c0d> |
| A6 | `docs/mechanisms/node-teardown.md`, `docs/mechanisms/stop.md` ("The bound of each step") |

Round 2's failures (code Xapiand:4a9b40b93): suite 261230-141650-fd7747 failed test_node's
`shutdown_abandons...` (:1435, :1436) and `registry_that_cannot_close...` (:2126): introduced by e15ef5331 (Round 3's
table; both pass locally at 96698255b). TSan 25x 261230-141700-4267bd failed cluster_process_schema_deadline and
restore_deadline ("node2's cache keeps d1's record with no root leader ..., in one of 3 stops", 503 with 0 asks).
Attribution, plain RelWithDebInfo, both tests 10x at -j2: at 4a9b40b93 261230-223237-9d45bf passed 20 of 20; at
master 1867e8246 261230-223242-4e4378 passed 20 of 20. Not reproduced on either side outside TSan, so not
attributed; hunt.md:855 has the same message on master arm64 (26725890b, a rerun passed), a load flake there, and
the fix moves quiesce's bound back to master's. Round 3's TSan 25x is the check; a TSan attribution at master
(a full TSan build there) is the lead's call if it fails again. Passed round 2: 6144d0 (teardown), 0cfbb2 (mutant
failed as it must). Probes 87c492, c23963 (ASan).

Mutant branches (pushed): mutant/root-close-answers-pending/fix-reverted-r1 (Xapiand:5d7719049),
closed-close-no-deadline (Xapiand:43af7f428), save-reload-500ms (Xapiand:b72dca61f), unbind-reserve-reverted
(Xapiand:de041755c), abandon-at-reserve (Xapiand:b7c427e00), unbind-reserve-reverted-r3 (Xapiand:b117fd48b).

Review findings, by id (closed ones and round 1-2 sizing in the history):
- Design re-check (at fe34407a5, CHANGES), G2 fixed in Xapiand:01d39ec9a. Class: the D16 bound shared by sequential
  steps, goes on vs abandons; each abandoning row needs a case that reaches its abandon. Sites: quiesce (master's,
  value in the unit test), Stop 1's wait and Stop 3 (registry/shutdown tests), the cancel (new: past the bound),
  Stop 2 (autocommit test, Stop 2's own end), unbind (unbind-bound-closed). Test: `a_chore_running_past_the_bound_
  abandons_the_stop`; mutant 4aed84ec0 (abandon only), plain 50a13e and ASan 2fc768.
- Design review (reviews/root-close-answers-pending-design.md at 96698255b, CHANGES), fixed in Xapiand:af0737909:
  - D1: the chores' cancel keeps D and abandons on false (no close, no destroy_roots). Class: the D16 bound shared by
    sequential steps, goes on vs abandons; sites: every row of the table, each now by `stop_bounds`. Test:
    test_node `a_chore_running_into_unbinds_reserve_is_waited_for` (a chore held to S + 250 ms in a 4 s bound;
    no warning, its awaiter's frame kept); fails at mutant r3-cancel-goes-on; ASan at the head and at that mutant.
  - G1: `XapiandManager::stop_bounds` is the table; join reads every row from it. Tests: test_node
    `the_stop_bounds_follow_the_lifecycle_table` (each row, with and without an unbind, at 35 s and 2 s) and the
    autocommit test's `stopped_in >= 1900` (Stop 2 at D). One mutant per row: r3-pre-drain-at-deadline,
    r3-graces-at-deadline, r3-cancel-goes-on, r3-drains-at-reserve, r3-wait-join-at-reserve, r3-unbind-at-reserve,
    r3-no-reserve (ids in Evidence). Going-on rows and unbind's D are checked through the helper; join's reading
    of each field is read, not tested (a process test cannot see a 1.5 s shift of the pre-drain or the graces).
  - N1: stop.md, node-teardown.md, control-plane.md name the quiesce's slice. N2: fixed (a left quiesce recomputes
    the bounds with no unbind to follow). N3 (two tail reserves, graces from S): owner's call, unchanged; the graces
    end by D - 5 s or at their floor either way. N4 (unbounded tail after unbind, main): a hunt row for the lead.
    N5 (F2's literal case exits 75; D245 does not record it): owner's call, for the lead's PLAN row.
- F2 (round 3): Xapiand:96698255b narrows round 2's class (Rulings 19): "a step whose end abandons the stop abandons
  at the bound; only the steps that go on end by `before_unbind`". Sites and tests: Stop 1's wait and Stop 3, test_node
  `shutdown_abandons...` and `registry_that_cannot_close...` (mutant b7c427e00); unbind, unbind-bound-closed; the
  reserve itself, unbind-reserve (mutant b117fd48b); quiesce and Stop 2's drains: read, no time-checking test
  (test_node.cc outside the file set). Round 2's text follows.
- F2 (round 2): fixed in Xapiand:e15ef5331 (Rulings 14-15). Class: every step before unbind ends by
  `Server::before_unbind(deadline)`, so unbind(deadline) has the reserve. Sites: Stop 3's pool join, the quiesce's
  bound, the control drain ahead of the HTTP stop, the HTTP stop's `left`, `IndexChores::cancel_all`, Stop 2's
  autocommit and control drains (all through `stops` in `XapiandManager::join`). Test: unbind-reserve (the
  process-level stop is not testable in the file set, Rulings 6); its fails-without at the mutant above. Each site
  shares the one `stops` value, so one test covers the computation; the per-site ordering is read, not tested.

## Result

<When the round's jobs pass: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Rulings I made

(14 is the lead's, recorded here.)

1-13: in root-close-answers-pending-history.md ("Rulings 1-13"), unchanged.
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
19. Round 3 (third round on the stop's bound): from the lifecycle table, the reserve is the right model only for the
   steps that go on past their end; at a step whose end abandons the stop, it ends the stop 1.5 s early and turns a
   late finish into an abandon, with no unbind to use what it kept. The tests' contract stands and the code is
   fixed: quiesce (its master formula), Stop 1's wait, Stop 2's drains and Stop 3's join take `deadline`; the
   control's first drain, Stop 1's graces and the chores' cancel take `goes_on` (renamed from `stops`). This
   changes Rulings 14's Stop 3 line, so the lead confirms it at the converge (Blocked on).
20. Design D1/G1 (lead's assignment): the cancel abandons on false and keeps D; the table lives in
   `XapiandManager::stop_bounds` (manager.h) and its tests in tests/test_node.cc, both outside the file set and
   written as the lead's message directs: the lead adds src/manager.h and tests/test_node.cc to it. The held-chore
   test's task is spawned on HTTP loop 0 by the test (an IndexChores of its own), not an HTTP request: the cancel
   waits for every IndexChores alive, and a request path has no hook to hold its chore.

Lead, 2026-12-31: Rulings 20 accepted: src/manager.h and tests/test_node.cc are in the file set. The design re-review
(fresh reviewer, the same lens) runs once this round's jobs end: the suite 77f9a6, 7115e3, the 7 per-row mutants and
the ASan held-chore pair (603042 at the head must pass, 3bb24c at the cancel mutant must fail).

