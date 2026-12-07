# strata-close-mode: strata closes a group in the mode its caller names

Risk: high. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status strata-close-mode`.

## Outcome

strata's `group::close(mode)` and `close_blocking(mode)` carry the caller's `Close` mode to consensus's
`Driver::close(id, Close mode)` (consensus:ba2ab65), which hands it to journal's `close_store`. A clean
shard's close then writes and syncs nothing in the mode that says so, and the mode the caller names
reaches the store unchanged on every close path (the loop's close, a failed open's teardown, a witness).
A created group that was never written closes over its logged founding record, so its reopen under
another configuration is refused (consensus's RFTHARD2 closed record). Xapiand's clean-close builds on it.

## Acceptance criteria

- A1 Each mode reaches the store: a test closes a group in each `Close` mode through `close` and
  `close_blocking` (and a failed open's teardown) and reads the mode the store received and the commits
  and syncs the close performed, as values. A `--fails-without` job with the mode dropped (always the
  default) fails it.
- A2 A created, never-written group closes over its founding record: after the close, a reopen with the
  same configuration opens with identical state, and one with another configuration is refused with
  consensus's error; a kill -9 after the close returns ends the same way.
- A3 The suite passes at the landed head (`campaign verify --for A3`).
- A4 [ci] strata's CI is green at the landed head on every platform, sanitizers included.
- A5 [artifact] docs/mechanisms/group-close.md: the modes, what each close path passes, and what a
  close writes in each mode.

## Contracts

Consumes `consensus:close-mode` (consensus:ba2ab65: `Driver::close(id, Close mode)` reaches `close_store`;
a created never-written group closes over its logged founding record, closed record RFTHARD2, 40 B).
Provides `group::close(Close mode)` and `close_blocking(Close mode)`; the existing no-argument forms
keep today's mode, so no caller changes behavior until it names one.

## Decisions

- Lead (2026-12-07): clean-close's ruling (c8d8a9906, option 1) asked Detent for the consensus change;
  it landed as consensus:ba2ab65 (msg-649). This quest is the strata half the ruling names.
- Lead: pin consensus:ba2ab65 and whatever journal and completion it pins, in the order consensus's own
  pins give. strata-refound-build holds group.hh, CMakeLists.txt and test/** for its re-found
  operations; this quest changes only the close path and the pins, and merges main after its pin
  prefix lands (strata:a851295b). Started past that overlap on purpose.

## May land early

The pin commit, once the suite is green at it.

## Tasks

- T1 The pins, `close(mode)` and `close_blocking(mode)` on every close path, A1-A5 (implementation,
  strong, high).
