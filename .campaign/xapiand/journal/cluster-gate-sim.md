# cluster-gate-sim: journal

State: evidence round at 4fef28729d06
Quest: .campaign/xapiand/quests/cluster-gate-sim.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, evidence
round at <sha>, waiting on jobs <ids>, ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- A1: arguments in strata test/group/sim_test.cc (parse, `args` row), ctest registration in sim/CMakeLists.txt (outside the quest's file set; see Rulings).

## Next

1. Build group_sim_test locally under quiet light, run args and a small range; commit; then A2 sizing run.

## Blocked on

Nothing.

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

- sim/CMakeLists.txt is outside the file set (test/group/sim_test.cc, docs/perf/group-sim-gate.md) but the only place ctest tests are registered; edited with 3 add_test lines. Lead: widen the file set or object.
- "Step" = one simulator event (totals.events); the budget is events per run under faults (default 2000) and corruption's traffic (1500). Gate = `faults V 1 1000 10000`, 10^7 steps per voter count (cluster-release.md: at least 10^7 steps over at least 1,000 seeds for 3 and 5).
