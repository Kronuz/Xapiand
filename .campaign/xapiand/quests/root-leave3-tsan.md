# root-leave3-tsan: cluster_server_root_leave3: a departure refused under TSan

Risk: normal. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status root-leave3-tsan`.

## Outcome

cluster_server_root_leave3 (tests/cluster/test_cluster_node.cc:808) passes under TSan and under load: a root member's departure is answered, not refused, and its retirement completes within `bounds::root_growth`. The refusal seen in CI run 50968200902 (5 of 8 checks, `answer.state == refused` at :808, then :811's retirement never came) is root-caused: a test that leaves before the root can answer (a bound or an ordering to wait for) or a product refusal that should not happen (then a product fix and its regression test, which widens the file set through the lead).

## Acceptance criteria

- A1 [manual] The refusal's cause named in the journal with file:line and the refusal's reason string, shown by a job that reproduces it (TSan or load) at master.
- A2 cluster_server_root_leave3 passes 20 rounds in a row under TSan beside 4 busy processes (a job); a mutant restoring the cause fails it on a FAIL line (a fails-without job).
- A3 [ci] CI green on every platform at the landed commit.

## Contracts

None.

## Decisions

- Lead, 2026-12-21: from hunt row cluster_server_root_leave3 (master flake seen on memory-floor's CI).

## May land early

None.

## Tasks

None: one contributor (implementation, economical, medium; strong if the cause is in the product).
