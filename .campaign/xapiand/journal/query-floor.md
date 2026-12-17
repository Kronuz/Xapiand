# query-floor: journal

State: blocked on lead: C-wiki rows (A4: C-wiki and/count, and/search, phrase/count, phrase/search miss 0.8 at p50; phrase/count, phrase/search at p99; C-logs agg_histogram/search p50, agg_stats/search p99 miss in the exclusive round only). Options and recommendation under "Blocked on".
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

1. The lead rules on the C-wiki rows ("Blocked on", first item). On (b): State "ready for review" at the head
   (src/ = Xapiand:b8ba49455's) and `campaign verify query-floor --for A1` (build-test; the gate's last two failures
   are master flakes: cluster_process_schema_record hunt.md:697, cluster_process_restore_twice hunt.md:718). On (a):
   one light `sample` job of C-wiki term/`and`/phrase at S-444ba0a3d and S-b8ba49455 (a wiki variant of `$Q/profile.sh`).
2. Read so far, all in docs/perf/query-floor.md: A4's final table ("A4: the final table"), e6 ("C-wiki `and` and
   `phrase`: the bump against fix 2"), e5 reruns ("The prospect bump"). `$Q/full/final/<corpus>` report with
   `python3 $Q/probe/sf/harness/closing_floor.py report --out ...`; e6 with `python3 $Q/compare.py $Q/ab/e6 base new wiki`.
3. Mutant branches (never land): query-floor-mutant-spy Xapiand:deee07aa2, query-floor-mutant-count
   Xapiand:1ccf882fa, query-floor-mutant-lt-head Xapiand:e91748830.

## Blocked on

- C-wiki rows (A4), for the lead. The exclusive finals (261217-085509-2786e1 wiki, -085510-245dd1 logs) miss 0.8 on:
  C-wiki p50 and/count 1.146, and/search 1.093, phrase/count 1.145, phrase/search 1.141; p99 phrase/count 1.059,
  phrase/search 1.113 (f2's five strict rounds agree at p50, 1.03-1.17; p99 and/search 0.804 there, 0.686 final);
  C-logs agg_histogram/search p50 0.898 and agg_stats/search p99 0.910 (meet at f2's median, 0.765 and 0.737; both
  straddled in the dry run, 0.878 and 0.762; no change here touches a search with `_aggs`). Every other class meets,
  every C-logs range/term_range/sort class included (0.008-0.737).
  My read of the cause: (1) no change of this quest targets C-wiki; at fix 2 (e6 base) `and`/phrase were at X's time
  (S/X 0.99-1.09 p50); (2) the bump made them 10-15% slower (e6: and/count new/base 1.152, phrase 1.10-1.15, term
  1.17-1.33, `or` 1.03): a near-constant +0.04-0.08 ms per term/`and`/phrase query, 40 of 40 term and `and` counts
  slower, `or` flat; a fixed cost per single-term/conjunction search in prospect 4e676ab or its termdict/automata/
  strata pins, not located (profile 19ecfc samples only C-logs ranges); (3) the floor: 0.8x X is 0.24-0.33 ms,
  S's own term/count time and 0.02-0.1 ms above the client floor, so meeting it needs a shorter path for every
  sub-ms request, not a scorer fix.
  Options: (a) fix here: profile C-wiki at both arms (one light job), take back the bump's fixed cost (lives in
  prospect/termdict, outside the file set: a prospect change anyway); expected yield back to about 1.0x X at p50
  (e6 base), still short of 0.8; 0.8 needs about 0.08 ms (25%) off every sub-ms request, no measured lead yet.
  (b) split: land query-floor with C-logs met (every dry-run miss of this quest's mechanisms fixed: range counts
  1.11-1.59x to 0.34-0.74x, term_range/search p50 1.63x to 0.73x), and open a follow-up quest for C-wiki
  `and`/phrase and the agg cells: a sub-ms request-path profile, the bump's regression filed with prospect.
  Recommendation: (b). The remaining gap is a different mechanism (per-request fixed cost) in other repositories,
  and (a)'s first step cannot reach 0.8.
- Old finals 261217-062856-f03db1 (wiki), -062857-94f663 (logs): exit 125 "slot moved" (msg-3), replaced by
  261217-085509-2786e1, -085510-245dd1. Gate 261217-051018-8f59b7 at e935f11ad: 236/237, the one failure
  cluster_process_restore_twice "503 after 0.5 s" is the master flake at hunt.md:718.

- Answered: msg-3 (lead: finals exited 125 "slot moved" after identity df8b78 ran in the slot; do not `job rerun` them;
  resubmit fresh without `after`): done here: 261217-085509-2786e1 (wiki), -085510-245dd1 (logs), exclusive, no
  `after`. They need no slot build (they run the binaries copied to `$Q/bin`), so none was queued; no identity job
  queued beside them.
- For the lead: gate 261217-030926-f16704 at e7cc11d2d failed one test, cluster_process_schema_record "writes adding
  no field ask the root nothing (27 -> 28; asks {'node1': 1})": the known master flake in .campaign/xapiand/hunt.md
  (line 697; also failed parity-rows 261216-150603-4152de, deferred-red-cluster 261216-152750-e897b9 and
  261217-015716-840f8b, indexing-restructure 261216-215433-348bf5). 236/237 passed. Not this quest's; the gate
  reruns at the final head.
- For the lead (tooling): the first e5/f2 rounds are "raced": the profile rerun 261217-031239-c7d79f ran in the slot
  between their build and them, though every round runs a binary copied to `$Q/bin`. `campaign job rerun` of the
  two throttled rounds and the skipped final pair requeued every e5/f2 round with `after` the same old build, so the
  reruns may be marked raced again. e6 has no build dependency.
- msg-2 (lead: prospect-two-phase-source landed, bump and e5): done here: master merged (3ecd513b2), pins
  prospect 4e676ab, termdict 3f13708, automata a289a07 (Xapiand:39ba3a619; strata stays at 85c64fb and the build
  links), e5 and the full standing queued (Next 1-3).
- Nothing open. msg-1 (lead, option (a)): done here: range_time's column-scan floor stated (docs/perf/query-floor.md
  "range_time counts"), Evidence rows filled, State set to wait on prospect-two-phase-source. The probe's patch for
  that quest: `$Q/probe/source-scorer-two-phase.patch` (scratch prospect at eef601d; one light round, counts equal
  X: term_range/count p50 2.34 -> 0.52 ms, search 3.23 -> 1.33 ms; wide ranges under `status:200` 10-20% slower).
- range_time/count p50 0.86x (e4) is prospect's column scan; `accept` is at its floor in range.cc (change 2 lost).

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | at Xapiand:e935f11ad: gate 261217-051018-8f59b7 (236/237; cluster_process_restore_twice, master flake hunt.md:718), count test 261217-031238-c24cb3 (at e7cc11d2d); fails without: fix 2's mutant Xapiand:1ccf882fa 261216-182942-ee370e, fix 1's mutant Xapiand:deee07aa2 261216-182945-6f1e41; measured: fix 1 e3 (rounds 261216-172844-400140 .. -172850-a31827), fix 2 e4 (rounds 261216-183017-4b7827, -183020-68717e, -183024-7b220e, -183027-f97bee), docs/perf/query-floor.md |
| A2 | at Xapiand:e935f11ad: gate 261217-051018-8f59b7, identity 261217-031238-df8b78 (at e7cc11d2d); fails without: 261208-190800-b62a87 (at e29dcf133), 261216-182953-8da310 (mutant Xapiand:e91748830); measured win and floor: docs/perf/query-floor.md (rounds 261208-153055-0bdedc .. -153113-e7b4c2, profile 261208-182657-77a703) |
| A3 | [decision] does not apply: profile 261217-031239-c7d79f (rerun of 261216-183300-8d9170; same binary S-444ba0a3d) puts the unpacker at 36 samples and `madvise` at 63 of 11,776 query-work samples (0.3%, 0.5%); docs/perf/query-floor.md "A3" |
| A4 | final exclusive table: 261217-085509-2786e1 (wiki), 261217-085510-245dd1 (logs), S-b8ba49455 against X; five strict rounds f2: 261217-062854-cc82bd, -062855-2c2c9a, -062855-53332a, -062856-87acb8, -062820-1cb4e3 (wiki), -062854-0d5cd8, -062855-86de8f, -062855-0b81b3, -062410-ae0c95, -062856-e4210f (logs); e5 ranges A/B reruns 261217-062853-7fec67, -062853-76458c, -062853-7f7391, -062854-88ce8f, -062854-428868; e6 C-wiki A/B 261217-063016-0c5f97, -063018-9e4d23, -063019-373071, -063020-64d341, -063021-486bea; docs/perf/query-floor.md "A4: the final table". C-logs meets on every range/term_range/sort class; misses: C-wiki and/phrase (p50 1.09-1.15, p99 phrase 1.06-1.11), C-logs agg_histogram p50 0.898 and agg_stats p99 0.910 in the exclusive round ("Blocked on") |

## Result

docs/perf/query-floor.md. A2 (Xapiand:6969cdb2e): range values read in place, 7-24% less time at p50. A1 fix 1
(Xapiand:8845377dc): searches without `_aggs` run without a spy, range searches 17-24% less at p50. A1 fix 2
(Xapiand:9c489b20a, 444ba0a3d): a count asks for no hits and drops its sorter, range counts 22-33% less at p50,
37-57% at p99. A3 does not apply (0.5%). The prospect 4e676ab bump (Xapiand:39ba3a619): term_range 75% less as a
count, 53% as a search at p50; p99 term_range 13-14% slower (still 0.50-0.60x X). A4 final (exclusive): C-logs
range/term_range/sort 0.008-0.737x X at p50 and p99 (dry run 1.11-1.63x); C-wiki and/phrase miss 1.06-1.15x X, and
the bump slowed them 10-15% against fix 2 (e6); C-logs agg_histogram p50 0.898, agg_stats p99 0.910 in the exclusive
round (0.77, 0.74 at the strict median). Change 2 (inline compare) a loser, reverted.

## Rulings I made

- e4 round 1 (ae17c4), the lead's ruling: fix 2 is reported from rounds 2-5, round 1 beside it
  (docs/perf/query-floor.md, after fix 2's table). The profile 8d9170 ended at 19:26:56 and round 1 began at
  19:51:21, so the profile does not explain round 1; it is outside rounds 2-5 in four p50 cells, both ways, and
  changes no verdict. Dropped as the tool's race requires.
- The bump pins termdict and automata in Xapiand at prospect 4e676ab's pins (strata 85c64fb pins termdict d7f5954,
  which lacks cursor::seek(from, visit)); strata, journal, completion and task stay at Xapiand's pins (one-writer:
  not mine), and a Debug compile check under quiet light linked xapiand with them.
- Beside e5 (ranges A/B) and the exclusive final round, five strict rounds of the full harness at the bump (f2): one
  exclusive round alone cannot judge C-wiki's phrase p99 (f1's five rounds span 0.67-2.84).
- `brief` marks e4 round 1 (ae17c4) "raced": the profile 8d9170 ran in the slot between build ba4105 and that round.
  The rounds run the binaries copied to `$Q/bin` (S-56b4c927e, S-444ba0a3d), not the slot's build, and the jobs ran
  one after another, so the round measured the same binaries; e4's five rounds stand. The lead rules if not.
- The probe (two-phase source_scorer) ran locally under `quiet light` in scratch, never as evidence: it decides only
  where the fix lives; the numbers that decide come from e5 after the pin bump.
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
