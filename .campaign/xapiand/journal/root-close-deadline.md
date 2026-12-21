# root-close-deadline: journal

State: working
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

## Next

1. Build in build/ (quiet light), run held_learner, commit, queue A1/A2 jobs and the mutant, TSan.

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

| Criterion | Evidence |
|---|---|
| <A1> | <from `campaign brief`> |

## Result

<When the round's jobs pass: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Rulings I made

<Decisions inside the quest's scope, so the reviewer can check them.>
