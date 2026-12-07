# strata-failed-open-count: strata: the catalog test pins through a request's waiter

Risk: low. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status strata-failed-open-count`.

## Outcome

strata's group_catalog test pins through `pin_request`'s waiter instead of polling `try_pin`: a poller descheduled past a failed slot's 10 ms backoff started a second open, so one pin counted two failed opens (CI: 'two pins opened the group and failed: 3', run 46603180818, macos-arm64). The old helper with a 15 ms poll fails 5 of 5; the new one passes 5 of 5, failed-open 100/100 serial and 40/40 eight-way. catalog_stress's two-catalog run prints its first failed op (diagnostic). From the 2026-12-05 flake sweep (msg-621). Test code only.

## Acceptance criteria

- A1 The suite passes at the landed head: `campaign verify --for A1`.
- A2 [ci] strata's CI is green on every platform at the landed head, arm64 included.

## Contracts

None changed.

## Decisions

- Lead (2026-12-06): a fix branch from the 2026-12-05 flake sweep (msg-621), landed as written (fix/failed-open-count); the lead read the diff.

## May land early

None.

## Tasks

None: the branch is complete.
