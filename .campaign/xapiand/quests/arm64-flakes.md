# arm64-flakes: Root-cause master's arm64 flakes

Risk: low. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status arm64-flakes`.

## Outcome

Master's arm64 run (arm64.yml) fails at 4 of its last 5 completed commits, each on another test
(hunt.md, 2026-12-01). When this lands, each of the three failures below has a named root cause in
docs/perf/arm64-flakes.md, and the fix removes the cause: a bound that counts work instead of
timing a shared runner, a wait on the event rather than a racing count, or a product fix. Never a
looser number alone, never a retry.

1. `tests/test_loop_yield.cc:703` `chores_ms < on_loop_ms * 0.2` (run 46605156092, Xapiand:4334a317c).
2. `tests/test_node.cc:626` `test_concurrent_first_uses_of_index_settings_load_them_once`, its
   `waiting() == N - 1` (run 46598926354, Xapiand:1e00bc4b7).
3. 7c row `t10_lua_asan` rc 1 (runs 46612099832 and 46615868914). Its row log was not uploaded:
   arm64.yml's artifact paths sit under `.scratch/`, which upload-artifact skips as hidden. Reproduce
   it locally (this host is arm64) under ASan with harness/gate7c_rows.sh's t10_lua_asan line.

## Acceptance criteria

- A1 Each failure reproduces before its fix, at a stated rate: a job per failure at the base
  commit, run enough times to show it (or, when it won't reproduce here, the cause shown by a
  forced interleaving or a load that makes it deterministic; for a bound on a host-dependent
  measurement, the CI runs that failed, cited with the measured value, and a job here showing the
  value on this host).
- A2 Each fix removes its failure: the same job at the head, at least 3× as many runs as A1
  needed to see one failure, with zero failures.
- A3 Each changed bound still catches the regression it guards: a mutant per changed bound,
  killed (`--fails-without`).
- A4 [artifact] docs/perf/arm64-flakes.md names each cause, its evidence and its fix.

## Contracts

None. A cause in product code (src/) goes under Blocked on with its evidence; the lead files
it to the quest that owns the file.

## Decisions

- Lead (2026-12-01): no retries, no bare widening of a bound; a timing bound becomes a bound on
  counted work or a ratio of measured phases, as manifest-log-timing did.

- Lead (2026-12-01): tests/test_node.cc moves to `cluster` (B32: B31's exit 69 and the http pin's client-leaves cases); this branch's 52/23-line change to it is rebased onto cluster's when cluster lands, and the file returns here then.

## May land early

Each failure's fix, once its A1-A3 rows have jobs.

## Tasks

One contributor, the three in order 3, 2, 1 (newest and most frequent first).
