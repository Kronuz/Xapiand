# root-close-answers-pending: journal

State: waiting on jobs (evidence round at a9904b977; ids follow): build-test rerun after 0ca9d5 failed on the stall-control stream flake and a silent node2 death in parity delete_refused; 261231-121351-3faf47 loops delete_refused 20x
Quest: .campaign/xapiand/quests/root-close-answers-pending.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- Design re-check at fe34407a5 (reviews/...-design.md, Xapiand:ddb27794a): CHANGES, G2. Fixed at Xapiand:01d39ec9a:
  test_node `a_chore_running_past_the_bound_abandons_the_stop` (the held chore released at D + 500 ms in a 4 s
  bound; exit 75, the chores' warning, no "CHORE_FRAME destroyed under its chore", which the frame's destructor
  writes itself). Local (quiet light): passes at the head (warning and exit at D + 1 ms / + 26 ms); at the
  abandon-only mutant (mutant/root-close-answers-pending/r3-cancel-abandon-reverted, Xapiand:4aed84ec0) FAIL
  `CHECK(!destroyed)`: the frame is destroyed under the running chore. Mutants rebased on 01d39ec9a as `<name>-r3c`.

## Next

1. Lead: when the build-test rerun and CI at a9904b977 pass (or fail only on known flakes), land.

## Round 3: the stop's lifecycle and class sweep

The lifecycle table and the class sweep are in docs/mechanisms/stop.md ("The bound of each step") and
`XapiandManager::stop_bounds`; the round's working text is in git history (before this commit).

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

Rounds 3b, 3 and 2 (code fe34407a5, af0737909, 4a9b40b93): superseded; their jobs and attribution are in git
history of this journal (before Xapiand:bc7379383).

Round 3d (master merge, code Xapiand:a9904b977): reruns 8bbb23, bbd826, 4b6e6f, 4bfc02 (A1-A3) and 5fca16 (A4,
seed-rejoin x100) passed. build-test 0ca9d5 failed 2 of 351: cluster_ca_replace_process_stall-control (stream 2
503 not_leader, the same mode as 1d95d1, d6b746, e7fcf8, 418756 since 12-25) and cluster_parity_delete_refused
(node2 died after "Servers listening", no signal or trace; looped 20x in 3faf47). 7c2c0d, 603042, 3bb24c
cancelled by the lead (old commit, superseded by c2ad95/2fc768).

| Criterion | Evidence |
|---|---|
| A1 | 261231-101620-8bbb23, 261231-101620-bbd826, 261231-101621-4b6e6f, 261231-101621-4bfc02; fails without: 261230-073845-979c10 |
| A2 | 261231-101620-8bbb23, 261231-101620-bbd826, 261231-101621-4b6e6f, 261231-101621-4bfc02; fails without: 261230-073849-3f951b, 261230-073852-6d878a |
| A3 | 261231-101620-8bbb23, 261231-101620-bbd826, 261231-101621-4b6e6f, 261231-101621-4bfc02; fails without: 261230-073842-ab2100, 261230-073855-4c7971, 261230-141638-0cfbb2, 261230-234124-98844e, 261230-234131-2842ab, 261230-234141-03d4f8, 261230-234159-91eb0e, 261230-234211-5340a6, 261230-234220-2c7146, 261231-062423-b2a206, 261231-062428-3f55e5, 261231-062433-50717f, 261231-062438-9528a3, 261231-062443-242451, 261231-062449-f98699, 261231-062453-7e1224, 261231-062459-50a13e |
| A4 | 261231-101621-5fca16; fails without: 261230-010311-07a688 |
| A5 | [ci] CI at a9904b977 |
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
- F2 (rounds 2-3): superseded by D1/G1/G2 above; text in git history (before Xapiand:bc7379383).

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

Lead, 2026-12-31: Rulings 20 accepted: src/manager.h and tests/test_node.cc are in the file set.

