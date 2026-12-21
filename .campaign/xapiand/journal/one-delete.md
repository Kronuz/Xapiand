# one-delete: journal

State: waiting on jobs 261221-142824-507983 261221-142828-1776eb 261221-142831-0aa19f 261221-142835-994b58 261221-142839-fa31a1 261221-142845-6299eb 261221-142850-3a0f97 261221-142852-1e268a 261221-142855-358653 261221-142857-b599f9 261221-142901-be95f5 (round 4, Xapiand:8cd01178b)
Quest: .campaign/xapiand/quests/one-delete.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

- T1 round 4 (msg-3, msg-4; master merged at c36060ca8):
  - root_close_in_flight: node1 restarts after its first token (option (a), the parked Xapiand:9fde79a09 hunk).
  - drop_here inlined into `index_delete::run`'s node-local branch; test_pool's first-pin case calls
    `DatabasePool::begin_drop` (the pin both the node-local delete and the leave start with).
  - `RootRead::Outcome::closed` deleted. N1: `PlacementRequest::Op::drop` (wire op 3 left unused), its handler,
    `ShardMap::drop`, `ShardMap::drop_index`, `IndexRecords::drop_index`, the server's override,
    `RootRecords::drop_index`, `Group::drop_index`; every test fake's override. Tests that erased a record now erase
    it as a delete does (its tombstone, then the last ack's empty one): test_shard_map read/attributes/drop,
    parity_placement's `Root::drop`; test_rpc_methods' round trip uses `tombstones`.
  - "Finishing ..." log lines read "Resuming ..." (the gate's `Finishing` name).
  - A3 gate: `test_one_delete_path_is_left_in_src` in tests/test_index_delete.cc (greps src/ for the design's names,
    IndexShards::Outcome::closed kept); docs/mechanisms/index-delete.md rewritten (one path, the answers table from
    Q5 (a), node-local guarantees and the Q1 residue, intent table without `created_again`/groupless rows).
  - CI cause at 59fb75f93 (run 49954310800, all three ctest jobs): (1) root_close_in_flight (fixed above);
    (2) test_index_delete_http "foreign-schema writers racing a DELETE": writers saw 503 while the tombstone was up,
    which is D10/Q5 (a)'s designed answer; the check now accepts 503 (and no other >= 300). Both are this branch's.
  - msg-3: both index-delete Python tests take flake-hunt's `free_port` (tests/cluster/test_cluster_process.py).

## Next

1. Round 4 code at Xapiand:8cd01178b. Local (quiet light, build-ninja): test_index_delete 754 checks (gate: 274 files,
   0 names), shard_map read/attributes/drop, parity_placement, rpc_methods, test_pool first-pin and registration,
   replica_list, test_index_delete_http, node foreign_save and predrop, root_close_in_flight (14.9 s): each exit 0.
   Evidence queued (Evidence, round 4); branch pushed.
2. Review (durability lens; design and correctness as the lead rules). M2 (D2's cost on a closed node's PUT) not run.

## Blocked on

- Lead, file set: msg-4's "each with its test updated" touches tests outside the set: tests/cluster/test_shard_map.cc,
  tests/cluster/test_cluster_parity_placement.cc, tests/cluster/test_rpc_methods.cc (they called the deleted
  `ShardMap::drop`/`drop_index`, `RootRecords::drop_index`, `Op::drop`). Edited; recommend adding them to the set.
- Lead, follow-up outside the set: `PlacementAnswer::done` (drop's answer, src/cluster/rpc_methods.cc encode/decode
  "d") is now never set; its removal needs rpc_methods.cc.
- `campaign brief` flags src/manager.cc outside the file set (the lead lent it: kept, as told).

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | docs/design/one-delete.md revision 2 at Xapiand:003d5e053; M1 jobs at Xapiand:4e6d1c0b9, each exit 0 RESULT: PASS: F1 261216-134103-c14ca2, F2 261216-134104-17b012, F3 261216-134105-a930ef; round 1 M1 261216-130257-ca48f1; design review CHANGES at 7db6cca1b, fixes awaiting confirmation |
| A2 | round 1 (step 1, D10) at Xapiand:b82a15c82: node suite 261216-142856-a967d5; F1 fails-without at mutant/one-delete/d10 (Xapiand:2641c9bea) 261216-142904-ddc42a; D8 fails-without at mutant/one-delete/d8 (Xapiand:83852a7f2) 261216-142911-34f58a. Round 2 (step 2b) at Xapiand:61e046c21: node suite 261216-152715-ff37e3, test_index_delete 261216-152719-b970fe, parity_parts 261216-152724-e4bcfe; X3 fails-without at mutant/one-delete/d2 (Xapiand:b7749c605) 261216-152731-65c267; D2 probe fails-without at the same mutant 261216-152738-22cecc; restart row fails-without at mutant/one-delete/reconcile (Xapiand:5dec149d6) 261216-152744-ffaf7a |
| A3 | round 2: node suite 261216-152715-ff37e3 (predrop on `.predrop`), test_index_delete 261216-152719-b970fe (one intent kind). The grep gate and drop_here's deletion wait (Blocked on) |
| A4 | round 1: cluster check 261216-142916-ddc312 (exit 0). Round 2: cluster check 261216-152751-72774a, ^cluster_ ctest 261216-152807-375cec |
| A5 | T1 (not built) |

Round 3 at Xapiand:d7c06c1a3 (all passed): node 0a724e, parity_parts df6448, F1 fails-without 830bd7, test_index_delete
f173cf, cluster check e3afd6, probe 519d1c; A1 model reruns d5dde8, 692a75, 03045e, 188bb2.

Model M1 (job 261216-130257-ca48f1, PASS): tombstone never loses (1262 states, 1 failure + 1 crash;
648 states, 2 crashes), every state completes; drop_here loses (X3: fail at the second shard, write
founds key 0 with the record's G1, the resume drops it); local loses only with a failure injected;
`unfenced` mutant loses; `by_path` mutant never loses on one node (D5).

Review findings (reviews/one-delete-design.md), round 2:
- F1 (class: every writer passes the tombstone): D10, `ShardMap::place` answers a new
  `Placement::Outcome::deleted` for a tombstoned record (503). Sites: view creates, foreign save
  (schemas_lru.cc:184-189), `--restore` (handler.cc:1149); non-writers and droppers listed in the class
  section. Planned test `test_a_foreign_save_into_a_tombstoned_index_is_refused`, both fixtures,
  fails without place as at shard_map.cc:789-800. M1 `placed`: never loses at 0f/2c (648), loses at
  1f/1c via "write a@0 (save): acked" (job c14ca2).
- F2: M1 `write` refuses a missing replica of a tombstoned record (found). `unfenced` never loses at
  0f/2c (648), loses at 1f/1c only through "fail at 1" (job 17b012). D2's loss restated; D2-probe row's
  fails-without is liveness; X3's row is the safety fails-without.
- F3: restart row's mutant = no `reconcile` at start (manager.cc:1237); test reads the root before any
  request. M1 `restarts` check: noreconcile leaves 1026/1143 and 720/812 states unfinished; droprec 0
  (old mutant not catchable, matches P4) (job a930ef).
- N1 Op::drop + drop_index chain in the deleted table and grep gate. N2 leave_replica named as kept.
  N3 listen() crash rows in D8. N4 D8 fails-without reworded. N5 -> Q5 (owner). N6 one line in D7.

Round 4 at Xapiand:90cffc1f9 (code Xapiand:8cd01178b): A1 models (`--inputs docs/design/one-delete/**`): M1
261221-142850-3a0f97, F1 261221-142852-1e268a, F2 261221-142855-358653, F3 261221-142857-b599f9. A2/A3: node suite
261221-142824-507983, test_index_delete with the A3 gate 261221-142828-1776eb, parity_parts 261221-142831-0aa19f,
ctest test_index_delete_http + test_pool + test_replica_list 261221-142835-994b58. A4: ^cluster_ ctest
261221-142839-fa31a1, cluster check (campaign verify) 261221-142901-be95f5, root_close_in_flight fails-without at
mutant/one-delete/root-close-r4 (the restart removed) 261221-142845-6299eb. A2's earlier fails-withouts stand (X3
65c267, D2 probe 22cecc, restart row ffaf7a, F1 830bd7, D8 34f58a). A5: branch pushed for CI.

## Messages

- msg-1: answered in round 3: the group does not grow at the refused save; the F1 test checks the 503 is the
  placement's (fails-without 830bd7). Detail in one-delete-history.md and Xapiand:9fde79a09.
- msg-2: answered in round 3: root_close_in_flight's install came from the swap; fixed in round 4 by node1's restart.
- msg-3: both index-delete Python tests take flake-hunt's `free_port` (tests/cluster/test_cluster_process.py).

## Next

1. Round 4 code at Xapiand:8cd01178b. Local (quiet light, build-ninja): test_index_delete 754 checks (gate: 274 files,
   0 names), shard_map read/attributes/drop, parity_placement, rpc_methods, test_pool first-pin and registration,
   replica_list, test_index_delete_http, node foreign_save and predrop, root_close_in_flight (14.9 s): each exit 0.
   Evidence queued (Evidence, round 4); branch pushed.
2. Review (durability lens; design and correctness as the lead rules). M2 (D2's cost on a closed node's PUT) not run.

## Blocked on

- Lead, file set: msg-4's "each with its test updated" touches tests outside the set: tests/cluster/test_shard_map.cc,
  tests/cluster/test_cluster_parity_placement.cc, tests/cluster/test_rpc_methods.cc (they called the deleted
  `ShardMap::drop`/`drop_index`, `RootRecords::drop_index`, `Op::drop`). Edited; recommend adding them to the set.
- Lead, follow-up outside the set: `PlacementAnswer::done` (drop's answer, src/cluster/rpc_methods.cc encode/decode
  "d") is now never set; its removal needs rpc_methods.cc.
- `campaign brief` flags src/manager.cc outside the file set (the lead lent it: kept, as told).

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | docs/design/one-delete.md revision 2 at Xapiand:003d5e053; M1 jobs at Xapiand:4e6d1c0b9, each exit 0 RESULT: PASS: F1 261216-134103-c14ca2, F2 261216-134104-17b012, F3 261216-134105-a930ef; round 1 M1 261216-130257-ca48f1; design review CHANGES at 7db6cca1b, fixes awaiting confirmation |
| A2 | round 1 (step 1, D10) at Xapiand:b82a15c82: node suite 261216-142856-a967d5; F1 fails-without at mutant/one-delete/d10 (Xapiand:2641c9bea) 261216-142904-ddc42a; D8 fails-without at mutant/one-delete/d8 (Xapiand:83852a7f2) 261216-142911-34f58a. Round 2 (step 2b) at Xapiand:61e046c21: node suite 261216-152715-ff37e3, test_index_delete 261216-152719-b970fe, parity_parts 261216-152724-e4bcfe; X3 fails-without at mutant/one-delete/d2 (Xapiand:b7749c605) 261216-152731-65c267; D2 probe fails-without at the same mutant 261216-152738-22cecc; restart row fails-without at mutant/one-delete/reconcile (Xapiand:5dec149d6) 261216-152744-ffaf7a |
| A3 | round 2: node suite 261216-152715-ff37e3 (predrop on `.predrop`), test_index_delete 261216-152719-b970fe (one intent kind). The grep gate and drop_here's deletion wait (Blocked on) |
| A4 | round 1: cluster check 261216-142916-ddc312 (exit 0). Round 2: cluster check 261216-152751-72774a, ^cluster_ ctest 261216-152807-375cec |
| A5 | T1 (not built) |

Round 3 at Xapiand:d7c06c1a3 (all passed): node 0a724e, parity_parts df6448, F1 fails-without 830bd7, test_index_delete
f173cf, cluster check e3afd6, probe 519d1c; A1 model reruns d5dde8, 692a75, 03045e, 188bb2.

Model M1 (job 261216-130257-ca48f1, PASS): tombstone never loses (1262 states, 1 failure + 1 crash;
648 states, 2 crashes), every state completes; drop_here loses (X3: fail at the second shard, write
founds key 0 with the record's G1, the resume drops it); local loses only with a failure injected;
`unfenced` mutant loses; `by_path` mutant never loses on one node (D5).

Review findings (reviews/one-delete-design.md), round 2:
- F1 (class: every writer passes the tombstone): D10, `ShardMap::place` answers a new
  `Placement::Outcome::deleted` for a tombstoned record (503). Sites: view creates, foreign save
  (schemas_lru.cc:184-189), `--restore` (handler.cc:1149); non-writers and droppers listed in the class
  section. Planned test `test_a_foreign_save_into_a_tombstoned_index_is_refused`, both fixtures,
  fails without place as at shard_map.cc:789-800. M1 `placed`: never loses at 0f/2c (648), loses at
  1f/1c via "write a@0 (save): acked" (job c14ca2).
- F2: M1 `write` refuses a missing replica of a tombstoned record (found). `unfenced` never loses at
  0f/2c (648), loses at 1f/1c only through "fail at 1" (job 17b012). D2's loss restated; D2-probe row's
  fails-without is liveness; X3's row is the safety fails-without.
- F3: restart row's mutant = no `reconcile` at start (manager.cc:1237); test reads the root before any
  request. M1 `restarts` check: noreconcile leaves 1026/1143 and 720/812 states unfinished; droprec 0
  (old mutant not catchable, matches P4) (job a930ef).
- N1 Op::drop + drop_index chain in the deleted table and grep gate. N2 leave_replica named as kept.
  N3 listen() crash rows in D8. N4 D8 fails-without reworded. N5 -> Q5 (owner). N6 one line in D7.

Round 4 at Xapiand:90cffc1f9 (code Xapiand:8cd01178b): A1 models (`--inputs docs/design/one-delete/**`): M1
261221-142850-3a0f97, F1 261221-142852-1e268a, F2 261221-142855-358653, F3 261221-142857-b599f9. A2/A3: node suite
261221-142824-507983, test_index_delete with the A3 gate 261221-142828-1776eb, parity_parts 261221-142831-0aa19f,
ctest test_index_delete_http + test_pool + test_replica_list 261221-142835-994b58. A4: ^cluster_ ctest
261221-142839-fa31a1, cluster check (campaign verify) 261221-142901-be95f5, root_close_in_flight fails-without at
mutant/one-delete/root-close-r4 (the restart removed) 261221-142845-6299eb. A2's earlier fails-withouts stand (X3
65c267, D2 probe 22cecc, restart row ffaf7a, F1 830bd7, D8 34f58a). A5: branch pushed for CI.

## Messages

- msg-1: the group does not grow at the refused save at the mutant: `CHECK_EQ(pool.live_group("ts"), old_group)`
  right after it held there. "2 before, 3 after" is the save after the leave ends, a new incarnation by design; head's
  passing runs print it too (261216-152715-ff37e3 log :30241, :30244). The mutant's 503 comes from a second fence:
  ClusterSchemas reads ts's tombstoned record as not present and record_schema refuses a writable open
  (schemas_lru.cc:395, "The root's record of 'ts' is not available"), after the placement answered placed and the
  save resolved the old incarnation's groups. The test now checks the 503 is the placement's ("Index ts is being
  deleted"); fails-without rerun at mutant/one-delete/d10-r3 (rebased on head): 261216-175131-830bd7.
- msg-2: root-caused: the case's install came from the swap (closed node stopped at the first token, its close cut the
  root log, the open node started on the checkpoint). Step 1 opens the port in place, so the log stays whole, joiners
  catch up by appends and no install runs: 0 installs in 4 attempts (job 375cec, and locally). Not a flake and no
  product bug: the case's premise changed. Fix: node1 restarts after its first token (its close checkpoints the root);
  passes locally in 15 s, probe 261216-175137-519d1c. The file left the set (lead's note), so the change is parked on
  park/one-delete/root-close-restart and recorded under Blocked on.
- msg-3: done: tests/test_index_delete_http.py and tests/test_index_delete_gate_bench.py import `free_port` from
  tests/cluster/test_cluster_process.py (as test_query_dsl_date_http.py does); no tests/cluster/testlib exists.
- msg-4: done: root_close_in_flight takes (a) (node1 restarts after its first token); drop_here and its test_pool
  caller, `RootRead::Outcome::closed` and the drop_index pair (N1, with ShardMap::drop and Op::drop) deleted, tests
  updated (three of them outside the set: Blocked on). Master merge c36060ca8 kept.

## Result

Design only (T0). Q-answers by id: no msg-N listed by `campaign brief` at start.

## Rulings I made

- D1: step order reversed from the diagnosis (port in place before the delete moves): with the swap,
  a request's coroutine cannot hold the closed node across co_await safely.
- D2: `record` also reads the own root (not only read/replace/tombstones): pass_gates uses it; M1's
  `unfenced` mutant shows the loss otherwise. IndexShards::closed stays (step 3's).
- D5: A2's fails-without is the fence mutant, not "the leave drops by path" (M1: undetectable on one node).
- D7: `index.` intents refused like torn ones (no tag carries them); groups mandatory in the one format.
- D10 (F1): fence at `place` rather than ClusterSchemas reading the root while closed: one site covers
  the save, --restore and the views, stays in the file set, and leaves the schema home to Q3.
- M1 per-finding jobs run without `--for A1`: the tool refuses `--for` on an [artifact] criterion.
- T1 D8: a closed node with `--cluster-port 0` binds 9880 at its first token (the port its record already names);
  "0 picks one" there needs a peer setter in membership_node.* (out of the set). Every test passes a port.
- T1 D8: move_schemas skips an index deleted between its list and its read (absent); the load test found the token
  answering 503 otherwise (master's race too).
- T1 F1 test: the leave fails at `intent` (nothing dropped, gate free) on a one-shard index rather than at the first
  `shard` of two: the same class, and the fails-without does not depend on which shard the schema id routes to.
- T1 r2: the first token's schema move does not hold deletes (the load test refused the token 1 round in 40 with
  "the root did not take the schema of gone0": a tombstone commit between its read and its replace). It skips an
  index tombstoned or erased meanwhile and re-reads on a conflict (16 attempts). No mutant job: the race fires about
  1 round in 40, too rare for a fails-without; the D8 load job (50 rounds) covers it.
- T1 r2: test_a_power_cut_at_each_marker_step's drop erases the test's record after drop_local (`drop_whole`), as
  the leave's ack does: DatabasePool::drop's record step is gone.
- T1 r2: the deadline test (was ..._finishes_detached, 504) is `test_a_delete_whose_drop_is_held_answers_its_commit`:
  the drop held past request_budget, the DELETE answers 204 after it (the inline leave waits for a begun drop), per
  D3 and Q5's table. The ack past the deadline is left to the next request that meets the tombstone.
- T1 r2: the D212 case runs on a recorded index (204, leave logged, the next GET leaves it) and on `.predrop`
  (500, serves whole): A3's node-local row.
- T1 D8 test: the cluster port is checked by `Server::port()` and a second token create (200, the open node mints),
  not a connect: the port binds the node's address, not 127.0.0.1.

- T1 r4: the A3 gate is a case of tests/test_index_delete.cc (finds src/ from `__FILE__`), not a new test binary:
  no CMakeLists.txt change (outside the set) and no extra link of the whole server for a grep.
- T1 r4: `Op::drop`'s wire number 3 stays unused; `attributes` 4 and `tombstones` 5 keep theirs (formats open, but a
  mixed-version cluster in tests keeps parsing).
- T1 r4: test_pool's first-pin case moves to `begin_drop`: without a manager it cannot reach `index_delete::run`, and
  the bound it checks is begin_drop's for the node-local delete and the leave alike.
- T1 r4: test_index_delete_http's foreign-save race accepts 503 (the placement's refusal of a tombstoned index, the
  answer Q5 (a) states); any other status >= 300 still fails it. No mutant: the change follows the designed answer.
- T1 r4: the "Finishing the delete/deletion" log lines read "Resuming ...": the gate's name list includes `Finishing`.

Session note: this contributor ran as a subagent, not a titled `xapiand · contributor one-delete` session.
