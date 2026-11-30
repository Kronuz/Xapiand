# prospect-min-should-match: journal

State: waiting on jobs 261130-133028-22ae49 (exclusive rerun of the OR's m = 1 A/B, base c99e6be vs head dc6eb1d, 16 rounds x 5 runs, plus a head-vs-head A/A; 200,000 documents)
Quest: .campaign/xapiand/quests/prospect-min-should-match.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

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

1. Read 261130-133028-22ae49 ("== base vs head" and "== head vs head (A/A)" in its log). If TOP_10 or
   TOP_1000 still show head slower with intervals excluding 1: next round finds which change costs it
   (the fill fix's lag check or the collect_window template); do not speculate in the docs. Else replace
   the OR table and its paragraph in docs/mechanisms/query-operators.md with these numbers and set
   ready for review.

## Findings for the lead

- Fixed here at the lead's ruling (Messages below): the OR's fill marked lagging lazy clauses'
  matches below doc(). Class: fill paths that write matches of clauses positioned behind doc().
  Transitions checked: the OR's fill (lazy MaxScore prefix lagging after a threshold) and the
  need > 1 fill (tail or prefix lagging); both mask through `from_mask`. Tests: the lagging-fill
  check in min_should_match_test, now at every m including 1; mutants "fill: marks matches before
  doc()" and "fill: the OR marks lagging clauses' matches before doc()".

## Blocked on

The plain OR at m = 1 is not shown to cost nothing (the quest's "the fill fix must cost nothing
measurable"). Job 261130-104919-ab2972, base c99e6be vs head fd53fb2, 200,000 documents, queries set:
TOP_10 1.050 (1.027-1.072), TOP_1000 1.043 (1.026-1.062), COUNT 0.988 (0.966-1.011); terms set:
TOP_10 1.006 (0.975-1.045), TOP_1000 0.964 (0.943-0.987), COUNT 1.052 (1.003-1.108). Rounds swing
0.97-1.08, and the strict job ran beside 9 light holds, so noise is likely but the interval covers
queries, not rounds. Options: (1) rerun it under `quiet exclusive` (recommended, one job, minutes);
(2) accept about 5% worst case; (3) diff the m = 1 instructions (disassembly of the OR's TOP_10 path,
base vs head) to find the cost. Docs record the numbers as measured.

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
| A2 | strict 261130-104919-ab2972 (smoke 261130-104853-8ae39b at 20,000 documents, one round, passed with 0 mismatches): 0 mismatches against the exhaustive top 10 and top 1000 in every row; reads below the OR's at every m >= 2 (0.934x at n = 4, m = 2 down to 0.014x); OR at m = 1 head/base 1.05 (1.027-1.072) on queries TOP_10, see Blocked on |
| A3 | [artifact] docs/mechanisms/query-operators.md ("Minimum should match" and "Measured"), CHANGELOG.md (names `disjunction_scorer(children, need)` and `min_should_match`) |

Jobs examined, none failed: 261130-104839-cf4a59, 261130-102909-209fe0, 261130-104842-17e98b,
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
- The OR at m = 1, base vs head: queries TOP_10 1.050 (1.027-1.072), TOP_1000 1.043 (1.026-1.062),
  COUNT 0.988; terms 1.006, 0.964, 1.052. Not shown free; open (Blocked on).

## Rulings I made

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
- Postings read are counted by a wrapper (`test/min_should_match_reads.hh`) that counts each
  clause's own window bits, so the OR is not undercounted by shared bits.
