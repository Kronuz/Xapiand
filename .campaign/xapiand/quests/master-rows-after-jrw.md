# master-rows-after-jrw: Master's arm64 and FreeBSD 7c rows pass again after journal-replaces-wal

Risk: high. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status master-rows-after-jrw`.

## Outcome

Master's deferred arm64 and FreeBSD workflows (gate7c_rows) pass again. They passed at
Xapiand:e24ebbab3 and fail at Xapiand:9c3ee442a, the journal-replaces-wal landing:
- arm64 (run 45647399186): t1_census, t2_stored_asan and t8_overload_heavy fail.
- FreeBSD (run 45647399275): t1_census's stall_load has 42 "other" errors on light queries under a
  heavy RESTORE, and par3's PUT answers 503.
Each failure's cause is found in the mechanism (an introduced regression is fixed; a row that
asserted WAL-era behavior is updated only if the new behavior is right and the row checks the new
value). Wrong behavior is never hidden by widening a row's budget.

## Acceptance criteria

- A1 Per failing row: the cause, whether journal-replaces-wal introduced it, and a test or row that fails
  without the fix (`--fails-without`), in the journal.
- A2 The rows pass on Linux arm64 at the fix: CI's arm64 workflow dispatched on the quest branch
  (`ci:arm64 Release + tests + 7c rows`). FreeBSD's rows run only on a push to master (D166's
  deferred check; a dispatch builds the package alone and, with publish left true, would attach it
  to a release), so FreeBSD 14 Release + tests + 7c rows is checked on master after landing, and a
  red result is fixed forward before the next landing.
- A3 The suite passes: the `build-test` check, and CI on every platform.

## Contracts

<What this quest provides or consumes (APIs, formats, protocols), stated precisely enough that a
quest depending on it can start before it lands.>

## Decisions

- Lead, 2026-11-30: fix forward on master, before cluster starts (cluster-gate needs these rows).

## May land early

Nothing.

## Tasks

<The steps that build the feature, one agent each: `T1 <what> (files; assignment, tier, effort;
after T0)`. Each merges into the quest branch on its own tests.>

## Review

One `durability` review, strong tier at high effort, scoped to the fix: does it change what a
write acknowledges, or hide an overload refusal the rows exist to catch?
