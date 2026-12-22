# root-close-deadline: journal

State: ready for review (lead, 2026-12-22): F4 and msg-1's move done by the lead after one-zstd landed: tests/cluster/CMakeLists.txt registers cluster_server_close_home_late, cluster_server_closed_unbind, cluster_root_close_held_learner and cluster_root_close_in_flight (test_root_close.py, TIMEOUT 300); root_close_in_flight moved from test_cluster_process.py into test_root_close.py as in_flight; jobs below
Quest: .campaign/xapiand/quests/root-close-deadline.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- 2026-12-21 round 1 (plan (a), the quest's Decision): `RootRecords::close(deadline)` answers false when the
  deadline comes first (a join under way, the home step, strata's close behind a learner's install flight, or a step
  in flight): it leaves the Group on its loop (released, never destroyed) and the shared promises to the late steps.
  `Node::quiesce/unbind(deadline)` and `Server::quiesce/unbind(deadline)` answer it; a left root makes unbind do
  nothing. `XapiandManager::join` closes the root by `deadline - http_stop` (5 s of 35 s, the control drain's bound)
  and on false logs `The cluster's root close did not end by the stop's deadline: left to the next root leader`,
  skips unbind and exits as an abandoned stop (`_Exit(EX_TEMPFAIL)`). Test: tests/cluster/test_root_close.py
  `held_learner` (A1, A2). Doc: docs/mechanisms/cluster-membership.md's `close()` row (A3).
- Code at Xapiand:0b3098fa6 (floor: the close gets SHUTDOWN_GRACE_MIN at least, never past the deadline). Local
  probes (build/, quiet light): held_learner OK, node1 exited 75 in 6.1 s with node3 stopped, then node3 a voter
  after node1's restart; test_cluster_process.py root_close_in_flight OK, node1 exited 0 in 1.7 s.
- Test at Xapiand:c7d65a89d: every attempt's node logs are checked for sanitizer reports (for the TSan job).
- 2026-12-21 fix round 1 (review CHANGES at Xapiand:1e043d242, probe 261221-184722-c34de7 failed both cases):
  - F1: the home step hands the Group over unowned (`std::promise<Group*>`, `group_.release()`), so a waiter that left
    never destroys it: membership_root.cc close(), the `quiet` promise. Test: tests/cluster/test_cluster_node.cc
    `close_home_late` (forked child, records fds unchanged after the home step, a second close answers false).
  - F2: a closed node's own root closes at unbind with no deadline (Node::unbind(), Server::unbind() take none;
    manager.cc calls `unbind()`): it serves no cluster port, so no learner's flight can hold it. Quiesce keeps its
    floor (`min(deadline, max(deadline - http_stop, now + 250 ms))`). Test: test_cluster_node.cc `closed_unbind` (a
    closed node, quiesce(now) then unbind() answer true, the root's records fds gone).
  - F3: held_learner checks exit 75. N3: it compares the root's token ids before SIGTERM and after the restart.
  - N1: manager.cc comments and the doc row: the close and the control drain share the slice ahead of the graces,
    which Stop 1 sizes from what is left.
  - msg-1: `held_install` (one helper) moved into the harness, test_cluster_process.py; held_learner and
    root_close_in_flight both use it. N4: root_close_in_flight starts a round over when node1 exits 75 with the
    left line (its flight answered after the close's bound, as under TSan on a loaded host); one round must exit 0.
    The case's move into test_root_close.py waits with F4 (both change tests/cluster/CMakeLists.txt, Blocked on).
  - `spawned()` (membership_root.cc): one way to run a task on a loop for a future (shared promise); `blocking()`
    and close's strata close use it.

## Next

1. When the round's jobs end (Evidence): Result; a failure is investigated. Then the lead: Blocked on (allowlist
   row, F4 with the case's move), `accept correctness`.

## Blocked on

Lead (msg-1286: test_cluster_node.cc added; the allowlist row after arm64-flakes lands):
1. Done by the lead (2026-12-21, after arm64-flakes landed; async_check --strict: 0 unclassified): harness/async_allowlist.tsv row 89 (arm64-flakes' set): CI's `async_check --strict` failed at 5f1e922b6 on
   close(deadline)'s waits (run 50921659942). The row this code needs (its 5 hits: three `std::promise`, close's
   `.wait(` and `.wait_until(`):
   `src/cluster/membership_root.cc	wait	thread\.join|std::promise|\.wait\(|\.wait_until\(	allow	5	blocking() and
   spawned() wait on the root group's work on its loop, replica() (tests), and close() for its home step and the
   group's close up to its deadline, from Node::start, Node::stop and the node's writer thread, never a loop (cluster
   R23, A10)` (one line, tab separated). Either the set takes the file or arm64-flakes commits the row.
2. F4 and msg-1's move, one step once one-zstd lands (tests/cluster/CMakeLists.txt): register
   `cluster_server_close_home_late`, `cluster_server_closed_unbind` (the cluster_server foreach; review re-check N5: close_expired_idle no longer exists and an unknown name runs nothing and returns 0),
   `cluster_root_close_held_learner` and `cluster_root_close_in_flight` (test_root_close.py, TIMEOUT 300), drop
   `root_close_in_flight` from the cluster_process foreach; the case moves from test_cluster_process.py into
   test_root_close.py in the same commit (moving it first breaks the registered ctest name).

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

Fix round 1, code at Xapiand:7c53e8805 (tests 8e4504029, 7a2bf7c18), jobs at 72415125a. Mutants:
refs/mutants/root-close-deadline-f1 Xapiand:bc31d1b3a (the home step's promise owns the group again) and
refs/mutants/root-close-deadline-f2 Xapiand:bf55528c9 (the closed node's root close gets `now` as its deadline).

| Criterion | Evidence |
|---|---|
| A1 | process cases 261221-193322-3b1c3f; close cases 261221-193326-b152cd; fails-without F1 261221-193330-44d40c, F2 261221-193335-c8f3b3; TSan (held_learner x3, root_close_in_flight x3, close cases) 261221-193338-d81e68; build-test 261221-195603-6f6ed7 (suite rerun by the lead: 71413d failed only cluster_node_leader_none, test_node.cc:336, a leader-change bound under load 50+, a test this round does not touch) |
| A2 | held_learner (node3 a voter, tokens kept) 261221-193322-3b1c3f |
| A3 | `docs/mechanisms/cluster-membership.md` (its close row names the deadline; Xapiand:7537a14c4, 7c53e8805) |

Findings: F1 close_home_late (b152cd, 44d40c); F2 closed_unbind (b152cd, c8f3b3); F3 and N3 held_learner (3b1c3f);
N4 root_close_in_flight x3 under TSan (d81e68). Reviewer's probe rerun at the fix 261221-193352-b5807e (copy in
.scratch/xapiand/root-close-deadline-mutants/probe, its case-table insertion moved past this round's entries):
its close_home_late must pass (fds unchanged); its close_expired_idle keeps failing CHECK(closed) by design, the
F2 ruling (close(past) on an idle root leaves; no caller passes one now), and must pass its "never destroyed" check.
Round 1's jobs (ef8b95, d74d02, 18b446, 193548) ran 0b3098fa6; superseded by these. Probe 261221-184722-c34de7
(failed: the review's F1, F2). CI run 50921659942 at 5f1e922b6: async_check (Blocked on 1) and test_index_delete
under ASan (Rulings).

msg-1 (lead): held_install is one helper (the harness, both cases use it) and root_close_in_flight starts a round
over on a left close (N4); the case's move into test_root_close.py waits with F4 (Blocked on 2: the ctest name).
msg-1286 (mine to the lead): answered, test_cluster_node.cc added; the allowlist row after arm64-flakes lands.

## Result

<When the round's jobs pass: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Rulings I made

- The close's bound at the open node's quiesce is the control drain's (`deadline - http_stop`, 5 s of 35 s), with
  SHUTDOWN_GRACE_MIN (250 ms) at least: the HTTP stop keeps its two graces; a flight that answers in seconds still
  ends the close cleanly (root_close_in_flight: 1.7 s, exit 0).
- A left close exits as the abandoned stop already does (`_Exit(EX_TEMPFAIL)`, 75, no unbind, nothing destroyed):
  the left group's coroutine still names the loops, Groups and RootRecords, so the one safe end is not to destroy
  them, which is the abandoned path's contract (manager.cc: "its frame may not outlive"). The exit code 75 is
  user-visible; before, this stop took the flight's 60 s and exited 0 (or was killed by the supervisor). The lead
  may rule otherwise (exit 0 after a left root close needs the same no-teardown path with another code).
- Every wait in close (a join under way, the home step, strata's close, a step in flight) takes the deadline; the
  promises are shared so a step that answers after the return finds them alive.
- held_learner duplicates test_cluster_process.py's hold steps (`held_install`): that file is outside the set
  (Blocked on asks to move root_close_in_flight here, so one helper serves both).
- F2's fix is "no deadline for the closed node's root close", not the 250 ms floor the review and the lead offered:
  measured, an idle lone-voter close takes 475-500 ms here (3 runs, close(now + 10 s), loaded host, APFS full
  flush); with a 250 ms floor in close() the expired idle case still left (answered 0 in 251 ms). Any fixed floor
  races the checkpoint's own I/O; the closed root has nothing remote to wait for, so its close needs no bound,
  as on master. The stop may so run past its deadline by that close's I/O, only when Stop 3 already spent it.
- F1's class, "a left close never destroys what still runs on the loops", every path out of close():
  1. `changing_` at the deadline: the join's late home step installs its group in `group_` (alive_ stays true, the
     close posted nothing), RootRecords outlives the process; a drop closes its own. Read, no hook to hold a join.
  2. The home step late: fixed (F1), test close_home_late.
  3. strata's close late: `g.release()`; held_learner (exit 75, A2's restart).
  4. A step in flight at the deadline: `g.release()`. Read: no hook holds `inflight` past a finished close.
  5. A second close() after a leave: answers false, nothing done; close_home_late checks it.
  6. Node::unbind and Server::unbind after a left root: return false before any reset; manager `_Exit`s (75) with
     no destructor run. Read (the reviewer's manager.cc check).
  Not reachable: a join that named() starts between close's `closed_` store and its home step (named() stops with
  the membership before close; changed() after a join or drop sees `closed_`).
- F2's class, "a root close gets a deadline only where a learner's flight can hold it": the sites are manager.cc's
  quiesce (an open node: asked + 5 s, 250 ms at least) and unbind (a closed node: none now); Node::stop,
  Server::stop and the destructors pass none. Tests: closed_unbind (unbind), held_learner and root_close_in_flight
  (quiesce).
- The left cases run in a forked child that `_Exit`s: a left group must outlive the process, and a run of every
  case (no argument) goes on in the parent. They skip (77) where descriptors name no path.
- test_index_delete failed in CI's ASan unit row at 5f1e922b6 (test_a_power_cut_at_each_marker_step, :1714-1715):
  not this branch's code (no index-delete path changed); master's same row is red at a7b3fd2e5 (run 50916740996,
  cluster_process_name_recovery timeout). For the lead's flake ledger.

