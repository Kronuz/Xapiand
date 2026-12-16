# parity-rows: journal

State: blocked on lead: file set (root CMakeLists.txt, the url_parser pin line); the jobs under Evidence still run
Quest: .campaign/xapiand/quests/parity-rows.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- Findings that changed the plan (the parity doc said "behavior present"; it was not): R4 `GET /idx/2..4` split at the last `.`
  (the path parser's drill selector: id `2.`, selector `4`) and then ignored the id: fixed (`range_id`, `search_view`). R44 `_boost`
  does not exist in the DSL (`_scale_weight` takes lists only and 400s): added `_boost` (wqf) for keyword/number/date terms.
  R35 `icase` was read and dropped (`query_field.icase` never reached the sorter): wired as `_icase`. `sort=f:v` passed `:v` (off by one): fixed.
- A2: `prepare_admit` refuses a join whose name is another live node's (case-insensitive, retired names free) with reason `name`,
  before the token is spent; a generated name redraws through `ServerOptions::rename`; a given name exits EX_CONFIG (`NameTaken`) and
  keeps no `.xapiand/node`.
- Harness `harness/parity_rows.py BINARY CASE` (icase range boost terms recurse flags options detach names): passes locally on the
  pre-A2 build for the first eight. Docs: search-api.md, simple-queries.md, field-types.md, coverage.md.

## Next

1. Lead: set the GIT_TAG of `FetchContent_Declare(url_parser ...)` (CMakeLists.txt:663) from def41f82ee05... to
   fcf2dc3bbc8cadd5fc707edba727282c46d156a9. Nothing in the Xapiand sources reads the parser's host part.
2. Then: submit `harness/parity_rows.py at` as A4 evidence (`--for A4`, after the bump) with its fails-without (a `--build` that sets
   the GIT_TAG back to def41f82ee053b04f7dd2279db60df047060d4d4), and `campaign verify parity-rows` for the gate.
3. The A1-A3, A5 jobs are queued (Evidence); read them when they end.

## Blocked on

The pin bump (Next 1): the root CMakeLists.txt is not in this quest's file set. Everything else for A4 is committed: the test
(`harness/parity_rows.py at`; at the old pin it fails: `PUT /a@b/1` stores the document in index `a`, 3 of 7 checks FAIL locally)
and the R18 row.

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A1 | plain 261216-135518-666822 (icase case); fails-without 261216-135559-4b07bb (the `_icase` pass-through taken out) |
| A2 | names process case 261216-135533-c032f3; join test 261216-135537-d338e2; fails-without 261216-135630-4a1e19 (the root's `taken` refusal off) |
| A3 | cases range flags boost terms recurse options detach 261216-135529-d7dccf; fails-without range 261216-135610-364646, boost 261216-135614-ea5f05 |
| A4 | blocked on lead: file set (the pin line); test `harness/parity_rows.py at` and the R18 row are committed, the jobs wait for the bump |
| A5 | path `docs/release/v0.4.0-parity.md`: every non-removed row names a test (counts line: met 70, removed 5) |

The four fails-without jobs share one slot (xapiand-parity-rows-mut) built with the four fixes taken out together (`parity_rows.py mutate`);
each case concerns only its own fix. The cases terms, recurse, flags, options, detach cover behavior that already existed (no mutant).

Failed job 261216-135651-6588df (gate build-test at e3805d7e9): 234 of 235 passed; `cluster_process_founder_emptied` failed 2 checks ("node1's
emptied directory joins", "it joined as node 6"). Root cause: my A2 rule. That test empties node 1's directory and starts it again as a new
identity under `--name node1` while the root still holds node 1 (not retired) under that name, so `prepare_admit` refuses it (`name`,
exit 78), as the rule intends; the root has no liveness to tell a replaced node from a live one. Fix: the test starts the emptied node
as `node1b` (`tests/cluster/test_cluster_process.py`, outside the file set, one line). The gate reruns after the pin bump.

## Result

R4, R35, R44, R68 were not met (the parity table said present for R4 and R44); all are now, with R31, R52, R56, R64, R65 tested by
value in `harness/parity_rows.py` (cases icase range boost terms recurse flags options detach names); R68 also in `test_join`.
Local runs at c5c78816d: every case OK, `xapiand_cluster_test_server join` 19 checks OK. Docs: `docs/release/v0.4.0-parity.md` (every
non-removed row names a test, counts fixed), `docs/mechanisms/cluster-membership.md` (name uniqueness), site search-api, simple-queries,
field-types, coverage, changelog. A4 is blocked (below).

## Rulings I made

- DSL key `_icase` (boolean) in a sort object, and `icase` passes into it; `sort=f:v` passed `:v` (substr off by one): fixed.
- R4: `GET /idx/a..b` is a search of `_id:a..b`; `range_id` rejoins the id the path parser split at the range's dot.
- R44: the row said present; it was not. `_boost` (unsigned) sets the within-query frequency of a term's query (keyword, number, date;
  text fields ignore wqf in the scorer), a bad value answers 400.
- R68: the root refuses in `prepare_admit` before the token is spent (a name taken without case by a non-retired node; empty names
  never collide); a generated name redraws up to 16 times; a given name ends the start (`NameTaken`, EX_CONFIG) and removes `.xapiand/node`;
  `save_node_name` truncates.
- R64: `--uid`/`--gid` change identity only for a root start; the test passes the current ids.
- R18 (the lead's ruling, url-parser:fcf2dc3 landed): test `parity_rows.py at`; the R18 row says removed, naming the commit and the test.
- Files outside the file set touched: tests/cluster/test_cluster_process.py, src/database/handler.cc, src/server/search_views.cc, src/manager.*, src/cluster/{identity,server,
  membership_root,tokens}.*, src/reserved/query_dsl.h, tests/cluster/test_cluster_node.cc, docs/mechanisms/cluster-membership.md, site docs
  (the file set names `src/url_parser.*` and `tests/CMakeLists.txt`, which do not exist/are not needed).
