# prospect-min-should-match: journal

State: waiting on jobs 261130-102907-59f160 261130-102909-209fe0 261130-102912-1ff428 261130-102919-7b146b 261130-104018-fbb0ac
Quest: .campaign/xapiand/quests/prospect-min-should-match.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

Round 1 code done at prospect `b584978` (implementation `7f6e1d7`). Jobs: build-test
261130-102907-59f160 (A1), mutant `e72d9f4` on branch `mutant/msm-count-twice` with
--fails-without 261130-102909-209fe0 (A1), mutant sweep 261130-102912-1ff428 (A1), A2 smoke
261130-102919-7b146b (light, base c99e6be vs head).

## Next

1. Read the strict A2 job 261130-104018-fbb0ac (after the smoke; `bench/quick/min_should_match_ab.sh`,
   200,000 documents, `--ref base=c99e6be`); write the magnitude into docs/mechanisms/query-operators.md
   and the Result; paste `campaign brief`'s Evidence table.

## Findings for the lead

- Pre-existing in the OR (m = 1, not changed here): after a threshold makes MaxScore clauses lazy
  and they lag behind doc(), `disjunction_scorer::fill` marks their matches below doc() (the
  contract says [doc(), end)). Probe: the lagging fill check in min_should_match_test with m = 1
  enabled fails at n=2 (local, prospect b584978). The need > 1 fill masks them. No caller fills
  after a threshold today that I found; left for the lead since m = 1 must stay unchanged.

## Blocked on

Nothing.

## Messages

- msg-407 (mine, to the lead): search.hh and CMakeLists.txt needed; approved.
- msg-1 (lead): approved file set; generalize the OR's MaxScore path with m, m = 1 unchanged, no
  second OR. Doing exactly that: one `disjunction_scorer` with a `need` argument (default 1); the
  m = 1 code paths keep their instructions (the window path is a template on whether m > 1).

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
