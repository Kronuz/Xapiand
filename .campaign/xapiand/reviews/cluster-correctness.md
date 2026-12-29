# cluster review: correctness

Commit: Xapiand:f44466cea11eb790bb778c036bbde029c66b5691
Verdict: CHANGES
Date: 2026-12-09

APPROVE: lands as is, at this commit's code, with no blocking finding. CHANGES: lands once each
blocking finding's fix and its test pass the suite at the fixed commit; with only nits, an APPROVE.
REJECT: the approach is wrong; the quest is re-planned.

The branch head moved to Xapiand:8c020ab62 during the review (a master merge and campaign files:
the quest file, state.json, the journal); `src/` and `tests/` are identical to f44466cea, so every
finding holds there. Session: a subagent of the lead, not a session of its own, so it carries no
`xapiand · reviewer cluster correctness` title.

## Evidence I relied on

- The parity checklist (A1): cluster gate 261209-003306-34aef5 and no-walk 261209-003306-0d1f85,
  both passing at Xapiand:33a804a4b, whose code matches the head. The checklist covers documents,
  search, count and aggregations. It runs no index-level view, no delete and no node failure during
  a search, so the findings below sit outside it.
- Fan-out equality (A3): 261209-004120-92a803 (`cluster_search_*` plus `cluster_process_fanout`) and
  its fails-without test, 261209-001215-5780d6 (the drop-shard mutant counts 35 of 40). Its asks
  cover sort, relevance, one window (`_offset` 5, `_limit` 7), partial terms, descending sort, two
  counts and every aggregation kind, each with `_limit` 1000.
- Routing (A2): routing 261209-004122-b878f6, multishard 261209-004123-cdb740, schema rows
  261209-004124-c1ff28, crash loop 261209-004125-df8316.
- The commit row (A15): 261209-004130-38e6be, and its fails-without test 261209-003304-a004bb at the
  bare-commit mutant Xapiand:f8fa29c12 (6 of 12 checks fail).
- I did not rerun any of these. CI at this head is not green (per `campaign brief`: e2e, asan and
  tsan failed, build-test still running). That belongs to the lead and CI; this review does not
  answer for it.

## What I checked myself

Scripts are under `.scratch/xapiand/review-cluster-correctness/` in the home checkout. Every job
ran at f44466cea in slot `review-cluster`, on an ASSERTS RelWithDebInfo build.

- `probe_parity.py`, job 261209-010703-eff8f4. Setup: 3 nodes and a closed cluster of one
  (`solo`), a 5-shard index at one copy with each node lacking some shard, and 40 documents written
  in the same order to both sides. It covers:
  1. Q2's ties and paging: sort by `cat` (10 ties per value) ascending and descending, relevance
     with equal weights, and `*`. From each node, the full order and the pages of 6 concatenated
     must equal solo's.
  2. Every index view from every node against solo.
  3. Metadata, delete and partial failure. These were cut short when node2 aborted (F5).
- `probe_parity2.py`, job 261209-011718-606eba. The same setup, with no views table. It covers:
  1. DELETE at node2, then reads, the shard directories and a re-create.
  2. node3 killed, then count, search and aggregations from node1, with the time to answer.
  3. Metadata, run last.
- `probe_routing.py`, job 261209-011720-ecc178. It covers:
  1. Stored blobs of 1 MiB and of 16 MiB + 4 KiB, PUT at each node and read at every node.
  2. Q3's race: concurrent first writes into a 5-shard index with no schema yet, keyword ids
     `k0..k19` at node1 and numeric ids at node2 and node3. Every acknowledged write must read
     back at every node, and every node's count must equal the acknowledged writes.
- Code read for Q4 and Q5:
  - `ShardEndpoint::commit_blocking` (src/database/shard.cc:533-560), the pool's hooks
    (src/database/pool.cc:828-837) and strata's catalog at the pin
    (strata:85c64fba include/strata/core/catalog_transitions.hh:432-665).
  - `autocommit` and `settle_merges` (shard.cc:678-691, 1897-1925) and the autocommit's stop
    (src/manager.cc:1516-1521).
  - Every proposing path's `ensure_ready` (shard.cc:191-214, 851, 959, 1053, 1225-1334).

Results:

1. Ties and paging. All 24 checks pass: 4 orders × 3 nodes, full order and pages. Hits and their
   order equal one node's.
2. Pattern and list counts. `GET /p*/:count` and `GET /pa,pb/:count` answer 43 at every node, as
   solo does. `GET /pa/` routes and equals solo. `GET /pa/:schema` answers 404 everywhere, as solo
   does.
3. Partial failure. With node3 SIGKILLed, count, search and aggregations from node1 each answer
   200 with `_shards` {total 5, successful 4, failed [{pa, shard 2, node 3, "network: shard rpc:
   expired"}]}, with totals and sums over the 4 live shards. Each takes 30.0 s (F4).
4. Q3's race. node2's numeric ids set `_id` integer first. node1's `k*` ids then answer 400
   "cannot be cast to integer", which is the single-node type conflict. All 40 acknowledged writes
   read back at all 3 nodes, and every node counts 40.
5. Q4. Every close reaches the ordered close:
   1. Shutdown: the hook schedules and returns, then `close_payload` runs, then
      `close_group` -> `group.close_blocking()`.
   2. Replace: the same sequence.
   3. Bound close: refused for that pass, then closed after the autocommit's `commit_group`.

   No scheduled commit is lost. Autocommits stop before the pool (manager.cc:1516-1521), and a
   late autocommit's `pin_chore` uses resident intent, which never reopens a closed index
   (pool.cc:1971-1987).
6. Q5. Every write that proposes, set_metadata included, runs `ensure_ready` (a leader check per
   term) under the turn first. `commit_blocking` no longer takes the turn for an open group. I
   found no path where two threads hold the write lease or a follower writes. The one direct
   engine write with a group open is `do_add_spelling`/`do_remove_spelling` (shard.cc:1079-1105),
   and nothing calls them from HTTP (nit N3).

## Findings

| ID | Blocking | Kind | Finding | Evidence | Fix |
|---|---|---|---|---|---|
| F1 | yes | defect | **Index views answer from local shards only.** On a recorded index, 7 index views fail or answer wrong at every node that lacks one of its shards; Q1's other views route. The code puts the 1-shard default (D142 Q9 (b)) at a non-holder on the same path. Failing views: (1) `GET /i/:info` 404 "No such database: pa/.__2"; (2) `GET /i/id:info` 404 (info_view, src/server/search_views.cc:1428, :1462-1464); (3) `HEAD /i/` 404 (database_exists_view :1488, `reopen()` over every endpoint :1507); (4) `COMMIT /i/` 503 "The root placed 'pa/.__2' on other nodes" (commit_database_view :1790, `commit()` :1801); (5) `DUMP /i/` 503 (dump_database_view :1855); (6) `DUMP /i/id` 404 unless the node holds that shard (dump_document_view :1820); (7) `CHECK /i/` 200 with `"Unknown error"` for every shard held elsewhere, a false corruption report (check_database_view :2178). Metadata reads read local shards (retrieve_metadata_view :1291). v0.4.0 served all of these through remote shards, and D196 makes v0.4.0 functionality the release's bar. | probe 261209-010703-eff8f4: every row FAILs at nodes 1-3, and solo answers 200 | Route or fan out each index view as `retrieve_database_view` does: `:info` sums every shard's counts (one stats ask per holder), HEAD answers from the root's record, COMMIT commits each shard at its leader (D8's route), DUMP streams every shard from a holder, CHECK checks each shard at a holder, metadata goes to the first shard's leader. Test: a process test running each view from every node of 3, over a 5-shard index at one copy and a 1-shard index, compared by value with a cluster of one. It fails at this head. |
| F2 | yes | defect | **DELETE /i/ leaves other nodes' replicas; the deleted documents come back.** DELETE /pb/ at node2 answers 204 but drops the root record and node2's own shard only. Afterwards: (1) shards `.__1 .__2 .__4 .__5` stay on node1 and node3; (2) every node answers `/pb/:count` 200 `{"total":0}`, not 404; (3) a re-create at node3 answers 503 "a shard's founders did not answer in time", 3 times over 33 s, and so does a write; (4) every node then counts 3, the deleted documents. Cause: `index_delete::run` drops each endpoint through `pool.drop` (src/database/index_delete.cc:471-487). That erases the record first, then `drop_local`s only this node's replica (src/database/pool.cc:1708-1727). No group `drop` entry and no RPC reaches the other holders, against B35 (a) ("create and delete go through the root on every node") and D7's order. B43's rule (a replica no record names stays closed, never deleted) then keeps the orphans for good. | probe 261209-011718-606eba: delete rows FAIL, re-create 503, count 3 | Make the delete a group `drop` that every replica commits before the root erases the record (D7). A replica that learns of a committed drop or a tombstone deletes its files. The record goes last, so a re-create at the path founds fresh groups. Test: delete at one node of 3 over a 5-shard index at one and two copies. Every node answers 404, no node keeps a shard directory or live marker, and a re-create lands and counts 0. It fails at this head. |
| F3 | yes | defect | **A stored blob past 16 MiB is never routed.** A PUT of 16 MiB + 4 KiB (`application/octet-stream`, so streamed, `wants_body_stream` search_views.cc:3771-3780) at a node without the document's shard is refused "The root placed 'blobs/.__5' on other nodes, and writes are not routed to them yet". The answer goes out before the body is read, so the client sees a broken pipe, at all 3 nodes. 1 MiB blobs route and read back everywhere. `routed_elsewhere` returns false for any `body_stream` (:1008), and the journal's routing table defers it to "B38 step 6, streamed forward_write", which the fan-out round did not build. No Decisions row defers it. Master serves stored uploads up to 4 GiB (`pool.h:160-161`), and the shard RPC's `forward_write` streams bodies (A5). | probe 261209-011720-ecc178: big0..big2 FAIL; node logs name the refusal | Route a streamed PUT through `forward_write`'s streamed body to the shard's leader. Test: a process test PUTs a blob past BUFFERED_BODY_CAP at a node lacking its shard and reads it back by digest at every node; it fails at this head. If the owner defers this past the release instead, he records a decision and the refusal says so (not 503 with a pipe reset). |
| F4 | no | defect | **A search with a shard on a down node takes the full 30 s attempt.** node3 SIGKILLed, then 3 s later count, search and aggregations from node1 each answer 200 with the right `_shards` after 30.0 s. The cause is `FanoutOptions::attempt`, src/cluster/search.h:136. Membership marks a node down within 2 s (A4), but `replica_order` still asks a down node when it is a shard's only replica. With the default of one copy, every search over an index with a shard on a dead node stalls 30 s. A3's words hold (the shard is named), so this is not blocking. | probe 261209-011718-606eba: "answered in 30.0 s" ×3 | Options: (a) a slot whose every replica is `down` (not `suspect`) fails at once, "node down", and a process test bounds the answer under ~3 s with a node killed; (b) keep it and document the stall; (c) a shorter attempt for a sole replica. Recommend (a). |
| F5 | no | defect | **`PUT /i/:key` aborts the node (pre-existing).** `write_metadata_view` opens with `DB_OPEN` without `DB_WRITABLE` unless `?primary` (search_views.cc:1368-1372), and `Shard::set_metadata` asserts `is_writable()` (shard.cc:1746). node2 died: "Assertion failed: (is_writable()), function set_metadata, file shard.cc, line 1746", in both probes. It is not routed either (F1). The view and the assert are unchanged from master (master's src/database/shard.cc:1597), so the cluster quest did not introduce it. I did not run it on master. | node2.log of 261209-010703-eff8f4 and 261209-011718-606eba | A hunt row: open writable, route to the first shard's leader, and add a process test writing metadata at a node lacking that shard. |
| F6 | no | gap | **S14 is unproven for an open group.** Round 74's rule (2) skips the merge-output sync in `commit_blocking` while a group is open (shard.cc:537-543). Every production index has a group: the host opens one even for a cluster of one (shard.cc:340-372). The S14 test `test_the_sweeps_close_syncs_a_merges_output` (tests/test_pool.cc:2757-2789) runs on a pool with no group host, so the property (a merge finished after the last commit is synced, so the index demotes and closes) has no test in the production shape. `settle_merges` (shard.cc:678-691) still makes the same bare `index_->commit()` under an open group, which rule (2) calls unsafe; one of the two is wrong. Leaders are covered in practice: the autocommit's `settle_merges` loops while merges are pending. | code | Decide which rule holds and apply it in both places. Add a group-host variant of the S14 test. |
| N1 | no | nit | A follower's `modified` never turns true: applies only mark `core.pending` (src/engine/strata/shard.cc:1084-1090). So the commit hook schedules nothing for a follower holding applied entries, and its bound or idle close waits for the group's own checkpoint. This predates round 74, which left the `!modified` branch alone. Not probed. | code | Confirm the group's log bound checkpoints followers, or schedule on apply. |
| N2 | no | nit | A3's equality covers buckets only below the cap: every aggregation in `cluster_process_fanout` uses `_limit` 1000. Capped term and value aggregations send `shard_size` buckets per part (src/aggregations/bucket_base.h:575-590), and a part spans a node's shards. Past the cap the merged counts are approximate and may differ from one node's (as in Elasticsearch). | code | Say so in distributed-search.md, or add a capped row to the fan-out test. |
| N3 | no | nit | `do_add_spelling`/`do_remove_spelling` write the engine directly with a group open and skip `ensure_ready` (shard.cc:1079-1105). Nothing calls them from HTTP, so a follower cannot reach them today. | code | Route them through `propose` or delete them. |

## Not run

- I did not check the root's schema invalidation under a concurrent schema change and route beyond
  probe_routing's race. The schema rows job 261209-004124-c1ff28 is the evidence there.
- Nothing under TSan, ASan or on Linux: those are CI's, and CI is not green at this head.
- RESTORE split and relayed across shards beyond the multishard evidence, and streamed RESTORE
  (NDJSON) at a non-holder.
- Root-causing F2's re-create 503: the probe stops at the symptom. The fix's test covers it.
- Security findings S1-S7 belong to the security review.
- The `cluster` gate at 5 nodes, and placements of two shards per node.

## Re-check

Commit: Xapiand:7b3ccdd1b291d5442cebaa85cea6c18c126a9574
Verdict: CHANGES
Date: 2026-12-09

A scoped re-check of F1-F6 after task parity-views merged, plus a scan of the merge's new mechanisms where they could
break parity or lose data. Session: a subagent of the lead, not titled `xapiand · reviewer cluster correctness`. The
quest head moved to Xapiand:b6ca98c2d during the re-check; every job below ran at 7b3ccdd1b.

### Evidence I relied on

- Suite 261209-043229-9238d0 at Xapiand:b06e58892 passed, and its 13 fails-without mutants 261209-043230-aaef19 through
  261209-043245-d8e9f5 are done (each test fails without its fix). The merge with the quest branch changes only
  shard_map.cc, shard_map_view.h and manager.cc (the replicas clamp, ruling 75), plus tests. I did not rerun them.
- The parity `delete` case in that suite compares each node's answer for a deleted index with solo's. Solo answers
  `GET /i/:count` 200 `{"total":0}`, so my probes' "answers 404" rows expected the wrong value. That is a fault in
  the probes, not in the code.

### What I checked myself

All jobs ran in slot `review-cluster`, ASSERTS RelWithDebInfo. Scripts are in
`.scratch/xapiand/review-cluster-correctness/`.

- `probe_parity.py` 261209-050918-e73402: every index view from every node equals solo's. The 3 FAIL rows are the
  404 expectation above.
- `probe_parity2.py` 261209-050919-49ce79: the delete leaves no shard on any node; the re-create, the write and the
  count of 1 pass everywhere; the partial answers come back in 0.0 s. The 4 FAIL rows are the 404 expectation and a
  metadata GET at node3, which the probe had killed.
- `probe_routing.py` 261209-063003-8aedb7: passes whole (16 MiB + 4 KiB blobs at every node, the Q3 race).
- New: `probe_delete_race.py` 261209-063004-d76c35, with three cases on 3 nodes over 5x1 indexes:
  1. `down`: node3 killed, then a DELETE at node2.
  2. `twice`: one index deleted at node1 and node2 at once.
  3. `writers`: writers at every node while a DELETE runs at node2.
- Code read:
  - route_stream back-pressure: `StreamedBody`, `serve_forward_write`, `forward_stream`, `ServerCall::payload` and
    `deliver` (rpc.cc:414-500), and `HttpRelay::run`'s pump. A paused sink holds unconsumed bytes in `held_` with
    their credit, and `resume` re-installs the sink on the call's loop. I found no lost or duplicated chunk and no
    lost wakeup.
  - The statistics round: `get_term_statistics` (handler.cc:2392) and `rebuild_top`/`rebuild_document`, behind
    `document_terms` and `_similar`. This matches the local sums, and a missing shard answers 503 (ruling 6).
  - The refound fixes: pool.cc `found` (a `.__N` path only reads the record), shard_map.cc:622 (`placed_` is a
    follower's cache only; `changed` clears it on a whole change), and `relayed_shard` (search_views.cc:1106) plus
    the guard in `resolve_index_endpoints`.

### F1-F6

| ID | State | Where |
|---|---|---|
| F1 | closed | search_views.cc `fan_view` :1125, `info_view` :1541, `database_exists_view` :1621, `commit_database_view` :1926, `dump_document_view` :1964, `dump_database_view` :2005, `check_database_view` :2333, metadata through `routed_elsewhere(index_shard)`. Every row passes at all 3 nodes (261209-050918-e73402). |
| F2 | closed as asked | index_delete.cc `drop_elsewhere` :353 then local drops then `drop_record` :435 (record last). No directory is left, and the re-create counts 1 (261209-050919-49ce79). Its new mechanism has two defects (R1, R2). |
| F3 | closed | search_views.cc:1037 `route_stream` for a streamed body; write_route.cc `forward_stream`/`serve_forward_write` with a declared length. big0-big2 read back everywhere (261209-063003-8aedb7). |
| F4 | closed, with a regression | search.cc:245 "node down" over node.cc:224 `hints_.reachable`. Answers in 0.0 s (261209-050919-49ce79). The regression is R3. |
| F5 | closed | search_views.cc:1487 opens writable and routes to the first shard. PUT 204, GET at every node, the node stays up (261209-050918-e73402). |
| F6 | closed | shard.cc:540 and :687/:701 (ruling 9). Its test is `test_a_groups_merge_output_syncs_through_its_checkpoint`, and mutant F6 261209-043239-dc10a6 fails as required. |

### Findings

| ID | Blocking | Kind | Finding | Evidence | Fix |
|---|---|---|---|---|---|
| R1 | yes | defect | **A refused cluster delete drops other nodes' replicas.** `drop_elsewhere` relays the drop to one node at a time and throws at the first node that does not answer (index_delete.cc:353-392). By then the nodes asked before it have already dropped their replicas, while the record stays and the client gets 503. A relayed DELETE still queued behind a gate runs after its coordinator gives up. `server->up(3)` was still true 3 s after node3's SIGKILL, so the delete waited out the 30 s ask. Results: `down` answered 503 after 30.1 s, and node1's shards lost their 8 documents (15 readable before, 7 after; counts [7, 7]). In `twice`, both deletes failed, then the count dropped from 12 to 4 at every node. The index stays listed, half emptied, until someone retries. | 261209-063004-d76c35 `down`, `twice` | Drop no replica until every node the record names can drop, and do not run a relayed drop whose coordinator has given up. Options: (a) D7's shape: the root marks the index deleting first, so every node refuses new work on it and drops lazily, and the record goes last; (b) a prepare round (every node takes its gate and answers ready), then the drops. Test: `down` and `twice` as process-test rows. A delete with a node down answers 503 at once and every document still reads back. |
| R2 | yes | defect | **A delete deadlocks with another delete, and with writes relayed between nodes.** The coordinator holds its remove gate (index_delete.cc:539) across `drop_elsewhere`'s asks (:405). Each relayed DELETE waits for its node's remove gate, which waits for that node's write gates. A write holds its gate for its whole request (search_views.cc:2896), including while it is relayed to the coordinator, where it waits for the coordinator's gate. Results: two DELETEs at once both answered 503 after 30.0 s ("Node 1/2 did not drop its replicas ... timed_out"). A DELETE at node2 while every node writes answered 503 ("Node 1 ... timed_out"), and one write answered 504. On one node a delete under writes finishes, because the gates order the two. | 261209-063004-d76c35 `twice`, `writers` | One fix with R1: no node may wait on its own gate while it waits on another node's. For example, the coordinator takes its remove gate only for its local drop, and a node refuses a write it would relay for an index whose record is marked deleting. Test: `twice` (one 204, the other 204 or 404, within 10 s) and `writers` (204, no pre-delete document returns, every write acked after the 204 reads back) as rows of `cluster_parity` delete. |
| R3 | yes | defect | **After a restart, a node's shards are skipped for good.** The F4 fix makes the shard map's `up` the router's reachability (node.cc:224). A node marked gone is marked heard again only by a write routed to it or by the root leader's keepalive (node.cc:148-159), so a bystander never hears a restarted node again. Every later search there fails that node's shards as "node down" without asking. The lead's cluster-gate replay counted 33 of 40 at node2. | code at 7b3ccdd1b; the failure is in Xapiand:b6ca98c2d's message | Fixed at Xapiand:b6ca98c2d (`on_readmitted` marks the node heard). Its test is `cluster_process_restarted`, and mutant `readmitted-unheard` must fail. Confirm it with that head's suite. I did not run it. |
| R4 | no | gap | async_check fails at the merge: write_route.cc:354 and :363 are unclassified, and the allowlist row at async_allowlist.tsv:82 is over its count. This is the gate's check, not a behavior defect. | 261209-051712-443d9a (at 5245b707c, same src) | Fixed at Xapiand:b6ca98c2d. Its gate run confirms it. |
| N4 | no | nit | A recovered delete intent always finishes as coordinator (index_delete.cc `finish` passes `true`). A node that crashed while serving a relayed drop therefore deletes the whole index when it restarts, although the client got 503. The client did ask for the delete; options are to keep this or to record `coordinator` in the intent. | code | Owner's call. |
| N5 | no | nit | `fan_view` asks the shards one after another, so `:info`, COMMIT, DUMP and CHECK take one relay per shard in series. | code | Ask them concurrently when it matters. |
| N6 | no | nit | A streamed write's deadline is the attempt plus 1 s per MiB (ruling 8), so a client uploading slower than 1 MiB/s is cut off. | write_route.cc `forward_stream` | Document it, or tie the deadline to progress. |

### Not run

- Nothing at Xapiand:b6ca98c2d: R3's fix and R4's are the lead's to confirm.
- No TSan, ASan or Linux run. Those are CI's.
- R1 and R2 with 2-copy indexes, and a delete racing a create. The fix's test should cover both.
- The `writers` case's "no pre-delete document returns" row is moot at this head: the delete failed (R2), so its
  documents rightly stay.

## Second re-check (Commit: Xapiand:75bcbb52c)

Commit: Xapiand:75bcbb52cb4d0a64dd68d80e9aa595d1a8ab8540
Verdict: CHANGES
Date: 2026-12-14

A scoped re-check of R1, R2 and N4 under the committed-intent model, the delete mechanism as a whole, and the diff from
Xapiand:6c0818c78 to Xapiand:75bcbb52c. The probes ran at 6c0818c78. The later diff leaves `leave`, `nudge`, `gone`,
`run` and `pass_gates` as they were, so the probes still apply. Design: routed-write.md "The cluster delete"
(Xapiand:c4c152363). Session: a subagent of the lead, not titled `xapiand · reviewer cluster correctness`.

### Evidence I relied on

- None of round 78's evidence finished. Parity 261214-010047-055f5c timed out (exit 124) during
  `delete_refused`, after placement and views passed; the worker was down. The cluster tests (b97224) and both mutants
  (56742e, cff653) were cancelled. The gate check `cluster` 261214-010050-c2428a and `no-walk` fed500 passed. The
  `delete_*` rows and the mutants drop-before-commit and gate-across-ask are still unproven. The rerun
  261214-070659-4cc398 is queued.
- At 901fa9ad4, whose code equals 75bcbb52c, round 79's 261214-070713-61440f fails `test_restore_stream`
  (3 checks at test_restore_stream.cc:476), and TSan `cluster_route` 261214-070716-1d23ee fails (R7).

### What I checked myself

`probe_delete_race.py` (the old-model version is kept as `probe_delete_race_7b3ccdd1b.py`) ran in slot `review-cluster`
(ASSERTS RelWithDebInfo), with 3 nodes and 5-shard indexes at one copy:

- Job 261214-011258-5ffdf6 ran every case:
  - `down`: the DELETE with node3 down answers 204 in 5.0 s, and no pre-delete document reads anywhere.
  - `twice`: 204 and 404 in 0.1 s, then gone everywhere and re-created.
  - `writers`: three rounds answer 204 in 0.1 s. In each, every write begun after the tombstone and acked reads back
    (546, 520 and 571 of them), counts agree and a later write lands.
  - `stale`: three rounds on a 1-shard index, with 8 writers at its holder and 2 at each other node. 1031, 1005 and
    1680 acked writes read back, and counts agree.
  - `never`: shown below. `removed`: fails (R5).
- Job 261214-074152-2576cf reran `down` (checked by group) and `never` after fixing the probe:
  - `down`: no live node keeps a deleted group. Node3 started again reads no pre-delete document and drops its
    deleted groups, and the path is re-created.
  - `never`, with node3 killed for good: a read answers deleted, the pattern count answers 200 `{"total":0}`, and a
    create answers 503 in 0.0 s. A write answers 503 in 0.0 s at node1 and 5.0 s at node2 (N8), the same after 35 s.
    Five writes to another index at node1, while 6 writes wait on the tombstone, take 0.01 to 0.04 s.
  - Every write waiting on a tombstone awaits the holders' RPC answers and never blocks the reactor. Code:
    `gone`, index_delete.cc:708-719, and `nudge`, :592-620.
- Two failed checks are faults in my probe, root-caused:
  1. 5ffdf6 `down` "node3 drops its replicas": every `x5` directory on the three nodes was born at 07:35:05, when node3
     started. That is a new index made by the probe's own write at node3 (its relayed leg answered 503 from a stale
     cached tombstone, N7). The group-aware recheck passes.
  2. 2576cf `never` TimeoutError: the probe's `y1` was a 5-shard index with `.__3` on the dead node3. The node1 log
     shows that write at 30004 ms, while the six `x5` writes answered at once.
- Code read: `index_delete.cc` (`run`, `leave`, `nudge`, `met`, `gone`, `reconcile`, `finish`), `tombstone.h`,
  `pass_gates`/`resolve_index_endpoints` (search_views.cc:2871-2980), `ShardMap::read`/`stamped`/`replace_attributes`/
  `changed`, `RootRecords::create`/`paths`/`tombstones`/`drop_index`, `DatabasePool::drop_local`/`drop_record`/
  `register_indexes`, and the 6c0818c78..75bcbb52c diff (the `stopping()` token, a closed one's empty `tombstones()`,
  RESTORE's `open_for`, test_route's locked counters).

### R1, R2, N4

| ID | State | Where |
|---|---|---|
| R1 | closed in code; proof pending | Nothing is dropped before the root's compare-and-set commits (`run` index_delete.cc:656-664), and an unknown or failed commit answers 503 first (:657-658). `down` and `never` answer 204 with nothing readable after. The `delete_refused` row and mutant drop-before-commit have not run (055f5c timed out, 56742e cancelled). |
| R2 | closed in code; proof pending | The coordinator holds no gate (`run` :633-666). A holder holds only its own remove gate, across local steps only (`drop_here` :524-534, released before the ack). A write checks tombstones before taking any gate (search_views.cc pass_gates). `twice` answers in 0.1 s, 6 writer rounds answer in 0.1 s, and nothing deadlocks. Mutant gate-across-ask has not run (cff653 cancelled). |
| N4 | closed | A `leave.` intent finishes local steps only (`finish_holding` :381 skips `drop_record`), and the start's `reconcile` acks. The cluster coordinator writes no intent. Code only: no crash-at-step run of a leave. |

### Findings

| ID | Blocking | Kind | Finding | Evidence |
|---|---|---|---|---|
| R5 | yes | defect | **A removed holder holds the path's tombstone for good: the name can never be created again.** With node3 killed, the DELETE answers 204. `node remove 3` then answers "node 3 retired" (exit 0). A create of the path still answers 503 "being deleted" after 31.3 s, and every write too. A retired node never acks, and nothing strips it from tombstones. routed-write.md "Limits" names this and points at D7's leave rows and strata-leave-rows (D192). D192's text does not cover it, and no owner Decision defers it. Fix options: (a) the retire acks for the removed node: the root's `tombstones(node)` scan already lists its paths, so strip it from each and erase the empty ones in the retire. Test: this probe case as a `cluster_parity` row (fails at this head). (b) The owner records a deferral naming its carrier quest. | 261214-011258-5ffdf6 `removed` |
| R6 | yes | gap | **A stale leave can erase a re-created record, or drop a re-created replica at the same path.** Leaves at one node are not deduplicated: the coordinator's inline leave, a relayed DELETE, `met`, `reconcile`, and every local write's `gone` → `nudge` inline leave (:597-604). Two leaves at the last holder can both read the tombstone naming it alone. The first drops and erases. The second then runs `drop_here` and `server.drop_record(path)` (:571-575), an unconditional `delete_namespace` with no stamp (membership_root.cc:632-636). Its `drop_local` drops whatever group sits at the key (pool.cc `drop_local` takes `pinned.entry().group()` with no check against the tombstoned record's groups), although the design says "the record names the groups". A create that lands in between loses its record and acked writes. Six racing rounds did not hit it: a relayed leave's `gates.pass` and the writers' `gone` waits narrow the window. But a writer whose cache already reads absent creates without waiting, so the window stays open. The ack (a compare-and-set) is safe. | code; not reproduced in 5ffdf6 `writers` ×3, `stale` ×3 |
| R7 | yes | gap | **At this commit the diff's own tests fail:** `test_restore_stream` (3 checks at :476, the RESTORE `open_for` change) and TSan `cluster_route`. Round 80 (Xapiand:d4f376b0e) is outside this re-check. | 261214-070713-61440f, 261214-070716-1d23ee (at 901fa9ad4, same code) |
| N7 | no | nit | A write can re-create the path and still answer 503. Node3's write right after its start passed `gone` and created the index (directories born at 07:35:05 on all nodes). Its relayed leg met a stale cached tombstone at the leader's node, and the `relay` branch of pass_gates answered "being deleted". A retry lands. | 5ffdf6 `down` |
| N8 | no | nit | A node that still counts a dead holder as up waits out the 5 s nudge on every write to the tombstoned path, and on the DELETE itself: 5.0 s each, as F4 was for searches. | 2576cf `never`, node2 |
| N9 | no | nit | A cluster DELETE that reads the record absent takes the node-local path (`own`, `run` :647-649). Then `resolve_index_endpoints` may find a record created in between and drop only local replicas, or answer 400 for remote shards. This race with a create is narrow. | code |

R6 fix: erase only at the stamp read. Either add a root op that removes the acking holder and erases an emptied
tombstone in one submit, or a compare-and-delete. Then drop only replicas whose marker's group is one the tombstoned
record names. Test: a deterministic interleaving through `index_delete::step`. Two leaves run at the last holder; the
first erases, a create re-founds the path, and the second must leave the new record and replica alone. It fails at
this head.

### Not run

- Round 78's suite rows and mutants: none finished; the lead's rerun 4cc398 is queued.
- A crash at each step of a leave (N4 is code-read only).
- 2-copy indexes, a holder partitioned (up but unanswering) through the delete, and a write that lands in a slow
  holder's old replica after a 204 sent on the 5 s deadline.
- TSan, ASan and Linux: CI's.

## Third re-check (Commit: Xapiand:3cbd59751)

Commit: Xapiand:3cbd59751d72
Verdict: CHANGES
Date: 2026-12-14

| ID | Blocking | Kind | Finding |
|---|---|---|---|
| R5 | no | defect | **Closed.** `prepare_retired` (membership_root.cc:317-352) strips the retired node from every tombstone and erases each one it empties, in the retire's own command. That command is versioned and `leader_chose`, so a concurrent ack or erase makes strata prepare it again: no ack is lost and no tombstone comes back. Evidence: my `removed` case at this head, 261214-120601-8b52b5 (DELETE 204 in 5.0 s, retire, then a create 204 in 0.1 s and a write lands). The same case at Xapiand:75bcbb52c, 261214-120604-53b456, fails: the create answers 503 "being deleted" after 31.4 s. Suite row `cluster_parity_delete_removed` passes in 261214-105838-4d3ca0. Mutant no-ack-on-remove 261214-105849-026bea fails that row, as required. |
| R6 | no | defect | **Closed.** `leave` (index_delete.cc:579-624) takes this node's remove gate, reads the root under it, and drops only while the tombstone at that stamp names this node. Only one ack can remove this node, so the path cannot be re-created during the drop. The drop is keyed by the record's groups (`drop_local` `only_group`, pool.cc:1775). The ack and the erase are both one replace at the stamp read (`prepare_erase_at` :299-313, checking the stamp and the tombstone). A stale ack or erase conflicts, and the retry reads again under the gate. The gate covers a root read only, and the root never waits on index gates, so no cycle (R2). Evidence: `test_a_stale_leave_keeps_a_recreated_index` and `test_a_keyed_drop_leaves_another_group` pass at this head (261214-105837-04e52a, -83ff4b). Mutant by-path fails both (261214-105847-f5e88f, 261214-105848-ca5c83). My `writers` ×3 and `stale` ×3 rounds pass in 8b52b5: every write acked after the tombstone reads back, and the counts agree (1058 to 1060 on the stale 1-shard index). |
| R7 | no | gap | **Closed at this head.** `test_restore_stream` passes in 261214-105837-04e52a. TSan `cluster_route` ×3 passes in 261214-105838-22bec4. |
| N9 | yes | defect | **A DELETE that reads no record still drops replicas by path.** Upgraded from a nit: it is the one step left in the class this round sweeps. `run` reads the root and gets absent (index_delete.cc:683-686). It then calls `resolve_index_endpoints` (:707), which asks `cluster_server->shards` again (manager.cc:1727). A create that commits between the two reads gives every recorded shard. If every shard is local, `drop_here` drops each one with `only_group` 0 (any group). The local `leave.` intent it writes has no groups, so a crash replays the same unkeyed drop at the next start. The record stays and names groups this node no longer holds, so the create's acked writes are lost. If some shard is remote, the DELETE answers 400. The routed-write.md row "a delete that reads no record (N9)" keys only the record ("not erased by path"), not the replicas. Probe `probe_n9_race.py` 261214-121008-37e83a, 200 rounds of a create raced by a DELETE at each node: every DELETE read the record (204/404), so the window was never reached. This is shown by code, not reproduced. Fix options: (a) take the remove gate and resolve with no root read (orphaned local directories only), and re-run the cluster path when a record appears; (b) key the drop by the local markers' groups that no root record names; (c) answer 404 when the root has no record and leave orphans to the start's sweep. Test: a step seam between the absent read and the resolve (e.g. `at("absent")`). There, a write creates the index on this node; on release, the record, the replica and the document must stay. It fails at this head. |
| N7 | no | nit | Stands as in the second re-check (pass_gates' `relay` branch, unchanged). |
| N8 | no | nit | Stands. node2 answers a write on the tombstoned path in 5.0 s, at once and after 35 s (261214-122409-e70a85). |
| N10 | no | nit | `node remove --force` on a live holder that is mid-leave can strip and erase the tombstone while that node drops under its gate. Its replica drops are group-keyed, but its node-local `.xapiand/indexes` settings document and its caches are dropped by path (`finish_holding` :413-428), so a re-create landing in that window loses them on that node. Needs `--force` on an up node. Options: the retire refuses while the node runs a leave, or the settings delete checks the record. |
| N11 | no | gap | The read under the gate has no mutant of its own. by-path fails because of its erase, and only_group also guards replicas. Only the read keeps the by-path settings delete and cache forgets off a re-created index. A `read-before-gate` mutant against a two-leave test would cover it: the second leave blocks on the gate, the first erases, a write re-creates, and the new settings must stay. |
| N12 | no | nit | Graceful `node leave` → `prepare_retire` waits on `held` (:395), whose load counts a tombstoned record's members. A node that has acked stays held until the last holder erases the record, or until a down holder is removed. Code only, not run. Nothing moves a tombstoned record's members at this head (the repair pass plans only the root, :939-960). If a mover is added (group-heal), it must skip tombstoned records, or it founds deleted groups on nodes the tombstone does not name. |

**Every step's key, against the code.**

| Step | Code | Holds |
|---|---|---|
| commit | `run` :688-700, replace at `stamp_of(read)`, holders = the record's members | yes |
| a holder's drop | `leave` :585-608, gate, root read, named, `drop_holding` with the record's groups | yes (N10 with `--force`) |
| ack / erase | :612-620 → `replace_attributes` :796-814, `prepare_erase_at` | yes |
| second leave | the gate orders it; if not named it drops nothing; a stale ack conflicts and the retry reads again | yes |
| reconcile | `tombstones(node)` → `leave` | yes |
| recovered `leave.` intent | `decode` :317-333, groups per key; the intent is removed before the ack, so while it exists the tombstone names this node | yes for leaves; N9's intent carries no groups |
| retire | `prepare_retired` | yes |
| re-create | the root refuses it while a tombstone exists; group ids are never reused | yes |
| N9 | `run` :683-717 | **no** (N9) |

**Not run.** A crash at each step of a leave (N4 code-read). 2-copy indexes. A holder that is up but partitioned. TSan, ASan and Linux are CI's. The `cluster_process` TSan flake and the RootRecords::close hang are outside this re-check; neither touches the delete's steps. Session: a subagent of the lead, not titled `xapiand · reviewer cluster correctness`. Probe fixes: `never` now picks a 1-shard `y` index with no replica on node3. The old `y1` timeout (8b52b5) was the second re-check's probe fault, root-caused there. At Xapiand:75bcbb52c, 53b456's DELETE answered 503 in 5.0 s ("did not answer the leave's ack") where 5ffdf6 answered 204. That is the old code, recorded only.

## Fourth re-check (Commit: Xapiand:eb0db8bbe)

Commit: Xapiand:eb0db8bbe9fc
Verdict: CHANGES
Date: 2026-12-14

| ID | Blocking | Kind | Finding |
|---|---|---|---|
| N9 | no | defect | **Closed.** A cluster DELETE whose root read is `absent` awaits `at("absent")` and returns false (404). It does no second read, no resolve, no drop and writes no intent (index_delete.cc:682-684). routed-write.md's N9 row says the same. The test `test_an_absent_delete_keeps_a_create_made_meanwhile` passes at the head in 261214-143716-f74df0. Mutant n9-path-resolve (Xapiand:0c6cef4f8) fails it in 261214-123128-be18dd at :559, :563, :566 and :567: the DELETE answers 204 and the created document reads 404 "No such database". |
| N13 | yes | defect | **A cluster DELETE whose root read is `nullopt` still drops by path and erases the record by path.** `Server::read` answers nullopt whenever `serving()` is null (server.cc:629-641, :783-787): the cluster is not running, after `Server::stop`, or the swap lock is held. That is not only the closed cluster of one the comment names. `run` takes `!read` as "this node is its own root" (index_delete.cc:672-675), before the `coordinator` check, so a relayed leave takes this path too. It then resolves the path from local settings (`cluster_server->shards` is empty), and `drop_here` drops every local replica with group 0 (any group). It writes an `index.` intent, and `finish_holding` calls `pool.drop_record(path)` (:398-400), which is `ShardMap::drop_index`, an erase by path with no stamp. `join()` stops the cluster before the HTTP drain and says a drain's delete "finds the root unanswered rather than gone" (manager.cc:1450-1451). It does not. Probe `probe_stopped_delete.py` (via `run_stopped_delete.sh`), 261214-145313-5237bc, at this head, in an open cluster of one: `cluster_server->stop()`, then DELETE /late/. The DELETE answers 503 "The root did not delete the record of index 'late': it is not deleted", but the shard files are gone and `index.044cf1ad90502801` is left. On restart the intent replays (no intent left afterwards) and the index is gone: GET /late/1 404 "No such database", `:count` `{"total":0}`. So the client is told "not deleted" and the data goes anyway. In a cluster of several nodes the replay's `drop_index` erases a live record by path, and the other holders' replicas are orphaned (B43). That consequence is read from the code, not run. Fix: in cluster mode, nullopt raises not_available before anything is touched (`unanswered`). Keep the local path only for a node that is its own root, a closed cluster of one, told apart explicitly (a `closed` answer, not nullopt). Test: this probe's case, a DELETE after `cluster_server->stop()`, answers 503, and the shard files, the record and the document stay with no intent left. It fails at this head. |
| C1 | no | defect | **The close-order fix holds.** The group closes first, and only then do `forget` or `closing` run. This holds on every path that closes a hosted group: `RootRecords::Group::close` (membership_root.cc:558-571), used by `close()` at the stop (:1395) and by `drop()` with erase (:1254), and the shard's `close_group` (`Off`'s destructor, shard.cc:484-495, which runs even when the close throws) and `refuse_opened_group` (:460-468). `Groups::unkeep` and `delete_group` touch only unopened or closed groups. Messages that reach a closed group are dropped: consensus's `Driver::receive` and `transfer` drop when `closing` is set or no row is left (consensus f6bc2785 driver.h:218-244). `closing()` comes after the close, so no wake fires while the group closes. A fetch that runs during or after the close is safe: strata's `serve` answers nullopt once closed, and the teardown waits for `serving_` (strata 85c64fba group.hh:479-491). The forgotten group's serve lambda goes before `erase` and before the group is freed. Evidence: `cluster_process_root_close_in_flight` x3 passes at the head (261214-143728-395849). Mutant forget-first (Xapiand:2cc6e418c) fails in 261214-143731-1e6c98 on "node1 exits 0 within 15 s of SIGTERM (None in 30.3 s)", with the flight held ("ok: node1 stopped with a root install in flight"), as the journal requires. |
| N10 | no | nit | Stands. This diff does not touch `finish_holding`'s by-path settings delete or the retire. |
| N11 | no | gap | Stands. No `read-before-gate` mutant was added. |
| N12 | no | nit | Stands. `held` and the repair pass are unchanged. |
| N14 | no | nit | groups.cc:290 still says "Held through the read, so forget() waits for it before the group can close". Since the reorder, a read can overlap the close. It is safe (C1), but the comment is stale. |
| N15 | no | nit | At process stop, `join()` stops the cluster first (Node::stop: root close, transport stop, `unbind`, node.cc:461-490), and only then do the pool's shard groups close. A shard leader with an install flight under way at stop therefore closes with no transport to carry the flight's answer: the case C1 fixes for the root. Code only, not run. Not the out-of-scope learner stall. |

**Every step's key, at the head.** The same rows as the third re-check hold, with N9's row now "no record: 404, nothing touched". One row is new and fails:

| Step | Code | Holds |
|---|---|---|
| no answer object (`!read`) in cluster mode, coordinator or relayed | `run` :672-675 → resolve → `drop_here` (group 0) → `drop_record(path)`, and the `index.` intent's replay at the next start | **no** (N13) |

**Evidence relied on.** Round 83 at Xapiand:59437ab3e (code equal to the head): the build 143715-25488f; index_delete_node, restore_stream and mlt in 143716-f74df0; TSan route in 143717-a836da; parity in 143717-aec44a; the `cluster` gate in 143721-7b5fac; root_close_in_flight in 143728-395849, all passing (261214-). I did not rerun any of them. CI 49410674271 was not read.

**Not run.** N13 on several nodes, and its reachability through a real SIGTERM drain: the probe calls `cluster_server->stop()` as `join()` and `test_the_leaves_end_at_the_server_stop` do. N15. TSan, ASan and Linux are CI's. Session: a subagent of the lead, not titled `xapiand · reviewer cluster correctness`.

## Fifth re-check (Commit: Xapiand:b159c2c03)

Commit: Xapiand:b159c2c0331c
Verdict: CHANGES
Date: 2026-12-14

| ID | Blocking | Kind | Finding |
|---|---|---|---|
| N13 | no | defect | **Closed for an open cluster.** `Server::read`/`record` answer `closed` only from `running_node` (server.cc:637-642), and `unknown` when no node runs. `run` raises 503 on unknown before any gate, drop or intent, coordinator or relayed (index_delete.cc:666-675). My probe `probe_stopped_delete.py` passes at the head in 261214-161103-e6afed: the DELETE answers 503 "The root did not answer the delete: nothing is deleted", the shard files stay, no intent is left, and after the restart GET /late/1 answers 200 and `:count` `{"total":3}`. At Xapiand:eb0db8bbe it fails in 261214-161109-277c16: the DELETE answers 503, but the files are gone, `index.044cf1ad90502801` is left, and after the restart the index is gone (404, total 0). Suite: `test_a_delete_after_the_cluster_stop_touches_nothing` passes in 261214-155936-08ccb8. Both fails-without jobs fail it at :646, :647 and :654 (261214-155948-5c6bea unavailable-as-own, 261214-155950-f3ddb6 at eb0db8bbe). |
| N18 | yes | defect | **A closed cluster of one loses `closed` at the quiesce: a write admitted before the stop is lost in the drain.** `closed` is read off a running node (`closed = node != nullptr && node->closed()`, server.cc:640). `Node::quiesce` sets `running_ = false` (node.cc:484), so once `join()` quiesces, a closed cluster of one answers `unknown`. A write admitted before the stop still has to read its schema, and `ClusterSchemas::read` (manager.cc:144-147) now answers unknown, which refuses a writable read. At eb0db8bbe, `served_` false and `Mode::closed` gave the shards' metadata. This is the inference the round removes, run in reverse: the node is its own root whether or not it runs. Evidence: `test_node` `test_a_write_waiting_for_its_turn_is_let_finish_while_the_budget_has_time` fails 3 of 3 at the head in 261214-180900-aa898c ("MISSING the write that was waiting at the shutdown: HTTP/1.1 404", test_node.cc:1352). It passes 3 of 3 at Xapiand:eb0db8bbe in 261214-180902-55bc2a. CI 49424858519 "Unit tests under TSan" fails the same check; round 83's CI 49410674271 passed that row. The chain does not run `test_node`. Fix: answer `closed` from the server's identity (node 1 with no `open` marker, known at `make_node`), not from whether the node runs. A quiesced closed node is still its own root. Do the same for `cluster::open` (N17). Test: this existing case, which fails at this head. |
| N19 | yes | defect | **The async allowlist check fails at this head.** CI 49424858519 "Build + unit + smoke": `async_allowlist.tsv:106: src/cluster/server.cc [mutex] /unique_lock hold\((i\.)?swap\)/ covers 3 hit(s), the row allows 2`. The new hit is `Server::unbind` (server.cc:717). The chain's routing job 261214-155936-91e9da runs `async_check.sh --strict` after ctest with `&&`, so it never ran there. Fix: a row for the unbind hit, with its reason: it runs at the stop on the main thread after Stop 3, and request paths take the swap lock by try-lock only. Or take the swap lock once in `stop()`. Test: the check itself. |
| N16 | yes | defect | **`Server::shards` still answers "no answer" as "no record", and the fan-out drops that index silently.** server.h:165-166 says so: "empty with no record, no answer from the root, or no cluster port". `ShardMap::shards` takes `record()`'s nullopt for unknown as absent (shard_map.cc:630-634). `slots_of` (search.cc:226-251) makes one slot per returned shard, and failures come only from slots. So at a follower whose cache does not hold an index (LRU eviction, or a fresh start; a root lead change clears every cache, shard_map.cc:152-157), a search during a root without a leader answers 200 with none of that index's hits and an empty `_shards.failed`. A3 says "a dropped partial fails it". The journal's sweep and index-delete.md say `shards` "only routes"; the fan-out shows otherwise. Older than this round, but it is the class this round closes. Shown by code, not run. Fix: `shards` answers the read's state (a `RootRead` beside the replicas, or an optional for unknown). The fan-out names an unknown index in `_shards.failed`, or answers 503 when nothing answered, and the resolve does not fall back to local settings on unknown. Test: a `ShardMapView` whose `shards` answers unknown for one of two indexes. The fan-out must name that index as failed. It fails at this head. |
| N17 | no | gap | **After the quiesce, a search takes the closed cluster of one's path.** `cluster::open` is `port() != 0` (search_host.cc:713-716), and `Server::quiesce` clears `running`, so `port()` answers 0. `fan_out_server` (handler.cc:1683-1690) then searches the request's local endpoints, which `resolve_index_endpoints` built from local settings because `shards` answered empty. Probe `probe_quiesced.py`, 261214-161103-e6afed, open cluster of one: `port` goes from 62826 to 0 after the quiesce. The DELETE, a write to `late` and a create of `fresh` all answer 503 and touch nothing (no `fresh` files, no intent). GET, `:count` and `:search` answer 200 with all 3 documents, served as a closed cluster's. On one node that answer is right. On several nodes it is local-only, or a 404 for shards this node does not hold, where 503 is the answer. Older than this round (eb0db8bbe's `stop()` cleared `running` too), and read-only. Fix with N18: `open` reads the identity's closed state. |
| R8 | yes | gap | **`cluster_server_departure_voters` failed in round 84's chain and is not root-caused.** In 261214-155936-91e9da (ctest -j2), it passed 2 of 20 rounds. From round 2 on, the leaves answer "the root did not commit it", `add()` fails at test_cluster_node.cc:622, and later rounds refuse "no node 13/14". The root stopped committing for the rest of the process. It passed every earlier run I found (about 34 s each), and here it ended in 13 s. Rerun 6 of 6 passing at the head (261214-175341-54f5d2) and 6 of 6 at eb0db8bbe (261214-175343-b3bc23), so it does not reproduce alone. The diff does not touch the root's leave or commit path, but a root that stops committing for good is not explained by load. Needed: the failing run's node logs (the test keeps none), or a loaded repeat (-j2 beside the routing set) that reproduces it, then a root cause. |
| N15 | no | gap | **The reorder is safe as far as code shows; there is no test.** `join()` quiesces before Stop 1, calls `unbind` only after Stop 3's `database_pool->join` returns, and skips it when abandoned (`_Exit` follows) (manager.cc:1445-1572). No shard close can wait on a transport being unbound. Between the two halves, peers' calls are refused at once: `forward_write`, `stats` and `search_partial` fail `unavailable` once `set_writes`/`set_searches` are null (node.cc:274-289). A closed root answers placement asks with its fallback (membership_root.cc:1293-1297, `group_` moved out at close). Each half is idempotent: a second `unbind` finds `transport_` reset. Not run: a shard leader's install flight at the stop (the journal's Next 2). |
| N14 | no | nit | **Closed** (groups.cc:290). |
| N10 | no | nit | Stands. |
| N11 | no | gap | Stands. |
| N12 | no | nit | Stands. |

**Unknown before any side effect, per mutating path (question 2).** Delete: 503 at `run` before any step (N13 above). Leave: 503 before the drop (index_delete.cc:582-584). Write and restore: `pass_gates` answers 503 on unknown before any gate or resolve (search_views.cc:2916-2920). Restore resolves with `creates`, so it passes the same gate. Create: the gate first, then `place_index` answers unknown with no running node (server.cc:599-606). Schema: `record_schema` refuses a writable non-present read (schemas_lru.cc:398-401), and `replace` maps unknown to unavailable. Settings: `.xapiand/indexes` is node-local; on a create, the settings resolve runs before `place_index`, but only after the gate has read the root. Retire: the control socket stops first in `quiesce`; while running, it is the root's own command. Holds: yes for an open cluster. For a closed cluster of one, refusing is wrong: N18.

**Evidence relied on.** Round 84's chain at Xapiand:e8678b0a7 (code equal to the head), all 261214-: build 155936-130928, index_delete_node + restore_stream + mlt 155936-08ccb8, TSan route 155937-e2bb2d, parity 155937-31b59a, crash loop 155937-9374fd, fan-out 155938-7b8474, multishard 155938-8f1108, schema record 155938-8723b9, test_pool 155939-7292cd, root_close_in_flight ×3 155939-ba2cd4, the gates `cluster` 155940-533e5e and `no-walk` 155940-16eb5a: all pass. The routing job 155936-91e9da fails (R8), so `async_check` did not run there. CI 49424858519: ThreadSanitizer, AddressSanitizer and E2E pass. Build + unit fails (N19). Unit tests under TSan fails (N18). Unit tests under ASan fails: the link ran out of disk space (infra, as in round 83).

**Not run.** N16 on several nodes with the root leaderless. N17 on several nodes. A shard install flight at the stop (N15). Linux and the sanitizers are CI's. Probes: `run_r5_head.sh` (`probe_stopped_delete.py`, `probe_quiesced.py`), `run_stopped_delete.sh`, `run_departure_voters.sh` and `run_late_write.sh` under `.scratch/xapiand/review-cluster-correctness/`. Session: a subagent of the lead, not titled `xapiand · reviewer cluster correctness`.

## Sixth re-check (Commit: Xapiand:030fa919d)

Commit: Xapiand:030fa919de35
Verdict: CHANGES
Date: 2026-12-14

| ID | Blocking | Kind | Finding |
|---|---|---|---|
| N18 | no | defect | **Closed for the schema read.** `Impl::closed` is set at construction (server.cc `Server::Server`, node 1 with no `open` marker) and cleared only in `open_port` under the swap's hold. `record`, `read`, `shards` and `tombstones` answer closed from it first. test_node's late write passes 3 of 3 at the head in my job 261214-191823-7f1c14; it failed 3 of 3 at Xapiand:b159c2c03 in 261214-180900-aa898c. Question 2: nothing clears closed early or late. A failed grow never reaches `open_port`. An `open_port` that throws after the marker leaves closed false and no node running. `route` then answers 503, and the restart comes up open from the marker. A restart with the marker, or a node 1 that was once open, starts with closed false. A joined node is never node 1. A reader that saw closed just before the token reaches the root through `at_node`'s blocking hold, which waits for the new node. That node is open with one member, so a by-path erase there is still this node's own. |
| N20 | yes | defect | **A closed cluster of one answers "own root" after its quiesce, but its root group is closed. A drain's DELETE drops the files, answers 503 "it is not deleted", and the index is gone at the next start.** This is N13's shape on the default deployment, and this round opened it. `run` reads `closed` and takes the own delete by path (index_delete.cc:667). The resolve, `drop_here` and the `index.` intent all run. Then `finish_holding` calls `pool.drop_record` (:399), whose `records->drop_index` goes through `Records::at_node` (server.cc:584). That answers by `cluster->running()`, which `Node::quiesce` cleared after `root_->close()` (node.cc:483), so it returns false. At Xapiand:b159c2c03 the same DELETE read unknown and answered 503 with nothing touched. Probe `probe_closed_quiesced.py` in 261214-191823-7f1c14, on a closed cluster of one: write 3 docs to `late`, `quiesce()`, then DELETE /late/. It answers 503 "The root did not delete the record of index 'late': it is not deleted", but `late`'s files are gone and 1 intent is left (FAIL :919, :920). After the restart, GET /late/1 answers 404 "No such database" and `:count` answers `{"total":0}`. Reachability: test_node's late write shows a request admitted before the stop runs after the quiesce. The manager.cc comment at the quiesce still says "a drain's create or delete reads the root as unknown (503), never as its own", and index-delete.md's states table says "the node's own delete by path" when closed. The two disagree, and the code follows neither. The same split shows elsewhere, without damage: GET, `:count` and `:search` answer 200, but a pattern answers 503 "did not answer the index names", and a write to an existing index or a create answers 503 "the cluster's node is starting or being replaced" (`place_index`, server.cc:607). A closed cluster of one is never being replaced. Fix: see Q1 below. Test: this probe as a test_index_delete_node case. After the quiesce, the DELETE either answers 204 with no files or intent left, or answers 503 with the files kept and no intent. It fails at this head. |
| N16 | no | defect | **Closed.** `ShardMap::shards` tells absent (no record, a cached or read tombstone) from unknown (shard_map.cc:629-666). Its two other callers answer as follows. The resolve (`recorded_shards`, manager.cc) throws 503 on unknown in both reads. The resolve runs per index before any fan-out, so an HTTP search over one index that is unknown and one that is present answers 503 whole. `slots_of` is the second line: an index whose read turns unknown after its resolve becomes one failed slot naming it (search.cc:230-243), so the search never answers 200 with an empty `_shards.failed`. A3's "a dropped partial fails it" is met both ways. `cluster_search_unanswered` checks values: total a+1, successful a, the failed entry names b with its reason, the estimate equals a's alone, b alone answers 1/0/1, and the statistics round fails it. `cluster_shard_map_read` checks unknown against absent. probe_quiesced (below) shows the resolve's 503 over HTTP. The fails-without job unknown-as-absent 261214-191417-860d75 was still running when I wrote this; the lead reads it. |
| N17 | no | gap | **Closed.** `cluster::open` is `!server.closed()` (search_host.cc:716). My `probe_quiesced.py` at the head, in 261214-191823-7f1c14: after the quiesce of an open cluster of one, GET /late/1, `:count` and `:search` answer 503 "The root did not answer the shards of index 'late'". The DELETE, the write and the create answer 503. The files stay, `fresh` has none, and no intent is left. In the fifth re-check the reads answered 200, served as a closed cluster's. |
| N13 | no | defect | **Still closed.** `probe_stopped_delete.py` passes at the head in 261214-191823-7f1c14. The DELETE after the stop answers 503, now "The root did not answer the shards of index 'late'" (from the resolve). The files stay, no intent is left, and after the restart GET answers 200 and `:count` `{"total":3}`. |
| N19 | no | defect | **Closed in code.** `Server::unbind` takes no lock: it quiesces first, and the swap's exclusive hold is quiesce's. After the quiesce, `Node::unbind` resets `shard_map_` and `root_` without the hold. Every reader that could touch them checks `running()` or `running` first, and both were cleared under the exclusive hold, so they read false. `async_check` runs in the routing job 261214-191342-990d94, which was still queued; the lead reads it, and CI's "Build + unit + smoke" row was still in progress. |
| R8 | no | gap | **Root-caused, and the behavior is right.** The old test captured `root` at the first leader and called `Root::record` and `Root::leave` on it directly. A deposed leader cannot commit, so every later call there refused ("did not commit"), and the adds that never committed then answered "no node N". That is the failing run's signature. The product never pins a root replica. A leave or remove goes through `Departures::relay`, which follows a `not_leader` answer with its hint once (departure.cc:147-166). A commit lost to a leadership move answers "unavailable: the root did not commit it", and the control socket maps "unavailable" to 503, a retryable answer (`departure_refused`, server.cc). The token routes' `at_leader` answers 503 "node N leads the root group: run this on it". Root reads, places and replaces at a deposed leader answer unknown, which is 503. None of these answers is terminal. The new test follows the leader and checks the new one commits. The load probe 261214-191413-e6bf9a was still queued; the lead reads it. |
| N21 | no | nit | `PUT /keep/9` to an existing index on a closed node after the quiesce answers "the cluster's node is starting or being replaced". The text is wrong for a closed node. It goes once N20's single accessor is in. |
| N15 | no | gap | Stands: no test of a shard install flight at the stop (the journal's Next 3). |
| N10 | no | nit | Stands. |
| N11 | no | gap | Stands. |
| N12 | no | nit | Stands. |

**Q1: is the root state in one place? No.** "Closed" now has one source, `Impl::closed`. But whether a root can be read is still decided in four places, from three different values:

1. `serving()` (server.cc:640): closed, a try-lock, `cluster->running()`, and `!cluster->closed()`. That last check repeats `Impl::closed` through `NodeOptions::closed`.
2. `Records::at_node` (:584), behind `record_index`, `read_index`, `drop_index` and `index_paths`: a blocking shared hold and `cluster->running()`, and no closed check.
3. `Records::place_index` (:607): a try-lock and `cluster->running()`.
4. `route`, `at_leader`, `mint`, `leave`, `remove`, `port`, `root_asks` and `cache_drops`: the atomic `running`.

Doing 85's table lists `at_node` with "a stopped closed node's root group is closed: a real no-answer", yet lists `index_delete::run` closed as "own delete by path (also after the stop)". Those two rows contradict each other, and N20 is that contradiction run. `ClusterSchemas::mode_` (closed, holding, grown) is a phase of the grow, not a fifth copy: it is read only after `record` answers closed. No caller is missing from the table. The table is wrong in that one pairing.

Recommendation: one accessor, `Impl::root()`, answering {open node, own root (the closed node), unknown} under one hold. `serving()`, `Records::at_node`, `place_index` and the four `Server` reads all go through it. It replaces `running_node`'s successor checks, `at_node`'s `running()`, `place_index`'s try-lock test and `serving()`'s `!cluster->closed()`. The atomic `running` stays only for the liveness readers (`port`, metrics, the control routes' node pointer). For the closed node, decide once what "own root after the quiesce" means:

- (a) Keep the closed node's root group open until `unbind`. A closed node has no membership or transport for the root, so its drain's delete, create, write and pattern complete, as the identity says. This is my recommendation, and the manager.cc comment changes with it.
- (b) The accessor answers unknown for a closed node once quiesced. Its reads then also answer 503, which reopens N18 for the schema read.

**Evidence relied on.** Only my own job 261214-191823-7f1c14 at 030fa919d, which failed only on probe_closed_quiesced; the other three parts passed. Round 85's chain (261214-191341 to -191353), the late-write job -191411-354721, the fails-without jobs -191417-860d75 and -191424-7f4542, and the load probe -191413-e6bf9a were all queued or running when I wrote this, except no-walk -191353-88d4d9 (passed). CI 49453413417 had passed ASan+UBSan, TSan and E2E; the Build + unit + smoke, TSan unit and ASan unit rows were in progress. I relied on none of the unfinished ones.

**Not run.** N20 through a real SIGTERM drain (the probe calls `quiesce()` as `join()` does). N16 on several nodes with the root leaderless (the static-map test and the resolve's 503 stand for it). The R8 load probe is the lead's to read. Session: a subagent of the lead, not titled `xapiand · reviewer cluster correctness`. Probes: `run_r6_head.sh` (`probe_stopped_delete.py`, `probe_quiesced.py`, the new `probe_closed_quiesced.py` and test_node's late write x3) under `.scratch/xapiand/review-cluster-correctness/`.

## Seventh re-check (Commit: Xapiand:4705e7458)

Commit: Xapiand:4705e74588ca (code), probed at the quest head Xapiand:5dc86cb33cad (adds the test-only Xapiand:64b670715 and journal commits)
Verdict: APPROVE
Date: 2026-12-14

| ID | Blocking | Kind | Finding |
|---|---|---|---|
| N20 | no | defect | **Closed.** `Impl::root()` (server.cc:595-611) answers open, own or unknown under one hold of the swap. `readable` is set in `start_node` and cleared only under the swap's exclusive hold: by `unreadable` (`Server::quiesce` for an open node, `Server::unbind` for the closed node) and by `open_port`. `Node::quiesce` closes the root only for an open node, and `Node::unbind` closes the closed node's root first (node.cc:482-483, :498-499). Both rules come from the same value, `make_node(closed)`, and `open_port` clears both. My job 261214-211935-24e297 at the head ran `probe_closed_quiesced`: after the quiesce, GET, `:count`, `:search` and the pattern `/k*/:count` answer 200. PUT /keep/9 answers 204, the create PUT /fresh/1 answers 204 with files, and DELETE /late/ answers 204 with no files and no intent. After the restart, GET /late/1 answers 404, /keep/9 and /fresh/1 answer 200, and no intent is left. In the sixth re-check, the same probe failed at Xapiand:030fa919d. |
| N21 | no | nit | **Closed.** `place_index` names the stop ("the cluster's node is stopping") once `stopped` is requested (server.cc:654). The N13 case checks that text after the open node's stop. A closed node's PUT /keep/9 after the quiesce answers 204 (211935-24e297). |
| N22 | no | gap | `serving()` answers null for both own and unknown. `Server::route` and `route_stream` then answer nullopt, which `routed_elsewhere` and `relay_shard` take as "served here" (search_views.cc:1039-1045, :1088-1096). Take an open node quiesced after a request resolved its shards: the request then runs locally. This is routing, not a root read. The local path decides again at the shard group's leader check (a replica that does not lead refuses NotLeader, which is 503: shard.cc:198, shard_group.cc:801, :1030). A node holding no replica decides again at the pool's open, through `root()` (pool.cc:1062-1073: 503). So no root state is inferred from the null. The shape is not new: `serving()` returned null for both at Xapiand:030fa919d. Not run, because it needs a multi-node race at the stop. Option: `serving()` returns the `Root`, and `route` answers 503 on unknown. That is the owner's call. |
| N23 | no | nit | The converge decision lists `cluster::open` and the control socket's routes among `root()`'s readers. The code keeps them on the identity (`closed`) and on `running`, the routes' node pointer. Verdict: neither decides whether the root can be read. `cluster::open` is the cluster-of-one identity (the lead's round-85 ruling). Its open branch reaches the root through `shards()`, which goes through `root()`. The routes' `!closed && running == nullptr` gate (server.cc:351) runs only on the socket's thread. `start_node` sets `readable` and `running` together, and `Server::quiesce` joins that thread before `unreadable` clears either value. So in every state where a route runs, the gate agrees with `root()`. The decision's wording should say so. |
| N18 | no | defect | Still closed. test_node's late write passes 3 of 3 in 211935-24e297. |
| N13 | no | defect | Still closed. `probe_stopped_delete` passes in 211935-24e297: the DELETE after the stop answers 503, the files stay, no intent is left, and after the restart GET answers 200 and `:count` `{"total":3}`. |
| N17 | no | gap | Still closed. `probe_quiesced` passes in 211935-24e297: after the open node's quiesce, the reads, the DELETE, the write and the create each answer 503 and touch nothing. |
| N19 | no | defect | Closed. In the routing and async_check job 261214-211538-68d4ce at Xapiand:a6a28c525, `async_check --strict --owed` passed (done, exit 0). `root()`'s holds are allowlisted. The swap's `unique_lock` stays at 2 sites (server.cc:575 `open_port`, :615 `unreadable`, which `Server::quiesce` and `unbind` call). |
| N16 | no | defect | Stands closed: the range leaves it untouched. |
| R8 | no | gap | Stands. The load probe 261214-211545-a4ee84 was queued when I wrote this; the lead reads it. |
| N15 | no | gap | Stands. |
| N10 | no | nit | Stands. |
| N11 | no | gap | Stands. |
| N12 | no | nit | Stands. |

**1. Closure: every site in src/ that could decide root state, and my verdict on each.**

- `running` (server.cc). The route gate at :351, `at_leader`, `mint`, the token list and revoke, `leave`, `remove`, `root_asks`, `port` and `cache_drops` all read it. These are liveness reads or the control routes' node pointer (N23). No root read uses it. `Node::running()` is deleted, and nothing in src/ calls `->running()` or `.running()` on a node. The remaining `running()` hits are task counters (manager.cc:1400-1404, :1528, :1825).
- `serving()`. Its callers are `ask` (null means a `not_connected` failure), `up` (null means up; `nudge`'s ask then fails), `replace_attributes` (null means unknown), and `route` and `route_stream` (N22). None reads the root's state from the null. `serving()` itself is `root()` open.
- `port()`. Only `Server::port` uses it; no caller in src/ tests it for state. `cluster::open` is now `!closed()` (search_host.cc:716), the identity.
- `closed` outside `root()`. The control routes and `leave`/`remove` (identity), `unreadable` (the rule for when the root clears) and `Server::closed()` read it. So do `fan_out_server` (handler.cc:1687, through `cluster::open`) and `start_node`'s log. None decides whether the root can be read. `Outcome::closed` is consumed in index_delete.cc:667 and manager.cc:145 (`ClusterSchemas::read`), and both get it from `record`/`read`, which go through `root()`. The `holding` mode of `ClusterSchemas` is the grow's phase, as before.
- An empty answer taken as absent or as the own root. `IndexRecords` consumers: pool.cc:1062-1073 (nullopt or unknown means 503 "did not record"), :1280 (unknown), :1935-1949 (nullopt means "not all registered"), :1754 (false means 503 "not deleted") and search_views.cc:3051 (nullopt means 503 for the pattern). `tombstones` (index_delete.cc:765) retries on nullopt. Every one reads empty as unanswered, never as absent or own. The only null that also means own is `serving()`'s, and that one is N22.

No site decides root state outside `root()`, so the split clause does not trigger.

**2. Is the mechanism sound? Yes.**

- **Who blocks.** Only `at_node` blocks, through `root(&hold)`, and it keeps the hold across `f`. Its callers are pool chores, never a loop (server.h: "from any thread that is no loop"). `f` is `ShardMap::blocking`, bounded by `wait` (shard_map.cc:570). Every request-path reader try-locks: `serving`, `place_index` and the four reads. The loops that `f` waits on never take the swap blocking.
- **Who takes the swap exclusive.** `open_port` does, on the socket's thread, which `Server::quiesce` joins before `unreadable`. So does `unreadable`, on the stop's thread. No path holds the swap shared and then waits on the stop's thread. There is no inversion, and the stop waits at most one `wait` per chore in flight.
- **After unbind.** `readable` is cleared under the exclusive hold before `Node::unbind` closes the root and resets its parts, so every later `root()` answers unknown. That includes `test_the_leaves_end_at_the_server_stop`'s checks after unbind: unknown, nullopt and unanswered. The own branch of the four reads never touches the node. `place_index` uses the node after its try-lock is released, when it posts to `io(0)`, which is the shape it had before. In `join()`, `unbind` runs after the HTTP drain and Stop 3 (manager.cc:1573). An abandoned drain exits with `_Exit` before it (:1578-1585), so no placement is in flight at unbind.
- **The stop.** A closed node's root stays open through the drain. A chore reading it when unbind starts holds the stop for at most one bounded local read.

**3. Proof.**

- `test_a_closed_cluster_drain_completes_at_its_own_root` checks values, not only statuses. It checks each status, the files against each answer, the intents, and after the restart the record (absent or present), GET, `:count` and the other indexes. It requires all three mutations to complete, which option (a) promises.
- The bypass-root mutant (Xapiand:6c99d0690, `at_node` decides from `stopped`) fails it for the right reason in 261214-205139-ad1c79. That is the N20 signature: the pattern answers 503, then "DELETE /late/ after the quiesce: 503 ... it is not deleted", with `has_files("late") == !ok(deleted)` failing (files gone), an intent left, and after the restart GET 404 and `:count` total 0.
- The contributor's job for the test at Xapiand:030fa919d (261214-205147-509cdb) never ran. The tool cancelled it with "the code its mutation reverts, or its test, changed by a6a28c525d80 (tests/cluster/CMakeLists.txt, tests/cluster/test_cluster_process.py)". Those are files the mutant does not touch, so the cancel was a false positive, and campaign-v3 should hear about it. I resubmitted it as 261214-212249-1c6e62 (mutant Xapiand:0d726d1f3, `run_r7_n20_at_030.sh`, exit 0 only when the test runs and fails). It was still queued when I wrote this, and the lead reads it. The bypass-root mutant shows the same failure without it. My sixth re-check showed this exact DELETE failing at 030fa919d (261214-191823-7f1c14).

**4. My probes.** `run_r6_head.sh` passed at the quest head in 261214-211935-24e297, exit 0, in 289 s. `probe_stopped_delete`, `probe_quiesced` and `probe_closed_quiesced` each exited 0, and the late write passed 3 of 3.

**Evidence relied on.** My own jobs: 211935-24e297 at the head and, for the proof, the contributor's mutant job 205139-ad1c79, whose log I read. From the chain I used build 211538-415f72 (done, 0) and routing + async_check 211538-68d4ce (done, 0). These were still queued or running: TSan route, parity, crash loop, fan-out, multishard, schema record + test_index_delete_node, test_pool, root_close_in_flight x3, late write x3, and the R8 probe. The gates (211545-676593 and no-walk 211546-824891) were done with exit 0. CI 49469593939 (at Xapiand:46072e8dd) was in progress: E2E and TSan were green, and ASan+UBSan, Build + unit + smoke, ASan unit and TSan unit were still running. I relied on none of the unfinished jobs. The verdict assumes they pass, and root_close_in_flight on CI is the open one (64b670715).

**Not run.** N22's race on several nodes. N20 through a real SIGTERM drain: the probe calls `quiesce()` as `join()` does. Session: a subagent of the lead, not titled `xapiand · reviewer cluster correctness`. Probes are under `.scratch/xapiand/review-cluster-correctness/`: `run_r6_head.sh` (rerun as is) and the new `run_r7_n20_at_030.sh`.

## Eighth re-check (Commit: Xapiand:0e4476988)

Commit: Xapiand:0e44769886 (code; the quest head Xapiand:6be30d111 adds only journal commits)
Verdict: CHANGES
Date: 2026-12-14

| ID | Blocking | Kind | Finding |
|---|---|---|---|
| N24 | yes | defect | **The abort class has a fifth site.** `PoolReplicas::answer` (manager.cc:278-285) catches `std::exception` only. It runs every D5 replica call (found, join, leave) through `pool_.run_detached` (manager.cc:268-274). `run_detached` goes to `engine::Host::spawn` (pool.cc:1913), whose completion calls `std::terminate` on any exception (host.h:101-103). `leave_step` calls `leave_replica`, which rethrows every `engine::Error` from `drop_local` except `not_found` (pool.cc:1371-1376). `drop_local` raises `engine::Error` itself (pool.cc:1769, :1774) and through `pin` when the replica's index does not open (corrupt, busy, closed). `found_replica` and `join_replica` raise `engine::Error(errc::invalid)` at entry (pool.cc:1266, :1323). So a leave sent to a replica that does not open, which is the replica an operator most wants removed, aborts the node. That is the same SIGABRT that round 86's parity run showed, and it contradicts the class's own contract ("a step that throws answers the call `internal`", manager.cc:260-261). Fix: `catch (...)` with the description, as `failure_text()` does. Test: a D5 leave whose `drop_local` fails with an `engine::Error` other than `not_found` (a `drop_step` seam throwing, or a replica made unopenable) answers `internal`, and the process lives. Without the fix it must abort. |
| N25 | yes | defect | **root() now dereferences a node that a token create can free.** `root()` loads `readable` with no lock and then reads `node->closed()` (server.cc:599-604). `open_port` clears `readable` under the exclusive hold, then stops and deletes the closed node (`cluster->stop(); cluster.reset()`, server.cc:575-580). Readers no longer take the shared hold. A request reader that loaded the closed node's pointer before the clear can therefore run `node->closed()` after the delete. That is a heap use-after-free, and if the freed bytes read false, the request takes the open branch with a dangling node. At Xapiand:4705e7458 the try-lock made `open_port` wait for the reader, and the own branch never touched the node, so this window is new in round 87. No torn state is possible: open, own and unknown come from one pointer load. The defect is the lifetime. Fix options: (a) publish the state with the pointer, for example a tag bit for own in the published word, so `root()` never dereferences; (b) publish an `atomic<shared_ptr<Node>>` snapshot, which also closes the pre-existing `place_index` window that the journal notes. Test: a seam in `root()` between the load and the decision holds a reader while a token create replaces the closed node. Under ASan it must report the use-after-free without the fix. |
| N26 | no | gap | `ShardMap::again` arms a `steady_timer` on the home loop (`groups_.io(0)`, which outlives the node) and captures `this` for up to 1 s (shard_map.cc:329-340). The timer is neither cancelled nor guarded by an alive flag. `Node::unbind` resets `shard_map_` after two drain rounds (node.cc:516-526), and those rounds wait only for what is already posted, not for a pending timer. Production is safe only because `join()` drains requests and detached tasks before `unbind` (manager.cc:1400-1404, :1528, :1574), and the closed node that `open_port` replaces always leads, so it never retries. A test server stopped mid-lookup would hit a use-after-free. Suggest the `alive` flag pattern (node.cc:337) or cancelling the timer at `quiesce`. |
| N27 | no | gap | Fails-without coverage of the class fix: the new node case covers `nudge`'s inline leave and `met`'s detached leave. The `reconcile` catch (index_delete.cc:791) and the `wake_index` catch (pool.cc:1722) have no case that fails without them. The case checks 204 and that `met` ends, but not that the DELETE's own leave was logged, and not the files and tombstone left behind. N24's test can carry `wake_index`. |
| N28 | no | nit | Same class, no abort, outside the leave path: `ClusterSchemas::attributes` (manager.cc:211-216) catches `std::exception` only. An `engine::Error` from a schema read then fails the whole grow (through `ended`'s `catch (...)`) instead of answering nullopt for that index. Out of the quest's file set: `Periodic`'s tick (control_plane.h:152-155) and `signal_loop` (manager.cc:724-728) would end their loops on an `engine::Error`. I did not show that either one reaches one. |
| N22 | no | gap | Closed as the journal states it: contention can no longer read as unknown, because request readers take no lock. The `serving()` null-for-own shape of the seventh re-check stands as the owner's call. |
| N20 | no | defect | Still closed by mechanism: `readable` is still set in `start_node` and cleared only under the exclusive hold (server.cc:289, :577, :616). Not rerun: the chain's test_index_delete_node job is queued. |
| N13, N17, N18, N19, N21, N23 | no | - | Untouched by the range. |
| N16, R8, N15, N10, N11, N12 | no | - | Stand as in the seventh re-check. |

**1. The class sweep.** engine::Error is deliberately not a `std::exception` (error.h:105-109). Only search_host.cc and search.cc in src/cluster raise or name it. Every other raise is in database/, engine/ and handler code. What can abort the process is a detached root that terminates on an exception, so I listed every detached entry point:

- `engine::Host::spawn` terminates (host.h:101). Callers: `control::Tasks::spawn`, whose `counted` catches `...` (control_plane.h:85-93), so it is safe for every `_rx->tasks.spawn` (manager.cc:755, :781, :964, :1192) and `Periodic`. `DatabasePool::run_detached` (pool.cc:1913) does not wrap, and its callers are listed next.
- `run_detached` callers: `ClusterSchemas::run`, whose `ended` catches `...` (manager.cc:217-224): safe. `PoolReplicas` found, join and leave (manager.cc:268-274): **N24**. `index_delete::reconcile` (manager.cc:1204): the round's fix, and the `tombstones()` await outside the try does not throw. `wake_index` (pool.cc:1709): the round's fix. `met` (index_delete.cc:744): the round's fix. `autocommit_and_rearm` (handler.cc:4040): `autocommit` catches `engine::Error` (shard.cc:1930), and `pin_chore` swallows everything except `task::cancelled`, which needs a cancel token that this caller does not pass: safe.
- `Detached` coroutines (pool.cc:557, used at :1866 for the catalog shutdown): out of the cluster quest, and not read further.
- `task::spawn` with a completion: all 17 sites take the `exception_ptr`. Those that rethrow it catch `...` (node.cc:300-307) or ignore its type (write_route.cc:317-323). membership_node.cc:561 catches `Refused` and `std::exception` only, but `dial_seed` reaches no engine code.
- Work-pool chores capture `...` and hand it to their awaiter (pool.cc:139-145). `DatabasePool::wake`'s post (pool.cc:1700-1705) calls `ReplicaList::lookup`, which raises only std types.
- asio handlers in src/cluster (node.cc's writer posts at :175, :237, :254, :371, :393, :455): they reach state files and the journal open, never engine code.

The script `.scratch/xapiand/review-cluster-correctness/catch_sweep.py` lists all 165 catch chains in src/ that have neither `engine::Error` nor `...`. Its output is in `catch_sweep.out`. I read the detached and async ones. The rest propagate to an awaiting request, and the HTTP layer catches every exception there.

**2. Re-sending safety: sound.** `again_after` (shard_map.cc:268-293) re-sends a write only on these failures:
- `expired`: the lane maps `Outcome::timed_out`, which is raised only while `!c.called`, before the Call frame is queued (consensus rpc.h:752-758, rpc.cc:206). A deadline after the send is `cancel` plus `deadline_exceeded`, which maps to `timed_out` (rpc.cc:192, :200), and that is never re-sent.
- `not_connected` and `not_processed`: raised only for calls never put on a connection, or above the peer's drained id (host_transport.h:1405-1409, :1430-1434; rpc.h:384, :864-867).
- `overloaded`: the peer's serving bound refused the call before any handler ran.
- `not_leader`: placement's handler raises it only at the `!leads()` check, before `answer` runs (shard_map.cc:384-387). It is the only `not_leader` source for `Method::placement`.

This set is the transport's own `retry_safe` contract (rpc.cc:116-130) without `unknown_method` and `protocol`, and write_route.cc:197 uses the same contract. `unavailable` ("the root did not answer", which can come after a proposal), `timed_out` and `aborted` are never re-sent for writes, and neither is a malformed reply. Independently of that, the delete's tombstone and the leave's ack are `replace_attributes` at a read stamp (index_delete.cc:626, :703). A second apply would answer conflict, never apply twice. So a double-applied delete or leave cannot happen.

**3. root() without a lock.** A torn read is impossible: the state is one `atomic<Node*>` load, and own or open is `Node::closed()`, an immutable option of that node (node.h:154). This keeps `open_port`'s `closed = false` from pairing with the old node. The lifetime is not safe: see N25. The open node is destroyed only at `unbind`, after the drains, so the window exists only at the token create, which runs while requests are live.

**4. Proof.** I read the mutants. Xapiand:28f5d4f79 differs from Xapiand:4705e7458 only in the tests and the test-only `exclusive_for_test`. Xapiand:ff75fcb2c re-adds the try-lock to Xapiand:0e4476988 and changes nothing else. Each case should fail for the right reason:
- The unanswered-leave case at 28f5d4f79 should fail: the ack's `engine::Error` escapes `nudge` (DELETE 503), or `met` aborts the binary.
- The swap-hold case should fail at both mutants: the try-lock under the exclusive hold answers unknown, not closed.
- `delete_leader_down` at 28f5d4f79 should fail: a single 2 s ask of the killed leader answers 503.

All four jobs (261214-225417-9c16c2, -225419-bef196, -225421-a89591, -225424-c0b99b) were still queued, so the lead reads them: each counts only with a FAIL of its named case, and for a89591 the log should show the 503 "did not answer", not a fixture failure.

**Evidence relied on.** The code at Xapiand:0e4476988 and the mutant diffs. The no-walk gate 261214-225333-55d053 was done with exit 0. The build 261214-225319-ac9e24, both parity copies (225321-f9d05a, 225350-d5f36b) and the rest of the chain were queued. The cluster gate 225332-832edf was running. CI 49483250805 at Xapiand:1f76d3ae0: E2E green, the other five jobs in progress. The verdict does not cover them. delete_writers and delete_down, round 86's failures, are proven only once the parity copies pass.

**Not run.** No probe job: N24 and N25 rest on the file:line chains above, and their fix tests are the proofs. N26's teardown race. Session: a subagent of the lead, not titled `xapiand · reviewer cluster correctness`.

## Ninth re-check (Commit: Xapiand:f9ec62863)

Commit: Xapiand:f9ec62863 (code; the quest head Xapiand:11e1943a9 and d3a166a6a add journal commits only)
Verdict: CHANGES
Date: 2026-12-14

This is the closure-first re-check of the second converge decision. **I found no defect in either class.** Class 1
(the root view) and class 2 (detached answers) are closed in the code at f9ec62863. Every site is listed below. The
one blocking row is a proof gap: the design check's required item 2, the place_index window's interleaving, has no
test and no mutant. All the round's evidence was still queued when I finished.

| ID | Blocking | Kind | Finding |
|---|---|---|---|
| N29 | yes | gap | **Design check item 2 is missing: no case forces the place_index interleaving, and no mutant proves the re-check.** The round has item 1 (`test_a_root_read_across_the_first_token_never_reads_the_node`, M3) and item 3 (`test_a_placement_in_flight_holds_the_first_token`, M4). It has no case in which a placement resolves on the home loop while `open_port` publishes `closing`. That is the Dekker pair at server.cc:658-664: `count.fetch_add`, then `word.load() != w`. Delete that re-check and every existing case still passes. By reading, the window is closed: the request path gets no node for `own` (server.cc:655-656), and the home-loop resolution and its use run in one handler under the count. Without the re-check the result is a lost answer, not a use-after-free. The late placement's `place` post is queued behind `Node::unbind`'s `map->stop()` (node.cc:522-530), so the alive flag drops it with the PUT's `done` (shard_map.cc:774-777). The fix's test: park the home loop's `root(nullptr, &placing)` at `Server::root_step` after its load (a thread-local armed on `groups->io(0)`), run a token create until `!server.closed()` (open_port is then inside `Node::unbind`, waiting on the home loop), and release. The PUT must answer 503 unknown at once. Mutant: drop the re-check, and the PUT gets no answer within the case's bound. Proof only: this is not a class-1 defect. |
| N30 | no | gap | **N26's residual is foreign-thread reads of `this`.** The alive flag covers every home-loop handler, which closes N26 as it was named (`again`'s timer). Two outer callbacks still read `this->home_` off the loop: `found_at`'s `heard` (shard_map.cc:952, called from the pool's control loop or the rpc thread) and `ask`'s unary callback (shard_map.cc:364). For the closed node the count covers both, because `heard` holds `answered`, which holds the placement's `done` and its `Placing`. For the open node the drain contract covers them. Fix: capture `home = home_` by value. Under M4 this read is the use-after-free the design check expected (ASan in `heard`). M4 runs without ASan, so that job will not show it. |
| N31 | no | gap | When the alive flag is false, a dropped handler destroys its `done` without calling it (`place`, `lookup_until`, a found's answer). The awaiting `task::await_asio` (manager.cc:1774) never resumes. This is reachable only past the drain contract, or with the count removed (M4). |
| N32 | no | gap | `task::cancelled` → `unavailable` is sound for every caller today. The only remote sender is `found_at` (shard_map.cc:990), which re-sends on any failure until its deadline, as it did on `internal`. The local adapter (shard_map.cc:983) keeps the outcome only. No `replica_join` or `leave` sender exists in src/. `unavailable` is `retry_safe()` (rpc.cc:116-120), so a future sender would re-send a step that a cancel cut short. `leave` tolerates this (`not_found` is tolerated); `replica_join` would need its own check. Worth a line in shard-rpc.md "Detached answers". |
| N33 | no | gap | M2 removes both catches (`answer`'s and `counted`'s). `answer`'s own catch-all is therefore not shown to be load-bearing on its own. With `counted` catching, a narrow `answer` would leave the call unanswered, and the case's 20 s `eventually` would fail, so the case already covers it. A one-catch mutant would show it. |
| N34 | no | gap | M4's failure depends on timing: the token answered within 500 ms (`waited` false), on a non-ASan build. On this host the token create itself could take longer than 500 ms, which would make the mutant pass. Under M4 the PUT may also never be answered (N31), so `writer.join()` can hang until ctest's timeout before the "did not wait for" line prints. M4 counts only with that line in its log. A timeout without the line is not the named failure. |
| N35 | no | nit | The design check folded the placement count into `SchemaMoves`' hold as one gate. The round builds a second gate (`Placements`, its own mutex and condvar) and runs it inside the moves hold (grown → open_port before `moves->release`). Correctness holds either way. The shape is the design lens's call. |
| N36 | no | nit | Same class, not detached: `Server::~Server` catches `std::exception` only (server.cc:792). An `engine::Error` from `stop()` would terminate in a destructor. `stop()` reaches no engine code that I found. |
| N37 | no | nit | The search part's null `exception_ptr` (node.cc:300-303) now answers `internal` "part answered nothing", which is correct. It has no case. |
| N24, N25, N27, N28 | no | - | Closed: see 1 and 2 below. |
| N26 | no | - | Closed as named. Residual in N30. |

**1. Class 1, the root view: closed.**
- *The word.* `root()` does one acquire load (server.cc:635) and derives node, own and closing from the bits. It never
  dereferences the node. `static_assert(alignof(Node) > 3)` holds the tag. There are four writers: `start_node`
  (:311), `open_port` (:598, :605, :610) and `unreadable` (:673), every one on the socket's thread or under the
  exclusive hold. `quiesce` stops the control socket before `unreadable` (:819-820), so `open_port` cannot interleave
  with a stop.
- *Every site:*
  - `serving()` (:745; ask, up, route, route_stream, replace_attributes) uses only the open node, by the drain contract.
  - `shards` (:862), `record` (:888), `read` (:905) and `tombstones` (:914) answer `own` without the node, and the open node by the drain contract.
  - `Records::at_node` (:684) takes `own` with the node only under `keep`. `open_port`'s exclusive hold waits for it. Its bodies (record_index, read_index, drop_index, index_paths) are synchronous. drop_index's late `forget` post is checked against the alive flag and is FIFO-ordered before `map->stop()`.
  - `place_index`: the request path pre-checks with no node (:708). The home loop resolves it counted (:716).
  - `grow` (:538) uses `cluster->shard_map()` on the socket's thread, the writer of `cluster`, inside the moves hold.
  - `running` (root_asks, port, cache_drops, and the control routes at :325-509) is set only for the open node (:317) and cleared under the hold (:675).
  - `Server::closed()` reads the flag, not the node.
- *The count, from resolution to the last continuation.* `Placing` lives in `place`'s `done`. It moves into
  `Founds::done` (shard_map.cc:829), and `state` is held by `settle`, `finish`, `answered`, every `heard` (outer and
  posted), every backoff timer and `found_here`'s chain. Every error path in `place` (unknown, not decoded, not
  present) answers and destroys its closure. Cancel paths are covered too: a dropped post, a destroyed timer or a found
  task destroyed unrun destroys `done`, and `Placing`'s deleter (holding the `Placements` shared_ptr) decrements. That
  is safe after `~Impl`.
- *The Dekker pair.* All four accesses are seq_cst: `word = closed | closing` (:598), then `count.load()` in
  `drained` (:147); `count.fetch_add` (:659), then `word.load()` (:660). Either `open_port`'s load sees the count, or
  the placement sees the word changed. ABA does not arise: after the swap the word never carries `own_bit` again, and
  the only return to `w` is the bound's restore, where the node serves on. `done()`'s decrement-then-lock-notify
  cannot lose the wakeup against the predicate wait.
- *The 15 s bound and the 503 ordering.* The bound is 15 s, past `ShardMap::wait`'s 10 s (shard_map.h:133). What
  can outlast it is a found step that hangs, which then refuses the token. `drained` and `replace_marker` run before
  the marker exists. On either failure the word is restored and the exception goes up to `grown`, which answers 503
  `refused: a placement in flight did not end; try again` (:396-398). That means no marker, `closed` unchanged, and
  the moves hold released.
- *Lock order.* `drained` takes the Placements mutex with no swap hold. `done()` runs on the home loop and pool
  threads, never under a swap hold. `Node::unbind`'s posted `map->stop()` runs on the home loop, which `open_port`
  (socket thread) and the stop (manager thread) never occupy. There is no cycle.
- *N26.* The alive flag is the home loop's own: it is written in `stop()` on io(0) and read only in io(0) handlers.
  Residual in N30.

**2. Class 2, detached answers: closed.** The sweep is rerun at f9ec62863 (`catch_sweep.py` over the worktree's src,
which is byte-identical to f9ec62863). The output is
`.scratch/xapiand/review-cluster-correctness/catch_sweep_f9ec62863.out`: 155 chains, against 165 at 0e4476988. The
ten that left are membership_node.cc:562, node.cc's six writer posts (:175, :237, :254, :371, :393, :455), and
manager.cc:204 (`attributes`, N28), :282 (`answer`, N24) and :727 (`signal_loop`). The detached paths from the eighth
sweep:
- `Host::spawn` (host.h:100) has two callers. `Tasks::counted` catches `...`. pool.cc:1926 `counted` now catches `...`
  and logs `cancelled` apart. Terminate is kept.
- `run_detached` callers: ClusterSchemas (manager.cc:171), found, join and leave (:272-278), reconcile (:1222),
  wake_index (pool.cc:1715), met (index_delete.cc:744) and autocommit_and_rearm (handler.cc:4040). All of them now run
  under `counted`'s catch-all, and the inline path (pool.cc:1985-1991) catches everything.
- `answer` catches cancelled, then `engine::Error`, `std::exception` and `...`. Each answers. `done` is called
  outside the try, so a throwing `done` would end in `counted`'s catch.
- The membership dial completion (:570) and node.cc's writer posts all catch `...` now.
- The search parts' completion (node.cc:290-309): the null `exception_ptr` answers `internal` (N37). The rest of the
  chain ends in `...`.
- `Detached` (pool.cc, catalog shutdown) is unchanged and outside the class (C5).
- The remaining chains in the output propagate to an awaiter, as in the eighth sweep. Among the cluster rows,
  manager.cc:1257 is a chore, and chores hand `...` to their awaiter. pool.cc:1708 is `wake`'s lookup (std types).
  server.cc:792 is `~Server` (N36).
- The `ReplicaResult` change at every callback site: `serve_one` (replica_calls.cc:45) maps `failure`.
  `found_at`'s local adapter (shard_map.cc:983) keeps the outcome. The test fakes (test_index_delete_node.cc,
  test_rpc_methods.cc, test_cluster_node.cc, test_cluster_parity_placement.cc) build against the implicit
  constructors. `done(std::nullopt)` still means `internal`.

**3. The design check's seven items.**
- Item 1: present. The root read is parked in `root_step` across a token create. Mutant M3 (`!node->closed()`) runs
  under ASan, slot xapiand-cluster-mutant-asan. The seam sits between the load and the decision, so the mutant reads
  the freed node: the right reason.
- Item 2: **missing (N29).**
- Item 3: present. The found is held by `replica_step`, and the token waits ≥ 500 ms. M4 drops the wait. See N34
  for how to read the job.
- Item 4: present. leave (`drop_step` raises busy), found and join (`replica_step` raises corrupt) each answer
  `internal`. M2 aborts.
- Item 5: present. A posted `run_detached` raising `engine::Error` is logged, and `detached()` returns to 0. M1
  (`counted` without its catch) aborts.
- Item 6: present. shard-groups.md "The root view" (the table of the two grace periods), shard-rpc.md "Detached
  answers", index-delete.md.
- Item 7: queued. The parity copies are 261214-234856-0a79b7 and -75af27, and the cluster gate is
  261214-234906-ab3115.

**4. No new defect in the diff.** Lock order and the count are in 1. Lifetimes: place_index's post captures
`Records` (in `Impl`) and `options.groups`. It runs before `Node::unbind`'s drain rounds, which is where the old
capture of the node ran too. `Node::unbind`'s new promise wait runs on the socket or stop thread, never on io(0)
(async_allowlist row 2 → 3). `replica_step`'s seam is one atomic load per call. `root_step` is one atomic load per
`root()`. The ReplicaResult change is in 2.

**Evidence relied on.** The code at Xapiand:f9ec62863, the mutant diffs Xapiand:eb6784076 (M1), Xapiand:11d7e11c1
(M2), Xapiand:6115bb644 (M3) and Xapiand:b6e8402de (M4), each against f9ec62863, and the rerun sweep. When I
finished, all of the following were still queued: the build 261214-234854-3e438d and its chain, the ASan cases
261214-234928-ec4950, and the mutants 261214-234934-f949cd (M1), -234937-ba8660 (M2), -234931-64710c (M3) and
-234940-ba3064 (M4). CI 49491517312 had Build + unit + smoke, E2E and both TSan jobs in progress, and ASan + UBSan
queued. The verdict covers the code only.

**Pending, for the lead to read.**
- Each mutant counts only with a FAIL of its named case: M1 and M2 SIGABRT in `test_a_replica_call_that_fails_answers_internal`; M3 an AddressSanitizer use-after-free in `root()`; M4 "did not wait for" (N34).
- ec4950 is clean under ASan.
- The chain and both parity copies (delete_writers and delete_down, round 86's failures) are green.
- CI is green.

**Not run.** I ran no probe job: the host had 99 jobs queued, and N29 is a missing test, not a failing probe. I did
not run N30's off-loop read under ASan. Session: a subagent of the lead, not titled
`xapiand · reviewer cluster correctness`.

## Tenth re-check

Commit: Xapiand:6c9c47510
Verdict: CHANGES
Date: 2026-12-15

Scope: round 90 only (one request deadline, `cluster::request_budget`), diffed against the round-89 head c276fbf1e.

**1. One deadline, really: not on the read path.** The write path at a non-replica node is bounded. pass_gates' record
read runs first, from arrival, for at most `lookup_budget` (6 s). resolve's root reads and the placement take
`request.begins + request_budget` (manager.cc:1761/1779/1793, shard_map.cc:731/791/821/828). route_write checks the
deadline before every attempt (write_route.cc:268-277). A single-index write therefore answers by 8 s, plus one
late_rule extension when the loop is late. `follow_record_impl` resolves `.xapiand/indexes`, which is node_local, so
it makes no root read. The placement now ends by begins+8, before ShardMap::wait's 10 s and inside open_port's 15 s
drain (ruling 1). The read path still keeps fixed budgets of the same class:
- The search fan-out (handler.cc:1769 → fan_out → search.cc:286, :352) asks each part with
  `FanoutOptions::attempt`, a fixed 30 s from when it is sent (search.h:136). It makes two attempts per round over two
  rounds (statistics, then the search). `ServerMap::shards` starts a fresh `now + request_budget`
  (search_host.cc:613). Node::ask uses the same transport, so a search whose first replica is a dead node not yet
  marked down holds its pending call for 30 s, exactly as round 90's forward did (T1).
- pass_gates reads each path's record in sequence, and each read waits up to its own 6 s (search_views.cc:2913-2920).
  A read does not stop at `unknown`, so with the root unreachable a read naming N indexes waits about N × 6 s before
  resolve (m2's log puts one budget at about 5.5 s) (T3). For a write the exception holds: it is first on the path,
  so it ends by 6 s, and a write throws at the first unknown.
- Schema reads (Server::record → stamped, 6 s) run at the serving node after resolve and hit the record that
  pass_gates cached. The uncached cases (a foreign schema's index, schemas_lru.cc:185's save placement, and pool.cc's
  first-open record_index/read_index through `blocking`) start fresh budgets (N-c).

**2. 503 vs 504: sound, and consistent with A2.** The transport's `rpc::Outcome::timed_out` comes only from a call
that never reached a connection: a pending one (host_transport.h:1705-1722) or a lane call whose Call frame was never
queued (rpc.h:755-758, and stop() at rpc.h:455-458 with `!c.called`). rpc.cc:206 maps it to `expired`, which is
never_ran. A called call that passes its deadline ends `cancel`/deadline_exceeded, which is `Fault::timed_out`
(rpc.cc:200). That is not retry_safe, so it answers 504 with an unknown outcome. A Call frame that is queued but not
yet written counts as called, the conservative side. route_write's top-of-loop break follows only a `not_leader` or a
never_ran failure, so its 503 Retry-After never covers a write that may have applied. A2 says "503 with Retry-After
under no quorum or on a second miss; a cancelled proposal answers an unknown outcome", and this matches it.

**3. The equal-share split: not starving, and not tested.** The first forward gets half of what remains, and the
retry gets everything left after it (write_route.cc:283), so a dead hint cannot take the retry's share. The transport
does not fail fast. It ends pending calls on a failed dial only for a fetch's second ask (host_transport.h:1436-1445),
so an ordinary call to a routed dead node stays pending until its deadline. That makes the split the mechanism that
fixes round 90's defect. The test does not reach it, though. test_deadline's dead hint is node 4, which is not routed,
so `place()` answers `not_connected` at once (host_transport.h:1403-1405; the journal's own "no replica connects, 503
after 0 ms"). No pending call is ever held, and m1 (the forward ignores the deadline) is killed only by the stall case
(T2). Fail-fast on a failed dial would cut the dead-hint latency, but it is the consensus transport's to make (shared
with Detent), and the split is still needed for a host that drops SYNs (N-d).

**4. Proof: read what has landed; everything else is pending.**
- Landed: no-walk gate 261215-024624-421bda, exit 0.
- Running: cluster gate 261215-024624-b35565.
- Queued: m1 261215-024606-54cd24 (`deadline` at Xapiand:31a4fd3ae; the diff is exactly the forward's 30 s
  deadline); m2 261215-024609-8cf19d (`lookup_deadline` at Xapiand:5d3d98946; the diff is exactly shards' lookup at
  `lookup_budget`); the route cases 261215-024559-047acf; the `^cluster_` copies 261215-024538-c9c592 and
  -024601-bbb412.
- CI 49522372130 (head e6ccefb81): Build + unit + smoke in progress; E2E, both TSan jobs and both ASan + UBSan jobs
  queued.
- For the lead to read: m1 counts only with `FAIL test_route.cc:539` (the stall case's 504 or its time), and m2 only
  with `FAIL test_route.cc:555`. Both `^cluster_` copies must show routing's failover with every answer 2xx or 503 +
  Retry-After within 10 s.
- My probe 261215-025414-93fac4 (slot xapiand-cluster-review-r90; script
  `.scratch/xapiand/review-cluster-correctness/r90_split_mutant.sh`) removes the split, so the forward takes the
  whole deadline, and runs `deadline`. It was queued behind 44 jobs. If it passes, it confirms T2. Once T2's test
  lands, it must fail.

| ID | Blocking | Kind | Finding | Evidence | Fix |
|---|---|---|---|---|---|
| T1 | yes | defect | The search fan-out keeps a fixed 30 s per attempt (two attempts × two rounds), and `ServerMap::shards` starts a fresh 8 s. A search whose first replica is a dead, routed node waits 30 s on the pending call: round 90's defect on a read's path. | search.h:136, search.cc:286/:352, search_host.cc:613, handler.cc:1769; transport hold host_transport.h:1417/1705-1722 | Pass the request's deadline (`request.begins + request_budget`) into fan_out. Each round and attempt takes an equal share of what remains, as route_write's do. Test: a search whose first-ordered replica is routed but never connects answers from the next replica within a 1 s budget, with a mutant on the fixed attempt that FAILs it. |
| T2 | yes | gap | The equal-share split, the fix for the held call, has no fails-without test. test_deadline's dead hint (node 4) is not routed, so it answers `not_connected` at once and never holds a pending call. Removing the split passes every case. | test_route.cc:503-517; host_transport.h:1403-1405; journal "503 after 0 ms"; probe 261215-025414-93fac4 (pending) | Add a case whose hinted node is routed but never accepts, so its call is held pending (budget 1 s): node 2 serves, 2 forwards, under 1.5 s. Mutant: the forward takes the whole deadline (503 at the top-of-loop check) and FAILs it. |
| T3 | yes | defect | pass_gates reads each path's record in sequence, each read with its own 6 s. A read across N indexes with the root unreachable waits about N × 6 s before resolve, past the 8 s budget and the client's 10 s. | search_views.cc:2913-2920; shard_map.h:179; m2's "unknown after 5504 ms" | pass_gates takes the request's deadline: Server::record/stamped with `min(lookup_budget, deadline)`, or the reads issued together. Test: a read over 3 indexes with no root leader answers within the budget, with a mutant restoring the per-read budget. |
| N-a | no | gap | The in-place serve at a leader (no forward) has no request deadline. A cut-off leader is bounded by CheckQuorum stepping it down within election_max. Not run. | core.h:1569; http_relay.h:57 | Name it in shard-groups.md's deadline paragraph. |
| N-b | no | nit | The tombstone path (index_delete::gone: nudge 5 s, leave, a 6 s read) and `gates.write` behind a delete keep their own bounds. These are rare paths, and the route that follows answers 503 at once once the deadline has passed. | index_delete.cc:504, :757; search_views.cc:2928-2940 | None needed now. |
| N-c | no | nit | Fresh budgets at the serving node on uncached paths: a foreign schema's record read (6 s), schemas_lru's save placement (default `now + 8 s`) and pool.cc's first-open record reads (`blocking`, 6 s). | schemas_lru.cc:185; manager.cc:1750-1752; pool.cc:1062/1070; shard_map.cc:643 | Thread the deadline when the read path is fixed (T1/T3). |
| N-d | no | nit | Each write spends half its remaining budget (about 4 s) on a dead hint until membership marks the node down. The transport ends pending calls on a failed dial only for a fetch's second ask. | host_transport.h:1436-1445; write_route.cc:302-304 | Optional: fail pending calls on a refused dial in the consensus transport (coordinate with Detent), or mark a never_ran target in LeaderHints. |
| N-e | no | nit | route_stream's single forward takes the whole deadline plus 1 s/MiB, and each bulk part gets a fresh 8 s. Both are deliberate and documented. | write_route.cc:430/525; search_views.cc:2135-2136 | None. |

**Not run.** I did not run a process-level probe of T1 or T3 (the host had 44 jobs queued); both are code reads
against the transport hold that round 90's own failure log shows. I did not check the shard-groups.md wording beyond
the deadline paragraph's claims. Session: a subagent of the lead, not titled `xapiand · reviewer cluster correctness`.

## Eleventh re-check

Commit: Xapiand:42ff25864
Verdict: CHANGES
Date: 2026-12-15

Scope: round 91 (the third converge decision: one request deadline), diff 6c9c47510..42ff25864, closure first.

**1. Closure: one blocker.** Each HTTP view makes the deadline once (`deadline_of(request)`, search_views.cc:162-166)
and passes it down: pass_gates (`share(D, 2)`), expand_paths (`share(D, 3)`), resolve and wide_search::resolve, fan_view
(a share per shard), routed_elsewhere, and `DatabaseHandler::deadline` for the schema record read, the fan-out and the
script's foreign read. Every value is a `time_point` passed by value, so no lifetime crosses a coroutine. My grep
(`now() +`, `request_budget`, `lookup_budget`, `seconds(`) over the named trees matches Doing 91's table except one site.
The table says "lookup_budget ... the pool's registration and the node's own reads". That is not true of
`ShardMap::lookup` (shard_map.cc:300, `now + lookup_budget`): `ShardMap::replace_attributes` uses it
(shard_map.cc:528-538), and that is a write's schema save. The chain is `SchemasLRU::set` (schemas_lru.cc:1104) →
`_update` → `record_schema` → `records->replace` (schemas_lru.cc:439) → `ClusterSchemas::replace` (manager.cc:160-162)
→ `Server::replace_attributes` (server.cc:899-904) → `ShardMap::replace_attributes` → `lookup`. The chain has no
deadline parameter anywhere, so this wait can never honor the request's deadline. It runs on every write that adds a
field to a recorded index, after a schema record read that does take the deadline (schemas_lru.cc:499). If the root's
leader stops answering between the two calls, the write waits a fresh 6 s on top of what it has spent. When the
receiving node serves in place, the client waits too. When it forwards, its forward's share still bounds the answer
(504), and the serving node works on. The other fresh bounds I checked are background or named:
- server.cc:371 is the token control route, which makes one 5 s bound at its own entry.
- manager.cc:1251 is the start-up registration.
- server.cc:582 is move_schemas, the port opening.
- shard_map.cc:653/665/685 are the pool's first open (N-c) and drop.
- `Server::read` is called only by index_delete (N-b).
- handler.cc:1698 is the 30 s fallback for a handler that no view made.
- pool.cc:1951 is register_indexes.
- index_delete.cc:657 is N-b.
- search_views.cc:2154 is the bulk parts (N-e).

**2. Shares: they reserve attempts that cannot happen.** By default every shard has one replica (`opts.num_replicas = 0`,
opts.h:79; `num_replicas + 1`, index_resolver_lru.cc:452).
- Search: `round` gives every attempt `share(deadline, 2 - attempt + later)` (search.cc:185). A slot with no next replica
  (`slot.at + 1 < slot.order.size()` is false, search.cc:206) fails for good after attempt 0. So a remote part of a
  default index gets half of what remains in the search round and a quarter in the statistics round. The rest is held
  for an attempt that never comes. A part that needs between about D/2 and D answers as a failed shard (partial) on a
  healthy cluster. In round 90 the same part had 30 s per attempt and answered whole.
- Writes: route_write's forward takes `share(deadline, max_attempts - tried.size())` (write_route.cc:283) even when
  `untried()` has no other replica. A forward to the only replica that needs more than half answers 504 with an unknown
  outcome.
- The other shares do not starve anything. pass_gates' half and expand_paths' third end early when the root answers, and
  `share` gives what they leave to the next step. On a healthy cluster about 8 s remains at the forward, of which the
  forward gets half under rf 1 (S1).
- Probe 261215-042334-904eb5 (`.scratch/xapiand/review-cluster-correctness/r91_rf1_share.sh`, slot
  xapiand-cluster-review-r91, light) adds an rf-1 case to test_search. Node 2's part needs 700, 1100 and 1500 ms of a
  2000 ms budget. It was queued behind 38 jobs. The expected result at this head is 700 ms whole and 1100 and 1500 ms
  partial (FAIL). With S1's fix, all three answer whole.

**3. Answers past the deadline: sound.** route_write's outcome logic is unchanged (the tenth re-check's item 2 holds), and
only the share call moved. A search past its deadline names the shard in `_shards.failed`, as search.h and
distributed-search.md say. An unknown shards read becomes one failed slot (search.cc:239-247), never a silent omission.
The Lua foreign read is sound. `compile` throws from `read_foreign_script` before the document is indexed, so the write
fails with nothing applied. The read takes the handler's deadline, which a forwarded write's serving-node view sets
(write_document_view).

**4. Proof: read what has landed; most is pending.**
- Landed: t2 261215-041404-ee93ef, `FAIL test_route.cc:568`, `:569` and `:570`, "dead_hint: 503 after 1002 ms". It counts,
  and T2's routed-never-accepting hint is in (loopback listener). no-walk 261215-041416-293650 exit 0.
- Running: build 261215-041341-ac77c8.
- Queued: t1 -041406-dcf2a4, t3 -041408-f5dd49, t4 -041411-cda775 (each counts only with the FAIL line in Doing 91's
  table); new cases -041355-20f5cc; route cases -041348-80952c; every cluster test -041350-cf0a7b and -041351-c28cf1;
  cluster gate -041416-4875c2; ASan -041528-b18c61; TSan -041454-2f8ca6; and the rest of the chain.
- CI 49537802949 (at 47bee9210): all six jobs in progress.

**5. The diff's signatures.** wide_search.h's `resolve`, processor.h's `compile(script, deadline)` (no default) and
script_names.cc's two calls are consistent. The three files are in the set as of master ac479b52b.

| ID | Blocking | Kind | Finding | Evidence | Fix |
|---|---|---|---|---|---|
| U1 | yes | defect | A write's schema save waits a fresh `lookup_budget` (6 s) at the root, not the request's deadline. That is a request-path wait on a fresh bound, missing from Doing 91's table, whose "node's own reads" claim it contradicts. | schemas_lru.cc:439; manager.cc:160-162; server.cc:899-904; shard_map.cc:528-538, :300 | Thread the deadline through `SchemaRecords::replace`, `Server::replace_attributes` and `ShardMap::replace_attributes` into `lookup_until`. index_delete's callers may pass their own bound (N-b). Test: a ShardMap with no root leader, replace_attributes by t0 + 1 s, unknown within 1.5 s, with a mutant restoring `lookup` that FAILs it. |
| S1 | yes | defect | The shares count attempts that cannot happen. Under rf 1 (the default) a search part gets half of the search round (a quarter of the statistics round) and then fails for good. A write's forward to the only replica gets half. So a part or forward that needs between D/2 and D answers partial or 504 on a healthy cluster, which is a regression from round 90 for searches. | search.cc:185, :206; write_route.cc:283, :235-243; opts.h:79; index_resolver_lru.cc:452; probe 261215-042334-904eb5 (pending) | Count only the attempts that can still happen: for a node's slots, `min(2 - attempt, order.size() - at)` plus `later`; for a write, the attempts `untried` can still name. Test: the probe's rf-1 case (1100 ms of 2000 ms answers whole), with a mutant restoring the fixed count that FAILs it. |
| N-f | no | nit | `Request::begins` is set when the Request is built, so a slow body upload spends the deadline before the view runs. That follows the decision's "from its arrival". | search_views.cc:3563, :165 | The owner's call: keep it, or start the deadline when the body ends. |
| N-g | no | nit | A forwarded request's serving node makes a fresh deadline at its own arrival. The forwarder's remaining share is not carried, so the serving node may work for up to 8 s after the forwarder answered 504. This matches "RPC entry" in the decision. | search_views.cc:165; write_route.cc:283 | Optional: carry the forward's deadline in the relay. |
| N-h | no | nit | fan_view's sequential equal shares give the first of N shards D/N. One slow relay fails while time remains for it. This is the same family as S1, but sequential. | search_views.cc:1144-1153 | Count the shards still to come only when each has a fallback, or give each relay what remains minus a floor for the rest. |

**Not run.** I made no process-level probe of U1. Its chain is direct calls with no deadline parameter, which settles that
it cannot honor the request's deadline, and it runs whenever a write changes a recorded schema. I stopped at the closure
blocker, as the decision's order asks, after S1 had already surfaced. Session: a subagent of the lead, not titled
`xapiand · reviewer cluster correctness`.

## Twelfth re-check

Commit: Xapiand:4afcccfff (code at Xapiand:3ca58ad13; 4afcccfff adds only the ctest names)
Verdict: CHANGES
Date: 2026-12-15

Scope: D205, S1 and U1 only, diff 42ff25864..4afcccfff.

**1. S1: fixed.** The search's `possible` (search.cc:147-151) counts `min(2 - attempt, left)` in this round plus
`later * min(2, left)` for the rounds after it, where `left = order.size() - at`. A slot is pending only while
`at < order.size()` (`at` moves only when `at + 1 < order.size()`, search.cc:242), so `left >= 1` and nothing underflows.
Each node's ask takes `share(deadline, waits)` with `waits = max(1, possible(...))` over its slots (search.cc:196-201).
The statistics round now passes `later = 1` (search.cc:365); a stats-only search passes 0 (:344). Under rf 1 the stats
ask gets half and the search ask gets everything left. route_write's `possible` (write_route.cc:249-259) counts the
target plus the pickable untried replicas, capped at `max_attempts - tried.size()`. The loop breaks once `tried.size()`
reaches `max_attempts` (:329), so the cap is at least 1 at every forward. Neither count reaches zero, and `share`
divides by `max(waits, 1)` anyway (deadline.h:44-50). No fixed halving is left on the attempt path. These sites remain:
- search.cc:342 and :354 (`share(D, 3)` and `share(D, 5)`) bound the shards read before the rounds. That read ends
  when the map answers and leaves the rest to the rounds.
- search_views.cc:2934 and :3078 are pass_gates and expand_paths, which the eleventh re-check accepted.
- search_views.cc:1153 is fan_view, N-h, which D205 leaves to request-deadline.

**2. U1: fixed at the ShardMap, but the request's deadline does not reach it from every request.** replace_attributes
takes a deadline with no default along the whole chain: `ShardMap::replace_attributes` calls `lookup_until(...,
deadline, 100 ms)` (shard_map.cc:528-538). `Server::replace_attributes` (server.cc:900-905), `ClusterSchemas::replace`
(manager.cc:160-163), `SchemaRecords::replace` (schemas_lru.h:74) and `record_schema` (schemas_lru.cc:439) pass it on,
and `_update` passes the same `deadline` its record read uses (:511). Since the parameter has no default, the compiler
checks every caller. The callers outside requests keep a fresh `lookup_budget`, unchanged from round 91:
- index_delete.cc:627 and :705 (N-b);
- move_schemas (server.cc:587);
- the tests.

The deadline `_update` gets is `db_handler->cluster_deadline()` (schemas_lru.cc:1104). It is the request's deadline
only when the view set `db_handler.deadline`; otherwise it is `now + unrequested_budget` (30 s, handler.cc:1696-1698).
`write_database_view` (search_views.cc:1791) builds its handler at :1812 and never sets it. Its `_schema` body goes
`write_schema`/`update_schema` → `SchemasLRU::set` (handler.cc:347) → `_update` → `replace`. So an index PUT or UPDATE
with a schema, served where it arrives, now waits up to 30 s for its save when the root's leader stops answering. In
round 91 that wait was 6 s. This is U1's defect on another request path (U1-b), and round 92 widened its bound. Document
writes are covered: write_document_view sets the deadline (search_views.cc:950-952). Several other views build a
handler without a deadline (search_views.cc:1436, 1507, 1661, 1681, 1699, 1963, 2040, 2121). I did not trace which of
them reach `SchemasLRU::set`. That sweep belongs to U1-b's fix.

**3. ready_term's oracle: right.** Round 90's contract makes a forward that passed its deadline (504 `timed_out`) an
unknown outcome. The oracle now puts it in `unknown` with `aborted` (test_cluster_process.py:2051), and every other
check still holds:
- A 409 or any other answer still fails the all-classified check (:2101).
- The ids must be unique and increasing (:2105).
- No marker may be stored twice (:2121).
- Each 201's id must hold its own marker (:2125).
- Only a 201's or an unknown's write may be stored, never a refused one (:2129).

An unknown write that applied is therefore allowed once, and id reuse is still caught. In job 261215-050913-4b67cb the
case failed only on n6 and n23 (`timed_out`), and its id checks passed.

**4. schema_record's attribution: neither U1 nor S1 (shown by the code); "load" is inferred.** In the log of
261215-050913-4b67cb (:347-376), every write in the case lands, and then "writes adding no field ask the root nothing
(28 -> 30; asks {'node2': 2}; drops {})" fails. A write adding no field returns from `record_schema` before any replace
(schemas_lru.cc:405-406: `wanted == current || compare_schema`), so U1's path is not taken. Every write answered 201,
and a timed-out forward would have answered 504 (write_route.cc:322-326), so no S1 share decided anything there. The
2 asks at node2 (a record read and a shards read, with no whole drop) fit a path invalidation that arrived after the
test's 1.5 s sleep, but the log does not show it. The probe that settles it: run schema_record about 10 times at this
head with the asks broken down by op and path (or node2's log at debug). Better, replace the sleep with a wait until
each node's cache has seen the race's change. It is not cheap: it needs a fresh build slot. Round 92's schema record job
(261215-062853-a1b47c) and both suite copies will show whether it recurs. If it does, a flaky test blocks this gate (the
reason for D205), so N-k below becomes blocking.

**5. Proof: nothing for round 92 has run yet.**
- Done: no-walk 261215-062915-53a918 exit 0. I also checked the allowlist row by hand: the pattern matches shard_map.cc:640
  and :643, 2 hits.
- Queued (33 jobs in the queue):
  - Mutants: s1w 261215-062907-5a3b17, s1s -062910-bcc3fb and u1 -062909-5fd22a. Each counts only with its FAIL line.
    By reading the tests, each mutant should fail its case: the old halving gives about 1000 ms against needs of 1100
    and 1500 ms, and `lookup` waits 6 s against `took < 1500ms`.
  - The new cases -062906-a4bc16.
  - The suite twice, 261215-062851-3fd9ec and 261215-062851-467375.
  - The gates, -062915-951823.
  - The round chain, 261215-062851-* through -062855-*.
- CI 49563471267 (at Xapiand:5c3b86853, the same tree as 4afcccfff plus the journal): all six jobs in progress.

| ID | Blocking | Kind | Finding | Evidence | Fix |
|---|---|---|---|---|---|
| U1-b | yes | defect | An index PUT or UPDATE whose body carries `_schema` saves the schema by `now + 30 s` (the handler's fallback), not by the request's deadline. `write_database_view` never sets `db_handler.deadline`. Round 92 moved that save from a fresh 6 s to this 30 s bound, so when the root's leader stops answering after the record read, the wait now outlasts both the 8 s request budget and the client's 10 s. | search_views.cc:1791, :1812; handler.cc:347, :1696-1698; schemas_lru.cc:1104, :439 | Set `db_handler.deadline = deadline_of(request)` in write_database_view. Sweep every view whose handler reaches `SchemasLRU::set`/`get` (the handlers listed in item 2). Test: an index schema PUT whose save finds no root leader answers by its deadline, with a fails-without that drops the assignment. Alternatively, make the deadline a constructor argument of a view-made handler, so the compiler finds every site. |
| N-i | no | nit | The statistics round counts `later * min(2, left)`, but a slot that fails over in the stats round starts the search round at its last replica. Under rf >= 2 the true number of sequential waits is 3 and the count is 4, so stats asks get 1/4 where 1/3 is possible. This is conservative and starves nothing that matters. | search.cc:150 | Optional: count the later round's attempts from the replica it will start at. |
| N-j | no | note | A node asked for several slots takes the largest count among them, so an rf-1 slot that shares a node with an rf-2 slot gets half and then fails for good. This is the contributor's ruling: the alternative starves the fallback. | search.cc:196-201 | The owner's call: keep it, or split the ask per count class. |
| N-k | no (yes if it recurs in round 92's suite) | test | schema_record's "ask the root nothing" check assumes a keepalive's invalidation arrives within a 1.5 s sleep. U1 and S1 are excluded by the code path, and the load cause is inferred, not shown. | job 261215-050913-4b67cb log :375; test_cluster_process.py (Row 2's `time.sleep(1.5)`) | Wait for each node's cache to pass the race's change instead of sleeping, or log the asks by op so a recurrence names its cause. |
| N-l | no | note | Handlers that no view made (index_delete.cc:409, schemas_lru.cc:221) now bound a schema save at the 30 s fallback rather than 6 s, the same bound as their record read. | handler.cc:1698 | None needed, unless the owner wants `lookup_budget` there. |

**Not run.** I made no process probe of U1-b. Reaching it needs only direct calls with no assignment
(search_views.cc:1812 → handler.cc:347 → schemas_lru.cc:1104), and the save waits whenever the root's leader goes
silent between the read and the replace. I made no probe of N-k either: a fresh build slot is not cheap, and round 92's
queued jobs answer whether it recurs. I wrote this review as a subagent, not a titled session.

## Thirteenth re-check

Commit: Xapiand:f1e97a1f0 (jobs run at Xapiand:36b1b8f69, which adds only the journal)
Verdict: CHANGES
Date: 2026-12-15

Scope: round 93, diff 4afcccfff..f1e97a1f0: U1-b's closure, `resolve_index_endpoints`' self-made deadline, routing's
window, and the proof.

**1. U1-b: closed for every view but RESTORE. RESTORE is a request, and its two handlers take `cluster::unrequested`.**
`DatabaseHandler` has no default constructor. Both constructors take a `cluster::WaitBound` (handler.h:262-263), and
`reset()` leaves the bound alone (handler.cc `reset`). My grep of every `DatabaseHandler`/`DocIndexer` construction in
src and tests at f1e97a1f0 matches Doing 93's table:
- Every view in search_views.cc passes `deadline_of(request)`: :918, 949, 988, 1240, 1348, 1432, 1503, 1589, 1656, 1676,
  1694, 1807 (U1-b), 1958, 1999, 2034, 2391, 2434, 2573 and 2744. That covers the eight handlers I listed last time.
- A handler made from another carries the parent's bound. get_mset's `other` gets `bound_` (handler.cc:1348). The
  DocIndexer's placement and committer get `db_handler.bound()` (:3009, :3727). The Lua foreign read gets the compile's
  `cluster_deadline()` (processor.cc:541, from handler.cc:463). The schema helpers' handlers get `_update`'s
  `deadline` (schemas_lru.cc:132, 189, 221, 637). An `each` bound becomes a fixed time point when it passes to a child,
  so the child's bound can only be narrower than its parent's.
- The genuinely unrequested sites are the CLI (handler.cc:1155, main.cc:866), the schema move (manager.cc:203) and the
  tests. Some `.xapiand/indexes` handlers sit on a request path: follow_record_impl at manager.cc:1712 runs inside a
  writable resolve, and index_delete.cc:409 and index_resolver_lru.cc:185/232/324 also take `unrequested`. Their bound
  decides nothing, because `ClusterSchemas::read` returns local at once for a node-local index (manager.cc
  `read`: `if (node_local(index)) co_return out`). See N-m.
- **RESTORE (R1).** search_views.cc:2115 (restore_routed's handler) and :2242 (the restore's DocIndexer) pass
  `cluster::unrequested`, which means 30 s from the start of each wait. A RESTORE is a client's request, and these
  handlers make cluster waits:
  - Client-visible: restore_routed in a multi-shard index calls `handler.get_prefixed_term_id(id)` for each object
    with an `_id` (:2127). That reads the schema (`get_schema`, then `_update`, then `records->read(own_path, ...,
    now + 30 s)`). When the record is not cached and the root has no leader, the read loops until that deadline, the
    same leaderless loop schema_deadline exercises. The client waits up to 30 s. A document PUT doing the same lookup
    gets `deadline_of(request)` (document_shard, :988).
  - At the serving node: a relayed part runs restore_database_view with `relayed(*hreq)`, so it takes the DocIndexer
    path. Its schema save (`SchemasLRU::set`, then `replace`) waits up to 30 s, while the relayer gave the part a
    fresh 8 s (:2148). The work outlives its requester by up to 22 s. Its outcome is reported as unknown (5xx), but
    the bound is not the request's.

  This is not new: before round 93 both handlers fell back to the same 30 s. But it is U1-b's class. Round 93 now
  documents it as intended (shard-groups.md: "a restore's stream, which outlasts any one budget, pass
  `cluster::unrequested`"), and the stated reason covers only the stream as a whole. The parts already have the
  right shape: N-e accepted a fresh 8 s per bulk part. `cluster::WaitBound::each(cluster::request_budget)` gives each
  wait 8 s from its start, so a long stream still runs while no single wait outlasts one budget.

**2. `resolve_index_endpoints` with no deadline: no request-path caller reaches a root read with the self-made 8 s.**
Every view's resolve passes `deadline_of(request)` (search_views.cc:2999-3000). wide_search (:117), the Lua resolve
(processor.cc:537) and load/save_shared (schemas_lru.cc:127, :185) pass theirs. These callers pass none:
- search_views.cc:1690 (retrieve_database), manager.cc:1712 and index_resolver_lru.cc:183/230/319 resolve
  `.xapiand/indexes`. It is node-local, so `clustered` is false and the deadline is never read (manager.cc:1757-1763).
- index_delete.cc:723 runs only when `own` (a closed cluster of one, :682-686), where the root is this node. It is in
  N-b's class.
- manager.cc:202 is the schema move (background), and handler.cc:1149 and main.cc:748 are the command line.

Nothing blocks here. A6 in request-deadline is the right home for the class.

**3. Routing: a gap, not settled by the logs.** In copy 1 of round 92 (261215-062851-3fd9ec, log :86-90), the answers
were 503+retry after 0.18 s, 503+retry after 8.01 s, then 204, which lands at 11.29 s. The second attempt used the
whole 8 s budget to the millisecond. The test's own premise says a write with no leader "answers 503 at once"
(test_cluster_process.py:1918-1920), and its 10 s window is built from that: teardown, a 2 s election and 1 s per
Retry-After. The node logs show the root recovering about 3 s after the SIGTERM: node4's "root install under way to
node 5" comes at 06:52:56, and the SIGTERM at 06:52:53. They show no request lines (40-line tails only), so they cannot
say which wait held the request to its deadline. Possible causes:
- a forward that round 92's S1 now gives everything left when it is the last possible target, held pending at a
  replica whose group is not yet ready;
- the shards read's leaderless loop not picking up the new root leader;
- a host stall.

Every node marks itself suspect at 06:52:53-54, which fits a stall but also fits the root leader's exit. So the cause
is either a defect (some wait does not end when the leader appears or is known absent) or load, and the logs do not
decide it. Widening the window to deadline + election + 2 x Retry-After (about 13-14 s) would hide the first
possibility. It is defensible only once a run shows which wait took the 8 s. This round's routing jobs (verbose
071900-c0d4b7, x20 crash loop 071900-588b94) answer whether it recurs. A recurrence must be root-caused with
request-level logs before landing (D205: a flaky gate test blocks).

**4. Proof.**
- Done:
  - no-walk 261215-071952-dfba3b, exit 0 at 36b1b8f69.
  - Round 92's mutants FAIL on their lines: s1w 062907-5a3b17 at test_route.cc:598/:600, u1 062909-5fd22a at :619
    (`took < 1500ms`), s1s 062910-bcc3fb at test_search.cc:766. Round 93 changes none of write_route.cc,
    shard_map.cc or search.cc, so they hold.
  - Round 92's copy 2 suite 062851-467375 passed 128 of 128, and 062852-08335e passed 62 of 62.
- Pending (queued, 41 jobs ahead or around them):
  - build 071859-4172fa;
  - the new case 071946-95b479;
  - mutant u1b 071947-91368f, which counts only with its FAIL line (locally "503 after 29533 ms");
  - the suite 071902-248f5a;
  - the gates 071952-46211f;
  - routing 071900-c0d4b7 and 071900-588b94;
  - schema record 071901-e98dec (N-k: round 92's 062853-a1b47c was cancelled, so it is still open);
  - my probe 072612-3942bb.
- CI 49574501837 at Xapiand:f9ddcf8b7 (same code as f1e97a1f0): queued and in progress, no conclusion yet.

| ID | Blocking | Kind | Finding | Evidence | Fix |
|---|---|---|---|---|---|
| R1 | yes | defect | A RESTORE's handlers take `cluster::unrequested` (30 s per wait). In a multi-shard index, restore_routed's id lookup reads the schema record with a 30 s bound, which the client waits on. A relayed part's schema save at its serving node waits up to 30 s while its relayer gave it 8 s. U1-b's class, documented as intended in round 93. | search_views.cc:2115, :2127, :2148, :2242; handler.cc get_prefixed_term_id; schemas_lru.cc:1045, :1104; shard-groups.md (the WaitBound paragraph) | Pass `cluster::WaitBound::each(cluster::request_budget)` at :2115 and :2242 (8 s per wait, like the bulk parts' fresh 8 s), and fix the doc. Test: a RESTORE adding a field at a leaderless rf-1 holder whose serving handler answers within 10 s, and a multi-shard RESTORE with ids whose record read finds no root leader answering within 10 s, each with a fails-without that restores `unrequested`. |
| RT1 | yes (gap) | gap | cluster_process_routing failed once (11.29 s against 10 s). Its second attempt used exactly the 8 s budget, against the test's premise that a write with no leader answers 503 at once. The logs do not show which wait held it. | 261215-062851-3fd9ec log :86-90 and node tails; test_cluster_process.py:1918-1922 | If 071900-c0d4b7 and 071900-588b94 pass every copy, close it as load. On any recurrence, log which wait reached the deadline and fix that wait, or, if the hold is intended, reconcile the window as deadline + election + Retry-After with that reason in the test. |
| N-m | no | nit | Doing 93 and shard-groups.md call the `.xapiand/indexes` handlers (follow_record_impl, index_delete's reserved records, index_resolver_lru) work no request waits on. follow_record_impl and index_resolver_lru run inside a request's resolve. The bound is inert for a node-local index, so only the label is wrong. | manager.cc:1712, ClusterSchemas::read's node_local return | Optional: say "node-local, never asks the root" instead. |
| N-n | no | note | `WaitBound`'s time-point constructor is implicit, so a stray `time_point{}` becomes a deadline already passed (immediate unknown), not a fallback. No caller passes one today. | deadline.h WaitBound | Optional: make it explicit. |

**What I checked myself.** I grepped every construction and resolve caller at f1e97a1f0 (output above, by line). I
read the routing failure in 261215-062851-3fd9ec's log. Probe 261215-072612-3942bb
(.scratch/xapiand/review-cluster-correctness/r93_restore_deadline.py) reruns schema_deadline's setup with the last call
a RESTORE adding the field, in slot xapiand-cluster-r72 after the build. It measures the client's wait. For the
one-shard routed case it can pass at about 8 s, because the relay's fresh 8 s ends the client's wait, while the
serving node still holds its 30 s save. A pass therefore does not clear R1's serving-node leg. A wait of 10 s or more
proves the client-visible leg.

**Not run.** I made no probe of the multi-shard id lookup (a record miss with shards cached needs timing I could not
make deterministic in budget). I did not wait for the queued round 93 jobs. I wrote this review as a subagent, not a
titled session.

## Fourteenth re-check

Commit: Xapiand:96f2048c2 (code at Xapiand:42c496418; the branch head d1395463c adds only the journal)
Verdict: CHANGES
Date: 2026-12-15

Scope: rounds 94, 95 and 95b, diff f1e97a1f0..96f2048c2: WaitBound's makers, D208, the second DELETE's wait, RT1 and
the proof.

**1. The class by type: closed for WaitBound, with one request-path site outside the type.** WaitBound's two
constructors are private (deadline.h:79-80). The friends are `bound_of`, `part_of` and `testing::Bounds`, which only
tests/cluster/bounds.h defines. `rpc_entry(call)` takes a `ServerCall`, so only an RPC handler can make one (node.cc:290,
replica_calls.cc:61). `unrequested` is a private 30 s-per-wait mode. `each`, `lookup_budget` and `unrequested_budget`
are gone: a grep finds no `each(` in src. Every `lock_shard` takes `bound_` or the making handler's `bound()`
(handler.cc and schema/index.cc). PoolShards takes the coordinator's bound, or `rpc_entry` at a peer
(search_host.cc:489, 587, 595, 634, 647). I grepped every `unrequested` in src, and each one matches a row of
shard-groups.md's call-site table:
- the shared open, pool.cc:799 and shard.cc:356;
- a delete's later pins, index_delete.cc:385;
- the node-local handlers, index_delete.cc:416 and index_resolver_lru.cc:186/234/327;
- the detached, resumed and reconcile deletes, index_delete.cc:756/792/799/819;
- the group's leave, pool.cc:1379;
- the start's registration, pool.cc:1951-1965;
- the schema move, server.cc:575-588;
- the command line, handler.cc:1155 and main.cc:866.

The type does not cover RPC deadlines passed as time points. A grep of `now() +` in src finds one on a request path:
nudge asks each peer holder with `rpc::Clock::now() + nudge_deadline`, a fresh 5 s (index_delete.cc:666). The DELETE
runs nudge inline after its root read and tombstone replace (index_delete.cc:708, :721). A write's pass_gates runs it
through `gone` (search_views.cc:2970). The table says the inline DELETE's nudge takes `bound_of(request)`, but the
peer ask does not. A DELETE whose replace lands at 7 s, with a peer that is up but does not answer, waits until 12 s
(N1). This was always there.

**2. D208: done.** `DatabasePool::pin` arms a `task::deadline` from a requested bound on the catalog pin's token. Past
it, the pin answers not_available "did not open by the request's deadline" (pool.cc:2004-2018). The open itself is
`found(path, unrequested)` (pool.cc:799, shard.cc:356). test_pool's case holds the root 20 s. Its pin answers
not_available after 1000 ms, and the next pin is served by the same open (`asked == 1`). m3 FAILs without the token.

**3. The DELETE wait: IndexGates::pass, a local gate with no bound and no cancel. It is outside the WaitBound type but
inside the class's invariant.** Probe 261215-110824-225a00 (r95b_second_delete.py) timestamps every IndexGates wait
and the DELETE view's steps. It holds the first DELETE's drop at "closed":
```
PROBE 5341992 view DELETE start
PROBE 5341992 gate pass waits pheld2
PROBE 5362008 gate pass woke pheld2 after 20015 ms
PROBE 5362008 view DELETE resolved (gates passed)
```
A DELETE resolves its index as a read, so pass_gates waits in `gates.pass(path)` (search_views.cc:2976, the loop after the
tombstone reads). `pass` (index_delete.cc:193-210), like `write`, `enter` and `remove`, awaits the entry's event with no
token. It waits as long as the first delete holds its remove gate. That holder can be in cluster waits: leave's
`server.read` and drop run under the gate (index_delete.cc:606-625), and a delete's later pins are `unrequested`. The
gate is local, like take_turn's `busy`, but unlike take_turn it has no timeout at all. A request then waits on another
request's or a background leave's cluster waits with no deadline of its own. That is D208's shape: the delete is shared
work, and each waiter must carry its own bound. Fix: `write`, `enter`, `remove` and `pass` take the request's
WaitBound and cancel token, and wait under a `task::deadline` token, as pin and take_turn do. Past the deadline they
answer 503 "Index X is being deleted" with Retry-After. A cancelled `remove` must undo its `removers` and `removes_`
counts and wake the other waiters. Test: the probe's case (a second DELETE answers under 10 s while the first's drop is
held) and a document PUT behind a held delete, each with a fails-without that restores the bare `co_await *wait`.

The same probe found a second defect, in the first DELETE (D1). Rerun 261215-115906-3127fd prints the response
bodies and the state after:
```
first delete: 503 "The root did not delete the record of index 'pheld2': it is not deleted" after 20078 ms
after both: GET index -> 200 {"_settings":...,"_schema":...}   GET doc -> 404 "No such database: pheld2"
after both: intents in .deleted: 1 (index.97de1bfbee64f996)
after both: retry DELETE -> 204
```
The drop ran to its end, past the request's deadline, as round 95b intends ("once a drop began, the delete runs to its
end"). Then `drop_record(intent.path, bound)` (index_delete.cc:407) ran with the spent bound and failed at once. The
client heard "it is not deleted", but the shard's files are gone. The index still answers GET with its settings and
schema, and it has no data until a retry or the next start's resume finishes the intent. Before round 95,
`drop_record` took a fresh budget of its own.

**4. RT1: still open.** The routing x20 loop at this head (261215-110023-9d4592) is queued and has not run. The earlier
one at Xapiand:af2633959 (261215-094357-97b24e) was cancelled. The last x20 that ran, 261215-062852-0682b5 at round
92's code, had 0 of 20 runs fail. Verbose routing 261215-094356-3e213f at af2633959 passed in 18.44 s, with answers
503+retry, 503+retry, then 204, but its log shows no per-attempt times. No run since round 92 shows which wait took the
8 s, so RT1 stays as the thirteenth re-check left it.

**5. Proof.**
- Mutants, each FAILing on its own line:
  - m1 261215-094438-b78fdf: restore_twice "503 after 22.5 s".
  - m2 261215-094452-05a6ad: test_route.cc:673 `took < 2s`, "unknown after 5505 ms".
  - m3 261215-094505-236528: test_pool.cc:1996-1997, "another answer after 20095 ms".
  - r1 261215-094534-095f50: restore_deadline "503 after 29.5 s".
  - m4 261215-110056-958338: test_cluster_parity_parts.cc:333-334, "This node does not hold group 1 at incarnation 1
    after 20014 ms".
- m5 (the DELETE's first pin with `unrequested`) is in mutant.py, but no test exists for it, so it never ran (T1).
- Gates at 96f2048c2: cluster 261215-110025-e927b3 "VERDICT: GREEN"; no-walk 261215-110026-b4985c exit 0.
- New cases:
  - 261215-105949-e9564b (the rerun of 094425-119171) and restore_deadline 261215-110021-fbf091 are recorded
    "done exit 0", but both ran in slot r72 while build 261215-105924-aac18d was still running. Their logs say
    "No tests were found!!!" and "OK: 0 checks passed". They prove nothing (E1).
  - 261215-110037-8447b3 is queued.
- Pending: build 261215-105924-aac18d (running); 8447b3; routing 261215-110022-6650ad and 261215-110023-9d4592; the
  suite 261215-110024-272121; reruns of e9564b and fbf091 after the build.
- CI 49622025950 at Xapiand:58c572752: E2E, ThreadSanitizer and ASan+UBSan pass; Build + unit + smoke and ASan unit
  are running. Unit TSan failed on two tests:
  - cluster_route_deadline: a data race at test_route.cc:553. `c.world.stall` is assigned without `world.mutex`,
    while FakeGroup::serve reads it under the mutex (:103). The same race fails Unit TSan in 49537802949, 49586152804
    and 49606446184 (C1).
  - cluster_process_three: "a one-use token joins one node" and "used1 exits 0 on SIGTERM (got None)". Not
    root-caused (C2).
  - Round 95's CI 49606446184 also failed Build + unit with cluster_process_root_close_in_flight. That test has failed
    every completed CI since round 83 (49453413417 onward; the journal calls it runner timing). ASan unit's link ran
    out of disk ("No space left on device").

| ID | Blocking | Kind | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|
| G1 | yes | defect | A second DELETE (and any request that passes or takes an index's gate) waits in IndexGates with no bound and no cancel, for as long as a delete holds the gate: 20 s in the probe against an 8 s budget. The holder may be in cluster waits (leave's root read, `unrequested` pins). | probe 261215-110824-225a00 ("gate pass waits", "woke after 20015 ms"); index_delete.cc:108-210; search_views.cc pass_gates | `write`, `enter`, `remove` and `pass` take the request's WaitBound and cancel token and wait under a `task::deadline`. Past it they answer 503 with Retry-After. `remove` undoes its counts on cancel. Tests: the probe's second DELETE < 10 s; a PUT behind a held delete < 10 s; fails-without for each. | a request's wait ends by its own deadline (D208: shared work, the waiter bounded) | "" |
| D1 | yes | defect | A delete whose local drop outlasts the request's budget drops the shard, then runs `drop_record` with the spent bound. It answers 503 "it is not deleted", leaves the record, settings and intent, and the index answers GET 200 with no data until a retry or restart. | rerun 261215-115906-3127fd (bodies and after-state above); index_delete.cc:385-407 | Owner's or lead's choice: (a) once `dropping`, the record step takes `cluster::unrequested` too, so the delete really runs to its end and answers 204; or (b) at the deadline the request answers an unknown outcome (504) and the intent finishes detached. Test: the probe's first DELETE with the drop held past the deadline, then GET index 404 and no intent left, with a fails-without restoring `drop_record(..., bound)`. | DELETE inline vs run-to-end (E3) | round 95 (drop_record took the request's bound) |
| N1 | yes | defect | nudge asks each peer holder with a fresh `now + nudge_deadline` (5 s), not the request's bound, on the inline DELETE and on `gone` from a write's pass_gates. The call-site table says these take `bound_of(request)`. A DELETE can wait until its replace's time plus 5 s, about 13 s. | index_delete.cc:512, :666; :708, :721, :773; search_views.cc:2970 | Ask with `std::min(bound.deadline(), now + nudge_deadline)`, or `bound.deadline()`. Test: a DELETE with a 1 s bound whose up peer does not answer forward_write returns < 2 s (test_index_delete_node), with a fails-without restoring `now + nudge_deadline`. | request-path waits take the request's bound | "" |
| T1 | yes | gap | The DELETE's first-pin bound (round 95b, index_delete.cc:385-397: past the deadline, the intent goes and nothing is dropped) has no test. m5 exists and never ran. | journal Doing 95b "Not tested"; .scratch/xapiand/cluster-r95b/mutant.py m5 | In-process (test_pool or test_index_delete): hold the key's open (a create-open whose records wait, as test_pool's case does); `drop_local` or finish_holding with a 1 s bound answers not_available < 3 s, nothing dropped, intent removed. Run m5 against it. | a request's pin ends by its deadline | "" |
| C1 | yes | defect | Unit TSan fails on cluster_route_deadline in every CI since round 91: test_route.cc:553 assigns `c.world.stall` without `world.mutex`, while serve reads it under the mutex. | CI 49622025950 TSan log (SUMMARY: data race test_route.cc:553); 49606446184, 49586152804, 49537802949 | Assign it under `std::lock_guard hold(c.world.mutex)`. TSan in CI confirms. | CI green | Xapiand:6c9c47510's round |
| C2 | yes | gap | CI 49622025950 Unit TSan: cluster_process_three failed ("a one-use token joins one node", "used1 exits 0 on SIGTERM (got None)"). Build + unit and ASan unit not concluded. root_close_in_flight has failed every completed CI since round 83. | CI 49622025950; 49606446184 | Root-cause the three miss from its log (or show a rerun green), and have CI green or a recorded ruling for root_close_in_flight before landing. | CI green | unknown |
| E1 | yes | gap | The new-case rerun 261215-105949-e9564b and restore_deadline 261215-110021-fbf091 are "done exit 0" but ran no test ("No tests were found!!!", "OK: 0 checks passed"): they ran in slot r72 before build 105924-aac18d. | their logs | Rerun both after the build, and read the lines. | evidence | "" |
| RT1 | yes (gap) | gap | Unchanged: no routing x20 has run since round 92 (0 of 20 failed then). 9d4592 is queued. | 261215-062852-0682b5; 9d4592 queued | As in the thirteenth re-check. | routing window | "" |
| N-o | no | note | `leave_replica`'s `drop_local` is `unrequested` but is served from RPCs (leave_step, join_replica's stale member). The asker is bounded by its RPC deadline, so the serving work outlasts it, the shape N-e and F2 accepted. | pool.cc:1379; manager.cc:333; pool.cc:1343 | Optional: list it under RPC entries in the table. | deadline sourcing | "" |
| N-p | no | note | `part_of(request)` ignores its argument: any file with a Request can make a fresh 8 s (F1's shape). Only the RESTORE sites call it today. | search_views.cc:178; :2131, 2165, 2261, 2270 | Optional: a grep gate, or take the restore's batch context. | deadline sourcing | "" |
| N-q | no | note | `DatabasePool::pin` arms the deadline only when `Host::current()` is set, as take_turn does. A requested pin off any host waits unbounded with no sign of it. | pool.cc:2006 | Optional: assert or log a requested bound off a host. | deadline sourcing | "" |

**What I checked myself.**
- Greps at 96f2048c2: WaitBound's makers, every `unrequested`, every `lock_shard`, pin and `drop_local` caller, and
  every `now() +` in src/cluster, src/database and src/server.
- Probes, from .scratch/xapiand/review-cluster-correctness/r95b_second_delete.py (patches the job's checkout only,
  slot xapiand-cluster-review-r95b): 261215-110824-225a00 (gate timestamps) and 261215-115906-3127fd (bodies and
  after-state). Both FAIL at `took < 12s`, which is the finding.
- I read the logs of the five mutants, the gates, the two raced reruns, and CI 49622025950's TSan log
  (ci-49622025950-tsan.log beside the probe), plus 49606446184's failures.

**Not run.** The suite, routing, the new case 8447b3 and the build were still queued or running when I wrote this.
I made no probe of N1 (the file:line is the evidence). I did not root-cause cluster_process_three under TSan. I
wrote this review as a subagent, not a titled session.

## Fifteenth re-check

Commit: Xapiand:c004115ab (code at Xapiand:ef06dedf2, doc at Xapiand:de8a7cf38; c004115ab adds only the journal)
Verdict: CHANGES
Date: 2026-12-15

Scope: round 96 under D211 (D1, T1, C1, C2, root_close_in_flight, E1, RT1). G1, N1, W1-W4 and take_turn moved to
request-deadline A8 and are not re-raised here.

**Evidence I relied on.**
- Gates at the head: cluster check 261215-130330-c89859 (VERDICT: GREEN) and no-walk 261215-130333-40df32 (no walk).
- CI 49646885605: E2E, ThreadSanitizer and ASan+UBSan pass. Build + unit + smoke fails at its async_check --strict
  step, so its unit tests and smoke were skipped (A1).
- Round 96's own jobs ran no test. Build 261215-130227-bac682 hit its 30-minute cap, which skipped 5164fa, 8ab3fd,
  cecf77, 91c86c, bc0891 and 608d51. Mutants m5 0695c3 and m6 cff9d9 also hit the cap while building, with no FAIL line.

**What I checked myself.**
- The code and doc diff from 96f2048c2: begin_holding, finish_rest, drop_here, Finishing, failed_past_drop,
  begin_drop/end_drop, the lifecycle table in index-delete.md, and the resume path (finish_index_deletes and finish).
- Probe 261215-133711-a770b9, from .scratch/xapiand/review-cluster-correctness/r96_detached.py. It patches only the
  job's test_cluster_parity_parts.cc (slot xapiand-cluster-review-r95b). Its output:
  - (a) A DELETE with its drop held at "closed" answers 504 at 8001 ms. A second DELETE and a PUT sent during the
    detached finish both wait at the gate, which is still held at 10 s. Once the hold ends, the PUT answers 2xx
    (10060 ms) and the second DELETE answers 204 (10110 ms), deleting what that PUT created. Afterwards GET of the
    index is 404, both documents are 404, and no intent is left. Both requests ran wholly after the finish, which
    is correct.
  - (b) The finish fails after the drop (index_delete::step throws at "settings"). The DELETE answers 500 and its
    intent is kept. A PUT of doc3 answers 2xx, and GET doc3 is 200. What the next start runs (claim plus
    index_delete::finish per intent) then makes doc3 404. FAIL (D2).
- The CI 49646885605 Build + unit log (ci-49646885605-build.log beside the probe).

| ID | Blocking | Kind | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|
| D1 | no | (closed in code) | The detached finish holds the gate's exclusive hold until it ends. The `IndexGates::hold` is moved into the detached coroutine's parameters (index_delete.cc:817) and released after finish_rest (:826). Every failure after begin_drop returns goes through failed_past_drop and answers 504 or 500, never 503 (:487-506, :851). Past the deadline the request answers 504 while the finish goes on. A second DELETE or a PUT during the finish waits at the gate and is then answered in order. The resume path (finish_holding = begin_holding + finish_rest, every step taking "not found" as done) completes a delete interrupted by a crash once. | probe a770b9 (a); index_delete.cc:808-859 | The fails-without proof is m6 (rerun 133743-9bf954, pending). | a delete whose drop began answers never 503 | "" |
| D2 | yes | defect | A finish that fails after the drop keeps its intent but releases the gate. The index is then served half-gone with no time limit, until a retry DELETE or the next start, and requests may create it again. drop_here's intent records no groups, so the start's resume drops whatever incarnation is at the key. A write acknowledged after a 500 or 504 is deleted at the next restart. The pre-drop rethrow in begin_holding has the same shape: a not_available before the deadline, or any other error, keeps the intent with nothing dropped and answers 503 or 500. | probe 261215-133711-a770b9 (FAIL: "DELETE 500, intents kept 1, then PUT doc3 2xx, GET doc3 200"; "after the start's finish: GET doc3 404"); index_delete.cc:811-813 (no groups), :392 (rethrow keeps the intent), :824-826 (gate released, intent kept); pool.cc:793 (creation refused only while gates_.deleting) | Owner's or lead's choice: (a) record each key's group in drop_here's intent (begin_drop knows the first; read the others' markers when writing the intent). The resume then drops only the deleted incarnation, as a leave's keyed drop does (pool.cc:1791). (b) After a failed finish, keep the path deleting: hold or claim the gate, retry the finish detached until done, and have creates answer 503 "being deleted" meanwhile. (c) Remove the intent on any pre-drop failure in begin_holding. (a) and (c) together are the smallest. Test: the probe's case (b) as a parity_parts case, with a fails-without that drops the groups. | a kept intent never deletes what was acknowledged after it | "" (the same shape existed in round 95b's finish_holding) |
| T1 | yes | gap | test_a_delete_first_pin_ends_by_its_deadline_and_drops_nothing exercises the first pin: the held create-open makes drop_here's begin_drop pin wait, and the 1 s bound ends it. Its "drops nothing" check is vacuous, though. The closing `pin(pool, path)` uses WRITE, which includes DB_CREATE_OR_OPEN (test_pool.cc:176, :179), so it succeeds even if the index had been dropped. A mutant that marks the key dropping before the pin (drops_.emplace before `pin` in begin_drop) would answer 503 with the index then deleted, and would still pass. m5 has not run (its build hit the cap). | test_pool.cc:2058-2062 at ef06dedf2; m5 0695c3 timed out | After drop_here, CHECK(!pool.dropping(path)). After elect, open with DB_OPEN, not a create, and check the slot that served the held create (or records.asked == 1). Run m5 (849218) and one mutant for the dropping-before-pin shape. | a 503 delete drops nothing | "" |
| A1 | yes | defect | CI 49646885605 Build + unit + smoke fails at "Blocking calls on reactor paths (async_check --strict)" with 3 unclassified sites, all new this round: index_delete.cc:472 (Finishing::end), :837 and :847 (drop_here's waits on finishing->mtx). Unit tests and smoke were skipped, so the job shows no result for root_close_in_flight or the new cases. | ci-49646885605-build.log ("unclassified 3") | Classify them with a reason (short critical sections, no wait under the lock), or replace the mutex with an atomic state plus the event. Push once, and Build + unit must be green with its ctest step run. | CI green | round 96 |
| R1 | yes | gap | root_close_in_flight: the change makes the test check what it claims. node3 logs "joined" at identity resolution (server.cc:780), before its "admitted" (server.cc:287), so `ids` names it before it is stopped. Its install cannot end while it is stopped, so node1 reports a flight. If the target is node3, the round is the intended one. If it is node2, node3 stays stopped through node1's SIGTERM, a stricter condition: node1 must exit within 15 s with an install to a stopped learner never answered. I found no way the pause hides a stop-path defect. It is unproven in CI, though: Build + unit's ctest was skipped (A1), and 91c86c was skipped too (rerun 133731-3d1e94 pending). | test_cluster_process.py:3197-3211; journal "attempt 0: node2 held, node1 exited 0 in 1.5 s" (local only) | Green in CI's Build + unit after A1's fix, or in 3d1e94's verbose output. | CI green | "" |
| C2 | yes | gap | cluster_process_three under TSan: Unit TSan for 49646885605 was still running at 21:41 UTC, so I cannot say whether it repeats. Code read for the root cause: between "Servers listening" and "Ready to Rock" setup_node_task runs callstacks_snapshot, Metrics, and set_ready_impl's `http_service->start()`, which blocks the control loop until every reactor's acceptor listens (manager.cc:1227-1231, :1404-1407). The journal names only the first two. A reactor that never starts its acceptor would hang the same way. | manager.cc:1218-1231, :1397-1412 | Read Unit TSan's result. If it repeats, add timestamps (or a SIGQUIT stack dump under TSan) on each of the three steps to root-cause it, then fix with a test, or show green. | CI green | unknown |
| C1 | yes (pending) | gap | The fix is right (test_route.cc:553 now assigns `world.stall` under `world.mutex`, as serve reads it). Unit TSan has not concluded. | diff; CI pending | Unit TSan green. | CI green | "" |
| E1/RT1 | yes (pending) | gap | The reruns were skipped with the build. The lead resubmitted them: build 1ca991, new cases c607c7, E1 3ce072 and e8b801, C1 3d1e94, suite 0cd944, routing plus async_check 0121a5, mutants m5 849218 and m6 9bf954, all queued at 21:41. | campaign job list | Each passes, and each mutant shows a FAIL line. | evidence | "" |
| N-r | no | note | Round 96's 30-minute build cap killed all three full builds under host load. Evidence builds that only need a test target can build just that target (`--target`), as the probes do. | 130227, 130302, 130312 logs | Optional. | evidence | "" |

**Pending.** Unit TSan and Unit ASan for CI 49646885605. The lead's reruns 261215-133729-1ca991, -133729-c607c7,
-133730-3ce072, -133730-e8b801, -133731-3d1e94, -133731-0cd944, -133732-0121a5, and mutants m5 -133740-849218 and
m6 -133743-9bf954, all queued.

**Not run.** No mutant for T1's vacuous check: the file:line is the evidence. No C2 probe. I wrote this review as a
subagent, not a titled session.

## Closure review (D213)

Commit: Xapiand:838176f9a (code head; the CI head Xapiand:4a23a3500 and the branch head Xapiand:b17befcc9 add only .campaign/ commits)
Verdict: APPROVE
Date: 2026-12-16

Scope: the code range Xapiand:e7d8c50c6..838176f9a, with focus on what changed after the fifteenth re-check (code at
Xapiand:de8a7cf38): round 97's intent groups (Xapiand:5aeb47510), 98e-98g (Xapiand:748e70915, 22dd15ad8, b429ff365),
98h (Xapiand:3c707d864, 2775a76d9), 98i (Xapiand:93af71c6c, 0f21909e4), 98j (Xapiand:acad79f62, fc12604ec, ec369ce06)
and 98k (Xapiand:838176f9a). Rows that D211 moved to request-deadline A8, and D2's residue (X1, X3, drop_here,
Finishing) that D213 gives quest one-delete, are not raised again. Attribution: none of the mechanisms touched here
exists on master. Master (Xapiand:718d47b2c) and the merge base (Xapiand:448494acc) have no src/cluster/, no
replica_list.cc, and no place_replica or placing_mtx_ in pool.cc. Each row below is therefore introduced by the
branch, unless it says otherwise.

**Evidence I relied on.**
- CI 49824089270 at Xapiand:4a23a3500 (same code as 838176f9a, `git diff` empty outside .campaign/). All six jobs
  passed: Build + unit + smoke (RelWithDebInfo, -DASSERTS=ON, async_check --strict), Unit tests under TSan
  (TSAN_OPTIONS halt_on_error=1, lock-order detection on), Unit tests under ASan + UBSan, both sanitizer builds,
  Functional E2E.
- Round 98k jobs at Xapiand:63b37b04e (code = 838176f9a), as `campaign brief cluster` lists them for A1-A4 and A6-A15.
  Among them, the load loop 261216-070136-7ccc63 passed 90 of 90 runs under 4 hogs.
- Fails-without for this range's two fixes:
  - 261216-032557-08e251: place_replica without its path lock, exit 1.
  - 261216-032608-bda920: only the leader's miss marks, exit 1.
- T1's m5: 261215-133740-849218 and 261215-152302-c98a15, both exit 1.
- D1's m6: 261215-133743-9bf954, exit 1.

**What I checked myself** (code reading at 838176f9a; no probe job, because no suspicion was left that a run would
settle better than the evidence above):
- **The per-path placement lock** (pool.cc:1180-1184, pool.h:553):
  - It is a `std::lock_guard` in a synchronous function. Every caller runs it inside a synchronous chore or resolve
    body: found (pool.cc:1118, from the catalog's resolve at :799), found_replica (:1293, :1321) and join_replica
    (:1362). No co_await or reactor wait sits inside its scope.
  - Nothing it calls takes it again. held_marker, the create_index_directory family, ReplicaList lookup, put and
    erase, and groups_->holds never reach place_replica.
  - ReplicaList::put(wait) elects a writer among its callers (replica_list.cc:520-528, write_until). Its posted
    checkpoint is waited on only by ~ReplicaList and checkpoint() (:388, :645), never by lookup or put.
  - So a founder holding a stripe never waits on a WorkPool task. Workers queued on one stripe cannot starve the
    holder, and the order stays catalog, then stripe, then list or journal, with no reverse edge.
  - The assert (pool.cc:1183) is live in CI's ASSERTS=ON unit build and TSan unit job, which run
    test_two_founders_of_a_replica_both_answer, and neither fired.
- **Keepalive marking** (membership_node.cc:704-718, node.cc:155-161): every miss now calls `hints_.gone(to)`.
  - `to` is never the node itself (next_member skips self_).
  - A mark only reorders routing: write_route.cc:213 skips an unreachable node and tries the next replica. A false
    mark is a detour of at most two probe intervals, never a wrong answer.
  - Only the leader is still forgotten (`set_leader(0)`).
- **The 98k bounds.** I paired every `-`/`+` limit in 838176f9a's diff of test_cluster_node.cc, test_node.cc and
  test_rpc.cc with hosts.h's values: interval 500 ms, down_after 3, duplicate_window 2 s, sweep 250 ms, dial 1 s,
  election 500 ms, probe 1 s, announce 300 ms, join_idle 10 s.
  - Every new limit is greater than or equal to its former one.
  - The ones that rose: 1500 ms to leader_change 2500, 2 s to leader_change 2500, 2 s to down_latest 2250 (the until
    and the measured upper bound), 5 s to root_formation 5500, and 5 s to token_issue 6000.
  - Unchanged: down_earliest = 1000 (the former lower bound), `reach` to membership_change = 2500, and join_idle
    = 10 s.
  - None is lowered.
- **98h's retired bound** (2 s to `reach` 2.5 s) rose too.
- **98j's stored_closed.** Groups::keep does its work, the transport's store included, on the group loops
  (groups.cc:467-485), where the test now counts. So the 64 B bound still covers both tables.
- **Round 97** (intent groups, `fresh`, created_again, Finishing as an atomic plus an event):
  - Finishing publishes found and failure before `done.store(release)`, and the request reads them after
    `done.load(acquire)` (index_delete.cc:492-504, :875-879).
  - The cancel callback holds a raw pointer only inside the block that ends before `finishing` goes out of scope.
  - X1, the resume dropping a re-created index at other keys, is one-delete's (D213) and is not raised here.
- **The fifteenth re-check's open rows at this head:**
  - T1: test_pool.cc:2062-2067 checks `!dropping(path)`, opens with DB_OPEN and checks `asked == 1`, so its "drops
    nothing" is no longer vacuous.
  - A1: Finishing has no mutex left, and async_check is green in CI.
  - R1, C1, C2: green in CI 49824089270, including Build + unit's ctest and Unit TSan.
  - E1 and RT1: 98k jobs green.

| ID | Blocking | Kind | Attribution | Finding | Evidence | Class | Regression |
|---|---|---|---|---|---|---|---|
| T1 | no | (closed) | introduced by the branch | The first-pin test now fails if the 503 delete dropped anything. | test_pool.cc:2062-2067; m5 849218, c98a15 exit 1 | a 503 delete drops nothing | "" |
| A1 | no | (closed) | introduced by the branch | Finishing's mutex is gone (atomic `done` + `task::event`), so drop_here has no unclassified wait. | index_delete.cc:492-504; CI 49824089270 Build + unit green | CI green | round 96 |
| R1, C1, C2, E1/RT1 | no | (closed) | introduced by the branch | Green in CI and in the 98k reruns. | CI 49824089270 (all six jobs); 98k jobs at 63b37b04e | CI green | "" |
| P1 | no | (closed in code) | introduced by the branch (founding is cluster code) | Two founders of one replica (an open's found and a placement's found_replica) both saw no marker, and the second got create_exclusive's EEXIST, a 500. Founders now check and write under a path stripe. There is no await or reentry under it and no reverse lock edge. | pool.cc:1180-1184; mutant 08e251 exit 1; CI TSan unit green | a path's founders check and write as one step | "" |
| K1 | no | (closed in code) | introduced by the branch | A miss to a contact after the leader was forgotten marked nothing, so a slowly stopping node stayed reachable. Every miss now marks. | membership_node.cc:704-718; mutant bda920 exit 1; reachable x60 98i 050622-98fc1a | a missed keepalive marks its node | "" |
| B1 | no | (closed) | n/a (tests) | 98k and 98h never lower a limit. Every derived bound is greater than or equal to its former literal, as listed above. | 838176f9a diff; hosts.h:296-352 | a test wait is at or above its mechanism's worst case | "" |
| N1 | no | note | introduced by the branch | The stripe keys on the lexical path (`comparable_path(path, false)`). Two spellings that one directory aliases (case-insensitive APFS) take different stripes, so the race falls back to its pre-lock outcome: one founder's 500, never two markers (create_exclusive). Index-path aliasing itself is the pool's, not this lock's. | pool.cc:1182, :1247 | a path's founders check and write as one step | round 98i |
| N2 | no | note | introduced by the branch | Keepalive's deadline is one interval (500 ms). Under load a contact asked once the leader is forgotten may now be marked, until the next probe answer (at most 2 s). Routing then tries the next replica, a detour rather than a wrong answer. The load loop (7ccc63, 90 of 90) did not show it. | membership_node.cc:608, :710-711; write_route.cc:213 | a missed keepalive marks its node | round 98i |
| A5-r | no (pending: the land gate needs A5's evidence) | gap | already on master (the toolchain) | fuzz rpc_methods has no passing run at the head. 070113-acec54 failed at its build: Homebrew clang with the MacOSX.sdk `-I` under -pedantic-errors, master's hunt Xapiand:b80da4c95. eb42b5 hit the 30-minute cap. Build 093704-3bdb08 is running. No rpc decoder source changed in e7d8c50c6..838176f9a (no src/cluster/rpc* in the diffstat). | campaign job list; Xapiand:b80da4c95 | evidence | "" |

**Not run.**
- No probe job. Every suspicion was settled by the code reading above, or by CI and mutant jobs at this code.
- No mutant for the "dropping before the pin" shape that the fifteenth re-check named. The DB_OPEN check
  (test_pool.cc:2065) makes it fail by reading.
- No TSan run of test_pool, which CI's sanitizer matrix skips.
- No macOS case-alias run for N1.
- I wrote this review as a subagent, not as a session titled `xapiand · reviewer cluster correctness`.
