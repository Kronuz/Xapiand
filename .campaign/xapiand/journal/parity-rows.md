# parity-rows: journal

State: working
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

1. Build (build3: xapiand + xapiand_cluster_test_server), run `parity_rows.py names`, the cluster join test; commit code.
2. Update docs/release/v0.4.0-parity.md rows R4 R31 R35 R44 R52 R56 R64 R65 R68 and the counts.
3. Submit evidence once: A1 icase (+ fails-without mutant), A2 names (+ mutant), A3 each case, A5 artifact row.

## Blocked on

A4 (R18, the parser's `@`): the `@` acceptance is in the pinned library, not in this repository (Kronuz/url-parser, pin
`CMakeLists.txt:663`, `PathParser` state `HST`, `get_hst`, docs `API.md`/`ARCHITECTURE.md`, tests `test/test.cc` "host@type/id"); nothing in
`src/` reads it. There is no `src/url_parser.*` file. Options: (1) lead opens a url-parser change (delete HST, `get_hst`, the `@` states in
`find_byte3`, its tests and docs) and the pin bump lands here with a Xapiand test that `idx@node` is a plain path character (or an
`index_path::valid` byte refusal, which the lead decides); (2) vendor nothing and record R18 as removed by D196/D197 with the library note.
Recommend (1). I did not touch the library repository.

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| <A1> | <from `campaign brief`> |

## Result

<When the round's jobs pass: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Rulings I made

<Decisions inside the quest's scope, so the reviewer can check them.>
