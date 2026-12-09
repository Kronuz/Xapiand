# cluster--parity-views: journal

State: waiting on jobs 261209-021958-b1c86e (iteration 4); stopped at the context budget, Next is precise
Quest: .campaign/xapiand/quests/cluster.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

2026-12-09 (contributor parity-views, round 1): the correctness review's blockers (reviews/cluster-correctness.md
at Xapiand:f44466cea).

View table (F1), written before the code. "Recorded" = `resolve_index_endpoints` returned the root's record (an
open cluster); with no record every view keeps today's local path. "Per shard" = one relayed request per shard k,
`relay.group` = the record's group k, through `Server::route` (a read: in place at a holder, else the leader; a
write: the leader) or, when route answers "served here", `HttpRelay::serve` in process: restore_routed's loop,
factored out as `relay_shard` and reused. The serving node sees `relayed_group` and sets
`DatabaseHandler::routed_shard` to that shard (no second fan-out); the handler then touches that shard only.

| View | Reaches shards | Merge at the receiving node |
|---|---|---|
| `GET /i/:info` | per shard, read | `DatabaseHandler::merge_database_info` over the shards' single-shard infos (the one merge the local multi-shard path also runs): counts summed, last id unsharded, bounds and positions as today |
| `GET /i/id:info` | the document's shard (`document_shard` + `routed_elsewhere`, as GET /i/id) | none |
| `HEAD /i/` | the root's record: present is 200 | none |
| `COMMIT /i/` | per shard, write (its leader) | 200 when every shard answered 2xx, else the first failure's status and message |
| `DUMP /i/` | per shard, read | the shards' arrays concatenated in shard order (the local dump's order) |
| `DUMP /i/id` | the document's shard, as GET /i/id | none |
| `CHECK /i/` | per shard, read | the shards' `errors` maps joined (keys are shard paths) |
| `GET /i/:key`, `GET /i/:` | the index shard (the first), read | none: metadata lives in the first shard of a recorded index |
| `PUT /i/:key` | the index shard's leader, writable (F5) | none |

F2, defined before the code (DELETE /i/ of a recorded index):
- Who removes replicas: the receiving node (the coordinator) relays `DELETE /i/` (forward_write, `Server::ask` to a
  named node) to every other node the record names in any shard; each runs the local half of `index_delete::run`
  (gate, intent, drop of the replicas it holds, settings documents, cache forget) and never touches the record. The
  coordinator runs the same local half. "Not found" counts as done everywhere.
- Ordering: every replica is dropped before the root erases the record (D7's order, record last), then the
  coordinator's settings, caches and intent. A re-create after the 204 finds no record and no replica at the path,
  so it founds fresh groups.
- A node down (directory `down`, or its ask fails or passes 30 s): the delete answers 503 with Retry-After naming
  the node; the record stays, so the index is still listed and the retry, once the node is back, finishes it (the
  dropped replicas answer not found). The deleted documents never come back: a replica is gone only once dropped,
  and the record (what routes to it) goes only after all are.
- Not built here, D7's full shape: a `drop` entry through each group and the root's pending leaves (a member down
  at a 3-copy group would then not stop the delete). Window left: a write relayed to a node after its drop and
  before the record goes refounds an empty replica of the old group, which then stays unclaimed (B43); the record
  goes milliseconds later. Named as a limit in docs/mechanisms/index-delete.md.

Built (Xapiand:65cf2a6c6, not compiled before the iteration): `relay_shard` (restore_routed's loop, shared),
`fan_part`, `fan_view` and the views per the table (src/server/search_views.cc); `routed_shard` limits
`get_database_info`, `dump_documents`, `check` and metadata to its shard, and `merge_database_info` is the one merge
(src/database/handler.*); `index_delete::run(..., coordinator)` with `drop_elsewhere` (forward_write `DELETE /i/` to
each other node of the record, `Server::up` first), local drops, then `DatabasePool::drop_record` (record last;
`drop` is local then record) (src/database/index_delete.*, pool.*); F4: a slot whose first replica in
`replica_order` is down and not self fails at once, "node down" (src/cluster/search.cc). Docs:
distributed-search.md "Index views" and "Failures", index-delete.md "Every node's replicas, then the record".
Test tests/cluster/test_cluster_parity.py: `views` (F1 every view at every node vs solo by value on pa 5x1 and p1
1x1, F5 metadata PUT at a node lacking `.__1` then GET everywhere and the node alive, F4 count under 3 s with
node3 killed) and `delete` (F2 on d5 5x1, d52 5x2, d1 1x1: 404 everywhere, no directory left, re-create within
10 s, count 0, a write counts 1, d3 404).
Iteration 1: 261209-014301-16e070 cancelled before it started (the S8 commit moved the head). Iteration 2:
261209-015405-a4a7c0 at Xapiand:884e4b423 (slot xapiand-cluster-pv; ~/.scratch/xapiand/cluster-pv/iter.sh, logs
it2): failed to compile, index_delete.cc:406 `co_await` in a catch handler; fixed at the next commit.
Iteration 3: 261209-020239-328efc (logs ~/.scratch/xapiand/cluster-pv/it3) at Xapiand:the -k 0 head: builds.
  views: every index view on pa (5x1) and p1 (1x1) at every node equals solo's (info, HEAD, COMMIT, CHECK, DUMP,
  DUMP /i/id), F5 metadata PUT at a node lacking `.__1` and GET everywhere pass; FAIL (a) `GET /pa/d3:info` 404 "No
  such database: pa/.__2" at all 3 nodes, and (b) F4: the count still took 30.01 s with node3 killed.
  delete: d5, d52, d1: every replica directory gone, re-create within 10 s, counts 0 then 1, d3 404 all pass; FAIL
  only "count answers 404": every node answers 200 total 0 (the test assumed 404; it now compares with solo).
  ctest: test_index_delete `test_a_power_cut_at_each_marker_step_keeps_the_marker_first` FAIL :1732 (group 42
  refounded): a cut between the local drop and the record left the record, and the retry's `pool.drop` threw
  not_found before the record. Fixed (pool.drop erases the record whatever the local drop found). multishard and
  fanout passed.
Iteration 4: 261209-021958-b1c86e at the head (logs it4): the pool.drop fix, the doc-info `endpoint` key dropped
from the comparison (it names the node), the delete's count compared with solo's.
F5 at master: 261209-014320-b7ad19 shows it: "Assertion failed: (is_writable()), function set_metadata, file
shard.cc, line 1597" on one node at Xapiand:50f2af3ed (master), so it is pre-existing; fixed here.

Lead's S8 item (security re-check, given during this round): built at Xapiand:884e4b423
(src/cluster/search_host.cc `PoolShards`). (1) A part opens with `DB_OPEN | (asker's flags & DB_LINEARIZABLE)`: never
writable or creating; a linearizable read stays one (`engine_for_read`'s `caught_up` is a read). (2) After the pin,
the replica's marker must name the part's group and incarnation, else the part drops the pin and answers null, so
`held()` raises "does not hold group G at incarnation I" and the coordinator moves to the next replica. Its test:
Blocked on (below).
F5 at master: 261209-014320-b7ad19 (slot xapiand-master-f5, ~/.scratch/xapiand/cluster-pv/f5_master.py: one
node, PUT /fm/:probe_key, alive after).

F5: `write_metadata_view` opens without `DB_WRITABLE`; `Shard::set_metadata` asserts `is_writable()`. Master has
the same view flags and assert (master's search_views.cc write_metadata_view `DB_OPEN`, shard.cc:1597); a job at
master's commit shows it (Evidence).

## Next

1. Read iteration 4 (261209-021958-b1c86e, logs ~/.scratch/xapiand/cluster-pv/it4).
2. `GET /i/id:info` at the document's holder: `get_document_info` calls `mlt::document_terms` ->
   `DatabaseHandler::get_term_statistics`, which pins every shard (handler.cc ~2344) for whole-index df/cf, so a
   holder lacking a shard answers 404. Same class: `_similar`/more_like_this (more_like_this.cc:75, :361) at any
   node lacking a shard. Fix: when the index is recorded, gather term statistics through the shard RPC's `stats`
   part (search_host's statistics round, the one search uses) instead of local pins; one test row exists (views).
3. F4: root-cause why the slot was not failed at once: check `Server::up(3)` after the SIGKILL (does the directory
   mark node3 `down`, or only `suspect`, within 40 s; A4 says down within 2 s), e.g. log `map.up` in a probe run
   with CLUSTER_PROCESS_ARGS=-vvv. The fix's place is search.cc's slot set-up (built).
4. Mutants (home repo refs, ~/.scratch/xapiand/cluster-pv/mutant.sh REPO BASE REF FILE SED MSG mutant/xapiand/cluster-pv-*): F1 fan-out off (views go local), F2 record first and no
   relays, F5 the view's DB_WRITABLE dropped, F4 the down-slot check removed; each must print a FAIL line.
5. Evidence round: State ready for review, then the parity cases `--for` the review's findings and the mutants
   `--fails-without`; existing suites (multishard, fanout, routing, index_delete) once. S8's mutant: the group
   check removed (needs the parts test, Blocked on).

## Messages

- Lead's S8 item (given mid-round, no msg id in `campaign brief`): built, Xapiand:884e4b423; test blocked (below).
- msg-16 (lead, the replicas clamp): addressed to the quest's S7 contributor on the quest branch, not this task;
  nothing changed here.

## Blocked on

- Lead: register the cases in tests/cluster/CMakeLists.txt (outside this task's file set), e.g. a
  `foreach(c views delete)` adding `cluster_parity_${c}` as `Python3::Interpreter test_cluster_parity.py
  $<TARGET_FILE:${PROJECT_NAME}> ${c}`, TIMEOUT 300. Until then the jobs run the script directly.
- F3 (streamed PUT past 16 MiB at a non-holder): needs files outside this task's set. Routing a stream needs
  forward_write to accept a streamed payload (src/cluster/write_route.cc `serve_forward_write` buffers to 16 MiB and
  refuses past it; `LocalWrites::serve` and `Server::route` take a buffered `std::string`), node.cc/server.* to
  route a stream, and HttpRelay to hand the stream to the view as `body_stream`. A redirect before the body needs
  the leader's HTTP address, which `ServerMember` does not carry (src/cluster/server.h). Options: (a) stream through
  forward_write (write_route.*, node.cc, server.*, http_relay.*; recommended: v0.4.0 parity, no client change);
  (b) 307 to the leader's HTTP address (membership's keepalive `http` into `ServerMember`); (c) owner defers past
  the release with a Decisions row, and the view reads and discards the body before a 503 naming the deferral so no
  pipe breaks. Recommend (a), as its own task with write_route.* and node.cc/server.* in its set.
- S8's test (lead asked for one that fails without it): a stale map cannot be made from HTTP. The coordinator's
  map is the root's, dropped on each root change, so a stale ask needs a node that missed the change, which a
  SIGSTOP across delete and re-create only makes as a race; and a same-path, same-shard-count replica answers the
  new index's documents, which equal the right answer by value. A failing-without test needs either (a) a
  pool-backed part test (a `PoolShards` ask naming group G at a path holding G'), in tests/cluster/test_search.cc
  or a new tests/cluster/test_cluster_parity_parts.cc with the pool fixture of tests/test_pool.cc, or (b) a seam in
  src/cluster/shard_map.cc that freezes a node's cache. Recommend (a) as tests/cluster/test_cluster_parity_parts.cc
  (in this set by its glob) once the lead registers it in tests/cluster/CMakeLists.txt; I did not build it this
  round (context budget).
- F6: by code, settle_merges is the wrong one. Round 74's rule (2): a bare `index_->commit()` under an open group
  commits applied entries a follower's group holds uncommitted. `settle_merges` (shard.cc:678-691) makes that bare
  commit on the group's chore at any replica, and a follower's applies set only `core.pending` (N1), so it commits
  them outside the group's checkpoint. Fix: under an open group, `settle_merges` syncs merge output through the
  group's checkpoint, and `commit_blocking`'s open-group branch schedules the group commit when only merge output is
  unsynced (so S14 still demotes and closes). Its test is a group-host variant of
  `test_the_sweeps_close_syncs_a_merges_output`, in tests/test_pool.cc, outside this task's set: add
  tests/test_pool.cc and src/database/shard.* (already) to a task's set, and I or the next contributor builds it.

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

1. A recorded index's metadata lives in its first shard (reads and writes route there); solo keeps writing every
   shard. Reads by key answer the same; `GET /i/:` (all keys) differs, since solo's shards also hold the schema.
2. HEAD /i/ in an open cluster answers from the root's record (no shard opened).
3. merge_database_info recovers each shard's total length as round(av_length x doc_count); the local multi-shard
   path uses the same merge, so a node and the cluster answer alike.
4. The cluster delete requires every replica node to answer (record last); D7's group drop entry and pending
   leaves stay for later (index-delete.md, Limits).
5. S8: a part keeps the asker's DB_LINEARIZABLE (a read) and drops every other flag.
