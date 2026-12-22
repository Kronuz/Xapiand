# root-close-deadline: journal

State: in review (lead, 2026-12-21): ef8b95, d74d02 (FAIL lines), 18b446 and 193548 passed; correctness review running. Next round (msg-1): root_close_in_flight moves into test_root_close.py with one hold helper; held_learner registers with ctest after one-zstd lands.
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

## Next

1. When the four jobs end (Evidence): Result; a failure is investigated (at master first when it is not this
   change's). The lead rules on Blocked on (file set, ctest registration, the case's move).

## Blocked on

Lead: the tool's file set is still `src/cluster/membership_root.*,tests/cluster/test_root_close*`; the quest's
Decision (2026-12-17) widens it to node.*, server.*, manager.cc and the membership doc, which this round changes:
`campaign set root-close-deadline files=src/cluster/membership_root.*,src/cluster/node.*,src/cluster/server.*,src/manager.cc,docs/mechanisms/cluster-membership.md,tests/cluster/test_root_close*`.
Also asked (not changed): tests/cluster/CMakeLists.txt to register `cluster_root_close_held_learner` with ctest (CI
runs it), and test_cluster_process.py's `root_close_in_flight` moving into test_root_close.py beside held_learner,
sharing its `held_install` (one hold helper, not two). Recommendation: both, in this quest.

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

Round 1, code at Xapiand:0b3098fa6 (test c7d65a89d), jobs at 179a56c65; mutant Xapiand:0a8fccd1e
(refs/mutants/root-close-deadline: `in_time` waits with no deadline).

| Criterion | Evidence |
|---|---|
| A1 | held_learner plain 261221-170714-ef8b95; fails-without at the mutant 261221-170717-d74d02; TSan held_learner x3 + root_close_in_flight x3 261221-170725-18b446; build-test 261221-170727-193548 |
| A2 | held_learner plain 261221-170714-ef8b95 (node3 a voter after node1's restart) |
| A3 | `docs/mechanisms/cluster-membership.md` (its close row names the deadline; Xapiand:7537a14c4, 0b3098fa6) |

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
