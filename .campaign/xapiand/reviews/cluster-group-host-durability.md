# cluster review (task group-host): durability

Commit: Xapiand:e107ed565 (`docs/design/shard-group-host.md`, quest/xapiand/cluster--group-host; the code it changes at Xapiand:20a61c914)
Verdict: CHANGES
Date: 2026-12-01

APPROVE: lands as is, at this commit's code, with no blocking finding. CHANGES: lands once each
blocking finding's fix and its test pass the suite at the fixed commit; with only nits, an APPROVE.
REJECT: the approach is wrong; the quest is re-planned.

The shape holds: one host, a replica's state on disk beside its files, and D7's order (the group
commits the drop before the root forgets the index) are right, and D7 holds for acknowledged
writes. What fails is the part that decides from the root: D8's reconcile and D5's founding
guard act on a read the code cannot tell from an outage, on a premise ("ids are never reused")
that a root salvage breaks, and on a lifecycle keyed by group while the marker is keyed by path.
Each fix is a rule, a lifecycle row and a test in the document, not a new approach.

## Evidence I relied on

- Job 261201-215522-de084a (the designer's model, done exit 0), read in full
  (`.scratch/xapiand/group-host/model.py` in the task worktree). It is a counting model: part B
  counts up members, not logs, commits, the intent's steps or the leave calls; part C's restart
  assumes a live marker with a row replays the drop. It shows the three orders against their
  reversals and nothing about the reads they depend on (N3).
- The design's pins: strata f833f5ef (`group.hh` open, `read_applied`, close;
  `docs/mechanisms/placement-repair.md`), consensus 82cd14e (`DRIVER.md` "Leave and rejoin",
  `host_transport.h` store and `GroupTable`, `docs/mechanisms/quiescence.md`, `host-transport.md`),
  journal ad42bb7 (`host_table.h`).
- Xapiand at 20a61c914: `src/cluster/shard_map.cc`, `membership_root.cc`, `groups.cc`, `node.cc`,
  `membership_node.cc`; `src/database/pool.cc`, `shard_group.h`; `src/engine/strata/shard.cc`;
  `src/manager.cc`; `src/main.cc`; `docs/mechanisms/index-delete.md`;
  `docs/design/cluster-membership.md` M9. Quest rulings B35, B38-B41.

## What I checked myself

Scripts in `.scratch/xapiand/review-cluster-group-host-durability/` (home checkout), to rerun on
the revised design:

1. `lifecycle_model.py`, job 261201-222243-715a1e (done exit 0): one replica's states and events under the
   design's rules as written (D5's guard, D7's leave calls, the D8 table, the lifecycle table),
   with the read the code has, and a fix variant where the fix is mechanical. Reproduces S1, S1b,
   S2-S7 below; the S1, S1b and S7 fix variants hold.
2. `mem_probe.cc`, job 261201-222247-20a5ac (done exit 0): bytes per stored group of the three per-group tables
   D6 keeps for every replica, open or closed (N1).

## Findings

| ID | Blocking | Kind | Finding | Evidence | Fix |
|---|---|---|---|---|---|
| R1 | yes | defect | D8's "gone" and the tombstone row's "no longer names" read the root through an API with one `nullopt` for no record, no root leader, a placement RPC past its 2 s deadline and a corrupt record (`shard_map.cc:206`, `:271-277`, `:285-305`; `membership_root.cc:521-546`). Both rows then run irreversible steps. A start during a root election finishes every live replica as a drop (at rf 1 the only copy). A tombstone removed on such a read lets D5 found the group again as the same member incarnation (its node id) with an empty log; with a member that was down through the drop, that pair is a quorum and commits over the committed `drop`. D5's founding has the same hole when it rests on a record read before the request suspended, then opens after its own tombstone went. | model S1, S1b (job 261201-222243-715a1e) | D8, the tombstone row and D5 act only on an affirmative answer: absent at a root leader's linearizable read (`read_applied`), as one batched scan of the records naming this node, never per marker; no answer decides nothing. D5 founds on that read, taken after its own tombstone check. Test: a start and an epoch move with the root leaderless keep every live replica and every tombstone; mutant: no answer read as absent. |
| R2 | yes | gap | D8 row 2's premise "ids are never reused, so the group is dead" fails after a root salvage: M9 (`cluster-membership.md:234-236`) loses the commits its survivor lacks and rebuilds index records from the groups' metadata, but D8 ("nothing on disk creates a record") deletes every replica whose record creation the salvage lost, at each node's next start, before any rebuild. An operator's salvage becomes deletion of acknowledged indexes on every replica. | model S2 | Owner's call on the mechanism. Options: (a) a live replica no record names stays closed and is reported, never deleted on absence alone, until a delete or `index salvage` settles it; (b) the root and the marker carry a salvage epoch, and D8 deletes only a replica whose marker was written after the last salvage; (c) M9's rebuild completes before any reconcile. Test: a root salvage that lost an index's creation; its replicas survive and its record comes back. |
| R3 | yes | gap | Orphans no event removes. (a) A removed member whose `leave` call failed (it was down) keeps a live replica for good: D8 row 1 keeps it "until D5's call", and repair plans only from the group's report and the record, which no longer name it (`placement-repair.md:44-62`); its directory, rows and stored entry stay, and every start opens it. (b) A member partitioned (up) through a drop, or a learner the record does not name yet (the record follows the group a pass later), misses both the `drop` entry and the leave call; live markers are reconciled only at start, so it stays live until its node restarts. D7 does not say whether the intent waits for every recorded member's leave. | model S3, S4 | Name what ends each: the leave retried until answered, kept at the root (a pending leave on the record) so a root leader change keeps it; live markers also checked on epoch moves against R1's read. Test: T3 with the removed node down through its removal, T4 with a member partitioned (not restarted) through the drop; both end with no row, directory or stored entry on that node. |
| R4 | yes | gap | Path reuse. The marker is one file per shard directory (D3), but D5's guard and the lifecycle are keyed by group. Deleting P (G1) and creating P again (G2) reaches a node that still holds G1's live marker (R3 b) or a tombstone whose steps stopped (a failed move or remove is left to the next start, `pool.cc:935-937`). D5 as written founds G2 (no marker or row *for G2*): its marker replaces G1's, G1's rows lose their marker for good, and G2's `create` meets G1's `strata/` with state, which strata fences (`group.hh:277`), so the node never serves G2. While G1 stays open there, the catalog is keyed by path (`pool.cc:1002`, `:1206`), so a request routed to G2 at that node pins G1's index: a `prefix` read returns the deleted index's documents; the design names no group check on a routed request. | model S5 | A lifecycle row: the path holds another group's marker or tombstone; finish that group's drop first (its id is dead once R1's read shows the record names another group at the path), then found or join; a routed request names its group and a replica whose marker names another answers 404. Test: delete and create the same path at rf 3 with one member partitioned through the delete, and with a crash at each drop step; the new index serves on every member and no old document reads back. |
| R5 | yes | gap | Two incarnations of one node. A `join` call for a group the node already holds (its marker names an older member incarnation, R3 a) has no lifecycle row. Consensus requires `leave` before a rejoin as a new member (`DRIVER.md` "Leave and rejoin"), and the host rows hold the old member's log and hard state: overwriting the marker rejoins as m' on them, refusing leaves R3's orphan. | model S6 | A row: join as m' while holding member m != m' leaves (rows and files) first, then joins, when the call attests m's removal committed; otherwise refuses. Test: T3 with a node removed while down and added again; its replica is fresh and the old rows are gone. |
| R6 | yes | defect | "A replica's marker before its host row" is not durable as specified. D3 syncs the marker's directory, but a new index's directory chain comes from `create_directories` with no parent sync (`pool.cc:549`, `engine/strata/shard.cc:460`), while the row is synced in `.xapiand/groups`. A power cut that keeps the row and drops the unsynced entries leaves a row with no marker: D5 opens nothing and "repair replaces it", which at rf 1 never happens (`placement-repair.md:35-36`), so an acknowledged index stays unservable. The missing parent syncs predate the design; the design's first ordering rests on them. | model S7 | D3: create and sync each missing ancestor of the shard directory up to the data root before the marker. Test: T1 under faultlab's faultfs dropping unsynced directory entries at each step. |
| N1 | no | gap | D6 per stored group, measured at 1,000,000 groups: 262 B, 250 MiB per million stored replicas whether open or closed. Groups' own tables are 224 B of it: `Loop::hosted` 128 B (a full 80-byte `GroupOpen` per group) and `serves_` 96 B (a `std::function` per group); the transport's `GroupTable<Stored>` is 38 B. The design's Limits row counts only the transport's entry. Start reads every marker and, per the lifecycle table, "start" wakes (recovers) closed groups, which at millions per host exceeds the catalog's open bound; the node-gone detector (D4) must not wake closed groups either. | job 261201-222247-20a5ac | Derive the open from the cluster and group id, keep `serves_` for open groups only; say start stores without opening; put a bytes-per-stored-group budget in Limits as step 3's gate. |
| N2 | no | gap | D2 leaves this branch's `.xapiand/groups` (the root at id 1) and `.xapiand/root/records` unhandled: the root at 2^64-1 finds no row under a records index with state and is fenced (`group.hh:277`), loudly but naming no remedy; a shard group placed at id 1 would recover the old root's rows. Unreleased state, so a refusal is enough. | `membership_root.cc:54`, `server.cc:157` | Exit 65 when the host holds group 1, with the dump-and-restore line. |
| N3 | no | gap | The designer's model checks counts, not the reads, the record's lag, path reuse or the leave calls; T1 and T4 must run the real steps. | job 261201-215522-de084a | T1 and T4 over the pool's steps with hooks, as `drop_step` does today. |
| N4 | no | nit | Tombstones re-checked "when the root epoch moves": the epoch is the root leader's applied index (`membership_root.h:64`), so each keepalive after any root write re-reads every tombstone's record. | `membership_node.cc:647-653` | One batched scan per move (R1's). |
| N5 | no | nit | D7 holds for acknowledged writes: strata answers `closed` to a quorum waiter whose entry the `drop` pre-empts (`group.hh:372-374`), and a member that applied the drop never votes again, so no quorum forms without one, R1's misread aside. | `group.hh:372-374` | none |

## Not run

- No build, no test of the product: nothing is built.
- Membership changes concurrent with a drop (joint configurations), install during a drop, and
  the coordinator's intent on a node that never returns (index-delete.md's remedy, delete again,
  still applies) were read, not modeled.
- D1's rebinding at the first token with every stored group re-stored in the new transport, and
  Q2's flush mode, were outside the durability questions asked.
- The fix variants for S2-S6 are design text, not modeled.
