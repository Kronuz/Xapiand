# one-delete: journal

State: ready for review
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

Lead: the design review; Q4 (file set lacks src/cluster/server.*, membership_root.h, shard_map.cc,
membership_node.*, shard_map_view.h, tests/CMakeLists.txt, routed-write.md, shard-groups.md,
cluster-membership.md; `src/cluster/root*` matches no file). Owner via lead: Q2 (document DELETE
creates its index; user-visible).

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | docs/design/one-delete.md at Xapiand:95c6665f0; model M1 job 261216-130257-ca48f1 (exit 0, RESULT: PASS, at b1f2d23b2); design-lens review pending |
| A2 | T1 (not built) |
| A3 | T1 (not built) |
| A4 | T1 (not built) |
| A5 | T1 (not built) |

Model M1 (job 261216-130257-ca48f1, PASS): tombstone never loses (1262 states, 1 failure + 1 crash;
648 states, 2 crashes), every state completes; drop_here loses (X3: fail at the second shard, write
founds key 0 with the record's G1, the resume drops it); local loses only with a failure injected;
`unfenced` mutant loses; `by_path` mutant never loses on one node (D5).

## Result

Design only (T0). Q-answers by id: no msg-N listed by `campaign brief` at start.

## Rulings I made

- D1: step order reversed from the diagnosis (port in place before the delete moves): with the swap,
  a request's coroutine cannot hold the closed node across co_await safely.
- D2: `record` also reads the own root (not only read/replace/tombstones): pass_gates uses it; M1's
  `unfenced` mutant shows the loss otherwise. IndexShards::closed stays (step 3's).
- D5: A2's fails-without is the fence mutant, not "the leave drops by path" (M1: undetectable on one node).
- D7: `index.` intents refused like torn ones (no tag carries them); groups mandatory in the one format.

Session note: this contributor ran as a subagent, not a titled `xapiand · contributor one-delete` session.
