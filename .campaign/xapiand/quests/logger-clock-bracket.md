# logger-clock-bracket: logger: measure the clock offset again while its bracket is wide

Risk: normal. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status logger-clock-bracket`.

## Outcome

logger's steady-to-wall clock offset is measured again, up to 8 times, while the steady bracket around the wall reading is over 20 us, keeping the narrowest: a thread preempted inside the bracket no longer stores an offset off by half the stall (logger_clock flake; an injected stall fails 20 of 20 before, passes after; the 2026-12-05 flake sweep (msg-621)).

## Acceptance criteria

- A1 The suite passes at the landed head: `campaign verify --for A1`.
- A2 [ci] logger's CI is green on every platform at the landed head, arm64 included.

## Contracts

None changed.

## Decisions

- Lead (2026-12-06): a fix branch from the 2026-12-05 flake sweep (msg-621), landed as written (fix/clock-offset-bracket); the lead read the diff.

## May land early

None.

## Tasks

None: the branch is complete.
