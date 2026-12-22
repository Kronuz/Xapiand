# leader-none-bound: cluster_node_leader_none: the leader_change bound under load

Risk: high. The lead writes this quest; contributors read it and never edit it. Its machine state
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

- Lead, 2026-12-21 (round 1 diagnosis): the wait cannot be bounded: two members echo a stale leader to each other on aligned ticks (membership_node.cc:131, :647-656), so the cycle ends only on jitter. The fix is product option 1: a keepalive answers a leader only on that leader's own evidence (the leader this node heard answer as leader, else its replica's, else none); a leader learned by redirect is asked, not echoed until it answers. docs/mechanisms/cluster-membership.md's table (its row "answer from X naming Y", :56) changes with it: the doc is root-close-deadline's, so the contributor writes the new row text in the journal and the lead applies it after root-close-deadline lands. A2's mutant restores the echo.
- Lead, 2026-12-21: the order is not literal; keep master's (this node if it leads, else its root replica's leader, else the heard one): the replica's leader is the leader's own evidence through consensus.

- Lead, 2026-12-21: from hunt row cluster_node_leader_none.

## May land early

None.

## Tasks

None: one contributor (implementation, economical, medium).
