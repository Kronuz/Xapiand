# query-floor: journal

State: ready for review
Quest: .campaign/xapiand/quests/query-floor.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

- Change 1 (Xapiand:6969cdb2e, values read in place): a win, 7-24% less time at p50 in every range class (rounds
  261208-153055-0bdedc, -153100-4dda4d, -153105-254763, -153109-8c018f, -153113-e7b4c2). D198 is still missed
  by every count class and by term_range/search at p50.
- Change 2 (Xapiand:743ddfa61, inline bound compare): a loser, e2/e1 0.93-1.07 inside the A/A (rounds
  261208-174505-8e0005, -174509-8a6ad6, -174512-f5ebd6, -174515-9608d2, -174518-554ce8). Reverted in
  Xapiand:b31e054f7, so `src/` equals change 1 again. That makes one loser in a row.
- The identity job 261208-153015-19b9d0 aborted on a test bug, not a mismatch. Log: "terminating due to uncaught
  exception of type engine::Error". The random round built a source whose last bound was empty, which
  `MultipleValueRange::unserialize` refuses (StringList skips a trailing empty value, so size() is 2).
  test_coverage_multivalue_range passed in the same job. Fixed in Xapiand:eb98389bb (random bounds are never empty).
  Rerun fresh as 261208-182653-94a771 (`--build`, Debug, `build-test-<commit>`).
- aa2247 failed because the slot moved. The profile 3fc594 failed on my own quoting, not on tooling:
  `$JOB_REF_SF` sat inside a single-quoted variable and was never expanded. Resubmitted fresh through
  `$Q/profile.sh`: 261208-182657-77a703 (writes `$Q/profile/logs/S/r92.sample.txt`).
- 94a771 passed (test_query_floor and test_coverage_multivalue_range, Debug, at Xapiand:b31e054f7).
- Profile 77a703: `accept` fell from 26% to 11% of the query work (60% fewer samples). Scoring is 34% (A1), the value
  column 24% (prospect), postings 7%. A2 is at the floor of src/multivalue/range.*; docs/perf/query-floor.md's last
  section has the shares by site and what lies outside the file set. Stopped there, as the method's floor allows.

Setup (scratch `/Users/kronuz/code/Kronuz/Xapiand/.scratch/xapiand/query-floor`): X is speed-floor's
v1.0.0-alpha.11 binary (fresh job 261208-130549-06e894 at cfc2a5b80, sha256 dc1447f7...), copied to `bin/xapiand-X`;
C-logs 200k slice and `logs.ranges.jsonl` (the 120 range_time, range_size, term_range queries) copied from
speed-floor's data. `round.sh OUT K NAME=BIN ...` runs speed-floor's driver (Xapiand:37f4fec42
`harness/closing_floor.py`, closing harness Xapiand:ec4e6d937) once per S arm, each against X, arms rotating by
round; `compare.py EXPDIR A B` gives per class S/X per arm, B/A and the X-against-X A/A. Release builds go to
`build/` (incremental, one per commit, binary copied to `bin/xapiand-S-<commit9>`); tests to `build-test/` (Debug).

## Next

1. Round 2 evidence at Xapiand:444ba0a3d: gate (`campaign verify --for A1,A2`), A1 count test, one mutant per fix
   (fix 1: branch query-floor-mutant-spy Xapiand:deee07aa2; fix 2: query-floor-mutant-count Xapiand:1ccf882fa), A2
   identity at the head; strict rounds e4 (base Xapiand:56b4c927e vs new Xapiand:444ba0a3d, each against X).
2. A3: re-profile after fix 2 (<5% of query work: record and leave; else the lazy unpacker, search_views.h:166).
3. A4: per class on speed-floor's driver under strict, one exclusive confirming round.

Done this session:
- A1 fix 2 (Xapiand:9c489b20a): `query_field_t::count` (utils.h), set in count_view, honoured in get_mset over the
  URL and the body (offset 0, limit 0). Xapiand:444ba0a3d: a count also drops its sorter (built, so its errors stay;
  a sorter makes the search visit and score every match). Test: tests/test_query_floor_count.cc's node case (two
  shards: range, body window, URL window, query string, URL sort, body sort, collapse; hits empty, totals the
  search's, sorted count's `top` 0 while the sorted search's > 0). Local Debug: 142 checks OK; local mutants fail
  (window: 5 FAIL lines; sorter: `by_sort.top == 0.0`).
- Scratch `$Q` = /Users/kronuz/code/Kronuz/Xapiand/.scratch/xapiand/query-floor (`build-wt` the worktree's Debug
  build, target `xapiand_test_query_floor_count`; `run/` the tests' cwd). Keep until the quest lands.

## Blocked on

- Nothing. (utils.h granted; the earlier file-set question is answered.)

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | fix 1 Xapiand:8845377dc; measured win e3 (docs/perf/query-floor.md; build 261216-172842-60aae4, rounds 261216-172844-400140, -172845-52921a, -172847-118d23, -172848-c96f1c, -172850-a31827); identity and mutants after fix 2 |
| A2 | at the merged head fc79c73b4: gate build-test 261216-153236-3c6e62 (`--for A2`, passed: test_query_floor and test_coverage_multivalue_range among 235/235); fails-without at mutant e29dcf133: 261208-190800-b62a87 (exit 8, 10 "mismatch on value" lines; holds: range.cc unchanged); measured win and floor: docs/perf/query-floor.md (rounds 261208-153055-0bdedc .. -153113-e7b4c2, profile 261208-182657-77a703) |
| A3 | <blocked: file set; under 1% at profile 261216-153548-dc4957> |
| A4 | <needs A1> |

## Result

Change 1 (Xapiand:6969cdb2e): p50 7-24% less time in every range class, p99 7-13%; S/X at p50 now range_size/count 1.00,
range_time/count 1.22, term_range/count 1.47, term_range/search 1.52 (still miss 0.8); searches range_size/range_time meet.
docs/perf/query-floor.md. Change 2 (inline compare) is a loser, reverted.

## Rulings I made

- Profile: speed-floor's job 261208-140950-c97d4a at the same `src/` (master 5d3000833 = a5bbdf111 in `src/`).
  `MultipleValueRange::accept`'s self time sits at +443 (disassembly of that S binary): the StringList iterator
  structs written as two 8-byte stores and read back as one 16-byte load (a store-forwarding stall), per candidate.
- X binary reused from speed-floor's fresh build at cfc2a5b80 (same sha256), not rebuilt.
- The A/A beside each A/B is X against X: each round runs X twice (once beside each S arm).
- "Fails without the change": the change keeps every result, so no test can tell it from the code it replaces; the
  identity test's teeth are shown at a mutant of the change instead.
- Change 2's loss is stated in docs/perf/query-floor.md and reverted with a commit, never force-pushed.
- Pre-existing, outside this quest: `MultipleValueRange`/`GE`/`LE::serialize` emits a list whose last bound may be
  empty, and `unserialize` refuses it (StringList skips a trailing empty value). A keyword range `["", ""]` would
  not round-trip. Untouched here; the lead decides.
- A1 class "a count's path scores no match", its sites: the top-k window (fixed, fix 2), the sorter's visitor
  (fixed, Xapiand:444ba0a3d), the spy (count_view passes none), the collapse's visitor (still scores: the
  collapser ranks by weight inside src/engine/strata/search.cc, outside the set; counts with `collapse` are not in
  the harness). Each fixed site has a value check in test_query_floor_count.
- Fix 2 parses the body's `_offset`/`_limit`/`_check_at_least` as before (a bad type is still a ClientError), then
  overrides the window: identical errors.
- Jobs examined that failed on tooling or on me: 261216-153217-bfdb13 (`job rerun` of 0a3188 reused its build dir
  `build-test-2e9c1bb5b`, whose CMake cache names 0a3188's checkout: "does not match the source"; the gate
  3c6e62 at the same commit ran both identity tests, so no third run); 261208-174501-aa2247 (exit 125, slot moved), 261208-174347-3fc594
  (my quoting), 261208-154210-91d1df (skipped: its dependency 19b9d0 failed).
