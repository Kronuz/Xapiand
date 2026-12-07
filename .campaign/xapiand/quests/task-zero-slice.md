# task-zero-slice: task: tests that mean always spent use a zero slice

Risk: low. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status task-zero-slice`.

## Outcome

task's tests that need every checkpoint spent use a 0 ns slice, so a cycle counter that steps coarsely (Apple M4: 1 GHz reported, a step every ~42 ns) cannot leave a 1 ns slice unspent; task_asio and task_lanes failed 22-33% on the M4 before and pass 200 of 200 after (the 2026-12-05 flake sweep (msg-621)). timing.hh documents a zero slice. task's one Linux x86 lanes failure (11-23) is not explained by this and stays a hunt row.

## Acceptance criteria

- A1 The suite passes at the landed head: `campaign verify --for A1`.
- A2 [ci] task's CI is green on every platform at the landed head, arm64 included.

## Contracts

None changed.

## Decisions

- Lead (2026-12-06): a fix branch from the 2026-12-05 flake sweep (msg-621), landed as written (fix/zero-slice-tests); the lead read the diff.

## May land early

None.

## Tasks

None: the branch is complete.
