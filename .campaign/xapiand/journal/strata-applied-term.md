# strata-applied-term: journal

State: waiting on jobs 261130-123012-8a6c50 261130-123037-c28886 261130-123039-833c60 261130-123042-82ac97 261130-123044-5a70c2 261130-123046-4f2156 261130-123048-96c019 261130-123050-4fb310 261130-123052-4a70e0 261130-123055-efd5ac 261130-123057-581d20 261130-123059-cfdf8a 261130-123101-537419 261130-123104-153135 261130-123106-81a13d
Quest: .campaign/xapiand/quests/strata-applied-term.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

Round 2 at strata:98834302 (pushed): the durability review (APPROVE at 2ef1b921) notes folded in,
each enforced. N1: apply refuses a term on a standalone (no position) or logged index; test on a
logged index (a host on its own faultfs), mutant logged-term-accepted. N2: another term at the
applied log index refuses; test {5, 2} with term 7 after {5, 1} term 6, mutant
same-index-other-term. N4: the crash loop counts outcomes per write path and CHECKs both pairs on
both. N3 is strata-journal-behind's (left). Locally under quiet light: index_test whole and
`applied-term` pass, the three apply mutants killed. Jobs at 2ef1b921 cancelled (superseded); the
same set queued at 98834302, plus the reviewer's probe (--fresh: it patches index_test.cc).

## Next

1. Read the jobs; on green, State: ready to land (durability APPROVE at 2ef1b921; the round-2
   diff is the three notes).

## Blocked on

Nothing. msg-416: the lead widened the file set (closed).

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what), name every job you examined, failures included (`campaign brief` lists failed
jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A1 | value tests 261130-123037-c28886; mutants (`--fails-without`) reopen-drops-term 261130-123039-833c60, commit-drops-term 261130-123042-82ac97, term-from-head 261130-123044-5a70c2, term-always-written 261130-123046-4f2156, apply-keeps-term 261130-123048-96c019, install-keeps-term 261130-123050-4fb310, lower-term-accepted 261130-123052-4a70e0, same-index-other-term (N2) 261130-123055-efd5ac, logged-term-accepted (N1) 261130-123057-581d20, pre-term-refused 261130-123059-cfdf8a, pre-term-unwidened 261130-123101-537419, pre-term-appended 261130-123104-153135; review probe 261130-123106-81a13d |
| A1b | 261130-123037-c28886 (an empty transaction at {4, 1} with term 6 records and commits (4, 6)); mutant apply-keeps-term 261130-123048-96c019 |
| A2 | build-test 261130-123012-8a6c50; CI on the pushed branch |
| A3 | docs/mechanisms/applied-term.md; CHANGELOG.md (created: strata had none) |

Cancelled, superseded by round 2: 261130-115408-20e841 (build-test at 2ef1b921, running), the
value job 261130-115423-bf62d3 and the ten mutants 261130-115427-44370c to 261130-115503-032340
(queued or skipped). Review: .campaign/xapiand/reviews/strata-applied-term-durability.md (APPROVE).

## Result

`apply(t, at, term = 0)` and `applied_term()` in strata's core; the manifest log's applied_term
scalar (bit 5, after applied_count), files version 0x8000'0009, a 0x8000'0008 log read with term 0
and rolled over at its first commit. How it works: strata docs/mechanisms/applied-term.md. Matches
strata-journal-behind's `applied_term_known` stub (`apply(t, at, std::uint64_t)`, `applied_term()`),
so its contributor deletes the stub and the two-argument branch. No timing claim: one scalar per
term change in the edit, none otherwise.

## Rulings I made

- `apply(t, at, term = 0)`: one signature with a default, so the stub's `requires` holds and every
  standalone or turn-log caller keeps writing 0 unchanged.
- At a new position, a term below the applied one, or another term at the applied log index (N2),
  throws `std::invalid_argument` before any change; a skipped replay keeps the pair.
- A term with no position, or on a logged index (N1), throws: a logged index's turn-log replay
  moves the position without a term, so it must never hold one.
- An old manifest (files version 0x8000'0008, `files::pre_term_version`) reads with term 0: the
  snapshot lacks the scalar, edit masks widen past applied_count; its open owes a rollover
  (`log_read::version`), so no new-version edit is appended to an old log.
- The previous fixtures stay as the old-version proof (test/fixtures/manifest_log/pre-term).
- CHANGELOG.md did not exist in strata; created with an Unreleased section.
