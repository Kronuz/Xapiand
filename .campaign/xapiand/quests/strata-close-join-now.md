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
- A4 A closing group never waits on a peer: its close checkpoint answers `Busy` at once while an
  install flight is Sending (today it waits on `release_since`, up to snapshot_timeout, 60 s, per
  checkpoint), the close goes on, and the reopen replays the log. A test holds a learner's install
  flight open forever and reads that close(now) returns in under 1 s with the log intact on reopen; a
  `--fails-without` job at the pre-fix code fails it. Found by cluster round 82 (journal Blocked on).

## Contracts

`group::close(Close::now)` returns with the close committed, whether or not another close of the
group is in flight, as long as that close's Store has not yet closed. A close(now) that joins after
the Store closed deferred keeps the Store's mode and returns with the record staged, as consensus's
joined closes do (lazy-noop.md:127-131); no write is lost (durability review, N1). A close refused
Busy (A4) returns without a table record and the reopen replays the log. No other caller changes.

## Decisions

- Lead (2026-12-07): F1 of strata-close-mode's review is fixed as the code's behavior, not by changing
  the comment: consensus's rule is that joined closes take now, and the stop's batching relies on a now
  close meaning committed.

- Lead (2026-12-14): cluster round 82's residual stop wait is fixed here, option 1 of its journal:
  a stop never waits on a peer. A shorter snapshot_timeout is rejected (a timeout, not a mechanism);
  a token on close is not needed once the close itself never waits on a flight.

## May land early

None.

## Tasks

- T1 The upgrade, A1-A3 (implementation, strong, high).
