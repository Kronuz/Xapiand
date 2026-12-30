# query-floor review: design

Commit: Xapiand:8c7a39c1a
Verdict: APPROVE
Date: 2026-12-17

Scope: the lead's converge ruling D221 (PLAN.md, Xapiand:876cbdb3e): query-floor's A4 narrowed to the C-logs
classes but the two agg cells; C-wiki and the agg cells, with the prospect 4e676ab bump's C-wiki regression, split
into query-floor-wiki. Reviewed the branch at Xapiand:8c7a39c1a (`git diff master...8c7a39c1a`), the journal's
Evidence and Result, docs/perf/query-floor.md, and both quest files.

## Evidence I relied on

- A1: count test 261217-031238-c24cb3 (passed at Xapiand:e7cc11d2d); fails-without mutants 261216-182942-ee370e
  (Xapiand:1ccf882fa, fix 2) and 261216-182945-6f1e41 (Xapiand:deee07aa2, fix 1), both exit 8 on
  `test_query_floor_count`. A2: identity 261217-031238-df8b78 (passed at Xapiand:e7cc11d2d); fails-without
  261216-182953-8da310 (Xapiand:e91748830) and 261208-190800-b62a87, exit 8. They hold at Xapiand:8c7a39c1a:
  `git diff e7cc11d2d 8c7a39c1a -- src tests CMakeLists.txt cmake harness` is empty (the master merge
  Xapiand:38a9791e4 and every later commit touch only docs and .campaign), and each mutant reverts exactly the code
  that is still at the head (handler.cc `query_field.count` window and sorter; search_views.cc
  `needs_aggregation_spy`; range.cc `insideRange`).
- A4: the exclusive finals 261217-085509-2786e1 (wiki) and 261217-085510-245dd1 (logs), the five strict f2 rounds,
  e5 (261217-062853-7fec67 .. -062854-428868) and e6 (261217-063016-0c5f97 .. -063021-486bea), read from their
  output JSON under `.scratch/xapiand/query-floor/` (below), not from the journal's sentences.

## What I checked myself

Scripts in `.scratch/xapiand/review-query-floor-design/` (read-only over the jobs' JSON, no builds or timing):
`final_check.py` checks every S ms, X ms and final S/X cell of the A4 tables; `spot.py` recomputes e5/e6 cells
with per-round values; `e5.compare.txt`/`e6.compare.txt` are the contributor's `compare.py` rerun on the job
outputs, diffed against the doc's tables (`e5.doc.txt`, `e6.doc.txt`).

1. The split is sound. This quest's changes act on range decoding (range.cc, landed early), the spy for searches
   without aggregations (search_views.cc), a count's window and sorter (handler.cc), and range-in-conjunction
   scoring (the prospect bump). C-wiki `and`/phrase use none of the first three's targets; at fix 2, before the
   bump, they sat at X's time (e6 base S/X p50 0.99-1.09; dry run 0.93-1.06), so the remaining gap to 0.8 is the
   request path's fixed cost (client floor 0.21-0.32 ms against X's 0.30-0.41 ms and/count), a mechanism this
   quest never touched. The one part this quest did cause, the bump's +10-15% at p50, is named in D221 and owned by
   query-floor-wiki A1, whose criterion is provable (a profile at both arms, Xapiand:444ba0a3d and
   Xapiand:b8ba49455, naming function and repository, job ids). query-floor-wiki A3 carries every C-wiki class and
   the agg cells at p50 and p99 with a rerunnable rule (speed-floor's driver, five strict rounds, one exclusive
   final). The agg cells are described under the wrong mechanism (N1), which does not make them unprovable.
2. Landing the bump with the regression stated is the right call; keeping fix 2 without the bump fails this
   quest's own A4. e5 at fix 2 (base arm): C-logs term_range/count p50 S/X 1.277 (1.124-1.404) and
   term_range/search 1.417 (1.219-1.521), every round above 1.1; at the bump 0.353 and 0.656. No other C-logs
   class needs the bump, but term_range does. The bump's C-wiki p50 cost moves no meeting cell to a miss: `and` and
   phrase already missed at fix 2 (1.00-1.09), term stays inside the margin (term/count 0.455 -> 0.549, term/search
   0.702 -> 0.711). Its p99 tail is less clear (N2).
3. A1/A2 evidence holds at Xapiand:8c7a39c1a (above). The design of the change is the one mechanism: a count flag
   on `query_field_t` that zeroes the window and drops the sorter after the body's `_offset`/`_limit` are parsed
   (same errors), and the spy built only when the body asks for aggregations or collapses. `_doc_count` from
   `estimated` is exact without a spy: strata always counts (`options.count = true`,
   src/engine/strata/search.cc:872, `result.estimated` from `found.count` at :937), and test_query_floor_count
   checks it against a spy's count on one and three shards.
4. The doc's numbers are the jobs' numbers. `final_check.py`: 42 of 42 A4 final cells (S ms, X ms, S/X) match
   2786e1/245dd1's JSON. e5's table matches `compare.py` cell for cell. e6's table matches but for one range bound
   (N3). Spot cells: final wiki p50 and/count 0.338/0.295 = 1.146; final logs p50 agg_histogram/search 112/125 =
   0.898; e6 p50 and/count new/base 1.152 (1.030-1.450).

## Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| N1 | no | gap | ruling D221 | D221 and query-floor-wiki's Outcome group the two C-logs agg cells (65-125 ms searches) under "a per-request fixed cost on sub-ms queries", which a 0.05 ms cost cannot explain; their cost is the aggregation spy path that fix 1 deliberately keeps. query-floor-wiki A1/A2 profile only the sub-ms C-wiki path, so no criterion locates them, and A3's one exclusive round decides cells whose strict interval straddles 0.8 (exclusive 0.898/0.910, strict median 0.765/0.737, dry run 0.878/0.762). | docs/perf/query-floor.md "A4: the final table", C-logs bullets; .campaign/xapiand/quests/query-floor-wiki.md Outcome, A1-A3 | Lead: one text line in query-floor-wiki: a profile of agg_histogram p50 and agg_stats p99 searches naming the spy/aggregation share, or state that A3's exclusive round alone decides them | split carries each miss with its own mechanism | "" |
| N2 | no | gap | this branch | e6's p99 cells are in the table but not in the stated regression: term/search new/base 2.303 (every round at least 1.554; S/X 0.473 -> 1.083), and/count 1.531, and/search 1.497, while the prose and D221 say "10-15% at p50". The same binary's f2 rounds put p99 term/search at 0.88-2.21 ms (bimodal) and the final at 0.400x X, so the tail is real in e6 but unsettled. query-floor-wiki A1 frames only a fixed +0.04-0.08 ms per query, which would not locate a tail. | `spot.py` per-round values; e6 table rows p99 | One sentence in docs/perf/query-floor.md's e6 verdict naming the p99 cells, and query-floor-wiki A1 naming the p99 tail of term/`and` searches beside the p50 fixed cost | losses stated | "" |
| N3 | no | nit | this branch | e6 table, p99 term/search new S/X range reads (0.931-2.104); the jobs give (0.931-1.954). | `compare.py ab/e6 base new wiki` against docs/perf/query-floor.md e6 table (`e6.doc.txt` vs `e6.compare.txt`) | Correct the bound | numbers are the jobs' | "" |
| N4 | no | gap | this branch | Fix 2's mutant Xapiand:1ccf882fa reverts the window and the sorter drop together, so the sorter drop (Xapiand:444ba0a3d) has no fails-without of its own; test_query_floor_count has a sorted-count check (`run(handler, sorted_search, ...)`) that may already kill it alone. Correctness-lens territory. | git show 1ccf882fa (both hunks in one commit) | Optional: a mutant reverting only `query_field.count ? nullptr : sorter.get()` | a test per fixed site | "" |

## Not run

- The gate 261217-101231-cb65fe (build-test at Xapiand:d74f662ca, same code as the head) was still running; not
  waited on, per the lead.
- GitHub CI at Xapiand:8c7a39c1a (run 50123191338) was in progress. The previous run at Xapiand:e935f11ad failed one
  job, Unit tests under TSan, on test_node after 124.75 s (watchdog), which I did not root-cause; CI on several other
  quest branches failed the same day. The tool's landing check reads the new run.
- No builds, timing or new probe jobs (the lead's scope); the p99 tail of N2 would need a profile or more rounds,
  which belong to query-floor-wiki A1.
