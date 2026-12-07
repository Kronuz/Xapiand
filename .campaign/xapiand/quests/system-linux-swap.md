# system-linux-swap: system: Linux swap total honors mem_unit

Risk: normal. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status system-linux-swap`.

## Outcome

system's total virtual memory on Linux is sysinfo's swap scaled by mem_unit, and the test accepts a host with no swap (the 2026-12-05 flake sweep (msg-621)).

## Acceptance criteria

- A1 The suite passes at the landed head: `campaign verify --for A1`.
- A2 [ci] system's CI is green on every platform at the landed head, arm64 included.

## Contracts

None changed.

## Decisions

- Lead (2026-12-06): a fix branch from the 2026-12-05 flake sweep (msg-621), landed as written (fix/linux-swap-total); the lead read the diff.

## May land early

None.

## Tasks

None: the branch is complete.
