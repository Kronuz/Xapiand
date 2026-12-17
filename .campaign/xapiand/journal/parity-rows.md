# parity-rows: journal

State: waiting on jobs 261216-233854-e971d8 261216-233900-9842db 261216-233906-958620 261216-233913-f13f49 261216-233919-337fb6 261216-233926-239ed5 261216-233932-6361f9 261216-233939-27d340 (mutants at c12d57cf5), 261216-233952-5c51de 261216-233952-6560bb 261216-234007-84dda3 261216-234007-da0146 (reruns). Mutants are recreated by the same `--build` mutate step on the head; no code changed. The first-round mutants (135559, 4a1e19, 364646, ea5f05) ran the same cases on a smaller mutant set and are superseded by these.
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

1. Read the jobs listed in State when they end (the mutant builds are full builds: the `-mut` and `-mut2` slots may exceed the build bound; rerun the job if a build timed out). Then `campaign verify parity-rows` at the head.
2. The lead triages N4, N6, N7 and N5 (below).

## Blocked on

Nothing. A4's pin bump is done (msg-1: CMakeLists.txt joined the file set).

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A1 | plain icase 261216-224606-dea8c0, sort value 261216-224607-9edee6; fails-without: pass-through 261216-233854-e971d8, sort value 261216-233900-9842db, body `_icase` 261216-233932-6361f9 (own build, slot -mut2) |
| A2 | names process case 261216-224608-6bdf89; join test 261216-224609-afcaa7; name_recovery 261216-233952-5c51de; fails-without names 261216-233919-337fb6, name_recovery without the retired-name exemption 261216-233926-239ed5 |
| A3 | cases range flags boost terms recurse options detach 261216-224607-851b6b; fails-without range 261216-233906-958620, boost 261216-233913-f13f49 |
| A4 | `harness/parity_rows.py at` 261216-233952-6560bb (pin url-parser:fcf2dc3); fails-without at the old pin 261216-233939-27d340; R18 row in `docs/release/v0.4.0-parity.md` |
| A5 | path `docs/release/v0.4.0-parity.md`: every non-removed row names a test (counts line: met 70, removed 5) |

The four fails-without jobs share one slot (xapiand-parity-rows-mut) built with the four fixes taken out together (`parity_rows.py mutate`);
each case concerns only its own fix. The cases terms, recurse, flags, options, detach cover behavior that already existed (no mutant).

Failed job 261216-135651-6588df (gate build-test at e3805d7e9): 234 of 235 passed; `cluster_process_founder_emptied` failed 2 checks ("node1's
emptied directory joins", "it joined as node 6"). Root cause: my A2 rule. That test empties node 1's directory and starts it again as a new
identity under `--name node1` while the root still holds node 1 (not retired) under that name, so `prepare_admit` refuses it (`name`,
exit 78), as the rule intends; the root has no liveness to tell a replaced node from a live one. Fix: the test starts the emptied node
as `node1b` (`tests/cluster/test_cluster_process.py`, outside the file set, one line). The gate reruns after the pin bump.

msg-1 (lead): answered: CMakeLists.txt pin set to url-parser fcf2dc3bbc8cadd5fc707edba727282c46d156a9 (bc811309b); the `at` test and
the R18 row are in; the failed gate job is root-caused above (a node's name stays taken until its node is retired).

The first A4 jobs (150344, 150352, gate 150401) were cancelled by the tool: the `at` test listed documents with `GET /a@b/` (it answers the
index's settings, not a listing); it now uses SEARCH (passes locally against url-parser:fcf2dc3, build with the pin override).

## Review round 1 (correctness, CHANGES at 1c5f251d6)

- F1 fixed (d440bd8a8): the refusal says `...: start with another --name, or free it with \`xapiand node remove ID\` if that node is gone`
  (`src/cluster/identity.cc`); site `options.md` (`--name` and `node remove`), changelog, `docs/mechanisms/cluster-membership.md` and the
  R68 row name it. New process case `name_recovery` (`tests/cluster/test_cluster_process.py`, registered in `tests/cluster/CMakeLists.txt`):
  a wiped member, then the wiped founder, refused exit 78 naming `xapiand node remove`; `node remove` frees the name; both join again under it
  (passes locally). Fails-without: mutant `recovery` (`harness/parity_rows.py mutate recovery`, the retired exemption at
  `membership_root.cc:179` becomes `true &&`) must fail "after node remove ... joins under its own name". The probe's two parts are the case;
  `founder_emptied` keeps `node1b` (the case's point is a founder joining as node 6; the founder's old name is the new case's second part).
- N1 fixed: R17 names `test_path_command_and_at`.
- N3 fixed: case `sortvalue` (`:smith` and `smith` under levenshtein: the bug ranks `colon` first), mutant `sortvalue`, changelog Fixed line.
- N2 fixed: mutant `icasebody` (the body's `_icase` read), own build in slot -mut2 so the pass-through mutant does not mask it.
- N5 left to the lead: the path parser reads `3..5.v` as id `3.` and selector `5.v` (the first dot after the range's), so `range_id` joins it
  to `3..5.v` and a selector after a range is ambiguous with the range's tail (a try gave 400 `_id` expects an integer, got `5.v`). A fix is the
  parser's grammar (url-parser), not this quest's set. No code changed for it.
- N4, N6, N7 left to the lead (as asked).
- Files outside the set touched: tests/cluster/test_cluster_process.py, tests/cluster/CMakeLists.txt (the new case's registration).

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
