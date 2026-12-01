# prospect-min-should-match: journal

State: waiting on jobs 261130-224503-a1d86c 261130-224456-a2603c 261130-224457-6d0c26 261130-224459-b76589 (review fixes F1, F2, F4; head prospect 885f786)
Quest: .campaign/xapiand/quests/prospect-min-should-match.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

Correctness review fixes (review: CHANGES), head prospect `885f786`:
- F1 (blocking): a threshold of 0 is none. `min_competitive()` is 0 until the collector fills or a
  floor seeds it; a full collector's tie rule leaves it at nextafter(k-th, -inf) in one segment, so
  "full" is not the condition: "above 0" is, as every doc-at-a-time path already tests. Class:
  bulk top-k comparisons of a bound against `c.min_competitive()` without `> 0`. Swept by grep:
  the counted window's probe check (search.hh ~1924, F1) and the term's reordered-group path
  (`collect_groups`: tail, group and block checks; a boost-0 term returned no hits there,
  pre-existing). All others already guard (`min > 0`, `min_ > 0`, or `while (min_ > 0 ...)`).
  Tests in `zero_scores()`: m = 1..4 with the two costliest clauses scaled to 0, bulk and doc at a
  time, counted and not, k above the match count; a boost-0 term in a reordered 20,000-document
  segment (groups > 1), k = 10 and all. Fails-without: 261130-224456-a2603c (mutant ref
  `mutant/msm-zero-window` 47c2ef8, the window check unguarded), 261130-224457-6d0c26
  (`mutant/msm-zero-groups` 07ae1ed, the group check unguarded). The block check has no reachable
  zero-only case (a group's blocks share the term's boost); the tail check is a sweep mutant.
- F2: `composite_windows()` runs check() (now with floor-seeded top-k, bulk and doc at a time,
  counted and not) on the probe's 30,000-document corpus: the probe's failing query (AND of w4 and
  w559 beside w1131, m = 2) and 12 random composite queries. Locally: window-global-from caught.
  Four mutants added to `min_should_match_mutants.py` (window-global-from, the window's 0
  threshold, the groups' 0 threshold and the tail's): 261130-224459-b76589.
- F4: docs say `need` 1 is the same scorer with the same results (its window path keeps its
  instructions).
- F3 (follow-up, not done here beyond F2's section): `windows()` (40,000 documents) still uses
  plain terms; composite children and floors over several windows now run on 30,000 documents in
  `composite_windows()`.
- Gate: build-test 261130-224503-a1d86c at 885f786.

Earlier rounds:

Round 1 plus the OR fill fix, head prospect `fd53fb2` (pushed). Jobs:
- 261130-104839-cf4a59 build-test at fd53fb2 (A1).
- 261130-102909-209fe0 --fails-without at `e72d9f4` (branch `mutant/msm-count-twice`: a window
  counts an essential clause twice) (A1).
- 261130-104842-17e98b --fails-without at `7de0efb` (branch `mutant/msm-or-fill-lagging`: head's
  test with b584978's search.hh, the OR's fill unmasked) (A1, the fix's test).
- 261130-104847-9639e5 mutant sweep, 21 mutants (A1).
- 261130-104853-8ae39b A2 smoke (light), then 261130-104919-ab2972 strict A2 (base c99e6be vs head).
Cancelled as superseded (at b584978): 261130-102907-59f160, 261130-102919-7b146b,
261130-104018-fbb0ac, 261130-102912-1ff428.

## Next

1. When the jobs above pass: ready for review again (correctness recheck of F1, F2).

## Findings for the lead

- Fixed here at the lead's ruling (Messages below): the OR's fill marked lagging lazy clauses'
  matches below doc(). Class: fill paths that write matches of clauses positioned behind doc().
  Transitions checked: the OR's fill (lazy MaxScore prefix lagging after a threshold) and the
  need > 1 fill (tail or prefix lagging); both mask through `from_mask`. Tests: the lagging-fill
  check in min_should_match_test, now at every m including 1; mutants "fill: marks matches before
  doc()" and "fill: the OR marks lagging clauses' matches before doc()".

## Blocked on

Nothing. Closed: the OR at m = 1 is shown free on the queries set by job 261130-213948-3028b8 (exclusive,
base c99e6be vs head dc6eb1d, 16 rounds, 200,000 documents, head-vs-head A/A beside): TOP_10 0.977 vs A/A
0.984, TOP_1000 1.004 vs 0.999, COUNT 0.996 vs 0.979, 0 mismatches. The terms set (21 queries) is
unresolved, not a regression or a win: rounds swing 0.53-1.71 (COUNT) in the A/B and 0.50-1.85 in the
A/A, round medians 1.01 and 1.00; the A/A's own pooled ratios (0.921, 0.955) exclude 1. This replaces the
loaded-host 261130-104919-ab2972 numbers for the OR (cancelled predecessor 261130-133028-22ae49).

## Messages

- msg-407 (mine, to the lead): search.hh and CMakeLists.txt needed; approved.
- msg-1 (lead): approved file set; generalize the OR's MaxScore path with m, m = 1 unchanged, no
  second OR. Doing exactly that: one `disjunction_scorer` with a `need` argument (default 1); the
  m = 1 code paths keep their instructions (the window path is a template on whether m > 1).
- Lead, on the fill finding (no id given): fix the OR's fill below doc() here. Done in prospect `fd53fb2`: a masked own
  buffer only when a lazy clause may lag (otherwise the caller's bits as before); CHANGELOG
  records it as a fix; its fails-without is 261130-104842-17e98b; the strict A/B covers m = 1 speed.

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | build-test 261130-104839-cf4a59 at fd53fb2 (60 of 60 ctest tests passed); fails-without 261130-102909-209fe0 (mutant: a window counts an essential clause twice; min_should_match_test exit 1, 16 failures) and 261130-104842-17e98b (the OR's fill unmasked under the lagging-fill check; exit 1, 2 failures); mutant sweep 261130-104847-9639e5 (21 of 21 caught) |
| A2 | strict 261130-104919-ab2972 (smoke 261130-104853-8ae39b at 20,000 documents, one round, passed with 0 mismatches): 0 mismatches against the exhaustive top 10 and top 1000 in every row; reads below the OR's at every m >= 2 (0.934x at n = 4, m = 2 down to 0.014x); OR at m = 1 head/base within the A/A (261130-213948-3028b8: queries TOP_10 0.977 vs A/A 0.984, TOP_1000 1.004 vs 0.999, COUNT 0.996 vs 0.979; terms unresolved) |
| A3 | `docs/mechanisms/query-operators.md`: "Minimum should match"; `CHANGELOG.md`: "min_should_match" (A/B and A/A of 261130-213948-3028b8 at prospect fdd3ecd) |

Jobs examined, none failed: 261130-213948-3028b8, 261130-104839-cf4a59, 261130-102909-209fe0, 261130-104842-17e98b,
261130-104847-9639e5, 261130-104853-8ae39b, 261130-104919-ab2972. Messages: msg-407 and msg-1 are
answered under Messages.

## Result

Minimum-match disjunction in prospect (`disjunction_scorer(children, need)`, `min_should_match`), plus
the OR's fill mask fix. Documented in docs/mechanisms/query-operators.md ("Measured" has the tables).
At 200,000 documents, minimum match against the OR, 0 mismatches against the exhaustive top-k in all rows:
- n = 32, m = 9: 0.36-0.43x the OR's reads, 0.30-0.39x its time.
- m = n behaves as AND: at n = 32, 0.014-0.017x reads, 0.07-0.08x time.
- Losses: m = 2 at k = 10 is no cheaper at small n: n = 8, 1.062x the OR's time (reads 0.969x; the lazy
  set at m = 2 is one clause, so seven are scanned whole), n = 4 0.996x; n = 16 0.956x, n = 32 0.843x.
- The OR at m = 1, base vs head (exclusive, 16 rounds, A/A beside; 261130-213948-3028b8): queries TOP_10
  0.977 (A/A 0.984), TOP_1000 1.004 (0.999), COUNT 0.996 (0.979): within the A/A. Terms (21 queries)
  unresolved: rounds swing 0.53-1.71 in the A/B and the A/A.

## Rulings I made

- F1's condition is `min_competitive() > 0`, not "the collector is full": the accessor's contract
  is "0: nothing yet", a floor makes it positive before the collector fills, and a full one may hold
  it at or just below 0, where skipping zero scores is never required for correctness.
- The term's `collect_groups` fix (pre-existing on main, same comparison class) is fixed here, in
  the file set, with a CHANGELOG "Fix:" line and its own fails-without.

- API: `disjunction_scorer(children, need = 1)` (one OR, no second operator) and the builder
  `min_should_match(children, need)` in operators.hh. Null children count toward n (a segment
  lacking subqueries matches nothing when fewer than need remain); need 0 or 1 is the OR; need =
  present children builds `conjunction_scorer` (same documents, same scores in the same order).
  Percentages and negative counts are resolved by the caller (Xapiand's DSL), not prospect.
- Lazy set by count: the need - 1 costliest clauses (by cost()), probed per candidate. MaxScore's
  bound prefix replaces it when its cost is larger (doc at a time: once; windows: per window).
- `seed` is 0 and `exact_count` is nullopt when need > 1 (a clause's seed or count says nothing
  about documents that need others).
- `fill` with need > 1 uses bit-plane counters; it masks matches below doc() (the contract's
  [doc(), end)), which the OR's fill does not need.
- The window path is a template on need > 1 (`collect_window<Counted>`), so the OR's
  instantiation keeps its instructions apart from one unused pointer load.
- The OR's m = 1 cost is judged against the A/A, not against 1: the A/A's intervals exclude 1 too (0.979-0.988
  on TOP_10 queries), so an interval excluding 1 alone shows nothing.
- Postings read are counted by a wrapper (`test/min_should_match_reads.hh`) that counts each
  clause's own window bits, so the OR is not undercounted by shared bits.
