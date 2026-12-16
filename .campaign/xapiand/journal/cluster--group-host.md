# cluster--group-host: journal

State: ready for review
Quest: .campaign/xapiand/quests/cluster.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

Nothing: revision 2 of `docs/design/shard-group-host.md` answers the durability review
(reviews/cluster-group-host-durability.md, CHANGES) under B43.

## Next

1. A second review of revision 2 (durability lens; design if the lead wants it); then build by the
   doc's First steps.

## Blocked on

- Owner: Q1, R2's mechanism; default (a) with (c) as B43 rules, (b) a salvage epoch on override.
- Lead: Q2, strata's `drop` answering with the membership in force at its index (step 4 needs it).

## Evidence

| Criterion | Evidence |
|---|---|
| [artifact] B40 design, revision 2 | `docs/design/shard-group-host.md` |
| model (probe, no criterion) | 261201-230539-6ec905, queued at hand-off (the local `quiet light` run printed the line this job must print): orderings A-C hold and their reversals are caught; the review's S1, S1b, S2-S7 fail under the old rules and hold under the revised ones; eight mutants of the revised rules each fail their scenario |

Examined: 261201-215522-de084a (revision 1's model, done exit 0); 261201-230121-17e73d cancelled
(superseded before it ran). The model is `.scratch/xapiand/group-host/model.py` in this worktree:
not committed, since the branch tracks no `.scratch/`.

## Review answers (B43)

| Finding | Answer | Model |
|---|---|---|
| R1 | D8: one scan, answered at a root index or unknown; unknown changes nothing; D5 founds only on a call, after its disk check, on an answered read; T9 | S1, S1b |
| R2 | D8: a live replica no record names is `unclaimed` (closed, reported) until M9's rebuild, a drop or a removal; T10; owner Q1 | S2 |
| R3 | D7: pending leaves from the drop's membership (learners included); D8: epoch moves read them; a removed member asks the group's leader; T3, T4 | S3, S4 |
| R4 | D3: never adopts another group's marker; lifecycle row finishes G1 on evidence or refuses; routed requests name their group (404); T11 | S5 |
| R5 | D5: join as m' leaves m first when the call attests m's removal, else refuses; T3 | S6 |
| R6 | D3: each missing ancestor created and its parent synced before the marker; crash row; T1 under faultfs | S7 |
| N1-N4 | D6 and Limits (64 B per stored closed group, T12); Migration (group 1 exits 65, T5); real steps in T1/T4; epoch scans read pending leaves only | |

## Rulings I made

- The root moves to group id 2^64 - 1 rather than strata's counter starting at 2 (D2).
- The marker is 51 bytes beside `strata/`, not inside it, so a tombstone outlives the files (D3).
- Log bounds stay 16 MiB / 65,536 entries, not cluster-release D12's 64 MiB: a separate measured
  change (D4).
- Chores: 2 for shard groups plus 1 for the root (Limits).
- Removal comes by positive evidence only, the binding's `leave` call or the group leader's committed
  membership, never from the record, which lags the group (consensus DRIVER.md:284-289) (D5, D8).
- Tombstones go only when an answered scan shows neither a record nor a pending leave naming the
  replica, not on the ack alone: the model (S1b, lag variant) shows a tombstone removed between the
  group's drop and the root's commit lets a delayed found refound it.
- Founding needs a call; a record naming a node with no marker founds nothing (stronger than the
  review's fix, which kept founding at open behind a fresh read).
- Revision 2 is 1.7k words of prose and 1.4k in tables (lifecycle, tests, review answers).
