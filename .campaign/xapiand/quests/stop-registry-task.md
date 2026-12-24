# stop-registry-task: A node's stop ends its index registry's tasks inside the drain, not at the stop's bound

Risk: normal. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status stop-registry-task`.

## Outcome

A node's stop ends every index registry task inside the drain, so a stop beside a root that lost
its quorum exits in the time its own work takes, not at D16's 35 s bound with "1 tasks of the index
registry did not end" and "unfinished writes abandoned" (cluster-flakes: process_cold_lagging, job
261223-063759-4bc9c6, node3 Stop 2). The task is named, the reason it outlives the drain is fixed,
and no acknowledged write is lost by a stop.

## Acceptance criteria

Three to five, at outcome level: `- A1 <criterion>: <the test that shows it>`. An untagged one
needs a job tagged `--for A1` passing at the landed code, often the suite; tag one `[artifact]`
(a committed `path`), `[decision]` (a PLAN.md Decisions id), `[manual]` (checked by hand) or `[ci]`
(CI green at the landed commit) when no job can show it.

- A1 A -vvv repro of the cold_lagging sequence (node3 stopping, node2 down, root without quorum) names the registry task that does not end, in the journal with its log lines, before any change.
- A2 A test that stops a node in that state and checks it exits within the drain's own work (bounded well under 35 s, the bound named from the configuration) and that every acknowledged write is readable after restart; it fails at the base.
- A3 The suite passes at the landed code.
- A4 [ci] CI green at the landed commit.

## Contracts

None beyond the behavior in Outcome; no wire change.

## Decisions

- Lead, 2026-12-23 (cluster-flakes' split): a stop that waits out its bound on a task that never ends is a defect even inside D16, since every stop beside a lost quorum then costs 35 s and abandons writes. Start from src/manager.cc's drain; the file set widens to the task's owner once A1 names it.

## May land early

None.

## Tasks

One contributor: implementation, strong tier, high effort. (files; assignment, tier, effort;
after T0)`. Each merges into the quest branch on its own tests.>
