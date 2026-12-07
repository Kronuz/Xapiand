# strata-close-join-now: strata: a close(now) joining a deferred close takes now

Risk: high. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status strata-close-join-now`.

## Outcome

A `close(now)` that arrives while a `close(deferred)` of the same group is in flight returns only when
the close's table record is committed, as consensus's rule for joined closes says (consensus:ba2ab65):
the now request upgrades the close in flight. Today it returns with the record only staged
(strata-close-mode review finding F1, probe p4 in .campaign/xapiand/reviews/strata-close-mode-correctness.md).
The comment at group.hh:379-381 and docs/mechanisms/group-close.md:34 then describe what the code does.

## Acceptance criteria

- A1 A race test starts a deferred close, then a close(now) of the same group before the first
  returns, and reads after the second returns that the table record is committed (by value: the
  table holds it after a kill -9 with no `commit_closes()`). A `--fails-without` job at strata-close-mode's
  landed code fails it.
- A2 The suite passes at the landed head (`campaign verify --for A2`); [ci] strata's CI is green on
  every platform, sanitizers included.
- A3 [artifact] docs/mechanisms/group-close.md states the joined-close rule as built.

## Contracts

`group::close(Close::now)` returns with the close committed, whether or not another close of the
group is in flight. No other caller changes.

## Decisions

- Lead (2026-12-07): F1 of strata-close-mode's review is fixed as the code's behavior, not by changing
  the comment: consensus's rule is that joined closes take now, and the stop's batching relies on a now
  close meaning committed.

## May land early

None.

## Tasks

- T1 The upgrade, A1-A3 (implementation, strong, high).
