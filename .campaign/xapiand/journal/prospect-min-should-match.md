# prospect-min-should-match: journal

State: waiting on jobs 261130-102909-209fe0 261130-104839-cf4a59 261130-104842-17e98b 261130-104847-9639e5 261130-104853-8ae39b 261130-104919-ab2972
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

1. Read the strict A2 job 261130-104919-ab2972; write the magnitude into
   docs/mechanisms/query-operators.md and the Result; paste `campaign brief`'s Evidence table.

## Findings for the lead

- Fixed here at the lead's ruling (Messages below): the OR's fill marked lagging lazy clauses'
  matches below doc(). Class: fill paths that write matches of clauses positioned behind doc().
  Transitions checked: the OR's fill (lazy MaxScore prefix lagging after a threshold) and the
  need > 1 fill (tail or prefix lagging); both mask through `from_mask`. Tests: the lagging-fill
  check in min_should_match_test, now at every m including 1; mutants "fill: marks matches before
  doc()" and "fill: the OR marks lagging clauses' matches before doc()".

## Blocked on

Nothing.

## Messages

- msg-407 (mine, to the lead): search.hh and CMakeLists.txt needed; approved.
- msg-1 (lead): approved file set; generalize the OR's MaxScore path with m, m = 1 unchanged, no
  second OR. Doing exactly that: one `disjunction_scorer` with a `need` argument (default 1); the
  m = 1 code paths keep their instructions (the window path is a template on whether m > 1).
- Lead, on the fill finding (no id given): fix the OR's fill below doc() here. Done in prospect `fd53fb2`: a masked own
  buffer only when a lazy clause may lag (otherwise the caller's bits as before); CHANGELOG
  records it as a fix; its fails-without is 261130-104842-17e98b; the strict A/B covers m = 1 speed.

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what), name every job you examined, failures included (`campaign brief` lists failed
jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| <A1> | <from `campaign brief`> |

## Result

<When ready for review: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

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
