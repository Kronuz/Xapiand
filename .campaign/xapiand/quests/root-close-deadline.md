# root-close-deadline: A node's root close ends at the stop's deadline, never past the stop budget

Risk: high. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status root-close-deadline`.

## Outcome

A node's stop finishes within its budget (src/manager.cc:401, 35 s) even while a learner's install flight is in progress: `RootRecords::close` (src/cluster/membership_root.cc:1408) takes the stop's deadline and ends its wait there, leaving the install to be retried by the next leader, instead of waiting up to 60 s. Found by flake-hunt (docs/dev/flakes.md), routed through clean-close's msg-11; clean-close's contributor wrote plan (a) in its journal.

## Acceptance criteria

Three to five, at outcome level: `- A1 <criterion>: <the test that shows it>`. An untagged one
needs a job tagged `--for A1` passing at the landed code, often the suite; tag one `[artifact]`
(a committed `path`), `[decision]` (a PLAN.md Decisions id), `[manual]` (checked by hand) or `[ci]`
(CI green at the landed commit) when no job can show it.

- A1 A stop during an install flight to a slow learner exits within the stop budget: a process test that holds a learner's install and SIGTERMs the root leader, with a mutant (the deadline ignored) failing on a FAIL line.
- A2 The interrupted install completes after the stop: the learner becomes a voter under the next leader, in the same test.
- A3 [artifact] docs/mechanisms/cluster-membership.md names the close's deadline.

## Contracts

Consumes clean-close's stop path (manager.cc). No wire or disk change.

## Decisions

- Lead, 2026-12-17: plan (a) close(deadline) over plan (b) (a strata change). Its file set widens to node.*, server.*, manager.cc and the membership doc when one-delete and clean-close have landed.

## May land early

None.

## Tasks

None: one contributor (implementation, strong, high).
