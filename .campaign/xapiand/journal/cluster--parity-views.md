# cluster--parity-views: journal

State: waiting on jobs 261209-043229-9238d0 261209-043230-aaef19 261209-043231-994a3b 261209-043232-618dff 261209-043234-28de18 261209-043235-ece945 261209-043236-4f86af 261209-043237-302dc1 261209-043239-dc10a6 261209-043240-72f33a 261209-043241-0d097f 261209-043242-84fcad 261209-043243-3a1130 261209-043245-d8e9f5 (round 5's evidence round at Xapiand:b06e58892)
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

Round 3 (2026-12-09, contributor parity-views, third session), iteration 5 read (261209-024102-44d184 at
Xapiand:0f78b2892, logs ~/.scratch/xapiand/cluster-pv/it5):
- d5's refound, root-caused from the kept logs: the failing open's path is `d5`, not `d5/.__1`, and group 6 is the
  re-create's first group (groups are the root's counter: d5 had 1-5), so no deleted group outlived the delete. The
  chain: node3's cached record and `placed_` for d5 were still the deleted incarnation's when the re-create came (a
  follower's caches drop only when the root's change reaches it), so its create answered "placed" without recording and
  relayed the index view to the old group 1's leader, node1. Node1 (the root's leader) had no record, but its own
  `placed_` still held d5 (the leader never hears its own root changes, and only the deleting node forgets), so it did
  not place either, resolved 5 local shard paths and opened them: `found("d5/.__1")` called `record_index`, which
  RECORDED d5 as a one-shard index (group 6, node1 its voter) and founded group 6 at `d5/.__1`; `.__2..5` got LOCAL
  groups. Then every write resolved the one-shard record to path `d5`, whose found named group 6, which the journal
  held at `.__1`: "held". Three defects, each fixed:
  1. A shard path's found recorded a one-shard index (pool.cc `found`): a `.__N` path now only reads the record
     (`read_index`), and a path the placed record has no shard at founds nothing (plain path of a sharded index,
     `.__N` past its shards). Test: tests/test_pool.cc `test_an_open_founds_only_what_the_record_names`.
  2. The leader's `placed_` never invalidates (shard_map.cc `place`): the leader no longer consults it (as `cache_`).
     Test: parity delete re-creates d52 at node1, the leader, and `create()` checks the placement (root groups,
     copies) of every re-create.
  3. A relayed request named a group the serving node's record lacked, and was served by local resolution and placed
     again (search_views.cc): a relay with a group never places (`creates` off), and `relayed_shard` (one place, it
     replaces `fan_part` and document_shard's copy) refuses a group the record here lacks, record or none, 503.
     Test: tests/cluster/test_cluster_parity_parts.cc `stale_relays_create_nothing`.
- route_bounds: since 0f78b2892 `serve_forward_write` streams any call past the buffered bound, so a buffered write
  past it reaches `serve_stream` instead of 413. The receiver cannot tell a stream from an oversized buffered write
  without the sender saying so: Blocked on. The streamed bound itself is decided (Ruling 10) and built:
  write_document_view refuses a streamed body past STORED_UPLOAD_LIMIT at the receiving node before it routes a byte
  (it was checked only at the serving node, after the receiver read the whole body). Test: parity blob, a PUT
  declaring 4 GiB answers 413 at every node as at solo.
- pool F6 (2 of 10): the group's checkpoint is a no-op when nothing was applied past the last published bundle
  (strata group.hh `checkpoint_work`: "Nothing applied past the last bundle"), so a merge finished after the last
  commit stayed unsynced. Rule (Ruling 9): the output commits alone only at the head the group last published
  (`group.applied() <= checkpointed`, in the group's chore, where no apply runs); with entries applied past it, the
  group's checkpoint publishes them and commits the output with them. Test rewritten for both cases.
- cluster_parity_parts SIGUSR2: a logged error collects the threads' stacks with SIGUSR2, and the test installed no
  handler (main() does; every other in-process node test installs it). Installed.
- Not changed: docs/mechanisms/index-registry-on-catalog.md (outside the set) still says settle_merges commits the
  output; the rule above belongs there.

Round 4 (2026-12-09, contributor parity-views, fourth session):
- Lead's ruling on route_bounds: option (a); src/cluster/rpc_methods.* and tests/cluster/test_route.cc joined the set.
  Built: `Relayed::streamed` ("n", the body's length when it streams, 0 buffered; rpc_methods.*); `forward_stream`
  declares it; `serve_forward_write` streams only a declared call, refuses a declared length the call's own
  contradicts (bad_request), and refuses a buffered call whose known length passes `body_bytes` too_large at once
  (no buffering first); the stored-blob bound stays the view's (write_document_view, Content-Length = the declared
  length). test_route `bounds`: the 413 case, a 4096-byte body streamed through 1 KiB-bound nodes reaching the
  leader's `serve_stream` whole (201, "node 2 streamed 4096 bytes", serve() untouched), and a mismatched declaration
  refused bad_request. Doc: shard-groups.md "Write routing". Not changed (outside the set): shard-rpc.md's Messages
  table still lists Relayed without the streamed length.
- Iteration 9 read (261209-034349-f4bad4 at Xapiand:e65094b1f, logs it9): everything passes: 23 of 23 ctest
  (index_delete, index_delete_http, index_delete_node, cluster_search_*, cluster_route_*, cluster_rpc_methods_*,
  cluster_parity_parts, test_pool, test_replica_list, test_shard_group), parity views, delete, blob, both pool cases,
  multishard, fanout, and the foreign race three times (failures 0 each).
- Iteration 8 read (261209-033131-b57f1a at Xapiand:837a6c1ee, logs it8): all pass (route bounds, test_pool whole,
  parity, parts, multishard, fanout, rpc_methods) but test_index_delete_http's foreign race, now 3 of 10 races with one
  503 write each (the deletes 204, the index whole). Probes: 261209-033818-cc9601 (the node's whole log, fsp1) and
  261209-033947-d2feb8 (at probe/xapiand/cluster-pv-fs = Xapiand:8d001d258, placement and found diagnostics, fsp2).
  Root cause, from fsp2: the first write after the delete loads the foreign schema (load_shared) with the write's
  flags, DB_CREATE_OR_OPEN | DB_WRITABLE, after a resolve that never places (a read); its open founds `fs0/.__4`,
  whose record is gone, and fails 503; the saves that place concurrently join that one open in flight (the pool's
  one-flight open) and fail with it. A load is a read: it now opens without creating (DB_OPEN, the write's other
  flags kept, the gate unchanged), so a missing index answers not_found, which the schema code already handles by
  saving (and the save places). In a closed cluster `Server::shards` answers nothing (`serving()` skips a closed
  node), so the views resolve by settings and placement alone records.
- Iteration 7 read (261209-032303-38dbb9 at Xapiand:e10914900, logs it7): route bounds (streamed case included),
  rpc_methods, parity views/delete/blob, multishard, fanout, parts and the rest pass. FAIL: test_index_delete_http's
  foreign race (expected: its fix, schemas_lru creates, landed after it, at Xapiand:215659007) and test_pool F6's
  second case (:2904 checkpoints 0, :2906). Cause: strata's `merge_output_unsynced()` is false whenever anything was
  applied since the index's last commit (index.hh:865, "with nothing else uncommitted"), so after the test's add
  settle_merges rightly owes nothing; the entry's own checkpoint (the index is modified) syncs the output. The test's
  second case now checks that: settle_merges commits nothing (no checkpoint, revision unchanged, still modified),
  then the commit's group checkpoint publishes the entry and leaves no output unsynced, checkpointed == applied.
- Iteration 6 read (261209-031546-c57d73 at Xapiand:6f4c886d9, logs ~/.scratch/xapiand/cluster-pv/it6): builds;
  parity views, delete (d5, d52, d1 whole: the stale-placement fix holds) and blob pass; cluster_parity_parts,
  cluster_search_*, cluster_route_* but bounds, test_index_delete, test_index_delete_node, test_replica_list,
  test_shard_group, `test_an_open_founds_only_what_the_record_names`, multishard and fanout pass. FAIL:
  1. cluster_route_bounds :363 (expected: built above).
  2. test_pool `test_a_groups_merge_output_syncs_through_its_checkpoint`: version_conflict, the test's second merge
     re-added keys K0.. that the first made (under a group an add is versioned). Fixed in the test: `make_a_merge`
     takes a key prefix, the second round uses "M". The suite's later abort is this test's throw leaving its hooks
     (`schedule_group_commit`, `on_checkpoint`) bound to dead locals.
  3. test_index_delete_http "foreign-schema writers racing a DELETE" (10 of 10): every write 503 "The root holds no
     record of index 'fs4', which its shard 'fs4/.__4' needs". Cause: round 3's found fix (a shard path only reads
     the record) is right, and the foreign schema save (schemas_lru.cc save_shared) creates its index without placing
     it (resolve_index_endpoints with creates=false, then DB_CREATE_OR_OPEN on the shard paths); the old found
     recorded such an index as one shard (the d5 defect). Class swept: openers that create a user index
     (DB_CREATE_OR_OPEN) without `creates`: schemas_lru.cc:184 save_shared (this one); :942 load_shared runs only after
     the save's version conflict (the index is placed then); index_resolver_lru.cc and index_delete.cc:443 open
     `.xapiand/indexes` (node-local); search_views and handler.cc:1148 pass creates. Lead ruled option (a)
     (schemas_lru.* joined the set): save_shared resolves with creates=true; round 3's found fix stays.

Round 5 (2026-12-09, contributor parity-views, fifth session): the evidence round at Xapiand:58e6481fc passed
(suite 261209-034904-5e432d; 11 of 13 mutants FAIL) but F2l (261209-034909-098cc2) and F2r (261209-034910-f9ead7)
survived. Both fixes are reachable, so each gets a test (option (a)), not a removal:
- F2l: the parity delete passes at the mutant because its re-create at node1 does not meet a stale `placed_` there
  (node1 coordinated, or did not lead the root, in that run). New unit test tests/cluster/test_cluster_parity_placement.cc
  (`cluster_parity_placement`): a lone root voter's records, a ShardMap at its leader places `d` (record present, so
  placed), the record is dropped as another node's coordinator does (RootRecords::drop_index, the placement RPC's
  drop: this map hears nothing), and a second place must record `d` again with new groups (unfounded: no replica
  answers founds here). At the mutant the second place answers `placed` from `placed_` and no record exists.
- F2r: cluster_parity_parts's stale relay names an index with no record, so at the mutant F2f still refuses it (the
  `.__N` open founds nothing, 503). The guard (search_views.cc resolve_index_endpoints, `(void)relayed_shard`) is
  the only check for the views that never ask the relay's group: document_shard returns 0 for a one-shard index and
  the id's shard for an id (search_views.cc document_shard), and the metadata and database views route by
  `index_shard`. New case `stale_relays_write_nothing`: `ps` created, deleted, created again; relays naming the deleted
  group (PUT /ps/3, DELETE /ps/2, PUT /ps/:stale) answer 503 and nothing is written, deleted or set (GET 404, 200,
  404). At the mutant each is served on the current index.
- Iteration probe 261209-042947-bc04fe at Xapiand:cf4c2ead7 (~/.scratch/xapiand/cluster-pv/probe_f2.sh): both tests
  pass at the head; at F2l in place `cluster_parity_placement` FAILs (:130 placed, :132 no record); at F2r in place
  `cluster_parity_parts` FAILs (each relay answered 204, the document written, the other deleted, the metadata set).

## Next

1. Round 5's evidence round at Xapiand:b06e58892 (State's ids; mutants at refs mutant/xapiand/cluster-pv-* rebuilt on it) (suite: iter9.sh, now with cluster_parity_placement; the 13 mutants rebuilt on
   it, F2l -> `placement`, F2r -> `parts`). Read each: the suite passes, each mutant prints a FAIL line.
2. Then State "ready to merge". A mutant that passes: its test misses the defect; strengthen the test, one round.
3. Mutants (~/.scratch/xapiand/cluster-pv/mutant.sh REPO BASE REF FILE SED MSG, refs mutant/xapiand/cluster-pv-*), sed -E
   on the evidence head, each must print a FAIL line:
   F1 src/database/handler.cc `/^DatabaseHandler::get_term_statistics/,/^}/s/fan_out_server\(endpoints\)\)/static_cast<cluster::Server*>(nullptr))/` -> parity views
   F2 src/database/index_delete.cc `s/found = co_await drop_elsewhere\(intent.path\);/found = false;/` -> parity delete
   F2f src/database/pool.cc `s/if \(placed && \(sharded/if (false \&\& (sharded/` -> xapiand_test_pool test_an_open_founds_only_what_the_record_names
   F2l src/cluster/shard_map.cc `s/if \(!leads\(\) && placed_.contains\(index\)\) \{/if (placed_.contains(index)) {/` -> cluster_parity_placement (round 5; was parity delete)
   F2r src/server/search_views.cc `s/\(void\)relayed_shard\(request, \*recorded\);/;/` -> cluster_parity_parts (stale_relays_write_nothing, round 5)
   F3 src/server/search_views.cc `s/if \(!shard \|\| hreq == nullptr \|\| relayed\(\*hreq\)\) \{/if (!shard || hreq == nullptr || relayed(*hreq) || hreq->body_stream != nullptr) {/` -> parity blob
   F5 src/server/search_views.cc `/^write_metadata_view\(Request/,/^}/s/DB_OPEN \| DB_WRITABLE \| /DB_OPEN | /` -> parity views
   F6 src/database/shard.cc `s/group_->group.applied\(\) <= group_->checkpointed.load\(std::memory_order_acquire\)/false/` -> xapiand_test_pool test_a_groups_merge_output
   S8 src/cluster/search_host.cc `s/if \(group == nullptr \|\| group->marker.group != part.group \|\| group->marker.incarnation != part.incarnation\) \{/if (group == nullptr) {/` -> cluster_parity_parts
   RB src/cluster/write_route.cc `s/if \(request->streamed != 0\) \{/if (request->streamed != 0 || call->payload_total() > body_bytes) {/` -> cluster_route_bounds (:363)
   RBs src/cluster/write_route.cc `s/request\.streamed = length;//` -> cluster_route_bounds (the streamed case)
   FS src/database/schemas_lru.cc `s/&non_strict, true\);/\&non_strict);/` -> test_index_delete_http (foreign-schema race)
   FL src/database/schemas_lru.cc `s/\(read_flags & ~engine::DB_ACTION_MASK\) \| DB_OPEN/read_flags/` -> test_index_delete_http (foreign-schema race)
4. Evidence round once (State ready for review first): build + every test in one job or `--fresh` per job; mutants
   `--fails-without`.

## Messages

- Lead's S8 item (given mid-round, no msg id in `campaign brief`): built, Xapiand:884e4b423; its test is tests/cluster/test_cluster_parity_parts.cc (round 2).
- Lead's widening (this session's prompt): src/cluster/node.* and docs/mechanisms/shard-groups.md are in the set; the
  earlier Blocked on is cleared.
- Lead's ruling on route_bounds (this session's prompt): option (a), rpc_methods.* and test_route.cc in the set;
  built (round 4).
- Lead's ruling on the foreign-schema race (mid-session message): option (a), schemas_lru.* in the set; built.
- msg-16 (lead, the replicas clamp): addressed to the quest's S7 contributor on the quest branch, not this task;
  nothing changed here.

## Blocked on

Nothing.

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A1 | 261209-043229-9238d0 (suite at Xapiand:b06e58892); fails-without: F1 261209-043230-aaef19, F2 261209-043231-994a3b, F2f 261209-043232-618dff, F2l 261209-043234-28de18, F2r 261209-043235-ece945, F3 261209-043236-4f86af, F5 261209-043237-302dc1, F6 261209-043239-dc10a6, FS 261209-043243-3a1130, FL 261209-043245-d8e9f5 |
| A2 | 261209-043229-9238d0; fails-without RB 261209-043241-0d097f |
| A3 | 261209-043229-9238d0; fails-without S8 261209-043240-72f33a |
| A5 | 261209-043229-9238d0; fails-without RBs 261209-043242-84fcad |

Probes (no criterion): iteration 6 261209-031546-c57d73 (failed: route bounds, pool F6 test keys, foreign race; read in
round 4); iteration 7 261209-032303-38dbb9 (failed: foreign race before its fix, F6 test's second case; read in round 4); iteration 8
261209-033131-b57f1a (failed: the foreign race, 3 of 10); probes 261209-033818-cc9601 and 261209-033947-d2feb8 (the
race's root cause); iteration 9 261209-034349-f4bad4 (passed). Round 4's evidence round at Xapiand:58e6481fc: suite 261209-034904-5e432d
passed; F2l 261209-034909-098cc2 and F2r 261209-034910-f9ead7 failed (survived; round 5 adds their tests); round 5's
probe 261209-042947-bc04fe (passed: both tests catch their mutant).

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
9. F6: under an open group a merge's output commits alone only where the group's last checkpoint published everything
   applied (`applied <= checkpointed`, read in the group's chore); otherwise the group's checkpoint commits it with the
   entries. One rule for settle_merges with and without a group (no group: nothing else to publish).
10. The streamed bound is the stored blob's (STORED_UPLOAD_LIMIT), checked where the client's request arrives, before
    routing; the serving node checks it again in the same view. A buffered write keeps the RPC's buffered bound.
11. A shard path never records an index: its create's coordinator does. A plain path still records a one-shard index
    (`record_index`), as before, since that is the shape it names.
12. The leader reads its own records for every placement (a local root read, the kind `shards()` already makes per
    write); `placed_` is a follower's cache only, like `cache_`.
13. A relayed request with a group whose record here lacks it answers 503 (busy), the stale-map refusal the views
    already used, and never places: the sender placed.
14. route_bounds (lead's option (a)): a forward_write streams only when its sender declares the length; a declared
    length the call's own contradicts is bad_request; a buffered call past the bound is refused before buffering.
15. (Lead's ruling, recorded) The foreign schema save is a create: it places its index (creates=true), as every
    creating view does; a shard path's found keeps only reading the record.
16. A foreign schema's load is a read and never creates its index (DB_OPEN with the caller's other flags); its gate
    stays as the caller's flags ask, so a write's load still orders against a delete.
