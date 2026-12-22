# leader-none-bound: cluster_node_leader_none: the leader_change bound under load

Risk: normal. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status leader-none-bound`.

## Outcome

tests/cluster/test_node.cc's test_leader_none (:336, `bounds::leader_change`) passes under load: its wait for the members to see no leader, then the new leader, is bounded by the mechanism it waits on (the keepalive retry and election timing under load) or is event-driven, never a fixed guess. Seen failing under load 50 in job 261221-193349-71413d.

## Acceptance criteria

- A1 The bound's mechanism named in the journal (the timers it waits on, with file:line), and the wait derived from it or made event-driven.
- A2 cluster_node_leader_none passes 20 rounds in a row beside 8 busy processes (a job); a mutant with the old bound fails it under the same load (a fails-without job), or the journal shows why no fixed bound reproduces it.
- A3 [ci] CI green on every platform at the landed commit.

## Contracts

None.

## Decisions

- Lead, 2026-12-21: from hunt row cluster_node_leader_none.

## May land early

None.

## Tasks

None: one contributor (implementation, economical, medium).
