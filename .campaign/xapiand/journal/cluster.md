# cluster: journal

State: ready for review: round 86 at Xapiand:64b670715 (code Xapiand:4705e7458: N20 one root accessor `Impl::root()`, the closed node's root open until unbind; N21; root_close_in_flight's round budget); chain queued (Doing 86).
Quest: .campaign/xapiand/quests/cluster.md (the lead's; never edit it)

## Doing

2026-12-14 (86, contributor 86: sixth re-check, N20 blocker, N21; lead's ruling: one root accessor, option (a)).
- N20: whether the root can be read is decided in one place, `Server::Impl::root()`, under one hold of the swap:
  open (the open node), own (the closed node: its own root), or unknown. Its inputs are `cluster`, `closed` (the
  identity) and `readable` (new, atomic: set once the node started; cleared under the swap's exclusive hold by
  `unreadable()`: at quiesce for an open node, at unbind for the closed node, and by `open_port` before the swap).
  Without `keep` it try-locks (a request's path, maybe a loop); with `keep` it waits and keeps the hold (chores).
  Deleted: `serving()`'s own derivation (now `root()` open), `at_node`'s and `place_index`'s `cluster->running()`,
  the four reads' `closed.load()` first, and `Node::running()` (no caller left).
- Option (a): the closed node's root stays open until unbind. `Node::quiesce` closes the root only for an open node;
  `Node::unbind` closes a closed node's root first, before the transport drains. `Server::quiesce` clears an open
  node's readability under the hold, then quiesces the node outside it (the control socket is joined first, so no
  token create replaces `cluster`); `Server::unbind` clears the closed node's under the hold (waiting for a chore
  that reads it), then unbinds. In join() that is after the HTTP drain and Stop 3. manager.cc's quiesce comment,
  index-delete.md's states (intro and table) and shard-groups.md "The process stop" say the same.
- Caller table, each row's only source of the root's state is `root()`:
  | Caller | open | own (closed node, until unbind) | unknown |
  |---|---|---|---|
  | `serving()` (ask, up, route, route_stream, replace_attributes) | the node | null: served here | null |
  | `Server::record` / `read` | the node's read | closed | unknown |
  | `Server::shards` | the node's shards | closed | unknown |
  | `Server::tombstones` | the node's list | empty | nullopt |
  | `Records::at_node` (record_index, read_index, drop_index, index_paths) | the node's shard map | the own root's | fallback (nullopt / unknown / false) |
  | `Records::place_index` | places | places at the own root | unknown: "the cluster's node is stopping" once the stop began, else "starting or being replaced" (N21) |
  Not root state: `closed` (identity: the control routes, `Server::closed`, `cluster::open`), `running` (liveness:
  `port`, `root_asks`, `cache_drops`, the control routes' node pointer).
- Test `test_a_closed_cluster_drain_completes_at_its_own_root` (test_index_delete_node, the reviewer's probe): a
  closed cluster of one writes `late` and `keep`, quiesces; GET, :count, :search and the pattern `/k*/:count` answer
  200; PUT /keep/9, the create PUT /fresh/1 and DELETE /late/ each complete (required: option (a)), files and intents
  agree with each answer; the restart reads `late`'s record absent, GET /late/1 404, /keep/9 and /fresh/1 200, no
  intent. `test_the_leaves_end_at_the_server_stop` now checks both halves: after quiesce the reads answer closed,
  tombstones empty, index_paths answered; after unbind unknown, nullopt, unanswered; the reconcile still ends < 3 s.
  N21: the N13 case checks a placement after the open node's stop answers unknown "the cluster's node is stopping".
- Local (quiet light, build at Xapiand:4705e7458, full tree built): test_the_leaves_end_at_the_server_stop,
  test_a_delete_after_the_cluster_stop_touches_nothing (503s, "the cluster's node is stopping") and the new case
  pass: after the quiesce GET/count/search/pattern 200, PUT /keep/9 204, PUT /fresh/1 204, DELETE /late/ 204; after
  the restart GET /late/1 404 "No such database", :count total 0. async_check --strict --owed: 0 unclassified
  (allowlist rows for root(): `shared_lock<std::shared_mutex>` 3, `hold.(try_)lock()` 2; unique_lock swap stays 2).
- Mutants (local only): `mutant/xapiand/cluster-r86-bypass-root` (Xapiand:6c99d0690: at_node decides from the stop's
  request, not root(): N20's shape) and `mutant/xapiand/cluster-r86-n20-at-030fa919d` (Xapiand:0d726d1f3: the new
  test file at the reviewed head).
- Round 85's pending jobs: the build 261214-191341-6f91c7 timed out under load (30 min), so routing + async_check
  -191342-990d94, the R8 probe -191413-e6bf9a and the rest were skipped: they rerun at this head (build at 60 min, the
  lead's msg). Fails-without unknown-as-absent -191417-860d75 passed as required: FAIL of test_index_delete_node,
  cluster_shard_map_read and cluster_search_unanswered. Open-from-port -191424-7f4542 still queued (mutant slot).
  The superseded gate -191352-530c53 (030fa919d) still ran: my cancel was refused by the permission classifier.
- CI 49453413417 (round 85, Xapiand:a8de15007): ASan+UBSan, TSan, E2E green; red: Build + unit `cluster_process_root_close_in_flight`
  Timeout (three rounds, each 60 s with no "root install under way", past ctest's 180 s); TSan unit the same test and
  `cluster_process_removed` Timeout ("node4 joins" and "the root grows to five voters" failed); ASan unit's build "No
  space left on device" on the runner (also in 49424858519: the runner's disk, not the code). root_close_in_flight
  timed out the same way at round 83's CI 49410674271, before round 85's code, and passed at 49424858519: a test
  that cannot fit its rounds in its timeout on CI runners, not a round 85 regression. Locally it passes (23 s, 18 s).
  Fix Xapiand:64b670715 (test only): rounds start within 220 s of a 300 s timeout, and a round with no install
  under way prints who joined and node1's last cluster lines. `removed` under TSan: one CI miss, not reproduced; the
  chain's routing job and CI rerun it. If CI shows the no-flight diagnosis again, the root grows slowly on CI runners:
  root-cause from those lines.
- Superseded (code at a1bbde3e6, before 64b670715): the chain below; rerun at the new head.
- Round 86 chain at Xapiand:a1bbde3e6 (`campaign job rerun --minutes 60` of round 85's set, gates last), all 261214-:
  build 205121-bcc08f, routing + async_check (N19, departure_voters) 205122-68e2ea, reconcile/restore/mlt 205122-bc46d7,
  TSan route x3 205123-94717e, parity 205124-5afef4, crash loop 205124-b1daf1, fan-out 205125-c8857d, multishard
  205125-f5915c, schema record + test_index_delete_node (the N20 case) 205126-74075c, test_pool 205127-93f84d,
  root_close_in_flight x3 205127-45e3f4, N18 late write x3 205128-53c3fd (A15), R8 probe 205129-177207; gates cluster
  205129-4a3087, no-walk 205130-4e98bc. Fails-without (A2, slot mutant, after -191424-7f4542): bypass-root
  205139-ad1c79, n20-at-030fa919d 205147-509cdb; each counts only with "FAIL test_a_closed_cluster_drain_completes_at_its_own_root".
- Round 86 chain at Xapiand:a6a28c525 (the same set, `--minutes 60`, gates last), all 261214-: build 211538-415f72,
  routing + async_check (N19, departure_voters) 211538-68d4ce, reconcile/restore/mlt 211539-565ec6, TSan route x3
  211539-dc62b5, parity 211540-940d7b, crash loop 211541-75a211, fan-out 211541-1f197d, multishard 211542-b8cc9d,
  schema record + test_index_delete_node (the N20 case) 211542-5ab5d5, test_pool 211543-fa7c9d, root_close_in_flight
  x3 211543-b3a6d1, N18 late write x3 211544-252955 (A15), R8 probe 211545-a4ee84; gates cluster 211545-676593,
  no-walk 211546-824891. Fails-without as above (mutant commits, unchanged): 205139-ad1c79, 205147-509cdb.
- Next, precisely:
  1. Read the chain and both fails-without logs (the FAIL line of the N20 case); open-from-port -191424-7f4542 too.
  2. Read the R8 probe: each move line followed by "which commits", every copy exit 0.
  3. Read CI run 49469593939 (at Xapiand:46072e8dd, pushed; 49466399166 at 2c1ac8e7a is superseded by it): root_close_in_flight's
     no-flight lines if it misses again; N15's test (Doing 84 Next 2) is still open.

2026-12-14 (85, contributor 85: fifth re-check, N18 N16 N19 R8 blockers, N17).
- Lead's ruling: "closed" is an identity, never a liveness. `Server::Impl::closed` (atomic) is set at construction
  (node 1 with no `open` marker) and cleared only by the first token's `open_port`, under the swap's hold. It is read
  lock-free: a closed cluster of one answers closed before, during and after its stop. `Server::closed()` exposes it.
  `serving()` answers the open node (try-lock, running, not the closed node) or null; `running_node` is deleted.
- N18: `record`/`read`/`shards`/`tombstones` answer closed from the identity first; a quiesced closed node stays its own
  root, so a write admitted before the stop reads its schema from the shards' metadata again. Test: test_node's
  `test_a_write_waiting_for_its_turn_is_let_finish_while_the_budget_has_time` (failed 3/3 at Xapiand:b159c2c03 in
  261214-180900-aa898c: the fails-without); value checks after a closed node's stop in test_index_delete_node's
  `test_the_leaves_end_at_the_server_stop` (closed(), !open, record/read/shards closed, tombstones empty).
- N17: `cluster::open` is `!server.closed()` (was `port() != 0`, 0 once quiesced). Test: the N13 case
  `test_a_delete_after_the_cluster_stop_touches_nothing` now also checks `!closed()`, `cluster::open` and GET /late/1,
  /late/:count, /late/:search each 503 after the open node's stop (200 local before: the reviewer's probe_quiesced).
- N16: `ShardMapView::shards` answers `IndexShards{outcome, shards}`: present, absent (no record or a tombstone),
  unknown, closed. `ShardMap::shards` tells absent from unknown (read_of, the cache as before); Node/Server pass it on.
  Callers: the resolve (`recorded_shards`, manager.cc) answers unknown with 503 ("The root did not answer the shards
  of index X"), never local settings; `slots_of` makes an unknown (or closed) index one failed slot naming it ("the
  root did not answer the index's shards"), so `_shards.failed` names it and the statistics round fails it.
  Tests: `cluster_search_unanswered` (StaticShardMap::set_unknown: b unknown beside a: total a+1, successful a, failed
  names b, count equals a's alone; b alone: 1 total, 0 successful; statistics fails it); `cluster_shard_map_read`
  (ShardMap with no root and no leader: shards unknown; dropped: absent); the N17 HTTP case (the resolve's 503).
  Mutant `mutant/xapiand/cluster-r85-unknown-as-absent` (local only). docs/mechanisms/index-delete.md's "shards only
  routes" is corrected: the states table has a `shards` column.
- N19: `Server::unbind` takes no lock: it quiesces first (idempotent), and the swap's exclusive hold is quiesce's
  alone (after it the control socket is joined, so no token create replaces `cluster`). The allowlist is unchanged:
  `unique_lock hold((i.)?swap)` has 2 hits (open_port, quiesce). `async_check.sh --strict --owed` passes locally.
- Sweep (the same class: a control-socket route inferred "closed" from `!running`): `Impl::route` now answers 503
  "the cluster's node does not run" for an open cluster with no running node, and reads `closed` for the token
  create's grow, the token list and revoke, leave and remove. Before, after a failed `open_port` (marker written, no
  node) a token create took the grow path over a null node.
- R8 (departure_voters, 261214-155936-91e9da): root cause, the test pins the root leader it found at the start.
  Under load (ctest -j2 beside cluster_process_three, elections at 250-500 ms) a root election moves the leadership;
  the old leader then answers "the root did not commit it" for every record and leave, and "no node N" for the adds
  that never committed: the signature of every round from 2 on. The root does not stop committing; the test stops
  asking its leader. Fix (test only): the test follows the leader; a commit refused at it finds the leader again,
  which must commit a fresh fake (a root that commits nothing in 20 s fails), then reads the fakes still active there
  and leaves the extra ones; that round does not count; at most 5 moves. Probe under load: see Evidence below.
  Local, 8 concurrent copies at once (quiet light, build at Xapiand:cd5fa8989): 8 of 8 pass, 4 moves in 2 copies:
  "round 18: a leave refused at node 1; the root's leader is node 3, which commits" (the old test's exact failure:
  pinned at node 1 it never commits again); "round 15: ... node 1, again (a later term), which commits". The job
  probe reruns it x3 batches at the head.
- Round 85 chain at Xapiand:030fa919d (`campaign job rerun` of round 84's set, gates last), all 261214-: build
  191341-6f91c7, routing + async_check (departure_voters in it) 191342-990d94, index_delete_node (N13, N17, N18 value
  checks) + restore_stream + mlt 191343-91ddb7, TSan route 191344-1f703e, parity 191345-b4d9a9, crash loop
  191346-0b3a7a, fan-out (cluster_search_unanswered in it) 191347-d0c5ac, multishard 191348-2d2166, schema record
  191349-9236ea, test_pool 191350-93bd41, root_close_in_flight x3 191351-98f309; gates cluster 191352-530c53, no-walk
  191353-88d4d9. New: N18 late write x3 191411-354721 (A15); R8 probe 191413-e6bf9a (8 copies x3 batches, prints
  each leadership move). Fails-without (A3, slot mutant): unknown-as-absent 191417-860d75, open-from-port
  191424-7f4542 (after it). CI: run 49453413417 at Xapiand:a8de15007 (pushed; this journal commit is local: a
  push would cancel that run).
- Next, precisely:
  1. Read the chain; the fails-without jobs count only with a FAIL of the named cases in the log (unknown-as-absent:
     cluster_search_unanswered, cluster_shard_map_read and the N13/N17 case; open-from-port: the `cluster::open`
     check). Read the R8 probe: a move line followed by "which commits" and every copy exit 0.
  2. Read CI (run id below); the TSan unit row's test_node late write must pass.
  3. N15's test (Doing 84 Next 2) is still open.
- Caller table (every reader of the root's state, every running/serving check), on present / absent / unknown /
  closed; "liveness" marks a value no state is derived from:
  | Caller | present | absent | unknown | closed |
  |---|---|---|---|---|
  | `Impl::closed` (identity) | - | - | - | set at construction, cleared by `open_port` only |
  | `Impl::serving` | open node | open node | null (no open node: try-lock lost, not running) | null |
  | `Server::record` / `read` | the record | absent | unknown | closed |
  | `Server::shards` | shards | absent (a tombstone too) | unknown | closed |
  | `Server::tombstones` | list | list | nullopt | empty |
  | `Server::replace_attributes` | applied/conflict | conflict/unknown | unknown | unknown (no schema there) |
  | `Server::ask` / `up` | via node | via node | not_connected / true | not_connected / true |
  | `Server::route`/`route_stream` | routed | routed | served here: only requests resolved before the stop reach it (after it, the resolve's 503); a non-leader's group refuses | served here |
  | `Records::at_node` (record_index, read_index, drop_index, index_paths) | reads through whichever node runs, closed or open | | no node: unknown/nullopt/false (a stopped closed node's root group is closed: a real no-answer) | the local root |
  | `Records::place_index` | places | places | unknown (503) | places at the local root |
  | control `route` (tokens, leave, remove) | at the leader | | open with no node: 503 (was: taken as closed) | grow / empty list / no token / 409 / 404 |
  | `port`, `root_asks`, `cache_drops` | liveness (metrics, tests) | | 0 | 0 |
  | `cluster::open` -> `fan_out_server` | identity: fans out | | fans out: the resolve 503s first | no fan-out |
  | `make_node` on_members, `start_node` | `Node::closed()`: the node's option, identity | | | |
  | `index_delete::run` | tombstone | 404 | 503 before any step | own delete by path (also after the stop) |
  | `leave` / `gone` / `reconcile` | as Doing 84 | | 503 / false / retries until the stop | false / false / none |
  | `pass_gates` | tombstone check | none | a write 503, a read goes on | none |
  | `ClusterSchemas::read` / `replace` | schema / replace | unknown | unknown | metadata (also after the stop: N18) / unknown |
  | `move_schemas` (stamped) | moves | throws | throws | - (the closed node reads its own root) |
  | `resolve_index_endpoints_impl` (both reads) | the record's shards | local settings (a create places) | 503 | local settings |
  | `slots_of` (ServerMap) | slots | none | one failed slot naming the index | one failed slot (no fan-out runs there) |
  | `get_term_statistics` | sums | | a failed slot: 503 | local |
  | pool open / found / registration (`read_index`, `record_index`) | founds | refuses / `record` | 503 / FoundAnswer::unknown / retried | the local root |
  | wide_search, schemas_lru load/save, index_resolver_lru, handler batch creates, search_views | through the resolve | | 503 | local |
  | `join()` | quiesce, then unbind after Stop 3 | | | |

2026-12-14 (84, contributor 84: fourth re-check, N13 blocker, N15, N14).
- N13 (lead's ruling: fix the model). `Server::read` answered nullopt for three states (closed cluster of one, no
  running node, the swap lock held) and `run` took each for "own root". Now every root read through the server
  answers a `membership::RootRead` in one of four states: present, absent, unknown (no leader, no answer, a corrupt
  record, or no running node: starting, being replaced, stopped), closed (this node is its own root, a cluster of
  one with its port closed, named by `running_node`, never inferred). `ShardMap::stamped` answers a RootRead too
  (absent told from unknown; the cache answers present at root index 0); `RootRead::stamp()` replaces
  `Stamped::stamp()` and index_delete's `stamp_of`. `Server::replace_attributes` answers unknown, not nullopt; the
  unused `Server::drop_record` is deleted. Xapiand:1e5cdb702.
- The sweep, each caller on present / absent / unknown / closed:
  1. `index_delete::run` (coordinator or relayed): tombstone at the stamp, or a relayed leave / 404, nothing
     touched / 503 before any step (no gate, drop or intent; was the own-root drop: N13) / the own delete by path.
  2. `leave` (relayed DELETE, `met`, `reconcile`, the coordinator's own nudge): drops if named, acks / false /
     503 / false (a closed cluster holds no tombstone). Was: nullopt 503, safe.
  3. `index_delete::gone` (a write meeting a tombstone): true unless tombstoned / true / false (503 "being
     deleted") / false. Was: nullopt false, safe.
  4. `pass_gates` via `Server::record`: the tombstone check / no tombstone / a write 503 ("the write waits for
     it"), a read goes on (touches nothing) / no tombstone. Was: nullopt and unknown both "no tombstone", so a write
     could land in a tombstoned index while the root did not answer.
  5. `ClusterSchemas::read` via `record`: the record's schema / unknown / unknown / the shards' metadata. Was:
     nullopt read the metadata unless `served_` or grown (an inference: an open node that never served and then
     stopped read the metadata); `served_` is deleted.
  6. `replace_attributes` (run's commit, leave's ack, `ClusterSchemas::replace`): unknown refuses (503 / Replaced
     unknown), as `!answer` did.
  7. `move_schemas` via `stamped`: anything but present throws, as before.
  Unchanged, one meaning each: `tombstones` (closed: none; nullopt: unknown, reconcile retries). `shards` answers
  empty for absent, unknown and closed alike: it only routes [WRONG, N16: the resolve and the fan-out took its
  unknown for absent; corrected in Doing 85]; the pool's open of a shard reads
  `IndexRecords::read_index`, whose unknown refuses (503). `route`/`route_stream` nullopt = served here (also with
  no node): not a root read; a write served at a non-leader is refused by its group.
- Test `test_a_delete_after_the_cluster_stop_touches_nothing` (test_index_delete_node, the reviewer's probe as a
  test): child 1, open node, write 3 docs, `cluster_server->stop()`, DELETE answers 503, shard files stay, no intent;
  child 2 restarts on the data: GET /late/1 200 within 20 s, :count total 3, no intent. Locally passes (503 "The
  root did not answer the delete: nothing is deleted"). Fails without: mutant `mutant/xapiand/cluster-r84-unavailable-as-own`
  (Xapiand:082b876e6: no running node answers closed) and the test at the reviewed head
  `mutant/xapiand/cluster-r84-n13-at-eb0db8bbe` (Xapiand:8ed14ff5b, eb0db8bbe + the test file). Both local only.
  Value tests per transition: run unknown (this test), absent (N9's test), present (parity delete rows), closed
  (test_index_delete_node's cluster-of-one cases and test_a_delete_killed_at_each_step); stamped absent:
  `cluster_shard_map_attributes` checks `stamped("missing")` is absent.
- N15: `Node::stop` splits into `quiesce()` (membership, seeds, the root's close; `running_` false) and `unbind()`
  (transport drain, groups unbind, parts go); `Server::stop` runs both, `Server::quiesce`/`unbind` the halves.
  `join()` quiesces before the HTTP drain and unbinds after Stop 3 (skipped when abandoned: _Exit follows). The swap
  and the tests keep the whole stop. docs/mechanisms/shard-groups.md "The process stop". No deterministic test of a
  shard install flight at stop this round (Next 2). Stall: before the close-order fix 1 in 20 (e50142); at it
  1 in 24 then 0 in 160; at Xapiand:2674cb3b4 0 in 80 (143427-9a034d) and learner stops 0 in 30, 1.2-1.3 s
  (143431-0700ce) (lead, msg in round). N15 is not claimed as the stall's cause; the x80 probe reruns at this head.
- N14: groups.cc reader comment fixed.
- Parity harness diagnostics (Doing 83 Next 3) committed: Xapiand:9e854c3b4.
- Round 84 chain at Xapiand:e8678b0a7 (`campaign job rerun` of round 83's set, gates last): build 155936-130928,
  routing + async_check 155936-91e9da, index_delete_node (N13 test) + restore_stream + mlt 155936-08ccb8, TSan route
  155937-e2bb2d, parity 155937-31b59a, crash loop 155937-9374fd, fan-out 155938-7b8474, multishard 155938-8f1108,
  schema record 155938-8723b9, test_pool 155939-7292cd, root_close_in_flight x3 155939-ba2cd4; gates cluster
  155940-533e5e, no-walk 155940-16eb5a. Fails-without (A15, slot mutant): unavailable-as-own 155948-5c6bea, the
  test at eb0db8bbe 155950-f3ddb6 (after it). Probes (unversioned, worktree): TSan stall x80 155959-d73f24 (rebuilds
  build-tsan-stall), learner_stop x30 160000-f3615d (after it) (all 261214-). CI: run 49424858519 at
  Xapiand:e8678b0a7. Pushed (this journal commit is local: a push would cancel that run).
- CI run 49410674271 (round 83, Xapiand:59437ab3e): ASan row: the runner's disk filled at link (infra, as before).
  Build + unit + smoke: 219 of 220; `cluster_process_root_close_in_flight` timed out at ctest's 180 s on Linux: three
  rounds, each waiting its 60 s for "root install under way" that node1 never logged (no node logs printed on a
  round that starts over). The test is round 83's (A10); locally it held at round 0-1.
- Next, precisely:
  1. Read the round 84 chain (above); the two fails-without jobs count only with the new case's FAIL in the log.
     Read CI 49424858519; if root_close_in_flight times out again on Linux, make a round that sees no install print
     node1's root lines (joined/admitted/install) and wait at most 20 s, with the ctest TIMEOUT at 300 s, then
     root-cause why Linux installs no checkpoint (the joiners catching up from the log, or the root not growing).
  2. N15's test: a process case like root_close_in_flight for a shard leader (rf 2 index, its learner SIGSTOPped
     mid-install, SIGTERM the leader, it exits within 15 s); needs a shard install log line like the root's.

2026-12-14 (83, contributor 83 continues: the joiner stall, a test for the close order).
- The r82 probe's stall (261214-123128-e2f2c0, round 23 of 40, at the close-order fix): node3 (cluster node 2), a
  joiner, took ~29 s to stop: "Is taking too long to start shutting down... ~3005.5ms", then Stop 1 at 13:25:54, clean
  exit. Its `sample` is empty: the harness sampled at 30 s, as the stop was ending, and `sample` prints nothing to
  stdout for a process that ends mid-sample (no /tmp report either). So no stack: I cannot name the wait. What the
  logs bound: the stall is between break_loop and Stop 1, i.e. cluster::Server::stop (Node::stop: membership/seeds,
  RootRecords::close, transport drain) or the control drain (bounded at 5 s here: 35 s bound minus 2 x 15 s grace).
  The drain loops in Node::stop throw past 2000 x 5 ms and nothing was thrown. Before SIGTERM both joiners marked
  themselves up -> suspect -> down: after node1 (root leader) stopped, no root leader was elected, so the joiners'
  root replicas were most likely still learners (the root grows once their installs end; node1 stopped ~1 s after
  every node's ready). ~29 s is below the 60 s install timeout and the node is a learner, not a leader with a
  Sending flight: no evidence it is the strata wait (strata-close-join-now A4). Open.
- Rate at the fix (9d1f8e498, TSan, macOS): 1 in 24 rounds (e2f2c0); then 0 in 160 (two x80 probes 261214-135351-89bb43,
  -78acc2, a stop over 10 s counted as a stall, sampled at 5 s). Before the fix (stall19's probe e50142): 1 in 20.
- Probe diagnostics (Xapiand:72dec4f5e): stall_probe takes the threads 5 s after SIGTERM while the stop waits, counts a
  stop over 10 s as a stall, sends one SIGTERM only; macOS `sample` writes to a file beside the logs.
- Learner stop, non-TSan (scratch learner_stop.py: node1 stopped the moment it reports an install, then each joiner
  stopped and timed): 10 of 10 rounds, every node stops in 0.9-1.1 s. The TSan run is queued (below).
- A test for round 82's fix (Next 1 of Doing 82, process level): the root leader now logs its checkpoint installs
  (Xapiand:e02879c09: Group::read takes strata's installs_needed at the leader; each change of the set is logged,
  "cluster: root install under way to node N" / "no root install under way"; cluster-membership.md's RootRecords
  table). `cluster_process_root_close_in_flight` (Xapiand:2674cb3b4): node1, token create (cuts the root log), two
  joiners; the joiner node1 names is SIGSTOPped; if the install still shows 0.5 s later, a token is minted (a root
  commit past the flight's bundle, so the close takes a fresh checkpoint that consensus refuses `Busy`), SIGTERM
  node1, SIGCONT the joiner 300 ms later; node1 exits 0 within 15 s. A round whose install ended first starts over (up
  to 12). With a single joiner the root never grows, so no install: two are needed. Without the minted token the
  close's checkpoint is not fresh and the mutant passes too (seen locally). Locally (RelWithDebInfo): fix 3 of 3 pass,
  1.6-1.7 s, held at round 0-1; mutant (the group forgotten before its close) held at round 8: node1's stop took 74 s,
  main thread in RootRecords::close -> future::get (membership_root.cc:1395), stall19's stack.
  Mutant branch `mutant/xapiand/cluster-r83-forget-first` (local only).
- The in-process probes (cfa6ad, 171316, 59e7ce) failed CHECK(flight) because the in-process restart left the root's
  log whole (installs 0, learners caught up from the log); the process path cuts it. The process test replaces them.
- Next, precisely:
  1. Read 261214-143427-9a034d (TSan stall probe x80 at the head, slow stops sampled at 5 s) and
     261214-143431-0700ce (TSan learner_stop x30): a stall now carries its stack in the job log and in
     ~/.scratch/xapiand/cluster-tsan/stall-out-r83c/stall.N.*/sample.*.txt. Name the wait from the stack; if it is
     strata's close behind a flight, say so; else root-cause and fix the mechanism.
  2. Read the round 83 chain (below); the fails-without 1e6c98 counts only if its log shows the "node1 exits 0
     within 15 s" FAIL (a run where no round held the flight fails on the `held` check instead: not evidence).
  3. Commit the parity harness's diagnostics (uncommitted, saved ~/.scratch/xapiand/cluster-tsan/
     r83-parity-hung.patch: test_cluster_parity.py prints HUNG thread dumps and whole sanitizer reports on failure,
     as test_cluster_process.py does) at the next code round; it was held back so the queued chain stays at its head.
- Round 83 chain at Xapiand:59437ab3e (`campaign job rerun` of round 82's set, gates last): build 143715-25488f,
  routing + async_check 143715-db827a, index_delete_node + restore_stream + mlt 143716-f74df0, TSan route
  143717-a836da, parity 143717-aec44a, crash loop 143718-443684, fan-out 143719-d044d0, multishard 143719-167b0d,
  schema record 143720-61d810, test_pool 143720-051f7f; gates cluster 143721-7b5fac, no-walk 143721-f9ce20 (passed).
  New: root_close_in_flight x3 143728-395849 (A10, slot r72 after the build); fails-without forget-first
  143731-1e6c98 (A10, slot mutant). Probes: TSan stall probe x80 at the head 143427-9a034d (rebuilds
  build-tsan-stall); TSan learner_stop x30 143431-0700ce (after it) (all 261214-). CI: run 49410674271 at
  Xapiand:59437ab3e. Pushed.
- CI run 49385839701 (round 82 head eab0348a2): ASan unit row: the runner's disk filled at link (infra, as before).
  TSan unit row: 216 of 217; cluster_parity_delete_refused failed: its node2 stalled between "Servers listening" and
  "Ready to Rock!" and never logged "Signal received" (class 1 of Doing 82, the startup window, Linux); the parity
  harness printed no thread dump (fixed by Next 3). Its node3's 30 s stop is the harness waiting out node2 first,
  not a slow stop (node3 got SIGTERM after node2's 30 s).

2026-12-14 (82, contributor 83 takes over: the root close hang, N9).
- Round 81's chain at Xapiand:3cbd59751 ended green: 99e0d9 83ff4b 04e52a 22bec4 3dbc3f 4d3ca0 8514a1 eda276 3207a8,
  gates 8e30cc 815dc0, fails-without f5e88f ca5c83 026bea (failed at their mutants, as required) (all 261214-).
- Root cause of the stop hang (stall19): strata `group::close` checkpoints until a bundle covers the commit index;
  consensus refuses a checkpoint past a Sending install flight's bundle (`Busy`, core.h checkpoint_rejection) and
  strata waits for that flight's release (`release_since`). The root's `Group::close` called `groups.forget(id)`
  first: `hosted` erased, so the learner's answers were dropped and the group's sends too; the flight ended only at
  `snapshot_timeout` (60 s, the root's default), then the next flight held the next fresh checkpoint the same way.
  Evidence: main thread in RootRecords::close -> future::get; JC00 sampled `install_released -> release_superseded`
  (a flight released during the stall); node1 logged Stop 1 ~74 s after SIGTERM, on its own. A lost wakeup it is
  not: the completion was refused by the close's own transport cut.
- Fix (Xapiand:3d5914139): the group closes while the transport carries it, then forget/closing. Class: every close
  that cut the transport before strata's close: root `Group::close` (node stop, and `drop()`'s close(true)), shard
  `ShardEndpoint::close_group` (Stop 3, quiescence) and `refuse_opened_group`. All four reordered. Residual, not
  fixable here: a learner that is dead (not just cut) still holds the close up to one snapshot_timeout per fresh
  checkpoint; strata's close has no token and always waits on `Busy`. Finding for strata (Blocked on).
- Test: not yet deterministic. An in-process `root_close_in_flight` (hold node 2's root chore once its replica opens)
  found no install flight: in-process learners catch up from the log (trace: transfers sent 0, installs 0; probes
  261214-121901-cfa6ad, -122506-171316, -122704-59e7ce). Saved: ~/.scratch/xapiand/cluster-tsan/r82-close/
  root_close_in_flight.patch (adds Replica::installing). The process path cuts the root log (token create's
  closed-to-open swap), so installs happen there: Next 1.
- clean-close's stop gap (a25017): not this mechanism. That node is a lone voter with no learner, so no flight;
  its 0.12-0.14 s is Server::stop's own steps (close checkpoint, Close::now, the 5 ms drain polls).
- Linux hypothesis (futex): mechanism holds, attribution refuted for the startup stalls. No thread masks SIGTERM
  (no pthread_sigmask in src), so Linux gives it to the main thread; TSan only queues a signal arriving outside a
  blocking interceptor, and libstdc++'s future::get waits in syscall(SYS_futex), not intercepted, so a main thread
  parked there never runs the handler. Main-thread future::get sites: Node::at_home (node.h:152), membership_root
  `blocking()` and RootRecords::close's at_home future, Node::stop's packaged_task loops. None runs in the startup
  window between "Servers listening" and "Ready to Rock" (housekeeping start, the bounded callstacks_snapshot,
  Metrics, TcpServer::start: thread launches then a cond wait, intercepted). The stop hang cannot explain a missing
  "Signal received" (the signal starts the stop). Suspects for the startup class: TSan's pthread_create handshake
  in TcpServer::start, a main-thread mutex. The harness's /proc dump (25ae34670) decides on the next CI stall.
- N9 (lead's ruling, msg in this round): a cluster DELETE whose root read finds no record answers 404 and touches
  nothing (Xapiand:cce0e4e6e): no second resolve, no drop, no intent; seam `absent`; routed-write.md N9 row.
  Test `test_an_absent_delete_keeps_a_create_made_meanwhile` (test_index_delete_node): a create at the seam keeps
  record, replica and document; the DELETE answers 404. At 3cbd59751 it fails (no `absent` seam: the pause never
  comes). Mutant `mutant/xapiand/cluster-r82-n9-path-resolve` (Xapiand:0c6cef4f8): absent falls back to the path
  resolve and drop.
- Follow-ups (lead): N10 `node remove --force` mid-leave; N11 a read-before-gate mutant (not added this round).
- Next, precisely:
  1. Deterministic hang test, process level: cluster_process case `leader_stop_in_flight`: node1, token create (cuts
     the root log), start node2 and node3; once node3 is admitted and node1's root names both, SIGSTOP node2 the
     moment node1 reports an install flight to it (needs a probe of node1's `installs_needed`: e.g. expose it in
     `xapiand cluster status`/control socket), SIGTERM node1, SIGCONT node2 300 ms later; node1 exits 0 in 15 s.
     Mutant: forget before close in Group::close. Then the shard-close twin.
  2. Read the round 82 chain (ids below); fix what fails.
- Round 82 chain at Xapiand:eab0348a2 (one `campaign job rerun` of round 81's set, gates last): build 123116-401754,
  routing + async_check 123117-aea261, index_delete_node (N9 test) + restore_stream + mlt 123117-1eb303, TSan route
  123117-0405fe, parity 123117-960edc, crash loop 123118-894d87, fan-out 123118-152b80, multishard 123118-1ef08a,
  schema record 123118-e49e45; gates cluster 123118-bb9f38, no-walk 123119-26de72; test_pool 123127-fc11dd (slot r72,
  after the build); fails-without n9-path-resolve 123128-be18dd (A15, slot mutant); probe: stall_probe x40 macOS TSan
  at the head 123128-e2f2c0 (unversioned, worktree) (all 261214-). CI: run 49385839701 at Xapiand:eab0348a2. Pushed.
  The mutant branch stays local (pushed by mistake, deleted from origin at once).

2026-12-14 (82, contributor 82: CI's TSan row, the multi-process cases).
- Logs in ~/.scratch/xapiand/cluster-tsan/ (runs 49357076287, 49346237970, 49317586524, 49333023924,
  49249806152, 48327358954, 48309016555; artifacts art-RUN/). Not deadline scaling: every failing node stopped
  progressing, none was slow. Two classes:
  1. A node stalls between "Servers listening ... (HTTP v1.1)" and "Ready to Rock!" (manager.cc
     setup_node_task: `traceback::callstacks_snapshot()` then `set_ready_impl`): no further log line, no
     "traceback: cannot take a snapshot" (every live TSan node prints it: the SIGUSR2 snapshot never settles
     under TSan's deferred signals), peers mark it suspect 0.5-17 s later, and SIGTERM is never handled ("Signal
     received" is written by the handler itself). cold_lagging node3 (49357076287), rejoin node2's restart
     (49346237970), grown_schema node2 and restarted node2 (49317586524): 4 of 4 stalls in that window. The
     cold_lagging run then crashed copying the killed node's control.sock.
  2. A TSan report kills a node (halt_on_error): leave node4, data race in MsgPack::Body::~Body on thread
     'Xapiand:JL' (49346237970; the report's head is cut by the 40-line tail); admission, a race inside
     libcrypto OPENSSL_LH_doall, JL against load_identity's SSL context (48309016555).
- Harness (uncommitted until round 81's chain ends): a node that misses ready() or ignores SIGTERM has its threads
  dumped (Linux /proc: name, state, CPU ticks, syscall and futex address; macOS `sample`), every sanitizer report
  in a log is printed whole, and cold_lagging's copy skips control.sock.
- Probe results. 0c3168 (errno spoil, macOS clang TSan): no report, no hang; untestable on macOS, the errno line is
  dropped. e50142 (three-node starts on macOS TSan, d1f8993e3 + the uncommitted harness): a stall at round 19 of
  40 (rounds 0, 4, 8, 12, 16 survived a 10 s SIGUSR1 storm). Not the startup window: node1, the founder and root
  leader, stopped right after nodes 2 and 3 were admitted, logged "Signal received: term" and never ended; its
  `sample` (~/.scratch/xapiand/cluster-tsan/stall19-sample.txt): main thread XapiandManager::join ->
  cluster::Server::stop -> Node::stop (node.cc:478) -> RootRecords::close (membership_root.cc:1380)
  -> blocking(g->loop, g->close()) -> future::get, while every other thread idles (JL/JB in kevent, chores JC00-02
  in their cond wait, workers parked): a lost completion in the root group's close (strata group::close:
  checkpoints lock, checkpoint_held loop, driver close, on_chore release_pins_held, leave). One chore sample
  shows install_released -> release_superseded -> commit: the root had a snapshot install to a learner in
  flight. Not root-caused.
- Why CI's stalled nodes never print "Signal received" (hypothesis, one check named in Next): libstdc++'s
  std::future::get waits on a raw futex syscall, which TSan does not intercept, so TSan defers SIGTERM to that
  thread forever; libc++ (macOS) waits in pthread_cond_wait, an intercepted blocking call, so it prints. A control
  loop parked in a `blocking()`/future wait on a root-group task (membership_root.cc blocking(), replica(),
  close(); node.cc:485/502) fits all four CI stalls: no further log, no SIGTERM, peers' pings stop.
- CI at Xapiand:70802a621 (run 49366837417, the mlt fix's head): the TSan row's ctest passed 217 of 217 (every
  cluster_process case included); its test_pool step then failed, a TSan race: test_a_group_chore_may_wait_for_work
  set its promise while the WorkGroup was alive, the main thread freed the pool, ~WorkGroup read it on 'JC02'. Fix
  (uncommitted): the WorkGroup's scope ends before the promise is set. Class: a test signalling before its
  pool-referencing locals end; test_pool.cc's only WorkGroup local. ASan row: the runner's disk filled at link
  (infra).
- Uncommitted (saved: ~/.scratch/xapiand/cluster-tsan/r82-uncommitted.patch, r82-stall_probe.py):
  tests/cluster/test_cluster_process.py (thread dump on a missed ready()/SIGTERM, whole sanitizer reports,
  cold_lagging's copy skips control.sock), tests/test_pool.cc (the race), tests/cluster/stall_probe.py (new).
- Not pushed: a push would cancel CI run 49366837417 still building its last row.
- Next, precisely:
  1. When round 81's chain ends: read it; commit the three files (one commit each: harness diagnostics,
     test_pool race, stall probe); `campaign job rerun` what that invalidates (test_pool's job, the process
     cases' jobs), gates last; push; read the TSan row at the head (<= 3 polls, 240 s apart).
  2. Root-cause the root close hang on macOS: rerun `tests/cluster/stall_probe.py build-tsan-stall/bin/xapiand 40
     OUT` (unversioned probe, this worktree; build-tsan-stall is built) with `CLUSTER_PROCESS_ARGS=-vvv` until
     it stalls; find which await in strata group::close (.deps/strata-src/include/strata/group/group.hh:382) or
     consensus Driver::closing (driver.h:503) never resumes; the close forgets the group in the transport first
     (membership_root.cc Group::close: groups.forget(id)), so a completion that comes through the transport (a
     learner's install release) is the first suspect. Then a process test: stop the root leader right after
     two joiners are admitted, every node exits 0 in 30 s, x20.
  3. On the next CI stall, the harness's thread dump decides the futex hypothesis: the main thread in futex
     (202) with no ticks. If so the same lost completion, at startup, is the cause.
- Probes: TSan SIGUSR2 handler that spoils errno (mincore ENOMEM, as traceback's frame_is_mapped does)
  261214-111534-0c3168; macOS TSan three-node starts x40 with a thread dump on a stall 261214-111803-e50142
  (unversioned, in this worktree, build-tsan-stall).

2026-12-14 (81, contributor 81 takes over).
- Round 80's chain at Xapiand:61ed6f909, as it ended: gates cluster 261214-081752-bd7164 and no-walk 081752-f98541
  passed; fails-without restore-opens-empty 081822-4948af passed (failed at its mutant, as required); every other row
  (119be9, 082c8f, 5d0078, f1222c, 0ebb1c, 557136, 7a614c, b40c54, 00338e, 7b6de3, cb013a, d4db7b, ef479d, 34e100,
  bca9e8, da9e4b, f3110f, 4384c7, 9cc0f7, 906ee1, f26d67, 7e4122) cancelled when round 81 moved the head (all
  261214-). The compile probes e41163 and 092159-439c05 were cancelled unrun (the second for the R6 test's commit).
- R6 step-seam test: test_index_delete_node `test_a_stale_leave_keeps_a_recreated_index`, a node with its cluster
  port open (the `open` marker written before the start, `--cluster-port` free, `--no-multicast`). The DELETE's own
  leave pauses at `acking`; a second leave (`index_delete::run(..., coordinator=false)`) reads the same tombstone,
  drops nothing, pauses at `acking`; the first erases (204), a write re-creates the index; the second's ack must
  conflict and leave the new record and document.
- Class sweep, one value check per transition of "Every step's key": retire `cluster_parity_delete_removed`
  (Xapiand:02f74cc5d); second leave and re-create `test_a_stale_leave_keeps_a_recreated_index`; a holder's drop
  keyed by group `test_index_delete` `test_a_keyed_drop_leaves_another_group`; a recovered `leave.` intent's groups
  `test_a_leave_intent_keeps_its_groups` (Xapiand:74b5e094c). Named in routed-write.md "Tests" (Xapiand:fdda0ae11).
- Mutants: `mutant/xapiand/cluster-r81-by-path` (Xapiand:e62d85ddf: the last leave erases by `drop_record`, and
  `drop_local` ignores `only_group`); `mutant/xapiand/cluster-r81-no-ack-on-remove` (Xapiand:bd49f42b4:
  `prepare_retired` back to `sp::update_node`). Both on Xapiand:ab40f3d42.
- CI at Xapiand:fdda0ae11 (run 49357076287), TSan unit row: everything compiles on Linux; test_index_delete and
  test_index_delete_node (with the three new cases) and test_restore_stream pass under TSan.
- test_more_like_this root-caused (Linux): the guard (Xapiand:fdda0ae11) printed every case throwing
  `not_available: The root holds no record of index 'mlt_a1', which its shard 'mlt_a1/.__1' needs`. The test
  resolved its 2-shard indexes writable without `creates`, so nothing placed them, and a shard's open reads the
  record its create made (pool.cc `found`). Round 80's range-for hypothesis was wrong. Fix (Xapiand:ab40f3d42):
  `endpoints_of` resolves with `creates`, as a write's request does. Why macOS passed is not known.
- Same row, not root-caused: a cluster_process case fails under TSan in each run, a different one each time
  (restarted and grown_schema at 54026f18, rejoin and leave at 68de5dade, cold_lagging at fdda0ae11: "node3
  joins" failed). Next round's lead decision: a TSan timing class of the process tests.
- Chain at Xapiand:3cbd59751 (one `campaign job rerun` of round 80's set, gates last): build 105837-99e0d9,
  routing + test_index_delete + async_check 105837-83ff4b, test_index_delete_node + restore_stream + more_like_this
  in the build's slot 105837-04e52a, TSan cluster_route x3 own directory 105838-22bec4, parity (with
  delete_removed) 105838-4d3ca0, crash loop 105838-3dbc3f, fan-out 105838-8514a1, multishard 105838-eda276, schema
  record 105839-3207a8; gates cluster 105839-8e30cc, no-walk 105839-815dc0. Fails-without (slot
  xapiand-cluster-mutant, own build): by-path on test_index_delete_node 105847-f5e88f and on test_index_delete
  105848-ca5c83 (A15); no-ack-on-remove on cluster_parity_delete_removed 105849-026bea (A1) (all 261214-).
  Linux: CI at this head. The correctness re-check of R5 and R6 gets diff 61ed6f909..3cbd59751.

2026-12-14 (81, contributor 80 continued: msg from the lead, second re-check CHANGES R5 R6).
- Round 80's chain at Xapiand:61ed6f909 is cited in Doing 80 (still queued then: 119be9 ... f98541, 906ee1, f26d67,
  4948af); round 81's code changes the delete, so its rerun replaces them.
- Class (lead's): a delete step acting by path, or by a holder set other than the tombstone's at its stamp. Swept
  in routed-write.md "Every step's key" (Xapiand:e3f67e4d1): commit, drop, ack, erase, second leave, reconcile,
  recovered intent, remove/retire, re-create, N9; plus three transition rows.
- Code (Xapiand:720f9c9a4):
  - R5: `prepare_retired` (membership_root.cc) builds the retire's command itself: node record, directory, and
    every tombstone naming the node rewritten without it, or erased (with its members' loads) when emptied.
  - R6: `leave` takes this node's remove gate, reads the record under it and drops only while the tombstone at that
    stamp names it, and only replicas of the record's groups (`drop_local(..., only_group)`; a leave intent's key
    line carries `\t<group hex>`). Ack and erase are one root op: `replace_attributes` with an empty tombstone is
    `prepare_erase_at` (erase at the stamp read, refused otherwise). Seam `acking` after the gate is released.
  - N9: a cluster DELETE that reads no record runs local steps only (`leave.` intent), never erasing by path.
- Test: cluster_parity `delete_removed` (Xapiand:02f74cc5d), the probe's `removed` case.
- Next, precisely:
  1. Read the compile probe e41163's log; fix any error.
  2. R6 step-seam test: needs an open cluster in-process (tombstones exist only with a cluster port); test_index_delete_node
     runs a closed one. Either open a one-node cluster there (token create opens the port) and drive two leaves
     (`index_delete::run(..., coordinator=false)` twice) with the first paused at `acking`... no: pause the second at
     its gate wait is not a seam; pause the FIRST at `acking` (gate released, drop done), start the second (it reads
     the tombstone still naming this node, drops nothing new), let the first erase, re-create the path and write a
     document, then release the second: the new record and the document must stay. Mutant: `only_group` ignored and
     the read before the gate (round 79's order).
  3. Mutants: `by-path` (leave drops/erases without the stamp: old `drop_record` erase and no group filter) fails the
     R6 test; `no-ack-on-remove` (prepare_retired back to `sp::update_node`) fails `cluster_parity_delete_removed`.
  4. Rerun round 80's set (rerun ids in Doing 80) plus 906ee1-style restore run, f26d67, gates last; add the parity
     row `delete_removed` and the two mutants with --fails-without. Test-only jobs: --slot xapiand-cluster-r72
     --after the rerun build.

2026-12-14 (80, contributor 80: round 79's failures).
- Round 79's chain at Xapiand:901fa9ad4 (code 75bcbb52c), cited before the head moves: passed build 9a0153,
  multishard 11baea, schema rows ea0608, crash loop 624116, fan-out cfc2c3, rpc 391f3b, node/root 5a2ccf, m9 89f9e4,
  ready_term 1f9115, commit row eac68f, TSan rpc 742da7, restarted + paused cebffd, cluster gate 211999, no-walk
  72aee6, fails-without leaves-unstopped 6cb700 (failed at its mutant, as required); failed routing 94bc2d, placement
  795229, S7 4c45a8 (async_check only: every ctest in them passed), restore_stream 61440f, TSan route 1d23ee
  (never ran); still queued: parity 4cc398, every cluster test 5e119c, admission c0f123, group host 6724f1;
  cancelled: restore_stream fails-without 3da033 (all 261214-07xxxx-).
- async_check (94bc2d, 795229, 4c45a8, CI): round 79's `closed_one()` was a third `shared_lock hold(swap,
  std::try_to_lock)`. Fix: one helper, `Impl::running_node(bool& closed)`, holds the try-lock once; `serving()` and
  `tombstones()` read it. The row's two hits stand (place_index, running_node); no new row. Local strict --owed run:
  unclassified 0, exit 0.
- restore_stream 61440f: not the fix. The job ran in slot xapiand-cluster with no build step, while the build
  9a0153 ran in slot xapiand-cluster-r72: that slot's build-ninja (search_views.cc.o of Dec 9 00:12) predates
  round 79, so the test ran without its fix (and its more_like_this "pass" is the old binary's). Its rerun builds in
  its own job.
- TSan route 1d23ee: its build step only built `build-cluster-tsan-a5`, a directory no job in that slot had
  configured. Its rerun configures its own directory (`build-cluster-tsan-route`) first.
- test_more_like_this (CI 49317586524 TSan row, 49249806152 unit and TSan rows): "terminate called after throwing
  an instance of 'engine::Error'", no FAIL line, no what() (engine::Error is no std::exception), Linux (g++-13) only,
  macOS green at round 78 (probe fa9dc6). The log does not name the throw site. Hypothesis, one experiment: the
  expansion's only change in the break window (Xapiand:0f78b2892) moved its top into a range-for's range,
  `for (... : co_await handler.rebuild_top(...))`, a temporary g++ coroutines may not keep alive across the loop;
  the documents read are then freed memory, and `Liked::add` throws on them. Fix (Xapiand:d4f376b0e): the top is a
  named local; the class (a co_await as a range-for's range) swept: the node delete's endpoints
  (index_delete.cc) and the metadata keys (search_views.cc), the only other two in src. Proof is Linux: CI's unit
  and TSan rows at this head. If it still aborts, next is a top-level catch printing the error and the case in
  tests/test_more_like_this.cc, which is outside the file set (Blocked on, then).
- Chain at Xapiand:61ed6f909 (one `campaign job rerun` of round 79's set, gates last): build 119be9, routing 082c8f,
  multishard 5d0078, schema rows f1222c, crash loop 557136, fan-out 7a614c, rpc b40c54, parity 0ebb1c, placement
  ef479d, every cluster test 7b6de3, node/root d4db7b, admission 00338e, S7 cb013a, m9 34e100, ready_term f3110f,
  group host da9e4b, commit row bca9e8, TSan rpc x3 9cc0f7, restarted + paused 4384c7; gates cluster bd7164,
  no-walk f98541. New: reconcile + restore_stream + more_like_this in the build's slot 906ee1, TSan cluster_route x3
  with its own configured directory f26d67, fails-without `mutant/xapiand/cluster-r80-restore-opens-empty`
  (Xapiand:3fd8a4e5e, round 79's open_for skip removed) 4948af (all 261214-0817xx/0818xx-). Linux: CI at this head.
  The correctness re-check of the delete gets diff 75bcbb52c..d4f376b0e.

2026-12-14 (79, contributor 79: routing's "it stops", CI's red rows).
- Round 78's chain at Xapiand:03a06a5d8 (code 6c0818c78), cited before the head moved: passed build 2b9a02,
  multishard 61ca46, schema rows fb08d1, fan-out 63f8c4, rpc 0d8cd1, m9 5af132, commit row 92b2a2, cluster gate
  261214-010050-c2428a, no-walk 261214-010050-fed500; failed routing 261214-010045-f26f21 (below); still queued or
  running then: c2ae99, 055f5c, 654336, b97224, 6754ed, b704a3, 2b2aed, 39a8b9, b1d904, 8b6058, d224f3, 56742e,
  cff653, 1e646b (all 261214-0100xx-).
- Root cause of f26f21 ("another founder runs / FAIL: it stops", other.log): SIGTERM at 02:59:49, "This node did
  not leave every deleted index" at 03:00:18, killed at the test's 30 s. `index_delete::reconcile` (round 78) is a
  detached control-loop task retrying each second for 30 s, and the shutdown drains detached tasks to its
  deadline. A cluster of one has no cluster port, so `Server::tombstones()` (via `serving()`, null when closed)
  answered nullopt every time: every lone founder spent 30 s from its start retrying, and a stop in that window
  waited for it. Not the probe: `Node::stop` cancels its timer and a lone founder marks no node, so no ping flies.
  Same cause on CI: test_node's shutdown cases ("1 tasks of the index registry did not end", run 49249806152).
- Fix (Xapiand:75bcbb52c): `Server::stopping()`, a token `Server::stop()` requests first, before it stops the
  node and its probe; reconcile checks it each attempt and sleeps on it (`task::sleep_for(1 s, token)`), so one
  stop ends both loops. A running closed cluster of one answers `tombstones()` empty (`closed_one()`): its
  deletes are its own, no tombstone names it. Tests: test_index_delete_node `test_a_cluster_of_one_has_no_leaves`
  and `test_the_leaves_end_at_the_server_stop` (reconcile on the control loop < 3 s; without the fix ~30 s);
  cluster_process_three bounds the founder's stop at 15 s. Mutant
  `mutant/xapiand/cluster-r79-leaves-unstopped` (Xapiand:fc1e2cc40, the four files at round 78).
- CI (run 48327358954 and 49249806152 at 7aa6767ce), each root-caused:
  - test_restore_stream node_arrays (red since round 75, run 48272205025): a real defect. An empty msgpack array is
    the body's one object (`[]`); the branch's RESTORE resolves with `creates`, which places the index at the
    root and a closed cluster founds it, so an empty RESTORE made an empty index and DUMP answered `200 []`
    where master answers 404. Fix: the open (and the place) waits for the first batch holding a document; its
    settings stay the body's first object's.
  - cluster_route_bounds/gone under TSan: test defects. The main thread read `world.served`/`streamed` (and
    `versions`) without the mutex the groups' loops write them under; serve_stream read `leader` unlocked.
    Class swept: every World read in test_route.cc goes through locked accessors.
  - test_node (new in 49249806152): the reconcile cause above.
  - ASan+UBSan unit row: the runner's disk ("final link failed: No space left on device"), infrastructure.
  - test_more_like_this ("terminate called after throwing engine::Error", 3.6 s, Linux only): NOT root-caused.
    Probe 261214-031851-fa9dc6 at the round 78 code: macOS passes "OK: 547 checks"; its lldb step hung (probe
    invalid). Linux aborts with no FAIL line printed, so the throw escapes main or the node thread (whose lambda
    catches SystemExit only), likely at the start or the stop. Broke between e62e51a7a (green) and 30de17ba9: the
    parity-views merge (0f78b2892 changed expansion_query to `rebuild_top`) or round 77. Next: a Linux trace.
- Chain at Xapiand:901fa9ad4 (one `campaign job rerun` of round 78's set, gates last): build 261214-070656-9a0153,
  routing 070657-94bc2d, multishard 070657-11baea, schema rows 070657-ea0608, crash loop 070658-624116, fan-out
  070658-cfc2c3, rpc 070658-391f3b, parity 070659-4cc398, placement 070659-795229, every cluster test
  070659-5e119c, node/root 070700-5a2ccf, admission 070700-c0f123, S7 070700-4c45a8, m9 070701-89f9e4, ready_term
  070701-1f9115, group host 070701-6724f1, commit row 070702-eac68f, TSan rpc x3 070702-742da7, restarted + paused
  070703-cebffd; gates cluster 070703-211999, no-walk 070704-72aee6. New: reconcile cases + restore_stream +
  more_like_this 070713-61440f, TSan cluster_route x3 070716-1d23ee; fails-without leaves-unstopped 070719-6cb700,
  restore_stream at 7aa6767ce 070734-3da033 (all 261214-). Round 78's fails-without (56742e, cff653, 1e646b) stay
  at their mutants. The correctness re-check of the delete gets diff 6c0818c78..75bcbb52c.

2026-12-09 (78, contributor 78: the cluster delete as a committed intent, R1 and R2).
- Round 77's chain cancelled at Xapiand:c8cf81d6b (lead's order), except what had ended: the cluster gate
  261209-064241-5dc399 passed (exit 0) at c8cf81d6b, so the probe (R3) holds the 3- and 5-node gate; no-walk
  261209-064241-49cd10 done.
- Lifecycle table first: Xapiand:c4c152363 (routed-write.md, "The cluster delete: a committed intent"), states
  live / tombstoned (H) / gone / re-created, each event's root and node actions, what each node answers.
- Code: the root record's attributes become a tombstone (`src/cluster/tombstone.h`: 0xc1 then the unacked holders,
  8 B BE) by one compare-and-set at the stamp read; that write is the delete. The coordinator holds no gate: it
  nudges every up holder at once (relayed DELETE, 5 s), its own leave inline, answers 204. A holder's leave: fresh
  read, own remove gate only, a `leave.` intent, drops of the record's shard paths, settings docs, caches, intent
  removed, gate released, then the ack (CAS removing itself; the last erases the record). A tombstone found by a
  DELETE: nudges, 404. `pass_gates`: a tombstoned index reads as not found; a write nudges and waits <= 5 s for
  gone, else 503 (a relayed write fails at once). Root: `create_index` refuses a tombstoned path, `paths` skips
  tombstones, new placement op `tombstones` (5) lists the paths naming a node; the start leaves them
  (`index_delete::reconcile`, 30 s of retries). `read_index` answers `deleted` (found refuses; register skips it).
  N4: a recovered `leave.` intent finishes the local steps only, never the record; `index.` intents stay for a node
  that is its own root (no cluster port, node-local).
- Code at Xapiand:6c0818c78. `gone()` waits on the nudges' answers and never sleeps: the gate-across-ask mutant's
  local run showed `task::sleep_until on a scheduler without timers` (500) from a request reactor; delete_down now
  checks that a write during a held tombstone answers 503 within 10 s.
- Local runs at the code (build/, quiet light): delete_down, delete_refused, delete_twice, delete_writers and delete
  pass; mutants fail as required (drop-before-commit: delete_refused counts [12,12,12], documents missing;
  gate-across-ask: twice and writers time out). async_check: unclassified 0.
- CI at round 77's head (run 48327358954) and at Xapiand:7b3ccdd1b (48309016555) fails test_more_like_this
  (aborted) and test_restore_stream (test_restore_stream.cc:476), plus TSan's cluster_route_gone/bounds; master is
  green (49020592123): they came with the parity-views merge, not this round. Next contributor step after this
  chain: root-cause them (src/more_like_this.cc is outside the file set).
- Chain at Xapiand:03a06a5d8 (code 6c0818c78), one call (`campaign job rerun` of round 77's set): build
  261214-010045-2b9a02; routing 261214-010045-f26f21, multishard 261214-010045-61ca46, schema rows
  261214-010046-fb08d1, crash loop 261214-010046-c2ae99, fan-out 261214-010046-63f8c4, rpc 261214-010046-0d8cd1,
  parity (views, delete and the four delete rows, parts, placement) 261214-010047-055f5c, placement set
  261214-010047-654336, every cluster test 261214-010047-b97224, node/root cases 261214-010047-6754ed, admission
  261214-010048-b704a3, S7 set 261214-010048-2b2aed, m9 261214-010048-5af132, ready_term 261214-010048-39a8b9, group
  host 261214-010049-b1d904, commit row 261214-010049-92b2a2, TSan x3 261214-010049-8b6058, restarted + paused
  261214-010049-d224f3. Fails-without: drop-before-commit 261214-010056-56742e (A1), gate-across-ask
  261214-010057-cff653 (A1), probe-unheard 261214-010058-1e646b (A3, never ran in round 77). Gates: cluster
  261214-010050-c2428a, no-walk 261214-010050-fed500. Lead: the correctness lens again (R1, R2, N4).
- Tests: tests/cluster/test_cluster_parity.py rows delete_down, delete_refused, delete_twice, delete_writers
  (ctest cluster_parity_delete_*). Mutants (harness/cluster/replica_list_mutants.sh): drop-before-commit
  (fails delete_refused), gate-across-ask (fails delete_twice, delete_writers).
- N5 for later: `fan_view` asks the shards one after another (`:info`, COMMIT, DUMP, CHECK take one relay per
  shard in series); ask them concurrently when it matters.
- N6 not folded: an idle-progress deadline needs rpc::Call to move its deadline on each push (no such API, client
  and server sides); not small. Stays attempt + 1 s/MiB (ruling 8).

2026-12-09 (77, contributor 77: the replay's 33 of 40, async_check).
- Round 76's chain at Xapiand:5245b707c (code 7b3ccdd1b): passed build 261209-051655-ee44f5, multishard
  261209-051714-e1eb29, schema rows 261209-051717-88e3a4, fan-out 261209-051722-7f6199, rpc 261209-051726-afcda8,
  m9 261209-051737-cf4fd5, ready_term 261209-051738-18a4c8, commit row 261209-051740-40cffb, no-walk
  261209-051800-001e78; the three fails-without exited 8 as required (rf-unclamped 261209-051753-848a7f,
  s7-serves-saved 261209-051755-f078a5, ready-point-once 261209-051756-5947a0). Failed: routing 261209-051712-443d9a
  and S7 261209-051735-558e79 (async_check, below), the cluster gate 261209-051759-34cb61 (replay, below). Still
  queued at the old code, replaced by this round's reruns: be6ddb, 8816e8, 00d542, 216621, dfdff4, 000d1b, a750b7,
  b60ed5.
- Gate replay root cause (run dir ~/.scratch/campaign/jobs/slots/xapiand-cluster/build/cluster/run-10797): the
  index cluster_replay has 5 shards at one copy, node1 holding .__3, node2 .__1/.__4, node3 .__2/.__5; node2 counted
  33 = 40 less .__3's documents, which are on disk at node1 (node1 and node3 count 40). node1 died as the root leader
  in [failover]: node2's keepalive missed and its transport link ended, so node2's `LeaderHints` marked node1 gone.
  After node1's restart, node3 led the root (its liveness table moved node1 up, so node3 heard it), but node2 neither
  led the root nor routed a write to node1: nothing at node2 cleared the mark. Since parity-views' F4 fix the shard
  map's `up` is `hints_.reachable`, and `slots_of` fails a slot whose every replica is down without asking it ("node
  down"), so node2's searches skipped .__3 for good. node2's log shows no node1 transition at all; node3's shows
  node1 down -> up at each re-admission (05:37:06, 05:37:09).
- First fix (Xapiand:b6ca98c2d, superseded): `Membership::on_readmitted` cleared the mark when an applied directory
  named another admitted boot of the node. The lead (round 77 message): the residual, a link dropped while the node
  runs on, is the same class; heal the mark by a probe, one mechanism for both, keep only the probe if it covers
  the restart. Its chain at Xapiand:99bfc4a05 was cancelled before it ran (the gate 261209-063208-b24797 was
  cancelled while running).
- Lifecycle table first: Xapiand:d4ad4b056 (routed-write.md, Reachability: states x events with the probe column).
- Fix (Xapiand:c18aa7f1b): `Node::probe` on the home loop each `NodeOptions::probe` (1 s): every node
  `LeaderHints::marked()` names, with no ask in flight, gets `ping` (new rpc method 0x58530011, served with an empty
  answer), deadline one interval; an answer or a status refusal calls `hints_.heard`, any other failure keeps the
  mark until the next tick. Stopped at `Node::stop` (alive flag, timer cancelled). The re-admission event is gone:
  the probe covers the restart. A mark outlives the node's return by at most two intervals; F4's fast fail holds
  only while the probes miss.
- Class (a sticky mark only contact clears, read by a consumer that skips the node without contacting it): (1)
  search slots (`slots_of`, F4) and (2) index_delete's drop_elsewhere (`Server::up`): both read the mark, which the
  probe heals whatever set it (transport report, liveness transition, keepalive miss) and whatever ended the absence
  (restart, link drop); rows: cluster_process_restarted and cluster_process_paused (each node's count within 10 s
  of the node back, then a DELETE at the bystander drops every shard). (3) `route_write` contacts the preferred
  leader when none is pickable (no skip for good); (4) `replica_order` only orders.
- Tests: tests/cluster/test_cluster_process.py `leader_away` (3 nodes, 5-shard index at one copy, 40 documents; the
  root leader holding shards goes away: `restarted` kill -9 and restart, `paused` SIGSTOP then SIGCONT, no restart;
  the bystander, neither leading the root after nor routing to it, is the node that stays short without the
  probe). Mutant `probe-unheard` (harness/cluster/replica_list_mutants.sh: an answered ping never clears) runs both.
- Chain at Xapiand:c8cf81d6b (code c18aa7f1b), one call, gates last: round 76's tests rerun in slot
  xapiand-cluster-r72 after build 261209-064223-78f47a: routing 261209-064223-745f02, multishard
  261209-064224-bc69c2, schema rows 261209-064224-f39059, crash loop 261209-064225-031728, fan-out
  261209-064225-6b3349, parity 261209-064226-a2d8c8, rpc 261209-064226-2a3851, placement set 261209-064227-d181d4,
  every cluster test 261209-064227-d8d4c7 (restarted and paused included), node/root cases 261209-064228-4bbf67,
  admission 261209-064228-7199fe, S7 set 261209-064229-39f552, m9 261209-064229-91970f, ready_term
  261209-064229-fba2ac, commit row 261209-064230-897e1d, group host 261209-064230-3d8235, TSan x3
  261209-064231-c84991. New: restarted + paused 261209-064237-f92cf6 (A3); fails-without probe-unheard
  261209-064239-3f9802 (A3). Gates: cluster 261209-064241-5dc399, no-walk 261209-064241-49cd10. Round 76's three
  fails-without hold (their mutated lines unchanged). The 99bfc4a05 chain's jobs were cancelled.
- async_check: StreamedBody's three lock sections are `queued(mutex_)` with their own row (3); its two
  `weak.lock()` calls in serve_forward_write's streamed callbacks a row (2, std::weak_ptr, no lock); handler.cc's
  lock_shard count 26 -> 25 (the job's "shrunk" line). Local run `harness/async_check.sh`: unclassified 0, exit 0.

2026-12-09 (76, contributor 76: the final evidence chain).
- msg-16 (lead, the replicas clamp): (75) is ruled (a) by the lead; the clamp is built at Xapiand:5cf8889c2 (Doing 75):
  `ShardMap::place` creates at rf = nodes and the Placement carries `clamped`. Blocked on cleared.
- Round 75's fails-without both failed as required: s7-serves-saved 261209-013436-6b518c (cluster_process_saved_removed
  Failed, exit 8) and rf-unclamped 261209-013437-ec172f (`FAIL test_cluster_node.cc:1232 CHECK(record->rf == 3u)`,
  cluster_server_placed Failed, exit 8). Both ran untagged at code ba63efd53, and the merge changed node.cc (the shard
  map's liveness, `route_stream`) and shard_map.cc (the leader's `placed_` read), so both rerun at the head, tagged.
- Task parity-views merged (Xapiand:7b3ccdd1b): its evidence round at Xapiand:b06e58892, suite 261209-043229-9238d0
  passed; 13 fails-without failed as required. `git diff b06e58892 7b3ccdd1b` over each mutant's file: handler.cc,
  index_delete.cc, pool.cc, search_views.cc, shard.cc, schemas_lru.cc, search_host.cc, write_route.cc unchanged;
  shard_map.cc changed only in the clamp hunk (646-656), not F2l's mutated line 622 (`!leads() &&`), and F2l's test
  (test_cluster_parity_placement.cc) is unchanged: all 13 hold. Rows folded into Evidence (A1, A2, A3, A5).
- Final chain, all at Xapiand:5245b707c (code 7b3ccdd1b, the merge), one round. Slot xapiand-cluster-r72, each test
  --after the build 261209-051655-ee44f5: routing 261209-051712-443d9a (A2), multishard 261209-051714-e1eb29 (A2),
  schema rows 261209-051717-88e3a4 (A2), crash loop routing x20 two at once 261209-051719-be6ddb (A2), search + fanout
  261209-051722-7f6199 (A3), parity views/delete/blob/parts/placement 261209-051724-8816e8 (A1, A3), rpc + route
  bounds 261209-051726-afcda8 (A5), TSan rpc x3 261209-051751-b60ed5 (A5), placement set 261209-051728-00d542 (A6),
  every cluster test but multicast 261209-051729-216621 (A4, A7-A9, A12-A14), node and root cases
  261209-051731-dfdff4 (A10), admission + cold_lagging x5 + m7 261209-051733-000d1b (A11), S7 set
  261209-051735-558e79 (A12), m9 model 261209-051737-cf4fd5 (A13), ready_term 261209-051738-18a4c8, commit row
  261209-051740-40cffb, test_pool/test_node/test_shard_group/test_replica_list/test_index_delete
  261209-051741-a750b7 (A15). Fails-without, --fresh: rf-unclamped 261209-051753-848a7f (A6), s7-serves-saved
  261209-051755-f078a5 (A12), ready-point-once 261209-051756-5947a0 (A15). Gates (quest slot), last: cluster
  261209-051759-34cb61, no-walk 261209-051800-001e78.

2026-12-09 (75, contributor 75: S7, S2, CI at the head, stale evidence).
- S7 (security re-check at d4cc5cb14, line 178) is fixed since round 56: Xapiand:91e05a409 (the served set is the
  applied directories' only, `Options::retired` and the seeding gone; `removed` and `admission` sealed with crc32c,
  whole-line `from_chars`) and Xapiand:3e16516ae (a damaged file stops the start before the bind, exit 78 naming
  it). The re-check read d4cc5cb14, before both. Proof: cluster_process_saved_removed (node2's sealed `removed`
  names the live node3; node1's only seed is node2, so its first directory is node2's answer; node1 and node2 keep
  node3 linked) and cluster_server_state_files (`3x`, flipped digit, wrong or cut seal refused naming `removed`):
  S7 set 261209-004128-387dd3 passed at Xapiand:0ff497303. Mutant s7-serves-saved (the saved set served again)
  261208-025002-f1ee7f at Xapiand:62fc4fde7 failed as required with FAIL lines ("node1 keeps node3 linked: ...
  closed after 0 bytes"; the `<id>x` and wrong-seal stops). membership_node.cc and node.cc changed since, so it
  reruns at the head `--for A12 --fails-without`: 261209-011103-9e993c (--fresh).
- S2: closed by owner decision D195 (PLAN.md Decisions, 2026-12-08): node certificate renewal (M8) is its own
  quest, `cert-renewal`, built after cluster lands and required before the first release. No code here.
- CI at the branch head (run 48260933062 at Xapiand:37d7c2c0d; 48250243022 at e8f17ff2b; 48225955355 at 1438ca74b).
  Functional E2E (docs), ThreadSanitizer and AddressSanitizer + UBSan fail on one cause, the docs E2E layer:
  27 of 800 assertions, all `400 number_of_replicas: index X asks N copies, more than the cluster's 1 nodes` and
  what follows from the missing index (404 INFO, empty SEARCH). The requests are the docs' own examples on one node:
  reference-guide/indexes/create-api.md (`twitter/tweet_sharded`, 3 shards x 2 replicas) and
  tests/namespace/namespace.md (five strict indexes at `number_of_replicas: 1`). The sanitizer jobs run the same
  run_all layers (smoke and load GREEN; e2e and tls red on these 27); no ThreadSanitizer or AddressSanitizer
  report in either log. Not pre-existing: master's CI is green at Xapiand:255eab750 (run 48246758880); on this
  branch E2E passed through c53579f9d (run 48020858483) and fails from 296f1e092 (run 48063756618); the refusal
  is Xapiand:c2e847091 (`ShardMap::place`, shard_map.cc:646-650), the design row join-leave.md "rf above the
  directory's nodes -> 400". create-api.md still says "`number_of_replicas` is accepted and stored, but has no
  effect on a single node", and v0.4.0 clamped (index_resolver_lru.cc:106-107 `settle_replicas`). Fixing it is a
  user-visible ruling: Blocked on (75).
  Older runs' Build + unit + smoke and unit rows failed at the build (handler.cc:1069 `sha256` undeclared, at
  e8f17ff2b); run 48260933062 at 37d7c2c0d (after the master merge 8c5d81ec5) builds, its unit rows still running.
- Evidence rows moved to the replacement ids (A2, A3, A4, A6, A10, A12, A15). ready-point-once's fails-without
  261209-005806-0d8585 ended exit 125 ("slot moved", no result); resubmitted --fresh: 261209-011105-2f6aa5.
- Held: the final chain (stale A5, A7-A11, A13-A14 and the A2/A3/A6/A12/A15 tests in slot xapiand-cluster-r72,
  then the gates) waits for the Blocked on (75) ruling: option (a) changes shard_map.cc, so a chain now would run
  stale code.
- Lead ruled (75) option (a) (quest file, master Xapiand:e1bd561e4; merged at Xapiand:8c020ab62). Built
  Xapiand:5cf8889c2: `ShardMap::place` with no record and rf above the directory's nodes creates at rf = nodes
  (shard_map.cc:646-656) and wraps `done` so the Placement carries `clamped` ("number_of_replicas: index X asks N
  copies; M placed, one on each of the cluster's nodes"); manager.cc logs it as a warning. `Placement::Outcome::
  refused` goes (nothing else produced it) with manager.cc's 400 case. Docs: join-leave.md's row, shard-groups.md.
  Tests: cluster_server_placed (record rf 3, 2 shards x 3 members, the note) and cluster_process_placement's
  4-copies row (2xx, every shard on all 3 nodes, node1's log line). Mutant rf-unclamped (the record keeps rf 4).
- Iteration (quiet light, worktree build/): cluster_server_placed and cluster_process_placement pass; the docs e2e
  layer (`harness/run_all.sh e2e`) GREEN (was 27 failures in CI); async_check --strict and --owed 0 unclassified.
  Probe rf-unclamped: FAIL test_cluster_node.cc:1232 `CHECK(record->rf == 3u)` ("record rf 4").
- 261209-011105-2f6aa5 (ready-point-once at Xapiand:f44466cea) failed as required (cluster_process_ready_term
  Failed, exit 8). 261209-011103-9e993c (S7 mutant) exited 126 at the mutant's build: its node.cc edit inserted
  `m.retired = removed;` in Node's constructor, where the load moved at 3e16516ae and no Options exist. Fixed
  Xapiand:ba63efd53 (set beside `m.admission`; a failed mutant build prints its errors). Probe at the head:
  "FAIL: node1 keeps node3 linked: node3's identity gets a hello (closed after 0 bytes)", exit 8.
- Lead (75): the correctness review's F1-F3 go to task cluster--parity-views (search_views.*, http_relay.*,
  index_delete.*, pool.*, shard.cc, handler.*, src/cluster/search*, fan_out.h, test_cluster_parity*, the
  distributed-search and index-delete docs): this round touched none. No final chain until the lead merges it.
- Jobs at Xapiand:8b21728a1 (code ba63efd53), --fresh: S7 mutant s7-serves-saved 261209-013436-6b518c (A12), rf-unclamped
  261209-013437-ec172f (A6). The tests run in the final chain.

2026-12-09 (74, contributor 73: the commit row, lead ruling option 1, quest Xapiand:1a116d6f9).
- Merged master (Xapiand:8c5d81ec5). Round 73's chain (Evidence, Doing 73) runs at Xapiand:4b5545ed5; its ids stay
  cited so the superseded-cancel keeps them.
- Built Xapiand:d1777da55: `commit_blocking` with an open group (`group_chores_` set) commits nothing; if modified it
  schedules commit_group through `ShardEndpoint::schedule_group_commit` (empty: `XapiandManager::schedule_autocommit`,
  whose commit is `Shard::commit` -> `commit_group`) and returns. No open group: x-pool D7's commit unchanged.
  journal-durability.md step 6 says so. Test `test_a_groups_catalog_commit_schedules_commit_group` (test_pool): after
  a write, the hook leaves the revision, the group's `checkpointed` and the modified mark unchanged and schedules
  this endpoint once; the commit it scheduled then raises both. test 3087 keeps its property (the volume stays owed
  until commit_group's checkpoint), comments updated.
- Mutant (home repo ref): mutant/xapiand/cluster-r73-bare-catalog-commit = Xapiand:aada32e2b (the hook's group branch
  removed: the bare commit again); the new test must FAIL there.
- Iteration (--fresh, light): 261209-001751-af3c9a (the two tests, then test_pool whole); probe 261209-001752-501f19
  (the new test at the mutant).
- Iteration 261209-001751-af3c9a and probe 261209-001752-501f19 failed at the build: the seam is private. Fix
  Xapiand:318501f2d (the test sets it through PoolTestAccess). Mutant regenerated: Xapiand:f8fa29c12. Iteration 2
  261209-002650-93ea0d, probe 2 261209-002651-07dca1.
- Iteration 2 261209-002650-93ea0d at Xapiand:318501f2d: both catalog-commit tests pass, test_pool whole 2728 checks
  OK. Probe 2 261209-002651-07dca1 at the mutant Xapiand:f8fa29c12: the new test FAILs (6 of 12 checks: the
  revision moved, the mark cleared, nothing scheduled).
- Round 73's chain read: the gate cluster 261209-001221-b7adb7 GREEN at 3 and 5 nodes (every item), no-walk
  261209-001221-ce570e passed; fails-without 261209-001215-5780d6 at the drop-shard mutant failed as required (35 of
  40 documents counted, every fanout comparison FAILs). The slot's eight test jobs did not run (exit 125: the gate
  ran in the quest slot between their build and them, "slot moved"), and ready-point-once was skipped. The final
  chain runs its tests in slot xapiand-cluster-r72, apart from the gates' slot.
- Final chain at Xapiand:33a804a4b (code 318501f2d), tests in slot xapiand-cluster-r72, gates in the quest slot:
  build 261209-003249-d42372; A3 search + fanout 261209-003250-6a73b6; A2 routing 261209-003252-a14140, multishard
  261209-003254-fa47e4, schema rows 261209-003255-9519db, crash loop routing x20 two at once 261209-003257-e12721
  (~/.scratch/xapiand/cluster-r74/crash); A6 placement 261209-003259-b02894; A12 S7 261209-003300-6897c7; A15
  ready_term 261209-003301-0ada6b, commit row 261209-003302-3fd52c, fails-without commit row at Xapiand:f8fa29c12
  (--fresh) 261209-003304-a004bb, fails-without ready-point-once 261209-003305-d2e2d3 (after the slot's others);
  gates cluster 261209-003306-34aef5, no-walk 261209-003306-0d1f85. A3's fails-without stands from round 73
  (261209-001215-5780d6: search.cc unchanged since).
- Rulings I made (74): (1) "the group is open" is `group_chores_` set (on after the group's open, off at its close);
  a closed group's index takes D7's commit. (2) The merge-output-only branch (S14) is also skipped while the group is
  open: its `index_->commit()` would commit applied entries a follower's group holds uncommitted.

2026-12-08 (73 continued, contributor 73).
- Iteration 3 261208-233741-4115d1 at Xapiand:d0b5cfc58 (logs ~/.scratch/xapiand/cluster-r73/it3): builds and links;
  cluster_search_* 4 of 4 pass; multishard 1 of 1 passes; the checklist at 3 is GREEN (membership, read, search,
  aggregations, failover, replay, history: red since Dec 1). fanout 2 of 2 failed at its first step: PUT /fan1/
  with settings (5 x 1) answered 503 "placed on other nodes" for 'fan1/.__2': write_database_view's `reopen()`
  touched every shard. Fix Xapiand:3381894a4: the view sets `routed_shard` to its index shard (the first) and
  `DatabaseHandler::reopen` skips the others, as `commit` does.
- Iteration 4 at Xapiand:3381894a4, slot xapiand-cluster-r72: 261208-234436-ca33f9 (iter4a.sh: test_pool,
  test_node, cluster_search_*, fanout x2, multishard, checklist at 3 and 5; logs it4a) and 261208-234437-805da9
  (iter4b.sh: ready_term x4 at 2, routing x12 at 3; logs it4b).
- Iteration 4a 261208-234436-ca33f9 at Xapiand:3381894a4 (logs it4a): test_pool, test_node, cluster_search_* 6 of 6
  pass; fanout 0 of 2 failed; multishard 0 of 1 failed. The checklist failed failover at 3 and 5 nodes: "the survivors
  elect one new leader" timed out at 30 s. The kill came 4 s after node1 started (iteration 3's came at 14 s): the
  search and aggregation items now answer at once, so the root had no time to promote its learners. The survivors'
  standing went down at the kill and came back up only when node1 restarted. Fix Xapiand:87321e43c
  (harness/cluster/checklist.py): failover waits until every node names the same three or more root voters and no
  learner, and checks it as a line naming the voters. Iteration 5 261209-000614-451db7 (iter5.sh: the checklist at
  3 and 5; logs it5).
- Iteration 4b 261208-234437-805da9 at Xapiand:3381894a4: ready_term 0 of 4 failed, routing 0 of 12 failed.
- Iteration 5 261209-000614-451db7 at Xapiand:87321e43c: the checklist GREEN at 3 (root voters node1-3; node3
  elected in 1.0 s) and at 5 (voters node1-5; node5 in 2.0 s), every item passing.
- Mutant regenerated on Xapiand:87321e43c: mutant/xapiand/cluster-r73-drop-shard = Xapiand:d40ea3a5a (home repo ref,
  the same three lines in `cluster::search`'s slot loop).
- A15's survivors: ready-point-once is killed by ready_term's 15 writes a round (its fails-without job is in the
  chain). ready-read-once is equivalent in outcome; the reason is in Doing 73 above: no id, document or state
  differs, so no value check can fail.
- Rulings I made (73 continued): (1) an index view's create touches only its index shard (`routed_shard`), as its
  commit does; (2) the checklist's failover kills only a settled root (three or more voters, the same at every node,
  no learner), since a root of one voter elects no successor, so killing it tests nothing.
- Evidence chain at Xapiand:4b5545ed5 (code 87321e43c), slot xapiand-cluster: build 261209-001205-689e3a; A3
  cluster_search_* + fanout verbose 261209-001206-0def7a; A2 routing 261209-001207-320720; A2 multishard
  261209-001208-f3178e; A6 placement 261209-001210-850b2f; A12 S7 261209-001211-af5ccd; A15 ready_term verbose
  261209-001212-0325e6; A2 schema rows 261209-001213-970ec2; A2 crash loop routing x20 two at once
  (~/.scratch/xapiand/cluster-r73/crash) 261209-001214-b4e917; fails-without A3 fanout at Xapiand:d40ea3a5a (--fresh)
  261209-001215-5780d6; fails-without A15 ready-point-once 261209-001217-557774 (after the slot's others: it
  rebuilds the slot's tests with the mutant); gates `campaign verify cluster --for A1`: cluster
  261209-001221-b7adb7, no-walk 261209-001221-ce570e. No commit-row crash test: blocked.
- The commit row (lead ruling Xapiand:ba27f14dd): not built; blocked (Blocked on, round 73): commit_group cannot run
  in the catalog's commit hook, which holds the index's write lease that the group's checkpoint takes.
- Merged master into the branch (Xapiand:a423dd251): the quest file's two lead rows.

2026-12-08 (73, contributor 72: search fan-out, B38 step 6; A15's two surviving mutants).
- Fan-out table (written before the code). "Routed" as round 72: the search's first index has a root record
  (`Server::shards` non-empty: an open cluster). A closed cluster of one has no record and keeps today's local path.

  | What | Rule |
  |---|---|
  | Views | `search_view` and `count_view` (GET/POST `:search`, `:count`, aggregations in the body) through `DatabaseHandler::get_mset` -> `match`: routed -> `cluster::search` (src/cluster/search.cc), else `search_batched` as today. Patterns: each named index in endpoint order (the order one node numbers them) |
  | Shards | `ShardMapView::shards(index)` = `Server::shards` (the record); a shard's part names its group, incarnation, number and count, and the index's name, so the holder opens `index/.__k` (`recorded_endpoints`' paths) |
  | Reached | `replica_order`: self first when it holds the shard (served in process, the same function a peer runs), else the record's order, down nodes last; one ask per node per round over the shard RPC's `stats` and `search_partial` (node.cc serves them through `Server::set_searches`, the server side's `SearchParts`) |
  | Wire | the coordinator's prepared `engine::Query` tree, not the DSL: every node searches the one query the coordinator built (schema, mlt and expansions resolved once); callbacks (range sources, the sorter, the aggregation spy) by `name()` + `serialize()`, rebuilt from fixed prototypes; statistics as `IndexStatistics`; answers: hits with keys, estimate, top, the spy's `serialize_results()`, and each hit's document (data and the id and version slots) read from the same pinned snapshot that searched |
  | Merge | `engine::Merge` (rank by key, weight, id; collapse again; estimates summed; top = heaviest) and `merge_results` for aggregations: what `search_batched` does over local batches, so a fan-out equals one node over the same shards. Hit ids number over all shards (`(d-1)*total+position+1`); documents follow their hit through the merge |
  | Deadlines | each ask `FanoutOptions::attempt` (30 s) from when sent; the RPC call carries it |
  | Partial failure | a failed ask moves its shards to their next replica once per round; a second failure names the shard in `_shards.failed` (index, shard, node, reason), the answer 200 with `_shards` {total, successful, failed}; `_shards` appears only on a partial answer, so a whole one is byte-for-byte a single node's. A request error (`errc::syntax`, a bad DSL) is 400 from the coordinator |
  | `?volatile` | the part opens as the view does (writable, linearizable): a follower asked first refuses and the shard moves to its next replica |
- Built (Xapiand:2bbd20a5d; not compiled before the iteration): `cluster::fan_out` and `PoolParts`
  (src/cluster/search_host.*, built into XAPIAND_OBJ), the seam `SearchParts`/`Asked` (src/cluster/search_parts.h),
  `Server::set_searches/ask/up`, node.cc serving `stats` and `search_partial`; `cluster::search` carries each part's
  index names and hands documents on through the merge (`FanoutResult::documents`); `DatabaseHandler::match` fans out
  in an open cluster (`fanned`, `hit_documents`); search_view reads fanned documents, both views add `_shards` on a
  partial answer. Doc: docs/mechanisms/distributed-search.md "The RPC binding" (Xapiand:2103087ba).
- Tests: `cluster_process_fanout` (3 nodes + a closed cluster of one; `fan1` 5 x 1, `fan2` 5 x 2; 40 docs written in
  one order on both; sorted, relevance, window, partial, descending, two counts, every aggregation kind twice, from
  each node, by value); test_search checks each merged hit's document is its shard's.
- Mutant (fails-without, home repo ref): mutant/xapiand/cluster-r73-drop-shard = Xapiand:4fed9f575 (the fan-out
  skips each multi-shard index's last shard): `cluster_process_fanout` must FAIL there.
- A15's two survivors, read:
  - ready-point-once (96a024 passed): not equivalent. A POST whose issued id exists retries with the next id up to
    CONFLICT_RETRIES (10, handler.cc:100), so a returning leader with a stale counter skipped the ids others issued in
    silent conflicts: round 71's run had 5 ids between node2's terms 2 and 5 (ids 7-11), under the 10 retries, and
    answered 12 as the right code does. Fix Xapiand:412ec3c14: 15 writes while a node is away; the mutant's first
    write then runs out of retries and answers 409 ("every answer is a 201 ..." FAILs).
  - ready-read-once (3eee85 passed): equivalent in outcome. The mutant raises NotLeader when the lead came or moved
    during the read instead of reading again. At the open that NotLeader is caught and the ready point is owed to
    `ensure_ready`, the path every replica that starts leading after its open takes; every consumer of its effects
    (an issued id, a written read, an open chunked command) calls `ensure_ready` first (round 71's class), which
    runs the ready point in full. Inside `ensure_ready` the NotLeader reaches the write as a retryable refusal (503
    with Retry-After, or a redirect to this node) and changes nothing. Its only effect is availability in that race:
    no id, document or state differs, so no value check can fail; killing it needs a fault seam that finishes an
    election inside `read_applied`, which no test host has.
- Lead's row (Detent's review, quest Xapiand:8e8327d35), read, not built: the catalog's commit chore is NOT routed by
  round 70's GroupChores. `h.commit` (pool.cc:835) -> `commit_blocking` (shard.cc:533) -> `do_commit` (shard.cc:689)
  -> `eng.commit` with the group open; GroupChores (shard.cc:499) only moves where the engine's chores run. The
  request path already orders it (`commit`, shard.cc:618: `group_ ? commit_group() : do_commit()`). Two findings
  that make it more than a one-line route: (1) `test_the_catalogs_commit_keeps_a_freed_volume_owed`
  (test_pool.cc:3087) asserts the bare engine commit as the design (x-pool D7: the catalog's commit unlinks no freed
  volume, the next request's checkpoint does); routing through `commit_group` flips it. (2) A SIGKILL test cannot
  fail without the fix: the page cache keeps an unflushed journal row; the crash test needs a power-loss cut (faultlab's
  sync fault, as `test_the_id_counter_persists_replays_and_advances`, or harness/power_loss_check.sh). Plan, next
  contributor: route `commit_blocking` through `commit_group` when `group_` is open (under its try-locked turn,
  sync_wait on the worker as now); rewrite test 3087 to assert the chore's checkpoint unlinks the volume; the crash
  test: LOGGED group, writes, `commit_blocking`, then a faultlab cut dropping unsynced journal bytes, reopen: every
  acknowledged document reads back and the open is not refused; it must fail at the bare commit. Not folded into
  this round's chain: I stopped at my context budget (see State).
- Iteration ~/.scratch/xapiand/cluster-r73/iter.sh (cluster_search_*, fanout x2, multishard, checklist 3), slot
  xapiand-cluster-r72: job 261208-231020-7cb84c at Xapiand:2bbd20a5d.
- Iterations: 7cb84c and f70c4c/7de4f9 stopped at handler.cc: `SHA256` hidden by OpenSSL's function (sha.h) once
  handler.cc reached cluster/server.h, then cluster/search_host.h (rpc.h). Fixes Xapiand:9a31d7f6c (`cluster::open`
  instead of `Server::port` in handler.cc) and Xapiand:d0b5cfc58 (fan_out.h: the declarations the handler and views
  call, engine and std types only). With `-k 0` (7de4f9) handler.cc was the only object that failed; nothing linked
  or ran yet. Iteration 3: 261208-233741-4115d1 at Xapiand:d0b5cfc58 (logs ~/.scratch/xapiand/cluster-r73/it3).
- Rulings I made (73): (1) the wire carries the prepared engine query, not the DSL (one query at every node; the DSL
  shape rpc_methods.h's StatsRequest/SearchRequest/SearchAnswer/CountAnswer describe is unused and goes next round
  with A5's round-trip rows moved onto search_host's encoding). (2) Documents ride the part's answer (parts x window
  reads) instead of a fetch round; recorded under "Not yet" in distributed-search.md. (3) `_shards` only on a partial
  answer, so a whole one equals one node's byte for byte. (4) An open cluster always fans out, its own shards in
  process; a closed cluster of one keeps `search_batched`. (5) A part opens `index/.__k` by path from the record's
  shard number and does not check the opened shard's group id against the part's (an index dropped and recreated
  between the shard read and the part is the window). (6) ready-read-once is equivalent in outcome (Doing 73).

2026-12-08 (72, contributor 71: R-P1, multi-shard document routing; B38 steps 2-3).
- Routing table (built this round; no contradiction with a recorded decision: R-P2b gives the schema, D8/A2 the
  hops, R-P1's interim 503 goes). "Routed" = the index has a root record at this node (`Server::shards` non-empty:
  a cluster with its port open); a cluster of one, a node-local index and a single node answer no record and keep
  today's paths unchanged. n = the record's shard count; self = `Server::node()`.

  | Request | Shard, chosen at the receiving node | Goes to | Reads at the serving node |
  |---|---|---|---|
  | PUT/PATCH/UPDATE/UPSERT/DELETE /i/id | `id_shard(term, n)`, term = `get_prefixed_term_id(id)` by the record's schema `_id` type (R-P2b, SchemasLRU; no shard opened); `&docid`: `(docid-1) % n` | that shard's leader: in place when self is its lone voter, else `route_write` (one forward with a fresh hint, at most two with a stale one, the receiving node following the redirect; 503 + Retry-After under no quorum or a second miss) | `written_key` in that shard only: a miss there is a miss |
  | GET/HEAD /i/id | same | in place at a holder of that shard (prefix read), else its leader | `find_key` in that shard only |
  | POST /i/ (no id) | a shard self is the lone voter of, else the next in turn (process counter) | that shard's leader | `least_used_shard` over the shards whose replicas include self; a follower's NotLeader skips it; none led: the NotLeader (a redirect) |
  | RESTORE /i/ | per object, as the rows above; the batch split per shard | each part relayed to its shard's leader as RESTORE with a msgpack body; items merged back in input order, counts summed | DocIndexer placement in the routed shard only (no second pass) |
  | miss scan (`find_docid_term`, DocIndexer's second pass) | | | none when routed; unchanged with no record |
  | `least_used_shard` | | | only shards whose replicas include self; unchanged with no record |
  | index views (GET/PUT/UPDATE /i/) | the first shard, as today | its leader / a holder | unchanged |
  | a shard path /i.__k/id | the named shard (one endpoint) | served here, not routed (as today): a node without it answers 503 | that shard |
  | streamed blob PUT (body_stream) | | served here, not routed (B38 step 6, streamed forward_write) | unchanged |
- Built (Xapiand:d84dc1747, aa35ee82a; not compiled before the iteration job): `document_shard` and
  `routed_elsewhere(request, recorded, shard)` (src/server/search_views.cc), the views set
  `DatabaseHandler::routed_shard`; `find_docid_term` reads one shard when routed, `least_used_shard` answers the
  routed shard (no floor: buckets are per shard), DocIndexer drops its second pass, new ids minted through
  `mint_seq` (Schema::index's `seq % n`) in the routed shard (src/database/handler.*). The relay carries its group
  (`X-Xapiand-Group`, set only by HttpRelay; `relayed_group`, src/server/http_relay.*). RESTORE: `restore_routed`
  splits each batch per shard, relays a MessagePack array per part (a lone-voter part through `http_relay->serve`
  in process), merges counts and items. Doc: docs/mechanisms/shard-groups.md "Where the HTTP side routes".
- Test `cluster_process_multishard` (Xapiand:d84dc1747, d32aa256c): 3 nodes, `ms_default` (implicit 5 x 1) and
  `ms_copies` (5 shards, 1 replica); each node lacks some shard (markers); 30 PUTs over the 3 nodes, a POST at each,
  UPDATE at node3, DELETE at node2, RESTORE of 12 (10 ids, 2 new) at node1; every node reads every doc by value, d2
  404, and a search at each counts 44.
- Mutant (fails-without, made, refs in the home repo): mutant/xapiand/cluster-r72-one-shard-route = Xapiand:1bd48bd53
  (routed_elsewhere refuses `recorded.size() != 1`); `cluster_process_multishard` must FAIL there.
- Iteration ~/.scratch/xapiand/cluster-r72/iter.sh (multishard x3, checklist 3 and 5 on the ASSERTS build,
  test_pool, test_node, ready_term x4, routing x12), slot xapiand-cluster-r72 (not the quest's, where round 71's
  chain is queued): job 261208-220016-f37b59 at Xapiand:aa35ee82a.
- Iteration 261208-220016-f37b59 at Xapiand:aa35ee82a (logs ~/.scratch/xapiand/cluster-r72/it1): builds;
  test_pool, test_node pass; ready_term 0 of 4, routing 0 of 12 failed. Checklist at 3 and 5 (ASSERTS build): read
  and failover now pass (red since Dec 1); search, aggregations and replay's counts fail: search/count do not fan out
  across nodes (no HTTP caller of `cluster::search`, B38 step 6), so a node counts the shards it holds (replay's
  reads by id pass). multishard 3 of 3 failed on (a) RESTORE: a relayed part's closing commit
  (`DocIndexer::commit` -> `DatabaseHandler::commit`) pinned every shard, refused "placed on other nodes": fix
  Xapiand:5936beea9 commits the routed shard only; (b) my test: it retried RESTORE (new docs written again), assumed
  every node lacks a shard at 2 copies, and counted by search (B38 step 6): fixed in 5936beea9. PUT, POST, UPDATE,
  DELETE and every read by id at every node passed.
- Iteration 2 261208-223624-e35a00 at Xapiand:5936beea9 (multishard x3, checklist 3; logs it2). Mutant regenerated:
  mutant/xapiand/cluster-r72-one-shard-route = Xapiand:91a374876.
- Iteration 2 261208-223624-e35a00 at Xapiand:5936beea9: multishard 0 of 3 failed; checklist at 3: membership, read,
  failover, history pass; search, aggregations, replay's counts fail (B38 step 6, Next).
- Round 71's chain at Xapiand:87e8690b7 (read): build, routing (failover: "it lands 2.20s after the SIGTERM, within
  10s"), placement, S7, ready_term, schema rows done exit 0; crash loop routing 0 of 20 failed (bc45ce); mutants t5
  and t6 killed (exit 8). Not killed: ready-point-once 261208-213841-96a024 (cluster_process_ready_term passed at the
  mutant) and ready-read-once 261208-213842-3eee85 (test_pool id_counter 40 runs, 0 failed): A15's two controls show
  no FAIL line. Not this round's code (the ready point); for the lead.
- Evidence chain at Xapiand:d4f64d8b8 (code 5936beea9), one call: build 261208-224954-b72ead; routing A2
  261208-224958-d70a1f; multishard A2 261208-225002-3a23f0; placement A6 261208-225007-469cd0; S7 A12
  261208-225011-c22bcc; ready_term A15 261208-225016-a67b18; schema A2 261208-225021-d16965; crash loop A2 (routing
  x20, 2 at once, ~/.scratch/xapiand/cluster-r72/crash) 261208-225026-1d2135; fails-without A2 (multishard at
  Xapiand:91a374876, --fresh) 261208-225031-151d85; gates `campaign verify cluster --for A1 --fresh`: cluster
  261208-225035-f0b962 (expected red on search/aggregations/replay counts until B38 step 6), no-walk
  261208-225036-4a3d5c.
- Rulings I made (72): (1) a routed index's miss is a miss: every write places by id_shard (new ids in the router's
  shard), and a written read at a follower raises NotLeader, so no scan; a document written through a shard path is
  read through it. (2) A POST's shard is the router's (lone voter here, else round-robin), not the least used: a
  load read needs every shard's leader. (3) The relayed group rides a header only HttpRelay sets (search_views.h,
  where Request lives, is outside the file set). (4) mint_seq instead of a Schema::index change (schema/ is
  outside the file set). (5) A RESTORE part per shard and batch commits at its leader; one per batch, not per stream.

2026-12-08 (71, contributor 70: test_node's two round-70 failures, one cause).
- Iteration 261208-192450-15833d (r70, Xapiand:739cf21c7): routing 0 of 12, ready_term 0 of 4, test_pool pass;
  test_node fails `test_an_autocommit_during_the_shutdown_drain_runs_on_the_control_loop` (1413-1421) and
  `test_ack_none_answers_at_placement_and_linearizable_reads_wait_for_it` (3952-3962).
- Cause (both): each test holds the group's chore (`SchedulerHold` on `groups()->chore(group)`, test_node.cc:1381
  and `hold_apply` 3915) to hold the apply, then PUTs by id at ack=none expecting 202 at placement. The PUT's
  `find_docid_term(written)` (handler.cc:1960) -> `Shard::written_key` (shard.cc:1229, r70) took the turn and then
  `outside_view` -> `GroupChores::within` -> `schedule_on{chore}`: queued behind the held item on the chore thread,
  so the HTTP worker's request task waits on the chore until release. The client's 10 s recv timeout ends it:
  test 1's `http_call` returns "" -> child exit 9 before SHUTDOWN_AT (no stop lines, not 75); test 2 status 0.
  Not a missing owner: GroupChores is on from `group_chores_on` (shard.cc:373, after `open_blocking`) to
  `group_chores_off` (close_group's guard, shard.cc:482; refuse_opened_group, 466); the Chore threads outlive every
  group (`cluster_groups.reset()` after `database_pool.reset()`, manager.cc:1590-1596; abandoned stops `_Exit`).
- Model: written reads are a write's own reads, prepare's row, not the chore's: at a leader past its ready point
  the turn is the index's one writer once caught up (take_turn's caught_up for ack=none; quorum awaited in turn), so
  the holder reads and placement never queues behind applies/syncs (D4). Class swept (a write's reads outside a
  view): written_key, written_load, written_keys now `ensure_ready` in the turn then read inline (NotLeader at a
  replica that does not lead, before reading: a follower's written read was stale and could place an id on two
  shards); restore_slice's prepare chores read `written_key` (shard.cc:1389) before any ensure_ready: now
  ensure_ready after its take_turn. Engine chores (refresh, reclaim, commit, check, transactions) and settle_merges
  stay on the group's chore (any replica runs them). Doc table updated (journal-durability.md).
- Fix Xapiand:2b5464162. Test `test_a_leaders_written_reads_run_in_its_turn` (test_pool): a lease-free hold keeps the
  chore busy; written_key/written_load/written_keys answer by value meanwhile (fails at Xapiand:739cf21c7: they wait).
  `test_a_group_index_is_used_on_its_chore` keeps its refresh, settle_merges and check rows.
- Iteration: ~/.scratch/xapiand/cluster-r71/iter.sh (adds the new test), job in State.
- Iteration 261208-200645-6ede8b at Xapiand:1438ca74b green (lead): test_node, test_pool 100%, ready_term 0 of 4,
  routing 0 of 12.
- Jobs, the one chain at Xapiand:87e8690b7: build 261208-205625-7cbef9; routing A2 261208-205636-8f2ec1 (verbose:
  record the failover line); placement A6 261208-205639-8a5af3; S7 A12 261208-205641-d4a35a; ready_term A15
  261208-205643-dcf2f2; schema rows A2 261208-205646-9e4b15; crash loop A2 (routing x20, 2 at once, logs under
  ~/.scratch/xapiand/cluster-r71/crash) 261208-205659-cd8238. Mutants --fails-without A15 (each needs a FAIL line or
  crash in its log): ready-point-once 261208-205648-163837, ready-read-once 261208-205651-2bb52b, t5-root-at-1
  261208-205654-528406, t6-node-owned-host 261208-205656-9c038d; --fresh at their commits: r70 group-chores-off
  (Xapiand:03334db4d) 261208-205708-fc5e11, r70 chore-may-not-block (Xapiand:66c21bc6f) 261208-205711-f02e84, r71
  written-on-chore (mutant/xapiand/cluster-r71-written-on-chore) 261208-205714-caa18c. `campaign verify cluster
  --for A1`: cluster 261208-205720-88108e, no-walk 261208-205721-a8abab.
- Chain refused (lead): every dependent exited 125 "slot moved" (verify's no-walk a8abab stamped the slot between
  the build and them). The three --fresh mutants ran and killed: fc5e11 exit 1 (test_pool.cc:702-703 FAILs, 7 of 20),
  f02e84 exit 134 (check_may_block abort in WorkGroup::wait on the Chore thread), caa18c exit 1 (test_pool.cc:755
  FAILs: "written_keys: waited behind the chore"). Rerun in one call at Xapiand:87e8690b7 (gates left out, so none
  stamps the slot inside the chain): build 261208-213838-8466c5; routing 213839-9cbbaa; placement 213840-620f9e;
  S7 213840-c75f12; ready_term 213840-42b485; schema 213841-b3a968; ready-point-once 213841-96a024; ready-read-once
  213842-3eee85; t5 213842-514af6; t6 213842-89d411; crash loop 213843-bc45ce.
- A1 gate `cluster` 261208-205720-88108e red (as at every run since Dec 1: 66cbde, 35f8d5, aada64): node1 answers
  PUT /cluster_probe/1 with 503 from `DatabasePool::found` (pool.cc:1076, "placed ... on other nodes, and writes are
  not routed to them yet"); search, failover write and the 40-PUT replay cascade from it. Why: the checklist's index
  has the default shard count (5) and 3 nodes, so node1 votes in only some shards; `routed_elsewhere`
  (search_views.cc:944) routes only a one-shard index ("a multi-shard index's document shard needs its schema"), so
  the PUT is served at node1, whose `find_docid_term(written)` (handler.cc:1945-1960) pins the routed shard then, on a
  miss, every other shard in order: pinning `.__2`, which node1 does not vote in, opens it and `found` refuses. The
  routing tests pass because their indexes have one shard. This is R-P1 (B38 steps 2-3), not a round-71 regression.

2026-12-08 (70, contributor 69: probe 2's two aborts, root-caused and fixed at Xapiand:739cf21c7).
- A (both ready_term runs): `engine::check_may_block` (src/engine/sync.cc:68) aborts in `WorkGroup::wait` (the
  work pool's block guard, src/database/pool.cc:863) <- strata `work_pool_executor::work_group::cancel`
  (work_pool_executor.hh:112) <- `basic_index::abandon_merges` (index_merge.hh:418) <- `install`
  (index_checkpoint.hh:45) <- `group::adopt` (group.hh:1310) <- `activate_image`, on a `cluster::Groups::Chore`
  thread. Cause: check_may_block exempts no task scheduler's thread but sync_wait's own, and the chore's
  `task::blocking_scheduler` counts as one; yet the chore is strata's device lane (apply syncs there; an install
  must join the merges reading the old segments before it replaces them). Ruled: the chore is wrongly marked
  may-not-block; install waiting there is strata's contract. Fix: src/cluster/groups.cc, each Chore thread holds an
  `engine::BlockingAllowed` for its life, as the work pool's workers are exempt (`!worker`).
- B (routing run8, node4): the group's apply `ix_->apply` -> `lease_scope` (owner.hh:137) breaks on the Chore
  thread right after `GET /routed/doc2`. The other holder: the GET's `ShardEndpoint::fresh` (src/database/pool.cc,
  take_turn then `engine_->refresh()`) -> `engine::strata::Shard::refresh` (src/engine/strata/shard.cc:1504,
  `chores_->run(query, core.refresh())`) -> `index->refresh()`'s `writer_scope` on an `IndexChores` work pool
  worker. Cause: journal-durability.md's "Who writes the index" assumed the turn holds off every apply; at a replica
  that does not lead, the leader's entries apply on the chore in no turn. Same class (an index use outside a view
  that the turn does not order against a replica's apply): every engine chore (refresh, reclaim, commit, check,
  transactions), `settle_merges` (check_in, commit), and the turn's lease-less reads `written_key`/`written_count`.
  Fix: `GroupChores` (src/database/shard_group.h) runs each on the group's chore (`Groups::chore(group)`, the
  scheduler the host gave the strata group; strata's `on_chore` is private and `read_applied` is the leader's
  quorum barrier, so neither serves a follower); `ShardEndpoint::index_chores()`/`outside_view()`; switched on after
  the group's open, back to IndexChores at its close (close_group, refuse_opened_group). No strata change.
- Lifecycle (who touches a group's index, docs/mechanisms/journal-durability.md "Who writes the index"):

  | Use | Thread | Lease / turn |
  |---|---|---|
  | apply, install, checkpoint (capture, sync_and_commit, on_checkpoint), open's catch-up, close's checkpoint | group chore | lease_scope inside each strata call; items one at a time, no lease across a suspension |
  | refresh (read), reclaim, commit, check, transactions, settle_merges, written_key, written_count | group chore via GroupChores, awaited in the turn | lease_scope (or none for reads) between the chore's items; turn among host users |
  | prepare | turn holder | turn + ready point: only at a leader, whose applies are its own awaited proposals |
  | turn-end check-in; catalog commit, demotion, wake | turn holder; catalog worker | chore_scope: lease only when free, the apply waits |
  | merge | work pool worker | no lease (off_owner_scope); published by a refresh or check-in |
  | index close | IndexChores, after the group's close | no pin |

- Tests (tests/test_pool.cc): `test_a_group_index_is_used_on_its_chore` holds the group's chore with the write lease
  (a stand-in apply) and runs a read's refresh, written_key, written_load, settle_merges and the integrity check:
  each must wait behind it, break no lease (off_owner_changes, abort off) and answer by value. Without the fix the
  refresh, settle_merges' commit-free path, the reads and the check run on another thread at once: deterministic,
  not a rate. `test_a_group_chore_may_wait_for_work` waits on a WorkGroup on the chore: without the fix an
  ASSERTS build aborts at sync.cc:68.
- Next: read 261208-192450-15833d; if green, State "ready for review" and the chain once (below, Next).

2026-12-08 (69, contributor 68: the stop's overrun, node1's crash, ready_term option a).
- Iteration 261208-144126-12512a at Xapiand:8982c2e58 (logs read): test_pool, loaded id_counter 0 of 40, every
  cluster_server_* incl. reachable, grown_schema, single/three/saved_removed, shard_map, async_check 0 unclassified
  pass. Fails: test_node's two stop bounds (2829 ms, 2993 ms vs 2000 + 800); routing 2 of 4.
- (1) The stop's overrun, from the failing logs: SHUTDOWN_AT to "Stop 1" is 0.84 s and 1.00 s, and the registry's
  abandon comes exactly one bound after that point, not after SHUTDOWN_AT: join() starts its deadline after the
  loop ends and `cluster_server->stop()` returns, so whatever those take is outside the bound. Which of them takes
  ~1 s: probe 8ecd62 (PROBE lines at break_loop, loop end, join entry, control/swap/node stopped).
- (2) Routing: both failures are node1 dying, not routing: `Assertion failed: (!abort_on_owner_break()...)`,
  owner.hh:55 (strata's ownership check, an ASSERTS build aborts) on node1's first GET of /routed/doc1 or doc3 after
  writes, in 2 of 4 runs here (run1 traceback RemoteDisconnected, run2 "node1 stops on SIGTERM": it was already
  dead) and run3 ("node5 joins after the create": its seed node1 refused connections). Probe 2962ca (round 67b's
  code): node1.log holds the same assertion in 6 of 8 runs. Round 67b's "node2 refused connections" and
  ready-point-once's ConnectionRefused (db7d2b) look like the same death. Which check: the probe's SIGABRT handler
  prints the aborting thread's backtrace, symbolized by atos in the job.
- (3) ready_term, option a (lead, a5bbdf111), Xapiand:3b259b401: each POST carries a marker; answers 201, 503 +
  Retry-After, 504 `aborted`, client timeout only; the leader reads every stored document by value: no marker
  twice, each 201's id holds its write, no 503's write stored; a refused connection is an answer no case allows,
  and every node must run after the rounds (ready-point-once's mutant gets a FAIL line, not a traceback).
- (1) fix, Xapiand:ba5d91323: the first stop asked (shutdown_impl's `now`, or the moment an asap shutdown breaks
  the loop) is recorded; join()'s deadline counts from it, so the loop's end and `cluster_server->stop()` fall
  inside the bound. Iteration e95cff checks it; the probe's PROBE lines say which step took the ~1 s (a control
  loop busy when the async shutdown is posted, or the cluster's stop): if it is Node::stop, its drains get the
  deadline too.
- Results (lead, e95cff at Xapiand:ba5d91323): test_node passed (the anchor works). Probe 8ecd62's timeline (10 stops,
  alone and beside routing): the loop ends and join() starts at SHUTDOWN_AT's millisecond; `control->stop()` is
  instant; `Node::stop` (cluster/node.cc: transport drains, two loop round trips) takes 115-153 ms here; the
  abandon comes exactly one bound after "cluster stopped". So the overrun was the cluster's stop outside the
  bound, ~0.1 s idle and 0.84-1.0 s under the iteration's ctest -j2 load: cause shown, fix ba5d91323. Node::stop
  itself has no deadline (its drains wait up to 10 s each): a stop whose cluster stop alone passes the bound would
  still overrun; not seen, noted.
- e95cff's other two exits: ready_term run0 was my test's bug (the marker map `landed` shadowed by the rounds'
  `landed = write(...)`: TypeError), fixed as `issued` in Xapiand:f6584d3f4; routing run3 was node2 aborting on
  the same owner.hh:55 check at its first GET /routed/doc1 after the writes (a holder, not only node1). The loops
  counted only FAIL lines: harness/cluster/process_loop.sh (the routing loop, committed) and loaded.sh now count
  every non-zero exit and name it with the node logs' aborts (f6584d3f4).
- Hypothesis for the abort (unproven until 6efcfc's backtrace): a holder's read runs `ShardEndpoint::fresh` ->
  strata `Shard::refresh` -> `core.refresh()` -> `index->refresh()` under the endpoint's turn on the catalog's
  chore, while the group applies entries on its own chore (`strata::group::write` -> `ix_->apply`, which takes the
  write lease). The turn does not exclude the group's apply, so two threads take the lease: owner.hh's "a writer
  call while another thread holds the index's write lease" (whichever comes second). `applied_by_group` marks the
  engine dirty, so the first read after writes refreshes: the pattern seen (first GET after writes, ~1 in 2-4 runs).
  Candidate fix if the backtrace confirms: a group-hosted endpoint refreshes where the group's owner duties run (a
  strata::group entry point that runs `fn` on its chore without the read barrier, read_applied minus the quorum
  probe; strata is not in this file set: ask the lead), or the refresh takes a `strata::chore_scope` (the lease
  only when free, never waiting; the group's lease_scope then waits for it) and retries when the group holds it.
- Next: read 6efcfc (its log ends with "== backtrace <node log>", the assertion context and atos frames); if the
  frames show the refresh vs apply race, write the fix with a test that fails without it (a group-hosted endpoint,
  applies driven while a read refreshes; abort_on_owner_break off and off_owner_changes counted, as
  test_engine_host.cc:419 does), run it as a mutant; if they show another check, root-cause that one. Then
  iterate (test_node, ready_term x2, routing x8 via process_loop.sh), State "ready for review" and the chain once
  (build; routing verbose; placement, S7, ready_term, schema rows; the mutants not killed incl. ready-point-once;
  ready-read-once; the crash loop: harness/cluster/process_loop.sh KEEP 20 2 routing, light, logs kept).
- Was Next: read 8ecd62's symbolized backtrace (node*.log PROBE-LOAD .. PROBE-END, atos lines after) and fix node1's
  ownership break with a test; read e95cff (test_node's two stop rows; ready_term by value; routing 4 runs);
  iterate until green, then State "ready for review" and the chain once (build; routing verbose; placement, S7,
  ready_term, schema rows; mutants not yet killed incl. ready-point-once; ready-read-once; crash loop >= 20 routing
  runs light with logs kept).

2026-12-08 (68, contributor 67: the four round-67b failures).
- Round 67b's chain at Xapiand:8f20aec7d, mutants checked by log: FAIL lines in key-without-group fb740f,
  schemas-unmoved 019739 (6 FAILs), default-link-moved 4e6c43, count-only-warned bad731, shards-read-twice 566ad1,
  put-replaces-record 5f5ac1, lt4-drops-tail 967d9e, c2-start-stops f0c43e (and record-bypassed 2a18b9,
  conflict-as-applied fc0584, stale-base-kept ac0d4c per the lead). Not killed: ready-point-once db7d2b (a
  ConnectionRefused traceback at round 1, no FAIL line): rerun in the chain. t5, t6, measure still queued.
- (1) S7 / async_check (261208-131741-37e996), Xapiand:9fc9dc0e2. The grow is a task: `SchemaMoves::run` puts the
  move on the pool's loop (a detached task the shutdown drains before the pool goes); `hold()` awaits the drain of
  the saves in flight (the last save ending while holding requests the hold's sleep token, a heap cancel_source
  owned by whoever exchanges it out; bound DB_TIMEOUT + 5 s); `attributes()` awaits `metadata_attributes`;
  `ShardMap::paths` (new, async, nullopt on no answer; `indexes` uses it) replaces the blocking `index_paths`; the
  port opens on the socket's thread when the task ends (`grown`), and token creates during it join its answer
  (`growing`, socket-thread only). No mutex: `schema_moves` is atomic. `blocking()` returns to membership_root.cc
  (its only user; its row stays 3). SchemasLRU: round 66 added three lock sites (27 -> 30, the record cache): named
  `record_lk` with their own row (O(1) LRU sections, no await under them). The hold's awaited sleep has a row
  (holds no thread). Local async_check: 0 unclassified, no errors, no shrunk rows. Mutant schemas-unmoved now turns
  each record's replace off (`if (true)` on the equal-attributes skip): rerun in the chain.
- (2) ready_term (261208-131745-842b7b): the four 504s are `aborted` (lane `connection_aborted`: the call was queued
  on the connection to the stopped leader when the node-pair detector ended it). None applied: ids 1-9, one per
  201. R cannot tell "before acceptance" from "after" for an aborted call (no message from T can say "not
  proposed"; one lost with the connection looks the same), so the code stays 504; routed-write.md's table names
  the rows (Xapiand:b4695560d). Blocked on the lead (Blocked on, round 68).
- (3) routing node5 (261208-131733-04d132), Xapiand:ebca823dd. Cause (code and the job's logs; -vvv probe
  261208-144124-2962ca at the old code to confirm): node5 is in no group with node1, so no Control link end reports
  it; reachability relied on node5's standing leaving up, but `Membership::missed` already forgets the leader and
  asks the next member, which names the new root leader in a keepalive or two, so node5's standing never left up
  (its log: no change for 23 s) and, had it, the hook named leader 0. node5 kept node1 reachable and both reads
  waited the forward's 30 s deadline ("Request took too long! ~30002ms"). Fix: `on_leader_asked(leader, answered)`
  on every keepalive to the root leader: a miss makes it unreachable, an answer reachable; the standing no longer
  feeds the router. Row `cluster_server_reachable` (node1 alone hosts the root; nodes 2, 3 in no group with it: 1
  unreachable within 3 s of its stop, reachable within 5 s of its restart); without the fix nothing marks it.
- (4) placement test_pool (261208-131737-b35b40), Xapiand:8982c2e58. Probes: head 261208-142907-c523f1 29 of 40
  runs failed (`high >= 2`, four lanes); master's merge base 261208-142915-896e35 0 of 40. The branch's
  `read_caught_up` (801ca9018) sampled the lead before the read and counted a lone voter's election finishing
  under it as a moved lead: the open skipped its ready point, id counter 0. Fix: read again in the term it leads
  (at most 3 reads); `ready_at` clears its outputs. `harness/cluster/loaded.sh` runs a case in lanes; mutant
  ready-read-once.
- Next: read 2962ca's node5 log (the route's target, no gone report); 12512a must pass (test_node, test_pool +
  loaded 4x10, cluster_server_* incl. reachable, grown_schema, single/three/saved_removed, shard_map, async_check,
  routing x4 -vvv); then the lead's crash loop and the chain (build; routing verbose; placement; S7; ready_term
  once unblocked; schema rows; mutants ready-point-once, schemas-unmoved, ready-read-once, t5, t6 with FAIL lines;
  reachable's fails-without as a mutant job).
- Rulings I made (68): the move runs on the pool's loop, not the root's chore (the shutdown drains pool tasks;
  nothing drains a chore's); the blocking runner goes back to its one user instead of keeping blocking.h; the
  record cache's lock sites are named to get their row; a keepalive miss (one interval) marks the root leader
  unreachable (cheap: a redirect is still followed and the next answer restores it).

2026-12-08 (67b, contributor 66: the schema record's lost fields, the index views at a non-holder, routing).
- (1) Cause of the lost fields, attribution 261208-122259-e94429 at Xapiand:ac8ebe08a (round 66 alone): the same 9
  FAILs (every node reads only the last PUT's field; the type race 204/204), so round 66's, not round 67's. Not a
  stale stamp: a single node saves a schema change into its default schema document `.xapiand/indexes/<path>` with
  a document update (`save_shared`, `MsgPack::update`, a merge), while `record_schema` replaced the record's
  attributes with the change whole. A PUT's `Schema::write` names only its fields, so each PUT dropped the others,
  applied at the current stamp. Single-node probe (the ac8ebe08a binary, ~/.scratch/xapiand/cluster-r67/single):
  PUT {a}, PUT {f1}, PUT {f2} keeps a, f1, f2; PUT {c: integer} then PUT {c: text} is 204, 204 and c is text;
  UPDATE {c: integer} over text is 400. Fix Xapiand:42a58866f: the change merges into the schema at the stamp
  (nothing changed: no replace); a link replaces whole; the root answers applied only for `accepted` (skipped was
  unreachable there). schema-record.md: "What a change writes" and "The stamp" (table: create, replace at/away
  from the stamp, repair, delete, re-create; the five readers and writers checked against it). Unit
  `test_a_cluster_schema_put_keeps_the_records_other_fields`; mutant put-replaces-record. The process row's type
  race is UPDATE now (a single node's PUT retypes with 204; UPDATE's merge is the 400).
- (2) grown_schema, Xapiand:6efe9b09c: a node holding none of an index's shards has no `.xapiand/indexes` entry and
  no replica to open, so GET /g/ answered no schema and a schema PUT answered 503 at its reopen (after replacing the
  record). The index views (GET, PUT/UPDATE of the index) route as the document views do, by the first shard
  (`routed_elsewhere(..., whole_index)`); shard-groups.md "Where the HTTP side routes".
- (3) routing, head probe 261208-122424-c195fa at Xapiand:c25ea5e96 (sequential, logs kept in
  ~/.scratch/xapiand/cluster-r67/head-c25ea5e96): node2 did not crash this time; 53 ok, 1 FAIL: "node5 reads doc2
  back (0: timeout)" after node1's SIGTERM, and node5 then hung at shutdown ("HTTP is busy"): a routed read at a
  non-holder that never ends. Round 65's routing passed that row (261208-084847-68c6d4). The node logs had no -v:
  Xapiand:652f7520a adds CLUSTER_PROCESS_ARGS; iteration 261208-123946-71069d runs routing three times at -vvv.
- Iteration 261208-123946-71069d at Xapiand:652f7520a: test_node passed; schema_record OK (every row, the root-asks
  row included); grown_schema OK; routing OK three times at -vvv (failover 2.00, 1.14, 0.92 s; node5 reads doc2 each
  time). Neither the crash of 261208-113921-51fe9e (node2, routing run beside schema_record under ctest -j2) nor the
  node5 read timeout of 261208-122424-c195fa reproduced in these three runs: not root-caused, no fix claimed; the
  chain's routing job is the next look (logs kept on failure only).
- Xapiand:5daf81598: the root-asks row names each node's asks and whole drops by reason. Xapiand:8f20aec7d: with the
  merge, the stale-base check is load-bearing for a type given first (fields alone merge anyway), so
  `test_a_cluster_schema_change_read_before_the_record_moved_merges_again` races that: 400, the record keeps text.
  Iteration 261208-131704-b71eae (test_node, schema_record) at it.
- Next: the chain above (build after the iteration; routing A2 verbose: record the failover line; placement A6; S7 A12;
  ready_term A15; schema_record + grown_schema + test_index_delete_node A2; 14 mutants --fails-without (each counts
  only with a failed test in its log); measure_schema_commit, no --for). If routing fails again (node crash or the
  node5 read timeout), rerun the probe with CLUSTER_PROCESS_KEEP=1 CLUSTER_PROCESS_ARGS=-vvv and read the node log.
- Rulings I made (67b): a cluster schema change is saved as the single node's default schema document is (merged);
  the type-conflict row uses UPDATE, whose 400 is the single node's; the index views route by the first shard.

2026-12-08 (67, contributor 65: the lead's growing-from-one ruling and the owed rows).
- Build 261208-112543-081739 at Xapiand:ac8ebe08a compiled the lead's fix (d34f33400): exit 0.
- A2's fails-without, fresh (msg-745): 261208-105836-2aacb9 at Xapiand:296f1e092 failed as it must (20 FAIL lines).
- (1) Growing from one, Xapiand:b5ea04703 (ruling c348103c1). The first token's `Server::grow` (server.cc): the
  manager's `ClusterSchemas` (now also `cluster::SchemaMoves`) holds metadata schema saves (a writable read answers
  unknown: 503 + Retry-After) and waits for those in flight (counted from their record read: `Record::saving`), then on
  the closed node, which leads the root alone, every recorded index's attributes are replaced at their stamp by
  `SchemasLRU::metadata_attributes` (the default `.xapiand/indexes` link resolved inline, an explicit link as the
  link, the initial schema empty); then the port opens and `release(true)`: never a metadata save of a cluster index
  again. A failed step leaves the port closed and refuses the token (503); the next token moves again. The blocking
  task runner moved to src/cluster/blocking.h (server and root share it). Docs: schema-record.md "Growing from one".
  Row: `cluster_process_grown_schema` (index created and changed alone, two join, every node reads it; a field added
  at node2 lands beside). Unit: `test_metadata_attributes_hold_the_changed_schema`. Mutants: schemas-unmoved,
  default-link-moved.
- (2) Value tests, Xapiand:4d712d9f2: `test_a_stale_shard_count_is_rewritten_from_the_record` (3 saved, record 2:
  reads 2, reloaded 2; `XapiandManager::follow_record` is now a public static seam over `follow_record_impl`);
  routing's single read: a routed write at node5 moves its `xapiand_cluster_shard_reads_total` (new counter,
  Server::shards' reads) by exactly 1. Mutants: count-only-warned, shards-read-twice.
- (3) T5/T6 as harness mutants at the head (Xapiand:3a40f6356), through ctest's 120 s timeout: t5-root-at-1
  (cluster_server_root_id), t6-node-owned-host (cluster_server_first_token). Their old jobs ran mutant commits from
  before the bounded steps (e2f412ddf) and hit the job deadline. lt4-drops-tail and c2-start-stops killed at
  Xapiand:8cc96397c (d4dbae, c61b87: FAIL lines); rerun at the head in the chain.
- (4) `measure_schema_commit` (test_cluster_process.py, not in ctest): 40 timed writes per node adding a field vs none.
- Rulings I made (67): the move runs on the closed node before the port opens, so no joiner can read before it; a
  metadata save racing it is either waited for or refused 503 (Dekker on the save count and the mode, seq_cst). A
  record already holding the metadata's bytes is left. The hold waits at most DB_TIMEOUT + 5 s.
- Iteration 261208-113921-51fe9e at Xapiand:4d712d9f2 (log lines named):
  1. test_node: only `test_metadata_attributes_hold_the_changed_schema`'s "unchanged index: empty" (an index made
     with settings saves a schema that is not the bare initial one); relaxed at Xapiand:9def57d87 (no other field, no
     link). The stale-count row and every R-P2b unit row passed.
  2. routing: the single-read row passed (node5's shard reads 3 -> 4); then node2 refused connections reading doc3
     (log ~line 470: ConnectionRefusedError, no node log printed): node2 likely crashed. Round 65 passed 54/54, so
     the suspect is round 66's R-P2b code or this round's; rerun with CLUSTER_PROCESS_KEEP=1 and read node2.log.
  3. schema_record (round 66's rows, never run before): every node reads only `f_node2` (field `a` and node3's
     field lost); the conflicting-type race answered [204, 204] and `text` won. grown_schema: node1 read a, b after the
     growth (the move works at node1), node2's `_schema` PUT answered 503 "placed on other nodes, not routed" (a
     schema PUT at a node holding no replica is not routed) yet the record became `{c}` alone. Both look like a
     replace applied at a stamp the record had moved past, with the writer's base the initial schema: check the
     root's `replace_attributes` (membership_root.cc:662: `skipped` answered as applied; does strata's
     `replace_attributes` bump the version and refuse an older stamp?) and the version a node's `stamped` returns
     after a create (0 there makes the condition vacuous). Attribution: schema_record at Xapiand:ac8ebe08a (round 66
     alone) as one job.
  4. grown_schema's GET /g/ at node2/node3 (no replica) is not 200; its last row needs a node holding a replica
     (or the schema PUT routed): set the index at rf 3 before the growth is not possible (one node), so read the
     schema at the joined nodes through a path that does not need a local shard, or add replicas after the join.
- Next: fix 3 first (it blocks R-P2b and the growth row), then 2, 4; iterate (`campaign job submit` without --for)
  until test_node, grown_schema, schema_record, routing pass; then State ready for review and the one chain:
  build; routing (A2, verbose failover; includes the single read); placement (A6); S7 (A12); ready_term (A15);
  schema_record + grown_schema + test_index_delete_node (A2); mutants --fails-without: ready-point-once (A15),
  record-bypassed, conflict-as-applied, stale-base-kept, key-without-group, schemas-unmoved, default-link-moved,
  count-only-warned, shards-read-twice (A2), lt4-drops-tail, c2-start-stops, t5-root-at-1, t6-node-owned-host (A15);
  and `python3 tests/cluster/test_cluster_process.py build-ninja/bin/xapiand measure_schema_commit` (light, no --for).
  Not pushed this round (red); push once the round is green.

2026-12-08 (66, contributor 64: R-P2b, the schema in the root's record).
- Round 65's evidence at Xapiand:f379d72c4: routing 261208-084847-68c6d4 passed 54/54 (failover 0.96 s), placement
  261208-084853-7ded08 and S7 261208-084858-cb8c76 passed. Mutants killed, each log a failed test:
  record-founds 261208-084913-578c33, owed-forgotten 261208-084918-c0787a, paths-dropped-whole-y
  261208-084922-8c3eb8, epoch-back-kept 261208-084927-c55f3a, ring-no-floor 261208-084932-7aefa0,
  ring-no-paths-bound 261208-084937-0ab993. ready_term 261208-084904-f8e6e4 failed (log lines 19-35): `PUT /ids/`
  with a positive `_id` answered 503 "does not lead its group" at node1 on every retry (SchemasLRU's local save),
  so the ids stayed UUIDs; ready-point-once 261208-084909-5f9a56 "failed" only on that, not counted.
- R-P2b, Xapiand:1e428d7ff. `SchemasLRU::_update` asks `SchemaRecords::read` first: `local` (no records installed,
  a node-local index, a cluster of one) keeps the metadata path unchanged; otherwise `record_schema` (no shard
  write anywhere): the record's attributes decoded and cached by stamp (`record_key`: path, NUL, group:version;
  flags = version), a change replaced at the stamp (`replace`), a refused replace or a stale base (the schema the
  change merged from is not the record's) fails, so DatabaseHandler's loop merges again; unknown answers 503
  (not_available); no record at a write 503, at a read the initial schema. The manager's `ClusterSchemas`
  (src/manager.cc) implements it over new `Server::record` / `Server::replace_attributes` (the shard map's
  `stamped` and `replace_attributes`); once a node served its port, a stopped one answers unknown, never the
  metadata. `xapiand_cluster_root_asks_total` exports the shard map's asks (now atomic).
- Rows: tests/test_node.cc `test_a_cluster_schema_change_replaces_the_record_not_the_shards` (one replace, no shard
  holds `_schema`), `test_concurrent_cluster_schema_changes_both_land` (a refused replace merged again: both fields;
  a type the winner gave first: ClientError, the winner's record stands), `..._read_before_the_record_moved_merges_again`,
  `test_a_recreated_index_reads_its_new_schema` (incarnation: same version, another group), `..._adding_no_field_
  replaces_nothing`; `cluster_process_schema_record` (3 nodes: a schema PUT at each non-leader lands, every node
  reads every field, concurrent adds both land, a conflicting type raced: one 2xx and one 400 and every node reads
  the winner's type, no-field writes leave the summed root asks unchanged); ready_term unchanged (row 3).
- Mutants (replica_list_mutants.sh): record-bypassed, conflict-as-applied, stale-base-kept, key-without-group.
- Not compiled before this round's build (machine work only through jobs).
- Lead's msg on msg-745 (FetchContent pins in shared slots): routing fails-without 261208-073001-d01e2c at
  Xapiand:296f1e092 pins differently: resubmitted with --fresh in this round's chain.
- Rulings I made (66): "the loser gets a retryable conflict" read as: the losing replace is refused `conflict`
  (retryable: re-read, merge, replace again; the unit race shows 2 replaces), and a type conflict after the merge
  answers the single node's 400 (the R-P2b ruling). The retry bound stays DatabaseHandler's SCHEMA_RETRIES and its
  error, as a single node. An explicit foreign link is held as the record's attributes; its document is saved where
  it lives, unrouted, as before.
- Blocked on (the lead's call, not blocking this round): an index created by a cluster of one or a single server
  keeps its schema in its shards' metadata with empty record attributes; after the cluster grows every node reads
  the initial schema for it. Options: (a) migrate at the first token (every recorded index's metadata schema into
  its record); (b) lazily, at a read of empty attributes on a node holding a replica with metadata; (c) refuse to
  grow a cluster of one holding indexes. Recommendation: (a), one place, before any node reads.
- Next: read round 66's jobs (a failure first, by its log). Then the stale-count rewrite and single shard-map read
  value tests; the two skipped mutants (lt4-drops-tail, c2-start-stops) and T5 261202-001146-544d3b, T6
  261202-001152-525a9d; the field-adding write's root commit measured once (R-P2b row 2's measurement).

2026-12-08 (64, contributor 63: the lead's step after round 63b).
- Round 63b's evidence at Xapiand:63d312868: routing 261208-072955-a899a2 passed 51/51, failover "it lands 1.44s
  after the SIGTERM, within 10s"; placement 261208-072957-9cecd7 and S7 261208-072959-e8a199 passed. Fails-without
  (both failed as they must): 261208-073001-d01e2c at Xapiand:296f1e092 (no-replica write refused `not_leader` 16
  times, doc1 unreadable at every node) and 261208-073004-df9b6f at Xapiand:1d2f7d0d1 (failover 20.95 s, timeouts).
- (1) The ready point per term, Xapiand:a9e4dbd4d. Test `cluster_process_ready_term`: 3 nodes, a 1-shard index at
  rf 3; each round SIGSTOPs the shard leader (its links end after the transport's dead_after, 5 s; the others
  elect), writes 3 auto-id POSTs at the others, SIGCONTs; at most 3 rounds until a node leads again with its process
  running throughout (pigeonhole: two of three can elect). Checks: every answer 2xx, 503+Retry-After or a client
  timeout (a reused id answers 409: `expected_version = 0`), ids unique and increasing. The leader is read from a new
  notice, "The index X leads its group in term T" (shard.cc, at the open's ready point and at a write's new term;
  cluster groups only); nodes run with `-v`. Mutant `ready-point-once` inserts `if (ready_term_ != 0) co_return;`
  after that notice (the leader stays visible; only the rerun is skipped).
- (2)+(3) Path invalidation, Xapiand:a9b61289c, per the approved table. `RootChanges` (membership_root.h): every root
  replica's ring of the last CHANGES = 4,096 (index, path), fed by `RootApp::advance` (sp::root plus the ring) for
  every applied entry; a gap or the first entry starts it over (floor = index - 1). Keepalive `root_known`; the root
  leader answers `change` = the paths in (root_known, root_epoch] or whole (`floor`, `paths` past PATHS = 256).
  `ShardMap::changed(known, epoch, change)` forgets those paths (cache and placed_) or drops whole on a whole answer,
  a `known` that is not its epoch, a lower epoch (`back`) or a lost root lead (`lead`); `drops()` counts by reason.
  The root leader follows its own ring. Item (2) falls out: a member's stop or another index's create names no path
  of a placed index, so placed_ keeps it. Caps' mechanisms in comments (CHANGES: the root log's entry bound; PATHS:
  per-path forget + refill cost vs a whole drop, a small keepalive frame).
- Tests: `cluster_shard_map_changes` (the ring at a real root: x, y, then twitter/user and a node record; floor,
  gap, PATHS, CHANGES by hand), `cluster_server_paths` (attributes on x through node 3: node 2 keeps y, no placement
  RPC for y, x read again with "A", no whole drop; then a past-PATHS answer and a lower epoch each drop whole and
  count), `cluster_server_placed` (p placed from node 2 and node 1 with 3 founds each; node 3 stopped and q created;
  3 more places at each: still 3 founds each), codec rows (`cluster_rpc_methods_codec`).
- Mutants (Xapiand:7b4bb9e8b, harness/cluster/replica_list_mutants.sh): paths-dropped-whole (placed),
  paths-dropped-whole-y (paths), epoch-back-kept (paths), ring-no-floor and ring-no-paths-bound (changes).
- Not compiled before this round's build: every C++ change above is the build's first compile.
- The whole-drop metric: counters in ShardMap (`drops()`); exporting them on /:metrics needs src/metrics.* (outside
  the file set): Blocked on.
- Round 64's jobs at Xapiand:72973f164: build 261208-081732-f72285 passed (the C++ compiled). ready_term
  261208-081749-39273c failed (4 checks), routing 261208-081742-e21099 and placement 261208-081744-ad3cd2 failed
  (cluster_server_placed; placement also cluster_server_paths); its mutants were cancelled before they ran.
- Round 65 (the lead's message after round 64, answered here):
  1. ready_term's ids: the index's `_id` was a UUID (the default), so no Location was numeric and the shard's
     counter never ran. The create now PUTs `_schema: {_id: {_type: positive}}`, retried past its 503, and each
     answer records its Location; the ids check asks for at least 9.
  2. The return of the lead: the log line is where the leader is (node1's "leads its group in term 1" is in the
     log); round 0 stopped early because check 1 failed its writes. The return is forced by pigeonhole: each round
     SIGSTOPs the current leader, so the third round's leader is one of two nodes that both led before.
  3. "Error saving local schema ... does not lead its group" is a real gap: SchemasLRU saves a new schema with
     `set_metadata` on the receiving node's own replica, not routed to the shard's leader, so a write at a follower
     before the schema is saved answers 503 not_leader (the client retries; the leader's save replicates). R-P2b
     removes that save (the schema goes in the root's index record), so it is closed there, not routed here.
  4. placed_ per the ruling (Xapiand:ebb46d0e0): a record read present is placed (no found); only the create's
     coordinator founds, again while a voter it called is owed (`owed_`). cluster_server_placed: the creator
     node 1 makes 3 founds, node 2's place 0; node 3 stopped, q created, node 1 (the coordinator) restarted with
     node 3 down: 0 more found calls answered.
  5. The metric: `xapiand_cluster_cache_drops_total{reason}` (floor, paths, back, lead) on /:metrics, raised from
     ShardMap's atomic counters through Server::cache_drops; ready_term checks it on every node.
  6. Old-test races: paths waits two root epoch refreshes before reading x and y (round 64's run saw y forgotten
     by y's own create, no whole drop); placed waits for the third found answer (a place answers at a quorum).
  Mutants: record-founds (placed) and owed-forgotten (process placement's retried create) replace
  paths-dropped-whole, which placed can no longer see (a whole drop now reads the record, no found).
- Next (in order): read round 65's jobs (a failure first, by its log). Then (4) R-P2b: the schema in the root's index record via SchemasLRU, keyed (path, version, first group id): the four
  rows plus the incarnation row; (5) the stale-count rewrite and the single shard-map read's value tests; (6) the two
  skipped cluster mutants: lt4-drops-tail (round 47, 261207-060308-d4dbae) and c2-start-stops, plus T5
  261202-001146-544d3b and T6 261202-001152-525a9d (timed out): rerun each or record why not.
- Rulings I made (65): a crashed coordinator's owed founds are lost with it (owed_ lives in memory): its
  unfounded create's voters wait for repair. The lead's ruling (a record is the placement) leaves no other node to
  found them. The ready point's
  leader is read from a NOTICE log line (no HTTP surface names a shard's leader).

2026-12-08 (63, contributor 62: routing's failover row, from job 261208-063552-06f73d).
- Reproduced at Xapiand:1d2f7d0d1 (probe 261208-065623-a6efaa, logs ~/.scratch/xapiand/cluster-routing/run-065728),
  then with diagnostics on scratch branch scratch/cluster-failover-diag, Xapiand:9f33a5f06, never lands (probe
  261208-070000-78d118, logs run-070222; times below are its epoch ms, last six digits).
- (a) Timeline: node1's last served request 155110; the gone report (its Control links ended) on nodes 2, 3, 4,
  loop 0, at 155661, so `leader_gone` reached every loop ~0.55 s after node1's last answer. node4's first doc2 write
  reached route_write only at 166468 (10.8 s in the resolve); node2's relay of it reached `ensure_ready` at 176471
  (10.0 s in the resolve), saw node2 leading term 3, ran the ready point in 1 ms, answered 204 at 176978: the first
  write applied 21.3 s after the gone report. The election itself was masked (no write reached a leader check
  between 155661 and 176471); the routing job's new row prints stop-to-landed.
- (b) Cause: both waits are the create's coordinator. A creating write whose index is not in `placed_` (a root
  epoch move clears it: node1's stop moved it) runs `ShardMap::place` -> `found_all`, at R and again at T, and
  `found_all` answered only when every founder answered, retrying the stopped node1 until `ShardMap::wait` (10 s).
  join-leave.md's step 3 says it answers once every shard has a quorum of `ok`: the code waited for all. Not the
  forward path: route_write skipped node1 (gone) and tried node2 at once. Second gap, node5's doc2 read: node5 is in
  no group with node1, heard no gone report, its hint named node1, and the forward waited the 30 s attempt deadline
  (route line 196482 -> 226485, then a TimeoutError traceback in the test's reads_back).
- (c) doc2 `_version` 2: node4's route lines show one forward per client request (no internal retry); node2's relay
  log shows four PUT doc2 answered 204 (ending 176978, 186477, 196479, 206491), one per client attempt, each sent
  after the client's 10 s timeout. Reads saw 2 (job 06f73d) and 3 (diag run, node4) as later ones landed. The test's
  own retries, each an unconditional PUT that applied: PUT replaces and bumps `_version` per change
  (site reference-guide/documents/versioning.md, line 10). Not a defect; A2's "retry applies once" concerns a
  cancelled proposal, not a client resending after its own timeout.
- Fixes, Xapiand:10987639d: `found_all` settles at the quorum answer (founders still owed are not retried past it;
  `placed_` still needs every voter); `Node` feeds `LeaderHints` from membership (the root leader's liveness
  transitions; a node's standing leaving up marks its root leader unreachable). Tables updated: routed-write.md
  (the resolve row, Reachability's membership rows, the round 63 cause), join-leave.md (step 3 at the quorum).
- Round 63 jobs: routing 261208-071022-35ddfb at Xapiand:f1a4c6811 passed all 52 tests, failover included
  (cluster_process_routing 19.78 s), and failed only async_check: write_route.cc's hints row covered 7 hits, allowed 4
  (round 62's gone/heard/reachable). Fixed at Xapiand:152295583: each takes the lock under its own name
  (`gone_insert`, `gone_erase`, `gone_lookup`), one allowlist row each (O(log n) set step, no await or I/O); the
  hints row stays at 4. Placement, S7 and both fails-without were skipped behind it; all resubmitted (State).
- (d) Bound: `failover_bound` = 10 s from SIGTERM to the first landed write (the stop's teardown, which is the
  detection; election within consensus's 2 s maximum; 1 s Retry-After per refusal; margin for a loaded host); every
  answer must come before the client's 10 s. Measured once by the chain's routing job (its "it lands" line).

2026-12-08 (62, contributor 61: routing's third fix round; lifecycle table, class sweep, then fixes).
- Routing cause, from the node logs (probe 261208-062054-80aa6e keeps every log at f73f21cb2; probe
  261208-062727-4800e6 adds transport and wake diagnostics on a scratch commit, logs under
  ~/.scratch/xapiand/cluster-routing/):
  1. The coordinator's founder never campaigned. node1's open owed its ready point (no leader yet); each refused
     write marked the endpoint stale (`refuse_unready`), the catalog reopened the group for the next write: 15
     "open owes the ready point" in 12 s, every refusal `role 0 term 0 leader 0`, and not one frame sent for the
     shard group. A reopen restarts the election timer (1-2 s); writes came ~1 s apart (Retry-After 1).
  2. node2 and node3 opened only when the test's reads did (manifest-1 appears after the reads; their wake lines,
     then their votes): the wake works, nothing had sent them a frame. They elected node2 (term 1), which had
     opened as a follower and refused its own writes naming itself (`role 2 term 1 leader 2`): node5's "not_leader: 2"
     (the job's "not_leader: 3"). route_write ends at an already-tried hint: 503.
  3. Leader-stop phase: a forward to the stopped node waits for the 30 s attempt deadline (node4 "Request took too
     long ~50008ms"): `ShardMap::up` is an empty function, every node up. And shard groups rest (`quiesce`) with no
     node-gone detector wired: a follower at rest under a stopped leader never elects.
- test_index_delete's two failures (job lines 35-48): b892d6754's `placed_here` answered a joiner's live marker too,
  so a leave's `drop_local` pin of a joined, never-installed replica created and opened its index instead of taking
  the "never installed" branch.
- Lifecycle table first: docs/design/shard-group-host/routed-write.md, Xapiand:c2eb77f9d (every hop, every refusal
  and what R does with it, the founded replica's first open, the election, the ready point, reachability).
- Class sweep, the places that decide whether a replica opens:
  1. `DatabasePool::wake` (a frame for a stored closed group): opened pending joins (wrong) -> live or a pending
     found's only (its L2 marker bytes a founder's). Fixed.
  2. `make_host` open_index on index_not_created for a non-creating open (read, wake, relayed write, drop_local's
     pin): created for any live marker (wrong for joiners) -> founder's live marker only. Fixed.
  3. `resolve` (no `strata` directory): non-creating refuses, creating founds. Consistent.
  4. Start's list read (`start_replicas`, L4): stores groups closed, opens none. Consistent.
  5. `found_replica`, `join_replica`: store closed, open none. Consistent.
  6. A stale endpoint's reopen (`Shard::release`): `refuse_unready` marked stale on not_leader, reopening an
     electing group per write (cause 1). Fixed: not leading reopens nothing. `note_failure`'s stale (fenced,
     corrupt) stays: a fresh open is the remedy.
  7. The catalog's idle close of an electing group: not observed; a candidate closed idle loses its timer until a
     frame wakes it. Hunt (Next).
- Class sweep, the places that turn not_leader into a client answer:
  1. ShardEndpoint's write check: refused at a leader owing its ready point, naming itself (cause 2). Fixed: the
     ready point per term (the approved table).
  2. A proposal rejected NotLeader (shard_group.cc): NotLeader with the driver's leader. Consistent.
  3. The open's catch-up: NotLeader keeps the group, owed. Consistent.
  4. HttpRelay::serve -> not_leader with the hint; serve_forward_write -> the hint as text. Consistent.
  5. route_write: a hint followed once; none named -> 503 at once (wrong: a replica that has not heard knows none)
     -> the next untried replica within D8's two attempts. Fixed. A hint already tried -> 503. Consistent.
  6. Node::route served a write in place at the leader as last heard: a lost lead answered 503 and the hint never
     changed. Fixed: such writes go through route_write, served in process, redirected on a lost lead.
  7. routed_elsewhere: the failure's status with Retry-After. Consistent.
  8. Not built (Next): the serving node does not compare the relayed (group, incarnation) with its own record
     (the incarnation row); `ShardMap::forget` on unknown_group.
- Fixes: Xapiand:0c0b8ac4d (founder-only open; test_index_delete's founded test gains the joiner row; JT1/JT3 are
  its fails-without), Xapiand:801ca9018 (the ready point per term: `ready_term_`, `ensure_ready` under the turn,
  `leadership`/`ready_point` in shard_group; a LOCAL lone voter skips the loop hop once ready), Xapiand:27dbaa69d
  (node-gone -> `leader_gone` on every loop and LeaderHints' gone set; no-hint tries the next untried; writes at the
  last-heard leader through route_write; tests cluster_route_gone, cluster_route_election's no-hint rows).
- Cost to measure: every clustered write now reads its group's leadership on the group's loop (one hop) before it
  issues an id; a write at the leader goes through the in-process relay (the view runs twice).

2026-12-08 (61, contributor 60: routing root cause, the strata pin, R-P2b's first slice).
- Routing cause (job 261208-045003-98ed11 at Xapiand:94e175a66): the followers never opened the group. The create's
  coordinator founds node2 and node3 by `found_replica`, which leaves the replica list entry `pending` and the
  engine directory empty until the replica's first open. (1) `DatabasePool::wake` opened only `live` entries, so
  node1's vote requests woke nothing (node2/node3 logs: no wake line, no error); (2) a non-creating open (the
  wake's, a read's) of the empty directory threw index_not_created: node2/node3 reads "No such database: routed".
  With one of three voters open, no election: node1's open owed its ready point (round 60's fix 2), every write
  there refused "does not lead its group" (node1 log 054335, 054417), node4 and node5 got not_leader with leader 0,
  which route_write ends on (503). Not a hint defect: there was no leader to name.
- Fix Xapiand:b892d6754: the wake opens a pending entry (not a dropping one), and an open of a path holding a live
  group marker creates its index (`DatabasePool::placed_here`). Test `test_index_delete
  test_a_founded_replica_opens_for_a_frame_or_a_read` (a founded replica turns live after a wake; a read's
  non-creating pin opens it with the record's voters): both fail without the fix (pending forever; not_found).
  start-store.md's entry table has the two rows. cluster_process_routing: the first write after the create retries
  503 + Retry-After while the new group elects (R-P1's answer), then the next write must land at once; a client
  timeout in the leader-stop phase is recorded as an answer, not a traceback.
- Round 56 placement 261208-045005-36d556 at Xapiand:94e175a66 passed (exit 0). S7 261208-045007-eaf14b and the
  routing fails-without 261208-045010-498cb1 (old test file) were queued at old code; my cancel was refused by the
  permission system: they run, and count as other code.
- Pin: strata at 85c64fba, Xapiand:b1081eb71 (additive API; strata's own pins unchanged). Built by the next build.
- Lifecycle tables, Xapiand:4d4b528ef, for the design lens before code: path invalidation (ring of 4,096
  namespace changes per root replica, keepalive `root_known`, answer paths up to 256 else `whole`) and the ready
  point per leadership term (`ready_term_`; a write in a new term reruns it under the turn) for the lead's blocking
  hazard.
- R-P2b slice, Xapiand:dd6837c0b: placement op `attributes` (stamp version + group, bytes); `RootRecords::
  replace_attributes` answers applied or conflict with the record read after it (a refusal at apply is a conflict
  once the record moved); `RootRead.version`, `PlacementAnswer.version/conflict`; ShardMap caches (record, version)
  and answers `stamped()`, a create's record (version unknown) read again. Test cluster_shard_map_attributes
  (stale version refused; drop + re-create, the old group's stamp refused at the new version), rpc_methods codec
  rows. Not compiled yet: the next build is its first.

2026-12-08 (60, contributor 59: msg from the lead's design check and round 56's failure 261208-034408-69067c).
- Lead (design check): schema-record.md approved; epoch ruling (b), invalidate by path for every root command; set
  widened by src/database/schemas_lru.*; two fixes to f1236ddf4 this round; R-P2b waits for the pin.
- Fixed, Xapiand:100655f26 + Xapiand:ee090ec19:
  1. Placement only where a single node creates: `resolve_index_endpoints(..., creates)`; the views opening with
     DB_CREATE_OR_OPEN (write, update, delete, write_database, commit, restore) and handler.cc's restore pass it;
     a search or a not-found write places nothing (test_node's three missing-index cases, 69067c log 28523-28528).
  2. `PUT /explicit/` 500 (69067c log 28610): the open's catch-up is strata's `read_applied`, the leader's read
     barrier; at a voter that does not lead (rf 2) consensus rejects it (`rejected` NotLeader/NotReady, "consensus
     call rejected"), and `refuse_opened_group` closed the group and answered corrupt. Now `read_caught_up` raises
     `NotLeader`; the open keeps the group (it serves what it applied) and owes the ready point
     (`ready_owed_`); a write there is refused not_leader and the endpoint goes stale, so its replacement's open
     runs the ready point once this replica leads. Same class: a read at a follower holder in place (routing).
  3. Stale shard count: `follow_record` removes the saved settings docs and saves the record's count.
  4. One shard-map read per routed request: the views take the resolve's record (`recorded` out-parameter);
     `Server::route`/`Node::route` take the record's shard.
- Not built this round: path invalidation (lead's (b)), with its row (a field-adding write to X leaves another
  node's cached Y). Needs its lifecycle table first; next round.
- Tests owed for fixes 3 and 4 (a value-checking row each); fixes 1 and 2 are covered by test_node's three cases
  and cluster_process_placement's explicit rows.

2026-12-08 (59, contributor 59: the shard count from the record, Doing 58's gap; Xapiand:f1236ddf4).
- Built: in a cluster `resolve_index_endpoints_impl` (src/manager.cc) reads the record's shards through
  `Server::shards` -> `Node::shards` -> `ShardMap::shards` (cached; absent records are not cached, so a new index's
  first write costs one root RPC), and the endpoints are the record's (`recorded_endpoints`: the index for one shard,
  `.__n` for more, only the named shard for a shard path). A write saves the record's count into `.xapiand/indexes`
  when the node has none saved (the metadata follows the record); a count saved for an index the root has since
  replaced stays and logs a warning, the record's endpoints serving. No record: the node's settings resolve, the
  coordinator records them, and the record is read again so another node's earlier create answers. The router's
  try-lock is `Server::Impl::serving`, shared by route and shards (async allowlist row: same count, 2).
- Test row: `cluster_process_routing` adds node5, joined after the create: its PUT doc3 lands, it reads doc1 and
  doc3 back, holds no group marker, and the other four read doc3.
- Jobs, one chain after the build: 261208-043935-82a0bb (build), 261208-043949-c4f3dd (routing set, A2),
  261208-043958-ff01cc (S7 set, A12; replaces the queued 261208-041221-bcd143, cancelled), 261208-044002-d2a86f
  (fails-without at Xapiand:3ee5d8072, A2), 261208-043953-a8bb1b (round 56 set at the fix, A6). The running
  261208-034408-69067c (at Xapiand:060726b01) is kept: its fails-without 261208-034414-7a099d waits on it.
- R-P2b: lifecycle table only (docs/design/shard-group-host/schema-record.md); code waits for its design check
  (Blocked on).
- Cost to measure later: a routed document request now reads the shard map twice (here and in `Node::route`), two
  hops to the cluster's home loop each; R-P2b's row 2 (no root call in steady state) measures the request path.

2026-12-08 (58, contributor 58: routing for single-shard indexes, Xapiand:63644b79e; not compiled before the job).
- Built (docs/mechanisms/shard-groups.md, "Where the HTTP side routes"): `routed_elsewhere` in the document views
  (write, update, delete, retrieve) after the endpoints resolve -> `Server::route` -> `Node::route` (record's
  shards, `route_write` unless this node leads as last heard, is the lone voter, or holds a replica for a read).
  `HttpRelay` (src/server/http_relay.*) is LocalWrites: a synthetic http::Request marked relayed in `user_data`,
  run by SearchService::handle on an HTTP reactor into a capturing writer; a relayed request is never routed again.
  The node serves forward_write through it (Server::set_writes, set by the manager once the reactors exist).
  `NotLeader` (shard_group.h) carries the driver's leader from a NotLeader refusal; the relay answers not_leader with
  it, an ordinary request still answers 503. xapiand_cluster_server links xapiand_cluster_route.
- Test `cluster_process_routing`: 4 nodes, a 1-shard index at 3 copies; a PUT at the fourth lands and reads back from
  all four; the first voter's host stops and a PUT at the fourth lands after 503s with Retry-After.
- Known gap, likely to fail the test: the endpoints' shard count comes from `.xapiand/indexes`, which is node-local
  (index_resolver_lru.cc load_settings, :305; defaults 5 shards when absent, :451). The fourth node never saw the
  create, so it resolves 5 endpoints and `routed_elsewhere` (endpoints.size() == 1) does not route. Fix: in a
  cluster the record's shard count is the truth: `resolve_index_endpoints_impl` (manager.cc) builds the endpoints
  from the record (plain path for 1, `.__k` for k), for writes from the placement's record and for reads from the
  shard map's cached record (async: not `read_index`, which blocks a reactor). Next contributor's first step.
- Job: 261208-042603-22107a (build, cluster_route_*, process routing/single/three/placement, cluster_server_*,
  async_check). No fails-without until the routing test passes.

2026-12-08 (57c, contributor 58: R-P2b, the lead's ruling on P2).
- Lead R-P2b: P2 (a). The schema lives in the root's index record, beside `_settings`. Test rows: (1) concurrent
  field-adding writes to one index: the losing conditional proposal re-reads, merges and retries; neither write
  fails, both fields land; a conflicting type answers the single node's 400. (2) A write adding no field reads the
  cached record: a counter or log shows no root proposal; one job measures a field-adding write's root commit.
  (3) After a schema change through node A, a write at node B using the new field routes by the new schema with no
  extra hop. (4) Single node: no root, per-shard metadata as today, existing schema tests untouched. Then routing:
  the LocalWrites seam, forward_write, `route_write`, the three tests and the fails-without. Stop near 300k.
- Found building it: strata's `namespace_record` (strata/placement/records.hh:172, at the slot's strata) holds rf,
  settings_version and shards, and no application bytes; the directory and node records have `attributes`. The root
  applies only strata's record kinds (`valid_record`, records.hh:383; `decode_command` refuses any other key), so
  Xapiand cannot add a record of its own. P3 (Blocked on). Routing does not wait: a single-shard index's write needs
  no schema to name its shard, so this round builds the seam and routing for it; multi-shard follows the record.

2026-12-08 (57b, contributor 58: routing, B38 steps 3-4, read before building; stopped at P2).
- Read: `route_write`/`serve_forward_write`/`LeaderHints` (src/cluster/write_route.*) are whole-request relays: the
  receiving node names the shard's group, the leader runs the HTTP view. The seam is buildable inside the set: an
  http::Request (Kronuz/http at ec273dd: method, target, path, query, headers, body; set_scheduler) with
  SearchService::create_extension, run by SearchService::handle on an HTTP reactor's scheduler (manager.cc's
  http_hosts bind Host::current there) into a capturing ResponseWriter (status, set_header, write, end).
- What stops it: the receiving node cannot name the document's shard, and the leader cannot write the document to
  one shard. (1) The shard is `id_shard(get_prefixed_term_id(id))` (handler.cc:177, :639, :1742): the key is
  serialized by the schema's `_id` type (a guessed id "123" is numeric, a keyword-typed one is not), so the shard
  needs the schema. (2) The schema is index metadata read and written through every endpoint: get_metadata and
  set_metadata loop all shards (handler.cc:1779, :1808, :1844), from SchemasLRU (schemas_lru.cc:208, :498). That is
  why one doc PUT opens all 5 shards (probe 261208-032346-2da5ee), and why a leader of shard k that holds no other
  shard cannot save a new field. A node holding no voter can read neither. Default creates are 5 x 1 (round 56),
  so this is the common case, not an edge. A single-shard-only routing would leave R-P1's 503 on every default index.
- Not built: no code for step 2 this session. P2 (Blocked on) asks where the schema lives.

2026-12-08 (57, contributor 58: S7's test failure, job 261208-024956-090d00 at Xapiand:62fc4fde7).
- Cause: the node did exit 78 on both damaged files (the FAIL lines print "exit 78"); the check failed on
  `str(saved2) in said`: the test looked for the file's absolute path, and the node names it from its data
  directory (`.xapiand/cluster/removed`, the process runs with `-D`). Second, the refusal came after "admitting at
  the root leader": `Node::start` read `removed`, `peers` and `admission` after the RootRecords opened.
- Fix (Xapiand:3e16516ae): the Node constructor reads the three files before it binds the port; start uses what was
  read. Only the bind's failure gets the "the cluster port" label (moved into the constructor from server.cc's catch,
  which also wrapped the loads). The test checks the name the node logs and that no "admitting", "listening on" or
  "Ready" line precedes the stop. docs/mechanisms/cluster-membership.md's start row says when the files are read.
- The S7 mutant 261208-025002-f1ee7f already ran (exit 8, killed): not rerun. Tests: 261208-041221-bcd143.

2026-12-08 (56, contributor 57: the create's coordinator, built at Xapiand:c2e847091).
- Lead, on P1: R-P1 (the lead's ruling): (a). Until routing lands, a write at a node that holds no voter of its
  shard answers 503 with Retry-After, never a LOCAL group. This is interim, on the branch only: the quest outcome
  needs routing (a write reaches the group leader with at most one forward), so B38 steps 3-4 land in this quest
  before cluster does. The design check of "Where the coordinator runs" was approved with three test rows:
  (1) a deadline-passed create keeps its record and the next write founds the rest once;
  (2) concurrent first writes give one record and one found per voter;
  (3) explicit `_settings` are placed, and implicit creates get the defaults.
- Built (join-leave.md "Where the coordinator runs", rewritten as built; docs/mechanisms/shard-groups.md "The
  create's coordinator"): `ShardMap::place`/`found_all`/`found_here`/`found_at` (src/cluster/shard_map.*),
  `IndexRecords::place_index` (default: placed; Server::Records runs the node's, src/cluster/server.cc),
  called from `XapiandManager::resolve_index_endpoints_impl` (src/manager.cc) for writable, non-node-local
  indexes with the resolver's settings. pool.cc found and found_replica take `.__N` from founding N-1; a shard
  placed on other nodes refuses the open (503); `foundings_of` keeps a shard's voters for a non-voter (the
  refusal's evidence). search_views.cc on_error: every 503 gets Retry-After 1. `node_local` declared in pool.h.
  One correction to 55e: `Founding::cluster` is set by Server::Records (server.cc), so the probe's XLOCAL was
  the LOCAL fallback, not a zero id.
- Test `cluster_process_placement` (tests/cluster/test_cluster_process.py), 3 nodes, markers read from disk (the
  record's shard count is the set `.__1..5` with 5 distinct groups; the cluster id is the founding log's):
  explicit 5 shards at 1 replica, each shard one non-LOCAL group on 2 nodes whose voters are those nodes
  (row 3), unchanged after a write; implicit defaults 5 x 1 (row 3); 4 copies on 3 nodes 400 naming
  number_of_replicas, nothing founded; two concurrent creates at two nodes give one group per shard (row 2);
  node3 down: 503 with Retry-After, then after node3 restarts a retried create founds the rest, and the founders
  done before the deadline keep their markers byte for byte (row 1).
- Jobs (round 56 evidence): tests 261208-034408-69067c at Xapiand:060726b01; fails-without 261208-034414-7a099d
  at Xapiand:3ee5d8072 with `--ref fix=c2e847091` (the test file of the fix, the binary without it). Not compiled
  before submitting (jobs only): a build error in 69067c is this round's to fix first. CI at the pushed head
  runs TSan and ASan over all of it.

2026-12-08 (55e, contributor 57: the coordinator's placement defect, probe 261208-032346-2da5ee at d567f7a3d).
- Confirmed from code (head 9393af5a4): `ShardMap::record_index` proposes create with shards 1, rf 1
  (src/cluster/shard_map.cc:429); `DatabasePool::found` takes `(*foundings)[shard]` with shard = `.__N`'s N,
  1-based, against 0-based foundings (src/database/pool.cc:1032-1040), so `.__1` misses the one founding and
  every shard falls to a LOCAL group; `foundings_of` (shard_map.cc:313) never sets `Founding::cluster`, so a placed
  marker would carry a zero cluster id; the resolver's settings (src/index_resolver_lru.cc, num_shards and
  num_replicas_plus_master) never reach the root; and nothing calls the `found` RPC (grep: only replica_calls.cc
  serves it): join-leave.md's coordinator table is designed (D192) and not built. Too, no write view routes
  (`route_write` has no caller), so a write at a node holding no voter of its shard has nowhere to go.
- Why A6's evidence missed it: A6's jobs (261201-123543-d70fb2, 261201-133438-985b37) ran B8 (`GET /` lists the
  directory) and B31 (the HTTP port) only; the Evidence row says "Not met: the rest of A6". No test created an
  index on more than one node or read a shard's marker; the process tests' indexes are single-node writes, and
  the pool tests run without records or with test records of one founding (shard 0, plain paths), where the
  1-based index and the hard-coded rf never show.
- The fix adds a mechanism (the coordinator), so per the rules its table comes first: docs/design/shard-group-host/
  join-leave.md, "Where the coordinator runs", committed for the lead's design check. Nothing built yet.

2026-12-08 (55d, contributor 57: the coordinator's CI failures, runs 47870120699..48020858483).
- cluster_rpc_methods_replicas (TSan, tests/cluster/test_rpc_methods.cc:373 at the CI commits): the race is in the
  test. Calls::found (the mock) reads `next` under its mutex on the served thread; test_replicas wrote `calls.next`
  bare between calls. The reply that orders the two crosses the TLS socket, which carries no edge TSan sees (as the
  journal's B9 note says of the TLS link); src/cluster/replica_calls.cc only hands the call to the mock and touches
  no shared state. Every TSan CI run since 5b7c7d39d (the test's commit) failed it: 47870120699, 47892355604,
  47936143035, 47947381272, 47999580757, 48020858483 (job 147321512215) are the runs at the unfixed test.
  Fix (Xapiand:de592ca97): Calls::answer sets `next` under the mutex. TSan proof: CI's "Unit tests under TSan" at
  the pushed head (no local TSan build, as ruled earlier).
- cluster_server_clusters (tests/cluster/test_cluster_node.cc:1418-1419 at the CI commits; first failing at
  5db141bd1/0448a8d49, the pin move): the check is wrong against the design. `members()` is the founder's applied
  directory; a founder applies it on a Membership::tick after its own root record commits
  (src/cluster/membership_node.cc:452-460, record() at :829-842), and mint_token goes to the root through Joins
  without waiting for that. The test checked the size right after the refusals, before any wait: B (minted second)
  failed in every run, A in most; the pin move's full-sync state IO and bulk-loop calls made the record slower.
  Fix (Xapiand:de592ca97): the test prints the sizes the refusals left, waits up to 5 s for each founder alone in
  its directory, then checks directory size 1 and the root's records 1 node each (a refused joiner is never
  recorded). Not loosened: the root-records check is stricter than the old one.
- test_node kill_during_create: passed at round 55's CI (48020858483, TSan and ASan "ok"); clean-close's edddd2b45
  lacks d88d491d1, so it gets the fix by merging cluster again. The step test failure there is 55c's.

2026-12-08 (55c, contributor 57: round 55's iteration 261208-002957-2ef122 failed at d88d491d1).
- Cause, in the test: create_step_name named each index after its step, so the `strata` case created
  `steps/plain/strata` and `steps/sharded/strata/s`. DatabasePool::open refuses a path with a `strata` segment past
  its first (index_path::reserved, src/database/pool.cc:771) on the create miss, before found(): the create answered
  400, no create step ran, the kill never fired, and the retry got the same 400. The create path is not at fault;
  the other four steps passed in all three runs.
- Fix (Xapiand:6de5a5dd4, tests/test_node.cc): names are `steps/plain/at_<step>` and `steps/sharded/at_<step>/s`.
  Every segment is legal: `steps`, `plain`/`sharded`, `at_recorded|marker|pending|strata|row`, `s` (reserved only
  `strata` past the first segment; `.__2` is the shard the create makes).
- async_check at d88d491d1 flagged identity.cc 36/33 and identity.h 15/13: the S7 commit (Xapiand:91e05a409) added
  their rows (allowlist lines 85-89). At 6de5a5dd4, `harness/async_check.sh --strict --owed` exits 0 (static check,
  run locally with the home checkout's .deps/strata-src): 520 hits, owed 0, unclassified 0.
- Jobs at Xapiand:7896ce977 (one `campaign job rerun --commit` call; without --commit rerun refuses a fails-without
  job at the head, and the mutant script mutates the head itself): iteration 261208-025636-64a3e4, tests
  261208-025636-467194, mutant 261208-025636-61f11f; the last two keep their after on the iteration.

2026-12-08 (56, security re-check at d4cc5cb14: S1 closes, S7 blocks; .campaign/xapiand/reviews/cluster-security.md "Re-check").
- S7 cause: Membership seeded `retired_` from the saved `removed` file (membership_node.cc:100 at d4cc5cb14) and served
  it on every `directory` answer (:177); `load_removed` parsed with stoull and no checksum (identity.cc:124-130). One
  damaged id at the root leader named a live member, and every fetcher removed its pin (:773-779) with no re-admit.
- Fix (Xapiand:91e05a409), the class "this node's saved state reaching peers":
  - Served set: Membership's `retired_` holds only the applied directories' retired lists (the root's at the leader);
    `Options::retired` and the seeding are gone. The saved ids only drop this node's own pins at start (node.cc:80).
  - Saved set (Node::save_removed): saved ids plus the applied ones, less the applied directory's members (retired
    is final, so a member was never retired); a lagging first directory loses no saved removal, and a damaged id
    naming a member leaves the file at the first apply.
  - Format: `removed` = whole ascending nonzero ids, one a line, then `crc32c <8 hex>` over the bytes before it;
    `admission` gets the same seal. A damaged file throws "cluster: <path> is damaged: ..." (EX_CONFIG via
    manager.cc's start catch), never a bare "stoull".
  - Docs: docs/mechanisms/cluster-membership.md (wiring paragraph, the apply and start rows); identity.h comments.
- Sweep, every state file of this node read at start (src/cluster/identity.cc), and whether peers see it:
  | File | Reaches peers | Check |
  |---|---|---|
  | `removed` | yes before this fix (served); now only own pins | sealed, strict lines; never served |
  | `admission` | yes: the number is presented to the root (M7) | sealed now (was from_chars only) |
  | `ca.pem`, `ca.key` (founder, until the root holds the CA) | yes: founder_record puts both in the root's cluster record | now checked: ca.pem self-signed, ca.key its key, refused naming the file |
  | `node.pem`, `node.key`, `ca.pem` (load_identity) | the certificate, in every handshake | self-checking: TLS configure loads the pair, peers verify the CA signature |
  | `node.key` (join retry) | as a CSR | a damaged key fails to parse or is a different valid key whose CSR is signed as is: no peer harm |
  | `peers` | no: dialed as seeds only, each over TLS under the cluster CA | parse_peer drops a malformed line; none added |
  | `retired` marker | no: its existence stops the start | none needed |
- Tests: cluster_server_state_files (tests/cluster/test_cluster_node.cc): round trips; `3x`, 0, repeat, descending,
  `-1`, spaces, `+3`, empty lines, 2^64 refused naming `removed`; missing seal, cut seal, flipped digit, trailing
  line, wrong seal refused; admission's five damaged forms refused; a foreign ca.key and a damaged ca.pem refused
  naming each. cluster_process_saved_removed (tests/cluster/test_cluster_process.py): node2 restarts with a sealed
  `removed` naming the live node3; node1 restarts with node2 as its only seed (its peers file removed), so its first
  directory is node2's answer, and node1 and node2 keep node3 linked (node3's identity gets hellos for 3 s); node2
  rewrites the file as sealed(""); `<id>x` and a wrong seal stop node2's start with exit 78 naming the file.
  test_removed's saved-file check reads the sealed format.
- Mutant s7-serves-saved (harness/cluster/replica_list_mutants.sh) restores the seeding (three files); the harness's
  mutate() now restores every file a mutant changed and refuses a substitution that changed nothing.
- Jobs at Xapiand:62fc4fde7: rerun (one call) 024949-9f6ec2 (S1 process tests), 024950-6cb91a, 024950-e0c680 (S1
  mutants), 024951-b2a520 (the reviewer's run.sh); submitted 024956-090d00 (S7 tests), 025002-f1ee7f (S7 mutant).
- harness/async_allowlist.tsv: identity.cc's and identity.h's new hits get their own rows (S1's load_removed and
  save_removed were never counted: job 000340's async_check never ran behind its failed ctest). Passes locally
  (static check).

2026-12-08 (55b, the lead's message: S1 tests 261208-000340-932a02 failed "node4 alone listens on its cluster port").
- Cause, in the test: the check read node4's log for "listening on TCP 127.0.0.1:<port> (TLS)", which server.cc's
  start_node (src/cluster/server.cc:278) logs only after `admitted()` returns. Alone, node4 is never admitted (no root
  leader); its log ends "cluster: stopped while waiting for admission". The transport serves from `cluster->start()`
  before that, which is why the next two dials (node3's identity: hello; node5's: refused) passed. Not a race: the
  line can never appear, so the check failed whatever the timing. node4 starts on time and on its port.
- Fix (Xapiand:33f8fcfb5, tests/cluster/test_cluster_process.py test_removed): wait up to 30 s for the port among
  node4's listening sockets (`sockets(pid)`, as the suite's other port checks); the unused `mark` dropped.
  000340-932a02 is the job at the unfixed check. Reruns in one call at Xapiand:d4cc5cb14: tests 261208-021242-a62bb3,
  s1-start-unremoved 261208-021242-b0325c (000342 was running: stopped), s1-apply-known-only 261208-021242-e49975.

2026-12-08 (55, durability: the lead's kill-during-create step).
- Failure: suite 261207-223928-3e04c9 (code 15960319e), test_node test_a_kill_during_create_leaves_the_records_consistent,
  "THE RECORDS DIFFER: 18 recorded, 17 on disk". Not load: rounds 51 and 52 failed it outside ctest too.
- Cause: the root's record precedes the found. `DatabasePool::found` (src/database/pool.cc:1025, `record_index`)
  records the index before `place_replica` writes the chain, marker and `put pending`, so a SIGKILL between them
  leaves a record with no list entry and no files. Read from the round 53 run's kept directory
  (slots/xapiand-cluster/build-ninja/node_names_crash_data): all 17 answered names on disk, every listed path's
  `pending`+`live` pair in groups.replicas, none for the three in-flight names (crash/r0/t2, r1/t1/s, r2/t2), and no
  directory for any of them; round 51's kept run (23 vs 21) has the same shape, one of them only a `group.tmp`.
  Not round 53's pending order: no pending entry exists for the extra record.
- Introduced by this quest, by design: aa268ea32 (B35) recorded after the directory ("a crash between the two leaves
  an index the next start registers"), which is what the test checked; 2c3a3e71f (shard-group-host step 3, D5: a
  found reads its record) moved the record first and left the check as it was. Master (f73f4b937) has neither root
  records nor this case: its test is test_a_kill_during_create_leaves_the_names_consistent (name index vs the walk),
  so "pre-existing on master" does not apply; no master job can run this case.
- Decision from the design: start does nothing with a record that has no replica. D8 "nothing on disk creates a
  record" and D5's not-chosen "founding when the record names a node with no marker" rule out both a start that
  erases the record and one that founds from it; the caller's retry founds (join-leave.md crash rows). So the
  check was wrong against the design, not the code.
- Fix (Xapiand:d88d491d1): the random test holds every index on disk recorded, a record with nothing on disk never
  answered and at most one per killed round, and the retried create of each answers and reads back ({"n":1}), after
  which records equal the disk. The class, every kill point of a create: new
  test_a_kill_at_each_create_step_is_resumed_by_its_retry kills a plain index and a 2-shard one (at shard 2) at each
  step through `DatabasePool::create_step` (new seam: recorded, marker, pending, strata, row); the restart checks
  each is recorded, on disk exactly from `strata` on (sharded: by shard 1), GET of the never-written doc 404, then
  the retry answers 2xx, the doc reads back, both shards' `strata` exist, records equal the disk.
  | Kill point | Start finds | Case |
  |---|---|---|
  | record | record, nothing | plain/recorded, sharded/recorded |
  | marker (before `put pending`) | record, unlisted marker | plain/marker, sharded/marker |
  | `put pending` (before `strata`) | record, pending, marker | plain/pending, sharded/pending |
  | `strata` (before the engine's create) | record, pending, empty `strata` | plain/strata, sharded/strata |
  | the row (before `put live`) | record, pending, row | plain/row, sharded/row |
  Mutant create-resume-no-strata (harness/cluster/replica_list_mutants.sh): the retry over a listed marker never makes
  `strata`. Docs: start-store.md (crash row for the record, test row), join-leave.md (found row and crash row in
  C1's order), distributed-search.md (create rows).
- departure_voters in the same suite: left as load (153206-e2f4ce, 20 of 20 alone); hunt note under Next.
- Iteration 261208-002957-2ef122 (test_node kill_ x3 + async_check, no --for). Evidence at Xapiand:cd722696f, after it:
  tests 261208-003404-d8146f (ctest test_node, test_index_delete, test_replica_list; async_check), mutant
  create-resume-no-strata 261208-003408-705db3. The full suite at the combined head (S1 + round 55) is the lead's call.

2026-12-08 (54, security fix round): review .campaign/xapiand/reviews/cluster-security.md (CHANGES at 15960319e).
- S1 (blocking): a member restarted after `node remove` linked the removed node (first-use trust under the
  cluster CA; apply removed only nodes the old in-memory directory held). Fix at Xapiand:b18b34377: the
  directory answer carries `retired` (ascending ids; the root's retired records), each apply removes every
  retired node not yet removed (known here or not) from the transport, the node saves the set in its state
  (`removed`), and a start removes the saved ones from its pins before the transport serves. Doc:
  docs/mechanisms/cluster-membership.md (wiring paragraph and table rows).
- S1's class, every path that puts a peer in the trusted set, and its value-checking test:
  | Path | Test |
  |---|---|
  | start from state (no root reachable) | cluster_process_removed: node4 restarted alone, node5's dial gets no hello; a member's (node3's) gets one |
  | directory apply, node unknown to this process (down at the removal) | cluster_process_removed: node4 restarted, applies 4 members, node5 refused; its `removed` file holds node5's id |
  | directory apply, node the old directory held (running members) | cluster_process_removed: nodes 1-3 refuse node5 after the removal |
  | reconnect of the removed node's own process | cluster_process_leave: the removed node restarted from its directory is never admitted (existing) |
  | join | a retired id never joins: the join exchange answers `retired` (cluster_process_leave, node3 with and without the token, existing); a node with state never uses the join exchange, so it is the start/reconnect rows |
  | route (admit_node lifts a removal) | the directory never lists a retired node (collect() skips it); codec test: retired list round trip, node 0 / repeated / descending refused (test_rpc_methods) |
  Mutants: s1-start-unremoved (the start's removal skipped: the alone row fails), s1-apply-known-only (apply
  ignores the retired list: the restarted-member row fails).
- S4: node 2's PEM key in `.xapiand/groups/l...-turns-...0001` is the CA key (its public key's SHA-256
  0fdad997... equals ca.pem's) inside the root group's log entries: node 2 was a root replica being added (the
  probe never waited for the root's growth) whose `.xapiand/root` records directory did not exist yet; after its
  restart the new turn log holds no key. A root-log record, not a stray copy: nothing removed. (Read from the
  probe job's kept directories, 261207-232810-9a57c3/a1/out/probe/nodes.)
- S3 (optional): not added; the two-flip test stays. An exhaustive flip is a new search that may need its own
  round; left for a later round if the lead wants it.
- S2: not touched (the owner's decision).
- Jobs at Xapiand:e30bc9d48 (all --for A12 but the probe): tests 261208-000340-932a02 (cluster_rpc_methods_*,
  cluster_process_removed/leave/three/peers/admission/single, async_check); mutants (--fails-without)
  s1-start-unremoved 261208-000342-1e0055, s1-apply-known-only 261208-000344-545384; the reviewer's run.sh at
  the fix 261208-000350-8be45b (its job at 15960319e was 261207-232810-9a57c3).

2026-12-07 (53, performance): C1 round 53, the lead's ruling (quest Decisions "C1 round 53").
msg-14 (xapiand-lead, round 53 ruling and State): answered here; State is "working: C1 round 53".
- (1) Built (Xapiand:3dbf8218c): list format 2, a `pending` put carries the marker's bytes (record and checkpoint);
  another format is refused before decoding, naming the rebuild. Found: chain and marker written unsynced, waited
  `put pending` (the one durability point), `strata`, then the made directories' parents and the index's own synced
  (before any engine commit). The marker's file sync moves to listed_live, posted on the pool's executor, then
  `promote(group, member)`. Start: a `pending` entry whose marker is absent or torn is written again from the entry
  (chain synced, write_file), then `live`. Docs: start-store.md L2-L4, lifecycle, crash rows, tests;
  journal-durability.md; shard-groups.md. Tests: format 2 fixture + checkpoint round trip + format 1 refusal
  (test_replica_list), lost and torn marker rewritten at start + the found's batch sees the marker and no `strata`
  (test_index_delete). Mutants: c1-live-before-sync, c1-start-erases-lost, c1-record-no-marker, c1-old-format-read;
  c1-put-unwaited, c1-chain-unsynced, c1-engine-dir-first follow the code; c1-marker-unsynced retired (its claim is
  the design now).
- (2) Overhead: found() no longer reads the marker before place_replica (adopt), no holds() loop before it, and a
  missing directory is a stat, not a thrown failed open; write_file's tmp remove is gone from the found. Probe
  refs/probes/c1-split-r53 (Xapiand:388a12b98, at round 52) times found's marker_io, the holds loop, place_replica's
  marker_io and holds, staging_io: job 153138-5250e1.
- (5) leader_none, departure_voters: both tests exist only on this branch (not on master), so "pre-existing on
  master" cannot be shown; probe 153206-e2f4ce runs each x10 alone at round 52 to separate load from cause.
- Lead's ask (round 52 suite 143710-8ab725, 188 of 189: test_node's abandon and registry cases at :1064 and :1579;
  leader_none and departure_voters passed). The timelines (job log): stopped in 3003 and 3020 ms against 2000 + 800;
  in both, SHUTDOWN_AT to "Stop 1" is 1013 and 1030 ms, and the exit follows ~2000 ms after. The bound's deadline is
  taken after `cluster_server->stop()` (manager.cc join), so the extra second is the cluster side's stop, outside
  the bound, not the pool's found or a list flush (Stop 3 to the exit is 1.44 and 1.96 s, inside the bound).
  Probes: test_node alone x3 at round 52 (155052-49bdc2) and at round 51's head 568c2a474 (155057-f72cee), with each
  run's stop timeline. test_node now prints stopped_in and the bound on failure (Xapiand:4555a59bb).
- Lead's ask: round 52's c1-engine-dir-first (143730-e26d63) survived (exit 0): under faultfs an unsynced `strata`
  vanishes at the cut, so the power-cut test never saw it. New test_a_cut_before_the_put_leaves_no_engine_directory
  (Xapiand:23c67d9f0): the found is cut at its entry's batch with every written byte kept (the worst a filesystem may
  persist), then a restart: the marker is unlisted with no `strata`, and the retried found replaces it and founds.
  With `strata` before the put, the unlisted marker beside it refuses `path`. The mutant now runs this test; probe
  165802-84ed06 at the round 53 head, after iteration 165800-72b23a (154123-d34b20 cancelled, superseded).
- Iteration 165800-72b23a at Xapiand:23c67d9f0 failed (log ~/.scratch/campaign/jobs/261207-165800-72b23a/a2/log):
  (a) test_replica_list aborted (exit 134): L-T4's writers put every state with no marker, `pending` included,
  which format 2's put refuses (std::invalid_argument); the writer threads catch, print and std::abort. Cause in the
  test, not the code: the contract is the one the format test checks (a pending put with no marker is refused).
  Fixed at Xapiand:15960319e: each pending put carries "marker <k>", so the concurrent checkpoints' merge, publish
  and lookups now carry markers too. The failing job at 23c67d9f0 is the check that fails without the fix.
  (b) async_check: pool.cc [file] /filesystem/ 8 of 7 (held_marker's stat: its own row now), replica_list.cc
  [mutex] /./ 33 of 32 (owed()'s lock; the row's anchor is `.`, so it is counted there with its reason), rows 16 and
  19 lowered (11, 18). Passes locally (a static check, no build).
- Reruns at Xapiand:aebd0fe75 (code 15960319e): iteration 220656-8414dd, c1-engine-dir-first probe 220657-e8184c.
- Next: the reruns; then suite, mutants, C1 rows and split at the head; then (4) the consensus pin.
- Contributor 54 (took over at Xapiand:4f0f07d86, the evidence step). Probe results:
  - Iteration 220656-8414dd at aebd0fe75 passed. c1-engine-dir-first 220657-e8184c failed as required (its log:
    `FAIL test_a_cut_before_the_put_leaves_no_engine_directory`, test_index_delete.cc:799 `strata` exists, :810
    the entry not `pending`): the mutant is killed now.
  - Overhead split 153138-5250e1 (round 52 code, plain x1, ms per found): found_marker_io 0.017, found's holds loop
    0.14-0.28, place_replica's marker_io 0.017 and holds 0.014, staging_io 0.012. The holds loop was the overhead;
    round 53 removed it (and the marker read before place_replica).
  - leader_none and departure_voters x10 each alone at round 52 (153206-e2f4ce): 20 of 20 passed. Their round 51
    suite failures were load, not cause.
  - test_node alone x3 (binary run from .scratch/tn, not ctest): round 52 (155052-49bdc2) failed run 1
    kill_during_create and run 3 autocommit_during_the_shutdown_drain; round 51 (155057-f72cee) failed
    kill_during_create in 3 of 3. abandon and registry passed in all six runs (stops 2.0-2.5 s after Stop 1). The
    same binary's kill_during_create passed in round 52's ctest suite, so the direct run's directory or ports
    differ; the round 53 suite is the evidence, and a ctest failure there gets its own probe.
- msg-15 (consensus read-lease frame sizes): closed by the lead, no impact on Xapiand; nothing changed.
- Evidence submitted at Xapiand:186fd8d0a (code 15960319e), all --for A15:
  - Suite 223928-3e04c9 (full ctest).
  - Mutants (--fails-without, slot xapiand-cluster): c1-leftover-kept 223937-0d148d, c1-leftover-engine 223941-3f6ffe,
    c1-put-unwaited 223945-404479, c1-live-before-sync 223950-1e5596, c1-chain-unsynced 223954-959996,
    c1-start-erases-lost 223958-21149f, c1-record-no-marker 224002-105f6d, c1-old-format-read 224007-c61d40,
    c1-engine-dir-first 224011-2a1133, lt1-tombstone-first 224015-c15d97, lt1-erase-first 224020-63cbc3,
    lt2-reads-markers 224024-77c4d0, lt2-walks 224028-1f0cb7, lt3-corruption-skipped 224032-4dea59,
    lt4-skips-merge 224037-a5ebde, lt4-drops-tail 224042-273dde, c2-start-stops 224046-1de33d,
    q8-rebuild-skips-dots 224051-8bed20, q8-cut-swap-starts 224055-735aed, jt1-next-read-as-removal 224100-d815d6,
    jt3-leave-by-group 224105-7c1009, found-lagging-read 224110-92b629, found-any-group 224115-05bede,
    d5-voters-ignored 224120-4b7daf, d5-founder-unkept 224125-ab6d2a, chunk-open-outlives-term 224130-b3afe9,
    replicas-unserved 224135-a50afb, dup-clock-spans-leaders 224140-e46b5b. q7-start-walks 224204-d538ed is a probe
    (the no-walk script prints no test FAIL line; exit 1 required). Not run: owner-batch-unheld (TSan build only),
    dup-clock-reverted (a historic revert).
  - C1 rows, exclusive, founds/s x3 runs; head in slot xapiand-cluster-bench, master f73f4b937 (src as e9cb1deb4's
    but a test) in c1-split-master with the head's bench: plain x1 224223-12ff0c / 224229-400bdb, plain x64
    224234-86cb68 / 224241-3115fd, full x1 224250-32b092 / 224256-a51dc5, full x64 224301-c217b5 / 224305-35d0fd.
  - Found split at round 53 (probe refs/probes/c1-split-r53b, Xapiand:a93dce810: timers on the chain, the marker's
    write, the waited put, `strata`, the syncs), strict: plain x1 224315-157049, full x1 224319-40fd1f.
  - clean-close A3's write phase (70 indexes, one PUT ?commit each, plain mode as the daemon runs), cluster-only:
    builds master f73f4b937 224330-aa9cdc, round 51 568c2a474 (what clean-close merged) 224338-f84197, round 53
    head plus `unwaited` (c1-put-unwaited) and `nodur` (that and c1-chain-unsynced) 224334-e38df1; timing 5 rounds
    interleaved, strict, 224342-756dad. Scripts ~/.scratch/xapiand/cluster-r53-evidence/a3_{build.sh,writes.py}.
    head - unwaited is the waited put's share; head - nodur the found's durability; master - r51 clean-close's
    2.1x without clean-close.

2026-12-07 (52, performance): C1's found, one durability point (the lead's C1 decision).
- Cause (split jobs 110339-1ee296 plain, 110342-7adf7e full, at head): the found pays 7 device flushes in full mode,
  each ~21 ms on this i9: `put pending` (the list journal's waited append: 3 F_FULLFSYNC, journal README) 62-65 ms,
  the chain (mkdir and a parent sync per directory: 2) 41-44 ms, the marker (tmp, file sync, rename, directory sync:
  2) 42-43 ms. Master's found is the chain alone (2). Lock waits ~0.
- Design. Steps: (1) the chain made, no syncs; (2) the marker written (tmp, rename); (3) their fsyncs through
  plain-mode IOs: each made directory's parent but the index's own, the marker file, the index directory (its sync
  covers the `strata` entry and the marker's name); (4) `put pending`, waited: the one durability point, returned
  before the found answers. macOS full: (3) is fsync alone, and the list's first F_FULLFSYNC flushes the drive's
  cache with it (completion flush-mode.md: F_FULLFSYNC covers another file's writes once synced), so (3) rides (4)
  when the index and the list share a device; on another device, or with no list, one flush_device on the index's
  directory follows (3). Linux and FreeBSD: fsync is the flush in both modes, (3) is durable on return, the calls
  are today's minus the duplicates. macOS plain: fsyncs, as today. Expected: 3 flushes per found (the list's append
  is the floor) against master's 2 at x1 full; at x64 the list's batch is shared, the chain's flushes are not.
- The durable order inverts L3: chain and marker before the entry. A found whose put returned has all three; a marker
  no entry names is a found that never answered: a leftover.
- Power cut between steps, what it leaves and how recovery reads it:
  | Cut | Durable | Recovery |
  |---|---|---|
  | in (1)-(3) | any subset of the made directories and the marker's tmp, name and bytes (macOS: drive order); no entry | start reads only the list: nothing; the caller's retry, or the next found or join at the path, finds the leftover and replaces it (below); directories are reused |
  | after (3), before (4)'s commit | chain and marker (macOS: at the list's first flush); no entry (journal recovery cuts the torn batch) | as above |
  | after (4) | `pending`, chain, marker | L4's `pending`, live marker row: `put live`, stored, created at its wake (unchanged) |
  | after the create, before `put live` | `pending`, marker, the row | as above (unchanged) |
- Leftover rule (place_replica): a marker is listed when the list's entry for its group names this path. Unlisted
  (decodable; or undecodable while no entry names the path, one list pass on that path only): removed, its directory
  synced, then the found places its own. Listed: today's rules (`again` for its own, `path` for another live one, a
  tombstone whose rows are gone frees it). Undecodable and listed: corrupt, as today. found()'s resume runs for a
  listed live marker only.
- Proof: T1 (test_index_delete power_cut) checks the list after the retried create, and that a commit acknowledged
  before a cut survives it; tests for an unlisted live marker of another group, an unlisted torn marker (replaced),
  a listed torn one (corrupt). Mutants: leftover-kept (the lookup skipped: an unlisted marker passes as listed),
  put-unwaited, marker-unsynced, chain-unsynced. Then the four C1 rows at the new head and its split.
- Built (Xapiand:c0cbfaa34, e65cda014): pool.cc make_index_directory (no syncs) + sync_parent + staged_io_options
  (plain); place_replica: chain to the index's directory, marker, plain syncs, macOS-full flush_device only when the
  index is off the list's device (list_device_, read at set_groups) or there is no list, waited put, then `strata`
  and its parent's sync. `strata` last makes "an open that finds `strata` never founds" exact: a leftover never has
  one. held_marker: listed by lookup (decodable) or one list pass (torn). An unlisted marker beside `strata` (a
  pre-list data directory) refuses `path`, never replaced. found()'s resume and found_replica's retry read through it.
  Docs: start-store.md L3, lifecycle and crash rows, L-T1; journal-durability.md's table and the found's cuts.
  Mutants: c1-leftover-kept, c1-leftover-engine (marker_no_entry), c1-put-unwaited, c1-marker-unsynced,
  c1-chain-unsynced, c1-engine-dir-first (power_cut); lt1-marker-first retired (its claim is the design now).
  Iterations: 120058-c5bc96 (GroupMarker incomplete in pool.h: Held defined in pool.cc, Xapiand:284742d51);
  142300-433ee1: power_cut ok (38 cuts), test_replica_list 40 ok, the leftover test's damaged case read another
  record (fixed), async_allowlist rows 21/22 bumped to 7/4 (Xapiand:74125b8a5).
- Round 51's jobs at Xapiand:568c2a474: all nine mutants exit 1 as required (d5-voters-ignored 111557-814664,
  d5-founder-unkept 111602-fa0142, chunk-open-outlives-term 111605-499c00, q8-rebuild-skips-dots 111624-a12ab7,
  q8-cut-swap-starts 111629-03baf3, jt1-next-read-as-removal 111635-c6478e, jt3-leave-by-group 111639-8b29d9,
  q7-start-walks 111644-581db0, dup-clock-spans-leaders 111648-ba9efc). Suite 111553-b8135e: 187 of 189;
  cluster_node_leader_none (test_node.cc:335, both followers leaderless within 1.5 s: missed) and
  cluster_server_departure_voters (test_cluster_node.cc:607, all five root `record`s return nullopt right after
  the root's election; consensus lazy-noop.md says Propose is not deferred, so not NotReady) failed; both passed
  locally at 5db141bd1. Not touched by round 52 (pool.cc only); this round's suite reruns them at its head.
- Split probe for the new found: refs/probes/c1-split-r52 (Xapiand:6e435014c, at 74125b8a5;
  ~/.scratch/xapiand/cluster/c1split52.py adds `split_strata_dir_ms`).
- C1 rows at Xapiand:74125b8a5 (strict, xapiand-cluster-bench; founds/s, runs 0/1/2) against master's:
  plain x1 262.7/295.9/246.7 (143733-aedbae) vs 466-505; plain x64 642.4/671.5/709.0 (143736-0d4e3c) vs 896-953;
  full x1 4.93/4.98/4.58 (143739-7a97c9) vs 5.85-5.94; full x64 8.65/7.91/8.72 (143742-e3d682) vs 12.7-13.7.
  Full improved 1.3-1.6x from round 51 (2.96-3.08, 6.18-6.77); plain did not move. Not closed.
- Plain x1 split, master (probe refs/probes/c1-split-master-r52, Xapiand:2faf91118: 4b305b730 with the bench's
  counters declared outside its cluster-only block, the reason 4b305b730's jobs failed to build) 151902-a2fc02
  against round 52's 143746-fbaa2b, ms per found: open_index 0.90-1.00 / 0.95; open_payload 1.06-1.19 / 1.25-1.29;
  found 0.13-0.15 / 1.24-1.46, the whole gap: put 0 / 0.53-0.56 (all append_batch), marker 0 / 0.33-0.35, chain
  0.13-0.15 / 0.09, strata 0 / 0.08, and 0.2-0.4 unattributed (found()'s and place_replica's two marker_io opens of
  a missing directory, each a thrown ENOENT; write_file's remove of a missing tmp, another throw; a PosixIO built per
  synced parent). Nothing runs twice in open_index and open_payload (both within ~10% of master). Master plain x64
  split 151904-3663a0 running.
- Mutants so far: c1-leftover-kept 143713-fc34de exit 1, its log's `FAIL test_a_marker_no_entry_names_is_replaced`
  (msg from the lead: the tool counts a mutant only on a framework FAIL line; test_index_delete's main prints
  `FAIL <case>` at line start, so every C1 mutant qualifies; a build break exits 126). The other five and the suite
  143710-8ab725 still queued at 74125b8a5.
- The lead's question, each plain durable step's invariant and crash case:
  1. The waited `put pending`: required. Start reads only the list (L7, Q7's no-walk), so a found that answered
     must be listed. Crash case: the found answers (found_replica: the coordinator counts this voter), the put is
     lost to a kernel crash; start never registers G, a voter's frame finds no path (L5), and the voter that may
     have acked forgets G. No other sync on the found's path covers it: in plain mode each fsync covers its own file
     only (macOS fsync, Linux fsync alike), and the create's syncs are another journal's. Cost floor: the list
     journal's append, 3 pwrite + 4 fsync, 0.53 ms; only the journal library can cut it (its README: an append
     makes three barriers where a raw write-and-flush makes one).
  2. The marker's syncs (file and directory, 0.33 ms): the marker must exist and decode once the entry is `live`,
     since start never reads a live entry's marker and the open reads the group's voters from it (RFTHARD2), a drop
     its state, the rebuild its truth (D3). Crash case if unsynced: the entry `pending` survives, the marker does
     not; start erases the entry (L4) and the answered replica is gone. It can join the put's durability point only
     if the `pending` record carries the marker's bytes (L2's put grows 52 + 8 per voter): then start rewrites a
     pending entry's missing or torn marker from it, and the marker's fsync moves off the found to before its
     `put live` (posted, unwaited). A format and D3 change (the entry is a pending found's truth until `live`):
     the lead's call. Saves ~0.3 ms.
  3. The unattributed 0.2-0.4 ms: no invariant; fixable inside the round (one marker_io per found, a stat before
     building an IO for a path that may not exist, the fresh marker written without the tmp/rename, a parent's sync
     as open+fsync instead of a PosixIO): estimated -0.2 ms.
  With 2 and 3: found ~0.75-0.85 ms against master's 0.14, p50 ~2.9 against ~2.3 (~25% fewer founds/s at plain
  x1); the residue is item 1, the list's append. Within 10% needs a cheaper journal append (library) or the list
  entry riding a sync the create already makes (L1's rejected option 4, the host's turn log), both owner-level.

2026-12-07 (51, implementation): B51's pin move, test_group_chunk_group, D5's founding voters, C1's split.
- Pin (Xapiand:0448a8d49, 281c7bd7f, 5db141bd1; pushed; the lead told at 5db141bd1): refs/probes/r41-pin
  cherry-picked (its traceback/datetime hunks dropped: master is past them); strata 7c6f95e2, consensus f6bc278,
  journal a2f10bf, completion 9ca83cc, task 477a7d3, faultlab 0d1d33d (strata's own set). reactor stays 886131b
  (consensus pins d28e5e0 since 6f7d92d, unchanged by this move; builds). API: join_detail::publish through a
  PosixIO (identity.cc's identity_io: full flush, follow/shared admitted, makes the directory first; membership_root's
  incarnation file the same); Groups owns one bulk loop, thread JB (io(k)/scheduler(k) span loops()+bulk_loops());
  rpc Client/Service on bulk_loop_of_node; Groups' fetch posts to the bulk loop; Node drains/flushes every loop; the
  tests' Host has L group loops + 1 bulk, `at(peer)` on the bulk loop. async_allowlist: identity 33, index.hh
  try_grow row gone (strata 7c6f95e2 no longer reaches it), index_delete rows 3 and 9. async_check --strict and
  --owed pass; no_walk_check passes.
- Local suite at the pin (quiet light, build/): 178 of 189 first; ten cluster tests failed on "open journal
  directory" (PosixIO needs the state directory; fixed at 5db141bd1, then all ten pass); the eleventh,
  test_group_chunk_group, is consensus's lazy NoOp (eca5008): a reopened lone voter appends nothing until its first
  write. Lead put the file in the set: the test writes one entry after the reopen, then the same checks
  (Xapiand:e3aa28edc); passes locally; mutant chunk-open-outlives-term (removes `erase_if(s.open, ...)` in
  ShardApplication::advance) fails it at every crash point.
- D5 founder's create with the record's voters (Xapiand:1942f38b0): RFTHARD2 (consensus lazy-noop.md) refuses a
  reopen whose options name another voter set, so the founding voters live in the marker (version 2, 52 B + 8 per
  voter, founder 1-64 voters naming its member, joiner none) and shard_group_options reads them from the marker
  alone; found() sets them from Founding::voters ({1} for a local group); found_replica keeps the group stored
  (Groups::keep). Test: found_writes_nothing checks marker voters {NODE,8,9}, the options' voters and stored(G):
  20 checks pass. Mutants d5-voters-ignored and d5-founder-unkept fail it locally.
- `members` not built: consensus's Driver::state gives the latest membership (GroupState.membership) and the commit
  index, not the committed membership (Core::committed_membership / Worker::membership_at are not exposed). Needs a
  consensus read of the committed membership at the leader (an ask of Detent's consensus owner), or the leader
  answers only once its latest configuration index <= committed, which GroupState does not carry either.
- C1, master rows (strict, founds/s runs 0/1/2): plain x1 465.7/488.1/504.9 (060442-b3e5ae; head 259.8-270.8, master
  1.8x faster); plain x64 896.1/927.6/953.1 (060445-0bcbee; head 592.9-708.4, 1.4x); full x1 5.90/5.94/5.85, p50
  165-169 ms (060447-1cc6f6; head 2.96-3.08, p50 317-329 ms, 1.95x); full x64 060450-c14a2b still queued.
  Split probe (not landed): ~/.scratch/xapiand/cluster/c1split.py instruments found, the list's put (lock, writer
  wait, journal_mtx_ wait, append_batch), the dir chain, the marker, open_index and open_payload; probe commits
  refs/probes/c1-split-head (Xapiand:3bab4bd6b, at 281c7bd7f) and refs/probes/c1-split-master (Xapiand:4b305b730, at
  e9cb1deb). Jobs, own slots (strict, `split_*_ms` lines are per-found means): head plain x1 261207-110339-1ee296,
  head full x1 110342-7adf7e, head plain x64 110346-b62ee5, master plain x1 110352-894e34, master full x1
  110355-ac0823. Not read yet: the next contributor reads them and proposes the fix with numbers.
- Round 49's six mutants (075525..075541) did not run (slot moved by C1's master build, exit 125); `campaign job
  rerun` is held until State is set at the head: rerun them with this round's evidence. C1 probes now use slots
  c1-split-head/master so they never move the quest slot.
- Lead's correction (this round): builds and tests only through `campaign job submit`, never a direct quiet hold.

2026-12-07 (50, implementation): the lead's five points on round 48 (Xapiand:9bc164d94).
- (2) founder_emptied's cause, a deterministic test: `cluster_node_restart_window` (tests/cluster/test_node.cc,
  Xapiand:6826149b4). In-process membership, node 1's fake root now keeps M7's admission records: node 2 restarts
  while the root records boot 777. The root elects only once node 2 asks (E1); its keepalive is answered
  `duplicate`; at 0.8 s after that first answer node 1 steps down for a tick and leads again (E2, its own 2 s window).
  At the parent's clock the restart's retry ends 2.5 s after the first answer while E2 still answers `duplicate`:
  refused (any E2 answer past 2.5 s refuses it, so the parent fails whatever E2's exact time). With d0a7e33b5's
  per-window clock it waits E2's window out and is admitted (checked: admitted, at >= E2 + 2 s, the root's boot
  now 1002). Mutant `dup-clock-reverted` reverts d0a7e33b5's four src/cluster/membership_* files (the parent's
  clock) and runs it; `dup-clock-spans-leaders` also applies.
- (5) tests/test_node.cc: arm64-flakes' Xapiand:7001d656f ported (applied cleanly), Xapiand:93d871e81. Class swept:
  every case holding a turn over an unrefreshed write. Two more on this branch: the half-closed count
  (apply_unrefreshed + dirty check) and the half-closed list commit's child (autocommits waited, exit 6; marker
  refreshed, exit 7).
- (4) IndexRecords::read_index (src/cluster/shard_map_view.h), RecordRead {unknown, present, absent; root index;
  Founding per shard}; ShardMap reads it by the placement record op (never the cache), foundings_of shared with
  record_index; server.cc binds it. Founder's `record` check: `DatabasePool::found_replica` (pool.{h,cc}); retry
  first (G's live founder marker: ok, no read), then the read: unknown or index < caller's root index -> `unknown`;
  absent, no such shard, another group or incarnation, or this node no voter -> `record`; else place_replica.
  `place_replica` is now the one writer of entry, chain and marker for found, found_replica and join_replica.
  Test `test_a_found_writes_nothing_until_the_record_names_it` (test_index_delete); mutants found-lagging-read,
  found-any-group. The lt1-marker-first mutant's pattern follows the move (`return Placed::written;`).
- D5 (1) served: `found`, `replica_join`, `leave` through `cluster::ReplicaCalls` (src/cluster/replica_calls.*, in
  xapiand_cluster_rpc), Node serves it (NodeOptions::replicas), Server::set_replicas, manager.cc's PoolReplicas
  (run_detached tasks; a throw answers `internal`; joiner's cluster from Server::cluster()). Test
  `cluster_rpc_methods_replicas`; mutant replicas-unserved. shard-rpc.md lists methods 0x5853000a-10.
  Commit Xapiand:5b7c7d39d. async_check --strict --owed: unclassified 0 (pool.cc's file row 6 -> 5).
- Not built (next contributor): `members` (the group's committed membership at its leader, consensus); the
  founder's `create` with the record's voters (shard_config opens a founder with {member} alone, rf 1: an rf-3
  founder needs the voters in its marker or read at open); the coordinator's table (ShardMap::create, `found` to
  each voter, 201 on a quorum, 503 Retry-After); the binding's tables; J-T2, T2, T3, T8; the found of G2 over a
  live G1 marker refuses `path` (the table's "G1 on positive evidence finishes" waits for D8's reconcile).
- Local (quiet light, not evidence): restart_window passes (second election 996 ms after the first answer, admitted
  at 3497 ms); cluster_rpc_methods_replicas 17 checks; found_writes_nothing 17, stale_leave 17, uncommitted_join 10.
  Mutants failed locally: dup-clock-reverted (the parent's clock: "refused 2501 ms after the first answer", the CI
  run's 2.5 s signature), found-lagging-read, found-any-group, replicas-unserved.
- CI run 47860086300 at Xapiand:42e970ab5 (round 49's code): "Unit tests under TSan" green (the replica list's
  one-owner fix, test_replica_list L-T4 included), ThreadSanitizer, ASan+UBSan, E2E green; Build + unit + smoke and
  ASan unit tests still running when this round pushed.
- Round 47's mutants all failed as required (exit 1): lt1-marker-first 060248-3afd61, lt1-tombstone-first
  060250-0be1bb, lt1-erase-first 060253-e3d495, lt2-reads-markers 060256-363901, lt2-walks 060259-99f54c,
  lt3-corruption-skipped 060302-664eff, lt4-skips-merge 060305-47e64f; lt4-drops-tail and c2-start-stops queued.
- Jobs at Xapiand:5560c54d8 (`--quest cluster`): tests 261207-084354-c7c2cc (--for A15,A10; adds cluster_node_*,
  cluster_shard_map_*); `--fails-without`: dup-clock-reverted 084356-ef0746 (A10), found-lagging-read 084358-501e14,
  found-any-group 084400-6b7c97, replicas-unserved 084401-91ff54 (A15).
- Machine: exclusive holds back to back all session; a local light build was stopped once for a waiting strict job.

2026-12-07 (49, implementation): CI run 47839865867's two failures at Xapiand:919a190bc, D193 (1)'s no-walk check, D5 (1).
- (1) TSan, test_replica_list: cause confirmed, the lead's reading corrected in one point. journal.h:80 says
  "Synchronous, single-owner": an ArtifactRead's constructor (artifact.h:366) bumps the OwnerSession's
  mutation_sequence and reads `failed`, as start_append (journal.h:396) does. The checkpoint read held only the
  reader's base_mtx_ (not the list's mtx_, released before the read); the batch held only the writer's role. Lookups
  (wake, L5) and for_each (start, registration) raced the same way. Chosen: every journal call goes through one owner
  (`journal_mtx_`), because no journal API gives a reader a session of its own (a second Journal would need the
  owner lock; reading the artifact file directly bypasses the journal), and the checkpoint stays on disk (no 46 B per
  replica in memory). Lock order journal_mtx_ then mtx_; nothing waits for the owner holding mtx_ (lookup checks the
  changes, releases mtx_, then takes the owner). Cost: a lookup that misses the changes waits for at most one batch's
  barrier or one checkpoint's publish+verify+swap; unwaited puts and erases never wait. Code Xapiand:edcdcf807
  (replica_list.{h,cc}, journal-durability.md, async_allowlist 28 -> 32). Test
  `test_reads_beside_batches_and_checkpoints_share_the_journal` (2 waited-put writers, 2 lookup readers, a pass
  thread, 8 checkpoints): local 134,731 lookups, 864 passes, 40 checks pass. Mutant owner-batch-unheld (TSan build
  only, BUILD_DIR): no local TSan build (a full -DTSAN=ON Xapiand build took the light slot the M1/A3 strict job
  waited behind; stopped); the proof is CI's TSan unit row at this push, red at 919a190bc on L-T4.
- (2) cluster_process_founder_emptied, TSan only: not the replica list (no src/cluster change in
  8a98c12f3..919a190bc; the test is on this branch only, not master; passed in the TSan unit row at 8a2259644,
  cd3549628, 8a98c12f3 and c9ad1bbbc, failed at 919a190bc; passes locally at head, 47 s). Nodes 2, 4, 5 restarted,
  then each logged `refused: duplicate` at 44.40-44.43, 2.25-2.5 s after reaching the root at ~41.9; node 3 was
  admitted (42.46), the root lost its quorum when they exited, so `token create` found no leader. M7's clock:
  the leader answers `duplicate` for 2 s from its election (liveness duplicate_window); the node ends 2.5 s after its
  first `duplicate` (duplicate_retry). A single election cannot refuse a restart (the answer comes after lead(), so
  the retry outlasts the window), so the failing run met a later election's window (node 3's log shows the root's
  liveness flapping 43.68-44.94); the clock ran on across it (membership_node.cc:292-309). Fix Xapiand:d0a7e33b5:
  a `duplicate` answer names its leader's election (KeepaliveAnswer.number, unused for duplicate), and
  DuplicateClock (membership_admission.h, replaces duplicate_ends) starts again for another leader or election; a
  hello's refusal names none and keeps its window. Test: test_membership retry (a later election at 1.9 s refuses
  only at 4.4 s); mutant dup-clock-spans-leaders failed it locally (4 of 19). Local: cluster_membership_*,
  process rejoin, admission, founder_emptied, leader_restart, cold_lagging pass. Which election moved in the CI run
  is inferred from the timeline, not logged.
- (3) CI run 47849026721 at Xapiand:dbdcd838d (cancelled by this round's push after these ended): "Build + unit +
  smoke" green (cb6e2640e's async rows hold), E2E, ASan+UBSan and ThreadSanitizer green; "Unit tests under TSan"
  failed 1 of 185: test_replica_list, the same race (ArtifactRead beside start_append, replica_list.cc:115);
  founder_emptied passed there (49.8 s): 1 failure in 6 TSan runs on this branch, a timing hazard, not a
  deterministic break. Log: ~/.scratch/xapiand/cluster/tsan-dbdc.log.
- D193 (1), msg from the lead (Q7): the no-walk check is an inline command in .campaign/xapiand/state.json (the
  `no-walk` check, `! git grep -n "expand(Endpoint::cwd" -- src`), not a file. Its replacement is
  harness/cluster/no_walk_check.py (Xapiand:e8bec17f7): fails on `expand(Endpoint::cwd` in src, `indexes_under` in
  src/database, and any directory walk there (directory_iterator, opendir/readdir, fts, ftw, glob,
  scan_directory) outside three named functions: RebuildWalk::walk (the offline rebuild, the only data-root walk),
  index_delete::intents (the `.deleted` directory) and has_bundle_files (one index's own directory). Passes at head;
  mutant q7-start-walks (a recursive_directory_iterator(".") at start_replicas) fails it locally. The lead points the
  check at `python3 -I harness/cluster/no_walk_check.py`.
- D5 (1), Xapiand:094332916: shard RPC methods `found`, `replica_join`, `leave`, `members` (rpc.h, method_count 16),
  envelopes FoundRequest, ReplicaJoinRequest (with ShardMembership), LeaveRequest, MembersRequest, MembersAnswer,
  ReplicaAnswer (ok, done, path, held, record, unknown, member); codec, malformed, mutation-loop and fuzz decoders
  and seeds (decoders 25). Local cluster_rpc_methods_* pass. Not served yet.
- Jobs at Xapiand:90aa22f83 (`--quest cluster`): tests 261207-075516-eab0aa (--for A15,A10); `--fails-without`
  mutants q8-rebuild-skips-dots 075525-7193ed, q8-cut-swap-starts 075527-77e058, jt1-next-read-as-removal
  075531-bc2d2d, jt3-leave-by-group 075534-72eb78, q7-start-walks 075538-9bf2a2 (A15), dup-clock-spans-leaders
  075541-b07988 (A10). owner-batch-unheld not queued (TSan only).
- D5 left (next contributor): the server's binding (an interface the pool implements, set by manager.cc as
  set_records is; found with the founder's `record` check needs a pure record read with its root index, which
  IndexRecords lacks: record_index creates); `members` from the group's leader (consensus's committed membership);
  the coordinator's and the binding's tables; J-T2, T2, T3, T8. Open item (5) of round 48 stands.

2026-12-07 (48, implementation): the lead's rebuild ruling (Q8 (b)), then D5's calls.
- Code Xapiand:cb6e2640e: `rebuild_replica_list` (src/database/replica_list.{h,cc}): one walk of the data directory
  (skips `<journal>`, `.replicas*`, `.deleted`, each replica's `strata`; follows symlinks, each inode once), live
  marker -> `live`, tombstone -> `dropping`; fresh list in `<dir>.rebuild`, checkpointed, old moved to `<dir>.old`,
  fresh renamed in, parent synced, `.old` removed; the old list's owner lock held throughout (Busy, exit 75, while a
  node holds it). `open_replica_io` refuses a start that finds `<dir>.old` and no list (R94). CLI `xapiand replicas
  rebuild -D DIR` (src/opts.cc). Docs: journal-durability.md "The replica list", start-store.md Status, site options.md.
- Test: test_index_delete `test_a_rebuild_lists_a_data_directory_made_before_the_list` (pre-list directory: nothing
  registered or stored; rebuild refused while a node runs; rebuild; every index registered, stored, listed live and
  serving 5 docs; cut swap refused at start, a second rebuild whole). Mutants (harness/cluster/replica_list_mutants.sh):
  q8-rebuild-skips-dots, q8-cut-swap-starts; both failed it locally (quiet light), the test passed (39 checks).
- Found while checking: async_check --strict failed at round 47's code (replica_list.{h,cc}: 57 hits unclassified;
  CI's build-test step runs it). Rows added in the same commit; --strict --owed with strata's extern passes locally.
- Round 47's tests job 261207-060246-477623 passed (exit 0). C1 at head (Xapiand:8cc96397c) done, strict, founds/s
  runs 0/1/2: plain x1 270.8/259.8/270.5 (060337-172fc6); plain x64 708.4/684.3/592.9 (060410-e8c33e); full x1
  2.96/3.07/3.08, p50 317-329 ms (060415-58628e); full x64 6.77/6.18/6.41, p50 8.1-8.9 s (060420-00799e). Master rows
  060442..060450 still queued; the nine mutants 060248..060310 still queued.
- Rebuild's evidence not submitted: `--for A15` is held until State says ready for review, which the lead reserves
  for A15 whole. Commands for the round (build as round 47's, `--target ... xapiand`): tests `sh -c 'ctest
  --test-dir build-ninja -R "^test_(replica_list|index_delete|pool|node)$" --output-on-failure'`; `--fails-without`
  `bash harness/cluster/replica_list_mutants.sh NAME` for q8-rebuild-skips-dots, q8-cut-swap-starts,
  jt1-next-read-as-removal, jt3-leave-by-group.
- D5, the replica's side in the pool (code Xapiand:e6a58aedc): `join_replica` (joiner's table: refuses `member`
  unless member_gone attests m0 gone, then leaves m0 first; `path` for another live marker or an unfinished drop;
  `held` for a row with no marker; put pending waited, chain, joiner marker, Groups::keep), `leave_replica` (keyed
  by (G, m); stale or absent: done; installed: drop_local, the drop without the root's record; joined, never
  installed (pin answers not_found): drop_files then Groups::unkeep, new), `check_member`, `member_gone`
  (shard_group.{h,cc}), GroupMembership. Tests (test_index_delete): J-T3 `stale_leave` (17 checks), J-T1
  `uncommitted_join` (10 checks), both pass locally; mutants jt1-next-read-as-removal, jt3-leave-by-group.
- CI run 47839865867 at Xapiand:919a190bc (round 47's code): `async_check --strict` failed (the replica list's
  unclassified hits; fixed at Xapiand:cb6e2640e) and "Unit tests under TSan" failed; its log was not served while
  the run's ASan unit job still ran: read it first (`gh run view --job 146700575384 --log`) before new work. Not
  pushed this session (a push cancels the run in progress; the round is not whole).
- Groups::unkeep (src/cluster/groups.cc) is new code on the loops: test_node and the cluster tests were not run
  locally; the round's tests job should add them.
- D5 left (where the next contributor starts): (1) shard RPC methods `found`, `replica_join` (Method::join is the
  node join's), `leave`, `members` in rpc_methods.{h,cc} + rpc.h's enum, codecs and fuzz seeds, served by the server
  calling the pool's functions; (2) the founder's `record` check (the root's record names this node a voter at or
  past the index) and `found` with the coordinator's table (ShardMap::create then `found` to each voter); (3) the
  binding's tables at the shard leader (repair's change -> `replica_join` -> change_membership) per Q9 (a); (4) J-T2
  (faultfs crash at each join and leave step; copy T1's PowerCut harness in test_index_delete.cc), T2, T3, T8 (need
  (1)-(3) and multi-node, tests/cluster/test_cluster_node.cc); (5) open item for review: a leave of a never-installed
  replica takes no path gate, so an install in flight from the old leader could race its move (the leader stops
  sending once the removal commits; not proven).

2026-12-07 (47, implementation): step 5's replica list (L1-L8, L-T1..L-T4, C2, C1) as the first commit series;
D5's calls are left for the next contributor (scope rule: the whole is past ~300k tokens).
- Merged master (Xapiand:72d2bad6a). Code Xapiand:789f02ea5: src/database/replica_list.{h,cc}; wiring in pool
  (found, drop, finish_moved, set_groups/start_replicas, register_indexes, wake), shard.cc (`listed_live` once the
  group is stored), manager.cc (a damaged list stops the start, EX_DATAERR); indexes_under, finish_drops and the
  drop note deleted. Docs: journal-durability.md "The replica list", index-delete.md, distributed-search.md,
  start-store.md Status. Harness Xapiand:6c045d553: harness/cluster/replica_list_mutants.sh (nine mutants),
  harness/cluster/found_bench.cc (C1; a job copies it to tests/test_found_bench.cc at master and at head).
- Local (quiet light, not evidence): test_replica_list 32 checks, test_index_delete 595 (38 power cuts),
  test_pool 2672, test_node 3434, async_check unclassified 0.
- Jobs at Xapiand:8cc96397c (all `--quest cluster`): A15 tests 261207-060246-477623 (replica_list, index_delete,
  pool, node); mutants `--fails-without` (harness/cluster/replica_list_mutants.sh NAME): lt1-marker-first
  060248-3afd61, lt1-tombstone-first 060250-0be1bb, lt1-erase-first 060253-e3d495, lt2-reads-markers 060256-363901,
  lt2-walks 060259-99f54c, lt3-corruption-skipped 060302-664eff, lt4-skips-merge 060305-47e64f, lt4-drops-tail
  060308-d4dbae, c2-start-stops 060310-c61b87 (all nine failed locally as required). C1 strict, `N CONCURRENCY` x3
  runs: head plain 200x1 060337-172fc6, plain 512x64 060410-e8c33e, full 40x1 060415-58628e, full 256x64
  060420-00799e; master (bench copied by --ref) 060442-b3e5ae, 060445-0bcbee, 060447-1cc6f6, 060450-c14a2b, after
  the head jobs so the slot rebuilds once. Local smoke (light, loaded, not evidence): head plain 67/s x1, 249/s x64;
  full 2.2/s x1.
- Where D5's calls start (next contributor): docs/design/shard-group-host/join-leave.md, found/join/leave/members.
  The list's API they use: `ReplicaList::put({group, member, pending, path}, true)` before a join's marker,
  `put dropping` before a leave's tombstone, `erase` after; `DatabasePool::found` (pool.cc) is the local found's
  shape to copy. J-T1..J-T3 not started. The leave-row steps (`V` rows, the ack) wait for strata-leave-rows' pin:
  the seam is `DatabasePool::drop_files` (put dropping, then the tombstone), where a leave's row write goes before
  the tombstone; nothing is stubbed.

2026-12-07 (46, design): step 5's design per the lead's 2026-12-07 ruling (option (a)). No uncommitted work was left.
- docs/design/shard-group-host/start-store.md: the replica list (D6's start store, R76; R77's wake), a
  journal::Journal at `.xapiand/replicas`, group -> (member, state pending|live|dropping, path); L1-L8, the entry's
  lifecycle, crash points, tests L-T1..L-T4, files; Q6-Q8. docs/design/shard-group-host/join-leave.md: D5's calls,
  found/join/leave tables on both sides, positive evidence for a member (next_incarnation > m), crash points, tests
  T2/T3/T8/J-T1..3; Q9, Q10. Linked from shard-group-host.md D5, D6.
- Bench harness/cluster/start_store_bench.{cc,sh} (Xapiand:7aab648f6): before = Xapiand:7a963cd2b's start
  (indexes_under copied from pool.cc:610-629, plus one marker read per index); after = the list. Calibration under
  light (not evidence, loaded host): walk 107-122 us/index listing + 54-387 us/index marker reads warm at 20k; tree
  setup 2.5 ms/index, so the walk's tree is 200k (1M would not fit a 30-minute setup job); list at 20k: recover
  0.11-0.12 us/index, wake lookup p50 0.034 ms, checkpoint 46 B/index.
- Jobs: 261207-014545-c5424b tree 200k (light), 261207-014553-39a794 walk 200k (strict, after it),
  261207-014557-e9b65b list 1M (strict), 261207-014600-45d185 list 4M (strict), 261207-014610-2fcc42 removes the
  tree (after the walk; if the walk fails, `harness/cluster/start_store_bench.sh clean 200000` by hand).
- Jobs done at Xapiand:7aab648f6 on host kronuz (Intel i9-9980HK MacBook), strict holds: walk 200k start 76.0 s
  (380 us/index: 102.8 listing + 283.4 marker read); list start 0.041 s at 1M, 0.170 s at 4M (0.040-0.042 us per
  replica); wake lookup p50 27-30 us, p99 37-68 us; checkpoint 46 B/index; a found's extra append 0.63 ms plain,
  63 ms full (1.0 ms per put in a batch of 64). Projected: the walk at 1M (380 s) and 4M (1,520 s), the list at
  200k (8 ms). Calibration numbers not used. The tree's removal 261207-014610-2fcc42 never ran; the lead requeued
  it as 261207-035445-b9c3ed (reads skipped); the 200k tree still stands in ~/.scratch/xapiand.
- Next: the lead's design check; Q6-Q10 stay open.

2026-12-07 (45, after the lead's msg: round 45 green): A15 rows recorded (tests 261207-002935-22d565 passed, mutant
  261207-002939-bd532c failed as required, CI run 47780883759 at Xapiand:8a2259644 green on every row). Merged master
  (Xapiand:0442032b1, clean: CMakeLists split sources, arm64.yml, datetime_msgpack, generate_terms,
  test_index_delete_node, the campaign's files); pushed for CI. Step 4's remaining pieces all wait (Blocked on).

2026-12-07 (45): fresh contributor; round 44's jobs, CI run 47763007394 (at c9ad1bbbc).
- Round 44's jobs (lead): 261206-225013-775d35 passed; mutants 225016-4f5ce9, 225021-ede6e8, 225024-0cf49d,
  225028-98f5ad failed as required; ASan probe 224935-37c27d passed 3 of 3 on macOS (no local repro).
- CI run 47763007394: two failures, both in code only this branch has (src/cluster/groups.cc is not on master;
  master's last CI at Xapiand:072c891c2 was cancelled, its sanitizer rows never ran this code).
  (1) TSan, cluster_server_root_grow_reopened: data race on consensus `Core::leader()` (core.h:324). Read by
  `Groups::node_of` (groups.cc:228) from strata's install fetch hook on the chore thread JC00 (stage_image stages
  on the chore, install.hh:267 window_awaiter calls `loop.fetch`), written by `Core::follower` on the loop JL.
  `node_of` also reads the loop's `heard` map. Cause: the fetch hook read the loop's state on whatever thread
  strata called it from (the pin on the loop, the stage on the chore).
  Fix: the hook `asio::dispatch`es to the group's loop first (inline when already there), then posts the lane's
  fetch to the peer's loop as before; `node_of` throws a logic_error off its loop, so any off-loop caller fails
  loudly. Class (strata/transport hooks reading a loop's state): send, send_transfer (driver dispatch, on the
  loop), open_of, member_of (transport, on loop_of_group, the same mapping as index_of), every
  `driver().state` caller in src (membership_root.cc x5, shard_group.cc next_chunked_id: each schedule_on the
  loop first); only fetch was off the loop. Test: cluster_server_root_grow_reopened (B39: each learner installs
  the leader's checkpoint, so every stage fetches from the chore); mutant r45-fetch-off-loop (the dispatch removed,
  the check kept) must fail it.
  (2) ASan+UBSan, test_index_delete 2 of 258: `strata::group: a blocking open ... waits on itself` (group.hh:752)
  in test_a_drop_killed_at_each_step_leaves_all_or_nothing and test_a_power_cut_at_each_marker_step (round 44's CI:
  two other restart cases). Cause: `task::blocking_scheduler::runs_here()` is "true on the thread that drives it
  (the constructing thread until a drive())" (task drivers.hh:219). `Groups::Chore` is constructed by
  open_locked on the thread of the first hosted group's open (ShardGroup's constructor via chore(group)), which
  then calls `open_blocking` on the same thread: if the chore's new thread has not yet entered drive(), strata's
  `chore_.runs_here()` names the opening thread and refuses. Each test restart is a fresh Groups, so a fresh race;
  ASan's slower thread start widens it. Fix: Chore's constructor posts one call and waits for it, so it returns
  once its thread drives. Evidence: CI's ASan row, red at the branch's last two runs (2 of 360 at 2d0bd29a8, 2 of
  258 at c9ad1bbbc, four different restart cases), must go green at this push. A local test does not discriminate:
  a test_shard_group check (20 fresh Groups x 33 chores, runs_here() from the opening thread right after the open)
  passed 154 of 154 with the wait removed on macOS (every chore drives before open_locked's loop round trip
  returns), so it was dropped (Xapiand:937d3b528). async_allowlist: a row for the constructor's wait
  (driving|std::promise<void>*, 2); local `async_check.sh --strict`: unclassified 0, no error.
- Built (Xapiand:7bdd4a9db). Local (quiet light, RelWithDebInfo): root_grow_reopened x2 passed (6 of 6, grown in
  13.1 s); mutant r45-fetch-off-loop locally: 3 of 6 FAILED (CHECK(grown) at :554 after 20.1 s, :570 x2).

2026-12-06 (44): fresh contributor; round 43's jobs, CI at 2d0bd29a8, B56.
- Round 43's jobs (all 261202-, at Xapiand:64cfa932b, code c4911e7fc): 114542-bcdb3b passed (7 of 7: test_index_delete,
  cluster_server_root_id/first_token/stored_closed/stored_set, cluster_process_journal_layout/root_layout). Mutants
  failed as required, each on T1/T4 checks after a clean build (check_kills.sh): 114549-ca21ce t4-unfinished-at-start
  (:294 not_found, :295 holds, :302, :303), 114600-ce59e2 t4-note-decides (:1106 whole == live, :1115, :1116),
  114611-1f90b2 t1-no-tombstone (:1106, :1115, :1116). Gate: 114623-aada64 cluster RED (read, search, aggregations,
  failover, replay: steps 5-7 unbuilt; membership and history pass), 114625-c05883 no-walk green.
- CI at 2d0bd29a8 (run 47004245979), the first since step 3 to get past the build (earlier runs failed compiling
  test_index_delete_node's JOURNAL_DIRECTORY, fixed by the lead):
  (1) async_check --strict: pool.cc:564 `::mkdir` unclassified, and six rows over their counts (pool.cc mutex `.`,
  the drop rows, `fs`; main.cc's `.xapiand/journal` stat; groups.cc open_mutex_ 10 of 8; groups.h 3 of 2). Fixed at
  Xapiand:041011326 (R85); local `async_check.sh --strict`: unclassified 0, no error. The unit-test and smoke steps
  never ran on Linux RelWithDebInfo since step 3: this push is their first run.
  (2) Unit tests under ASan+UBSan: test_index_delete 2 of 360 failed, both `threw strata::group: a blocking open on
  the loop, the group's chore or under the index's write lease waits on itself` (group.hh:751), at the kill sweep's
  `tombstoned` restart and in test_a_start_resumes_no_delete_from_a_torn_intent; TSan (same Debug -O1) passed;
  macOS RelWithDebInfo passes. Both follow a fork in the parent process. Cause unknown: probe 261206-220956-4ca35b
  builds Debug -O1 ASan+UBSan on macOS and runs the test x3. Next: if it reproduces, trace which thread opens
  (task::current, the chore's driver id) at the throw; else read the Linux run's ASan log at the next CI.
- B56 (lead): the scan and pending leaves cannot be built in this set as D7 says. The root accepts only strata's
  keys (records.hh:442-463), so a pending leave row is a strata record kind, like Q2; the node record's attributes
  (in the set) are read on every 250 ms refresh, so not those. S3 and S5 at start need the list of live markers,
  which only a walk or step 5's start store (R76) gives. Lifecycle tables and the owner split:
  docs/design/shard-group-host/reconcile.md (Xapiand:eeb7e9a44); questions Q3-Q5 under Blocked on. No code for
  the mechanism before the design check.
- Merged master (Xapiand:3a0299128, clean: workflows, README, site, the campaign's files).
- test_node's stop-bound flake (lead: 1 in 4 at 2d0bd29a8, cluster-side): not in this round's path; not looked at.
- Lead (msg, 2026-12-06; quest file at Xapiand:2e6cedf11): Q3 yes (leave rows are Q2's strata quest's), Q4 yes (S3/S5
  wait for step 5's start store), Q5 yes; the ASan failure is this round's. Answered: Q5 built, ASan below.
- Q5 built (Xapiand:74db43bbf). Root read (R1): `RootRecords::index_at` answers `membership::RootRead` (present or
  absent at the applied index read in the same read_applied, unknown off the leader, on a throw or an invalid
  path); the placement answer carries `root_index` ("i"); `ShardMap::read` (never the cache) maps no answer,
  index 0 or corrupt bytes to unknown; `record()` shares the decoding. Reconcile: src/cluster/reconcile.{h,cc},
  `decide(replica, self, record, answer)` -> nothing, keep, leave, ask, unclaimed, finish, remove; the record is
  `unread` at an epoch move. T9a: tests/cluster/test_reconcile.cc (table: every D8 row; unknown: 160 inputs do
  nothing; evidence: implications per act), test_shard_map `read`, rpc_methods codec with root_index. Local
  (quiet light): reconcile 1143 checks, rpc_methods codec 41, shard_map read 11 pass. Mutants (specs in
  .scratch/xapiand/cluster-r44): r9-unknown-as-absent 159 FAIL lines, r9-tombstone-named-by-leave-removed 27,
  r9-unread-as-absent 11, each in table/unknown; r1-read-unknown-as-absent (shard_map read) not run locally.
- ASan probe 261206-220956-4ca35b timed out building (218 of 269 at the 30-minute bound, load ~64); rerun with
  --force as 261206-224935-37c27d (incremental in the slot's build-asan).

2026-12-02 (43): fresh contributor, step 4's start reconcile (B55, D8, T4).
- D8's start cases (docs/design/shard-group-host.md D8's table, its last paragraph, the crash points), and what
  each needs:
  S1 any marker, scan unknown: nothing. Needs the root's scan (D8: `scan(node, full)`), not built.
  S2 live (G, m), a pending leave names G dropped: leaves, acks. Needs D7's pending leaves and Q2 (strata's `drop`
     answering its membership, outside the set).
  S3 live (G, m), a record names G and this node: keeps. Today's start keeps every live marker; testable only
     against a scan.
  S4 live (G, m), a record names G without this node, or a pending leave names m removed: asks the group's leader
     (`members(group)`, D5, step 5).
  S5 live (G, m), no record names G (start only): closes, reports unclaimed. Needs the scan and D6's start store
     (R76); T10.
  S6 tombstone, an answer: finishes its steps (move, rows, files) and acks; removes the tombstone once neither a
     record nor a pending leave names it. The B55 half-drop is this row's local half: the crash point "tombstone:
     never opens; finishes the steps". Built this round; the ack and the scan-gated removal need D7.
  S7 a directory with no marker: empty goes; holding files is logged, never opened. Start finds no such directory
     without a walk (no-walk); the drop's own directories are removed by its steps.
  This round: S6's local half, at rf 1 (T4's rf-1 sweep). S1-S5, S6's ack, and T4's rf-3 half go under Blocked on.
- Built (Xapiand:c4911e7fc): the drop writes a note `<journal>.deleted/<group>.drop` (the path and a newline, via
  write_file: tmp, sync, rename, directory sync) before its tombstone, and removes it last. `finish_drops` at
  set_groups reads each note (`finish_noted`): tombstone of the note's group at the path and files still there:
  moves them, then rows, files, tombstone, note; files already moved: the same from the rows on; a live marker
  (the tombstone never durable): the index is whole, only the note goes; a `.drop.tmp`: a note never published,
  removed. A path on another volume is refused before the note (it used to leave a tombstone). The drop's steps
  gain `tombstoned` (between the tombstone and the move). write_marker/read_marker now use write_file/read_file
  (shard_group.*), one implementation. docs/mechanisms/index-delete.md: "The decision and the atomic step".
- Tests: T1's power-cut sweep cuts the move too (PowerCut::move refuses once the power is off; the model attaches
  its seams before set_groups so the start reconcile reads the faultfs markers); it checks the outcome follows the
  tombstone (whole iff the marker read after the cut is live) and that a retried drop finds a gone index
  not_found. The kill sweep: killed at `tombstoned` now ends gone. Local: test_index_delete 427 checks pass.
- Mutants (.scratch/xapiand/cluster-r43/*.json): t4-unfinished-at-start (finish_drops skips notes): locally the
  kill sweep at `tombstoned` (:294 pin not_found, :295 holds, :302, :303) and T1 at the window (:1104
  not_available, :1110 the retried drop, :1112-1115) fail, 11 checks, nothing else. t4-note-decides (a note
  finishes a drop over a live marker): locally only T1's `whole == live` (:1106) and the found after it (:1115,
  :1116) fail; the kill sweep passes (its kills fall before the note or after the tombstone).

2026-12-02 (42): fresh contributor; the suite at B54's fix, T1, the A15 jobs without the pin.
- B54 closed: root_grow and root_grow_reopened pass at Xapiand:ab2b4e595 (261202-044744-0467f5); root_grow fails at
  refs/mutants/b54-wire-at-bind (261202-044758-7b27ea).
- Cluster suite at Xapiand:2bd7b9542 (B54's fix), probe 261202-052123-77ae23: 81 of 82 (13 failed at e78d6c834).
  The one failure, cluster_process_admission "the copy opens no journal host": the copy holds an empty
  `.xapiand/groups`. Probe (.scratch/xapiand/cluster-r42/probe_process.py, admission-probe.log): the copy holds no
  root replica (no `.xapiand/root`), and the directory is empty. Cause: `DatabasePool::set_groups` (round 39, was
  set_journal) creates the host's directory at start for its device and inode (J1b's another-spelling refusal),
  as set_journal made `.xapiand/journal`; the host never opened. Not B38, not B45, not a host open: the check's
  proxy was too strict. Fixed in the test (Xapiand:2947cef59): the directory holds nothing (ruling R82). Passed
  locally after.
- T1 (Xapiand:f031a901a), tests/test_index_delete.cc `test_a_power_cut_at_each_marker_step_keeps_the_marker_first`:
  `PowerCut`: markers on faultlab's faultfs (one filesystem), the directories the pool makes (`directory_ops`) on
  the disk and in a model that loses, at a power cut, each one made since its parent's last sync, with all under
  it; `power_off_after(k)` cuts every marker and directory step (a model step checks the power, its sync is a
  faultfs mutation); `crash()` keeps only synced names and bytes (names/sizes durable, epochs none) and the disk
  follows. A fake `IndexRecords` names group 42 (43 after its drop). Create (then a commit and a clean close: the
  last point is the close's power loss): the retried create founds 42 and keeps the committed write. Drop: the
  index is whole (the retry deletes it) or gone; 42 is not held; a create founds 43 with no document. 22 cuts,
  79 checks, pass locally. Mutant specs (.scratch/xapiand/cluster-r42/*.json, made by mutant.py with no checkout):
  t1-row-before-marker (found writes no marker; the open writes it after `stored()`), t1-no-ancestor-sync,
  t1-no-tombstone. Local (quiet light, try_mutant.sh): each fails T1: no-ancestor-sync and row-before-marker at
  the retried create ("would found group 2a, which the journal already holds with no marker here"),
  no-tombstone at the create after the drop (it founds 42, not 43).
- msg (coordinator, round 42): 060437-847de0 "failed" only at build (shard.cc:314 `founded` undeclared): mutant.py
  wrote each edit from the base, so a file with several edits kept only the last. Fixed (edits accumulate per
  file); rebuilt refs/mutants/t1-row-before-marker (8cb02f992, the code run locally) and t12-grouptable
  (8fc62f738: builds, and locally fails T12's `per <= 64.0`); the old t12 job a8e4dd cancelled; resubmitted
  062947-4cb777 and 063321-c75218 (--force: the State held them; no code changed). The other six mutants have one
  edit each. Kill check per ended job: .scratch/xapiand/cluster-r42/check_kills.sh JOB... (build exit, then the
  test's FAIL lines). So far 060445-815567 (no ancestor sync): build 0, T1's checks fail (test_index_delete.cc
  :1044 group == 42, :1046 docs, :1090 holds(42)).
- Found for step 4 (T4, D8), not tested here: a power cut between the tombstone's write and the move leaves a
  tombstone over a whole index; the pool then answers not_available ("being deleted") to the open and to the
  client's retried drop (its pin is DB_OPEN), until D8's reconcile finishes the steps. The faultfs model cannot
  cut between them (the move is on the disk). Also: faultfs models full flushes; under the default plain flush on
  macOS a directory sync persists nothing across a power cut (D177's choice), so T1 holds under
  `--full-flush-ordering`.

2026-12-02 (41): fresh contributor, B51's pin move and round; the lead's message (round 41): root_grow once at
bd2c0a333 (e78d6c834's parent) and once at e78d6c834 under quiet light before any x50.
- Pins checked on each library's main: consensus 6118511, completion 9ca83cc, journal dbd0dc4 (main's head; contains
  0163834, a2d65da, c5260a6), datetime 7f7ce82, traceback 1335cbe, system 92a65954bb28 (system-memory-linux's landed
  hash, already pinned). Both consensus 6118511 and journal dbd0dc4 pin faultlab 0d1d33d (main), which the move needs:
  completion 9ca83cc makes `IO::flush_device` pure virtual and faultlab 83fbde7's io lacks it.
- The move does not build (refs/probes/r41-pin, Xapiand:bd12bb1ad, not on the branch; log
  .scratch/xapiand/cluster-r41/build-pin.log): (1) strata a16bd14, and strata main f833f5ef too, has three
  journal::IO wrappers without `flush_device`: include/strata/core/counted_io.hh:152 `counted_io` (allocated at :163)
  and include/strata/group/install.hh:203 `prefixed_io` (instantiated at :614 and :660), so every TU that includes
  strata's group or core headers fails ("abstract class"). Outside the set (Blocked on). (2) consensus 6118511's
  `HostTransport(loops, bulk, tls, ...)` takes 1-4,096 bulk loops beside the group loops (consensus 7731ae4: Bulk
  connections, calls and the fetch reader move to them); node.cc:95 passes none. In the set: a bulk loop (owned by the
  Node, which carries no group, or by Groups, a D1 question), Executors over loops then bulk loops, rpc.cc:405 and
  :522 on `bulk_loop_of_node`, and the tests that make a HostTransport (rpc_pair.h and the like). Not built yet.
  The commit also carries datetime's split sources (datetime.cc, _math, _calendar, _format, _time into
  XAPIAND_SRC_LIST), test_shard_group.cc's ReadBoundIO forwarding flush_device, and B51's flight back to the default
  (membership_root.cc `Timing{50, 150, 250, 500}`, shard_group_options without snapshot_timeout, docs).
- The check_boot "last call wins" test: M7's root gate moved out of Membership into `RootGate`
  (membership_admission.h/.cc: boots, cold acceptances, passing; each call answers a moved state), so its rule is
  testable as values. `cluster_membership_gate`: hello sequences end as the last hello says, every order of two
  hellos over {admitted, copy, cold-accepted, none}; cold and directory moves; no report without a move.
  Membership::check_boot, the cold handler and apply call it and forward moves to `Root::pass`.
- The lead's check (msg, round 41), root_grow once each under quiet light, test server built per commit in
  .scratch/xapiand/cluster-r41 (logs root_grow-parent.log, root_grow-e78.log, root_grow-head.log):
  bd2c0a333 (e78d6c834's parent): pass, 22 checks, 16.6 s, voters 1v 2v 3v 4v 5v then 1v 2v 3v.
  e78d6c834: fail, node 2 stays a learner (voters 1v 2l to the end), never 3 voters.
  head (611d24603's code): fail the same, 97 s, user CPU 2.7 s (not starved; load 15-25 at both runs).
  So steps 1-2 caused it, not load. root_grow_reopened at head with B42's trace (rgr-head.log): node 2's replica
  opens at 2.66 s as a learner (inc 2, applied 0, last 0) and stays at applied 0 for 20 s; the leader (node 1,
  applied 8) repairs with `change rejected 2` (NotReady) every pass, and its Groups count `transfers sent 0 taken 0
  unhosted 0 gated 0` on every node for the whole run: the leader never sends the install, and nothing reaches the
  learner. At bd2c0a333 (B42's trace, round 37) Begin 1 was taken at +0.1 s from the open. Suspects, untested: the
  sends path after D1's bind (sends that exist only while bound, or a group stored before `bind` re-stores it), or the
  root at 2^64-1 in the transport's or snapshot channel's group lookups. Next: the same trace at e78d6c834 with the
  leader's Driver outgoing messages to node 2 counted (appends and transfers), to see which layer drops them.
- B54 cause (code read against the trace; Xapiand:ab2b4e595): bd2c0a333's Groups wired a loop's strata hooks (send,
  send_transfer, fetch) when it made the loop's strata if a transport was bound, and at bind. e78d6c834's open_locked
  makes the strata without wiring, and bind wires only `if (l->strata)`. Since D1 the Node binds at start and the host
  opens later (Node::open_host at membership, or the first hosted group), so a learner's loop is never wired: its
  Raft replies and every transfer are dropped at `strata->send` (empty hooks). The leader hears no answer from the
  learner and never learns it needs an install: `transfers sent 0` on every node, the learner at applied 0. The
  founder's root opens its host before bind (its root opens in the Node's constructor), which is why the lone voter
  and every single-node test worked. Fix: wire once when the strata is made (hooks read `l->transport` when each
  runs, null while unbound); bind no longer wires. Local runs under quiet light starved (load 309); evidence queued.
  Before (quiet light, this round): root_grow fails at e78d6c834 and at 611d24603 (head before the fix), passes at
  bd2c0a333 in 16.6 s.
- B33's log: `Node::on_boot_refused(peer, boot, reason, here)` from both ends (our check_boot refusing a peer's hello,
  and a peer refusing this boot's hello); the server logs `cluster: boot check refused node N boot B: duplicate` and
  `cluster: node N refused this boot B: duplicate` at warning, so the cold x10 at the pin shows every refusal.

2026-12-02 (40): fresh contributor, B50 then T12, exit 65 and the unit tests. Commits Xapiand:c8dec272b (T12),
f3c2c6553 (exit 65), d4152b529 (root open failure), 09c00ed33 (host opens for holds/delete_group), 90cfe3c19
(two tests on Groups), e2f412ddf (T5/T6 bounded steps).
- B50, the write loss. Probes at named commits on 09024b72e, one change each (refs/probes/b50-inline 98cfb2af0:
  Groups' loops on InlineCompletion; b50-timing 47f343f82: shard Timing {20, 40, 100, 200, 3000}; b50-noquiesce
  53777f9fb), job 261202-015250-1ca49e (strict, 500 PUTs x 3 trials per arm, arms A B I T Q Q T I B A;
  .scratch/xapiand/cluster-step3/probes/ab1). p50 / p99 ms per trial:
  A e78d6c834: 0.99/1.65 0.86/1.37 0.85/2.20; 0.83/1.26 0.96/2.26 0.87/1.13
  B head:      1.35/4.57 1.17/4.09 1.09/2.81; 1.08/2.62 1.07/3.04 1.19/4.58
  inline:      0.99/1.71 1.00/1.60 1.00/1.33; 1.06/1.62 0.96/1.18 1.02/1.35
  timing:      1.11/3.78 1.04/2.71 1.10/2.81; 1.12/5.00 1.01/2.73 1.12/4.20
  noquiesce:   1.08/3.62 1.15/3.72 1.10/2.79; 1.06/2.86 1.14/4.12 1.03/2.66
  Timing and quiesce: no change. The completion driver is the cause: inline recovers p99 fully (1.2-1.7 vs B
  2.6-4.6, A 1.1-2.3) and most of p50 (0.96-1.06 vs B 1.07-1.35, A 0.83-0.99; ~0.1 ms left, the asio loop's
  cross-thread post against the blocking scheduler's, unmeasured). Mechanism (completion 834bbbd): on Darwin,
  BsdCompletionQueue submits a write as aio_write with SIGEV_NONE (bsd_completion.h:119-123, "Darwin 24 rejects
  SIGEV_KEVENT"), so nothing signals its end; AsioCompletionDriver::drive reaps it on its bounded poll, a 1 ms
  timer (asio_completion.h:310-312). Every turn-log write waits up to 1 ms; fsyncs go through the fallback worker,
  which wakes the loop by EVFILT_USER at once. Linux (io_uring) and FreeBSD (SIGEV_KEVENT) are not measured and
  have no such poll. The fix is the library's (Blocked on); InlineCompletion on the loops would put fsync on the
  transport's thread, against D1.
  Confirming probe, job 261202-024420-73228f (strict; arms e78d6c834, head3 = 09c00ed33, inline, nonative): nonative
  is head3 built with completion's Darwin writes forced through the fallback worker (patch
  .scratch/xapiand/cluster-step3/probes/nonative.patch on completion 834bbbd, the build's copy reverted after).
  If nonative matches inline, the 1 ms poll is the whole cause.
- T12 (Xapiand:c8dec272b): `cluster::StoredGroups` (src/cluster/stored_groups.h): the ids in an open-addressed
  set (8 B a slot, load 0.5-0.75, backward-shift erase), one usual incarnation (the first stored) and a GroupTable
  for the others; keep() reserves once. 68.8 B -> 56.1-57.0 B per stored closed group at 1,000,000; the rest is the
  transport's GroupTable<Stored> (24 B entries, consensus). Test `cluster_server_stored_set` (model check, 200,000
  random set/restore/erase steps).
- Exit 65 (Xapiand:f3c2c6553): the refusal was mapped (start_cluster's catch throws SystemExit(65)), but
  XapiandManager::run's catch(...) set status 70 before its shutdown rethrew; a SystemExit now keeps its code.
  cluster_process_root_layout: 70 -> 65; journal_layout 65.
- T5 mutant hang (coordinator): RootRecords::open dropped its Group only on strata's fence, so another failure
  (the mutant's "group is attached to this loop") left a never-attached group that close() then awaited forever,
  inside the stand-in's constructor. Xapiand:d4152b529 drops it on every failed open. Probe job 261202-021402-464f74
  runs root_id at refs/mutants/d2-root-at-1-v2 (52581b2ca, HEAD d4152b529 + root_group = 1): it must fail, not hang.
- The host opens lazily (first hosted group, or Node::open_host at membership), and two calls answered from a
  closed host: `holds` said false (test_pool's six reopen tests refused every index with state: "holds no group"),
  `delete_group` deleted nothing (test_index_delete's crash-at-"moved" drop never finished). Both open the host
  first. Class: Groups calls that read host_ (holds, delete_group, erase; erase runs only right after a close, so
  the host is open). In a server a restart that pins an index before open_host would have refused it as corrupt.
- tests/test_shard_group.cc and tests/test_index_delete.cc moved to cluster::Groups (io options and thread names
  JL, JC00 root, JC01-JC02 shards; the pool over a Groups; group ids from the marker).
- Local (quiet light) at e2f412ddf's code: stored_set, stored_closed (56.1-58.1 B over runs), root_id, first_token
  pass; root_layout and journal_layout pass; test_pool 2707, test_index_delete 313, test_shard_group 134, test_node
  3434 pass (test_node's http grace check, test_node.cc:1146, failed once under load and passed both other runs).

2026-12-02 (39): fresh contributor, shard-group host step 3 (D3, D4, D6, rf 1 founders, ShardGroups gone).
- Groups (D4, D177, D6): the host's IO takes `engine::strata::posix_io_options()` (plain, `--full-flush-ordering` full);
  the root applies on chore JC00, shard groups on JC01-JC02 (`chore(GroupId)`); loop threads JL/JL<k>. Per loop a
  `GroupTable<NodeId> stored` holds every stored group, open or closed; `store` (open), `closing` (stays stored, no
  GroupOpen or serve kept), `forget` (unstored: the root, a leave), `keep` (bulk, closed), `delete_group`. A closed
  group's open is derived (`shard_open(cluster, group)`); `bind(transport, cluster)` re-stores every stored group;
  a frame for a stored closed group counts `woken`, calls `on_wake` and is dropped.
- D3: `GroupMarker` (shard_group.h), 51 bytes, `write_marker` (tmp, sync, rename, directory sync), `read_marker`.
  The pool's `create_index_directory` makes each missing ancestor and syncs its parent (`DirectoryOps` test seam);
  `DatabasePool::found` writes the marker before any row: the root's `Founding` (IndexRecords::record_index now
  returns one per shard) or, with no record naming this node, a local group (top bit, cluster XLOCAL, member 1).
  ShardEndpoint reads the marker, founds an empty unmarked index, refuses one holding state. A drop tombstones the
  marker before the move and removes it after the files; found clears a tombstone whose rows are gone.
- D4: `shard_group_options(marker, voters, log_bytes)`: founder voters, snapshots {1, 1 MiB, 2}, default timing with
  snapshot_timeout 3 s and quiesce. ShardGroup opens on `Groups::loop_of(group)` and `chore(group)`; `stored()` after
  its open, `closing()` before its close. Closed records stay in the pool (`keep_closed`/`take_closed`), as before.
- Deleted: ShardGroups, JOURNAL_DIRECTORY, `set_journal` (now `set_groups`), the strays move. usedir refuses
  `.xapiand/journal` with exit 65 naming DUMP and RESTORE.
- Tests: T12 `cluster_server_stored_closed` (1,000,000 stored closed groups on a bound node, bytes per group from the
  allocator, <= 64); T7 `cluster_process_journal_layout`; B47 `cluster_process_root_layout` (the layout made by
  `xapiand_cluster_test_server legacy_layout DIR`). test_pool migrated to `set_groups`.
- Local (quiet light): cluster_server root, root_id, first_token, placement; cluster_shard_map place, install, drop;
  cluster_process_journal_layout pass. cluster_server_stored_closed fails: 68.8 B per stored closed group
  (Groups' GroupTable<NodeId> plus the transport's GroupTable<Stored>, ~38 B measured in N1). cluster_process_root_layout
  fails: exit 70, the same at e78d6c834 with this test (and there its log names no DUMP/RESTORE): the refusal
  surfaces after "admitting at the root leader", past the manager's synchronous catch, as SystemExit 70.
  cluster_process_single timed out once (an HTTP read at its restart, test_cluster_process.py:329) under load;
  passed after at this commit and at e78d6c834.
- Speed gate (B41 Q6), quiet strict, A = e78d6c834, B = 2c3a3e71f, order A B A2 B2, shakespeare RESTORE x3 and 500
  sequential PUTs x3 per arm (.scratch/xapiand/cluster-step3/gate.sh, gate.log):
  RESTORE median s: A 7.409, A2 7.464 (A/A 0.7%); B 7.571, B2 7.491: +1.2%, inside the spread (A runs 7.06-7.77).
  Single-write p50 ms: A 0.83-0.86, A2 0.80-0.87; B 1.08-1.11, B2 1.08-1.12: +0.25 ms, +29%, beyond the A/A.
  Single-write p99 ms: A 1.14-1.54, A2 1.09-1.32; B 2.55-3.79, B2 2.58-3.04: about 2.2x, beyond the A/A.
  Disk after the restore: A 212.6 MB, B 148.6 MB (one host's preallocated turn log, not two).

Next for step 3 (the next contributor):
0. Done (42): B54 closed; the suite at its fix 81 of 82, the admission check fixed (R82).
1. The write loss: its fix is completion's (Blocked on). After the lead's answer, rerun the speed gate (.scratch/
   xapiand/cluster-step3/probes/ab.sh, arms e78d6c834 head inline) at the fix.
2. B51 (round 41 state): the pin move is parked at refs/probes/r41-pin (Xapiand:bd12bb1ad; cherry-pick it). It
   waits for strata-refound-build's pin commit (strata:74c33edc forwards `flush_device`; the lead says when it
   lands), with the bulk loops in Groups (one loop) and faultlab 0d1d33d. Then, at the pin: root_grow_reopened
   x50 (bar 0 of 50), cold_lagging x10 with the boot-refusal log lines grepped into the job's output,
   `cluster_membership_gate`, the suite, and the single-write A/B (.scratch/xapiand/cluster-step3/probes/ab.sh).
3. The A15 round without the pin (round 42, Evidence and State name the jobs): T1 (test_index_delete power_cut)
   with mutants t1-row-before-marker, t1-no-ancestor-sync, t1-no-tombstone; T5 root_id (t5-root-at-1), T6
   first_token (t6-node-owned-host), T7 journal_layout (t7-journal-unrefused), T12 stored_closed
   (t12-grouptable: Groups' GroupTable back), B47 root_layout (b47-exit-70). Specs in
   .scratch/xapiand/cluster-r42/*.json; refs/mutants/<name> made by .scratch/xapiand/cluster-r42/mutant.py on the
   round's head. A mutant passing its test is a weak test: fix the test, never the mutant.
4. Start stores every marked replica (D6) is not built: ShardEndpoint stores at open and keeps it stored at close;
   ruling R76 below. The pool's wake hook is not installed (R77).
5. Step 4 (T4), per B55: start's reconcile (D8) finishes a half-dropped index (tombstone written, files not
   moved), which until then answers not_available to the open and to the retried drop (Doing 42). Extend T1's
   sweep to cut between the tombstone and the move, with a mutant that leaves the drop unfinished.

2026-12-02 (38): fresh contributor, shard-group host First steps 1 and 2 only (D190; B40-B46). Commit Xapiand:e78d6c834.
- D2: `Groups::root_group` = 2^64-1 (was `membership_root.cc` group 1). N2: `RootRecords::open` catches strata's
  fence (records with state, no row for the root's id) and, when the host holds group 1 (`Groups::holds`), throws
  `cluster::LayoutRefused` naming DUMP and RESTORE; the manager maps it to EX_DATAERR (65). RootRecords takes its
  group id as a last constructor argument (default the root's) so a test opens a shard stand-in at group 1.
- D1: the manager owns `cluster::Groups(".xapiand/groups")` (under XAPIAND_TLS until tls-required merges), passed
  through `ServerOptions::groups`. Groups owns its loops (threads); the Node runs its transport, RPC and membership
  on them, `bind`s at start (per loop: transport pointer, deliveries, sends, every hosted group re-stored) and
  `unbind`s at stop (sends dropped, gates and heard senders cleared). Node::stop no longer stops loops: after the
  drains it runs one step on each loop twice, then destroys its parts. The manager resets the server, then the
  groups, after the pool. NodeOptions loses `journal` and `loops`.
- a8299fc43 folded: one `Groups::open()` (idempotent) opens the host; the Node calls it on its writer thread at
  membership (`open_host`, was `prepare_host`), and `loop_of`/`chore` call it at a first hosted group. No
  `Groups::start`/`prepare`. See ruling R73 for why the host does not open at the manager's construction.
- Tests (tests/cluster/test_cluster_node.cc, `Standin`: a lone-voter RootRecords at a chosen id on a Groups):
  T5 `cluster_server_root_id`: the root and a group-1 stand-in on one host both open and commit; then a host with
  the root's records at group 1 (made by a stand-in at group 1 in the root's directory) refuses with the remedy.
  T6 `cluster_server_first_token`: a closed founder's Node with a group-1 stand-in open; 50 writes posted, the Node
  replaced by an open one on the same Groups: all 50 commit, the stand-in stays leader at incarnation 1, a later
  write commits, the root leads again. Mutants: refs/mutants/d2-root-at-1 (Xapiand:785aa6646, root_group = 1) and
  refs/mutants/d1-node-owned-host (Xapiand:491dac9e0, Node::stop also stops the Groups).
- Local (quiet light, build/): root_id, first_token, root, join, placement, crossed, clusters pass; cluster_shard_map
  12 of 12. harness/async_check.py --strict: 0 unclassified (index_delete.cc "shrunk" rows are not this round's).
- Not done here: a process-level exit-65 test (the layout needs a group-1 root; the unit test checks the refusal,
  the manager's catch is three lines). Step 3 is the next launch.

2026-12-01 (37): fresh contributor, B42 only. Trace Xapiand:ffb416a58 (each replica's Driver state, installs and
the leader's last repair step; Groups' transfer frames: sent, taken, unhosted, gated), sampled every 100 ms by
root_grow_reopened and printed on failure. Reproduced locally on a loaded host (load 10): 4 of 4 failed at 20.0-20.1 s,
voters 1v 2v 3l (logs .scratch/xapiand/b42-trace/t2/run1-4.log); idle host 10 of 10 passed in 13.0-16.1 s.
Cause, per learner, from those logs (run1; node 2, ms): config adds the learner 1540, the record names it 2529, its
replica opens 5407 (+2.9 s), Begin 1 taken 5517 and never answered (consensus's fresh-channel close, msg-587), Begin 2
taken 8509 (+3.0 s, the 3 s flight), first reply 9381, installed 11987 (+3.5 s from Begin 2), voter 12425. Node 3:
named 14069, opened 17160 (+3.1 s), Begin 1 17270 unanswered, deadline at 20.0 s. Idle host: open +0.2-1.0 s,
install +0.1-0.4 s. So nothing is lost or stuck: the learners are serial (strata's plan adds one, promotes it, then the
next) and each costs open + one wasted 3 s flight + install; under I/O load the open and the install take ~3 s each,
so two learners take ~21-22 s. No unhosted or gated frame in any run: the leader's first Begin waits for the
learner's open. Promotion fires on the first repair pass after the install (NotReady, reason 2, until then).
The B39 suite's process failures follow from it: three and peers (root not three voters in time), cold_lagging and
peers' restarts with node 1 down (node 3 still a learner: no quorum without node 1), founder_emptied (node 5 a
learner, not holding the records).
B42 fix, Xapiand:a8299fc43. The open's breakdown (temporary prints in RootRecords::join, loaded disk, two runs):
named to the work thread 0-30 ms, save_incarnation 80-410 ms, the journal host's first open (Groups::open) 1.4-2.5 s,
the group's open 0.3-0.4 s. The host's open preallocates its turn-log segments (journal's TurnLogOptions: 64 MiB of
zeros per segment, synced). Fix: Node::prepare_host posts Groups::prepare to the writer thread once the boot is a
member (on_admission admitted; without M7's admission, the first directory listing this node), so the host is open
before any group names the node; M7's admission waits on nothing. Measured (.scratch/xapiand/b42-trace/io, synthetic
256 MiB write-and-sync loop, interleaved, 3 each): learner named-to-open 0.58-0.87 s lazy, 0.10-0.19 s ahead; growth
15.5-16.0 s lazy, 13.1-14.6 s ahead. Flushes (A/B .scratch/xapiand/b42-trace/ab, plain vs full for the root and the
host): the open is unchanged and Begin 2 to install drops from ~2.8 s to 1.4-1.9 s, still 3 of 4 failed under that
load: not the cause, and B41 Q2 moves the root to D177 in task group-host, not here.
What remains per learner is consensus's fresh-channel flight (3 s with the workaround): Begin 1 reaches the learner's
Driver (Groups counts it taken; nothing unhosted, gated or dropped) and is never answered (the learner sends 0
frames), Begin 2 comes 3.0 s later and installs. Detent's consensus-snapshot-first-flight removes it.
Mutant refs/mutants/b42-lazy-host (Xapiand:55608cfa1, prepare_host a no-op): root_grow's `groups()->opened()` checks
fail. Process test: the hot copy leaves out node2's journal (opened now at admission), so "the copy opens no journal
host" still tests the copy.
B45 (lead, 2026-12-01, msg-545): Detent confirmed the cause from this trace: Begin 1 is stamped at the channel's clock 0
and run_one cancels it as idle before its Accepted leaves; fix consensus:4cd5f91, approved, lands after
consensus-links-boot-tiebreak. No consensus workaround here. The trace (Xapiand:ffb416a58, 2d379a8bc: Replica's Driver
fields, Groups' transfer counters, root_grow_reopened's sampler printing on failure only) stays as a diagnostic: a few
atomics and fields, and it is what named the cause.
The process failures in suite 261201-211515-2e5b86, checked against the tests: no separate cause. cold_lagging and
peers wait for each joiner's `root/incarnation` file (written when the learner's replica opens, before its install)
and then sleep 3 s for the promotion; with the lost first flight the second learner is still a learner when nodes 2
and 3 stop, so voters are {1, 2} and node 3 restarted beside node 1 has no quorum: every later check there follows
(not admitted, no `stale`, the cold start). founder_emptied waits the same way then sleeps 5 s: node 5's replica is
open but not installed, so it does not hold the CA bytes yet ("every root member holds them" lists node1-4); its other
checks pass. three: the root not three voters in time. All four end with consensus:4cd5f91. Recommendation for the
next round: those waits read the promotion (a voter field in GET / or a log line) instead of a fixed sleep.
B46 (lead): keep a8299fc43. The process tests wait on the condition: GET / names each root member's role (`root`:
voter, learner, witness; Xapiand:b185cf523), and three, peers, founder_emptied, leader_changes, leave and cold_lagging
wait until every node names the expected voters and no learner (deadline 60 s for three voters, 120 s for five)
instead of the incarnation file plus a fixed 3 or 5 s sleep. No promotion-standing sleep is left (the remaining
sleeps: token expiry, two clusters' announcements, the M7 window, cold_lagging's "never answers stale" window).

2026-12-01 (36): fresh contributor; B39 root-caused and fixed, B38 too large for this session (design in Next, "B38
design"). docs/design/cluster-release.md:591 no longer names walk_gate.h (Xapiand:6819ed4f6).
B39 cause: the root group opened without `GroupOptions::snapshots`, so a learner behind the leader's log base can
never catch up (no install), and any close cuts the root's log at a checkpoint. B35's closed founder closes its root
at the closed-to-open swap, so every founding hit it; before B35 only a founder restarted before its first join did.
Bisect jobs (harness .scratch/xapiand/cluster/exp/formjob.sh, 3 processes, 20 s): 261201-195814-022e2c at
6fe2018c2 restart 0: three replicas (passed); 261201-195816-109fd0 at 6fe2018c2 with the founder restarted before
the joins: two (failed): the same failure before B35, so B35 exposed it, not made it. Trace (temporary prints, in
process): leader term 2 committed 20, learner term 2 committed 0 last 0; with snapshots on, the leader sends Begin,
the learner reserves the image, then its channel closes the session in the same step (see consensus finding below),
the flight times out at snapshot_timeout (60 s) and only then retries.
Consensus finding (Detent's, not fixed here): on a learner's first transfer frame `Driver::installing` makes the
Install, `install_step` runs `channel.receive` (Begin: `Receiving{..., active = now_}` with the channel's `now_` still
0) before `channel.run_one(tick)`, whose timeout check (`now_ - active >= timeout_`) then closes the session at once;
the Accepted never leaves. The second flight, on a channel that has ticked, works. Root workaround in our set: an
install flight of 3 s (`Timing` snapshot_timeout 3000; the root's image is at most 1 MiB), so a learner installs on
the second flight about 3 s in (5 s: two learners did not finish in the test's 20 s; 3 s: 3 of 3 passed, 15 s a run).
Fix: root `snapshots = {1, 1 MiB, 2}`, snapshot_timeout 3 s. Test `cluster_server_root_grow_reopened`
(found, close, reopen, two joins: three voters within 20 s, each applied the leader's): fails without (local: voters
1v 2l, 3 of 6 checks failed). Process tests updated for B35's closed founder: `single` checks the founder holds the
root records closed (it opened them at the founding); `founder_emptied` reads the CA key from node1's root files
(the founding moves it out of ca.key at once now), then scans as before.
Class (B39): every consensus group Xapiand opens with peers. Today only the root (src/cluster/membership_root.cc);
B4's rf shard groups must open with snapshots too (Next, B38 design, step 1).

2026-12-01 (35): fresh contributor; B36 done, the lead's msg on the cluster check (harness formation) acted on.
B36 (Xapiand:6ee685d81): wide-search, index-delete, reader-views, testing, the site's api, changelog, internals and
coverage say patterns read the root's records; docs/design/name-index.md labelled superseded by B35, kept; the API
verbs table loses a stray 429 row (a merge's). async_check --strict was red at e966655ce (CI's gate): 7 unclassified
B35 sites and 3 pool.cc rows over count; now 0 unclassified, --strict and --owed exit 0 (rows: node swap, records'
shared hold, ShardMap::blocking, registration listing and its 200 ms retry, the resolve's cleanup of an unrecorded
create; name_index.cc's and the walk's rows gone). Repo grep for name_index, names(), WalkGate, search_walk_*:
outside the set only docs/status/behavior-changes-audit.md:138, docs/status/phase7c-wide-sr8.md:25 (Blocked on),
docs/design/cluster-release.md:591 (names src/walk_gate.h in quest 14's file list).
Found while writing index-delete's record section: a start's pending delete (posted at set_journal) races
registration (a merge chore in setup_node_task): the delete drops the record, registration lists the index still on
disk and records it again, a record that outlives the index. Fixed at Xapiand:a416c80c5 (skip a path whose delete
gate is held); `test_registration_skips_an_index_being_deleted` 4 checks, fails without the skip (local, 1 of 4).
Cluster check (msg from the lead): harness/cluster ran three founders, each its own cluster. Xapiand:21ff6e13b forms
it as A7/A9 do (node 1 founds; `token create --uses N-1` on node 1; the others join with XAPIAND_TOKEN and --seed).
Local run at that harness (build of the worktree): membership 3/3 and one leader; history green; read, search,
aggregations red (a PUT on node 1 is not on node 2/3: the HTTP write path does not route, B4's wiring, Next 5);
failover red (no new leader within 30 s after node 1's kill -9); replay red (read on 2/3).
Failover cause, being found: the root never grows to three voters. Local probe (3 processes, 20 s): node 1 and the
first joiner hold .xapiand/root, the second never does, with or without the closed-to-open swap (a restarted
founder too). cluster_process_three fails the same way locally at the head ("the root grows to three voters");
cluster_server_root_grow (in process) passes. Linux CI at Xapiand:8f6b55e11 passed process_three, so the suspects are
Xapiand:29005c251, aa268ea32, 0762c8917 (or macOS only).
Bisect (local probe .scratch/xapiand/cluster/exp/form.sh, 3 processes, 20 s; temporary fprintf in RootRecords repair):
src at Xapiand:6fe2018c2 (pre-B35 merge): all three hold a root replica; head with 29005c251 reverted: two; head with
registration disabled: two. At the head the leader's repair plans 3 voters (3 usable, none down) and its promotion
of the learner (`change`, 2 members, joining 0) is rejected NotReady about 77 times in 20 s: by consensus D3 the
learner's matched index stays below the commit index (or no entry of the term is committed). So B35's cluster-side
changes (Xapiand:aa268ea32 node.cc/server.cc/membership_root.cc/shard_map.cc/rpc_methods.cc, or 0762c8917) stop the
learner catching up; not found yet which. The joiner with the replica logs nothing. Next: log the learner's progress
and the leader's commit/term at the rejection, then the root frames between node 1 and the learner.

2026-12-01 (34): B35 (a), (b), (d) built as ruled (one path):
(a) `IndexRecords` (src/cluster/shard_map_view.h: record_index, drop_index, index_paths; blocking, off the loops),
implemented by `ShardMap` over the placement RPC (new op `drop`, `limit` on `paths`, `done` on the answer; root:
`RootRecords::drop_index` over strata's `delete_namespace`, `paths` takes a limit) and served by
`cluster::Server::records()`. The pool's create (resolve with the create intent) records the unsharded index after
its directory is made (root silent: the directory goes, 503); `DatabasePool::drop` deletes the record before the
files (root silent: 503, the intent reruns at the next start). Every node, a cluster of one included: a founder
before its first token now runs a closed `Node` (no acceptor, no multicast, empty peer) holding the root as lone
voter; `open_port` swaps it for an open node on the same replica under an exclusive hold.
(b) `index_pattern::expand(items, bounds, source, checkpoint)` reads `source(literal prefix, cap+1)` once per kept
prefix and matches with `match`; `.` segments never listed. Deleted: the walk (`Walk`, old `expand(root,...)`,
`Unreadable`, `walk_work`), src/walk_gate.h, `--search-walk-queue/-wait`, `names()`/`build_names`/`stop_names`,
src/database/name_index.*, tests/name_index_mutants.sh. fuzz_index_expand runs over in-memory records.
(d) `DatabasePool::register_indexes` (sorted on-disk list vs `index_paths("", 0)`, `record_index` for each missing,
static seam `register_step`), run by `XapiandManager::register_indexes` in a merge chore before make_servers,
retrying 30 s while the root has no leader.
Tests: test_shard_map `drop`, `patterns` (parity: tests/cluster/nested_patterns.h, master's walk fixture and its
answers, also read by test_index_pattern over memory); test_rpc_methods round-trips drop/limit/done; test_node
`test_a_kill_during_create_leaves_the_records_consistent`, `test_a_kill_during_registration_registers_every_index_after_the_restart`,
`test_a_node_over_the_cap_answers_a_wildcard` (HTTP-created index listed).
msg (lead, B35): building as ruled; Blocked on B36 for the files outside the set.
Local under quiet light (worktree build): test_index_pattern 222 checks; test_shard_map patterns 60, drop 16,
restart, place; rpc_methods codec 40; test_node over_cap 36, kill-during-registration 8, kill-during-create 9.
Found by the parity test: `twitter/**` read prefix `twitter/` missed `twitter` (a trailing `**` matches no
segment); fixed at Xapiand:1c93e4906. A closed node's record needs an address (strata refuses an empty one): it
records its configured cluster port unbound (Xapiand:0762c8917); fresh and restarted closed founders reach READY.
Mutants (plumbing commits on the head): mutant/xapiand/cluster-root-drops-nested (Xapiand:f839ce57d),
-create-unrecorded (Xapiand:4f372cdc1), -registers-nothing (Xapiand:fe8348a22).

2026-12-01 (33): lead's message on no-walk red (B1(a) due now): read the walk, `names()`, the root's `indexes` and the
create path; the root never hears of an HTTP-created index (B35), so nothing built. Evidence round at f819295e2
stands (no code change).

2026-12-01 (32): B32 attributed, B34 applied. 261201-163452-fd6e4f (http eb08b59, master's pin): client_leaves 0 of 3
failed; 261201-163513-3acdc1 (ec273dd, ours): 3 of 3 failed (requests_inflight held 2 s, no cancel counted), and
taken_port passed (exit 69). So http 33c3f7f. Xapiand:f819295e2: client_leaves leaves with a reset (SO_LINGER 0);
new case `test_a_count_whose_client_half_closes_is_answered` (a COUNT waiting for the held turn, shutdown(SHUT_WR),
answered 200 with total 1, no cancel counted; a COUNT since the raw K1 document makes a SEARCH answer 400 "Type:
0x20 is an unknown type"). Local under quiet light: client_leaves 17 checks, the half-close case 3 of 3.
Controls at 4d786e223 failed as required: 261201-162710-6d1c9d (leader-none-kept: test_node.cc:311),
261201-162713-788ec7 (nobody-seeds-only: test_cluster_node.cc:616, :631, :635), 261201-162717-8b890e
(hurry-uncapped: :327 asked <= 15).
msg (lead, B34): done as ruled; no Blocked on entry.

2026-12-01 (31): fresh contributor; B32 and B33 read. Taken-port case expects 69 (EX_UNAVAILABLE), Xapiand:96a61ce85.
client_leaves: CI run 46752272025 at Xapiand:8f6b55e11 fails both cases on all three Linux rows (plain, TSan,
ASan+UBSan) the same way: test_node.cc:3249 requests_inflight stays 1 for the whole 2 s ("let the search go 2001011
us after its client left"), :3252 cancelled metric unchanged. Deterministic, not a flake. Suspect: http 33c3f7f
("Keep a half-closed client's response; cancel on reset or failed write"), between master's pin eb08b59 and ours
ec273dd: EOF is a half-close now and cancels nothing; the test's `::close(fd)` with nothing unread sends a FIN, not a
reset. http's CHANGELOG (2026-11-18) says a test that used close() as a hang-up needs a reset (SO_LINGER 0).
Attribution jobs in State, test unchanged.
Fix job 261201-162654-e4078a at Xapiand:4d786e223 (code 29005c251) passed: leader_none, leaders_crossed, form,
refused, retired, down x3 each, root_leave_early 10 of 10, root_leave, root_leave3, departure_voters, standing (32
runs, 0 failed). It ran before Xapiand:96a61ce85 (test_node.cc only), so the tool counts it as other code.

2026-12-01 (30): controls run locally (in the worktree build, each mutant applied then reverted): leader-none-kept
fails leader_none at test_node.cc:311; hurry-uncapped fails leaders_crossed (5529 keepalives in 2 s, cap 15);
nobody-seeds-only fails root_leave_early at :616, :631, :635. Linux trace: quest/xapiand/cluster-cold-probe at
Xapiand:a6607e40a (29005c251 plus probes, peers and cold_lagging x5; the first push, 7db739d4f, stopped at
async_check on the probe lines). Its TSan unit job (run 46770701496): peers 5 of 5, cold_lagging 5 of 5 passed, so
no failing trace. Cold cause: still unknown. What is known: c586b7d's CI failure is node1 losing leadership about
3 s after its election while its window refused nodes 2 and 3 (Doing (29)); 8f6b55e's CI and every run since passed.
Candidate (a) of Doing (29) stays the lead suspect; a fix would change M7's rule at the leader's hello check (a boot
this leader accepted by `cold` is refused `duplicate` on its link, cutting the quorum the gate formed), which is a
contract change for the lead, not mine, and needs a failing trace first.
msg-14 (lead, status): answered in this entry and State; jobs below.
2026-12-01 (29): root_leave_early fixed (Xapiand:29005c251): `answered` leaves a leader that answers none or this
node (next member at once); `nobody()` takes members and seeds by turns, members first (the step-down lands there in
the same tick); the seed's first keepalive goes through `hurry`. Test fix in root_leave_early's early variant: it
now waits for node 1's root record to name it before the leave (`before.contains(1)` read an empty list: "voters 0
before"; the leave is still on {1 voter, learners}: "voters 1 before"). Local under quiet light: leader_none,
leaders_crossed (12 keepalives in 2 s, cap 15), form, down, refused, retired green; root_leave_early 5 of 5 (node 1
retires on its own ask, the root `2v`); root_leave, root_leave3 green. Controls on branches
mutant/xapiand/cluster-leader-none-kept (Xapiand:47e0c09b6), -nobody-seeds-only (Xapiand:fac0cd40d),
-hurry-uncapped (Xapiand:3aa16f760).
Cold: probe 161478 ran nothing (wrong binary path). Locally with the probe binary (Xapiand:37f8fed80 + trace):
cold_lagging 13 of 13 and peers 10 of 10 pass. A kept trace (cold_lagging run 1) shows the design working: cold
answers, gates open pairwise, one election (n1 at 71163), then n1 refuses nodes 2 and 3 `duplicate` for 2 s
(their recorded boots counted heard at the election), admits both at 73541. Two things the trace shows:
1. The copy flaps: `take()` drops `copy_` on every non-local read, and reads are local only within 2 s of the last
   `cold` asked, so a voter not asked for 2 s answers the next ask `wait` and accepts only one interval later
   (n3: copy dropped 69760, n1's ask 70157 `wait`, 70658 accepted). A delay, not a deadlock.
2. CI c586b7d (no probes) cold_lagging: node1 leads at :17 (it logs nodes 2 and 3 suspect at :18, down at :19,
   never heard: their keepalives are answered `duplicate`), then node1's own standing goes suspect and down at :21
   (it stopped leading), up again at :22 with a new directory version, and node2 is refused `duplicate` at :22.
   So node1 lost leadership about 3 s after its election and a new table (a new 2 s window) began at :22.
   Candidates, to be told apart by the Linux trace: (a) the leader's link check (`check_boot` at the leader
   refuses another boot than the record's `duplicate` while the recorded one counts heard) refuses the voters'
   redials, so the root loses its followers' links and CheckQuorum ends the term; (b) the repair pass at the
   leader counts nodes 2 and 3 `lost` (down in its table at :19) and plans a 1-voter root (`root_voters(usable)`).
   Either makes M7's window cut the quorum the cold start just formed.
The local failure 19f7af (no election for 90 s at Xapiand:f061947f0) is a different shape: no node logs a leader
at all; not reproduced in 25 local runs since.
B32 (new, for the lead): CI at Xapiand:8f6b55e11 fails tests/test_node.cc (outside this file set):
`test_a_node_on_a_taken_port_ends_the_process` expects exit 70 (EX_SOFTWARE), B31's manager change exits 69
(EX_UNAVAILABLE) by design (msg-9); and two `..._client_leaves_...` cases (requests_inflight, cancelled metric),
which passed at c586b7d; between them only B31 (123c0288a), the http pin ec273dd (600b754f9) and the system pin.

2026-12-01 (28): fresh contributor. Probes read.
Cold probe 261201-134151-161478 ran nothing: probe.sh passed `build-ninja/xapiand`, the binary is
`build-ninja/bin/xapiand` (FileNotFoundError in both cases' run.txt). Reproducing locally instead.
root_leave_early, probe 261201-134429-21e554 (run 1 of 10 failed, trace in its out/run.1.txt). Hypothesis half
confirmed: the sweep and the refused asks are consequences, not the cause. Timeline (ms mod 100000):
1. 34705 node 1 asks its leave state of itself (still leading); 34785 node 1 `leader 1 -> 0`; 34788 node 2 leads.
2. From then node 1 asks `to 0` every 500 ms: it knows no leader and has no contact (a founder never had one; the
   tick's step-down sets `leader_ = 0` and leaves `contact_` at 0), no seeds, so `dial_next` does nothing. Its
   replica, removed from the root, never hears node 2. No keepalive leaves node 1 again.
3. 36791 node 2's sweep retires node 1 (drained, not up): node 2 never heard it, 2 s after the election.
4. Node 3 keeps its keepalives on node 1 (`answer from 1 leader 0`, 64 times, 34792 to 66315): `answered()`
   rotates on "no leader" only when this node knows none (`else if (!leader_)`), and node 3's `leader_` is 1, so a
   leader that answers it no longer leads is asked forever. Node 3 learns leader 2 only at 67070.
Mechanism: membership's leader tracking has two transitions with no way out: (a) this replica stops leading and
the node is left with no leader and no contact; (b) the known leader answers naming none (or this node), and the
node keeps asking it. Not consensus: TimeoutNow and the commit did their part (B28's fix holds). Class: every
transition where the known leader stops being one without a miss; the table lists them (its replica stops
leading, the leader answers none, answers another, misses, its replica names a new one). Third round on this
mechanism (after 2026-11-30's "names none rotates" and Xapiand:1a8ef6900's leader_restart fix), so per the rule
the lifecycle table first: docs/mechanisms/cluster-membership.md "Whom a node asks" (states leading, leader L,
contact C, nobody x events), the old four rows folded into it (the stale "after `suspect_after` misses" row
corrected to R63's first miss).
Planned code, after the design check: (a) in `tick`, the step-down (`leader_ == self_`) also sets the contact to
the next member after this node, asked in the same tick; (b) in `answered`, an answer from `leader_` naming none
or this node clears the leader and rotates to the next member after it. Tests: `root_leave_early` gains value
checks that node 1 and node 3 name node 2 within 1.5 s of the move (control: (a) reverted); test_node.cc
`leader_none` (FakeRoot at node 1 gains a settable leader: node 1 answers none; nodes 2 and 3 leave leader 1
within 1.5 s and follow node 1 back when it leads again; control: (b) reverted). Not changed: a leaving node that
is swept while down stays `leaving` (the note's departure table says so); with (a) it is never down here.
msg-12 (lead, test_pool): the same condition, new words. At master's strata pin (7a4284c4) the older index
opened past consensus's recover and fenced in strata's bundle check: "the bundle is past strata's durable head
(P_b > P_H)". The head's strata (a16bd14f) refuses earlier, at consensus's recover gate (strata fb562472, with
928e595e's applied-term gate): `refusal()` names "strata's durable head P_H = N (term T) is below the recovered
log's base (B, term T'), last E: the index is older than the journal; put its index back, or reinstall it". The
log's base is the checkpoint's P_b, so P_H < base is P_b > P_H. Kind stays corrupt. Test now asserts "is below the
recovered log's base" and "the index is older than the journal" (Xapiand:38ec7aee8); job 261201-141741-3c387e.
msg-13 (lead, design check approved with C1 and the `nobody` check): R68; building it.

2026-12-01 (27, cont.): root_leave_early x5 e07ad8 (at Xapiand:d76ace3b7) failed run 1. The build contains B28's fix:
the slot's consensus-src is 6f7d92d (3a2904c an ancestor) and the job rebuilt test_cluster_node.cc.o and the binary
(its own --build; msg-10's rule holds for every job I queue). The dump: node 2 leads a root of `2v` at applied 13 and
says node 1 `retired`; node 1's replica is at applied 10, no voter, no leader known, its departure `leaving`; node 3
names leader 1. So leadership moved (TimeoutNow did its part); node 1 never hears its retirement. Hypothesis to
check with the trace: node 1 learns no new leader once removed, so it keepalives nobody; node 2's table counts it
down past full_at, the sweep retires it (drained, not up), its pin goes, and every later ask is refused, so
`on_retired` never runs. A step of our leave path, not consensus's, if the trace shows it.
CI at Xapiand:c586b7dbb `test_pool` (test_an_index_older_than_its_journal_refuses: the refusal no longer names
P_b > P_H): suspected the journal pin move (cf2bebb; master pins fc5c59b); attribution jobs b163fa (head) and 0c9ec9
(master).
msg-10: every job of mine carries its own --build; none ran --after a separate build. Nothing to recheck.
msg-11: system pinned at 92a6595 (Xapiand:8f6b55e11), beside msg-8's http pin; additive memory_stats API only.
Lead on B31: on macOS the control proves only the named-port line (the second bind fails there either way). Linux:
`cluster_process_http_port_taken` runs in CI's Build + unit + smoke (ctest over every cluster_process case) at the
head; the control runs on CI as quest/xapiand/cluster-b31-control (the mutant Xapiand:bce8d2bd7; a throwaway branch,
deleted once read). The local VMs are Detent's, so CI is the Linux run.

2026-12-01 (27): the lead's round. B30 closed: the file set is restored (30 globs plus search_views.cc).
Jobs: 0178da (every cluster test but root_leave_early, at Xapiand:f061947f0) passed; cold_lagging x5 19f7af failed
1 of 5: after the cold start no node is ever admitted (all three log only `admitting at the root leader`, standing
`down`, for 90 s); controls root-ungated 0952a6 failed as required (the backup's root elected: 29 token lists
answered). CI at Xapiand:c586b7dbb: Build + unit + smoke failed `test_pool` (2 of 2934 checks, to attribute),
root_leave_early, peers (node2's new boot refused `duplicate` 4 s after node1's election: repeated elections
restart the 2 s window past its 2.5 s retry) and cold_lagging (the same `duplicate` on node2 and node3); TSan:
root_leave_early and founder_emptied (timeout). One class: cold restarts with old boots in the records.
msg-8: http pinned at ec273dd (Xapiand:600b754f9), not main's head 24d2416, which brings the Limits API and the
http_asio split; ec273dd carries the same task and reactor pins as eb08b59. Evidence: 985b37 builds it and runs
the process cases; the full suite at the head after the cold fix.
msg-9 (B31): Xapiand:123c0288a. make_servers claims the HTTP port with a bind without SO_REUSEPORT, held until
set_ready_impl's reactors bind it; EADDRINUSE ends the start (EX_UNAVAILABLE) naming the port, or tries the next of
ten when no --port was given. The cluster port's acceptor binds without SO_REUSEPORT already: no change. Test
`cluster_process` `http_port_taken`; control `mutant/xapiand/cluster-port-unclaimed` (Xapiand:bce8d2bd7): on macOS
it fails on the named-port line (the reactors' own bind fails there unnamed), on Linux also on the shared port.

2026-12-01 (26): fresh contributor. The seven jobs above were still queued (one running) at start. B8 built
(Xapiand:d9447088e): `GET /` and `:info` list `nodes` (id, name, cluster port, `leader` = the root leader this
node knows). The directory answer carries each member's name from its node record (`n`, wire change in
`DirectoryAnswer::Member`, open until release). The HTTP side reads a snapshot, never a cluster loop: the server
gives each view to `ServerOptions::on_members` on the home loop (a directory applied, or `Membership::on_leader`,
new, fired by `set_leader` at the five places the known leader moves), and the manager keeps the last one in
`atomic_shared_ptr` (`cluster_nodes`); a founder with its port closed lists itself alone, leading. The blocking
`Server::members()` (at_home, no caller) is removed. Lifecycle rows in docs/mechanisms/cluster-membership.md,
"The server". Tests: `cluster_process` `single` (itself alone, leading) and `three` (each node lists node1-3 and the
same one leader); `rpc_methods` codec round-trips the name. Compiled with -fsyntax-only against the job slot's
flags (all 8 changed TUs) before commit. Control `mutant/xapiand/cluster-nodes-unlisted` (Xapiand:dec251fa8: node_obj
without the block). Jobs 261201-123543-d70fb2, 261201-123559-994da7. B8's (2), the `run.sh check` harness options,
stays with the cluster check after B4.

2026-12-01 (25): fresh contributor. Master merged (Xapiand:140b672e2). Step (c)'s `cold` built: a `cold` method
(boot, saved admission number) sent each interval to every root peer while this replica knows no leader, until the
peer accepts; answered by `cold_check` on the answerer's own applied copy (read on the chore between entries, only
while leaderless and once applied reaches its known commit), `wait` while it knows a leader; `stale` ends the boot.
The root gate (`Groups::gate`/`pass`, on with M7): a peer's root frames pass while its hello's boot is the one a
`cold` here accepted or the applied directory admitted. Note and lifecycle rows in docs/mechanisms/cluster-membership.md.
Test `cluster_process` `cold_lagging`; controls planned `cold-any-number`, `cold-stale-above`, `root-ungated`.
First local run failed 5 checks: consensus keeps a dead leader's id until an election succeeds, and a closed record
reopens a follower naming the old leader, so "the replica knows no leader" never held (the backup never asked, the
cold-started nodes never asked). Fixed before commit (R66): the sender asks before its admission or while no root
leader answers it; a follower answers from its copy only while its standing is not `up`, the leader from its records
(`wait` while another admitted boot is heard); the copy is read on demand (2 s after the last `cold` asked). Local run
2 passed every check. Committed Xapiand:f061947f0; controls on mutant/xapiand/cluster-cold-any-number
(Xapiand:acdaf49ac), -cold-stale-above (Xapiand:58bda3e3a), -root-ungated (Xapiand:9fa1d5d76). Jobs: every cluster test
but root_leave_early 261201-120736-0178da, cold_lagging x5 261201-120738-19f7af, controls 261201-120740-aabe96,
261201-120743-8fd2a8, 261201-120745-0952a6.
msg-7 (lead: B28 landed): pinned consensus 6f7d92d (main, containing 3a2904c; three commits past 901b677, no pin of its
own changed) at Xapiand:d76ace3b7. Jobs: root_leave_early x5 261201-120805-e07ad8; every cluster test, root_leave_early
included, 261201-120807-317521. Evidence goes in once they pass.

2026-12-01 (24): fresh contributor. Jobs at Xapiand:1a8ef6900: 261201-103401-1d7c8e (founder_emptied,
leader_restart, peers, three x3) passed; control leader-follow-reverted 261201-103357-3360d3 failed as required;
suite 261201-103359-f28049 failed 1 of 67, `cluster_server_root` (lead's msg: attribute first).
Root attributed, pre-existing, a test race: x10 passed at both 1a8ef6900 (261201-104634-058302) and its parent
b550d2b63 (261201-104636-cd0d57). A version timeline probe (10 runs): versions 3 and 4 by 260 ms, version 5 at
2.00-2.02 s, the root's member list (node 1's applied root members 0 -> 1). `settled()` took the version after a
quiet second, so it returned 4 in 8 of 10 runs; a stop landing after the 2 s record (the loaded suite) reopens at 5.
Not R63's: it adds no record. Fix Xapiand:7ef124b78: `settled()` waits for every node to apply the member list (the
event, as forged waits for its voters); the class is the one helper (its only caller is root; forged and the root_*
cases already wait on events). Root x10 at the fix 261201-105709-a12d01 passed; control `root-settle-quiet`
(Xapiand:338764568, no member-list wait, the stop 2.5 s later) 261201-105711-5e3661 failed at :385 and :387 as
the suite did.
B29 attributed: consensus Links' tie-break, not our join caps (those cap join-magic accepts only; node dials skip
them). Probes (temporary prints in links.h's dial/accept/tie-break and in `Membership::check_boot`, reverted), three
runs at Xapiand:1a8ef6900 (copy admitted, original exits `duplicate` in round 8 of run 1 and round 7 of run 2), run 2
round 7, node 4 killed, node 1 elected:
1. t=51739227: the copy (node 6's certificate, boot 1716.., directory 0) dials node 1, still a member (its root
   names the dead node 4); our member check admits an unadmitted boot (it finds the leader through members); Bulk
   link (6) up at node 1, held by the copy.
2. t=51739512: the original (admitted boot 1119.., directory 31) dials node 1: check 0, refused by the tie-break
   (`find`=1, links.h:442 via :321).
3. Node 1 leads from about t=51739600 (since_elected 0); every original dial then passes the leader's check (r=0,
   since_elected 44 ms on) and is refused the same way, each 200 ms, while the copy's link lives. The leader never
   hears the original, its 2 s window closes, the copy is admitted, the original's next hello is refused
   `duplicate`.
Second symptom, same assumption: a copy whose dials reach members holding the original's link is refused by the
tie-break with reason 0 and learns nothing there; it learns `duplicate` only from the leader (copies 15 s without an
exit in 7 of 40 rounds of two parallel runs). Writeup under Blocked on. The 127.0.0.N split was not needed (macOS
has only 127.0.0.1 on lo0 without sudo): no handshake eviction in any of the three runs (0 `evict` lines), and the refusals are the tie-break.

2026-12-01 (23b, lead's msg: root-cause B29): narrowed, not fixed; no job (probes only, reverted). Two probe runs
(temporary prints of keepalive failures and of `check_boot` at both ends, Xapiand:1a8ef6900):
1. The original's keepalives to a restarted node fail `expired` (rpc Fault 1: the deadline passed before the call
   was sent): no link to it forms within 500 ms, for 3+ s. Every node involved was killed and restarted in an
   earlier round (round 4: node 1, restarted in round 1, elected).
2. The restarted node 1, leading, runs `check_boot` on node 6's dialer hellos every 200-600 ms and passes them
   (reason 0), yet no link forms; node 6 never runs `check_boot` on node 1's hello after node 1's restart. In
   consensus `links.h` (deb12f7) the dialer skips its check only when the acceptor's hello says `refused`
   (links.h:210), and the acceptor refuses with reason 0 only by the tie-break, `!wins(peer, lane)`
   (links.h:320, 441): node 1 holds node 6's lane slot (a link, or its own dial `offered`, which wins since
   6 > 1), while node 6 never adopts any dial from node 1 (its `check_boot` would run at links.h:317).
So it is the transport, not M7's rule. Two candidates, untested: (a) node 1's own dial to node 6 never reaches node
6's hello stage, e.g. node 6's accept path throttles it: every test node dials from 127.0.0.1, and the join pool's
per-source limits (`admit` at accept, M4: 8 at once per source, slowed past 10 a second) count every peer's redials
(200 ms each) as one source; (b) a stale slot at node 1 for node 6. Next: read Links' stats (refused, abandoned,
boot_refused) at both ends in the window, and rerun with each node on its own loopback address (127.0.0.N) to
rule (a) in or out. If (a), the join cap must not count authenticated node dials (ours: the cap is our M4 wiring
over consensus's JoinService); if (b), a consensus writeup for Detent as B28.

2026-12-01 (23): fresh contributor. `founder_emptied` built (Xapiand:b550d2b63): five nodes, all stop, node1's
directory emptied, all five start with one live token (`--ttl never`); nodes 2-5 reopen the root from their state,
elect, are admitted again and serve; the emptied directory joins through a survivor as node 6; a token commits at
the root. Byte scan: no `ca.key` anywhere once the root holds the CA; a base64 line of the key (the record stores
the PEM with its newlines) is in every root member's files and in no other node's, before and after. Passed with
no code change. Control `founder-root-only` (Xapiand:7df7e22d7: only incarnation 1 reopens at start) fails the
four restarts.
`leader_changes` (A11's 20 root leader changes, six nodes, the root on five, a hot copy of the non-root node
started at each kill of the leader's host) found two bugs, both pre-existing in the membership's leader tracking:
1. A killed root leader's host restarted and was never admitted (lc1, lc3: 90 s): its replica named the new leader,
   the tick re-adopted it at every miss (`!leader_ && root_->leader()`), `missed` found no member (empty directory
   at start), and no seed was ever dialed, so the node had no route to the leader (each keepalive failed at once).
   Its `token list` also hung 60 s. Fixed at Xapiand:1a8ef6900: a replica's new leader is adopted once
   (`root_seen_`); the first missed keepalive asks the next member at once (`hurry`, at most two a tick); keepalive
   answers name the replica's leader; with no member left, `dial_next`. Test `leader_restart` (three rounds) passes
   locally; control `leader-follow-reverted` (Xapiand:1a8ef6900's two membership files reverted).
2. B29, still red: the copy is admitted and the running original exits `duplicate` in some rounds (2 of 3 runs
   before the fix, 1 of 20 rounds in each of 3 runs after). Probe trace (temporary prints, reverted), round 2:
   node 2 (leader) killed, node 1 (restarted in round 1) elected; members answer leader 1 at once, but every
   keepalive from the original (node 6) to node 1 misses at its 500 ms deadline for 3 s, while the fresh copy
   reaches node 1 at once and is admitted once node 1's 2 s window passes. So node 6's link to the restarted node 1
   carries nothing until something ends it; I did not find what (a stale link held until `dead_after`, 5 s, fits).
   Also: the copy's exit bound (3 s) measured from its start is 3.1-5.0 s, because it includes the election and the
   leader's discovery (R62).

2026-12-01 (22): fresh contributor. The red suite 261201-062331-2f4269 (every cluster test at Xapiand:6c612cd64, 3
of 64) attributed: all three failures are introduced by A10 step (b) at Xapiand:1a66c994e (root replicas), none by
the lazy host (684d52e9f), departure_voters (d6fd11f28) or peers (71afcef06), none pre-existing or load-only.
Jobs (forged, process three, process leave, x5 each): 261201-074738-5ac930 at 1a66c994e failed 5 of 5, 5 of 5, 5 of
5; 261201-074741-e19032 at its parent Xapiand:dae0aff31 passed 15 of 15.
1. forged: the root records its member list in the cluster record after formation (`ClusterRecord::root`), a
   version of its own, so the version read at `formed()` moves. Test fix: `Cluster::settled()` (formed, then the
   version still 1 s later), used by forged and root.
2. three: (a) "node1 alone holds the root group" is step (b)'s old truth: the root grows to all three. (b) The
   waiter's join reached node1 right after its restart, before it knew the root leader (node1 is no longer the lone
   voter that elects itself before serving), and "no root leader to ask" was a final refusal: exit 70. Fix:
   refusals that are no verdict on the token carry the reason prefix `unavailable: ` (identity.h's
   `join_unavailable`: no root leader known, the leader did not answer or issue, the admission not committed),
   and the joiner waits and asks again. (c) the down line comes from the root leader, wherever it is now.
3. leave: node1's leave is no longer refused `root` (B21: the handoff is A10's). Asked as soon as the third node
   joined, it wedged the root for good (every node `this node down`, no leader answering). Reproduced in process:
   `cluster_server_root_leave_early` (3 nodes, the leave while the root still grows: {1 voter, 2 learner}) fails
   2 of 2 locally; settled (`root_leave3`, 3 voters) passes. Trace: the plan promotes 2 beside leaving 1 (no other
   voter to take leadership first, so consensus hands off as the leader leaves, D4); node 1 commits its removal
   (index 10) and hands off by TimeoutNow; node 2 campaigns on it as the lone voter (quorum 1), wins term 2, and
   its replica is Fenced: "persistence lacks preowned reservation" (consensus worker.h), commit stuck at 9. Cause
   (traced with temporary prints in consensus core.h/driver.h, reverted): consensus's admission plan for a
   received TimeoutNow reserves the ballot alone (admission.h: "The target campaigns at once: its ballot"), while
   a target that is the group's only voter wins at once and appends the no-op and its commit continuation, as a
   Tick or a PreVoteResponse plan reserves. Unchanged at consensus:901b677. A consensus bug (Detent's): B28.
   Test changes at Xapiand:d40b9e77e: forged and root use `Cluster::settled()`; three checks the root on all three
   nodes and the kill's down line at whichever node leads; leave: the founder leaves once the root grew (3 s past
   every `.xapiand/root`, as peers waits), then node4 joins through node2 with the founder's token, node3 leaves,
   the node not holding the root is removed, and the last node's leave is refused `root`; root_leave runs at 3 and
   4 nodes; `root_leave_early` is B28's reproduction (red until consensus is fixed). Code: the `unavailable: `
   join refusals; control `mutant/xapiand/cluster-join-unavailable-final` (Xapiand:52081b815, every join refusal
   final again). Note doc: "Joining with a token".
Local at Xapiand:d40b9e77e: forged, root, root_leave, root_leave3, leave pass; three then failed on two more of
step (b)'s assumptions, fixed in the test: token create/list/revoke run at the root leader, which moves (a member
refuses naming it; `at_leader` asks each running node), and the kill's 2 s bound holds for a node that does not
lead (a killed leader waits for an election, whose table counts silence from then: 2.54 s seen when node 3 led),
so the test asks who leads and kills another root member.
Step (c), `ca.key` deleted: `RootRecords::found` answers true only when the record holds the founding's own CA
(written now, or held at a restart); `Joins::on_founded` then has the Node delete `ca.key` on the writer thread and
sync the directory (`erase_ca_key`); a failed delete is retried at the next start (found is a no-op then). The
founder necessarily leads when found commits (nothing joins before the record holds the CA). Test: process
`tokens` checks `ca.key` is gone within 5 s of the first token; `three` restarts node1 without it. Control
`mutant/xapiand/cluster-ca-key-kept` (the delete skipped). Note doc updated.
forged again (lead's msg, job 261201-085759-e38e03 failed forged 3 of 15 at Xapiand:a880a5709): `settled()`'s 1 s
quiet period does not hold. Traced (temporary prints of each root write, reverted): two root-list writes, the first
right after election (recorded [] -> [1v]), the second ~1.5-1.7 s later (-> [1v 2l]): once the leader's liveness
table fills (three intervals past its election) the repair adds a learner on node 2. In `Cluster(true)` nodes 2 and 3
host no root (`replicas` false), so that learner never opens: a harness shape no server runs (every server node
hosts). Not a redundant write. Fix: forged runs with replicas and waits for the event itself, the recorded root
naming three voters (`root_is`), then reads the version. Latent in `root` (replicas false, `settled()`): it passed,
but the same learner add can land after its quiet period; noted for the next round (its restart checks assume node 1
the lone voter).
msg-5 (B4 unblocked, pins consensus:901b677, journal:cf2bebb): noted, not moved this session: it is Next 3. The
move alone does not carry B28's fix (consensus admission.h is unchanged from deb12f7 to 901b677). Planned as
Xapiand-level FetchContent declarations of consensus and journal ahead of strata's (first declaration wins),
strata at a16bd14 does not use `not_at_rest` (checked); the build decides the rest.
msg-6 (D173 bulk loops, heads-up): nothing here builds against it until it lands; `Groups` keeps one
`strata::group::loop` per transport loop, and B25's fetch-on-a-loop hunt row is to retire with it once it lands.

2026-12-01 (21): fresh contributor. Merged master (Xapiand:aa9f00405; B26's rows from d522a9588).
Step (a)'s admission regression root-caused (R59). Probes: 261201-040846-b3e073 at Xapiand:2059e4ed2 failed 7 of 20,
261201-040851-c438cd at its parent passed 20 of 20. The failing runs' tails are not a self-duplicate: node 2's
"refused: duplicate" after "admitted node 2 (admission 4)" is the test's last phase (C1: the SIGSTOPped original,
resumed, exits `duplicate` as required; node1's log shows copy2 admitted first). The failing check is earlier, cut by
the tail; the only bound left is "the hot copy exits within 3 s". Local at the step (b) head (quiet light): 0 of 8
failed but the copy exited 2.74-2.97 s (journal (15): 2.63 s before step (a)). Timing Node::start (temporary
instrumentation): the `Groups` constructor took 120-640 ms on every node (journal Host open: owner lock, recovery,
full-flush turn logs), all before membership's first hello; the copy's exit is first hello + the 2.5 s retry. It
also broke A11's "opens no group": the copy opened `.xapiand/groups`.
Fix at Xapiand:684d52e9f: `Groups` opens its host with the first hosted group (`loop_of`/`chore`, from a thread that
is no loop: start thread, writer thread); on its loops via `on_loop` once they run (member_of reads the loop's
strata there), wired to the transport and run there; `bind` registers deliveries on every loop (none hosted until
open); `stop` forbids a later open. A node holding a root replica opens at start, before serving, as before.
Tests: root_grow checks node 2 (2 nodes) and node 4 (4 nodes) never create their journal, and node 2's exists once
the root names it; process admission checks the copy has no `.xapiand/groups`. Local at the fix: root, root_grow,
root_leave, standing, placement, join, shard_map place/install/departure_concurrent pass; admission x8 0 failed,
the copy exits 2.66-2.69 s. Control `mutant/xapiand/cluster-a10-eager-host` (Xapiand:1dcd0ce4a: the constructor
opens the host). Note doc updated ("Root replicas", start table).
Step (b)'s jobs at Xapiand:1ac13441a: root_grow x5 261201-050025-281c3e passed, root_leave x5 261201-050028-59418d
passed; controls failed as required at their checks (not the build): 2c4af2 (voters-fixed-1), 9872fc
(learner-unopened), ecb254 (leave-keeps-root), 36758d (leave-answer-stale). Every-cluster-test b7ce53 was cancelled
(superseded at the fix's head).
Step (b)'s last row at Xapiand:d6fd11f28: `cluster_server_departure_voters` (a root of three voters, records of fake
nodes at the leader, 8 active at rf 6, 20 rounds of 5 leaves issued together): local 20 of 20 x2. `committed-view`
(every root command prepared with no pending list) also passes 20 of 20 locally: strata's writer prepares each
command after `read_applied`, whose read index already covers the previous leave's commit (R60). Control
`check-then-mark` (Xapiand:41e6a879b, ported from A12) fails 0 of 20 locally.
Step (c), `peers` at Xapiand:71afcef06: each applied directory saves the other members' cluster addresses to
`.xapiand/cluster/peers` on the writer thread when changed; a start dials them as seeds besides `--seed` (not its own
address). Process case `peers`: three nodes, all stop, nodes 2 and 3 restart with `--seed` naming node 1 alone (down):
admitted again and serving. Local pass; control `peers-undialed` (Xapiand:dbd705e56) fails its 4 restart checks
locally. The test waits 3 s after both hold `.xapiand/root/incarnation` for the learners' promotion (no log line
says it). Pushed at Xapiand:64f5bf9b9.
Eager-host controls at Xapiand:1dcd0ce4a failed as required, each at the new check only: 261201-055147-cd4e84
(root_grow: `!exists(journal2)`, `!exists(journal4)`), 261201-055149-d66ca3 (admission: "the copy opens no journal
host").

2026-12-01 (20): fresh contributor. Merged master (Xapiand:dae0aff31, B25's rows); B25 recorded as ruled.
Step (a)'s regression 261201-032310-cc32f3 FAILED: 59 of 60, `cluster_process_admission` (the kept log has only
the summary). Lead's msg: 20 runs at step (a) and at its parent tell regression from flake. Probes
261201-040846-b3e073 (at Xapiand:2059e4ed2) and 261201-040851-c438cd (at its parent Xapiand:1672ed5ac), each the
test x20 printing every failure's tail.
A10 step (b) at Xapiand:1a66c994e (see "Root replicas", "Repair and roles"): every hosting node has a RootRecords;
`.xapiand/root/incarnation` names its replica (1: the founder's fixed lone voter; else a joiner). Each refresh at
the leader: the root's members recorded in the cluster record (`ClusterRecord::root`, codec v2) when they differ
from the configuration, else one step of `plan(nullptr, root_voters(usable), report, nodes_of(...))`. The
directory answer carries `root`; a named node opens a replica on the writer thread, an unnamed one drops it
(forget, close, `Groups::erase` = journal delete_group, directory removed). leader() maps the leader's
incarnation to its node. Leave/remove refused `root` only for a cluster of one; drained waits for the root to
drop the node. Server: every node gets `root`, `found_root` = ca.key present. Tests: cluster_server_root_grow
(5 nodes: 1 voter at 2 nodes, 3 at 3 and 4, 5 at 5, every member votes and applies the leader's index; back to 3
when node 5 leaves, its replica and directory gone): local pass, 20 checks. Mutant branches at 1a66c994e:
voters-fixed-1 4ebfa4886, learner-unopened 550bc3b45, leave-keeps-root 325a0abab.
cluster_server_root_leave failed locally: the root replaced node 1 (2v 3v 4v) but node 1 never retired. Cause
(diagnosed by each node's view at the timeout): the leader's own leave asked its state at once, and
`departure()` answered from the copy before the leave's refresh, `active`, which ends the drive. Before A10 the
leader could never leave. Fix: the leave's answer marks the node leaving in the copy at once (as admit does).
Then root_leave passes locally (9 checks; root 2v 3v 4v when node 1 retired). Other local: root, standing, placement, join, clusters, joincap, shard_map (257), rpc_methods (207) pass;
`root` now compares the directory, not the version (the root's member list is recorded too).
root_grow then failed 1 of 3 locally: leadership left node 1 under a loaded host (load 33 on 16) with the lone
voter's 20/40/100-200 ms timing. Root timing set to B24's {50, 150, 250, 500} now (step (c)'s item), and
root_grow finds the leader among the voters; its shrink check is at the active node the root sheds (node 4 in
every run), since the leaving node retires before it may fetch the list. Local at Xapiand:1ac13441a: root_grow
3 of 3, root_leave 2 of 2, root, standing, placement, join, shard_map pass. Pushed.
Controls at Xapiand:1ac13441a (branches `mutant/xapiand/cluster-a10-*`): voters-fixed-1 8319a5a47 (root_grow),
learner-unopened d0d09303c (root_grow), leave-keeps-root 0cbddad7a (root_leave), leave-answer-stale 0d3b45f61
(root_leave). Jobs in State. Not built yet: `departure_concurrent` over three voters with `committed-view`
(needs an in-process multi-voter root in test_shard_map's harness).

2026-12-01 (19): fresh contributor. Recorded: A12's evidence 261201-022331-0e3e15 passed at Xapiand:26860e5a7 (every
cluster test with the contact fix); A4's forged x20 and crossed x5 261201-022333-469729 passed; control
261201-022335-004f2b (same-contact) failed as required (exit 8). The earlier failure 261201-014529-5726cc was the
`forged` multicast-formation flake, fixed at Xapiand:26860e5a7 (Doing (18)). Merged master (Xapiand:1672ed5ac).
A10 step (a), the `cluster::Groups` binding (src/cluster/groups.*), as B24 ruled: per transport loop a
`strata::group::loop` on that loop's scheduler; one journal host for every group at `.xapiand/groups`
(`NodeOptions::journal`; the server passes it for every node), its IO off the loops (AsioCompletionDriver over
NativeCompletionQueue); one chore thread; `open_of` from the open each hosted group was stored with,
`member_of` from its Driver's membership; Send to the node the membership names for the peer incarnation, else
the node whose authenticated frames came from it (a joiner's leader); deliveries to `Driver::receive`, transfer
frames to `Driver::transfer`; installs fetch on the lane as `<group>:<name>`, served under one mutex so `forget`
waits for a read in flight; `store`/`forget` per group on its loop. RootRecords lost its loop thread, chore thread
and journal host: its records' index is `<root>/records`, its group rides `Groups`, and `open()` stores it on the
transport. Node::start: Groups before the transport, loops, Groups' Drivers, the root opened, then the port served;
stop: membership, the root closed on the running loops, the transport drained, Groups' Drivers ended, the loops.
The root is still the lone voter on node 1: step (b) adds voters by repair. The note's "The root's records", "The
node" and "Root replicas" say so.
Code at Xapiand:2059e4ed2. Local under `quiet light` (build/, Ninja): every cluster test, 62 of 62 (process tests
after R57: the first run put the journal at `.xapiand/journal` and the founder's token create failed `lock journal
directory`). Not proven yet: the binding's sends, deliveries and fetches carry no frame until step (b) puts a
second root member on the network (`root_grow` is their test). No mutant for step (a): it is a move with no new
claim; its evidence is that nothing regressed. 261201-032301-018cb8 (same run, tagged A10) cancelled and
resubmitted as 261201-032310-cc32f3 (A4, A12): A10 is not met by it.
async_check `--strict` at this head: 10 unclassified (groups.*) and 2 rows over count (node.h, server.cc): B25.

2026-12-01 (18): lead's message: evidence 261201-014529-5726cc FAILED, 58 of 59 passed and `cluster_server_forged`
failed. Not the merge: the cluster code is the same at both commits, and the test failed 5 of 20 local runs at
Xapiand:4d57be9fa and 3 of 20 at the head (quiet light). Root cause, from a dump of each node's view on a failed
formation: nodes 2 and 3 found each other by multicast before either reached node 1. An answer naming no leader kept
the same contact when the directory named no other member, and a node with a contact dials no seed, so the two asked
each other forever (leader 0, members 0, no refusal). Fixed at Xapiand:26860e5a7: the next contact is the next
directory member, else the next node a seed's dial reached, else none, so the next tick dials the seeds again. New
case `crossed` (nodes 2 and 3 seeded with each other first while node 1 is down; they form once it starts), and
`forged` dumps each node's view when its formation fails. Local at the fix: forged 0 of 20 failed, crossed 3 of 3.
Jobs in State; control `same-contact` restores the old rotation.

2026-12-01 (17): fresh contributor. Recorded: A12's evidence 261201-000206-fc8fe5 passed at Xapiand:4d57be9fa and all
12 controls failed as required (abb840 4233ff 84c377 db5f31 c0ffbe d1fe5f 094a0d 255781 eb3df2 b6e1ae 9f7176
ccc422). Merged master (Xapiand:7f0ca549f: B22's rows, ctest for tests/test_*_http.py); src/index_resolver_lru.*
and three site pages left the file set (index-delete's). async_check `--strict` at the merge: unclassified 0, none
over count, exit 0: no new rows.
A12's concurrent leaves (B20-B23 ruling): `departure_concurrent` (Xapiand:333baca9d), 20 rounds of 5 leaves issued
together on 6 active nodes at rf 4; each round exactly 2 pass and 3 are refused naming `twitter (4 copies)` and
`the 3 that would remain`. Local: 20 of 20 rounds, 4.5 s. The guard is check and mark in one root command.
Control `check-then-mark` (the check a read, the mark a second command): locally 0 of 20 rounds in 3 of 3 runs
(it also fails `departure_race`). Probed, not a control: `committed-view` (the check over the applied view, no
pending commands) passes 60 of 60 rounds: at a lone voter each submit's quorum read already follows the previous
commit, so the pending view is inert until the root commits over the network; it becomes A10's row (B24).
A12's open parts, as ruled: moving a leaving node's groups (B4); the root handoff (A10, B21).
A10: the root-replica lifecycle table, for the design check before any code (B24).
msg-4 (lead, B24 ruling) answered: recorded under Blocked on as B24 ruled; the note says it passed and that the root's
50 ms heartbeat is one group per cluster, never per index (Xapiand:fe99c2fd6). A10's build starts next round.
Evidence 261201-012948-a1922a FAILED at build: master's engine seam (Xapiand:3485e5a3f, more-like-this) added
engine::TermStatistics in src/engine/shard.h, and src/engine/search.h's own TermStatistics redefined it in every file
including both. Fixed at Xapiand:439f0820b: the search's figures, sums over an index's shards with a 64-bit df, are
`IndexTermStatistics`. Local under quiet light: every evidence target builds; cluster_search and cluster_shard_map 14 of
14 passed. Resubmitted: 261201-014529-5726cc at Xapiand:fe99c2fd6. Control 261201-012951-db42a6 (check-then-mark) failed
as required (exit 8, a test failure: its target never includes engine headers).

2026-11-30 (16): fresh contributor. A11 proven: evidence 261130-230403-a0622b passed at Xapiand:1b2b000ad and all ten
controls were killed (53d6a8, 722234, 5f1989, a0f88d, 13bc24, 8b74d2, a0c9ca, 973fbc, 865425, adec5f). B17's
async_check rows are on master (Xapiand:3c67672dc), merged here (Xapiand:b88598077). B19 ruled: `tick-paced`
replaces `full-teardown`, no change. A12 (M6) this round: lifecycle table first in the note ("Leaving and
removal", Xapiand:368988448), then the code at Xapiand:4d57be9fa (pushed):
1. Root commands (src/cluster/membership_root.*), one each: `leave(node, down)` refuses `root` on the root's
   node, refuses naming each index whose rf exceeds the active nodes left outside the leader's down set
   ("number_of_replicas: twitter (3 copies) need more nodes than the 2 that would remain"), else strata's
   `drain`; over the pending view, so two leaves see each other. `retire` only a leaving node holding no group.
   `remove(node, up, force)` refuses `root`, `up` without force, else retires with what it holds. Retired
   records stay; `prepare_admit` refuses a retired key `retired` before the token check.
2. `departure` method (0x5853000B; ops state, leave, retire, remove; node from the certificate but remove's)
   and `cluster::Departures` (src/cluster/departure.*): ask at the leader (one not_leader redirect); the leaving
   node polls its state each interval, on `drained` saves `.xapiand/cluster/retired` on the writer thread, asks
   `retire` once, then `on_retired`; resumed after admission on a restart; the leader retires leaving, drained,
   down nodes each interval.
3. Server/manager/opts: `xapiand node leave` (POST /:cluster/leave, answered at retirement or after 10 s with
   the groups left) and `node remove ID [--force]` (DELETE /:cluster/nodes/ID); `control_command` replaces
   `token_command`; `on_retired` stops the server (SIGTERM path, exit 0), then `erase_retired` empties the
   data directory but the marker; `resolve_identity` refuses a marked directory first (`refused: retired`).
   ControlSocket::stop lets answers handed in before it be written (at most 1 s).
Local under `quiet light` (build/, Ninja): shard_map departure_size 16, _race 7, _retire 17, _remove 12 checks;
shard_map leave; rpc_methods codec, malformed; process leave 26 checks (exit 0 holding only the marker,
restart with and without the token exits naming `retired`, `up` refused, a killed node removed, its directory
never admitted again): all passed.
Controls (`mutant/xapiand/cluster-a12-*`, local branches, each must fail its test): leave-unchecked,
down-usable, root-leavable, unnamed (departure_size); leaving-usable (departure_race); retire-undrained,
retired-key-rejoins (departure_retire); remove-up, remove-keeps-member (departure_remove); no-marker,
data-kept (process_leave); departure-op-range (rpc_methods_malformed). Ids in State.
Not a control: ControlSocket::stop's wait (a `node leave` caller losing its answer as the node stops):
a race, so no mutant fails deterministically; the process test sees the answer every run.

2026-11-30 (15): code settled at Xapiand:c0f264df9. The exit measured 3.01 s even with the fast exit: the first
keepalive went before the seed was routed (it failed, and the first refusal came at the next tick) and a refused
keepalive dropped the contact, so the recheck had no target. Now the first keepalive goes once the seed is routed
and the recheck redials the seeds when it has no contact: 2.63 s in 5 of 5 local runs (was 3.01-3.02).
Control `full-teardown` (the catch removed, SystemExit's teardown back) does NOT fail: probed locally it also
exits 2.63 s; the teardown before serving costs ~10 ms here, so the 0.45 s seen in round 13 was the tick pacing,
not the teardown. The fast exit stays as ruled (B18). The exit-time check's control is `tick-paced` (first keepalive
at the tick and no recheck, round 13's pacing, which measured 3.01-3.02 s); it fails the 3 s check by ~10 ms, so it
is thin: B19. Local: membership, node, server, process, shard_map 30 of 30; admission OK x3.
Final async_check rows for master (B17), as TSV (path, rule, pattern, class, count, reason):
  src/cluster/server.cc	mutex	lock_guard hold\(admission_mutex\)	allow	1	on_admission stores this boot's outcome under the admission mutex, on the cluster home loop once per boot; the start thread is its only other holder (cluster A11)
  src/cluster/server.cc	mutex	unique_lock hold\(admission_mutex\)	allow	1	admitted() on the server's start thread before it serves, never a loop (cluster A11)
  src/cluster/server.cc	wait	admission_changed\.wait_for	allow	1	admitted() waits for this boot's admission on the server's start thread before it serves, waking every 100 ms to see a stop (cluster A11)
  src/cluster/identity.cc	file	.	allow	16	(existing reason) plus: load_admission in Node::start on the start thread, and save_admission on the Node's writer thread at an offer, never a loop (cluster A11)
  src/cluster/identity.h	file	.	allow	7	(unchanged reason)
  src/cluster/node.h	file	.	allow	2	(existing reason) plus NodeOptions::state, the state directory, a path only (cluster A11)
  src/cluster/node.cc	wait	thread\.join	allow	2	(existing reason) plus the writer thread, joined from the server's main thread after its work guard is released (cluster A11)
Evidence: 261130-230403-a0622b (every cluster test at Xapiand:1b2b000ad, xapiand rebuilt). Controls on
`cluster_process_admission` at mutant branches off Xapiand:c0f264df9 (local refs; the remote's round-13 mutant
branches are stale, not force-pushed): 230405-13bc24 hello-unchecked, 230408-8b74d2 c1-ignored, 230411-a0c9ca
stale-runs, 230414-973fbc no-retry, 230416-865425 offer-unsaved, 230419-adec5f tick-paced. Unit controls passed
(failed as required, exit 8): 223606-53d6a8 c1-hello and 223610-722234 member-unchecked (cluster_membership_hello),
223614-5f1989 retry-short (cluster_membership_retry), 223618-a0f88d directory-boot-dropped (cluster_rpc_methods_codec).
Next: read the jobs; then A12 (M6 leave and removal) with a clean stop's `release` (R50).

2026-11-30 (14): lead's message (B17, B18 ruled, Xapiand:8c929d39f): merged master (Xapiand:713c0627e). Answered:
B17 (3): `save_admission` runs on the node's writer thread (`Node::writer_`, an io_context with one thread; R51),
the offer presented once its save completes, no keepalive meanwhile (`saving_`); `load_admission` stays on the
start thread. B18: a refusal before serving throws `cluster::AdmissionRefused`, and the manager logs it and exits
at once (`Logging::finish/join`, `_Exit(EX_CONFIG)`), as the abandoned-writes exit does; the retry stays 2.5 s.
The exit still measured 3.01 s: the refusal waited for the first tick at or after 2.5 s (ticks are not in phase
with the first refusal), so a keepalive now goes exactly when the retry ends (`recheck_`), which keeps "ends on a
duplicate answer at least 2.5 s after the first". The process case checks the exit within 3 s of the copy's
`admitting` line; control `full-teardown` restores the SystemExit path. Jobs of round 13 that ran the old code
were cancelled (a7cced, 6339b1, d21650, d169ef, 26d952, 85a87f); its unit controls run on (53d6a8 c1-hello,
722234 member-unchecked, 5f1989 retry-short, a0f88d directory-boot-dropped).

2026-11-30 (13): fresh contributor. Merged wip/xapiand/cluster-a11 (Xapiand:e356bcda9; the local branch deleted)
and master (Xapiand:914091190). Built (Xapiand:2b2a4d402, f55e4d769): consensus's `check_boot` at both ends
(`Node::check_boot` hops to the home loop; `Membership::check_boot` over the pure `check_hello`), `boot_refused`
feeding `admission_step(duplicate)`, `LinkOptions::boot` from the u64 boot, hellos claiming the directory version
that holds the boot's admission (`hello_version_`), directory members carrying their admitted boot (codec `b`),
the first keepalive sent as soon as a seed answers (was the next tick: 500 ms off every start), the retry
as `duplicate_ends` (pure, clock injected). Tests: `cluster_membership_hello` (verdicts at the leader and at a
member, C1), `cluster_membership_retry` (2.5 s from the first refusal, outlasting the 2 s window),
`cluster_process_admission` registered: hot copy, stale backup x3, kills ordered by events (`admitting`, the
`admission` file changed, `admitted`) each restarted at once, C1 (SIGSTOP, a copy started at once admitted once
the window closes and the frozen link dies, SIGCONT: the original exits `duplicate`, never admitted again).
Local under `quiet light`: admission OK (hot copy exit measured 3.02 s after its `admitting` line, see B18);
membership, node, server, process, rpc_methods: 28 of 28.
Evidence: <ids below, filled at submit>.
Controls (mutant branches `mutant/xapiand/cluster-a11-*`, each must fail its test): hello-unchecked,
c1-ignored, stale-runs, no-retry, offer-unsaved (cluster_process_admission); c1-hello, member-unchecked
(cluster_membership_hello); retry-short (cluster_membership_retry); directory-boot-dropped
(cluster_rpc_methods_codec). Not a control: `heard` from any boot in `admit_here` (the WIP list's
heard-any-boot): a copy's keepalive never reaches the leader now that its hello is refused, so no test can
fail it; the guard stays as defense in depth.
"Opens no group": no group rides the transport yet (Node's `member_of` answers none); the process test checks
the copy and the healed original are never admitted, which is what gates groups. Group membership by boot is
checkable once B4 opens shard groups.
Next: read the jobs; then A12 (M6 leave and removal), with `release` on a clean stop (R50).

2026-11-30 (12): lead's message (B13, B14 with C1, B15 ruled in the quest's Decisions, Xapiand:8fdd05a32): merged
master (Xapiand:75bb523fd). Answered: C1 is built into the wiring below (an admitted boot whose keepalive finds another
boot recorded is answered `duplicate` and exits); B15's single-root clauses are this round's target, the root-replica
ones marked pending after A10; B13 noted (A9's carry waits on the strata quest).
A14 proven: 261130-213538-8e3be1 (every cluster test at Xapiand:e59cd52b2, xapiand rebuilt) passed; controls all
failed as required (exit 8): d48a9d (per-source-9), 5d25ac (pool-65), a45760 (rate-1000), 6f75fb (slot-30s),
481af5 (joins-unwired), 11e0ee (rejoin-fresh-key).
A11 WIP (wip/xapiand/cluster-a11, Xapiand:cbc9e378f, one commit on Xapiand:75bb523fd's parent line; merge it to
continue): `AdmissionRecord` in the node record's `attributes` (32 bytes), `RootRecords::admit` (one command, the
snapshot updated at commit), the root leader's step inside the keepalive (Keepalive `admitting`/`number`, answer
`admission`/`number`; ruling R47), `heard` only from the admitted boot or a node with none, `duplicate` by the
table before any commit, the leader admitting itself in `tick`, the node's `admission` file (`save_admission`, by
rename, before presenting), `duplicate` retried 2.5 s before admission and final after it (C1), hourly refresh,
`Server` waiting for admission before it serves and exiting EX_CONFIG naming `stale` or `duplicate`, the manager's
`on_refused` exit for C1. Builds; locally process three, tokens and rejoin pass with it.
Not passing: the `admission` process case (written, not registered in CMake). Its first run: node2 admitted, but a
hot copy never exits: the copy dials node 1 as node 2 while the original's link is up, and the transport's hello
(duplicate lane, DTHL0003) settles that connection before any keepalive reaches the leader, so no `duplicate`
answer ever comes; the copy then disturbs node 2's later restarts. The design's own path is consensus addition 7:
`LinkOptions::check_boot` at the acceptor (refuse a hello whose boot is not the admitted one heard within 2 s, a
reason code for `duplicate`) and `boot_refused` at the dialer feeding `admission_step(duplicate)`; and
`LinkOptions::boot` set from the u64 boot. Open question for that step: how consensus settles a second connection
of one node id whose boot differs (a restart vs a copy); read links.h's hello settle before wiring. Also in the WIP:
`cluster_process_three`'s "node2 logs its join" accepts node 2 or 3 (the two joiners race for ids; it failed once
locally on that race).
Next: merge wip/xapiand/cluster-a11, wire check_boot/boot_refused, register `admission`, make it pass, then mutants
(dup-unchecked, heard-any-boot, stale-runs, c1-ignored, no-retry, offer-unsaved) and async_check rows for the new
hits (identity.cc file, server.cc condition wait) under Blocked on.

2026-11-30 (11): fresh contributor. Merged master (Xapiand:9798381ee: A7-A14 under Acceptance criteria, B12's rows).
Recorded: M4 proven at Xapiand:caeb4c610: 261130-210529-322ad5 passed, all nine `cluster-m4-*` controls failed as
required (ea0a38, 485237, 204631, f03b0a, a40385, cd3afe, 5f1662, d0e117, e2c138); re-filed under A7, A8, A9 below.
A14 built (Xapiand:10438fbb6):
1. `cluster::join_limits()` (src/cluster/node.h) names M4's join pool, consensus's `JoinService`: 64 at once, 8 per
   address, refused past either with no eviction, an address's bucket of 10 refilled at 10 a second, a 10 s slot;
   `NodeOptions::joins` carries it to `HostTransportOptions::joins`; `Node::join_service()` reads its counters.
2. `cluster_server_joincap`: 8 held from one address, the 9th closed at once, `busy` 1, none evicted; the 8 freed by
   the slot deadline at >= 10 s (`cut` 8) and closed; a 16-joiner burst from a refilled bucket delays at least every
   joiner past `10 + 10 T` (T measured) and at most 6; 64 held and the 65th closed with the per-address cap lifted;
   the real caps from 8 addresses of 127/8 fill 64 and refuse a 9th address where 127/8 is local (Linux CI; macOS has
   127.0.0.1 alone, so locally it prints that and fails only under CI). Arrivals are ordered: each joiner opens once
   the pool took or refused the last, since the handshakes' pool (2 per address before a first byte) evicts.
3. `cluster_process_rejoin`: a one-use token joins node 2; SIGKILL; its directory cut back to `node.key` alone (the
   state a kill between the root's commit and the save leaves, deterministic); restarted with the same token it
   logs `joined ... as node 2` again, is one of two members, node 1 never lists a third, and a new directory with the
   token exits naming `used`.
Local (quiet light, build/): joincap 102 checks passed (burst 0.045 s: 5 owed, 6 delayed); rejoin passed.
A11 not coded: its wiring is a state machine over the root, keepalives and hellos, so its lifecycle table went to
the note first (Xapiand:e59cd52b2) for the lead's design check (B14); the clauses needing root replicas or salvage
are B15.
Next: once B14 passes, build the wiring as the table says (admit command and method, state file, keepalives of
unadmitted boots never heard, release on clean stop, check_boot), then the process cases: hot copy `duplicate`
within 3 s and no group, backup `stale` on each restart, a kill between steps admitted, an immediate restart
admitted; m7_admission.py's cases beside them. Then A12 (M6).

2026-11-30 (10): fresh contributor. Read last round's jobs: 261130-200841-487cec (every cluster test, xapiand rebuilt,
at Xapiand:057f3a7c8) passed; 261130-200843-53afac (process single and three) passed; all nine
`mutant/xapiand/cluster-join2-*` controls failed the join case as required (c57834, ee8a69, 922c39, d7bd34, 3520f8,
7f9f82, 155aa2, 434895, c56dd9): the token join core is proven at Xapiand:3223fdef4 (same code). Superseded (ran
before the fixes, abort at founding): 661c46, f3f390, 9887d9, ed5334. CI 46573767596 at Xapiand:3223fdef4 not read.
Built M4's rest at Xapiand:caeb4c610:
1. `--token` (`XAPIAND_TOKEN`) and the state directory `.xapiand/cluster` (0700) replace `--cluster-cert/-key/-ca`,
   deleted with their docs and test use. `resolve_identity` (src/cluster/identity.*) is the design's table: nothing
   founds a cluster of one (cluster port closed: HTTP only, no UDP, until `token create` writes `open`); a token
   joins an empty directory through `--seed`, logging `waiting on cluster <id>` with backoff, never founding; a
   member ignores its own cluster's token; another cluster's (naming both ids), malformed, expired, revoked, used,
   and a key without certificate end the start (EX_CONFIG) as `the token is refused: <name>`. A signal ends a join's
   wait at its next round (`ServerOptions::stopping`).
2. `token create [--ttl D|never] [--uses N]`, `token list`, `token revoke ID` (CLI11 subcommands in src/opts.cc,
   `cluster::token_command`) over `.xapiand/cluster/control.sock` (src/cluster/control.*): HTTP/1.1, one request
   per connection, 4 KiB cap. Non-local callers refused three ways: a Unix socket (nothing off-host reaches it),
   mode 0600 in a 0700 directory, and the peer's uid (`SO_PEERCRED`/`getpeereid`) must be the server's euid, else
   403 before any route. Membership routes on HTTP: GET and DELETE 404, POST 405 (R40).
3. Tests: server `clusters` (A8 in-process: two foundings, two ids and CAs; A's token at B refused `cluster` by the
   joiner before the secret goes out; B's cluster with A's pin refused `ca`; A's secret at B refused `token`),
   `resolve` (the table's refusals by name, no message holds the secret), `socket` (0600, owner routes, another uid
   403, long request 400); process `single` (A7: founds, HTTP only and no UDP over 10 s, 0700/0600, routes not on
   HTTP, `--help` has no auth-off flag), `tokens` (A7: create opens the port and prints the run command, list,
   revoke, bad ttl/uses/id exit 1 by name, restart reopens, no output or log holds a secret), `three` (A9: two
   joins by XAPIAND_TOKEN, a member restarted with a revoked token runs, revoked/malformed/expired/used exit
   nonzero naming it never founding, another cluster's member names both ids, a joiner waits naming the cluster and
   joins once node 1 returns, down within 2 s, no log holds a secret), `multicast_two` (A8 on one multicast group;
   Linux CI only, the `-E multicast` local filter skips it).
Local under `quiet light` (build/, Ninja) at the commit: server join, clusters, resolve, socket; process single,
tokens, three: 7 of 7 passed. Mutants `mutant/xapiand/cluster-m4-*`, one per refusal or claim (State).
Next: read the nine controls and CI at Xapiand:c3425f178; if all fail as required and CI is red only on B12, M4 is ready for review but B13 (M3). Then whatever review asks. Not built: M3 (B13), multicast as a join's seed source (R41).

2026-11-30 (9): fresh contributor. Last round's jobs: 261130-192536-1486dd at Xapiand:2a5129366 FAILED (two causes
below); 261130-191354-1a89f3 at Xapiand:7761421ab superseded (before the key-pin fix, its aborts expected); controls
261130-192559-661c46 and 261130-192602-f3f390 "failed" by aborting at the founding (the cause 1 below), so they prove
nothing; 261130-192604-9887d9 and 261130-192607-ed5334 the same code, as meaningless (cancelling them was refused).
Reproduced locally (`quiet light`, Ninja, `build/`), then root-caused:
1. `cluster_server_join` aborted: `found_cluster` (src/cluster/identity.cc:235) wrote `ca.key` into a state
   directory nothing had made ("join: create .../one/ca.key: No such file or directory"). Fix: it makes the
   directory first (Xapiand:9d393fa39).
2. With 1 fixed, the join test failed at test_cluster_node.cc:490 (node 1 and 2 never form). Probed: every
   `Membership::record` at the root leader ended `invalid` (strata verdict 3), the root holding node 2 (admitted with
   no address) and not node 1. `prepare` (src/cluster/membership_root.cc:109) wrote `addresses = {peer, http}` with
   an empty HTTP address (the join test's nodes set none), which strata's `decode_node` refuses ("empty address",
   strata records.hh). Fix: the HTTP address is listed only when the node has one (Xapiand:9d393fa39).
3. `cluster_process_three` was not broken by the pin or the join: the job's `--build` built only test targets, so
   ctest ran the slot's stale `xapiand` from 1a89f3 at Xapiand:7761421ab (its log: "git:7761421ab", "node pins:
   the local certificate is not the local node's key", certificate pins against consensus's key pins). Locally,
   with `xapiand` rebuilt at the fixes, process_single and process_three pass; job 261130-200843-53afac runs them
   at Xapiand:89379cf29 with `xapiand` rebuilt. Every job now builds the `xapiand` target.
Locally at Xapiand:057f3a7c8: cluster_server_join, cluster_process_single, cluster_process_three passed.
Also built (Xapiand:057f3a7c8): `Node::mint_token` answers the token's id and text (`IssuedToken`),
`Node::revoke_token` (`Joins::revoke`, at the root leader); the join test now checks a revoked token is refused
`refused:revoked`. Controls, one per refusal and per fix, at new local branches `mutant/xapiand/cluster-join2-*` (the
old `cluster-join-*` sit on the abort): no-state-dir, empty-http, any-secret (`token`), ignores-expiry (`expired`),
ignores-uses (`used`), ignores-revoked (`revoked`), malformed-unnamed (`malformed`: the decode failure rethrown
unnamed), retry-spends (a retry spends a use), retry-any-key (admission matches any key: a different key reusing a
spent token joins as an existing node). Note: Xapiand:3c4379015.
Done so far: controls 261130-200849-c57834 (no-state-dir: aborts on ca.key) and 261130-200852-ee8a69 (empty-http:
fails at test_cluster_node.cc:491, the forming check) fail as required. The rest pending after one 600 s wait.
Next: read the pending jobs and CI at Xapiand:3223fdef4; then M4's `--token`/state directory (A9) and
`token create/list/revoke` on the local socket (A7), now that `revoke_token` and the token id exist.

2026-11-30 (8): msg (lead, unnumbered): CI green at Xapiand:bd739685c (run 46561717383, TSan included); B9 and the
fixture fix done. Recorded: 261130-183021-cb5278 passed; 261130-183002-2f2cc8 "failed" as a control because macOS
TSan ignores libcrypto, so it cannot fail here: Linux CI's red at Xapiand:e2cd89177 (run 46554746318) and green at
Xapiand:bd739685c are the before and after. B11 filed in hunt.md (Xapiand:517b32abd), left there.

M4, first slice (the token join). Merged master (Xapiand:ec9a6e654, campaign files only). Pins: strata at its head
a16bd14f (Xapiand:7761421ab), which pins consensus deb12f7b (token v2, DTJN0002 joins on the transport port, P-256
CSRs). Xapiand's own task/completion/journal/reactor pins already cover strata's; consensus's newer top-level pins
are not needed to build (the whole-build job decides). Consensus pins are key pins now: the node's own pin and the
tests' hash the key (Xapiand:89379cf29).

Built (Xapiand:2a5129366): `src/cluster/identity.*` (the saved identity, founding, `join_cluster` with backoff;
`certificate_names` moved here from server.cc, one place), `src/cluster/tokens.*` (the cluster record in the root
directory's attributes: CA, tokens by digest, expiry, uses, revoked), `src/cluster/joins.*` (every member serves joins:
the root leader issues through consensus's `Issuer`, others relay by the new `join` method 0x5853000A, one redirect),
`RootRecords::{cluster_record, found, mint, revoke, admit}` (admission is one root command: a known key pin answers its
node and spends no use, else check, spend, next id), `Node::mint_token`, `NodeOptions::founding`. Mechanism note:
cluster-membership.md "Joining with a token". Test `cluster_server_join`: found, mint, node 2 joins and forms, `token`,
`expired`, `used`, `malformed` refused by name, node 3's retry with its saved key is node 3, node 2 restarts from its
files. Syntax-checked locally against the slot's flags; not run locally (the jobs decide). Mutants
`mutant/xapiand/cluster-join-{any-secret,ignores-expiry,ignores-uses,retry-spends}` (Xapiand:c6cf9f5ae, 5e81af63d,
15a24548c, 25df3eae0).

Not built yet (next round): the run command's `--token`/`XAPIAND_TOKEN` and state directory replacing
`--cluster-cert/key/ca` in `src/opts.*` and `ServerOptions` (A9); `token create/list/revoke` on the 0600 Unix socket
(A7, M4); founding binds only HTTP and sends no datagram until the first `token create` (A7); two foundings refusing
each other's tokens and a joiner refusing another CA (A8: consensus's `cluster`/`ca` faults, needs a two-cluster
test); a `revoked` case; M3's carried indexes.

2026-11-30 (7): fresh contributor. Recorded last round, all as required: B9 forged 20 of 20 under TSan
261130-173616-c050a3 passed; control 261130-173621-4555eb exit 8 (our own race in libcrypto's verify callback
still reported); placement/server/shard map/node/rpc 261130-173625-724534 passed; control 261130-173630-575134
killed.

CI at Xapiand:e2cd89177 (run 46554746318), "Unit tests under TSan": cluster_rpc_unary, _statuses,
_handler-throws, _versions, _framing, _methods_wire red on "data race rpc.h:286 Service::~Service" (main
thread frees a handler that transport thread T2 read in ServerCall::received), and cluster_server_placement
on "posix_event::~posix_event" (the test's Loop freed while node 1's loop thread signals it after a post).
Ruled (b) for the rpc reports, by evidence:
- A/B on Linux CI: run 46539979540 at Xapiand:2d442d9fd (no suppression) passed all six; run 46554746318 at
  Xapiand:e2cd89177 failed all six. `test_rpc.cc`, `rpc_pair.h`, `hosts.h`, `Service` are identical between them
  (rpc.h/rpc.cc add only `placement`'s id); the one difference is B9's suppression. No mutant branch pushed:
  ci.yml runs on master, xapiand, fix/**, quest/**, quick/**, not mutant/**, and the natural A/B already exists.
- Mechanism: consensus `Connection` reads with `SSL_set_rfd` (connection.h:84), so OpenSSL's socket BIO calls
  `read()` from libcrypto.so; `called_from_lib` ignores that interceptor, and its FdAcquire with it. The
  handler's read precedes the reply, the reply precedes the client's `done`, the test's wait precedes the free,
  but TSan sees no edge across the TLS link. Writes go through consensus's own BIO (`send` from instrumented
  code), so only the read side is lost. The loss adds reports only (fewer happens-before edges); it hides none.
- Not (a): production `cluster::Node::stop` stops the transport, drains, joins its loops, then frees `service_`.
  Pair alone freed the Service while both hosts' loops ran (no call in flight; a contract breach of rpc.h's
  "serve() before the transport's serve()", whose handlers outlive serving).
- Narrowing the suppression is not expressible (B11): `race:` matches any frame of either stack, the
  own-race control's stack passes through libcrypto (X509_verify_cert), the forged race's libcrypto frames are
  unnamed (`<null> libcrypto.so.3+0x24f351`) and its top frame is the memcpy/memcmp interceptor.

Fix (Xapiand:890be96e3, tests only): `Pair` stops and joins both hosts before its Service and Client go, as
`cluster::Node`, `test_route`'s `Cluster` and `test_node`'s `Node` already do; `test_placement`'s Loop is
declared before the Cluster, so the nodes are joined before it is freed (that race is independent of B9: an
asio post signals the condition after unlocking). `tsan_suppressions.cc` says the TLS link carries no edge.
Class swept (fixtures that free what loop threads use while they run): rpc::Service owners Pair (fixed),
test_route Cluster (stops first), test_node Node (stops first), cluster::Node (stops first); Loops that node
threads resume awaits on: test_placement's (fixed), test_cluster_node's choose_interface (no node). The
fails-without is the same TSan run at Xapiand:e2cd89177 (261130-183002-2f2cc8), on Linux CI run 46554746318.

2026-11-30 (6): fresh contributor. Recorded last round: A2 shard map 261130-154814-db18d2 passed; controls
261130-154832-be0776, 261130-154834-58aa7c, 261130-154836-6b2dd8 killed (exit 8); A4 re-run
261130-154817-e85d06 passed. Verify at Xapiand:b9cdd672c red as expected: cluster 261130-154911-adceae
(membership, read, search, aggregations, failover, replay; history passes: B4, B8), no-walk
261130-154912-16d2b9 (`src/server/search_views.cc:2361`, the search task's B1 (a)). Merged master
(Xapiand:669598ff7, clean: the B9 decision, freebsd.yml).

B9, as the owner ruled (Xapiand:967a4d25f): `tests/cluster/tsan_suppressions.cc` defines
`__tsan_default_suppressions()` returning `called_from_lib:libcrypto.so` (R30), compiled into every cluster
test binary only under TSan; CI's TSAN_OPTIONS untouched. Control `mutant/xapiand/cluster-tsan-own-race`
(Xapiand:9fce505d0): in `forged`, nodes 1 and 2's home loops each run 50 `X509_verify_cert`s whose verify callback (called
by libcrypto) bumps one plain int, so our own state races from two nodes' threads inside libcrypto's callback.
Not run locally (the local TSan build queued behind an exclusive hold); the jobs decide.

Next 2 built (Xapiand:2a86e7c2e): the `placement` method (0x58530009: record, paths, create) answered by the
root leader, `not_leader` with the leader's id elsewhere, followed once. `ShardMap` replaces `RootShardMap` on
every node (R33): local reads at the root leader, the RPC elsewhere, an LRU of 65,536 records (R32) dropped
whole when the root epoch moves (R31: the root group's applied index, now in every keepalive answer) and by
path through `forget()`; a generation keeps an answer asked before a drop from being kept. `RootRecords`
gains `replace_index` (repair's change); its writes refresh the copy at once. Lifecycle table: shard-groups.md
"The shard map from any node". `cluster_server_placement`: four `cluster::Node`s over TLS; a create from node
2, a record replaced at the root (members reordered, incarnation moved), a join (node 4 takes a shard of `b`), a
leave (`d` off node 4) and the root's restart (R34): nodes 2, 3 and 4 read and route to the groups node 1 reads.
Local (`quiet light`): placement 26 checks; shard_map 5 cases, rpc_methods 3, node form, server
forged/root/standing green. Control `mutant/xapiand/cluster-placement-keeps-cache` (Xapiand:64e69c141,
`changed()` keeps the cache): fails 3 of 26 locally (lines 391, 392, 418: stale `a` after the replace and
after the restart).

Not built: Next 4's streamed `forward_write` bodies (the router's `LocalWrites`/`WritePeers` take a whole
`std::string` body; streaming changes both and the HTTP side that feeds it, which is B4's file), left for the
round that wires B4.

2026-11-30 (5): fresh contributor (the last one ended at its budget). Recorded last round: A4 tests
261130-143046-edef63 passed; controls 261130-140228-d3e099, 261130-140232-9f175d and 261130-143050-cf9e59 killed
(exit 8). Merged master (Xapiand:b9d3e3ed5, clean: master-rows-after-jrw at Xapiand:e7c7bf85e, B7's rows).

CI at Xapiand:92eccd4aa (run 46527984950), root-caused:
- "Build + unit + smoke": `async_check --strict` had 15 unclassified; master's B7 rows cover 14. The 15th,
  `src/cluster/server.cc:80`, was B6's second read of the certificate PEM with `fopen`. Fixed at the cause
  (Xapiand:98860f142): the server reads node and cluster from the leaf the TLS context already loaded
  (`SSL_CTX_get0_certificate`); one read. Locally `--strict`: unclassified 0 at Xapiand:b9cdd672c.
- "Unit tests under TSan": `cluster_server_forged` failed on a data race inside libcrypto (memcpy under two
  OpenSSL-global rwlocks on one loop thread, memcmp with none on another node's loop thread, both inside
  `Connection::want`'s handshake step). Both sides are in uninstrumented OpenSSL 3.0; the locks are
  OpenSSL's own, created by `CRYPTO_THREAD_run_once`. No Xapiand object is shared unsafely: each node has its
  own SSL_CTX; OpenSSL documents its shared state as thread-safe and TSan cannot see its atomics. Passed in
  the run before (flaky). B9.

Built (Next 2, the part inside the file set; Xapiand:1e9fbd04b, b9cdd672c): `RootRecords` proposes and reads
`strata::placement` namespace records: `create_index` (an existing path answers its record), `index_at`,
`paths(prefix)` (a key range: keys store `/` as byte 0), `set_leaving` (strata's `drain`). `src/cluster/shard_map.*`:
`RootShardMap` (the `ShardMapView` over them on the root's node, liveness from `up`), `replicas_of` (witnesses
out, preferred leader first), `install_of`/`installs_of` (what a node opens of a shard's group: founder with
the record's voters, joiner for a learner or witness, none). `tests/cluster/test_shard_map.cc`: place (rf 3 on
three nodes: all voters, each node one preferred leadership; rf 2: two voters and a witness, search reads two;
rf 5 runs short at three, rf kept; a second create answers the first record), join (node 4 takes the next
shard), leave (a leaving node takes none of 8 later shards; its own stays), restart (four records and paths
equal after the root group reopens; the next group id unused), install. Local under `quiet light`: 49, 12,
17, 21, 19 checks; with process single/three and server root/forged all green. Mutants
`mutant/xapiand/cluster-{map-keeps-witness,paths-raw-slash,leaving-noop}`. Mechanism note: shard-groups.md
"The shard map".

Lead's note on pushes (unnumbered): this round had pushed nothing before it (origin was at Xapiand:7c7b73265);
one push at the end of the round, as asked.

2026-11-30 (4): read last round. A4 tests 261130-130315-081641 passed; controls multicast-no-dial and root-forgets
killed; standing-any-answer 261130-130322-cbd06b SURVIVED (the test only checked `down` within 2 s, which the
mutant still reached between answers). CI at Xapiand:2add77b9d (run 46512759538): docs E2E and TSan green;
"Unit tests under TSan" and "under ASan + UBSan" red on `cluster_server_standing` (nodes 2 and 3 never `up` again
after node 1's restart); "Build + unit + smoke" red at `async_check --strict`: 14 unclassified hits in
`src/cluster/membership_root.*` and `node.*` (start/stop paths on the main thread), rows outside the file set (B7).

(a) The standing gap, and the bug it hid: the test now holds node 1 stopped 3 s after `down` and checks no `up`
or `suspect` follows and `standing()` stays `down`. At the old code that failed the restart check
(locally 2 of 20, as CI's sanitizers did): once nodes 2 and 3 lost the root leader, each answered the other naming
no leader, and an answer with no leader kept the same contact, so neither asked node 1 again. Fix
(Xapiand:089a5cb13): an answer naming no leader (or this node) moves the contact to the next other member in the
directory (the same contact when there is none, which multicast's first contact needs). Class (the keepalive
target's transitions on an answer): names its sender (stays, refreshes standing), names another node (follows
it), names none (rotates, the fix), a miss from the leader (rotates after `suspect_after`), a miss from a contact
(rotates). Tests: `standing` (hold, then restart) for none-and-miss, `form`/`down`/`multicast` for the rest.
Locally: server 4 cases x3 and node 4 cases green; standing-any-answer-2 mutant fails 6 and 8 of 20.
Controls killed (exit 8): 261130-140228-d3e099 at `mutant/xapiand/cluster-standing-any-answer-2`
(Xapiand:3a5b6a355; lines 310-312: nodes came back up while node 1 was stopped) and 261130-140232-9f175d at
`mutant/xapiand/cluster-standing-no-rotate` (Xapiand:3b9a39569; line 317: never up after the restart).

(b) B6 built (Xapiand:349229200), msg-3: `--cluster-cert/--cluster-key/--cluster-ca` (PEM, until M4),
`--cluster-port` (9880), `--seed HOST[:PORT]`, `--no-multicast`; `XapiandManager::run` starts the node on the main
thread before setup, `join()` stops it first; node 1 holds the root in `.xapiand/root` (R24). The server sees only
`src/cluster/server.h` (std types); the libraries moved to `src/cluster/CMakeLists.txt`, linked into
XAPIAND_OBJ under TLS (consensus's transport on with TLS, not only with tests). Without the options a server is
as before: `tests/cluster/test_cluster_process.py single` (HTTP port alone, no UDP socket, no root directory, no
cluster log line, exit 0). `three`: three processes from one seed apply a directory of three, node 1 holds the root,
node 3 killed is logged `down` at node 1 in 1111, 1194, 1373 ms, all exit 0 on SIGTERM. Control
`mutant/xapiand/cluster-server-no-start` (Xapiand:ce7144870). Notes: mechanism note "The server", site
`options.md` "Cluster".

The cluster check cannot turn green this round: read, search, aggregations, failover and replay need the shard map
and write path (B4), and its membership item reads `GET /`'s `nodes`, which `node_obj` in
`src/server/search_views.cc` (not in the file set) does not list (B8); its nodes also need the cluster options
(the harness's `--node-args`, B8).

2026-11-30 (3): msg-2 answered: master merged (Xapiand:3c1074cdb, clean; it brings `harness/async_allowlist.tsv`'s
`LeaderHints` row, B5); `harness/async_check.sh --strict` exits 0 there (279 hits: allow 263, owed 0,
unclassified 0). M4's token join stays last, against strata's consensus pin once strata-journal-behind moves it.

Built the rest of A4 (Xapiand:baf25b9d3): `src/cluster/node.*` (`cluster::Node`: loops, transport on the cluster
port with only its own pin, RPC, `Membership`, consensus `Seeds` multicast dialed through `Membership::dial`,
start/stop order), `src/cluster/membership_root.*` (`RootRecords`: `Root` over `strata::placement` node records
in a lone voter's root group, its own journal and index), `Membership` changes (the root leader records itself;
multicast dials beside `--seed` ones; its own liveness `standing()` from the root leader's answers, judged at
tick and sweep; `Root::record` carries name and HTTP port), `tests/cluster/test_cluster_node.cc` (multicast,
forged, root, standing; multicast cases skip 77 off CI where no interface carries it), the mechanism note's
"The root's records", "This node's own liveness", "The node". Local under `quiet light`: node 4 cases and
server 4 cases green three times in a row; standing: nodes 2 and 3 `down` 1497 ms after the root leader stopped;
forged: 174 other-cluster announcements dropped, the other CA's node refused `tls` (its chain fails the
handshake before the pins). Mutant branches `mutant/xapiand/cluster-{multicast-no-dial,root-forgets,standing-any-answer}`.
Not built: the server's startup constructing `cluster::Node` (B6), the token join (M4).

2026-11-30 (2): read the round. A2 route tests 261130-094104-6d4fd5 passed; control 261130-094109-029984
failed as required (mutant killed); A5 at the merge 261130-094112-157d2a passed. Expected reds:
cluster check 261130-094121-f2fa49 (membership, read, search, aggregations, failover, replay: nodes 2 and 3
answer 404 for node 1's index, since nothing routes a write or a read across nodes; green needs the
shard map and the write-path hook, Next 2 and B4, and this round's membership wired into the server);
no-walk 261130-094121-d623ae (`src/server/search_views.cc:2361` still calls `expand(Endpoint::cwd`;
green once the search task's B1 (a) takes `search_views.cc` and replaces the walk with the root's
records). CI at Xapiand:d0a3ab212 (run 46476061485): TSan, ASan+UBSan, unit under ASan+UBSan,
TSan unit, docs E2E green; Build + unit + smoke red at `async_check --strict`: 4 unclassified
`std::lock_guard` in `src/cluster/write_route.cc` (`LeaderHints`), this quest's; the row it needs is in
`harness/async_allowlist.tsv`, outside the file set (B5).

Built this round (Next 3, first slice, A4): `src/cluster/membership_node.*` (`Membership`: seed dials
over TLS authenticated by the pins under the cluster CA policy, keepalives to the root leader, the
leader's liveness table and sweep, the directory fetched on a newer version and applied with its pins),
the `directory` RPC method, `tests/cluster/test_node.cc` (form, refused, retired, down) and the
mechanism note's wiring section. Local, under `quiet light` at Xapiand:c077fd580: form 44 checks,
refused 15, retired 7 (refused everywhere in 491 ms), down 7 (logged 1742 ms after the kill),
rpc_methods codec/malformed/wire 188, all green. Mutant branches
`mutant/xapiand/cluster-membership-{no-fetch,trust-first-use,no-sweep,keeps-removed}`, one per claim.
Not built: the token join exchange (M4; consensus additions 1 to 3 exist on no consensus branch),
multicast `Seeds` wiring (`dial()` is its hook), the `Root` over the root group's records, and the
server running `Membership` (needs the root group and the opts; with the shard map, Next 2).

msg-1 (lead, B3 and B4): B3 closed by PLAN D149; this round builds on it (the cluster CA is the trust
anchor, a CA-signed node is pinned at first join, then the directory's pin is applied everywhere).
B4 left as the lead wrote: nothing built in `handler.*`, `shard_group.*` or `pool.*`.

2026-11-30: merged master (1314 commits: journal-replaces-wal, consensus-join-v2, consensus-recover-gate,
placement, group-heal, node-admission, multicast-seeds) at Xapiand:cc8f51ffe. One conflict,
`CMakeLists.txt`: master's task, completion and journal pins kept; consensus now comes from strata's pin
(consensus:6e1122cc, which has the RPC lane, transport admission and `Seeds`); `CONSENSUS_TRANSPORT` is set
before strata makes consensus available, with reactor declared ahead so Xapiand's reactor pin wins (R13).
Built A2's routing core: `src/cluster/write_route.*` (`route_write`, `serve_forward_write`, `LeaderHints`,
`RpcWritePeers`), `tests/cluster/test_route.cc` (7 cases over three TLS hosts), `docs/mechanisms/shard-groups.md`.

Local, under `quiet light` at Xapiand:d0a3ab212 (Ninja, build/): all 28 `cluster_*` tests pass
(rpc 9, rpc_methods 3, route 7, membership 5, search 4); route cases 11, 18, 11, 6, 10, 6, 12 checks.
Consensus at strata's pin needed two test fixes (Xapiand:d0a3ab212): `HostTransportOptions::open_of`
is required now, and OpenSSL's headers must come as user includes (R15).

Old jobs at Xapiand:ff4ca20e7, stale (master changed underneath: the shard path is now strata::group):
261121-172909-58037c (cluster_* tests) passed; 261121-172931-6d32fb (admission control) passed as required;
261121-172942-3f8c76 (cluster check) red on membership, read, search, aggregations, failover, replay (no
shard map yet: nodes 2 and 3 404 on node 1's index); 261121-172942-792d1c (no-walk) red: the walk is still
at `src/server/search_views.cc:2361`, which the search task takes once journal-replaces-wal freed it.

2026-11-21 (2): A5 closed: TSan x3 261121-085756-35e5b9 and plain 261121-054412-d9be07 green, CI
green at Xapiand:ff4098d0b (CI 44910406634, arm64 44910406427, FreeBSD 44910406369). Built what
waits on nothing: membership's M7 admission rule (`src/cluster/membership_admission.*`) and the
root leader's keepalive table (`src/cluster/membership_liveness.*`), pure code with unit tests
(`tests/cluster/test_membership.cc`: admission, the model's 4,000 random histories, cold check,
liveness, duplicate) and `docs/mechanisms/cluster-membership.md`. No master merge: these jobs need
nothing from it.

2026-11-21: read the 2026-11-20 jobs and CI at Xapiand:44c2ba5e4; fixed this quest's one red,
merged master (clean, Xapiand:4fa179c7c), pushed. Membership design is at revision 3
(`docs/design/cluster-membership.md`), waiting on the lead's design round; nothing of it is built.

Failures and whose they are:

| Failure | Cause | Owner |
|---|---|---|
| TSan `cluster_rpc_streams`: 261120-095830-2935c9 (exit 8), CI "Unit tests under TSan" | `test_streams`' forward_write handler ran `CHECK_EQ` on the loop thread, racing `testh::checks` | this quest; fixed at Xapiand:a2470c24a (the handler records an atomic, the main thread checks) |
| build-test 261120-104100-17872a (exit 1; ctest 89/89 green), CI "Blocking calls on reactor paths", arm64 and FreeBSD rows `t1_strict_owed` and `gate_tools` | `async_check --strict`: `async_allowlist.tsv:37` `src/engine/strata/shard.cc` 6 hits for 5 allowed, `pool.cc` row stale; files this branch never touched | master at the merge base Xapiand:b9de2ed42; fixed on master by Xapiand:bf593a759 and Xapiand:7290c10d8, in this branch by the merge |
| cluster 261120-104101-0779b2 (exit 2) | `harness/run_all.sh cluster`: "unknown layer: cluster" | the lead's; fixed 2026-11-21T05:54 (the check now runs the checklist on 3 and 5 nodes); expected red until `shard-map` |
| no-walk 261120-104101-65db6c (exit 1) | `expand(Endpoint::cwd` is still in `src`: removing it is task `search` (A3), not built | expected red until `search` |

Passed and standing: e2e 261120-104101-6fec3b; A5 tests 261120-104107-5a4591; fuzz smoke
261120-104118-187dc4 and seeds 1-3 261120-104125-6ca616, 261120-104127-4d45de,
261120-104128-564b3a (75 min, no crash); ASan+UBSan 261120-095833-f98de7.

## Next

- Round 77 (next contributor), chain at Xapiand:c8cf81d6b (State's ids, Doing 77):
  1. Read each job: tests pass; restarted and paused pass in 261209-064237-f92cf6 (each count line names its
     seconds: the bound is 10 s) and inside every-cluster-test 261209-064227-d8d4c7; fails-without probe-unheard
     261209-064239-3f9802 must show a count FAIL line in each case; routing 261209-064223-745f02 and S7
     261209-064229-39f552 end with async_check clean; the cluster gate 261209-064241-5dc399 GREEN at 3 and 5 nodes.
  2. The lifecycle table (Xapiand:d4ad4b056) awaits the lead's design lens; a change there is one more round.
  3. A real failure: iterate through a probe job, then one chain. All green: State "waiting on review"; push.

- Round 76 (next contributor), chain at Xapiand:5245b707c (State's ids, Doing 76):
  1. Read each job: tests must pass; the three fails-without must show a failed test (rf-unclamped: cluster_server_placed;
     s7-serves-saved: cluster_process_saved_removed; ready-point-once: cluster_process_ready_term); the cluster gate
     GREEN at 3 and 5 nodes. A test job exiting 125 ("slot moved") did not run: `campaign job rerun ID` in its slot.
  2. A real failure: fix in the worktree under `quiet light`, then one chain again.
  3. All green: State "waiting on review" for the lead (the correctness re-check runs in parallel). CI at the head.

- Round 75 (next contributor), code Xapiand:ba63efd53:
  1. Read 261209-013436-6b518c (S7: "FAIL: node1 keeps node3 linked") and 261209-013437-ec172f (rf-unclamped:
     "FAIL ... record->rf == 3u"); CI at Xapiand:e62e51a7a (E2E, TSan, ASan rows: the docs e2e layer, green locally).
  2. After the lead merges cluster--parity-views: ONE chain at that head: build; in slot xapiand-cluster-r72 the
     stale criteria (A5 rpc tests + TSan; A7-A9, A13-A14 every cluster test; A10 node/root cases; A11 cold cases),
     A2/A3 tests, A6 placement set (cluster_server_placed, cluster_process_placement), A12 S7 set, A15 ready_term
     and commit row; gates last (`campaign verify cluster --for A1`) in the quest slot. Check each spec with
     `campaign job show ID`.

- Round 74 (next contributor), code Xapiand:318501f2d, journal Xapiand:33a804a4b or later:
  1. Read the final chain (State's ids). Each test job is evidence for its criterion. Each fails-without must show
     FAIL lines (commit row: the revision and the mark checks; ready-point-once: ready_term's "every answer is a
     201"). The gates must be GREEN at 3 and 5 nodes.
  2. A test job that exits 125 ("slot moved") did not run: `campaign job rerun ID` in its slot. Fix a real failure
     in the worktree under light iterations, then queue one chain again, with its tests in a slot apart from the gates.
  3. All green: State "waiting on review" for the lead. Open: rpc_methods.h's DSL search types go, with A5's rows
     moved onto search_host's wire (Rulings 73 (1)).

- Round 73, the rest (contributor 73), code Xapiand:d0b5cfc58:
  1. Read iteration 261208-233741-4115d1 (iter.sh: build with -k 0, cluster_search_* (test_search's new document
     check), fanout x2, multishard, checklist at 3; logs ~/.scratch/xapiand/cluster-r73/it3). Fix and iterate in slot
     xapiand-cluster-r72 until green; add the checklist at 5 to the last iteration.
  2. The lead's commit row (Doing 73, "Lead's row"): route `commit_blocking` through `commit_group` with the group
     open, rewrite test_pool.cc:3087, and the power-loss crash test that fails at the bare commit; fold into the chain.
  3. Mutant mutant/xapiand/cluster-r73-drop-shard (Xapiand:4fed9f575) is on Xapiand:2bbd20a5d: regenerate it on the
     final head (the same one-line skip in `cluster::search`'s slot loop) before its job.
  4. Then State "ready for review" and the chain once, gates last: build; cluster_search_* + cluster_process_fanout
     (A3); routing, multishard, schema rows (A2); placement (A6); S7 (A12); ready_term verbose (A15, now 15 writes a
     round); crash loop routing x20 two at once; fails-without: fanout at the drop-shard mutant (A3, --fresh) and
     `bash harness/cluster/replica_list_mutants.sh ready-point-once` (A15, must show a FAIL line); the commit row's
     crash test at the bare commit; then `campaign verify cluster --for A1` alone once the chain is done.
  5. Next round: delete rpc_methods.h's DSL-shaped search types with A5's rows moved to search_host's wire (Rulings 73).

- Round 73 (after round 72's chain): the A1 gate's remaining items (search, aggregations, replay's counts) need
  B38 step 6, not routing: `search_view`/`count_view` call `cluster::search` (src/cluster/search.*: `RpcNodes` over the
  `stats`/`search` methods, `LocalShards` over the pool), and node.cc serves those methods; today no HTTP caller exists,
  so a search reads only the shards the node holds (iteration 261208-220016-f37b59: read and failover pass, the three
  count items fail at 3 and 5 nodes). Lifecycle table first if it adds state.
- Round 72 (next contributor), the A1 gate: R-P1, multi-shard write routing, so `harness/cluster/run.sh check`
  passes at 3 and 5 nodes (job 261208-205720-88108e's command; node logs under the slot's build/cluster/run-*/):
  1. First the lifecycle/routing table in docs/mechanisms/shard-groups.md "Write routing" (State "blocked on lead:
     design check"): per document view (PUT/PATCH/DELETE/GET by id, POST without id, UPDATE), which shard and which
     node serves it, what is read on which node, and what a miss reads.
  2. The document's shard from the record's schema (R-P2b: `ShardMap::stamped`/SchemasLRU give the id field's type,
     hence its term and `id_shard(term, n)`), and `routed_elsewhere` routes a multi-shard index's document request to
     that shard (`recorded[shard]`), not only a one-shard index (search_views.cc:944-950).
  3. At the serving node, a cluster index's written reads touch only shards this node votes in: `find_docid_term`'s
     miss scan (handler.cc:1945) and `least_used_shard` (2055) must not pin a shard placed elsewhere (every cluster
     write routes by id_shard, so a miss on the routed shard is a miss; a POST picks among the shards it can serve or
     routes). Find what else opens every shard on one PUT (the 5-marker probe 261208-032346-2da5ee: the schema save?).
  4. Tests: a 5-shard index on 3 nodes, a PUT by id at a node voting in none of the doc's shard's voters answers 2xx
     and reads back at each voter; a mutant restoring the one-shard-only route fails it. Then the gate.
  5. Round 71's chain (Doing 71) must be green first: read its eleven reruns; record A2's failover line in Evidence.
- Round 71 (contributor 70), at Xapiand:2b5464162: chain rerun queued (Doing 71); mutants killed (fc5e11, f02e84,
  caa18c). (Done: 1-2 below.)
  1. Read iteration 261208-200645-6ede8b (r71 iter.sh: the chore tests, the new written-reads test, test_pool,
     test_node, ready_term x4, routing x12 at 3; failing runs under ~/.scratch/xapiand/cluster-r71/it1).
  2. When green: State "ready for review", then round 70's chain once (below), plus this round's fails-without:
     mutant/xapiand/cluster-r71-written-on-chore (home repo ref; r70's shard.cc/pool.h/shard.h under r71's test),
     `xapiand_test_pool test_a_leaders_written_reads` must FAIL ("waited behind the chore").

- Round 70 (contributor 69), at Xapiand:739cf21c7 (journal Xapiand:8f6274f12 or later):
  1. Read iteration 261208-192450-15833d (queued under load at the hand-off): its log prints each chore case as
     "waited behind it, 0 lease breaks"; test_pool, test_node, ready_term x4, routing x12 (3 at once); failing runs
     kept under ~/.scratch/xapiand/cluster-r70/it1. Iterate with ~/.scratch/xapiand/cluster-r70/iter.sh OUT.
  2. When green: State "ready for review", then the chain once: build; routing verbose; placement, S7, ready_term,
     schema rows; the mutants not killed incl. ready-point-once; ready-read-once; the crash loop
     (harness/cluster/process_loop.sh KEEP 20 2 routing, light, logs kept); and this round's two fails-without, each
     on test_pool filtered to its test at its mutant (made, not pushed, refs in the home repo):
     mutant/xapiand/cluster-r70-group-chores-off = Xapiand:03334db4d (`xapiand_test_pool test_a_group_index`), and
     mutant/xapiand/cluster-r70-chore-may-not-block = Xapiand:66c21bc6f (`xapiand_test_pool test_a_group_chore`:
     an ASSERTS build aborts at sync.cc:68).
  3. A single-node write+read load after it (Rulings, round 70: lone voters' refreshes moved to the shard chores).

- Round 63 (contributor 62):
  1. Jobs in State. Fails-without for this round: the routing test at Xapiand:10987639d against xapiand at
     Xapiand:1d2f7d0d1 (the failover rows fail there: every write times out).
  2. Then Step 2 of the lead's assignment, untouched this round: the ready point's away-and-back test and its skip
     mutant (blocking); path invalidation per the approved table; R-P2b/SchemasLRU wiring with its four rows and
     the incarnation row; the stale-count and single-read value tests.
  3. Reachability gap left: a node marked gone is reachable again only on an answer from it or a liveness `up`
     at the root leader; a non-leader node whose old root leader restarts learns it only through a redirect.
  4. Record the failover time from the routing job's verbose line in Evidence (A2).

- Round 62 (contributor 61):
  1. Jobs in State. If the build fails, the round's three commits are its suspects (none compiled before it).
  2. If routing passes: evidence is the State chain. If it fails: the logs are kept only for failures' last 40
     lines; rerun the probe command of 261208-062054-80aa6e at the head (CLUSTER_PROCESS_KEEP=1, logs under
     ~/.scratch/xapiand/cluster-routing/).
  3. Owed, the approved tables' code: the ready point per term's own test (leadership away and back, then ids
     unique and increasing) and its skip mutant (`ensure_ready` returning once `ready_term_ != 0`); path
     invalidation with load-bearing caps, the whole-drop metric by reason and its rows.
  4. R-P2b wiring: SchemasLRU through `ShardMap::stamped` / `replace_attributes`; the four R-P2b rows; the
     incarnation row (and the serving node comparing a relayed write's group and incarnation with its record).
  5. Owed value tests: the stale-count rewrite (`follow_record`) and the single shard-map read.
  6. Hunt: an idle close of an electing group (sweep item 7); `ShardMap::forget` on unknown_group.
  7. Scratch: ~/.scratch/xapiand/cluster-routing/ (probe logs, the diag worktree on branch
     scratch/cluster-routing-diag, never landed): remove with `git worktree remove` once routing passes.

- Routing, continued (contributor 58 stopped at its context budget, 2026-12-08):
  1. Read job 261208-042603-22107a first: compile errors in the round 58 code are the first fix.
  2. The shard count from the record in a cluster (Doing 58's gap): `resolve_index_endpoints_impl` builds the
     endpoints from the record, async, for writes and reads; then cluster_process_routing should pass.
  3. Fails-without: the routing test file at the fix against the binary at Xapiand:d3d7f3756 (`--ref fix=`), as
     round 56 did.
  4. R-P2b's schema record once P3 is answered (strata `namespace_record.attributes`): its lifecycle table first,
     then the lead's four rows (concurrent field adds merge; no root call in steady state, measured once; every
     node routes by the new schema; single node unchanged), then multi-shard routing (the doc's shard from the
     record's schema) and R-P1's 503 goes.

- Routing, B38 steps 3-4, for the next contributor (R-P1: must land in this quest before cluster does). The plan:
  1. Run the views' request as a relayed request: LocalWrites runs a `Relayed` request through
     `dispatch_request` on a synthetic Request and captures the status, content type, headers and body. It
     needs a Request/response seam in src/server/http_*.h, which is outside the file set: ask the lead first.
  2. A write whose shard's voters do not include this node calls `route_write`
     (src/cluster/write_route.*) instead of opening. Its target is the group leader from LeaderHints, else the
     record's first voter. The node serves `forward_write` (node.cc's service). `ShardMap::forget` runs on a
     redirect, an unknown group or an incarnation mismatch. The 503 at pool.cc found ("placed ... on other nodes")
     then becomes unreachable from the write views; keep it as the open's guard.
  3. A write must open only the shards it touches. Today one doc PUT opens all 5 shards (probe
     261208-032346-2da5ee: one PUT left 5 markers), so a node voting in only some shards cannot write at all.
     Find what opens every shard (the schema save to each shard?) and route those writes too.
  4. Tests: A2's rows (one forward with a fresh hint, at most two with a stale one, 503 + Retry-After under no
     quorum), and cluster_process_placement extended so a doc PUT at a non-voter answers 2xx and reads back from
     each voter.

- Hunt: cluster_server_departure_voters timed out under a host load of 14-17 in suite 261207-223928-3e04c9
  (`refused unavailable: the root did not commit it`); alone it passed 20 of 20 (153206-e2f4ce). Its deadline under
  load is a hunt, not a cause found.

0. Done 2026-12-01 (25): `cold`, `cold_lagging` and the root gate; B28's pin (msg-7). Left of step (c): `leader_changes`
   with B29.
   B29 attributed and written up (Blocked on); when Detent's fix lands, pin it, register `leader_changes` (CMake
   foreach), restate its copy bound (R62), add `election-forgets-heard`.
   Plan for the rest of step (c), for the next contributor: `cold` as the table's "cold start, no leader" row: a
   `cold` method (the voter's saved admission number, once per peer at start while its replica has no leader),
   answered by `cold_check` against the receiver's own copy, which needs a local read of the root's applied
   records at a follower (`Group::read` reads only at the leader today); `Groups` drops root frames from a peer
   until either end accepted the other; `stale` exits the voter. `cold_lagging`: a voter's `.xapiand/root` copied
   back from before another voter's refresh, its `admission` current; every voter admitted; controls
   `cold-any-number` (cold_check accepts all: a stale backup of a voter joins the election) and a too-strict one
   (stale above the record). B4's pin move done at Xapiand:b0bdcabc9 (its suite job in State); B28's and B29's
   fixes come with Detent's next consensus pin; `root_leave_early` goes green with B28's.
1. Record the State jobs in Evidence (A4, A9, A10, A12) and the controls.
2. Step (c), the rest: `cold` request with `cold_check` (a voter's saved admission number, sent once to each peer
   before root frames are accepted from it); process cases `founder_emptied` (also the byte scan for the CA key),
   `cold_lagging`, `leader_changes`; controls founder-root-only, cold-any-number, election-forgets-heard. The
   `peers` case already shows a cold restart of two voters (no cold_check yet), so `cold` is the safety part.
3. B4's pin move (msg-5): consensus:901b677 and journal:cf2bebb, declared in Xapiand's CMakeLists before strata;
   a full cluster run at the move. Then B28's fix with Detent's next consensus pin; `root_leave_early` goes green.
4. D5's "own groups from local metadata" part of the cache, with B4 (the write path's group metadata);
   the router calling `ShardMap::forget` on a redirect, unknown group or incarnation mismatch.
5. B4's wiring (once the lead widens the set): the write path resolves a shard through the map, opens its
   group by `install_of` on `Groups` (voters instead of the lone voter), and calls `route_write`.
6. Streamed `forward_write` bodies (uploads past 16 MiB) through the router; `linearizable` reads.
7. The token join (M4) last; the cluster check's membership item (B8). B11, B13 as ruled.

### B38 design (2026-12-01, contributor 36): the HTTP paths through the shard map

What exists: `route_write`, `serve_forward_write`, `RpcWritePeers`, `LeaderHints` (src/cluster/write_route.*),
`cluster::search` fan-out with `Nodes`/`LocalShards` (src/cluster/search.*), `ShardMap::shards/create/record`,
`install_of`/`installs_of`. None is called from the HTTP side: `grep route_write\|cluster::search src/server
src/database` is empty, and no node serves `forward_write`, `get`, `stats` or `search` (node.cc:232-234 serve
departures, placement, joins only). Two journal hosts run per process: `ShardGroups` (src/database/shard_group.*,
`.xapiand/journal`, every shard a lone voter, its own loop) and `cluster::Groups` (src/cluster/groups.*,
`.xapiand/groups`, over the cluster transport; only the root uses it). An rf > 1 shard needs its group's frames on
the cluster transport, so B4 is one host, not a bridge: the gap is that mechanism, not wiring.

Call graph to build (one path, every node, a cluster of one included):
```
 write view (search_views.cc write_document_view, update/delete/restore/commit)
   -> resolve_index_endpoints -> ShardMap::shards(index)  (record; create places shards from _settings)
   -> this node leads the shard's group?  yes: DatabaseHandler as today, on the group (LocalWrites::serve)
                                          no:  route_write(Relayed{verb,path,query,ct,accept,group,inc})
                                               -> RpcWritePeers::forward -> peer serve_forward_write
                                               -> peer LocalWrites::serve = the same view, in process
 read view (retrieve_document_view, get): holder? local (prefix) / leader read (linearizable)
                                          else get over the RPC to replica_order(map, shard)
 search/count view -> cluster::search(map, RpcNodes, indexes, request) -> serve_stats/serve_search at holders
```
Steps and files:
1. One group host (B4 core): `ShardGroups` opens a shard's group on `cluster::Groups` (its journal, loops and
   transport) with the record's voters by `install_of`, `GroupOptions::snapshots` set (B39's lesson: a learner
   past the log base installs); a cluster of one keeps rf 1 on the same host. Files: src/database/shard_group.*,
   src/database/pool.*, src/cluster/groups.*, src/cluster/node.*, src/cluster/server.*, src/manager.*. A
   lifecycle table first (shard group states x events: open, join as learner, install, promote, drop, close).
2. Create places shards from `_settings` (`number_of_shards`, `number_of_replicas`): `record_index` (rf 1, one
   shard, R69) becomes `ShardMap::create(index, shards, rf)`; the pool opens only the groups `installs_of` names
   for this node. Files: src/database/pool.*, src/cluster/shard_map.*.
3. `LocalWrites` over the view: a `Relayed` request run through `dispatch_request` on a synthetic `Request`
   whose response is captured (status, content type, headers, body). Files: src/server/search_views.cc (and the
   Request/response seam it needs, likely src/server/http_*.h: outside the set, a Blocked-on ask).
4. Write views call `route_write` when this node does not lead; the node serves `forward_write` (node.cc
   service). `ShardMap::forget` on redirect/unknown group. Files: src/server/search_views.cc,
   src/database/handler.*, src/cluster/node.*.
5. Reads: `get` served and called (replica_order); `linearizable` at the leader after its quorum probe.
6. Search and count: `RpcNodes` over `stats`/`search`, `LocalShards` over the pool; search_view and count_view
   call `cluster::search`; aggregations merge as the fan-out does. Files: src/cluster/search.*, rpc_methods.*,
   src/server/search_views.cc.
7. The cluster check (harness/cluster/run.sh check) read, search, aggregations, replay green at 3 and 5.
Estimate: step 1 alone is a multi-round mechanism (high risk: durability, installs); 2-6 are about 1,500 lines.

## Dependencies at 2026-11-30

| Contract | State | What it gates here |
|---|---|---|
| `consensus:rpc-lane` | landed; at strata's consensus pin 6e1122cc, which this build uses | everything over the RPC |
| `consensus` node admission, `Seeds` | landed (`node-admission`, `multicast-seeds`); at consensus:6e1122cc | `membership`, multicast (A4) |
| `consensus` join v2, recover gate | landed (consensus:deb12f7b, newer than strata's pin) | joins after the root's recovery (A4); waits on strata's next consensus pin |
| `strata:group`, `strata:group-install` | landed (`group-core`, `group-heal`) | groups on `rf` nodes (A1, A2, A6) |
| `strata:placement-records`, `placement-repair` | landed (`placement`) | the shard map, patterns, drain, replicas |
| `xapiand:command` | landed (`journal-replaces-wal`, Xapiand:9c3ee442a) | what a forwarded write proposes at the leader |
| `prospect:supplied-stats` | landed | `search` (A3, met) |
| master's 7c rows | `master-rows-after-jrw` active | this quest lands after it |

## Blocked on

- (round 82) strata's group close waits on any Sending install flight (`Busy` -> `release_since`), with no token:
  a learner that is dead holds a node's stop up to snapshot_timeout (60 s) per fresh close checkpoint. Options:
  1. strata: a closing group's checkpoint answers `Busy` at once (the close goes on; the log stands, the reopen
     replays it). Recommended: a stop never waits on a peer.
  2. strata: close(mode, token) observing the host's stop token.
  3. cluster: a shorter root snapshot_timeout (a timeout, not a mechanism; rejected).
  Needs a strata change and pin move: the lead's (the quest stays on its consensus pin).

Nothing open. (75) was ruled (a) by the lead and built at Xapiand:5cf8889c2 (msg-16, Doing 76). The entries below
are answered or closed, kept for the record.

- Answered 2026-12-09 (lead, Xapiand:1a116d6f9): option (a). Built at Xapiand:d1777da55 (Doing 74).
- Was: round 73 (contributor 73), the lead's commit row (ruling Xapiand:ba27f14dd): `commit_group` cannot run in the
  catalog's commit hook. The catalog calls the hook inside `chore_scope{s.index->lease()}` (strata
  catalog_transitions.hh: the bound close, shutdown, replace), and commit_group's checkpoint applies and commits on
  the group's chore, which takes that lease (`lease_scope`). strata's docs/mechanisms/group-catalog.md, "The hooks":
  "A commit hook that sync-waits on group.checkpoint() therefore waits on itself, on any lane" (Xapiand's
  journal-durability.md step 6 says the same, D169). The strata API gap: no ordered commit callable under the write
  lease. The group's `commit_at` (journal flush, then the strata commit) is private and exists only on Detent's
  strata quest/detent/strata-close-flush-both-devices (group.hh:1308), not at our pin strata:85c64fba, where no
  checkpoint flushes the journal's device either: until it lands, no journal flush exists to count. Options:
  (a) Xapiand only: with the group open, the hook raises no P_H. It posts the ordered commit (the autocommit ->
      commit_group) and returns. The bound close is refused for this pass (close_ready is false while uncommitted)
      and closes on a later pass once commit_group ran. Shutdown and replace leave the commit to close_payload's
      group close, whose checkpoint covers the commit index. A freed volume stays owed until that checkpoint, so
      test 3087 keeps its property for both kinds. Proof: the hook leaves the index's `manifest().applied_index`
      unchanged, and the next commit_group raises it. The test fails at the bare commit. Cost: an uncommitted group's
      bound close waits one sweep period plus an autocommit.
  (b) strata: a public lease-holder commit (`commit_at(applied, ix.commit)` with the journal's device flushed first,
      safe off the loop) once strata-close-flush lands, with a pin move; the hook calls it for an open group. The
      bound close stays immediate.
  (c) strata catalog: a host flag saying close_payload commits, so a group's close skips the hook and close_ready's
      uncommitted check.
  Recommendation: (a) now: no strata change, and no open group's commit bypasses the group. Take (b) if a
  measurement shows the bound close's delay.

- Answered 2026-12-08 (lead, Xapiand:a5bbdf111): option (a); exactly-once across failover is a hunt row after the
  release (D196). Implemented at Xapiand:3b259b401.
- Was: round 68 (contributor 67), ready_term's 504s: the lead's rule (503 before the leader accepted, 504 only after)
  needs R to know which, and an aborted forward cannot tell it (routed-write.md, "What R knows of an aborted
  forward"). Options:
  (a) Keep 504 for `aborted` (unknown outcome, rpc-lane D4 rule 6) and make the test tell the cases apart by
      value: every non-2xx is 503+Retry-After, a client timeout, or 504 `aborted`, and no 504 applied twice or
      took an id (ids one per 201, unique, increasing). Lands now.
  (b) Make the outcome knowable from the group: each routed write carries an id (R's node, a sequence) kept in its
      entry and in a bounded per-shard table of recent ids and answers; on `aborted` R sends the same id to the
      next replica, whose leader after its ready point answers the stored result if the id applied, else proposes
      (an entry absent from the new leader's log never commits). The 504s become 201s; exactly-once across
      failover. A new mechanism: lifecycle table and design check first; about a round.
  Recommendation: (a) for this landing, (b) as its own quest.


- Answered 2026-12-08 (lead): both tables approved. Path invalidation with three conditions, owed with its code:
  (1) CHANGES=4,096 and PATHS=256 each named by its mechanism in the doc (the keepalive frame's size, the ring's
      memory per root replica, the 500 ms keepalive rate), and whole drops counted as a metric with a reason label
      (floor, over PATHS, new leader, epoch behind); (2) rows: more than PATHS changes between keepalives gives a
      whole drop and every node then reads correct records; a new root leader at e' < e drops everything and no stale
      record is served; (3) the placement-answer race (generation_ moved) gets a row if a test can force it, else
      the journal says why not. Ready point per term approved as written; its test (leadership away and back, ids
      unique and increasing) plus a mutant skipping the rerun as a fails-without.
- Was: design check (2026-12-08, contributor 60): two lifecycle tables before their code, Xapiand:4d4b528ef.
  (1) Path invalidation, docs/design/shard-group-host/schema-record.md "Path invalidation": a ring of 4,096
      namespace changes per root replica, keepalives carry `root_known`, answers name up to 256 paths else `whole`;
      a non-empty list moves `generation_` so an answer in flight is used, not kept.
  (2) The ready point per term, docs/mechanisms/journal-durability.md "The ready point per term": `ready_term_`; a
      write at a replica leading in another term reruns the ready point under the index's turn before any id.
  The R-P2b table and P3 are answered (approved; strata pinned at 85c64fba).

- R-P2b lifecycle table (2026-12-08, contributor 59): docs/design/shard-group-host/schema-record.md, for the
  `design` lens before any code. Written against strata's API on its quest branch (strata:ec3e5584:
  `namespace_record::attributes`, `replace_attributes(view, path, read_version, bytes)`). Two asks:
  (1) the root epoch: every root command moves it and every node drops its whole placement cache (R31), so each
      field-adding write anywhere costs every node one root RPC per index it touches next. Options (a) accept and
      measure, (b) invalidate by path (answers and keepalives carry the paths changed since an epoch, bounded),
      (c) attributes-only changes outside the epoch, refreshed on a version mismatch. Recommendation: (b).
  (2) widen the file set by `src/database/schemas_lru.*` (the schema read and save in a cluster).
  No wiring commit was made: the skill's rule puts code after the table's design check, and the pin waits.

- P3 (2026-12-08, contributor 58): R-P2b's schema needs a place in the root's index record, and strata's
  `namespace_record` has none (rf, settings_version, shards); the root accepts only strata's record kinds. Options:
  (a) strata adds `std::string attributes` (the application's) to `namespace_record`, as directory and node records
      have, carried through create/replace/repair unchanged; a strata task and a pin move here (recommended: one
      field, the existing pattern, formats are open until release);
  (b) the schemas in the directory record's attributes: one record for every index, so every schema change contends
      on it and it grows with the index count (the many-indexes workload): no;
  (c) a Xapiand record kind in the root: refused by strata's command check, so (a) under another name.
  Until then routing covers single-shard indexes; a multi-shard write at a non-voter keeps R-P1's 503.

- P2 (2026-12-08, contributor 58): where a multi-shard index's schema lives in a cluster. Routing (B38 steps 3-4,
  R-P1) needs the document's shard at the receiving node (its key is serialized by the schema's `_id` type) and a
  write that touches only that shard's group; today the schema is metadata saved to and read from every shard
  (Doing, 57b). A contract change (where schemas are stored, what a schema change commits), so the lead's.
  Options:
  (a) The schema in the root's index record, beside `_settings` (recommended). A schema change is a root proposal
      conditioned on the schema version; every node reads it from its root copy; a document write opens and
      proposes on its one shard (the command's schema version, D3, names the root's). One place, any node can route
      with no extra hop, and step 3's "open only the shards it touches" follows. Cost: a write that adds fields pays
      one root commit before its shard's; a new dynamic index pays it per new field set, then none. The root's
      record grows by the schema (bounded by the fields cap).
  (b) A home group (shard 1's) owns the schema: the receiving node reads `_id`'s type from it (cached by version,
      one RPC on a miss), and a field-adding write proposes at the home group, then at its shard. Two groups per
      schema change, a remote read on every cold cache, and the home group's leader is on every new index's path.
  (c) Keep per-shard schemas and have the leader fan a schema change out to every shard's leader: N forwards per new
      field, no atomicity across shards, contradicts "at most one forward".
  With (a) the plan is: schema in the record (shard_map/server records), SchemasLRU reading it in a cluster,
  handler metadata for the schema through it; then the LocalWrites seam (http_* files), forward_write served at the
  node, the write views routing by `route_write`, and the tests the lead named (3-node non-voter write read back
  from every node, the hop cap, a leader move retried once), plus the fails-without.

- P1: resolved by the lead (R-P1 (a), design approved with three rows; Doing, round 56). Was: design check of join-leave.md "Where the coordinator runs", and one
  user-visible decision. With the coordinator, a write at a node that holds no voter of the document's shard can no
  longer found a LOCAL group; until B38 steps 3-4 route writes, it answers 503. Options: (a) refuse with 503 until
  routing lands (recommended: a LOCAL group in a cluster is data no other node knows, lost to search and to every
  replica count); (b) keep the LOCAL fallback for non-voters until routing, placing only the voter shards (keeps
  today's single-node-looking writes, but leaves unplaced data in a cluster); (c) build routing (B38 steps 3-4) in
  the same round (larger: search_views' relayed request seam, outside the set per B38's note). The 3-node test
  the coordinator asked for creates with `PUT /<index>/` and checks markers, so it needs no routing under (a).

- C1 plain rows (round 52, 2026-12-07): the found's waited list put (0.53 ms in plain, the journal's append floor)
  is required by start's list-only read; the marker's sync (0.33 ms) can leave the found only if the `pending`
  record carries the marker (L2 format, D3 change). Options: (a) accept the plain cost, measured above; (b) the
  pending record carries the marker (recommended next, -0.3 ms) plus the overhead fixes (-0.2 ms), leaving ~25% at
  plain x1; (c) a one-barrier append in the journal library (Detent's), or the list in the host's turn log
  (L1 option 4), for parity. Recommendation: (b) now, (c) asked of the owner with these numbers.

- Round 48 (2026-12-07): A15 is not whole, so no evidence was queued and State is not ready for review: D5's RPC
  methods, the founder's record check, the coordinator's and binding's tables, J-T2, T2, T3, T8 remain (Doing 48's
  list). Leave rows wait for strata-leave-rows' pin (seam drop_files). Q7 untouched; if approved, it must exempt
  rebuild_replica_list's offline walk (R94).

- Step 5 round 47 (2026-12-07): (1) D5's calls (found/join/leave/members RPCs, J-T1..J-T3) are the next
  contributor's (Doing 47 says where). (2) Leave rows (`V`, the ack) wait for strata-leave-rows' pin; seam:
  `DatabasePool::drop_files`. (3) Q7's no-walk extension waits for the owner; the check is untouched. (4) Q8: an
  index made before this build has a live marker and no list entry: it is not registered or kept at start until
  the offline `xapiand replicas rebuild` (Q8 (b)) exists; not built. (5) For the lead, outside the set:
  tests/test_index_delete_mutants.sh's `no-recovery` mutant matches `\tfinish_drops();\n\tfinish_index_deletes();`,
  and finish_drops is gone: drop its first line so it matches `\tfinish_index_deletes();` alone.

- Step 5's design (2026-12-07), for the lead's design check: start-store.md Q6 (file set: replica_list.*,
  test_replica_list.cc; rec. yes), Q7 (no-walk also fails on indexes_under: a gate change, owner's yes; rec. yes),
  Q8 (a damaged list: offline `xapiand replicas rebuild` by one walk; rec. (b)); join-leave.md Q9 (shard repair at
  millions of groups: event-driven passes over a records-by-node read; rec. (a)), Q10 (an uncommitted join's replica
  stays until a membership passes its incarnation; rec. (a)).

- Step 4 after round 45 (2026-12-07): nothing buildable is left without a ruling. Q5 is built (round 44) and CI is
  green (round 45). Each remaining step-4 piece waits on something this quest does not own:
  T9 (the scan's wiring) and T4's rf-3 half need the leave rows and Q2's `drop` membership (one strata quest, B56
  Q3; no such quest is open in `campaign status`); T10 and S3/S5 need step 5's start store (R76, Q4); T11's rf-3
  half and S4 need D5 (step 5). Options: (a) the lead opens the strata quest now from reconcile.md's split (leave
  rows `V`, `delete_namespace` writing one per member, `ack_leave`, `retire`, the range read, `drop` answering its
  membership), and this quest starts step 5's design: lifecycle tables for R76's start store (with its cost to
  measure) and D5's join and leave, for a design check before code; (b) hold this quest until the strata pin.
  Recommendation: (a), the start store first, since it also unblocks step 4's S3, S5 and T10. Default if no answer:
  the next contributor writes the start store's lifecycle table and stops for the design check.

- Q2 (strata, its own quest, B56 Q3): `drop` answering its membership, and the pending-leave rows (tag `V`, node,
  group; the delete writing one per member of the drop's membership; ack; retire; a range read by node). The group's
  drop entry (D7's order), the scan's wiring and S2/S6's ack wait for its pin. S3/S5 at start wait for step 5's
  start store (B56 Q4). Not this quest's to build.
- B51's pin move (round 41) needs a strata change: completion 9ca83cc (consensus 6118511's and journal dbd0dc4's
  pin) makes `journal::IO::flush_device` pure virtual, and strata (a16bd14 pinned, f833f5ef main) has three IO
  wrappers without it: core/counted_io.hh `counted_io` and group/install.hh `prefixed_io` (one class, two uses).
  Xapiand's TUs that include them fail to compile. Options: (a) a strata quest: forward `flush_device` in both
  wrappers and pin completion 9ca83cc, journal dbd0dc4, consensus 6118511, faultlab 0d1d33d; Xapiand then pins that
  strata with the rest; recommended, two lines plus pins. (b) Hold B51 until strata's next pin move carries it.
  Nothing in the set works around it. Meanwhile, in the set: consensus's bulk loops (Doing 41, item 2); ruling asked:
  the bulk loop's owner. Recommendation: Groups (D1: the manager owns the loops the transport runs on; a Node
  replaced by the first token keeps them), one bulk loop, its thread `JB`.
- B50, the single-write loss (round 40, cause found, fix is a library's): Groups' AsioCompletionDriver over
  completion's BsdCompletionQueue. On Darwin a write is aio_write with SIGEV_NONE and is reaped only by the
  driver's 1 ms poll timer (bsd_completion.h:119-123, asio_completion.h:310-312). Job 261202-015250-1ca49e:
  p50/p99 ms, A (e78d6c834) 0.83-0.99 / 1.13-2.26, B (head) 1.07-1.35 / 2.62-4.58, B on InlineCompletion
  0.96-1.06 / 1.18-1.71; consensus timing and quiesce change nothing. Options: (a) completion: wake the loop when
  a Darwin aio write ends (the fallback worker for writes too, as for syncs, which wakes by EVFILT_USER; or
  aio_suspend on the worker), recommended, for Detent's completion owner; (b) InlineCompletion on Groups' loops,
  which recovers it but runs fsync on the transport's thread (against D1); (c) accept ~0.25 ms p50 and ~2x p99 on
  macOS only. Linux and FreeBSD are not measured.
- consensus:4cd5f91 landing (B45). Then: the pin move, the root's flight back to the default, root_grow_reopened
  x50 and the suite.
- Ruling asked: keep or drop Xapiand:a8299fc43 (a member opens its journal host before it hosts). It is not a
  consensus workaround: it takes the host's first open (turn-log preallocation, 1.4-2.5 s on a loaded disk, measured
  by prints in join) off every learner's path, root and shard groups alike, and holds after 4cd5f91. Measured under a
  disk-write loop: learner named-to-open 0.58-0.87 s before, 0.10-0.19 s after. Recommendation: keep (its evidence is
  queued); drop is `git revert a8299fc43` with the root_grow and process-test lines it changed.
- B42, consensus's part (Detent, consensus-snapshot-first-flight, msg-587): each root learner still loses its first
  install flight (3 s with the workaround). Evidence (.scratch/xapiand/b42-trace/t2/run1.log, node 2): its replica
  opens at 5407 ms, Groups hands Begin 1 to Driver::transfer at 5517 ms (taken 1; unhosted 0, gated 0, Driver dropped
  0), the learner sends no frame back, Begin 2 arrives at 8509 ms and the learner answers at 9381 ms, installed at
  11987 ms. Not blocking the fix; the 3 s flight goes when that quest lands (B40).
- B36 done (Xapiand:6ee685d81). Outside the set, still naming the walk: docs/status/behavior-changes-audit.md:138
  (row 35: `--search-walk-queue`, `--search-walk-wait`) and docs/status/phase7c-wide-sr8.md:25 (`WalkGate` "is
  untouched"), both status records of past rounds; docs/design/cluster-release.md:591 lists `src/walk_gate.h` in
  quest 14's files. Ask: who edits them (recommendation: the lead marks the two status rows "removed by B35" and drops
  walk_gate.h from the design's list).
- B35's end-to-end proof needs B4's wiring (contract question for the lead). With the harness forming one cluster
  (Xapiand:21ff6e13b), the cluster check's read, search and aggregations items fail because a PUT on node 1 writes
  node 1's local index only: the HTTP write path does not resolve the shard through the map nor route the write
  (Next 5, B4's wiring); replay's reads on nodes 2 and 3 fail the same way. B35 (a), (b), (d) do not include it.
  Options: (1) widen this round to B4's wiring (handler.* and shard_group.* are in the set: the write path places
  shards at the root, opens rf groups by `install_of` and calls `route_write`; reads on a non-holder route to a
  holder), a multi-round build; (2) B35 is done when membership, failover and history are green and read, search,
  aggregations, replay stay red, named by `--expect-fail`, until B4 lands. Recommendation: (2) for B35, then (1) as
  the next round. Failover is mine either way: the root does not grow to three voters (Doing (35)).
- B37 (TLS-off build, record per B35 (c)): with TLS off there is no root: an index's create records nothing, and
  any pattern (`_all`, `test*`) answers 400 ("Index patterns read the root's records ..., which a build without TLS
  has none of"). Plain names, writes and deletes work. Nothing changed in CMakeLists.txt.

- B35 (lead; msg on no-walk 261201-170101-0adfc2, B1(a)): the root's expansion cannot replace the walk yet, so
  nothing is built (no second path). Read at Xapiand:f819295e2:
  1. The root knows only indexes created through `ShardMap::create` (placement `create`, src/cluster/shard_map.cc:309).
     The HTTP path creates an index with `create_index_directory` in `src/database/pool.cc:694` (the pool's open
     with `op.create`) and never asks the root; deletes never tell it either. So `ShardMapView::indexes(prefix)` on
     a running node answers none of its HTTP-created indexes: every pattern (`_all`, `test*`, `twitter/*`) would
     match nothing, single node and cluster alike. This is B4's wiring (the write path through the map), with
     `src/database/pool.*` and `handler.*` outside the file set.
  2. The cluster side builds only with `XAPIAND_TLS` (CMakeLists.txt:1214, `option(TLS ... ON)`): a TLS-off build has
     no root at all.
  3. A data directory from before the root records exists (indexes on disk, no records): nothing registers them.
  Shape I'd propose (one path): (a) the pool's create and delete of an index go through the root (`ShardMap::create`,
  and a `drop` op), on every node, a cluster of one included, which is B4 and widens the set to
  `src/database/pool.*` (and `handler.*` for the delete); (b) `expand_paths` asks `indexes(literal prefix of each
  glob)` and filters with `index_pattern`'s matcher (`fnmatch` rules, nested paths kept), then WalkGate,
  `--search-walk-queue/-wait`, `index_pattern::expand(Endpoint::cwd)`, the `names()` index and their tests go;
  (c) TLS becomes required (the cluster is the node), or the lead rules TLS-off builds out; (d) a one-time
  registration at startup of indexes on disk with no record (an upgrade step, which `upgrade.md` names), not a
  per-search walk. Parity test as asked: the root's answer against master's walk over a fixture tree (twitter,
  twitter/user, nested deeper, `-` exclusions, `_all`), mutant `root-drops-nested`. Options: (i) widen the set and
  build (a)-(d) here, after master-rows-after-jrw; (ii) leave no-walk red until B4 lands, as R11 had it.
  Recommendation (i), with (c) ruled first: it is one mechanism for patterns and creation, and A1/A2 need (a) anyway.

- B32 closed (lead B32, B34; Doing (32)): taken port 69 at Xapiand:96a61ce85; client_leaves attributed to http
  33c3f7f and moved to a reset at Xapiand:f819295e2. Was: CI at Xapiand:8f6b55e11 (job 143018530531) fails
  test_node: (1) `test_a_node_on_a_taken_port_ends_the_process` checks exit 70 (EX_SOFTWARE); B31 (Xapiand:123c0288a,
  msg-9) exits EX_UNAVAILABLE (69) naming the port. Options: (a) the test expects 69, the code as ruled;
  (b) B31 exits 70. Recommendation (a): 69 is sysexits' "service unavailable", what a taken port is. (2)
  `test_a_search_whose_client_leaves_frees_its_reactor_and_is_counted` and `..._in_its_first_schema_load_is_cancelled`
  (test_node.cc:3249 requests_inflight, :3252 cancelled metric): green at c586b7d, red at 8f6b55e; the http pin
  ec273dd (msg-8) is the likely cause (half-close handling), not attributed by a job.
- B30 closed (lead, 2026-12-01: file set restored). Was: Xapiand:5e8f7a291 `campaign set cluster files=src/server/search_views.cc` replaced
  the file set instead of adding to it: `campaign get cluster files` lists only that file, and the brief now calls
  every quest file outside it (src/cluster/**, tests/cluster/**, CMakeLists.txt, the notes, src/manager.*, ...). I
  worked as if it were added (B8 also touches src/cluster/**, tests/cluster/**, src/manager.*, the notes). Options:
  (a) the lead restores the 30 globs plus src/server/search_views.cc; (b) leave it. Recommendation (a).
- B8 status 2026-12-01 (26): (1) built, Xapiand:d9447088e, jobs in State. (2) the cluster check's harness options
  stay for after B4, as planned. B11 and B13 unchanged: nothing in this file set.

- B29 (lead, for Detent: consensus; attributed 2026-12-01 (24)): a same-id copy's link silences the live
  original. consensus links.h (deb12f7, unchanged at 901b677): the acceptor's tie-break `wins()` (links.h:441-447)
  refuses any hello of a lane whose slot holds an undrained link (`find`, :442), applied at :321 after `check_boot`
  passed. It assumes the held link is the same process (a crossed or repeated dial); the hellos carry boots (M7),
  and a held link of another boot is a second process. hello.md's contract checks a boot once per connection, so a
  link admitted under one answer (a member admits an unadmitted boot) outlives the answer (that member becomes the
  root leader, whose answer for that boot is `duplicate`). Mechanism, Doing (24): the copy links a member; the member
  is elected; the original's dials pass the new leader's check and are refused by the tie-break every 200 ms; its 2 s
  window closes unheard; the copy is admitted and the live original exits `duplicate`. Reproduction:
  `cluster_process` `leader_changes` (Xapiand:1a8ef6900, unregistered; about 1 round in 20, a probe trace in Doing
  (24)); a deterministic consensus test: Links A whose `check_boot` admits every boot; C (node 6's certificate, boot
  c) dials A and links; A's check then refuses c; B (node 6's certificate, boot b) dials A: refused, reason 0, for as
  long as C's link lives; expected: B links and C's link ends. Options: (a) consensus: on a held link (or offered
  dial) whose remote boot differs from the newcomer's, `adopt` runs `check_boot` on the held hello again and
  replaces the held link when it now refuses (the abort carries that reason when the held end can hear it); equal
  boots keep today's tie-break. (b) consensus adds `HostTransport::recheck_boots()` and our membership calls it
  at election: a second API and a second trigger to keep right. (c) ours alone: members refuse unadmitted boots of
  a node with an admitted one, so copies link only to the leader: unadmitted restarts lose the members' way to the
  leader (a scan of every member at scale), and it changes M7's contract. Recommendation (a). Its second symptom
  (a copy learns nothing from members holding the original's link) stays a slow exit, not a safety bug; (a) with
  both hellos given to `check_boot` would let a member answer it, Detent's call. A11's 20-change criterion stays red
  until then; `leader_changes` stays unregistered; the 3 s bound is unchanged.
- B28 status 2026-12-01 (23): `consensus-timeoutnow-reservation` still active (campaign brief), so the pin move
  (msg-5) was not started this session.
- B28 (lead, for Detent: consensus): a leader leaving a root of {itself as the only voter, learners} (a founder's
  `node leave` asked while the root still grows to three) wedges the root for good. strata's plan promotes a
  learner beside the leaving leader (no other voter to take leadership first, so D4's handoff); the leader commits
  its removal and sends TimeoutNow; the target, now the only voter, campaigns, wins at once and is Fenced:
  "persistence lacks preowned reservation". consensus admission.h's plan for a received TimeoutNow reserves the
  ballot (`hard`) alone; a quorum-1 target also appends the no-op and the commit continuation (Tick and
  PreVoteResponse reserve hard, noop, hard). Unchanged at consensus:901b677. Reproduction:
  `cluster_server_root_leave_early` (Xapiand:d40b9e77e; fails 2 of 2 locally, trace in Doing (22)). Options:
  (a) consensus plans hard, noop, hard for a TimeoutNow (a one-line plan change plus a lone-voter transfer test
  there), Xapiand takes it with B4's pin move; (b) Xapiand avoids the shape: the root's repair turns a change whose
  `leaving` is this lone-voter leader into a plain promotion, so the next pass transfers leadership first (a special
  case over a consensus bug). Recommendation (a); `root_leave_early` stays red until then.
- B27 (lead, async_check rows; `harness/async_allowlist.tsv` is outside this file set): `--strict` at
  the ca.key commit (Doing (22)): 6 unclassified (groups.cc open_mutex_), 2 rows over count (identity.cc 31,
  identity.h 13; amended from 29 and 12 for erase_ca_key).
  Rows as TSV (path, rule, pattern, class, count, reason): a new row, and rows 84, 86, 95, 96 replaced:
  src/cluster/groups.cc	mutex	hold\(open_mutex_\)	allow	6	Groups' host open (loop_of, chore), bind, start, stop and opened() serialize on it, from the start thread, the Node's writer thread (a root replica's join) and the stop thread, never a loop; the host's open runs under it (cluster R59, A10)
  src/cluster/groups.cc	wait	thread\.join|std::promise	allow	2	Groups' chore thread is joined at its teardown, and on_loop waits for one step on a loop, from Node::start, Node::stop and the host's first open on the start or writer thread, never a loop (cluster R59, A10)
  src/cluster/groups.cc	file	.	allow	2	Groups::open makes the journal directory and opens its host at the first hosted group: RootRecords' open on the start thread or its join on the Node's writer thread, never a loop (cluster R59, A10)
  src/cluster/identity.cc	file	.	allow	31	(existing reason) plus: load_peers in Node::start on the start thread, save_peers and erase_ca_key (remove, directory sync) on the Node's writer thread (cluster A10)
  src/cluster/identity.h	file	.	allow	13	paths of the state directory only (cluster M4, A10)
  Unrelated shrunk rows seen (pool.cc, schemas_lru.cc, shard_group.cc, index_delete.cc) are master's.

- B26 (lead, async_check rows; `harness/async_allowlist.tsv` is outside this file set): `--strict` at
  Xapiand:1ac13441a: unclassified 0, 4 rows over count, all A10 step (b)'s. Rows as TSV (path, rule, pattern,
  class, count, reason), replacing rows 75-78:
  src/cluster/membership_root.cc	wait	thread\.join|std::promise	allow	3	blocking() waits on the root group's work on its loop, replica() (tests) and close() for one step on the home loop, from Node::start, Node::stop and the node's writer thread, never a loop (cluster R23, A10)
  src/cluster/membership_root.cc	file	.	allow	9	a replica's directory, incarnation file and records' index are made, read and removed by open() on the start thread and by join() and drop() on the node's writer thread, never a loop (cluster R23, A10)
  src/cluster/membership_root.cc	sleep	.	allow	4	open() waits for a lone voter's election (at most 2 s), close() for a join or drop under way and for in-flight calls, drop() for in-flight calls, on the start, stop or writer thread (cluster R23, A10)
  src/cluster/membership_root.h	file	.	allow	2	RootRecords takes the directory a replica lives in, a path, used off the loops (cluster R23, A10)
  Not a row: Groups::erase calls journal's Host::delete_group on the group's loop, as its API requires (synchronous,
  right after the close); async_check does not flag it.
- B25 ruled (lead, 2026-12-01): the rows as worded (option a), on master at Xapiand:923dc7038, merged; the fetch
  reader's read on a loop is a hunt row for B4.
- B24 ruled (lead, 2026-12-01, msg-4): the root-replica table passes; build it. (1) voters 1/3/5 by strata's
  repair; (2) one `cluster::Groups` for every transport group, B4's shards to use it unchanged; (3) `peers` saved
  and dialed at start; (4) a `cold` request with the saved admission number; (5) `ca.key` deleted once the
  cluster record holds the CA; (6) root timing heartbeat 50 ms, election 250-500 ms, the doc stating heartbeats
  do not cost per index (one root group per cluster). Proofs as the table: one test and one mutant per claim.
- B22 closed: the rows are on master (Xapiand:4334a317c), merged; async_check clean at the merge.
- B20-B23 ruled (lead, 2026-12-01): A12 lands in parts; the concurrent-leave test built (Doing (17)).
- B22 (lead, async_check rows; `harness/async_allowlist.tsv` is outside this file set): `--strict` at
  Xapiand:4d57be9fa: 1 unclassified, 3 rows over count, all A12's. Rows as TSV (path, rule, pattern, class, count, reason):
  src/cluster/control.cc	sleep	.	allow	1	ControlSocket::stop waits at most 1 s, polling each 1 ms, for answers handed in before the stop to be written (a node leave answered as its node retires), on the server's main thread, never a loop (cluster A12)
  src/cluster/identity.cc	file	.	allow	26	(existing reason) plus: save_retired on the Node's writer thread, is_retired in resolve_identity on the start thread, erase_retired on the server's main thread after the manager joined (cluster A12)
  src/cluster/identity.h	file	.	allow	10	(unchanged reason)
  src/cluster/server.cc	file	.	allow	5	(existing reason) plus erase_retired's forward, called by the manager's main thread once the server stopped (cluster A12)
- B20 (lead): A12's "drains, hands off leaderships": the moves need the repair binding over running groups
  (B4; strata's repair steps run on each group). Built now: the drain is the root's record, retirement waits for
  `drained` (load 0), proven at the records (departure_retire moves the member as repair would). Today a node
  holding no group leaves end to end (process leave); one holding groups stays `leaving` and its `node leave`
  answers after 10 s naming the groups left. Options: (a) the moves land with B4's wiring, A12's clause proven
  then; (b) a record-only move now (no data moves while no group runs; wrong once groups exist). Recommendation (a).
- B21 (lead): "and any root replica": until A10 places root replicas the root's node (the founder) holds the
  root's only replica, so its leave and removal are refused `root` (tested). The handoff, with the CA key, is
  built with A10's root replicas, as B15 placed A11's root-replica clauses. Information unless you rule otherwise.
- B23 (lead, information): not built: `node leave --cancel`; a running force-removed node, or a removed node's
  copy, learning `retired` (its handshakes fail its pin, so it waits unadmitted; M7's join exchange by key now
  answers `retired`, but no node asks it yet). A12 asks only that removal revokes the pin, which the process
  test shows (the restarted directory is never admitted).

- B19 (lead, information): the B18 control `full-teardown` cannot fail: a refusal before serving tears down in
  ~10 ms here, so the 3 s check cannot tell it from the fast exit. The control used is `tick-paced`, which fails
  by ~10 ms (3.01 s against 3.0); a margin that thin is noted. No action needed unless you want a larger margin
  (the only lever left would be a shorter retry, which B18 keeps at 2.5 s).
- B17 ruled (lead): rows (1), (2), (4), (5) go to master; (3) refused and fixed (Doing (14)). Final rows in
  Doing (15) once the code settles.
- B18 ruled (lead): the 3 s bounds the process exit; fixed (Doing (14)).
- B17 (was, for the record) (lead, async_check rows, `harness/async_allowlist.tsv` is outside this file set): `--strict` at
  Xapiand:914091190 reports 3 unclassified and 3 rows over count, all A11's: (1) `src/cluster/server.cc:196`
  `std::lock_guard hold(admission_mutex)` in `on_admission`, on the cluster home loop once per boot (an
  outcome stored under a mutex the start thread waits on); (2) `server.cc:214` `std::unique_lock` and
  `server.cc:218` `admission_changed.wait_for(100 ms)` in `admitted()`, on the server's start thread before it
  serves, never a loop; (3) `src/cluster/identity.cc` 12 -> 16 (`load_admission` in Node::start on the start
  thread; `save_admission` on the home loop at each offer, once per start and per hourly refresh: a 20-byte file
  replaced by rename and synced, which M7 orders before the offer is presented); (4) `identity.h` 5 -> 7
  (their declarations); (5) `src/cluster/node.h` 1 -> 2 (`NodeOptions::state`, a path only). Recommendation:
  rows as worded; (3)'s fsync on the home loop is the design's (save before present) and rare.
- B18 (lead, A11's 3 s): the refusal is decided 2.5 s after the copy's first refused hello (B14's retry,
  outlasting the 2 s window; `cluster_membership_retry`), and the first hello now goes as soon as a seed
  answers, so the decision lands ~2.55 s after start. The process then tears down (~0.45 s here), so the exit
  measured 3.02 s after its `admitting` line locally. Options: (a) the 3 s bounds the refusal (decision),
  as the model's step does; (b) trim the teardown on a refusal before serving (exit at once, nothing opened);
  (c) a shorter retry (2.2 s, 0.2 s over the window). Recommendation (a), and (b) as a follow-up if the owner
  wants the process gone within 3 s.
- B14 closed (lead, 2026-11-30): passed with C1 (built in the WIP); B15 ruled: single-root clauses now, root-replica
  ones pending after A10; B13 ruled: a strata quest re-founds, A9's carry waits on it.
- B16 (lead, information): consensus's `JoinService` reads `steady_clock::now()` itself, so A14's rate check
  cannot inject the clock; it orders arrivals and owes delays from the burst's measured length, retrying a burst
  too slow to owe one (5 tries). A `JoinOptions::clock` in consensus would make it exact. No action needed for A14.
- B12 closed: the lead added the rows on master (Xapiand:260d86b20), merged here.
- B13 (lead): A9's last clause, "a never-peered solo node joins carrying its indexes (M3)", is not built: it needs
  strata to re-found a group from its checkpoint as a lone voter of the new cluster (M3, "strata must add this").
  Today a founder given another cluster's token is refused `cluster`, naming both ids. Options: (a) a strata quest
  for the re-founding, then M3 here; (b) drop carrying for the first release (join only when empty).
  Recommendation (a), as a separate quest after this one lands.
- Note closed: A7-A14 are criteria now (Xapiand:197d82b0b); M4's rows re-filed under A7, A8, A9.
- B11 (lead): B9's `called_from_lib:libcrypto.so` drops TSan's happens-before through every TLS link
  (OpenSSL's socket BIO calls `read()` from libcrypto; consensus `Connection` uses `SSL_set_rfd`). Tests now
  order teardown by joins, but any test that orders by a reply across nodes can report falsely again.
  Options: (a) consensus reads through its own BIO calling `recv` from instrumented code, the mirror of
  `socket_writes` (one shape both ways; the edge returns under B9; consensus repo, outside this file set);
  (b) keep it, tests order by joins (done at Xapiand:890be96e3); (c) a narrower suppression: not expressible
  (`race:` matches any frame; the control's stack passes through libcrypto, the forged frames are unnamed).
  Recommendation (a), with (b) meanwhile.
- B9 closed (owner, 2026-11-30): built at Xapiand:967a4d25f as ruled; proof jobs in State.
- B10 (lead, information): a true root move is not testable until M4 places root replicas (R24, R34); this
  round's "after the root moves" is the root leader's restart.
- B7 closed: the rows landed on master (Xapiand:71f521028), merged here; the 15th hit fixed at its cause.
- Was B7 (lead): CI's `async_check --strict` red on 14 unclassified hits in `src/cluster/membership_root.*`, `node.*`
  (Node's start and stop on the server's main thread: the root group's loop join, `blocking()`'s promise,
  directory creation, the election and drain polls). Rows checked locally (`--allowlist` on a copy: unclassified 0):
  ```
  src/cluster/membership_root.cc	wait	thread\.join|std::promise	allow	2	the root group's own loop thread is joined, and blocking() waits on its work, from Node::start and Node::stop on the server's main thread, never on a cluster or HTTP loop (cluster R23)
  src/cluster/membership_root.cc	file	.	allow	4	the root group's directories are made and opened by RootRecords' constructor, from Node::start on the server's main thread before any loop runs (cluster R23)
  src/cluster/membership_root.cc	sleep	.	allow	3	open() waits for the lone voter's election (at most 2 s) and close() and ~Group for the group's last turns, from Node::start and Node::stop on the server's main thread (cluster R23)
  src/cluster/membership_root.h	file	.	allow	1	RootRecords takes the root group's directory, opened in its constructor on the server's main thread (cluster R23)
  src/cluster/node.cc	sleep	.	allow	2	Node::stop polls the seeds' and the transport's drain from the server's main thread, never a loop's (cluster R23)
  src/cluster/node.cc	wait	thread\.join	allow	1	Node::stop joins the cluster's loop threads from the server's main thread, after they stopped (cluster R23)
  src/cluster/node.h	file	.	allow	1	NodeOptions names the root group's directory, a path only (cluster R23)
  ```
  Options: (a) the lead adds the rows to `harness/async_allowlist.tsv`; (b) widen the file set to it.
  Recommendation (a), as for B5.
- B8 (lead): the cluster check's membership item. (1) `GET /` must list the directory (`nodes`: name, leader),
  from `node_obj` in `src/server/search_views.cc`, which is the `api` task's / outside this file set; the
  directory's members carry node, cluster port and pin, and names come from the root's records. (2) The check's
  command starts nodes with no cluster options; `harness/cluster/run.sh check` needs a CA and per-node
  certificates and `--node-args`/`--join-args` with the cluster options (in this file set; I can do it with (1)).
  Options: (a) widen the file set to `src/server/search_views.cc` for `node_obj`'s `nodes` only; (b) leave it to
  the `api` task. Recommendation (a) after B4, so read and membership go green together.
- B6 closed (msg-3): built at Xapiand:349229200. Was: B6 (lead): the server's startup and shutdown running `cluster::Node` need `src/manager.*` and `src/opts.*`,
  outside the file set. The hook: at startup, with a cluster port configured, build `NodeOptions` (node id and
  cluster from the certificate, `--seed`, multicast on by default per Q7 (b), root directory
  `<data>/.xapiand/root` on the founder) and `start()`; at shutdown `stop()` before the HTTP side drains. Its
  certificate comes from M4's token join, so without M4 the cluster check cannot pass either way. Options:
  (a) widen the file set to `src/manager.*` and `src/opts.*` now, wiring behind a cluster-port option with
  certificate paths until M4; (b) wire it together with M4's token join. Recommendation (b): one wiring, no
  interim certificate flags to remove later.
- B4 (lead): A2's wiring. The router is built and tested (`src/cluster/write_route.*`); calling it
  from the HTTP write path needs `src/database/handler.*` (or `src/server/*_views.cc`) to resolve a
  write's shard to a group and call `route_write`, and `ShardEndpoint::write_document`'s propose to
  answer `not_leader`/`unavailable` as `LocalWrites`. The lead said not to touch `handler.*`,
  `pool.*` or `shard_group.*` unless a criterion needs it: A1 and A2 need it. Options:
  (a) widen the file set to `src/database/handler.*`, `src/database/shard_group.*` and
      `src/server/document_views.cc` (or wherever the write route sits) once master-rows-after-jrw lands;
  (b) a seam master owns: one hook in `handler.cc` that a cluster build fills, the rest in `src/cluster`.
  Recommendation: (b), a hook of a few lines plus (a) for `shard_group.*`'s leader answer, after
  master-rows-after-jrw lands, so the two never edit the same file at once.
- B5 closed (msg-2): the row landed on master (Xapiand:98b62425b), merged here. Was: CI's `async_check --strict` needs a row for `LeaderHints`' mutex, in
  `harness/async_allowlist.tsv` (not in the file set). Proposed row (tab separated):
  `src/cluster/write_route.cc	mutex	hold\(mutex_\)	allow	4	LeaderHints: O(log n) map sections
  over at most capacity hints (find, insert and trim, erase, size), no I/O or await under the lock,
  taken by route_write on the loops (R14)`. Options: (a) the lead adds the row; (b) widen the file set
  to that file for the one row. Recommendation (a).
- B3 closed (msg-1, PLAN D149). B1 and B2 closed: B1 answered (CMake in the file set); B2 landed as consensus `node-admission`.

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | round 77 chain at Xapiand:c8cf81d6b (code c18aa7f1b, the probe), pending, build 261209-064223-78f47a: gates cluster 261209-064241-5dc399 (3 and 5 nodes), no-walk 261209-064241-49cd10; parity views/delete/blob/parts/placement 261209-064226-a2d8c8. Round 76 at Xapiand:5245b707c (superseded by the fix; results in Doing 77): gates cluster 261209-051759-34cb61 (3 and 5 nodes), no-walk 261209-051800-001e78; parity views/delete/blob/parts/placement 261209-051724-8816e8. Earlier: task parity-views (merged at Xapiand:7b3ccdd1b; its mutants' code unchanged by the merge, Doing 76): suite 261209-043229-9238d0 passed at Xapiand:b06e58892; fails-without failed as required: F1 261209-043230-aaef19, F2 261209-043231-994a3b, F2f 261209-043232-618dff, F2l 261209-043234-28de18, F2r 261209-043235-ece945, F3 261209-043236-4f86af, F5 261209-043237-302dc1, F6 261209-043239-dc10a6, FS 261209-043243-3a1130, FL 261209-043245-d8e9f5; round 4 at Xapiand:58e6481fc: 261209-034905-e7d50e, 261209-034906-17f976, 261209-034907-5d8f08, 261209-034911-aa78b0, 261209-034912-c982ab, 261209-034914-b366ca, 261209-034919-73b961, 261209-034920-1c39cc. round 74 at Xapiand:33a804a4b (code 318501f2d): cluster 261209-003306-34aef5 GREEN, no-walk 261209-003306-0d1f85 passed. Round 73 at Xapiand:4b5545ed5: cluster 261209-001221-b7adb7 GREEN at 3 and 5 nodes, no-walk 261209-001221-ce570e passed |
| A2 | round 77 chain at Xapiand:c8cf81d6b (code c18aa7f1b, the probe), pending, build 261209-064223-78f47a: routing 261209-064223-745f02, multishard 261209-064224-bc69c2, schema rows 261209-064224-f39059, crash loop routing x20 two at once 261209-064225-031728. Round 76 at Xapiand:5245b707c (superseded by the fix; results in Doing 77): routing 261209-051712-443d9a, multishard 261209-051714-e1eb29, schema rows 261209-051717-88e3a4, crash loop routing x20 two at once 261209-051719-be6ddb. Earlier: task parity-views (merged at Xapiand:7b3ccdd1b; its mutants' code unchanged by the merge, Doing 76): suite 261209-043229-9238d0 passed at Xapiand:b06e58892; fails-without route bounds RB 261209-043241-0d097f (and 261209-034916-064bcb at Xapiand:58e6481fc). round 74 at Xapiand:0ff497303 (code 318501f2d), all passed: routing 261209-004122-b878f6, multishard 261209-004123-cdb740, schema rows 261209-004124-c1ff28, crash loop routing x20 two at once 261209-004125-df8316 (the 003252..003257 ids exited 127, the lead's resubmission replaces them). fails-without, fresh (msg-745): routing test at Xapiand:63d312868 against xapiand at Xapiand:296f1e092: 261208-105836-2aacb9 failed as it must (20 FAIL lines). At Xapiand:2a86e7c2e: the map from any node (placement RPC, cache, create from a non-root node, a replace at the root, join, leave, root restart): 261130-173625-724534; control 261130-173630-575134 (placement-keeps-cache). At Xapiand:b9cdd672c: shard map (placement, rf, join, leave, restart, installs): 261130-154814-db18d2; controls 261130-154832-be0776 (map-keeps-witness), 261130-154834-58aa7c (paths-raw-slash), 261130-154836-6b2dd8 (leaving-noop). Earlier, at Xapiand:d0a3ab212: routing core only (statuses, hop counts over three TLS hosts, a fake group): 261130-094104-6d4fd5; control 261130-094109-029984 (mutant/xapiand/cluster-route-redirects). Not met: the HTTP write path does not call the router (B4) |
| A3 | round 77 chain at Xapiand:c8cf81d6b (code c18aa7f1b, the probe), pending, build 261209-064223-78f47a: cluster_search_* + fanout 261209-064225-6b3349, parity 261209-064226-a2d8c8; no-walk 261209-064241-49cd10; restarted + paused 261209-064237-f92cf6 (the probe, Doing 77); fails-without probe-unheard 261209-064239-3f9802. Round 76 at Xapiand:5245b707c (superseded by the fix; results in Doing 77): cluster_search_* + fanout 261209-051722-7f6199, parity 261209-051724-8816e8; no-walk 261209-051800-001e78. Earlier: task parity-views (merged at Xapiand:7b3ccdd1b; its mutants' code unchanged by the merge, Doing 76): suite 261209-043229-9238d0 passed at Xapiand:b06e58892; fails-without S8 261209-043240-72f33a (and 261209-034915-ab2a63 at Xapiand:58e6481fc). round 74 at Xapiand:0ff497303 (code 318501f2d): cluster_search_* + fanout 261209-004120-92a803 passed; fails-without at the drop-shard mutant Xapiand:d40ea3a5a 261209-001215-5780d6 failed as required (35 of 40 counted); no-walk 261209-003306-0d1f85 |
| A4 | round 77 chain at Xapiand:c8cf81d6b (code c18aa7f1b, the probe), pending, build 261209-064223-78f47a: every cluster test but multicast 261209-064227-d8d4c7; cluster gate 261209-064241-5dc399. Round 76 at Xapiand:5245b707c (superseded by the fix; results in Doing 77): every cluster test but multicast 261209-051729-216621; cluster gate 261209-051759-34cb61. Earlier: at Xapiand:e59cd52b2: every cluster test 261130-213538-8e3be1 (passed). At Xapiand:caeb4c610 (M4, re-filed under A7-A9 below): every cluster test 261130-210529-322ad5 (passed); controls 261130-210531-ea0a38 (socket-any-uid: socket), 261130-210533-485237 (socket-mode: socket), 261130-210535-204631 (member-any-token: resolve), 261130-210537-f03b0a (key-founds: resolve), 261130-210539-a40385 (refusal-unnamed: process three), 261130-210541-cd3afe (founder-open: process single), 261130-210543-5f1662 (log-secret: process three), 261130-210545-d0e117 (ttl-any: process tokens), 261130-210547-e2c138 (revoke-unknown-ok: process tokens). A8's multicast clause runs only on Linux CI (`cluster_process_multicast_two`). Not met: M3's carry (B13). At Xapiand:057f3a7c8 (token join core, proven; 3223fdef4 same code): 261130-200841-487cec passed, 261130-200843-53afac passed; controls failed as required: c57834, ee8a69, 922c39, d7bd34, 3520f8, 7f9f82, 155aa2, 434895, c56dd9. Earlier, at Xapiand:057f3a7c8 (M4 token join, its fixes, revoked): 261130-200841-487cec; controls 261130-200849-c57834 (no-state-dir), 261130-200852-ee8a69 (empty-http), 261130-200854-922c39 (any-secret), 261130-200856-d7bd34 (ignores-expiry), 261130-200858-3520f8 (ignores-uses), 261130-200901-7f9f82 (ignores-revoked), 261130-200903-155aa2 (retry-spends), 261130-200905-434895 (retry-any-key), 261130-200908-c56dd9 (malformed-unnamed). Superseded (ran before the fixes): at Xapiand:2a5129366: 261130-192536-1486dd failed (causes in Doing (9)); controls 261130-192559-661c46 (join-any-secret), 261130-192602-f3f390 (join-ignores-expiry), 261130-192604-9887d9 (join-ignores-uses), 261130-192607-ed5334 (join-retry-spends). At Xapiand:890be96e3 (teardown order): TSan rpc pair, placement, forged 261130-183021-cb5278; fails without at Xapiand:e2cd89177 261130-183002-2f2cc8 and CI run 46554746318. At Xapiand:2a86e7c2e: B9's TSan forged 20 of 20 261130-173616-c050a3; control 261130-173621-4555eb (tsan-own-race); node, server tests 261130-173625-724534. At Xapiand:b9cdd672c (server reads the loaded leaf): 261130-154817-e85d06. At Xapiand:349229200: 261130-143046-edef63 passed; controls killed (exit 8). Earlier, at Xapiand:349229200: node, server (standing now holds the root leader stopped 3 s), process (single, three) and rpc_methods: 261130-143046-edef63; controls 261130-140228-d3e099 (standing-any-answer-2), 261130-140232-9f175d (standing-no-rotate), 261130-143050-cf9e59 (server-no-start). Not met: the `cluster` check (B4, B8). Earlier, at Xapiand:baf25b9d3: multicast (three nodes, no seed), forged (another cluster's announcement and another CA's node add no member), root (records survive node 1's restart, nothing rewritten), standing (down within 2 s): 261130-130315-081641; controls 261130-130318-01f64e (multicast-no-dial), 261130-130320-472179 (root-forgets), 261130-130322-cbd06b (standing-any-answer). Not met: the `cluster` check (B6, M4). Earlier, at Xapiand:c077fd580: tests 261130-104641-5cd801 passed; all four controls killed (exit 8): 261130-104648-ee5fd4 no-fetch (form), 261130-104655-9ccea6 trust-first-use (refused), 261130-104703-100f57 no-sweep (down), 261130-104709-fc49d3 keeps-removed (retired); cluster check 261130-104804-2ab91a red as expected; no-walk 261202-114625-c05883 at Xapiand:64cfa932b passed (replaces 261130-104805-ae6776). Details of that round: three nodes form from one seed, another cluster and another CA refused by name, a re-keyed certificate refused `repinned`, a killed node logged down within 2 s, a retired node refused within 2 s: 261130-104641-5cd801; controls 261130-104648-ee5fd4 (no-fetch: form), 261130-104655-9ccea6 (trust-first-use: refused), 261130-104703-100f57 (no-sweep: down), 261130-104709-fc49d3 (keeps-removed: retired). Not met: multicast, and the `cluster` check (the server does not run membership yet). The multicast formation flake (forged 5 of 20 at Xapiand:4d57be9fa): fixed at Xapiand:26860e5a7, forged x20 and crossed x5 261201-022333-469729 passed; control 261201-022335-004f2b (same-contact) failed as required (exit 8) |
| A7 | round 77 chain at Xapiand:c8cf81d6b (code c18aa7f1b, the probe), pending, build 261209-064223-78f47a: every cluster test 261209-064227-d8d4c7. Round 76 at Xapiand:5245b707c (superseded by the fix; results in Doing 77): every cluster test 261209-051729-216621. Earlier: at Xapiand:caeb4c610 (M4: plain founding with HTTP only and no datagram for 10 s, token create/list/revoke, the 0600 socket, no auth-off flag): 261130-210529-322ad5 passed (cluster_process_single, _tokens; cluster_server_socket); controls failed as required: 261130-210531-ea0a38 (socket-any-uid), 261130-210533-485237 (socket-mode), 261130-210541-cd3afe (founder-open), 261130-210545-d0e117 (ttl-any), 261130-210547-e2c138 (revoke-unknown-ok). Rerun at Xapiand:e59cd52b2: 261130-213538-8e3be1 (passed) |
| A8 | round 77 chain at Xapiand:c8cf81d6b (code c18aa7f1b, the probe), pending, build 261209-064223-78f47a: every cluster test 261209-064227-d8d4c7. Round 76 at Xapiand:5245b707c (superseded by the fix; results in Doing 77): every cluster test 261209-051729-216621. Earlier: at Xapiand:caeb4c610: 261130-210529-322ad5 passed (cluster_server_clusters: two foundings, two ids and CAs, tokens refused across, a joiner refusing another CA); the multicast clause runs on Linux CI only (`cluster_process_multicast_two`). Controls of the join core at Xapiand:057f3a7c8: 922c39 (any-secret). Rerun at Xapiand:e59cd52b2: 261130-213538-8e3be1 (passed) |
| A10 | round 77 chain at Xapiand:c8cf81d6b (code c18aa7f1b, the probe), pending, build 261209-064223-78f47a: node cases x3, root_leave_early x10, root cases 261209-064228-4bbf67. Round 76 at Xapiand:5245b707c (superseded by the fix; results in Doing 77): node cases x3, root_leave_early x10, root cases 261209-051731-dfdff4. Earlier: at Xapiand:e4e554d44: node cases x3, root_leave_early x10, root cases 261201-170210-985209 passed (replaces 261201-162654-e4078a at Xapiand:4d786e223). At Xapiand:4745fd0e0: every cluster test but root_leave_early 261201-092006-bd4954, three/leave/tokens x5 261201-092003-94323f passed; controls 2c4af2, 9872fc, ecb254, 36758d (step b), 261201-085806-e393b6 (ca-key-kept). At Xapiand:b550d2b63: founder_emptied x5 261201-100331-b4d3f1 passed; control 261201-100335-985b87 (founder-root-only) failed as required. At Xapiand:1a8ef6900: founder_emptied, leader_restart, peers, three x3 261201-103401-1d7c8e passed; control 261201-103357-3360d3 (leader-follow-reverted) failed as required; every cluster test but root_leave_early 261201-103359-f28049 failed 1 of 67 (root's settle race, Doing (24)). At Xapiand:7ef124b78: root x10 261201-105709-a12d01 passed; control 261201-105711-5e3661 (root-settle-quiet) failed as required. At Xapiand:b0bdcabc9 (pin move; the slot built consensus 901b677, journal cf2bebb, task 477a7d3, completion 834bbbd): every cluster test but root_leave_early 261201-110548-66d576 passed (67 of 67). Left: cold, cold_lagging |
| A9 | round 77 chain at Xapiand:c8cf81d6b (code c18aa7f1b, the probe), pending, build 261209-064223-78f47a: every cluster test 261209-064227-d8d4c7. Round 76 at Xapiand:5245b707c (superseded by the fix; results in Doing 77): every cluster test 261209-051729-216621. Earlier: at Xapiand:caeb4c610: 261130-210529-322ad5 passed (cluster_process_three, cluster_server_resolve); controls failed as required: 261130-210535-204631 (member-any-token), 261130-210537-f03b0a (key-founds), 261130-210539-a40385 (refusal-unnamed), 261130-210543-5f1662 (log-secret); join core controls c57834, ee8a69, d7bd34, 3520f8, 7f9f82, 155aa2, 434895, c56dd9. Not met: M3's carry (B13). Rerun at Xapiand:e59cd52b2: 261130-213538-8e3be1 (passed) |
| A12 | round 77 chain at Xapiand:c8cf81d6b (code c18aa7f1b, the probe), pending, build 261209-064223-78f47a: S7 set 261209-064229-39f552, every cluster test 261209-064227-d8d4c7; fails-without s7-serves-saved 261209-051755-f078a5 (failed as required at 5245b707c; its mutated code unchanged, it holds) (--fresh). Round 76 at Xapiand:5245b707c (superseded by the fix; results in Doing 77): S7 set 261209-051735-558e79, every cluster test 261209-051729-216621; fails-without s7-serves-saved 261209-051755-f078a5 (--fresh). Earlier: round 74 at Xapiand:0ff497303 (code 318501f2d): S7 set 261209-004128-387dd3 passed (cluster_server_state_files, cluster_process_saved_removed). S7 mutant s7-serves-saved at Xapiand:62fc4fde7 261208-025002-f1ee7f failed as required (FAIL: node1 keeps node3 linked; FAIL: `<id>x` and a wrong seal stop node2 naming the file); at the head: 261209-011103-9e993c exit 126 (the mutant's stale node.cc edit, fixed at Xapiand:ba63efd53), rerun 261209-013436-6b518c (Doing 75). at Xapiand:4d57be9fa: every cluster test 261201-000206-fc8fe5 passed; controls failed as required: 261201-000209-abb840 (leave-unchecked), 261201-000211-4233ff (down-usable), 261201-000213-84c377 (root-leavable), 261201-000215-db5f31 (unnamed), 261201-000217-c0ffbe (leaving-usable), 261201-000220-d1fe5f (retire-undrained), 261201-000222-094a0d (retired-key-rejoins), 261201-000224-255781 (remove-up), 261201-000226-eb3df2 (remove-keeps-member), 261201-000229-b6e1ae (no-marker), 261201-000231-9f7176 (data-kept), 261201-000233-ccc422 (departure-op-range). Concurrent leaves: 261201-022331-0e3e15 at Xapiand:26860e5a7 passed; its replacement, the cluster suite 261202-052123-77ae23 at Xapiand:2bd7b9542, failed (exit 8, B54's round) (every cluster test; 261201-014529-5726cc at Xapiand:fe99c2fd6 failed on the `forged` multicast-formation flake, fixed at Xapiand:26860e5a7) (every cluster test, departure_concurrent included); control 261201-012951-db42a6 (check-then-mark) failed as required. Superseded: 261201-012948-a1922a failed at build (the TermStatistics redefinition from master, fixed at Xapiand:439f0820b). Open parts as ruled (B20-B23): the moves of a drain (B4); the root handoff (A10) |
| A11 | round 77 chain at Xapiand:c8cf81d6b (code c18aa7f1b, the probe), pending, build 261209-064223-78f47a: membership cases, process admission, cold_lagging x5, m7 model 261209-064228-7199fe. Round 76 at Xapiand:5245b707c (superseded by the fix; results in Doing 77): membership cases, process admission, cold_lagging x5, m7 model 261209-051733-000d1b. Earlier: single-root clauses and C1 at Xapiand:1b2b000ad: 261130-230403-a0622b passed; controls all killed: 261130-223606-53d6a8, 261130-223610-722234, 261130-223614-5f1989, 261130-223618-a0f88d, 261130-230405-13bc24, 261130-230408-8b74d2, 261130-230411-a0c9ca, 261130-230414-973fbc, 261130-230416-865425, 261130-230419-adec5f (B19: tick-paced replaces full-teardown). Root-replica clauses (20 root leader changes, cold start, root salvage) pending after A10 (B15 ruled). Cold start at Xapiand:f061947f0: every cluster test but root_leave_early 261201-120736-0178da passed; cold_lagging x5 261201-120738-19f7af failed 1 of 5 (no node admitted after the cold start: being root-caused); controls 261201-120740-aabe96 (cold-any-number), 261201-120743-8fd2a8 (cold-stale-above) and 261201-120745-0952a6 (root-ungated: the backup's root elected) failed as required |
| A13 | round 77 chain at Xapiand:c8cf81d6b (code c18aa7f1b, the probe), pending, build 261209-064223-78f47a: every cluster test 261209-064227-d8d4c7 (cluster_membership_* health and salvage cases), m9 survivor model 261209-064229-91970f. Round 76 at Xapiand:5245b707c (superseded by the fix; results in Doing 77): every cluster test 261209-051729-216621 (cluster_membership_* health and salvage cases), m9 survivor model 261209-051737-cf4fd5. Earlier: m9 261201-170308-e12c49 |
| A14 | round 77 chain at Xapiand:c8cf81d6b (code c18aa7f1b, the probe), pending, build 261209-064223-78f47a: every cluster test 261209-064227-d8d4c7. Round 76 at Xapiand:5245b707c (superseded by the fix; results in Doing 77): every cluster test 261209-051729-216621. Earlier: at Xapiand:e59cd52b2 (code at Xapiand:10438fbb6): 261130-213538-8e3be1 passed (cluster_server_joincap, cluster_process_rejoin and every cluster test); controls failed as required: 261130-213401-d48a9d (per-source-9), 261130-213403-5d25ac (pool-65), 261130-213406-a45760 (rate-1000), 261130-213409-6f75fb (slot-30s), 261130-213412-481af5 (joins-unwired), 261130-213416-11e0ee (rejoin-fresh-key). The 8-address clause runs on Linux CI only; the 64 cap is also checked from one address with the per-address cap lifted, which pool-65 fails here |
| A15 | round 77 chain at Xapiand:c8cf81d6b (code c18aa7f1b, the probe), pending, build 261209-064223-78f47a: ready_term 261209-064229-fba2ac, commit row 261209-064230-897e1d, group host (test_pool, test_node, test_shard_group, test_replica_list, test_index_delete) 261209-064230-3d8235; fails-without ready-point-once 261209-051756-5947a0 (failed as required at 5245b707c; its mutated code unchanged, it holds) (--fresh). Round 76 at Xapiand:5245b707c (superseded by the fix; results in Doing 77): ready_term 261209-051738-18a4c8, commit row 261209-051740-40cffb, group host (test_pool, test_node, test_shard_group, test_replica_list, test_index_delete) 261209-051741-a750b7; fails-without ready-point-once 261209-051756-5947a0 (--fresh). Earlier: round 74 at Xapiand:0ff497303 (code 318501f2d): ready_term 261209-004129-ea6894 and commit row 261209-004130-38e6be passed; the commit row's fails-without at Xapiand:f8fa29c12 261209-003304-a004bb failed as required (6 of 12 checks); fails-without ready-point-once 261209-005806-0d8585 exit 125 ("slot moved": not a result); round 75's 261209-011105-2f6aa5 at Xapiand:f44466cea failed as required (cluster_process_ready_term, exit 8). ready-read-once equivalent in outcome (Doing 73: an availability race only, no value differs). round 47 at Xapiand:8cc96397c: tests 261207-060246-477623 passed; mutants failed as required (exit 1): 261207-060248-3afd61 (lt1-marker-first), 060250-0be1bb (lt1-tombstone-first), 060253-e3d495 (lt1-erase-first), 060256-363901 (lt2-reads-markers), 060259-99f54c (lt2-walks), 060302-664eff (lt3-corruption-skipped), 060305-47e64f (lt4-skips-merge); lt4-drops-tail 060308-d4dbae and c2-start-stops 060310-c61b87 queued. C1 at head (strict, founds/s, 3 runs): plain x1 270.8/259.8/270.5, plain x64 708.4/684.3/592.9, full x1 2.96/3.07/3.08, full x64 6.77/6.18/6.41; master rows 060442..060450 queued. Round 50 jobs: see Doing. Earlier: round 45 at Xapiand:8f8d3e194 (code 937d3b528, CI run 47763007394's TSan race and ASan self-wait): tests 261207-002935-22d565 passed (cluster_server_root*, test_index_delete, test_shard_group); mutant 261207-002939-bd532c r45-fetch-off-loop failed as required (root_grow_reopened); CI run 47780883759 at Xapiand:8a2259644 green on every row (TSan and ASan+UBSan unit tests included): the chore fix's proof, its ASan row red without it at 2d0bd29a8 (run 47004245979) and c9ad1bbbc (run 47763007394). at Xapiand:64cfa932b (code c4911e7fc, round 43): tests 261202-114542-bcdb3b passed (T1 with the tombstone-to-move cut, T5, T6, T7, T12, B47); mutants failed as required 261202-114549-ca21ce (t4-unfinished-at-start), 261202-114600-ce59e2 (t4-note-decides), 261202-114611-1f90b2 (t1-no-tombstone). Not met: CI (ASan test_index_delete, round 44) and the D7/D8 cases past the local tombstone row |
| A5 | round 77 chain at Xapiand:c8cf81d6b (code c18aa7f1b, the probe), pending, build 261209-064223-78f47a: rpc + route bounds 261209-064226-2a3851, TSan x3 261209-064231-c84991. Round 76 at Xapiand:5245b707c (superseded by the fix; results in Doing 77): rpc + route bounds 261209-051726-afcda8, TSan x3 261209-051751-b60ed5. Earlier: task parity-views (merged at Xapiand:7b3ccdd1b; its mutants' code unchanged by the merge, Doing 76): suite 261209-043229-9238d0 passed at Xapiand:b06e58892; fails-without RBs 261209-043242-84fcad (and 261209-034917-46b315 at Xapiand:58e6481fc). at Xapiand:4fa179c7c: plain 261121-054412-d9be07 and TSan x3 261121-085756-35e5b9 (at Xapiand:ff4098d0b, same code) green; CI green at Xapiand:ff4098d0b; control 261120-095855-16a31d (mutant/xapiand/cluster-version fails `cluster_rpc_versions`); rerun at Xapiand:ff4ca20e7 in 261121-172909-58037c. Earlier: at Xapiand:f49d0e0f7: tests 261120-104107-5a4591, fuzz 261120-104118-187dc4 (smoke) and 261120-104125-6ca616, 261120-104127-4d45de, 261120-104128-564b3a (seeds 1-3, 25 min each, no crash); at Xapiand:37f0c5a5f: ASan+UBSan 261120-095833-f98de7 green, TSan 261120-095830-2935c9 red (test race, fixed at Xapiand:a2470c24a); control 261120-095855-16a31d fails as required; at Xapiand:4fa179c7c: e6cd96 never built (wrong build dir). |
| A6 | round 77 chain at Xapiand:c8cf81d6b (code c18aa7f1b, the probe), pending, build 261209-064223-78f47a: placement set 261209-064227-d181d4; fails-without rf-unclamped 261209-051753-848a7f (failed as required at 5245b707c; its mutated code unchanged, it holds) (--fresh). Round 76 at Xapiand:5245b707c (superseded by the fix; results in Doing 77): placement set 261209-051728-00d542; fails-without rf-unclamped 261209-051753-848a7f (--fresh). Earlier: round 74 at Xapiand:0ff497303 (code 318501f2d): placement set 261209-004127-b534ff passed. Round 75 (the clamp, Xapiand:5cf8889c2): fails-without rf-unclamped 261209-013437-ec172f; the tests in the final chain. B31 (msg-9) at Xapiand:123c0288a: control 261201-133447-4b0b43 (port-unclaimed) failed as required on macOS, on the named-port line only (this host cannot share a port: the reactors bind without SO_REUSEPORT here); the test at the head 261201-133438-985b37 pending; the Linux run of the control is CI on quest/xapiand/cluster-b31-control. B8 at Xapiand:d9447088e: control 261201-123559-994da7 (nodes-unlisted) failed as required; tests 261201-123543-d70fb2 pending. Not met: the rest of A6 |

Pending round 85 jobs at Xapiand:030fa919d, read in Doing 86: routing + async_check (N19) 261214-191342-990d94; fails-without unknown-as-absent 261214-191417-860d75, open-from-port 261214-191424-7f4542; R8 load probe 261214-191413-e6bf9a; CI 49453413417.

## Tasks for other agents

- For Detent (consensus, found 2026-12-01 (36), B39): a learner's first snapshot flight always fails. In
  `Driver::install_step` the first frame reaches `SnapshotChannel::receive` before any `run_one` tick, so Begin's
  `Receiving.active` takes the channel's `now_` of 0; the `run_one(tick)` right after sets `now_` to the steady ms
  and its timeout check (`now_ - active >= timeout_`) closes the session, dropping the queued Accepted. The leader's
  flight then waits `snapshot_timeout` (60 s by default) before a second flight, which works. Repro: Xapiand
  `cluster_server_root_grow_reopened` with the root's snapshot_timeout at 60000 (voters stay 1v 2l for 20 s).
  Fix suggestion: tick the channel (or set `now_` from the tick) before the first receive. Xapiand's root works
  around it with a 3 s install flight.

Parallel writers pay only once the strata contracts exist. Once `group-core` and
`journal-replaces-wal` land, `shard-map` and then `search` (after `shard-map`'s contract) are the
two worth their own agents; `migration` and `api` follow. `membership` waits on B2 and B3.

## Result

Not yet.

## Rulings I made

- Round 86 (contributor 86):
  - The N20 test requires completion (write, create and DELETE 2xx after a closed node's quiesce), not only
    "completes or touches nothing": option (a) is the ruling, so a refusal there is a regression.
  - `Server::quiesce` clears readability under the swap's exclusive hold and quiesces the node outside it: the
    control socket is joined first, so `cluster` cannot change; a closed node's drain never loses the try-lock to
    the membership's stop.
- Round 85 (contributor 85):
  - N18's fails-without is the reviewed head itself (261214-180900-aa898c, 3 of 3 failed at Xapiand:b159c2c03), as
    the lead ruled: no new mutant.
  - The N13 DELETE after the stop now answers 503 at the resolve ("did not answer the shards"), before `run`; `run`'s
    own unknown check stays as the guard for a request that resolved first. The N13 test still checks 503, files kept,
    no intent, and the restart's reads.
  - The control route's "open, no running node" 503 has no test: the state arises only after a failed `open_port`
    (marker written, no node), which no test can induce without a fault hook.
  - An unknown index in a fan-out is a failed slot (named in `_shards.failed`), not a whole 503: A3 names a lost shard
    in `_shards.failed`; a search with every index unknown already 503s at the resolve.
  - master merged (docs/design/compatibility.md, site/, campaign files only).

- Round 78 (contributor 78):
  - The tombstone lives in the record's attributes (Xapiand's bytes), not strata's leave rows: the leave rows need
    the strata pin move (91 commits, completion bump, speed gate: D192's planned move), and the lead's (a)-(d)
    prescribe a tombstone in the record. The doc's Limits name the move: leave rows' `retire` replaces the holder
    list then (a removed holder never acks until that lands).
  - A closed cluster of one (no cluster port) and node-local indexes keep the local delete under the gate: no
    other node exists, so neither R1 nor R2 applies; the record goes last as before.
  - The coordinator waits for its nudges (5 s each, concurrent) before the 204, so with every holder up the index
    is gone everywhere at the 204 and a write right after creates it anew; (c) holds since the commit came first.
  - src/database/index_delete.{h,cc} are outside the file set (already changed on this branch); the lead's
    assignment names them. Lead: add them to the set.

- Round 77 (contributor 77):
  - The probe's code went in right after its lifecycle table (Xapiand:d4ad4b056) without stopping for the design
    check: the lead's round 77 message prescribed the mechanism (a probe, one mechanism, closed this round). The
    table is there for the lens; the lead may still send it back.
  - The probe is a fixed 1 s interval with a 1 s deadline, not a backoff: the bound stays two intervals, and a
    down node costs one dial per marked node per second at each marking node. A removed node stays marked and
    probed (its dials fail at once); clearing marks on directory removal is left out as not needed for correctness.
  - `ping` is a new rpc method (0x58530011) rather than reusing `directory` (whose answer grows with the cluster)
    or `keepalive` (whose handling at the root leader records liveness).

- Round 70 (contributor 69):
  - A group's chore is a device lane: its threads allow blocking for their life (engine::BlockingAllowed in
    src/cluster/groups.cc), not a per-site exemption. sync.h's comment on BlockingAllowed still describes only the
    reactor exception; sync.h is outside the file set, so it is left for the lead (a named lane marker there would
    read better).
  - GroupChores serves every open group, lone voters included (one mechanism): their refreshes and reclaims move
    from the work pool to the shard chores (2 by default). Not measured; a single-node write+read load at the chain's
    end says whether the chores count needs raising.
  - prepare stays on the turn's holder: it runs only at a leader past its ready point (the table's row); a lead lost
    between ensure_ready and prepare is a hunt row, not fixed here.

- Round 63 (failover), contributor 62:
  - The coordinator answers a creating write at the founders' quorum (join-leave.md step 3 as written) and stops
    retrying the founders still owed: the next write's place calls them again, so a down voter costs each write one
    in-flight `found`, not a 10 s chain of retries.
  - Membership feeds the router's reachability: the root leader's liveness transitions (suspect/down -> gone, up ->
    heard) and a node's own standing leaving up (its root leader -> gone). A node in no group with a stopped one
    otherwise never hears it gone.
  - The routing test's failover bound is 10 s from the SIGTERM to the first landed write; each answer must come
    within the client's 10 s.

- Round 62 (routing's third fix round), contributor 61:
  - A pending joiner's replica is never created by an open (a wake, a read, a write, a drop's pin): its index is its
    leader's install (join-leave.md). A founded replica's is created by its first open; a drop of a founded,
    never-opened replica therefore creates the empty index and drops it, as a create then a delete does.
  - Reachability lives in LeaderHints (the router's own state): a node the transport reports gone is skipped as a
    first or untried target until any answer or refusal from it; a redirect naming it is followed. Its set holds at
    most the directory's nodes. ShardMap's `up` stays as it is (the directory's view, unused at non-leaders).
  - A not_leader with no hint tries the next untried replica (within D8's two attempts) instead of answering 503 at
    once: the replica asked may have just woken and know no leader while another does.
  - Writes at the leader as last heard go through route_write, served in process (the relay), instead of in place:
    the lone voter and a read at a holder stay in place. Cost (one more pass through the view) to measure.
  - The ready point's term check reads the driver's state on the group's loop (one hop per clustered write); a
    LOCAL lone voter skips it once ready, since its lead never moves.
  - The leadership-moved check: the ready point holds for a term only if this replica led in the same term before
    and after its barrier; otherwise NotLeader (a retry).

- Round 56 (the coordinator), contributor 57:
  - The coordinator is a ShardMap member (it owns the root calls, the client and the home loop), not a new file.
  - This node's founds run one shard after another in shard order, other nodes' in parallel: a crash at a
    shard's step leaves the shards before it whole, which test_node's kill-at-each-step restart checks.
  - found_replica fires `create_step("recorded")` once the record names the shard, as the open's found does, so the
    kill-at-each-step test still kills at every step now that the coordinator founds before the open.
  - The open's found keeps `record_index` (create-or-answer): every write path runs the coordinator first, so it
    answers the coordinator's record. A shard the record lacks still founds LOCAL (an open that no coordinator ran
    before: none on the write path); test pools' records answer one empty founding, which stays LOCAL.
  - The rf check reads the directory's size, leaving nodes included, and only when no record exists, so a node
    lost later never refuses writes to an existing index.
  - Known limits, for the routing round: a drop at another node leaves this node's `placed_` stale until the
    root epoch moves (a recreate here would skip the founds; the open's found then reads the new record); every
    writable resolve posts once to the home loop.

- R96 (S7): a damaged `removed` or `admission` stops the start (EX_CONFIG) naming the file; it does not fall back
  to the next directory. The file exists to refuse a retired node before any root answers (S1, start alone), so
  ignoring it reopens S1's first-use window, and the state directory's other files (identity, admission) already
  fail closed; removing the file is the remedy, the next directory saves it again (cluster-membership.md).
- R95 (round 55): a create killed past the root's record leaves the record; start neither erases it nor founds
  from it (D8, D5), and the create's retry founds the replica. test_node's kill-during-create check holds
  records ⊇ disk, the extras unanswered and resumable, not records == disk at the restart.
- R93 (round 48): the rebuild lives in replica_list.{h,cc} (`rebuild_replica_list`), the CLI in opts.cc beside
  `token` and `node`. A damaged marker or a second path naming a listed group is left out and printed; the rebuild
  still writes the list and exits 0 (one bad marker must not keep every other index unlisted).
- R94 (round 48): the swap is not atomic (no portable directory exchange), so a cut between its renames leaves
  `<dir>.old` and no list; a start refuses that (ReplicaList::Damaged, EX_DATAERR) naming the rebuild, instead of
  making an empty list. The rebuild's walk is the one directory walk left in src/database: if Q7's no-walk extension
  is approved, it must exempt `rebuild_replica_list` (offline, never at a start).
- R88 (round 47): the list lives at `<journal>.replicas` (`.xapiand/groups.replicas` on a server), beside
  `<journal>.deleted`, so each journal (tests' too) has its own list and a reserved name the pool refuses as an
  index path. A new list is made in `<dir>.tmp` and renamed, so a crash leaves none or a whole one.
- R89 (round 47): a start does not open a `live` entry's group row; the index's open creates it as before (L-T2:
  no marker read, no open). `promote` (pending to live) keeps an in-memory set of owed groups, so a reopen pays no
  list IO.
- R90 (round 47): a checkpoint publishes covering the journal's whole sequence (the journal refuses anything
  else), so it encodes with no lock, then takes the writer's role and merges the changes made meanwhile in one pass
  over the slots (their paths appended); the next full encode drops unreferenced paths.
- R91 (round 47): found makes the index's directory chain itself (after `put pending`), also on a resumed found,
  instead of the catalog's resolve before it: L3's order, and a cut that lost `strata/` after the marker is made
  whole again.
- R92 (round 47): L-T1 is two sweeps: the faultfs power cut (marker-first, tombstone-first) and the kill sweep with
  the list flushed at each step (erase-first, which needs a `files removed` step after finish_dropped). L-T3's
  torn-tail mutant has no Xapiand site (the journal's recovery cuts the tail); only corruption-skipped is a mutant.

- R87 (step 5 design): the drop note (R84) folds into the replica list's `dropping` entry (L8): one durable fact,
  one list; `<journal>.deleted` keeps the moved files and intents. `put live` and `erase` are written unwaited (L3):
  start checks every pending and dropping entry against its marker, so a lost one costs a marker read, never a
  wrong keep. Lead may overturn L8: then the note stays and the list carries pending and live only.

- R86 (round 45): the Chore waits for its own thread at construction instead of the task library changing
  blocking_scheduler (its runs_here() documents "the constructing thread until a drive()"): the contract is the
  library's, the misuse ours. A fetch hook dispatches to its loop (inline there) rather than strata calling it
  on the loop: strata's contract names no thread for the hook. `node_of` refuses off its loop with a logic_error
  (a TLS lookup per send), so an off-loop caller fails loudly instead of racing.

- R85 (round 44): async_check's new hits get rows or notes that name them: `closed_mtx_` moved from shard_group.cc to
  pool.cc (its row moves), a row for the `namespace fs` aliases (no call), one for the drop note's reconcile
  (finish_drops, finish_noted, dropped_io, remove_note), the drop row's note names move_files and finish_moved,
  main.cc's `.xapiand/journal` stat its own row, and Groups' open_mutex_ row names holds, delete_group and
  chore(group) from the catalog's WorkPool chores and the start's reconcile; shard_group.cc rows whose hits left
  (thread.join, sleep_for, the moved fs rows) go. index_delete.cc's two shrunk rows are outside the set: left.

- R83 (round 43, D8): a tombstone alone lets start finish the drop's steps (move, rows, files) without the root's
  scan: the crash table's tombstone row ("never opens; finishes the steps"), and the tombstone is written only
  after the drop is decided (today after the root erased the record). The tombstone's removal still follows the
  files, as built, until D7's scan gates it. Lead may overturn: then start keeps the tombstone and files until a
  scan answers, and the index stays not_available meanwhile.
- R84 (round 43): start finds a half-dropped index from a note in `<journal>.deleted`, not from a walk (no-walk)
  or the root (the record is erased first). One small file per drop in flight; it also lets start remove the
  tombstone. A torn note (no newline; with the note synced before the tombstone, only where a sync persists
  nothing, D177's macOS plain flush) is logged and left: its tombstoned index stays not_available. Not chosen: the delete intent (a pool drop without index_delete::run, T1's, has none; its path
  needs the shard keys' markers) and the open finishing the drop (a marker read on every cold open).
- R76 (D6, round 39): start does not yet store every marked replica: at rf 1 no peer sends a frame, and the walk
  over millions of markers at start wants its cost measured with step 5's replicas. Open groups are stored at open
  and stay stored when closed. Lead may overturn: it is `Groups::keep` over the pool's index walk.
- R77 (D6, round 39): the pool installs no wake hook yet: a wake needs group -> path, and a per-group path in memory
  breaks N1's budget. Groups calls `on_wake(group)`; step 5 picks the lookup (recommendation: an on-disk index
  written at found, or the root record's path for replicated groups, which are the only ones peers send to).
- R78 (round 39): a group no record names (node-local index, no root, or a record naming another node) is this
  node's own: id with the top bit set, cluster XLOCAL, member 1. The last case keeps today's local copy until step 5
  routes writes.
- R79 (round 39): the closed records (consensus's closed state, a reopen without election) stay in memory in the
  pool for groups closed in this process, as ShardGroups kept them; not part of T12's stored set.
- R80 (round 39): the strays move (directories found inside `.xapiand/journal`) went with ShardGroups; no release
  wrote that layout. Groups keeps `engine::strata::posix_io_options()` for its host; the root's records' own
  `FlushMode::full` (B41 Q2) is not changed here.
- R81 (round 39): a TLS-off build no longer links (the pool calls cluster::Groups); D189 removes that build
  (task tls-required, not merged yet).
- B55 (lead, Xapiand:e4a856e23), on R82 and the half-dropped index: R82 stands (an empty `.xapiand/groups` opens
  no group). The half-dropped index goes to step 4's start reconcile, which finishes the drop; T1's sweep extends
  to that cut, with its mutant (Next for step 3, item 5).
- R82 (round 42): "the copy opens no journal host" means the host's open (turn logs, the delay before a hello),
  not the directory: `set_groups` makes it empty at start for J1b's identity, as set_journal made
  `.xapiand/journal`. The admission and leader_changes copies check the directory holds nothing. Not chosen: a
  pool that makes no directory, which needs J1b's another-spelling refusal for a journal not yet created (a
  symlink to it, a case-folded name). Lead may overturn: then the pool resolves the journal's identity at each
  miss and J1b's test spells a journal that does not exist yet.

- R73 (D1, round 38): the manager owns `Groups`, but its host does not open at construction. M7's process tests
  (A11: "the copy opens no journal host", test_cluster_process.py:976 and :1051) require a refused copy to create
  no `.xapiand/groups`, and B46 keeps a8299fc43's open-at-membership. One path: `Groups::open()`, from the Node at
  membership or from the first hosted group. Step 3's start (D6: store every marked replica, open none) fits it.
- R74 (D2/N2, round 38): the refusal keys on strata's fence plus a host row for group 1, not on "the host holds
  group 1" alone: from step 3 a shard group is group 1 (placement's first id), so a bare group-1 check would refuse
  every node holding the first index. A crash between the root's incarnation file and its group row leaves records
  without state, which strata does not fence, so it is not refused.
- R75 (T6's mutant, round 38): "a Node-owned host" is modelled as Node::stop also stopping the Groups (the host's
  lifetime ends with the Node, as before D1). T6 exits 1 at once when the host closed with the Node, since the
  stand-in cannot be closed after.

- B42 (Xapiand:a8299fc43): a hosting node opens its journal host in the background once it is a member, not at its
  first hosted group. M7's rule is "nothing opened before admission"; it still holds (admitted, or listed without
  admission). Cost: each hosting member writes its turn-log segments once at admission, which every member of a
  cluster of three or more needs anyway (the root's replicas, B38's shard groups).
- R69 (B35 (a)): the pool records an index with one shard at rf 1 (`ShardMap::record_index`); the record names the
  path, and B4's write path places its shards from the settings. Node-local indexes (a `.` segment) are never
  recorded. Order: directory, then record (a kill between is healed by (d) at the next start); delete: record, then
  files (the intent reruns both).
- R70 (B35 (b)): an expansion's work bound counts the recorded names read (cap + 1 asked per prefix, 400 past the
  cap), the "index names" work; the root answers at most `limit` paths so an RPC answer is bounded. Prefixes that
  extend another's are not read again.
- R71 (B35 (d)): registration runs at every start, before the HTTP listeners: one `paths("")` read and a create for
  each index on disk without a record, so it costs one read when nothing is missing; root silent 30 s: logged, the
  node serves, the next start registers.
- R72 (B35 (a)): a closed founder runs a `Node` with no cluster port (A7's "binds only the HTTP port", no datagram)
  so the root exists on every node; the first token swaps it for an open one.

- R68 (lead's design check of "Whom a node asks", 2026-12-01, approved with C1): (1) every "asked at once"
  is a hurried ask through `hurry` alone, at most two a tick across every row (the seed's first keepalive moves
  into it); test `leaders_crossed`. (2) The check: `nobody` IS reachable with members known (a replica that stops
  leading, e.g. a removed leader with no seed; an answer of none from the only other member), so its tick takes
  members and seeds by turns, members first. That row replaces fix (a)'s step-down special case: the step-down
  leaves `nobody`, whose row runs in the same tick. Two joiners that found each other still reach the seeds every
  other tick.

- R67 (B8): `nodes` is a snapshot published by the home loop, not a hop to it: a GET / never waits on a cluster
  loop, and no handler can be stranded on a stopped node's io_context (the manager stops and drops the server
  before the HTTP side drains). The view's `leader` is the root leader this node knows (membership's), so the
  checklist's "all agree on one leader" reads each node's own view. Names ride the directory answer rather than
  a second lookup at the root leader.

- R66 (A10 step c, cold): whether a root leader exists is membership's view (a root leader answered within the
  suspect window: `standing`), never the replica's Driver: consensus keeps a dead leader's id until an election
  succeeds and a closed record reopens naming it. A boot sends `cold` before its admission or while no leader
  answers it; a follower answers from its applied copy only while its standing is not `up`; the leader answers
  from its records, `wait` while another admitted boot of that node is heard. The gate passes a peer on this end's
  own judgment (a `cold` it accepted, or the directory's admitted boot), not on the peer having accepted this node
  (Next's "either end"): that the peer accepted us says nothing about the peer, and a stale backup's answer could
  open its own frames. The table's row already said "this voter accepted". So two voters with one lagging copy
  elect only with the third (cold_lagging starts node1 last).

- R64 (B4, msg-5): the pin move also moves task (477a7d3), completion (834bbbd) and allocators (51da477) to the
  pins consensus 901b677 and journal cf2bebb build with, since our earlier declarations win over theirs; faultlab
  and reactor stay (tests-only there).
- R65 (A10): `Cluster::settled()` waits for the event (every node applied the root's member list), not a quiet
  second; its only caller is `root`.
- R62 (A11, leader_changes): the hot copy is of the node holding no root replica, so the test isolates the
  election's heard rule; a root voter's hot copy opens its replica before admission (the table's "start with
  `.xapiand/root`" row), which is `cold`'s case. The copy's 3 s bound cannot hold from its start across a leader
  kill (the election and the discovery come first); A11's 3 s stays measured in `admission` (stable leader), and
  leader_changes' bound is to be restated when it is registered.
- R63 (A10, A11): the membership asks the next member at the first missed keepalive, not the second (the design
  table's "asks the next member at each missed keepalive"); a slow live leader costs one extra RPC, since the
  member answers the same leader.
- R60 (A10, A12): the concurrent-leave guard's test at three voters is `cluster_server_departure_voters` in process
  (test_cluster_node's Cluster with replicas), not test_shard_map's harness; its control is `check-then-mark`.
  `committed-view` cannot fail it: each prepare runs after a read index covering the previous commit, so the pending
  list is empty in practice. The pending view stays as the guard for a read index that does not (B24's table row
  amended in the note).
- R61 (A10 step c): `peers` lists the other members only (never this node's own address) and is rewritten only when
  the list changes; a failed save is retried at the next directory. The process test keeps each node's cluster port
  across its restart (a saved address names a port).
- R59 (A10 step a fix, A11): the journal host opens with the first hosted group, not at `Node::start`. Cause of
  step (a)'s admission failures: the host's open (120-640 ms measured) sat before the first hello, pushing the hot
  copy's exit past 3 s under load, and the copy opened a group's journal (A11: "opens no group"). A node with a
  saved root replica still opens it before serving; whether a hot copy of a root voter may (cold start) is step (c)'s
  `cold_check`.
- R57 (A10 step a): `Groups`' journal is `.xapiand/groups`, not B24's `.xapiand/journal`: that directory is the local
  write path's own journal host (`JOURNAL_DIRECTORY`, src/database/shard_group.h), and two hosts cannot lock one
  directory (the process tests failed `lock journal directory`). B4 merges them when shard groups move onto `Groups`.
- R58 (A10 step a): one chore thread per `Groups` for every hosted group's apply and checkpoints (the root alone
  today); B4 decides whether shard groups need a pool.

- 2026-12-01: master's engine::TermStatistics (shard.h, one shard, 32-bit df) and the search's per-index sums stay two
  types: the sums are 64-bit since they can pass one shard's doccount. Mine is renamed `IndexTermStatistics`; shard.h is
  outside this file set. Unifying (shard.h's df to 64 bits) is the lead's call if wanted.

- R53 (A12): a retired node's record stays `retired` (strata's `remove_node` is not used): its id and pin are
  never reused, and a join by its key is refused `retired` before any token check.
- R54 (A12): the leaving node saves its marker before it asks `retire`, and exits once the marker is saved
  whether or not the answer arrives (its pin may be dropped first); the leader retires a leaving, drained node
  once it is down, so either order ends retired. A crash before the marker leaves it leaving, resumed at the
  next admission.
- R55 (A12): `node remove` needs `--force` for any node not `down` in the leader's table (suspect included).
  `up` in the root command means that.
- R56 (A12): the data directory is emptied by the manager after its join (indexes closed), everything but
  `.xapiand/cluster/retired`; a crash before that leaves the data and the marker, and the marker alone
  decides a restart.

- R51 (B17): the offer's save runs on one writer thread the Node owns, not a WorkPool worker: the cluster
  libraries and their tests link no WorkPool (it brings the server's trace header and objects), and one 20-byte
  rename per start or hour needs no pool. Same property the ruling asks: no file write on a loop.
- R52 (B18): the retry's end is asked for by a keepalive exactly 2.5 s after the first refusal, not at the next
  tick, so the exit lands at ~2.55 s instead of up to 3.0 s plus teardown; the boot still ends only on a
  `duplicate` answer at least 2.5 s after the first, so a supervisor's restart is never ended by the timer.

- R48 (A11): a member passes a hello whose directory version is newer than its own and starts a fetch, instead
  of refusing it until fetched (B14's table said "fetching first"): the newcomer's own dials check members
  newer than itself, and a refusal cuts the link it would fetch over (node 2 was never admitted that way). A
  replaced boot reaching a member still behind is ended by the leader's answer to its next keepalive (C1).
  Table row and note updated.
- R49 (A11): timing clauses rest on unit cases with an injected clock (`retry`, `duplicate`); the process case
  orders events (log lines, the admission file, SIGSTOP/SIGCONT) and only reports the copy's measured exit.
- R50 (A11): a clean stop's `release` (B14's table) is not built this round: no single-root clause needs it (a
  restart within 2 s of a clean stop waits out the window as a killed one does); it goes with A12's leave.

- R47 (A11): the admission step rides the keepalive to the root leader (its `admitting` flag and number, the
  answer's outcome), not a method of its own: the keepalive already finds the leader with one redirect and carries
  the boot, and C1's `duplicate` arrives on the same answer. One exchange, no relay to duplicate.

- R44 (A14): the join pool's values live in Xapiand (`join_limits()`), equal to consensus's defaults, so the caps
  are named where the node is configured and a wiring mutant can fail them; the test checks each by what joiners
  get, never the options' values.
- R45 (A14): "killed after the root commits" is tested by cutting the killed joiner's directory back to the key
  alone, the exact state such a kill leaves, instead of timing a kill against the commit, which races the answer.
- R46 (A11): the admission wiring is a state machine across the root, keepalives and hellos; its lifecycle table
  goes to the lead's design check before code, as the rules ask of a new mechanism's state machine.

- R40 (M4): the membership routes are not routes of the HTTP server at all; it answers GET and DELETE 404 and POST
  405 (its method check comes first). The test accepts 404 or 405 with no token in the body: no HTTP path reaches them.
- R41 (M4): a token join dials `--seed` only; multicast stays a member's seed source (Q7 (b)). A token with no seed
  is refused at once naming the cluster ("no seed to ask"), never founding.
- R42 (M4): a founder opens its cluster port at its first `token create` and at every start after (the `open`
  marker in the state directory); a joined node always opens it. `token create` on a node that does not lead the
  root answers 503 naming the leader (no relay until root replicas exist, B10).
- R43 (M4): `token create` prints `XAPIAND_TOKEN=<token> xapiand --seed HOST:PORT`, the environment form, since
  other local users can read arguments; the token is printed once and only there.

- R36: a node record lists its HTTP address only when it has one (strata's node record refuses an empty address);
  readers take `addresses[0]` as the cluster port, so the order is unchanged. The state directory a founding
  writes is made by `found_cluster`, as consensus's `Joined::save` makes a joiner's.
- R37: the retry path stays as built (a recorded key pin answers its node without the token): only that key's
  holder can pass the issuer's CSR check, and a different key with a spent token is refused `used` (the test's
  `fourth`; control retry-any-key).

- R30 (B9): the suppression is `called_from_lib:libcrypto.so` as the owner wrote it, and `libcrypto.*.dylib` under
  `__APPLE__` so the local TSan jobs load it too (same library, macOS's file name). It compiles only under TSan
  (`__SANITIZE_THREAD__` or `__has_feature(thread_sanitizer)`), into every `xapiand_cluster_test_*` binary.
  Caveat: macOS's TSan defaults `ignore_noninstrumented_modules=1`, which already ignores libcrypto's
  intercepted calls there, so the local 20-of-20 shows no regression; CI's Linux TSan is where the race was.
- R31: the root epoch is the root group's applied index at the leader's last read (every root command moves
  it, an election's entry too); a node takes it only from the root leader's own keepalive answer and drops its
  whole placement cache on any change (`!=`, not `>`). Absent indexes and path lists are never cached.
- R32: the placement cache holds at most 65,536 records (about 100 bytes each at rf 3: under 8 MiB); a miss
  is one RPC. A node asks the leader membership knows and follows one `not_leader` redirect (D8's bound).
- R33: `ShardMap` replaces `RootShardMap`: one type on every node, reading the records at the root leader and
  asking it elsewhere.
- R36 (M4): the cluster record (CA certificate and key, tokens) is the root directory record's `attributes`, strata's
  slot for it (M1, M8); tokens keep the secret's SHA-256, expiry, a `limited` flag with uses left, `revoked` and when
  they died; at most 1,024 kept, dead ones dropped a day after they died, at a mint (a joiner holding one hears why).
- R37 (M4): the founder also saves `ca.key` (0600) in its identity directory and hands the record to `Node` as
  `founding`; `Joins` writes it once the root leads (a no-op once a CA is held), so a crash before that write loses no
  CA. Removing `ca.key` from the founder's disk is M8's.
- R38 (M4): an admitted id is at least 2: node 1 is the founder's, which may not have recorded itself yet.
- R39 (M4): a wrong secret answers consensus's `token` fault; `expired`, `revoked` and `used` answer `refused` with
  that reason (consensus's faults name no expiry); the joiner exits naming both.
- R35: B9's rpc teardown reports are (b), TSan's lost socket edge, not a product lifetime bug; fixed in the
  tests' teardown order (Pair stops its hosts first; test_placement's Loop outlives the nodes), the suppression
  unchanged (narrowing is B11). No mutant branch: CI does not run mutant/**; runs 46539979540 and 46554746318
  are the A/B.
- R34: "after the root moves" is tested as the root leader's restart (node 1 stopped, then started): the root
  is a lone voter on node 1 until M4 places its replicas (R24), so it cannot move to another node yet. The
  client follows whatever leader membership names, and the epoch moves on the new term's entry.

- R27: a create of an existing index path answers the record it has, whatever shards and rf it asks: two
  nodes creating one index on first write agree on one placement. Reads answer only at the root leader after
  its read barrier; elsewhere they answer none (the RPC and cache are Next 2).
- R28: a shard's group is founded by its recorded voters with one configuration id per incarnation (`G`, the
  group id, the incarnation's low 56 bits); learners and witnesses open as joiners and are added by
  placement-repair's membership change, since consensus admits a new member only as a learner.
- R29: `paths(prefix)` answers string-prefix matches sorted as strings (`twitter`, `twitter-a`, `twitter/user`),
  as `StaticShardMap` did, not the records' key order.

- R23: Node's start and stop block the calling thread (the root's election, drains, loop joins) and run on the
  server's main thread only, before the loop and in `join()`; the async check's rows say so (B7).
- R24: until the token join places the root's replicas, the node whose certificate names id 1 holds the root
  group (a lone voter in `.xapiand/root`): ids come from the root's counter (M1), so 1 is the founder's; nodes
  2 and up join through `--seed` or multicast. The cluster id is the URI's 32 hex digits (M1's 16-byte id);
  any other URI is refused at start (`EX_CONFIG`), naming it.
- R25: cluster events log at forced notice (as the listening lines), so a default-verbosity server shows joins,
  directory versions and `down`.
- R26: the cluster port binds `--bind-address`, else the detected node address, which it also reports; one
  address for both until a separate advertise address is needed.

- R19: the root group is a lone voter on the node given a root directory, its own journal host (not the shards'
  `ShardGroups`, which is `src/database`'s), syncing in `FlushMode::full`: node records are rare and are the
  cluster's identity. A node record's addresses are the cluster port, then the HTTP port; the directory record's
  strata version is the directory's version; `retired` nodes are no members. A known node is updated in place;
  a retired one refused; an unchanged one skipped (no write).
- R20: a node's own liveness counts only the root leader's answers (an answer whose leader is the answering
  node): every member answers keepalives, so another member's answer naming a dead leader proves nothing.
  `up` to `down` always passes `suspect`.
- R21: another CA's node announced by multicast is refused `tls`, not `unpinned`: the transport's handshake
  verifies the chain against the cluster CA before the pins see it (as `test_node refused` already shows).
- R22: `tests/cluster`'s server library sets `COMPRESSORS_EXCEPTION_HEADER="msgpack_exception.h"`: strata
  pulls compressors, whose own and Xapiand's exception headers both clash with msgpack's located exceptions;
  msgpack's is the same `Error` and `THROW`. The directory drops the root's compressors definition with R8's two.

- R16: under D149, a node with a CA-signed certificate joins by its first keepalive: the root leader
  records it (cluster port, the pin its first join recorded) and every node pins it from the
  directory (M5), so only the node it first contacts trusts the CA alone. The token exchange (M4)
  replaces how a node gets its certificate, not this path. The keepalive's node is the caller's
  certificate's, never the body's; the reported cluster port is trusted (trusted-cluster model).
- R17: every node answers `keepalive` and `directory` from what it applied, so any member names the
  leader; a missed keepalive to the leader, `suspect_after` (2) times, moves to the next member in the
  directory, then the seeds. The directory answer is whole (not changes since), at most 16 MiB: about
  200,000 members at 80 bytes each; changes-since waits for the root's records.
- R18: a directory pin that differs from the one recorded here wins: the node is removed and admitted
  again with the directory's pin (M5).

- R15: `tests/cluster` sets `CMAKE_NO_SYSTEM_FROM_IMPORTED`: on this host the compiler adds
  `-I/usr/local/include` (Homebrew's OpenSSL 4.1 headers) ahead of every `-isystem`, so OpenSSL::SSL's
  3.6 headers lost and consensus's `admission.h` called `ASN1_STRING_get_length` (4.1 only), which
  libcrypto 3.6 lacks. Hazard for the lead, not this quest's: master's `XAPIAND_OBJ` compiles its TLS
  code against the same 4.1 headers while linking 3.6 on this host; it links today only because it
  calls nothing version-gated.

- R13: one consensus in the build, strata's pin (consensus:6e1122cc), replacing this branch's
  consensus:e1f249d declaration (which came after strata's and was ignored). `CONSENSUS_TRANSPORT` is set
  before `FetchContent_MakeAvailable(prospect)`, and reactor's declaration moved ahead of it, so
  consensus's own reactor pin (ab69cf26) never wins over Xapiand's (886131ba). The branch's completion
  and journal pins are dropped for master's newer ones; strata sets `COMPLETION_TASK`.
- R14: the router counts attempts, not redirects: two at most, whether the first miss is a redirect or
  a node that never started the call (no connection, expired, drained, overloaded), which tries the
  record's next replica up. A node already asked is never asked again. `unavailable` and
  `unknown_group` answer 503 with no second attempt (an election cannot fix them within one hop). A
  failure after the server may have run is never resent (504, `unknown_outcome`). Every 503 carries
  Retry-After 1 s, the minimum election timeout. The hint table drops its lowest group when full
  (a dropped hint costs one redirect), rather than an LRU, since hints are an optimization.

- R12: membership's admission and liveness are built ahead of their wiring as pure code (no
  transport, no msgpack, their own static library), so they are tested now and the wiring only
  calls them. Timing: `suspect` at two silent 500 ms intervals and `down` at three (D6's "500 ms x
  3 misses"), so a 250 ms sweep logs `down` within 2 s (A4). The largest u64 number is `stale`
  (no offer above it). The admission control is an inverted job (`! ctest`), since `--fails-without`
  needs a criterion and M7's (A11) is not in the quest's A1-A6.

- R11: the cluster-check and no-walk reds are not this quest's code to fix now (the first is the
  check's command, outside the file set; the second is task `search`); the master merge is a plain
  `git merge master`, not `campaign land --merge-main`, which may land.

- R3: application failures ride the lane's `Error` frame (code 256 + Status, text), never a
  response body, so a stream that fails midway and one refused up front look the same to the
  caller; `not_leader`'s hint and `version_refused`'s range are decimal text.
- R4: an envelope is at most 16 MiB (Xapiand's largest buffered body, `search_service.h`);
  bodies and blobs are payloads, streamed, so the bound never caps a document.
- R5: `forward_write` and `get` relay the HTTP request itself (`Relayed`/`Answer`), so the
  serving node runs the handler a local request runs and `hops` carries D8's bound.
- R6: payload bytes that arrive before a handler sets its sink stay unconsumed, holding the
  caller's credit instead of extra memory.

- R1: the shard RPC carries its own version in every call's header (u16, the range `[1, 1]` now)
  instead of riding the lane's hello version (`Link::rpc`), which selects the lane's frame magic
  and is consensus's. A call outside the server's range is answered `version_refused` with the
  server's range, which the client names `PeerVersionRefused`.
- R2: method ids are `0x58530000 + n` ("XS"), so other users of the same host transport
  (consensus's own methods, Detent's fetch) never collide with Xapiand's.
- R7: completion is pinned in Xapiand too (d8b538c67, newer than strata's e49f288): journal 9e11713ed
  needs it, and its `completion::task` needs `COMPLETION_TASK` on before strata makes completion
  available, so the root sets it. journal is declared with no Xapiand include site, so
  `harness/pins_check.py` A1 now also lists journal (varint was already listed); the lead may
  prefer journal declared by strata at its next pin and the declaration dropped then.
- R8: `tests/cluster/CMakeLists.txt` drops the root's `MSGPACK_EXCEPTION_HEADER` and
  `RAPIDJSON_PARSE_DEFAULT_FLAGS` definitions in its directory, so the cluster code builds against
  `msgpack::msgpack` exactly as the library ships it (the build that was green standalone); linking
  `XAPIAND_OBJ` instead would pull the whole server into a decoder fuzz target.
- R9: the fuzz target adds `-fno-sanitize-recover=all` to the other targets' flags, so a UBSan
  report stops the run and leaves a crash file. Its oracle: a decoder returns a value whose
  re-encoding decodes to the same value, or throws `Malformed` (MsgPack-holding messages are
  re-decoded only: NaN never equals itself).
- R10: the hour is three 25-minute runs (75 minutes, seeds 1 to 3) behind a 60-second smoke: a
  light fuzz job is capped at 30 minutes including the run.
- Lead (2026-12-09): round 74's chain was submitted with `--slot xapiand-cluster-r72` as one quoted word, so ten jobs ran it as a command (exit 127): 261209-003249-d42372, -003250-6a73b6, -003252-a14140, -003254-fa47e4, -003255-9519db, -003257-e12721, -003259-b02894, -003300-6897c7, -003301-0ada6b, -003302-3fd52c, -003305-d2e2d3. Resubmitted with the same arguments: build 261209-004119-4dfc69; A3 004120-92a803; A2 routing 004122-b878f6, multishard 004123-cdb740, schema 004124-c1ff28, crash loop 004125-df8316; A6 004127-b534ff; A12 004128-387dd3; A15 ready_term 004129-ea6894, commit row 004130-38e6be, ready-point-once fails-without 004132-e6c909. Gates cluster 34aef5 and no-walk 0d1f85 passed at 33a804a4b; commit-row fails-without a004bb FAILs 6 of 12 checks as required.
  The ready-point-once fails-without 004132-e6c909 was skipped (it ran after the old failed ids); resubmitted as 261209-005806-0d8585. Round 74's chain at the resubmission: all 10 passed (build 4dfc69, A3 92a803, routing b878f6, multishard cdb740, schema c1ff28, crash loop of 20 df8316, A6 b534ff, A12 387dd3, ready_term ea6894, commit row 38e6be).
