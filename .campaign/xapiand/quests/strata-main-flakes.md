# strata-main-flakes: strata main green: three flaky test premises fixed

Risk: low. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status strata-main-flakes`.

## Outcome

strata main is green again after strata-parallel-ingest landed (main CI 49708395933 red at strata:0bb64589). Three tests had a false premise about scheduling; each is fixed in the test, with a regression case that reproduces CI's failure deterministically, and no engine code changes. Root cause and proofs: ~/.scratch/xapiand/ingest-red/ (the lead's investigation, 2026-12-15).

## Acceptance criteria

- A1 group_build_wait_inline after-park waits for `done || io.blocked` (a write parked behind a claimed, not-yet-gated build is covered by the release and the all-answer and read-back checks); a regression case with a 20 ms delay between claim and gate fails without the fix: a `--fails-without` job.
- A2 parallel_ingest's threaded and threaded_sealed apply through a build (`apply_through`: park until `builds_finished` moves, a 120 s loud guard, never a silent flush_owed drop); a `starved_worker` case blocking the first worker `seg-` create 1.5 s fails with the old bounded loop: a `--fails-without` job.
- A3 group_catalog_attach waits for the writer's first write before the five opens and checks writes continued across them (hunt row, CI strata 49668804624 arm64); a delayed-writer case fails without it: a `--fails-without` job.
- A4 The full suite passes (build-test) and [ci] strata CI is green on every platform at the landed commit.

## Contracts

None: tests only.

## Decisions

- Lead, 2026-12-15: fix forward on main, tests only (no engine change: none of the three is a divergence; proofs in the investigation).

## May land early

None.

## Tasks

T1 the three test fixes and regression cases (implementation, economical, medium).
