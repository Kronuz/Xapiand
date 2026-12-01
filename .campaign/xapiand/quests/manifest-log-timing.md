# manifest-log-timing: strata manifest_log bounds work, not wall-clock ratios

Risk: low. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status manifest-log-timing`.

## Outcome

strata's `test/manifest_log_test.cc` bounds its replay and read costs by work it counts (edits
applied, bytes decoded, comparisons or allocations), not by ratios of wall-clock timings, so it
passes on a loaded shared runner and still catches the regressions the bounds guard. It has
flaked on macOS CI runners at least four times (hunt rows "manifest_log replay cost" and
test/manifest_log_test.cc:1201): `sparse_ratio < 4` at 4.9x on rocksdb-parity's CI
(run 46592770800), `segments_ratio < 20`, `fields_ratio < 40` and the replay-time bound.

## Acceptance criteria

- A1 Every wall-clock bound in test/manifest_log_test.cc becomes a bound on counted work, or a
  printed number with no CHECK; the suite passes: the build-test check
- A2 Each regression a replaced bound guarded still fails the test: a mutant per bound (for
  example, the sparse deleted-set read made quadratic) killed by manifest_log: jobs
- A3 [artifact] The test's comments name what each bound counts and why the bound holds

## Contracts

None: a test-only change.

## May land early

All of it: tests only.
