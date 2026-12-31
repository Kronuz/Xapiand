# cluster-gate-sim: strata's group simulator runs the release gate's seed range

Risk: normal. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status cluster-gate-sim`.
Split from cluster-gate's A4 (converge, 2026-12-31; .campaign/xapiand/reviews/cluster-gate-architecture.md).

## Outcome

strata's `group_sim_test` (test/group/sim_test.cc) takes a seed range and a step budget, so the release gate's
simulator row runs as one command: 10^7 steps over 1,000 seeds at 3 and 5 voters, every invariant the simulator
checks holding. Today the rows loop over fixed small ranges (faults seeds 1-8 at :756, device 1-16 at :1011,
corruption 1-3 at :1064), and the tool cannot cite a strata job from a Xapiand quest, so the row lives here.

## Acceptance criteria

- A1 `group_sim_test` accepts a seed range and a step budget (arguments; defaults keep today's ranges and CI time),
  with a test of the argument handling.
- A2 The gate's run: 10^7 steps over 1,000 seeds at 3 and 5 voters, at the strata commit Xapiand pins at the
  release candidate, zero invariant failures (a `--later` light job at priority -1 when the run is long; split by
  seed ranges so no job runs past 30 minutes under a strict hold).
- A5 The simulator's host checkpoints each member before its retained log reaches consensus's limits (each member
  checkpoints itself once it has applied 32 entries past its latest bundle, one checkpoint per member at a time; `finish`
  waits until every log is truncated before each settle), the fault model group-sim-seeds named
  (`docs/mechanisms/group-sim-seeds.md`): seeds 374 and 523 at 3 voters and 73, 322 and 617 at 5 pass as regression
  rows, and fail without the fix (FAIL lines at a mutant ref).
- A3 [artifact] `docs/perf/group-sim-gate.md`: the command, the strata commit, the seed ranges, the jobs and the result.
- A4 [ci] strata CI green at the landed commit.

## Contracts

None: a test's arguments.

## Decisions

The lead: a failure the run finds is a defect quest in strata, not fixed here. 2026-12-31: group-sim-seeds found the five failing seeds were the simulator host's missing checkpoint policy, not the group; that fix is A5 here (patch ~/.scratch/xapiand/group-sim-seeds/truncation-policy.patch; note strata:8aa0a26c).

## May land early

A1 (the arguments) before the gate's run.
