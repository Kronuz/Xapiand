# prospect-min-should-match: prospect: an OR that matches documents with at least N of its subqueries

Risk: normal. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status prospect-min-should-match`.

## Outcome

prospect gains a minimum-match disjunction: given subqueries and a count m (1 <= m <= n), it matches a
document when at least m subqueries match and scores it as the OR scores the matching ones. m = 1 is
the plain OR, and m = n matches exactly the AND's documents. It serves Elasticsearch's
`minimum_should_match` (absolute counts, percentages, and the default "30%" of `more_like_this`),
which Xapiand's more-like-this and bool queries need. It skips with the subqueries' block bounds (no
document-at-a-time scan of every posting when m > 1), so a selective m is cheaper than the OR.

## Acceptance criteria

- A1 Value tests against a brute-force model over random postings (n from 1 to 64, every m): the same
  documents and scores. m = 1 equals OR and m = n equals AND exactly. A mutant that counts one
  subquery twice is killed (`--fails-without`): the `build-test` check.
- A2 Top-k with block skipping: equal to the exhaustive result for top 10 and top 1000 on the bench
  corpus, and at m >= 2 it reads fewer postings than the OR. Before and after numbers at named commits
  from one `strict` job (`docs/mechanisms/query-operators.md` states the honest magnitude).
- A3 [artifact] `docs/mechanisms/query-operators.md` states the operator, its scoring and its skipping;
  `CHANGELOG.md` names the API.

## Contracts

Provides `prospect:min-should-match`; consumed by Xapiand's more-like-this (its `minimum_should_match`)
and, later, bool queries.

## Decisions

- Lead, 2026-11-30: more-like-this's contributor found prospect has no OR with a minimum count; ES's
  `more_like_this` defaults to "30%", so A3 there needs it. Its own quest in prospect.

## May land early

Nothing.

## Tasks

<The steps that build the feature, one agent each: `T1 <what> (files; assignment, tier, effort;
after T0)`. Each merges into the quest branch on its own tests.>

## Review

One `correctness` review, strong tier at high effort: the skip bounds when m > 1, ties at m = n, and scoring of partial matches.
