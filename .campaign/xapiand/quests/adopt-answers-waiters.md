# adopt-answers-waiters: An install's activation answers every proposal waiter its image covers

Risk: high. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status adopt-answers-waiters`.
Repository: strata (/Users/kronuz/code/Kronuz/strata).

## Outcome

Cause of cluster-gate's F5, found by deposed-turn-held (its journal, "Blocked on", on
quest/xapiand/deposed-turn-held at Xapiand:4e5e412e7): strata's `adopt` (include/strata/group/group.hh :1735 on
main b0e267e7), an install's activation through `activate_image`, stores `applied_ = P_b` and answers no quorum
waiter at an index <= P_b. `answer_waiter` answers by the exact index of each later applied entry, so a proposal
placed at an index the image covers is never answered, and `propose`'s `co_await p` ignores its token once the
entry is placed. A Xapiand write waiting there holds its index's turn forever (seed 150: placed 650, applied
649 -> 717 by an install, unanswered 254 s+); a step-down never wakes it. After this quest, the activation answers
every waiter it covers, and a proposal placed before its waiter registers is answered too.

## Acceptance criteria

- A1 [artifact] The journal lists every waiter kind strata keeps (`waiters_`, readers, staged) and every path that
  moves `applied_` or `published_` without applying entries one by one (adopt, adopt_damaged, refound, repair if
  any), each with whether it answers the waiters it passes, at file:line.
- A2 Each such waiter is answered when an activation covers it: a proposal at an index <= P_b answers
  `kronuz::consensus::compacted` (consensus's own answer for a placement below its retained log; never
  `superseded`, which would be false when the entry committed in its term); a reader at <= P_b wakes; a proposal
  placed but not yet registered at the activation answers `compacted` at registration. A deterministic strata
  unit test per case (a quorum waiter, then an image activation past its index), each failing without the fix (a
  mutant job with a FAIL line).
- A3 TSan of the new tests and of test/group's install tests, 25x in a loaded run, clean.
- A4 [ci] strata CI green at the landed commit.

## Contracts

strata's group API: `propose` may now answer `compacted` where it never answered before. Xapiand's follow-up
(deposed-turn-held) maps it to an indeterminate 503 at the write, as `shard rpc: aborted` is.

## Decisions

The lead, 2026-12-31 (D247): release-breaking, with deposed-turn-held. The fix is the journal's option 1
(answer covered waiters with `compacted` in `adopt`); a Xapiand-side bound on the wait is rejected (a widened
bound on an unbounded wait, not the mechanism).

## May land early

None.
