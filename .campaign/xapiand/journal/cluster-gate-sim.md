# cluster-gate-sim: journal

State: working: A5 (cherry-picked group-sim-seeds note strata:8cd4fc76, applied truncation-policy patch, five seed rows in sim/CMakeLists.txt); old-head jobs 261230-213651-159bab, 261230-213656-3ea145, 261230-213701-689989 (and 181a35, 2427c9, 6e3e6a) superseded
Quest: .campaign/xapiand/quests/cluster-gate-sim.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, evidence
round at <sha>, waiting on jobs <ids>, ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- A1 done and pushed (quest/xapiand/cluster-gate-sim at 4fef28729d06); local sizing: ~130k events/s, so 10^7 steps over 1,000 seeds is ~2 min per voter count; one job per voter count, no split needed. Local scan (same binary) of seeds 1-1000 at 10000 events found failures (below).
- A1: arguments in strata test/group/sim_test.cc (parse, `args` row), ctest registration in sim/CMakeLists.txt (outside the quest's file set; see Rulings).

## Next

1. When the jobs end (all queued behind a busy host): confirm the doc's Result matches the two A2 jobs' logs (expected FAIL at the seeds below), amend docs/perf/group-sim-gate.md if not, the strata branch is pushed at d062ff20, check CI (A4), then the lead rules on the defect quest; A2 cannot pass until the defects are fixed.

## Blocked on

The gate run FAILS: invariant failures at larger seeds (local scan of `group_sim_test faults V 1 1000 10000`; the jobs are to confirm). Per the lead's ruling, a defect quest in strata, not fixed here. Each reproduces alone and deterministically with `build/group_sim_test faults V S S [EVENTS]`:

| voters | seed | at 2000 events (today's budget) | at 10000 | failure |
|---|---|---|---|---|
| 3 | 374 | fails | fails | "the cluster settles once the clients are answered", "node 2 applied what node 1 did" (116 vs 118), "node 2's digest equals the replay" (a digest divergence) |
| 3 | 523 | passes | fails | "the cluster settles" (node 3 applied 126 vs 128) |
| 5 | 73 | fails | fails | "the cluster settles" (node 5 applied 94 vs 99) |
| 5 | 322 | passes | fails | "the cluster settles" |
| 5 | 617 | fails | fails | "the cluster settles" |

Seed 374 is the serious one (a replica's digest differs from the replay); the rest are the settle step not converging after heal. Three of five fail at today's 2000-event budget, so the existing code fails them without my change (seeds 1-8 pass). Options for the lead: defect quest in strata for these seeds; meanwhile A2 cannot pass.

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A1 | job 261230-213651-159bab (ctest: args, range, range_empty, faults_3, corruption) at 4fef28729d06; local pass 5/5 |
| A2 | jobs 261230-213656-3ea145 (3 voters) and 261230-213701-689989 (5 voters), 1-1000 x 10000 steps; local scan FAILS (Blocked on) |
| A3 | strata docs/perf/group-sim-gate.md (d062ff20) |
| A4 | CI on quest/xapiand/cluster-gate-sim, pushed at 4fef28729d06 |

## Result

<When the round's jobs pass: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Notes

The first three evidence jobs (261230-212620-181a35, 261230-212623-2427c9, 261230-212626-6e3e6a) were skipped: I chained them --after the sizing job, which failed (5 voters seed 73, expected). Resubmitted after A1 instead, at d062ff20d87a.

## Rulings I made

- sim/CMakeLists.txt is outside the file set (test/group/sim_test.cc, docs/perf/group-sim-gate.md) but the only place ctest tests are registered; edited with 3 add_test lines. Lead: widen the file set or object.
- "Step" = one simulator event (totals.events); the budget is events per run under faults (default 2000) and corruption's traffic (1500). Gate = `faults V 1 1000 10000`, 10^7 steps per voter count (cluster-release.md: at least 10^7 steps over at least 1,000 seeds for 3 and 5).

## Rulings (lead)

- 2026-12-31: sim/CMakeLists.txt is in the file set (strata registers its tests there). The failing seeds go to quest
  group-sim-seeds (strata, high risk); A2's run waits for it to land and reruns then. A1 (the arguments) may land
  early once its job and strata CI pass.

