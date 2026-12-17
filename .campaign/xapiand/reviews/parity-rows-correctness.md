# parity-rows review: correctness

Commit: 1c5f251d6
Verdict: CHANGES
Date: 2026-12-16

APPROVE: lands as is, at this commit's code, with no blocking finding. CHANGES: lands once each
blocking finding's fix and its test pass the suite at the fixed commit; with only nits, an APPROVE.
REJECT: the approach is wrong; the quest is re-planned. APPROVE pending J1 J2: an APPROVE once the
named jobs pass (a fails-without job by failing); the tool settles it, CHANGES naming a job that does
not pass, and reads it pending until then. A job still running is never a gap, nor a CHANGES. A
re-check after an APPROVE covers the diff since that APPROVE's commit; a new class outside the diff is
a new quest or a hunt row, not a CHANGES.

## Evidence I relied on

- Gate 261216-160954-32fccf (build-test, 235/235 at 1c5f251d6, asserts on).
- A1: 261216-135518-666822; fails-without 261216-135559-4b07bb fails on exactly "with icase SMITH and smith tie
  ahead of smyth (['exact', 'typo', 'upper'])", the check the mutated line (`handler.cc` icase pass-through) feeds.
- A2: c032f3 and join 836330; fails-without 4a1e19 fails 8 checks starting at "a join named as the founder's
  exits nonzero (None)", the refusal the mutated `if (taken)` makes.
- A3: d7dccf; fails-without range 364646 fails the four range checks (400/404 instead of the ids), boost ea5f05
  fails "`_boost: 4` raises the term's weight" with equal weights 0.405/0.405.
- A4: ff2afd; fails-without 686d3d at the old url-parser pin fails "the index `a` holds nothing (200)" and
  "a document of `a` is not in `a@b`".
- The four mutants were built together into one binary (journal); each case fails only on its own fix's checks
  above, so the shared build does not mask attribution.
- Not mine to settle, listed for the lead: `campaign status parity-rows` reports A1-A4's jobs as run at older code
  and the fails-without results invalidated by the later `harness/parity_rows.py` change; landing needs its
  `campaign job rerun` line and fresh mutants. The code they test is unchanged since c5c78816d except the harness.

## What I checked myself

Probe job 261216-165729-80b619 (passed), script
`.scratch/xapiand/review-parity-rows-correctness/probe_name_recovery.py` in the home checkout, built at
1c5f251d6 in the quest slot. Three nodes; node3 killed, its directory wiped, started again as `--name node3`:
refused, exit 78, `cluster: refused: name (the node name node3 is another node's in cluster ...: start with
another --name)`; `xapiand node remove 3` retires it; the wiped directory then joins as `node3` (node 4). Same for
the founder (the founder_emptied case): node 1 killed and wiped, refused as `node1`, `node remove 1` at node2
retires it, and it joins as `node1` (node 5).

1. Q1, recovery path: one exists in this release and works for a member and for the founder (probe above):
   `xapiand node remove ID` retires the old record and frees the name. It is not discoverable and not tested:
   the refusal says only "start with another --name" (`src/cluster/identity.cc:511`), no doc names the step
   (`site/src/content/docs/options.md:217` says only "sets the node name"; `docs/mechanisms/cluster-membership.md`
   says "a retired node's name is free" without the command), and no suite test exercises the retired exemption
   (`src/cluster/membership_root.cc:179`): `test_names`' docstring says "a freed name is free" but has no such
   check, `test_join` has none, and `test_removed`/`test_leave` never rejoin under the removed name. F1.
2. Q2, generated names: the root's writer prepares `prepare_admit` against the view plus its pending commands
   (`membership_root.cc:663`) and the admit writes the directory key at its read version, so two concurrent joins
   with one name serialize: the second sees the first's record and is refused `name`, which a generated name
   redraws (`identity.cc:453-457`, 16 draws) and a given name ends with exit 78. Correct by construction; the
   redraw through the manager's `rename` (`src/manager.cc:1162-1171`) is never run by a process test (N4).
3. Q3: the A1/A3 tests check ids, orders and weights (range: sorted ids; boost: weights compared; icase: id
   order; terms: ttf/positions/weights; recurse: ids per field), counts only in "a range pages like any search".
   Each fails-without fails on the check its mutation feeds (above). The body `_icase` path and the `sort=f:v`
   off-by-one have no mutant (N2, N3).
4. Q4, `@`: url-parser fcf2dc3 (on url-parser main) deletes `HST`, `get_hst` and the `@` branch from
   `PathParser::next`, with its own tests (`test_path_command_and_at`: `a@b/c`, leading, trailing, doubled, past
   the 64-byte fast path). Xapiand's `src/` holds no other `@` parsing (only a census label,
   `src/engine/census.cc:373`); schema `_foreign` and routing take the path string as is. Docs match except the
   R17 row, which names the renamed test (N1).
5. Q5, behavior not named by a row: the `sort=f:v` value no longer carries the `:` (`handler.cc:1424`), a fix to
   R34's similarity sort without a changelog line (N3); `GET /idx/a..b.sel` now drops `sel` (N5);
   `save_node_name` truncates (`manager.cc:625`), a latent bug fixed; `_boost: 0` is accepted (N6). The R68
   refusal itself is the visible change from v0.4.0 (a wiped node no longer silently retakes its name), which
   F1 makes recoverable on purpose.

## Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| F1 | yes | gap | this branch | v0.4.0 let a wiped node rejoin under its own name; here the only way is `xapiand node remove ID` first. That path works (probe) but nothing in the suite tests the retired exemption that makes it work (a mutant of `n.state != sp::node_state::retired &&` survives every listed test), and neither the refusal nor any doc names it. | probe 261216-165729-80b619; `src/cluster/membership_root.cc:179`; `src/cluster/identity.cc:511`; `harness/parity_rows.py:454` (docstring claims "a freed name is free", no check) | (1) The refusal text adds the step, e.g. `...: start with another --name, or free it with xapiand node remove ID if that node is gone`; one doc line in `site/.../options.md` beside `--name` and in `cluster-membership.md`. (2) A suite case (adopt the probe into `test_names`, or a `node remove` + rejoin in `test_founder_emptied` restoring `node1`) with a fails-without that mutates the retired exemption to `true &&`. | R68 name uniqueness: a name is free once its holder is retired | |
| N1 | no | nit | this branch | The R17 row still names `url_parser:test/test.cc::test_path_command_and_host`, renamed `test_path_command_and_at` at url-parser fcf2dc3 (A5: every row names a test that exists). | `docs/release/v0.4.0-parity.md:55` | Rename it in the row. | parity table names live tests | |
| N2 | no | gap | this branch | The body's `_icase` (the new `RESERVED_QUERYDSL_ICASE` case in `get_sorter`) has no fails-without; the icase mutant takes out only the query-parameter pass-through. | `src/query_dsl.cc:1471-1476`; `harness/parity_rows.py:533-538` (MUTANTS) | Optional second mutant removing the `_icase` case; the body check should answer 400 or ignore case without it. | icase reaches the sorter | |
| N3 | no | gap | this branch | `sort=field:value` passed `:value` (off by one); fixed, but no test fails without it (levenshtein from `:smith` keeps the icase test's order) and the changelog does not mention it. | `src/database/handler.cc:1424` | A `sort=` case whose order differs with a leading `:` (e.g. jaro on short values), and a changelog line. | sort value parsing | |
| N4 | no | gap | this branch | The generated-name redraw is proven only with a stub `rename` in `test_join`; the manager's lambda (new local Node, `save_node_name`) never runs in a process test, and no test forces two concurrent joins of one name (correct by `membership_root.cc:663` plus the directory version write). | `src/manager.cc:1162-1171`; `tests/cluster/test_cluster_node.cc:1450-1454` | Optional: a test hook seeding the generator, or accept as is. | R68 generated names | |
| N5 | no | defect | this branch | `GET /idx/3..5.field` searches the range but drops the selector `field`: the selector is cleared whenever a range is found, also when the range did not absorb the slc. Master ignored the range entirely, so not a regression of a working path. | `src/server/search_views.cc:2609`, `:285-296` | Clear the selector only when `range_id` joined the slc into the id. | R4 range ids | |
| N6 | no | nit | this branch | `_boost: 0` is accepted (wqf 0); the docs say "a whole number (the default is 1)" without saying what 0 does. | `src/query_dsl.cc:228`; `site/.../simple-queries.md` | Refuse 0, or document it. | R44 boost | |
| N7 | no | defect | main | A member restarted with a `--name` other than its saved one runs as `~` (`manager.cc:1061-1062`, refused at :1093); name uniqueness is checked at join only, so a renamed restart is not a uniqueness path. Pre-existing; hunt candidate if renames matter. | `src/manager.cc:1059-1095` | Hunt row. | node name on restart | |

## Not run

- No concurrency test forcing two simultaneous joins of one name (argued from the writer's pending view; N4).
- The `_foreign` and cluster routing paths with an `@` index name were checked by source grep only, not run.
- CI at 1c5f251d6 was still running when I wrote this; sanitizers and Linux are CI's.
- Session note: I ran as a subagent of the lead, not a session of my own, so no `xapiand · reviewer parity-rows
  correctness` title applies.
