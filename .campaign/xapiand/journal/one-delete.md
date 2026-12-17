# one-delete: journal

State: blocked on lead (2026-12-16): round 3's jobs all passed (0a724e, 830bd7 fails-without, f173cf, df6448, e3afd6, probe 519d1c, models). Left: park/one-delete/root-close-restart and RootRead::Outcome::closed / the root's drop_index wait for parity-rows (tests/cluster/test_cluster_process.py, membership_root.*); drop_here's deletion waits for clean-close (tests/test_pool.cc, pool.*, manager.*). Review after those steps.
Quest: .campaign/xapiand/quests/one-delete.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

- T0 design accepted at Xapiand:a7cc23c41 (F1-F3 confirmed by jobs). D216 rulings: Q5 (a) (state the new codes in
  index-delete.md), Q2 and Q1 and Q3 out of scope, Q4 file set extended (membership_root.*, membership_node.*,
  tests/CMakeLists.txt still out: parity-rows holds them).
- T1 round 1 (implementation), master merged at 70db06896:
  - Step 1 (D1, D8): `Node::listen` opens the closed node's port in place; the swap, the tagged word,
    `Placements`, `root_step`, `exclusive_for_test`, `placement_bound` deleted; the four swap tests replaced by
    `test_the_first_token_under_load_loses_no_write` (50 rounds); shard-groups.md "The root view" rewritten.
  - Step 2a (D10): `ShardMap::place` answers `Placement::Outcome::deleted` for a tombstoned record (503);
    `test_a_foreign_save_into_a_tombstoned_index_is_refused` (open fixture now; closed fixture after step 2b).
- T1 round 2 (step 2b) at Xapiand:5809a2908: D2 (own-root reads), D3 (one branch), D6 (drop_here node-local only,
  inline), D7 (one intent kind, groups mandatory), D9 b, DatabasePool::drop/drop_record deleted; move_schemas skips a
  concurrently deleted index and re-reads on conflict; allowlist rows 108-113 dropped (async_check --strict exit 0).
  Tests: X3, D2 probe (restart), restart row (root read before any request; committed..acking), F1 on both
  fixtures, predrop on a recorded and a `.` path, held-drop DELETE 204. Local (quiet light): node suite exit 0 (20
  load rounds), parity_parts exit 0, test_index_delete exit 0.

- T1 round 3 (fixes for msg-1, msg-2), master merged at 92c3712e8:
  - msg-2: root_close_in_flight's install came from the swap (the closed node stopped at the first token, its close
    cut the root log at a checkpoint, the open node started on it). With the port open in place the root log stays
    whole, joiners catch up by appends and no install runs (the log: no "root install under way" in 4 attempts, ~193
    slices each). The case's fix (node1 restarts after its first token: the stop's close cuts the log, as the swap
    did) is parked on park/one-delete/root-close-restart (Xapiand:9fde79a09): the file left the set (lead's note).
  - msg-1: the F1 test also asserts the 503 is the placement's ("Index ts is being deleted").

## Next

0. Round 3 (Xapiand:d7c06c1a3, master merged): node suite 261216-175128-0a724e, F1 fails-without at
   mutant/one-delete/d10-r3 (Xapiand:d1781be92) 261216-175131-830bd7, test_index_delete 261216-175133-f173cf,
   parity_parts 261216-175135-df6448, cluster check 261216-175141-e3afd6; probe 261216-175137-519d1c (the parked
   root_close_in_flight change, 3 runs). The ^cluster_ suite is not resubmitted: it fails root_close_in_flight at this
   branch until the case changes (Blocked on). Branch pushed. Then review.
1. Round 1 jobs (step 1 + D10 at Xapiand:b82a15c82), results stand: node suite 261216-142856-a967d5, F1 fails-without
   at mutant/one-delete/d10 261216-142904-ddc42a, D8 fails-without at mutant/one-delete/d8 261216-142911-34f58a
   (plain build; if it passes, the D8 fails-without is CI's TSan/ASan), cluster check 261216-142916-ddc312 (done, 0).
2. Round 2 (step 2b, code Xapiand:5809a2908, jobs at Xapiand:61e046c21): the eight jobs in State and Evidence, then
   review. Branch pushed.
3. Then: index-delete.md rewrite (Q5 codes, node-local guarantees, Q1), the A3 grep gate test
   (tests/test_index_delete_gate.cc greps src/), M2. Last, after clean-close and parity-rows land: drop_here's
   test_pool.cc caller, RootRead::Outcome::closed and the root's drop_index (membership_root.*).

## Blocked on

- blocked on lead: tests/cluster/test_cluster_process.py (narrowed to parity-rows' until it lands).
  root_close_in_flight assumes the first token cuts the root log; step 1 (D1, port in place) removed that cut, so no
  install ever runs and the case cannot hold one. Options: (a) recommended, the case restarts node1 after its first
  token (the stop's close checkpoints the root; ready as Xapiand:9fde79a09's hunk on park/one-delete/root-close-restart,
  probe below); (b) Node::listen checkpoints the root at the first token, a source change in membership_root.*
  (also out of the set) that keeps a behavior only this test reads. Until then A4's ^cluster_ suite fails this case
  at this branch (261216-152807-375cec); the lead waives it or lands (a) first.

- blocked on lead: test_pool.cc (lent to clean-close): `index_delete::drop_here`'s caller (:2054) keeps the name
  until it lands; deleting drop_here (A3) waits for it.
- blocked on lead: membership_root.* / membership_node.* (parity-rows): `RootRead::Outcome::closed` (membership_root.h:86)
  and `RootRecords::drop_index` / `Group::drop_index` (N1) go once it lands.
- `campaign brief` flags src/manager.cc outside the file set (the lead lent it: kept, as told).

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | docs/design/one-delete.md revision 2 at Xapiand:003d5e053; M1 jobs at Xapiand:4e6d1c0b9, each exit 0 RESULT: PASS: F1 261216-134103-c14ca2, F2 261216-134104-17b012, F3 261216-134105-a930ef; round 1 M1 261216-130257-ca48f1; design review CHANGES at 7db6cca1b, fixes awaiting confirmation |
| A2 | round 1 (step 1, D10) at Xapiand:b82a15c82: node suite 261216-142856-a967d5; F1 fails-without at mutant/one-delete/d10 (Xapiand:2641c9bea) 261216-142904-ddc42a; D8 fails-without at mutant/one-delete/d8 (Xapiand:83852a7f2) 261216-142911-34f58a. Round 2 (step 2b) at Xapiand:61e046c21: node suite 261216-152715-ff37e3, test_index_delete 261216-152719-b970fe, parity_parts 261216-152724-e4bcfe; X3 fails-without at mutant/one-delete/d2 (Xapiand:b7749c605) 261216-152731-65c267; D2 probe fails-without at the same mutant 261216-152738-22cecc; restart row fails-without at mutant/one-delete/reconcile (Xapiand:5dec149d6) 261216-152744-ffaf7a |
| A3 | round 2: node suite 261216-152715-ff37e3 (predrop on `.predrop`), test_index_delete 261216-152719-b970fe (one intent kind). The grep gate and drop_here's deletion wait (Blocked on) |
| A4 | round 1: cluster check 261216-142916-ddc312 (exit 0). Round 2: cluster check 261216-152751-72774a, ^cluster_ ctest 261216-152807-375cec |
| A5 | T1 (not built) |

Round 3 at Xapiand:d7c06c1a3: A2 node suite 261216-175128-0a724e, parity_parts 261216-175135-df6448, F1
fails-without at mutant/one-delete/d10-r3 261216-175131-830bd7; A3 test_index_delete 261216-175133-f173cf; A4 cluster
check 261216-175141-e3afd6, ^cluster_ blocked (root_close_in_flight, Blocked on); probe at
park/one-delete/root-close-restart 261216-175137-519d1c. A1 model reruns at Xapiand:3eebfe729, each exit 0: M1
261216-175222-d5dde8, F1 261216-175222-692a75, F2 261216-175222-03045e, F3 261216-175223-188bb2. Local (quiet light): the case passes in 15 s with the restart,
fails without it (4 attempts, "no install" each); F1 both fixtures name the placement's 503.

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

Session note: this contributor ran as a subagent, not a titled `xapiand · contributor one-delete` session.
