# query-floor: journal

State: waiting on jobs 261216-153217-bfdb13 261216-153236-3c6e62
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

1. Session 2026-12-16: master (cluster) fast-forwarded into the branch (Xapiand:4b7b4692b); `src/multivalue/range.*` and
   the test are unchanged by it. A2 at the merged head: identity rerun 261216-153217-bfdb13 (of 0a3188); the mutant
   b62a87 still holds (the tool: the code it reverts is unchanged); gate build-test 261216-153236-3c6e62.
2. Probe at the merged head: Release build 261216-153540-ecc7fc (`bin/xapiand-S-a36eaf147`), then profile
   261216-153548-dc4957 (`$Q/profile-a36eaf147/logs/S/r92.sample.txt`): read it for A1's path (exhaustive scan or
   top-k) and A3's madvise/free share after cluster.
3. A1 and A3 wait on the file set (Blocked on). A4 needs their changes; its "before" is the profile's binary.
4. Scratch `$Q` = /Users/kronuz/code/Kronuz/Xapiand/.scratch/xapiand/query-floor: build dirs, binaries, data,
   `round.sh`, `profile.sh`, `compare.py`. Keep until the quest lands.

## Blocked on

- Lead: file set for A1 and A3. The set is `src/multivalue/range.*`, `tests/test_query_floor*.cc`,
  `docs/perf/query-floor.md`; neither change lies there.
  - A1, where a count scores: COUNT parses its request with `QUERY_FIELD_SEARCH`, so `limit` defaults to 10
    (src/server/search_views.cc:3264-3266) and a body's `_limit`/`_offset` still apply
    (src/database/handler.cc:1386-1403); `count_view` (search_views.cc:2753) answers only `mset.estimated`, yet
    `run` (src/engine/strata/search.cc:871) asks prospect for k = first + limit hits. Prospect's top-k window and the
    exhaustive scan's `consider` score each match while k > 0; with k = 0 both only count (`count_task`, no
    `score()`). search.cc:879-880 (`m.score()` in the visitor) scores only when a sorter, spy or collapse is set,
    which no harness count has.
  - Options: (a) recommended: the count asks for no hits: `count_view` runs with offset 0 and limit 0 after the body
    is read (a `QueryField` flag `count_only` honoured in handler.cc's `get_mset`, which ignores `_limit`/`_offset`
    then); files src/server/search_views.cc, src/database/handler.cc (+ .h if the flag lives there). Same totals by
    construction (`options.count` is always exact). (b) An engine flag in `SearchRequest` that zeroes k in
    search.cc: wider (cluster serializes SearchRequest, src/cluster/search_host.cc), no gain over (a).
    Test: a DatabaseHandler count against a PostingSource whose `get_weight` counts calls: 0 after, >0 before
    (tests/test_query_floor_count.cc, in the set's glob).
  - A3: `Request::unpacker` (src/server/search_views.h:166) builds a msgpack unpacker with a 64 KiB buffer for every
    request, JSON bodies included; it is read only for a msgpack body (search_views.cc:777). Recommended: construct
    it on the first msgpack chunk (`std::optional`), so JSON and bodiless requests allocate nothing; files
    src/server/search_views.h, src/server/search_views.cc. Pending the profile (step 2) to show the share remains.

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | <blocked: file set> |
| A2 | identity at the merged head 261216-153217-bfdb13 (pending); fails-without at mutant e29dcf133: 261208-190800-b62a87 (passed: exit 8, 10 "mismatch on value" lines; holds at the merged head); gate build-test 261216-153236-3c6e62 (pending); measured win and floor: docs/perf/query-floor.md (rounds 261208-153055-0bdedc .. -153113-e7b4c2, profile 261208-182657-77a703) |
| A3 | <blocked: file set> |
| A4 | <needs A1 and A3> |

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
- Jobs examined that failed on tooling or on me: 261208-174501-aa2247 (exit 125, slot moved), 261208-174347-3fc594
  (my quoting), 261208-154210-91d1df (skipped: its dependency 19b9d0 failed).
