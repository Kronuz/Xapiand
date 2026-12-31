# group-sim-seeds: strata's group simulator holds every invariant over the release gate's 1,000 seeds

Risk: high (replication safety). The lead writes this quest; contributors read it and never edit it. Its machine
state (status, branch, checks, reviews) is in `state.json`: `campaign status group-sim-seeds`.

## Outcome

cluster-gate-sim's run of strata's `group_sim_test faults` over seeds 1-1000 at 10,000 steps (strata:4fef2872 added
the range arguments: `group_sim_test ROW [VOTERS [FIRST LAST [EVENTS]]]`) fails five seeds, each reproducing alone:

- 3 voters, seed 374: a digest divergence, node 2 does not match the replay.
- 3 voters, seed 523: the cluster does not settle.
- 5 voters, seeds 73, 322, 617: the cluster does not settle.

Seeds 374, 73 and 617 also fail at today's 2,000-step budget, so they predate the range change; CI runs only seeds
1-8. When this lands, every seed in 1-1000 at 3 and 5 voters holds every invariant the simulator checks, and each
failure above is explained: a defect in strata's group (fixed here) or a simulator step outside the fault model
(fixed in the simulator, with the model it breaks named).

## Acceptance criteria

- A1 [artifact] Each failing seed's cause in the journal at file:line, from its event trace: the first event where
  the run departs from what the group must do, and which invariant breaks. The digest divergence first.
- A2 Each cause fixed at its root; a regression test per cause that reproduces it in a bounded run (a named seed and
  step count, or a directed scenario) and fails without the fix (FAIL lines at a mutant ref).
- A3 The gate's run at the head: seeds 1-1000 at 10,000 steps, 3 and 5 voters, zero failures (cluster-gate-sim's
  command; jobs tagged `--for A3`).
- A4 TSan build of the group tests passes (the strata suite's group tests under TSan, one job).
- A5 [ci] strata CI green at the landed commit.

## Contracts

The group's on-disk format and the consensus wire stay unchanged; a fix that needs either is written under Blocked
on, with the change and why, and waits for the lead (the owner decides wire changes).

## Decisions

The lead: test/group/sim_test.cc belongs to cluster-gate-sim until it lands; a simulator fix there goes under
Blocked on and the lead moves the file. cluster-gate-sim's A2 waits for this quest.

## May land early

None.

## Tasks

T1 the whole quest (implementation, Opus, high: diagnosis first, the divergence first).
