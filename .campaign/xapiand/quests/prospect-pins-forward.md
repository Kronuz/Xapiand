# prospect-pins-forward: prospect builds against current strata, completion and journal

Risk: normal. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status prospect-pins-forward`.

## Outcome

prospect main builds and passes its suite against current strata main, completion and journal, so strata-parallel-ingest's prospect integration (its A3) can build prospect at its own pins with only strata swapped for the quest branch. Today prospect@3e7e1e6c pins a completion without `flush_device`, which strata main needs; newer pins break prospect_engine and test/directory_test.cc on journal's PosixIO constructor and on `FlushMode` (a bool passed where the enum is expected). Found by strata-parallel-ingest round 10 (probe 261214-193137-0ed1c0).

## Acceptance criteria

- A1 prospect's pins name current strata, completion and journal main commits, and its whole suite passes at them: the build-test job, tagged `--for A1`.
- A2 [manual] The adaptation keeps behavior: no test is deleted or weakened; each API change (PosixIO construction, FlushMode) is a call-site change with the same durability (a `FlushMode` value that matches the old bool's meaning). The diff, read by the lead, shows it.
- A3 [ci] prospect's GitHub CI green on every platform at the landed commit.

## Contracts

Consumes strata, completion and journal main APIs as they are; changes none of them. Provides a prospect main that strata-parallel-ingest's integration job builds against.

## Decisions

Lead, 2026-12-14: fix forward in prospect rather than waive strata-parallel-ingest's integration check. An API mismatch found in prospect is fixed in prospect; a strata/journal regression found here is reported to that repository's quest or Detent's lead.

## May land early

Everything; it is one mechanical change.

## Tasks

T1 the pin bump and call-site adaptation (maintenance, economical, medium).
