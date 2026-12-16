# one-delete: journal

State: waiting on jobs 261216-142856-a967d5 261216-142904-ddc42a 261216-142911-34f58a 261216-142916-ddc312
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

## Next

1. Round 1 jobs (step 1 + D10 at Xapiand:b82a15c82): node suite 261216-142856-a967d5, F1 fails-without at
   mutant/one-delete/d10 261216-142904-ddc42a, D8 fails-without at mutant/one-delete/d8 261216-142911-34f58a (plain
   build; if it passes, the D8 fails-without is CI's TSan/ASan), cluster check 261216-142916-ddc312. Branch pushed.
2. Step 2b is written, UNCOMMITTED in the worktree (so round 1's jobs keep their head) and saved at
   `wip/one-delete/step2b` (Xapiand:d0eddea90): D2 own-root reads, D3 one-branch run, D9 b (memberless record: 500),
   D6 drop_here inline (name kept: test_pool.cc), D7 one intent kind (groups mandatory; other kinds refused with a
   warning, no `"index."` literal), DatabasePool::drop/drop_record deleted, A2 tests: X3 (node suite), D2 probe
   (parity_parts kept intent, with restart), F1 on both fixtures. Compiles. Local run (3 load rounds): pass X3, F1
   closed+open, resumed intent, killed-at-each-step; FAIL, to fix next:
   - node: test_the_leaves_end_at_the_server_stop, test_a_failure_before_the_drop_leaves_no_intent (closed node now
     tombstones: expect 204 and the leave logged), the load test (closed deletes now answer the tombstone's 503: check
     its Retry-After, or widen `answered_in_place`).
   - test_index_delete: test_an_intent_needs_its_groups (torn warning count: wrap in `eventually`);
     test_a_power_cut_at_each_marker_step_keeps_the_marker_first (`group != 42`, x15): check at master first.
   - parity_parts: not run yet (kept intent rework; the 504 test needs rework to the inline leave: 204 after the hold).
3. Then: header comments of the reworked tests, index-delete.md rewrite (Q5 codes, node-local guarantees, Q1),
   the A3 grep gate test (tests/test_index_delete_gate.cc greps src/), M2, the D8 and D2-probe mutants.

## Blocked on

- Lead, for step 2b: `tests/test_pool.cc` calls `index_delete::drop_here` (:2054); deleting drop_here (A3) needs it
  in the set. `RootRead::Outcome::closed` (membership_root.h:86) and `RootRecords::drop_index` / `Group::drop_index`
  (membership_root.*, N1) need the membership files (parity-rows). Everything else of step 2b goes first.
- Lead: harness/async_allowlist.tsv rows 108-113 (server.cc's swap and Placements) are stale now ("shrunk", 0 hits;
  async_check passes). Drop them when the allowlist is free.

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | docs/design/one-delete.md revision 2 at Xapiand:003d5e053; M1 jobs at Xapiand:4e6d1c0b9, each exit 0 RESULT: PASS: F1 261216-134103-c14ca2, F2 261216-134104-17b012, F3 261216-134105-a930ef; round 1 M1 261216-130257-ca48f1; design review CHANGES at 7db6cca1b, fixes awaiting confirmation |
| A2 | round 1 (step 1, D10) at Xapiand:b82a15c82: node suite 261216-142856-a967d5; F1 fails-without at mutant/one-delete/d10 (Xapiand:2641c9bea) 261216-142904-ddc42a; D8 fails-without at mutant/one-delete/d8 (Xapiand:83852a7f2) 261216-142911-34f58a. Local: all 19 node cases pass (10 load rounds, 101 s) |
| A3 | step 2b in progress (uncommitted, wip/one-delete/step2b) |
| A4 | round 1: cluster check 261216-142916-ddc312 (step 2b still to come) |
| A5 | T1 (not built) |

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
- T1 D8 test: the cluster port is checked by `Server::port()` and a second token create (200, the open node mints),
  not a connect: the port binds the node's address, not 127.0.0.1.

Session note: this contributor ran as a subagent, not a titled `xapiand · contributor one-delete` session.
