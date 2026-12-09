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
