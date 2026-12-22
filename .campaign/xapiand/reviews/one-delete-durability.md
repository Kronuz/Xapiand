# one-delete review: durability

Commit: Xapiand:8cd01178b
Verdict: APPROVE
Date: 2026-12-21

APPROVE: lands as is, at this commit's code, with no blocking finding. The probes ran at
Xapiand:5a287b3ef, whose src/, tests/ and docs/ are byte-identical to 8cd01178b.

## Evidence I relied on

- Node suite 261221-142824-507983: the crash test on the closed fixture (killed at committed, intent, shard,
  dropped, settings, forgotten, removed, acking: each "whole"), the foreign save on both fixtures, the failed
  leave, the first token under load. 93 checks.
- test_index_delete with the A3 grep gate 261221-142828-1776eb; parity_parts 261221-142831-0aa19f;
  http + pool + replica_list 261221-142835-994b58.
- `^cluster_` 261221-142839-fa31a1 (135/135, root_close_in_flight included); cluster check 261221-142901-be95f5.
- root_close_in_flight's fails-without 261221-142845-6299eb: without node1's restart, 4 rounds find no install.
- Models 3a0f97, 1e268a, 358653, b599f9 (M1 base, F1, F2, F3: PASS).

## What I checked myself

Scripts are in `.scratch/xapiand/review-one-delete-durability/` and can be rerun as they are.

- **P1, job 261221-162052-5ea3d1 (exit 0, 54 checks).** `p1_crash_steps.sh` applies `patch_crash_test.py`.
  It is the crash-at-each-step test with three changes:
  - It runs on the closed fixture and on the open one.
  - After the restart it also checks that no `strata` is left under the index and that no group directory is left
    in `.xapiand/groups.deleted`.
  - After the recreate, a second restart must serve only the new incarnation: doc 1 new, docs 2 and 3 404,
    count 1, record present, no intent.

  Every step passes on both fixtures: no resurrected replica and no orphaned record.
- **P2, job 261221-162106-655277 (exit 0).** `p2_foreign_race.py` runs test_index_delete_http's foreign race 10
  times on a closed node and records every non-2xx body.
  - All 7 non-2xx answers were `503 ... is being deleted: its holders have not dropped their replicas yet`, the
    placement's D10 refusal.
  - After every race a new save into the deleted index answered 204 (the tombstone went).
  - 1000 sequential PUTs on a closed node gave p50 2.25 ms, p99 7.37 ms and max 9.73 ms, under a light hold:
    a bound check, not a measurement.
- **Code read.** `leave`, `run`, `drop_intent`, `reconcile` and `finish` (src/database/index_delete.cc); the start
  order (manager.cc:1273-1275: register_indexes skips pending deletes and tombstones, then reconcile);
  `Node::listen` and the `open_port` marker order (node.cc, server.cc:602-606); the placement decode and answer
  (rpc_methods.cc:466-470, shard_map.cc:206-256, :349, :382-399).

### Answers to the five questions

1. **Crash at every step: yes, it converges.**
   - On both fixtures a restart alone erases the record. A second restart finds only the new incarnation (P1).
   - The ack follows the synced drops, and the erase is the last ack (index_delete.cc `leave`), so no state has
     a record erased while a replica of its group is live. register_indexes therefore re-records nothing.
   - The model covers what the code test does not:
     - two crashes (the test kills once);
     - failures injected at every leave step.
   - The code covers what the model does not:
     - a fresh intent removed when the first pin fails (the model keeps it, which is more conservative);
     - concurrent leaves on one node and the ack's compare-and-set at the stamp (gate-serialized; a conflict
       re-reads), which the model does not represent (N6);
     - `index.` files refused by `other_intent`.
   - Neither covers the root commit's own durability. That is the strata group's, unchanged here.
2. **Rolling upgrade.**
   - The only previous-version sender of Op::drop is a closed node's `index.` finish (`drop_record`) resumed
     after its port opened, with the root leader on a new node. Open nodes never sent op 3 over the wire.
   - A new leader decodes op 3 (`Op(u64(..., tombstones))` accepts it) and falls off the switch in
     `ShardMap::answer` without replying. The old asker times out at its 2 s per-ask deadline; a write op is not
     retried; `drop_record` raises not_available; the old node keeps its intent.
   - The cost is bounded, and only on unreleased dev builds (formats open, D7). See N1.
   - No new node sends anything an old node does not parse.
3. **root_close_in_flight still holds its case.** Its pass asserts `held`, an install observed in flight and
   node1 exiting 0 within 15 s (fa31a1), and the mutant shows that without the restart no install happens
   (6299eb). The first token's log cut no longer exists in production, and the stop's checkpoint is the cut the
   case needs. No coverage was lost.
4. **Nothing else is hidden today.** P2 saw only the placement's refusal, and each race stayed live afterwards.
   But the test as written would also pass:
   - a 503 of another kind (the root unknown);
   - a tombstone that never ends.

   See N3.
5. **M2: the cost is bounded, not measured.**
   - The added work is one root `record` lookup per written index path. It is answered on the leader's home
     loop, bounded by the request's deadline (shard_map.cc:491-518 via `lookup_until`), the same read an open
     cluster of one pays on master.
   - P2 saw no PUT over 10 ms. Whether the per-write home-loop hop costs throughput is M2's question, and it is
     still owed (N4).

## Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| N1 | no | nit | this branch | A placement request with the retired op 3 is decoded and never answered; the asker waits out its 2 s deadline | rpc_methods.cc:470; shard_map.cc:206-256 (no case, no reply); shard_map.cc:349 | refuse op 3 in `PlacementRequest::decode` (Malformed: bad_request), with a test_rpc_methods case | retired wire ops answer at once | |
| N2 | no | gap | this branch | The A2 restart test checks less than the design's row says: no shard-file or `.deleted` check, no second restart after the PUT, the closed fixture only | test_index_delete_node.cc:495-530, :1114-1131; design A2 (restart) row | adopt P1's checks (patch_crash_test.py) into the suite; P1 passes at this code | a crash at any step converges to deleted | |
| N3 | no | gap | this branch | test_index_delete_http accepts any 503 in the foreign race and checks no liveness, so a root-unknown 503 or a tombstone that never ends would pass | tests/test_index_delete_http.py:173; P2 655277 shows only the placement's 503 today | accept 503 only with "is being deleted" in its body; after each race, a save into the deleted path must answer 2xx | every writer passes the tombstone | |
| N4 | no | gap | this branch | M2 (D2's per-write root read on a closed node) not measured; bounded per request | shard_map.cc:491-518; P2 655277 (max 9.73 ms, not a measurement) | run M2 as the design states (B50 method, quiet strict) before the fast-path decision | | |
| N5 | no | defect | main | The `open` marker is written with no fsync of the file or its directory. A power cut after the token answered can restart node1 closed with joiners admitted | server.cc:690-695 (master server.cc:751-756) | hunt candidate: write it through the intent's PosixIO publish (sync, rename, directory sync) | durable identity markers | |
| N6 | no | nit | this branch | M1 has no concurrent leaves on one node (met, nudge, reconcile) and no ack CAS; the code serializes them at the remove gate and re-reads on conflict | index_delete.cc `leave` (gate scope, CAS loop); model.py `events` (one pc) | optional: a model row with two leaves and a stamp | | |

## Not run

- Power-cut (not kill -9) crashes of the delete steps on the closed fixture. The intent and drop syncs are the
  existing mechanisms' and were read, not cut.
- A crash during the restart's own leave (two crashes). This is covered by M1 only.
- A mixed-version cluster run for N1: that it is bounded rests on the 2 s ask deadline at shard_map.cc:349.
- TSan: no race suspected in this lens.
- Session note: this reviewer ran as a subagent, not a titled `xapiand · reviewer one-delete durability` session.
