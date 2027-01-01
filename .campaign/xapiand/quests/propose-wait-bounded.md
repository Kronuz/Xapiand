# propose-wait-bounded: A placed proposal's wait ends at its token with an unknown outcome

Risk: high. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status propose-wait-bounded`.

## Outcome

Xapiand's deposed-turn-held review F2 (.campaign/xapiand/reviews/deposed-turn-held-correctness.md, at
Xapiand:40b25917b, strata pinned at 3fc4fb58): `group::propose` (include/strata/group/group.hh:397-413) passes its
cancel token to `place` but then `co_await p` ignores it, so a quorum wait on a placed entry ends only when a new
leader reaches the replica (truncation, or an install via adopt's covered-waiter answer). A leader whose placement
never reaches a quorum, and that no new leader contacts, waits forever: in Xapiand the index's turn is held, every
later request answers "its turn did not come in time", and shutdown hangs (probe: both followers killed for good,
the held write unanswered at 60 s, node2 not stopped in 40 s). After this quest a placed proposal's wait ends when
its token fires (deadline or cancel) with an unknown-outcome answer, and the group stays consistent: the entry may
still commit later, and a later apply of it answers no one and corrupts nothing.

## Acceptance criteria

- A1 A strata unit test (test/group): a quorum proposal placed at a leader whose followers never answer, with a
  token that fires, ends with the unknown-outcome answer within the token's bound; it fails without the fix (a
  mutant job with a FAIL line). A second case: the entry commits after the token fired, and the apply answers no
  waiter and the group's applied state is right.
- A2 [artifact] The answer type: which existing verdict (or a new one) the wait answers, named in group.hh's
  `propose` comment and docs/mechanisms, with why it is honest (the entry may commit later, so never `superseded`).
  `read_applied`'s wait gets the same verdict where the reviewer found the same hole, or the journal says why not.
- A3 strata's group tests pass 25x under TSan at the fix.
- A4 [ci] CI green at the landed commit.

## Contracts

<What this quest provides or consumes (APIs, formats, protocols), stated precisely enough that a
quest depending on it can start before it lands.>

## Decisions

<Decisions made, and by whom; open questions, naming the owner or the lead.>

## May land early

<Internal code behind tests, unless the quest is a format, wire or public API. "None" when
everything waits for the review; `land --upto` refuses then.>

## Tasks

<The steps that build the feature, one agent each: `T1 <what> (files; assignment, tier, effort;
after T0)`. Each merges into the quest branch on its own tests.>
