# master-rows-red: Master's arm64 and FreeBSD workflows are green again: each red row attributed and fixed

Risk: normal. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status master-rows-red`.

## Outcome

Master's arm64 and FreeBSD workflows pass again, each red row attributed to its commit and cause.
arm64 has been red on 10 of its last 11 master runs, since the memory-floor-wiki landing
(Xapiand:19bb39afc): gate7c_rows fails on t10_lua (run 51197208722), then on t1_census
(`offender Xapiand:T`) and t2_stored_asan ("a client that left mid-upload: volumes 7 -> 8, GET
200") through run 51612011836 at 973056022, while ctest passes 285 of 285. FreeBSD fails
cluster_process_single, _tokens and _removed with `PermissionError: 'lsof'` on its runner.

## Acceptance criteria

- A1 [artifact] `docs/dev/platform-rows-red.md`: per red row, the first red master commit (from
  the workflow history), the cause at file:line with the run's log lines, and whether it is the
  product, the row's harness or the runner.
- A2 Each product cause is fixed with a test that fails without it; each harness cause is fixed
  in the harness; a runner cause (lsof's permission) is worked around in the harness without
  weakening what the row checks.
- A3 [ci] arm64 and FreeBSD green on a dispatched run at the quest head (freebsd.yml dispatch
  builds only; the rows run on master pushes, so the landing's master run is the final proof).

## Contracts

None.

## Decisions

- Lead, 2026-12-24 (after A1, Xapiand:08471d87e): t2_stored_asan is the harness (a write after the client leaves); t10_lua is runner noise, recorded in docs/dev/flakes.md; the FreeBSD lsof fix (sockstat in tests/cluster/test_cluster_process.py) waits for cluster-flakes, which owns that file; t1_census's ALLOW addition of Xapiand:T (the transition pool, src/database/pool.cc:888) is a gate change for the owner, as D217 was.
- Lead, 2026-12-24: attribution first (A1); the file set widens to the files A1 names. Gate and
  CI workflow changes need the owner's explicit yes; a fix that edits a workflow file stops for it.

## May land early

The A1 document, and the harness fixes for t2_stored_asan and t1_census (D225), with t10_lua's
flakes entry: arm64's rows then run them on master while the FreeBSD fix waits for cluster-flakes.

## Tasks

None: one contributor.
