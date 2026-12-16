# one-delete: journal

State: design fixes ready: F1=261216-134103-c14ca2 F2=261216-134104-17b012 F3=261216-134105-a930ef
Quest: .campaign/xapiand/quests/one-delete.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

- T0 design, round 1: docs/design/one-delete.md (D1-D9, two lifecycle tables, crash table, deleted
  mechanisms with sites, the tombstone-fence class and its sites, criterion -> test map, Q1-Q4, steps)
  and model M1 docs/design/one-delete/model.py, at Xapiand:95c6665f0. Read at 09dbe9027 (cluster
  landed at 04ccb164d). No code built, as assigned.

- T0 design, round 2: folded design review CHANGES at Xapiand:7db6cca1b (F1-F3 blocking, N1-N6)
  into the design (revision 2) and M1 at Xapiand:003d5e053. No code built.

## Next

1. Lead: confirm F1-F3 by their jobs (`campaign accept one-delete design --confirm ...`); rule Q1,
   Q3, Q4; take Q2 and Q5 to the owner.
2. After APPROVE: T1 builds steps 1-3 in the doc's order (port in place first, D1).

## Blocked on

Lead: confirm F1-F3 by job and re-review (lens `design`); Q1, Q3; Q4 (still lacks
membership_root.h/.cc, shard_map.h, rpc_methods.h for N1 and RootRead::closed; tests/CMakeLists.txt;
membership_node.* only if D8 needs it; schemas_lru.* NOT needed: F1's fix is in shard_map.cc).
Owner via lead: Q2 (document DELETE creates its index), Q5 (closed node's status-code changes, N5).

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | docs/design/one-delete.md revision 2 at Xapiand:003d5e053; M1 jobs at Xapiand:4e6d1c0b9, each exit 0 RESULT: PASS: F1 261216-134103-c14ca2, F2 261216-134104-17b012, F3 261216-134105-a930ef; round 1 M1 261216-130257-ca48f1; design review CHANGES at 7db6cca1b, fixes awaiting confirmation |
| A2 | T1 (not built) |
| A3 | T1 (not built) |
| A4 | T1 (not built) |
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

Session note: this contributor ran as a subagent, not a titled `xapiand · contributor one-delete` session.
