# typed-waits: src waits only through src/wait.h; the compiler rejects a wait with no bound

Risk: high. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status typed-waits`.

## Outcome

Xapiand's source waits only through src/wait.h, whose waits take an `Until` made from a `cluster::WaitBound` (or a named local exclusion), so the compiler rejects a wait with no bound; the regex wait gate, its self-test and its table are deleted. Design: reviews/request-deadline-architecture.md section 3 (Xapiand:c806f3fa7); about 65 sites in 25 files; no task library change. After the release unless the owner pulls it in (D233).

## Acceptance criteria

Three to five, at outcome level: `- A1 <criterion>: <the test that shows it>`. An untagged one
needs a job tagged `--for A1` passing at the landed code, often the suite; tag one `[artifact]`
(a committed `path`), `[decision]` (a PLAN.md Decisions id), `[manual]` (checked by hand) or `[ci]`
(CI green at the landed commit) when no job can show it.

- A1 src/wait.h with the types of the architecture review's section 3, a compile test that every unbounded shape (the 16 of probe 261227-144303-9cb478) fails to compile, and its mutant.
- A2 Every site the census (tests/test_request_deadline_census.py) lists is moved; the census expects none outside src/wait.h.
- A3 The names rule in async_check replaces the regex gate; the gate, its self-test and its table are deleted.
- A4 The site tests and their mutants from request-deadline still pass and still kill.
- A5 [ci] CI green at the landed commit.

## Contracts

Internal API src/wait.h only; no task library, format or wire change.

## Decisions

Lead 2026-12-27 from the architecture review: after the release by default (D233); the owner may pull it in. Task library changes T1/T2: not needed (owner's call if ever).

## May land early

src/wait.h with its compile test, before any site moves.

## Tasks

<The steps that build the feature, one agent each: `T1 <what> (files; assignment, tier, effort;
after T0)`. Each merges into the quest branch on its own tests.>
