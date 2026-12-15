# cluster: journal

State: ready for review: round 87 (N22) at Xapiand:0e4476988 (leaves log engine::Error; root reads take no lock; root lookups retry within 6 s); compiled and the new cases passed locally; chain queued (Doing 87).
Quest: .campaign/xapiand/quests/cluster.md (the lead's; never edit it)

## Doing

2026-12-14 (87, contributor 87: round 86's parity job 261214-211540-940d7b failed delete_writers and delete_down).
- Lead's hypothesis (root()'s try-lock fails under writers, contention read as unknown): refuted for these failures.
  libc++'s `try_lock_shared` fails only once a writer has entered; the swap's exclusive hold is taken only by
  `open_port` (the first token, before the joins) and `unreadable` (the stop); no stop line precedes either 503 in the
  node logs (stops at 21:50:59 and 21:52:04, the 503s at ~21:50:29 and 21:50:41). Root causes, from the log and the
  crash reports (~/Library/Logs/DiagnosticReports/xapiand-2026-12-14-215145{,.000}.ips):
  1. engine::Error is deliberately no std::exception. `unanswered()` raises it; `nudge`'s inline self-leave and
     `met`'s detached leave caught `std::exception` only. delete_writers: node2's tombstone committed, its own leave's
     ack read the root unknown, the throw escaped the DELETE (503 "the leave's ack" after the commit), and node1's
     and node2's `met` leaves terminated their processes (both SIGABRT at 21:50:34.85 in a detached coroutine on
     Xapiand:MAIN: `run_then`'s done calls std::terminate): "0 of 26 acked", connection refused.
  2. A root lookup was one ask of the leader membership names, at most 2 s, one redirect. Under the job's load
     (every node logs "this node up -> suspect -> down" at 21:50:20-41: loops stalled; the run took 3-5x round 84's
     times) a stalled or moved leader answered nothing: delete_down's DELETE read unknown at exactly 2.0 s, with
     8 s of its budget left. Not a regression of round 86's code; round 84 passed under lighter load.
- Fixes (Xapiand:0e4476988):
  1. The class "a leave or detached task that catches std::exception only, missing engine::Error": nudge's
     self-leave, met's detached leave, the start's reconcile leaves (index_delete.cc, `failure_text()`), and
     `DatabasePool::wake_index` (a detached task; pin_request raises engine::Error). The DELETE whose tombstone
     committed answers 204; its own leave is logged and finishes at the next start or request.
  2. `ShardMap::lookup` asks again within `lookup_budget` (6 s, each ask at most 2 s, backoff 100 ms doubling to
     1 s) while no leader is known or an ask failed: a read (record, paths, tombstones) always, a write (create, drop,
     attributes) only when the root certainly did not take it (expired, not_connected, not_processed, overloaded,
     not_leader), never after a timeout. No transport (no client) answers unknown at once. shard-groups.md says so.
  3. root() takes no lock on a request's path: `readable` is now the published `Node*` (set at start_node, cleared
     under the swap's exclusive hold), and own/open is that node's `closed()`. Unknown means only that no node's root
     is read here. The keep path (at_node, chores) still waits for the shared hold.
- Every try-lock or timed lock feeding root state, and what it does on contention now:
  | Site | Before | Now |
  |---|---|---|
  | `root()` without keep (serving, shards, record, read, tombstones, replace_attributes, place_index, route, ask, up) | try_lock_shared; failure answered unknown | no lock: reads the published node; contention cannot answer unknown |
  | `root(&keep)` (`at_node`: record_index, read_index, drop_index, index_paths) | waits for the shared hold | the same (chores only; allowlist row 107) |
  | `unreadable()` (quiesce, unbind), `open_port` | exclusive hold, waits | the same; they clear `readable` under it |
  | `ShardMap::lookup`'s ask (2 s deadline) | one ask; its timeout answered unknown | asked again within 6 s as above |
  | `ShardMap::record` etc. `future.wait_for(wait)` (10 s, chores) | timeout answers nullopt | the same (its lookup ends by 6 s) |
  The stop path: `Server::quiesce`/`unbind` take the exclusive hold and clear `readable` (open node at quiesce, the
  closed node's at unbind); a request during it reads the published state, never the lock. `at_node` waits.
  Not fixed, noted: a request-path reader uses the node pointer after root() returns, as before (the try-lock was
  released at return too); `open_port` destroys the closed node under the hold, so a request racing the first token
  create may use it: pre-existing, unchanged.
- Tests: test_index_delete_node `test_a_leave_the_root_does_not_answer_ends_logged` (open cluster of one; the
  "acking" step quiesces the server, so the ack reads unknown: the DELETE answers 204, and `met`'s detached leave
  ends logged, the process alive) and `test_a_root_read_under_the_swap_hold_answers_the_root` (closed cluster of
  one: under `Server::exclusive_for_test`, a test-only seam, read/record/shards answer closed and tombstones empty);
  parity `delete_leader_down` (the root leader killed, a DELETE at once at another node: 204 within 10 s).
- Fails-without: delete_writers and delete_down cannot fail deterministically at 4705e7458 (they failed under load
  only; round 84's code passed them). The deterministic ones, on local mutant branches (never pushed):
  `mutant/xapiand/cluster-r87-tests-at-4705e7458` (Xapiand:28f5d4f79: round 87's tests and the seam at round 86's
  code) must FAIL the two node cases and delete_leader_down; `mutant/xapiand/cluster-r87-contention-unknown`
  (Xapiand:ff75fcb2c: the request path try-locks, contention answers unknown) must FAIL the swap-hold case.
- Messages (answered in cluster.history.md, restated for the brief): msg-6 nothing builds against D173 here; msg-7
  consensus pinned at 6f7d92d (history 2628), the lead's current ruling keeps cluster's consensus pin; msg-10 every
  suite job of mine builds in its slot (rerun keeps each spec); msg-11 system pinned at 92a6595 (Xapiand:8f6b55e11);
  msg-12 'Whom a node asks' built (R68); msg-13 option (a) recorded; msg-14 round 53 answered (history 1567, 2492).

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
- Rounds 84 and earlier: .campaign/xapiand/journal/cluster.history.md.

## Next

- Round 87: the lead launches the seventh correctness re-check (closure of the root-state class first, per the converge decision in the quest file).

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
