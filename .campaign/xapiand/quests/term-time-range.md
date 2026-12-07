# term-time-range: Datetime range ends checked before the time_t cast

Risk: normal. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status term-time-range`.

## Outcome

A datetime range's ends go through `Datetime::timestamp_to_tm()` (now exported from datetime_msgpack.h) before the `time_t` cast in `GenerateTerms::datetime`, so an end naming no year from 1 to INT_MAX (or NaN) raises DatetimeError instead of an undefined cast that gives different years on x86 and arm64 (hunt row 'Unchecked double-to-time_t cast in term generation', 11-20). From the 2026-12-05 flake sweep (msg-621), branch fix/term-time-range at Xapiand:4f6f4c49c.

## Acceptance criteria

- A1 The suite passes at the landed head, with `test_datetime_range_out_of_years`: `campaign verify --for A1`.
- A2 The new test fails without the fix: a `--fails-without` job at master's generate_terms.cc.
- A3 [ci] Xapiand's CI is green at the landed head.

## Contracts

None changed.

## Decisions

- Lead (2026-12-06): the sweep's branch as written; the lead read the diff. An out-of-range end now fails the request with DatetimeError, as a single out-of-range timestamp already does.

## May land early

None.

## Tasks

None: the branch is complete.
