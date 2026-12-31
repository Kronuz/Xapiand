# cluster-gate-sim: journal

State: ready for review (F1 jobs 225616-44b2a3, 225618-ae589a, 225621-073b4b, 225624-8eb005 passed at 4edce98613ae; A4 CI pending)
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

1. Check strata CI (A4) on the pushed head; review.

## Blocked on

Nothing. The five failing seeds were the simulator host's missing checkpoint policy (strata:8cd4fc76 note; the lead moved the fix here as A5), now in sim_test.cc.

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A1 | job 261230-225616-44b2a3 at 4edce98613ae (no --inputs) |
| A2 | jobs 261230-225621-073b4b (3 voters) and 261230-225624-8eb005 (5 voters), seeds 1-1000 x 10000 steps, at 4edce98613ae |
| A3 | strata docs/perf/group-sim-gate.md (Result's job ids updated once the jobs pass) |
| A4 | CI on quest/xapiand/cluster-gate-sim, pushed at 4edce98613ae |
| A5 | job 261230-225618-ae589a (ctest simulation_group_seed_*); fails-without 261230-222232-7f2beb at mutant/cluster-gate-sim/a5 (49318942) stays |
F1 (review): the --inputs jobs 2957bc, 4025fb, afc374, 31d7ba are superseded by the no-inputs resubmissions above; the doc's "holds at any commit" sentence is dropped.

Superseded (not evidence): 261230-213651-159bab, 261230-213656-3ea145, 261230-213701-689989 (old head d062ff20; the A2 pair failed on the five seeds) and the earlier skipped 181a35, 2427c9, 6e3e6a. Local: all 17 simulation_group_* rows pass at 8dfd9e50.

## Result

Gate run passes: 3 voters 10,562,104 steps and 5 voters 10,808,672 steps over seeds 1-1000, each in about 57 s, zero invariant failures (jobs 261230-225621-073b4b, 261230-225624-8eb005 after F1; the 5-voter totals differ slightly from the first run, noted in the doc). The host's truncation policy (strata docs/mechanisms/group-sim-seeds.md) fixes the five seeds; their rows fail at the mutant (261230-222232-7f2beb: 5 of 5). Details in strata docs/perf/group-sim-gate.md.

## Notes

The first three evidence jobs (261230-212620-181a35, 261230-212623-2427c9, 261230-212626-6e3e6a) were skipped: I chained them --after the sizing job, which failed (5 voters seed 73, expected). Resubmitted after A1 instead, at d062ff20d87a.

## Rulings I made

- sim/CMakeLists.txt is outside the file set (test/group/sim_test.cc, docs/perf/group-sim-gate.md) but the only place ctest tests are registered; edited with 3 add_test lines. Lead: widen the file set or object.
- "Step" = one simulator event (totals.events); the budget is events per run under faults (default 2000) and corruption's traffic (1500). Gate = `faults V 1 1000 10000`, 10^7 steps per voter count (cluster-release.md: at least 10^7 steps over at least 1,000 seeds for 3 and 5).
- A single-seed range skips the row's coverage counts (`covers` in sim_test.cc): coverage is a property of a range, and the regression row for 5 voters seed 617 otherwise failed only on "covers uploads cut by a leader change" (found locally).
- The mutant ref is strata branch mutant/cluster-gate-sim/a5: the head's parent with only the truncation-policy hunks reverted (rows and covers change kept).

## Rulings (lead)

- 2026-12-31: sim/CMakeLists.txt is in the file set (strata registers its tests there). The failing seeds go to quest
  group-sim-seeds (strata, high risk); A2's run waits for it to land and reruns then. A1 (the arguments) may land
  early once its job and strata CI pass.

