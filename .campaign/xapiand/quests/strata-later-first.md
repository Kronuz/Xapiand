# strata-later-first: strata build_wait later-first: no timing premise

Risk: low. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status strata-later-first`.

## Outcome

group_build_wait's later-first case no longer assumes the later build ends within ~8 writes of its start (CI strata 49741053108, linux-x86_64-gcc; main da4eca70 fails it 3 of 3 with a 3 ms delay on the later build's create). It stops writing at the later buffer's rotation (`builds.posted` past the seal's build) and then waits for the re-wake, so its 8 writes fit one buffer. Tests only. Proof and patch: ~/.scratch/xapiand/later-first/.

## Acceptance criteria

- A1 later-first passes with the later build's create delayed 0, 3, 10, 30 and 100 ms (a permanent delayed case, test-local IO), and the delayed case fails with the old loop: the suite job tagged `--for A1` and a `--fails-without` job at a mutant commit restoring the old loop.
- A2 The full suite passes (build-test) and [ci] strata CI is green on every platform at the landed commit.

## Contracts

None: tests only.

## Decisions

- Lead, 2026-12-16: fix forward on main, tests only; the investigation found the same failure on main (not strata-close-join-now's change).

## May land early

None.

## Tasks

T1 the fix and its delayed case (implementation, economical, medium).
