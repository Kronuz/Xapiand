# query-floor: journal

State: waiting on jobs 261208-153015-19b9d0 261208-154210-91d1df 261208-174347-3fc594 261208-174458-fbfcfc 261208-174501-aa2247 261208-174505-8e0005 261208-174509-8a6ad6 261208-174512-f5ebd6 261208-174515-9608d2 261208-174518-554ce8
Quest: .campaign/xapiand/quests/query-floor.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

Experiment 1 (Xapiand:6969cdb2e, values read in place) is measured: a win of 7-24% at p50 in every range class,
beyond the X A/A; D198 still missed by every count class and by term_range/search p50 (docs/perf/query-floor.md,
"Change 1"). Rounds 261208-153055-0bdedc, -153100-4dda4d, -153105-254763, -153109-8c018f, -153113-e7b4c2.

Experiment 2 (Xapiand:743ddfa61): the sources compare bounds with an inline byte loop (`compare_bytes`) instead of
std::string_view::compare's memcmp call (two calls per candidate on the single-value path). Jobs: build
261208-174458-fbfcfc (copies `bin/xapiand-S-743ddfa61`), identity tests 261208-174501-aa2247, strict rounds
261208-174505-8e0005, -174509-8a6ad6, -174512-f5ebd6, -174515-9608d2, -174518-554ce8 (arms e1 = 6969cdb2e,
e2 = 743ddfa61, into `ab/e2`). Profile of S at change 1 on the range queries: 261208-174347-3fc594 (writes
`profile/logs/S/r92.sample.txt`).

Setup (scratch `/Users/kronuz/code/Kronuz/Xapiand/.scratch/xapiand/query-floor`): X is speed-floor's
v1.0.0-alpha.11 binary (fresh job 261208-130549-06e894 at cfc2a5b80, sha256 dc1447f7...), copied to `bin/xapiand-X`;
C-logs 200k slice and `logs.ranges.jsonl` (the 120 range_time, range_size, term_range queries) copied from
speed-floor's data. `round.sh OUT K NAME=BIN ...` runs speed-floor's driver (Xapiand:37f4fec42
`harness/closing_floor.py`, closing harness Xapiand:ec4e6d937) once per S arm, each against X, arms rotating by
round; `compare.py EXPDIR A B` gives per class S/X per arm, B/A and the X-against-X A/A. Release builds go to
`build/` (incremental, one per commit, binary copied to `bin/xapiand-S-<commit9>`); tests to `build-test/` (Debug).

## Next

1. When e2's rounds pass: `python3 $Q/compare.py $Q/ab/e2 e1 e2`. A win is e2/e1 below 1 in the medians and
   outside the X A/A band; record it as "Change 2" in docs/perf/query-floor.md (win or loss, with numbers). If it
   loses, revert 743ddfa61 with a commit (a loser counts toward the three-in-a-row stop).
2. Read the profile (261208-174347-3fc594, `profile/logs/S/r92.sample.txt`): the share left in
   `MultipleValueRange::accept` against `values_plugin::column::cursor::advance`, `packed_values::at`, scoring
   (`conjunction_scorer::score`, A1's, search.cc) and the scan. If what is left is outside src/multivalue/range.*
   (the value column reads in prospect, the source leading the conjunction because its cost, the column's document
   count, ties the term cover's), A2 has reached its file set's floor: say so and stop; A1 (no scores for counts,
   search.cc after cluster lands) is the next lever for the count classes.
3. At the final commit: rerun the mutant (`--fails-without --for A2`, a single value equal to the start refused,
   built like 0469cc9ce on top of the final code; 261208-154210-91d1df is at change 1 and stops counting once
   change 2's compare line lands), set State "ready for review", then the `--for A2` identity job.
4. A4's final table is one `exclusive` run at the end (not this step).

## Blocked on

Nothing.

## Evidence

| Criterion | Evidence |
|---|---|
| A2 | pending: identity 261208-153015-19b9d0 (change 1), 261208-174501-aa2247 (change 2); mutant 261208-154210-91d1df (change 1); rounds e1 measured (Doing) |

## Result

Change 1 (Xapiand:6969cdb2e): p50 7-24% less time in every range class, p99 7-13%; S/X at p50 now range_size/count 1.00,
range_time/count 1.22, term_range/count 1.47, term_range/search 1.52 (still miss 0.8); searches range_size/range_time meet.
docs/perf/query-floor.md. Change 2 pending.

## Rulings I made

- Profile: speed-floor's job 261208-140950-c97d4a at the same `src/` (master 5d3000833 = a5bbdf111 in `src/`).
  `MultipleValueRange::accept`'s self time sits at +443 (disassembly of that S binary): the StringList iterator
  structs written as two 8-byte stores and read back as one 16-byte load (a store-forwarding stall), per candidate.
- X binary reused from speed-floor's fresh build at cfc2a5b80 (same sha256), not rebuilt.
- The A/A beside each A/B is X against X: each round runs X twice (once beside each S arm).
- "Fails without the change": the change keeps every result, so no test can tell it from the code it replaces; the
  identity test's teeth are shown at a mutant of the change instead.
