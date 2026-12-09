# cluster--parity-views: journal

State: waiting on jobs 261209-024102-44d184 (iteration 5, a probe at Xapiand:0f78b2892; a 158-step rebuild, ~30 min); stopped at the context budget, Next is precise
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

Round 2 (2026-12-09, contributor parity-views, second session):
- Iteration 4 read (261209-021958-b1c86e at Xapiand:1f7e84bad, logs ~/.scratch/xapiand/cluster-pv/it4): builds;
  ctest (index_delete, cluster_search_*) OK, multishard OK, fanout OK. views: every view equals solo's but
  `GET /pa/d3:info` (404 "No such database: pa/.__2" at all 3 nodes) and F4 (30.01 s, "network: shard rpc:
  expired"). delete: d52 and d1 pass whole; d5 FAIL once: after the re-create a write at node1 answers 500 "would
  found group 6, which the journal already holds with no marker here" (iteration 3 passed this step: a race). The
  run kept no node logs; iteration 5 keeps them (CLUSTER_PROCESS_KEEP, copied to its out dir on a failure).
- F1's last view: `get_term_statistics` sums every shard through the statistics round (`cluster::statistics`, factored
  out of `search`; `fan_out_statistics`), `rebuild_top` reads ?nearest/?fuzzy's top hits from the fan-out's hit
  documents, and `rebuild_document` reads a liked id by a key search (src/database/handler.cc, src/more_like_this.cc,
  src/cluster/search.*, search_host.cc, fan_out.h). Test rows: views' nearest, fuzzy and more_like_this at every node
  vs solo.
- F4 root cause, by code: `Node` built its `ShardMap` with an empty `up` predicate (src/cluster/node.cc:223), so
  `ShardMap::up` was always true and search.cc's down-slot check never fired. Fix: the shard map's `up` is the
  router's reachability (`hints_.reachable`), the same view `route_write` uses.
- F3: `route_stream` (src/cluster/write_route.*): one forward_write call of the body's length, chunks pushed as the
  HTTP view reads them, waiting above 1 MiB queued; the serving node's `StreamedBody` pauses the call's sink above
  4 MiB unread and `HttpRelay::serve_stream` feeds the view's BodyStream. `routed_elsewhere` routes a streamed body
  (StreamReader). Node/Server `route_stream`. Test: parity `blob` (20 MiB at every node, 5-shard and a 1-shard index
  two nodes lack, read back by digest everywhere).
- F6: settle_merges under an open group checkpoints the group instead of the bare commit; commit_blocking's group
  branch schedules the group commit for merge output alone. Test: tests/test_pool.cc
  `test_a_groups_merge_output_syncs_through_its_checkpoint`.
- S8: `PoolShards` answers "does not hold" for a missing shard too (deleted). Test:
  tests/cluster/test_cluster_parity_parts.cc (`cluster_parity_parts`): one node, stats asks at the right
  group/incarnation (3 docs), another incarnation, another group, after DELETE (and nothing created), after a
  re-create (new group; the old ask refused, the new one counts 1).
- Registered: cluster_parity_{views,delete,blob} and cluster_parity_parts (tests/cluster/CMakeLists.txt).

## Next

1. Iteration 5 (261209-024102-44d184, probe, slot xapiand-cluster-pv, ~/.scratch/xapiand/cluster-pv/iter.sh, logs it5): read it; fix what
   fails; root-cause d5's refound with its kept node logs (suspect: a `drops_` entry consumed by an open after the
   re-create founded the path, so `drop_files` moved the new replica's files; check node1's log around the write).
2. Mutants (~/.scratch/xapiand/cluster-pv/mutant.sh REPO BASE REF FILE SED MSG, refs mutant/xapiand/cluster-pv-*):
   F1 `get_term_statistics`' fan-out branch off; F2 record first, no relays; F3 `routed_elsewhere` refuses a stream
   again; F5 the view's DB_WRITABLE dropped; F6 settle_merges' bare commit back; S8 the group check removed.
   sed -E specs (each on the evidence head; each must print a FAIL line):
   F1 src/database/handler.cc `/^DatabaseHandler::get_term_statistics/,/^}/s/fan_out_server\(endpoints\)\)/static_cast<cluster::Server*>(nullptr))/` -> parity views
   F2 src/database/index_delete.cc `s/found = co_await drop_elsewhere\(intent.path\);/found = false;/` -> parity delete
   F3 src/server/search_views.cc `s/if \(!shard \|\| hreq == nullptr \|\| relayed\(\*hreq\)\) \{/if (!shard || hreq == nullptr || relayed(*hreq) || hreq->body_stream != nullptr) {/` -> parity blob
   F5 src/server/search_views.cc `/^write_metadata_view\(Request/,/^}/s/DB_OPEN \| DB_WRITABLE \| /DB_OPEN | /` -> parity views
   F6 src/database/shard.cc `s/if \(unsynced && !group_\) \{/if (unsynced) {/; s/if \(unsynced && group_\) \{/if (false) {/` -> xapiand_test_pool test_a_groups_merge_output
   S8 src/cluster/search_host.cc `s/if \(group == nullptr \|\| group->marker.group != part.group \|\| group->marker.incarnation != part.incarnation\) \{/if (group == nullptr) {/` -> cluster_parity_parts
3. Evidence round once (State ready for review first): build + every test in one job or `--fresh` per job; mutants
   `--fails-without`.

## Messages

- Lead's S8 item (given mid-round, no msg id in `campaign brief`): built, Xapiand:884e4b423; its test is tests/cluster/test_cluster_parity_parts.cc (round 2).
- msg-16 (lead, the replicas clamp): addressed to the quest's S7 contributor on the quest branch, not this task;
  nothing changed here.

## Blocked on

- (none) The lead's widening answered the CMake registration, F3's files and F6's test file. Two files outside this
  task's set but inside the quest's: src/cluster/node.h (Node::route_stream's declaration, beside node.cc) and
  docs/mechanisms/shard-groups.md (the streamed write in "Write routing"). Lead: add them to the task's set, or say
  where they go instead.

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
6. Term statistics with a shard no replica answered fail the view with 503 rather than weigh over part of the index.
7. Liveness for searches is the router's reachability (suspect counts as unreachable, as for writes): one view of
   which nodes answer, not a second one from the directory.
8. A streamed write goes once: not_leader, never-ran or no quorum answers 503 Retry-After (hint learned); the
   receiving node reads the body to its end whatever the answer. Deadline: the attempt plus 1 s per MiB.
