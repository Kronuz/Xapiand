# parity-rows: The v0.4.0 parity rows not yet met: icase sort, unique node names, tests for untested rows

Risk: normal. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status parity-rows`.

## Outcome

Every row of `docs/release/v0.4.0-parity.md` is met by a test or removed by a decision (D196, D197). Release quest.

## Acceptance criteria

- A1 R35: `sort` with `icase` orders strings case-insensitively; a value test that fails without the fix, at a job tagged `--for A1`.
- A2 R68: a node joining with a `--name` already taken is refused with a clear error, and a generated name never collides; a process test with a fails-without.
- A3 R4, R31, R44, R52, R56, R64, R65: each has a test checking its value (ranges return the ids in range; weights and positions change scores or phrase matches; `_recurse: false` leaves sub-objects unindexed; `--detach`, `--pidfile`, `--logfile` do what they say), in a job tagged `--for A3`.
- A4 R18: the parser's `@` acceptance is deleted (remove, not refuse) with docs and tests.
- A5 [artifact] `docs/release/v0.4.0-parity.md` names a test for every row not removed.

## Contracts

No format or wire change.

## Decisions

D196, D197. Starts after cluster lands (membership and routing files).

Lead, 2026-12-16 (converge): extended by 1 rounds: D218.

## May land early

The tests for rows already met.

## Tasks

One contributor: implementation, economical tier, medium effort. (files; assignment, tier, effort;
after T0)`. Each merges into the quest branch on its own tests.>
