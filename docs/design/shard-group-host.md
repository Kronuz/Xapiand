# The shard-group host: every consensus group on one journal host

> Status: DESIGN, revision 2 (2026-12-01), task `group-host` of quest `cluster` (B40), after the
> durability review (CHANGES) and rulings B41 and B43. Nothing is built. Lines cite
> Xapiand:f4574a3d8, strata:f833f5ef, consensus:82cd14e, journal:ad42bb7.

## Summary

A node runs two journal hosts: `ShardGroups` (`.xapiand/journal`) keeps each shard group as a lone
voter with an id from the index's uuid and no snapshots (`shard_group.cc:524-538`, `:635`), and
`cluster::Groups` (`.xapiand/groups`) keeps the root's group (`groups.cc:105-139`). A shard on the
first host cannot take a replica: a learner gets past a cut log only by a snapshot install, and the
shard's group is not the one the root's placement record names (`shard_map.cc:56-90`).

Recommendation: one host. The manager owns one `cluster::Groups`, which hosts the root and every
shard group, opened with its record's voters and snapshots on; a cluster of one is the same shape at
rf 1. `ShardGroups` and `.xapiand/journal` (`shard_group.h:165`) are deleted with no bridge.

One rule and three orderings carry the durability:

- Deleting a replica needs positive evidence (B43): its group's committed `drop`, a pending leave
  the root recorded with that drop, or the group's committed membership without this member. A
  root read that finds nothing, times out or finds no leader deletes nothing.
- A replica's marker, with its directory chain synced, before its host row.
- A drop committed by the group before the root erases the record.
- A tombstone before a leaving replica's directory goes, kept until the root names it nowhere.

An exhaustive model checks the orderings against their reversals, and the review's scenarios S1-S7
under the old rules and the revised ones, with a mutant of each revised rule (job
261201-230539-6ec905, `docs/design/shard-group-host/model.py`).

## Why not keep both hosts

Keeping rf 1 shards on `ShardGroups` makes every rf change from 1 move a shard's host, id and
identity (a re-found), beside two flush modes, two id spaces and two open paths. On one host, an rf
change is a membership change and nothing else.

## Decisions

**D1. The manager owns the one host.** `Groups` owns its loops (one by default, `node.h:92`), its
journal `Host` and its chores. It is built where `set_journal` runs today (`manager.cc:309`), and the
pool opens shard groups on it. The `Node` binds its transport at start (`node.cc:105`) and unbinds
at stop; it no longer builds the host (`node.cc:81`). The first token's port opening replaces the
`Node` (`server.cc:469`), so only the root reopens. *Not chosen:* a `Node`-owned host, whose port
opening would close every shard group.

**D2. The root's group id moves to 2^64 − 1.** Placement's counter starts at 1 and never reuses an
id (strata `records.hh:133`), and the root is group 1 (`membership_root.cc:54`), so the first
index's shard would collide with it. *Not chosen:* a counter starting at 2, which couples strata to
Xapiand's constant; offset shard ids, which make two id spaces.

**D3. A marker per replica.** `<shard directory>/group`, 51 bytes: magic `XGRP`, version, state
(`live` or `dropped`), role (founder or joiner), cluster id, group id, shard incarnation, member
incarnation, CRC32C. Each missing ancestor of the shard directory is created and its parent synced,
up to the data root (today `create_directories` syncs none: `pool.cc:549`,
`engine/strata/shard.cc:460`). Then the marker is written to a temporary file, synced, renamed, and
its directory synced, before the host row. A found or join never adopts a marker that names another
group or member incarnation. The marker replaces `group_id(uuid)` (`shard_group.cc:635`) and lets a
node open its own groups without the root (cluster-release D5). It sits beside `strata/`, so a
tombstone outlives the files. *Not chosen:* the host table, which holds no application data.

**D4. One option set for every shard group.** `shard_group_options(GroupInstall)` replaces
`lone_voter_options`: the record's configuration; `snapshots = {1, 1 MiB, 2}` as the root's
(`membership_root.cc:378`); the log bounds unchanged (`shard_group.h:160-161`); consensus's default
timing, `snapshot_timeout` 3 s until msg-587, `quiesce` on; the node-gone detector wired to
`Driver::leader_gone` (`driver.h:273`) for open groups only. A lone voter campaigns at `Start`
(`DRIVER.md:220`), so slower elections cost a cluster of one nothing.

**D5. Every replica begins with a call.** Nothing read at an open founds or joins a group.

- *Found.* The create's coordinator calls each founder with the path, group, shard incarnation and
  the record's root index. The founder checks its disk first: no marker at the path and no row for
  the group. Then it reads the root, and founds only on an answer whose record names the group and
  this node a voter. A founder's member incarnation is its node id (`membership.h:68-74`).
- *Join.* The repair binding calls the joining node before it proposes the change, naming the
  member incarnation from the membership's `next_incarnation` (`repair.hh:332`), never
  `install_of`'s node id (`shard_map.cc:70`). A node holding the group as an older member m leaves
  as m first when the call attests that m's removal committed, and refuses otherwise (consensus
  "Leave and rejoin", `DRIVER.md:276-289`).
- *Leave.* After a removal commits, the binding calls the removed node with `leave` and the
  committed membership's index. The call is a shortcut: a removed member that misses it learns its
  removal from D8's scan.

*Not chosen:* member incarnations in strata's record, a format change for what the binding knows;
founding when the record names a node with no marker, which refounds a replica that left (S1b).
The calls' tables, both sides, and their crash points: [join-leave.md](shard-group-host/join-leave.md).

**D6. Idle groups close and stay stored.** A replica stays in the transport's stored set from its
founding or join until it leaves. A frame for a stored, closed group reaches `Deliver`
(`host-transport.md:158-163`), which posts a wake to the pool and drops the frame; Raft resends it,
and the group reopens from its closed record without an election (`quiescence.md:142-160`). Start
stores every marked replica and opens none. The open options are derived from the cluster and group
id at wake, so `Groups` keeps its per-group `GroupOpen` and `serves_` entry for open groups only.
*Not chosen:* keeping replicated groups open, past the catalog's open bound; forgetting on close,
after which a closed follower never wakes.
Start reads its replicas from the replica list, and a wake its path
([start-store.md](shard-group-host/start-store.md)).

**D7. A drop commits in the group before the root erases the record.** The delete's intent
(`index-delete.md`) runs a `drop` entry through each shard group. Its answer carries the membership
in force at the drop's index, learners included (Q2). One root commit then erases the record and
writes a pending leave `(node, group, dropped)` for every member of it. The intent calls each member
with `leave` and ends without waiting for the answers. A member leaves when it applies `drop`, gets
the call or reads its pending leave: tombstone, close, move `strata/` into the dropped directory,
rows, files (`pool.cc:899-961`), then the ack, a root write that erases its pending leave. The built
order is the reverse (`pool.cc:1006`): with two of three members down, the record goes and those two
can commit a write a stale route brings (model B).

**D8. Start and root moves reconcile from one scan.** The scan is one linearizable read at the
root leader (strata `read_applied`, `group.hh:338`). It answers at a named root index, or is unknown
(no leader, past the deadline, a corrupt record); today's `ShardMap::record` folds both into one
`nullopt` (`shard_map.cc:206`, `:271-277`). At start it reads every record naming this node or one
of its markers' paths, and its pending leaves. At a root epoch move (`membership_node.cc:647`) it
reads the pending leaves only, one scan in flight, coalesced to the latest epoch.

| The marker | The scan | What it does |
|---|---|---|
| any | unknown | nothing |
| live (G, m) | a pending leave: G dropped | leaves, acks |
| live (G, m) | a record names G and this node | keeps it |
| live (G, m) | a record names G but not this node, or a pending leave: m removed | asks the group's leader; a committed membership without m: leaves, acks; else keeps |
| live (G, m) | no record names G (start only) | closes it and reports it `unclaimed` (R2) |
| tombstone | an answer | finishes its steps and acks; removes it once neither a record nor a pending leave names it |

A directory with no marker is never opened: empty, it goes; holding files, it is logged. Nothing
on disk creates a record: a salvage's lost creation stays `unclaimed` until M9's rebuild
(`cluster-membership.md:234-236`), a delete or a removal settles it.

## Lifecycle

A replica at this node is *absent*, *marked* (a marker, no host row), *open*, *closed* (a closed
row, still stored), *unclaimed* (closed, reported) or *tombstoned*.

| From | Event | This node, durable steps first | To |
|---|---|---|---|
| absent | found call, D5's checks pass | directory chain; marker; `create` with the record's voters; store | open |
| absent | join call (G, m) | directory chain; marker; `create` as a joiner; store | open |
| marked | the call again, or start, with an empty index | `create` | open |
| holds another group G1 at the path | found or join of G2 | finishes G1 on positive evidence (tombstone, steps, ack), else refuses; the caller retries | as absent |
| open, closed (G, m) | join as m' ≠ m, attesting m's removal | leaves as m, acks, then joins as m' | open |
| open, closed (G, m) | join as m', unattested | refuses | unchanged |
| open | install | strata stages and activates the image (group-install.md) | open |
| open | close (idle, or stop) | closed row; stays stored | closed |
| closed | a frame or a request | `recover` | open |
| closed | start | stores; opens nothing | closed |
| closed | start scan: no record names G | reports | unclaimed |
| unclaimed | a scan: a record names G and this node | nothing | closed |
| open, closed, unclaimed | positive evidence (D7, D8) | tombstone; close; move; rows; files; ack | tombstoned |
| tombstoned | a scan: no record or pending leave names it | removes the marker and the empty directories | absent |
| any | node retire (M6) | `erase_retired`; the root drops its pending leaves | absent |

A request routed to a shard names its group: a replica whose marker names another group, or is not
live, answers 404, so a reused path never serves a deleted index's documents (`pool.cc:1002` keys
the catalog by path).

## Crash points

| Crash after | Recovery finds | Recovery does |
|---|---|---|
| an ancestor's mkdir | an empty directory, no marker | removes it |
| marker | a marker, no row, an empty index | `create` on the next call or start |
| `create` | a marker and a row | `recover`; its votes are kept |
| an install's stage | strata's markers | strata resumes or discards the stage |
| `drop` committed | a live marker, the entry in the log | replays and applies it |
| tombstone | a dropped marker | never opens; finishes the steps |
| move | the dropped directory | `finish_drops` deletes the rows, then the files (`pool.cc:968`) |
| the ack | a tombstone, no pending leave | the next answered scan removes it |
| record erased | the intent | `finish_index_deletes` ends it (`pool.cc:830`) |

## Migration

alpha.10's Xapian files already stop the start with exit 65 and the dump-and-restore line
(`main.cc:671-677`). No release wrote `.xapiand/journal` (`cluster-release.md:420-426`), nor the
root at group 1 in `.xapiand/groups` (`membership_root.cc:54`). A start that finds either exits 65
before any group opens, with the same remedy. The re-found (D188) keeps its own case, a solo node
joining another cluster (A9).

## Interfaces

| Caller | Calls | Replaces |
|---|---|---|
| manager | `Groups(".xapiand/groups", loops, chores)`, `pool.set_groups` | `set_journal` (`pool.cc:815`) |
| `Node` | `groups.bind(transport)`, `groups.unbind()` | `make_unique<Groups>` (`node.cc:81`) |
| pool | `found`, `join`, `leave(group)`, `wake(group)`, `reconcile(scan)` | `ShardGroups`, `register_indexes` |
| root | `scan(node, full)` → `{index, records, pending leaves}` or unknown; `ack_leave(node, group)`; pending leaves keyed `(node, group)` | `ShardMap::record`'s `nullopt` |
| shard RPC | `found`, `join`, `leave`, `members(group)` (the leader's committed membership); a routed request carries its group | the joiner's `local` in `install_of` |
| strata | `drop` answers with the membership in force at its index (Q2) | nothing |

## Limits

| Limit | Value | Mechanism |
|---|---|---|
| Group ids | 64-bit, never reused | placement's counter; the root at 2^64 − 1 |
| Log per group | 16 MiB, 65,536 entries | a checkpoint at half (`shard_group.h:270`); a follower behind the base installs |
| Install image | 1 MiB, 2 chunks in flight, 3 s flight | `SnapshotLimits` (`DRIVER.md:344`, `:365-366`); step 3 measures the largest checkpoint |
| Chores | 2 for shard groups, 1 for the root | a shard's checkpoint never delays a root apply |
| Stored closed group | 64 B, step 3's gate | the transport's entry, 38 B measured; 262 B today (review N1) |
| Pending leaves | one root row per (node, group) | erased by the ack, or when the node retires |

These failures are silent:

1. A host directory restored from an older copy, for a group with no checkpoint since: a voter can
   vote twice in one term.
2. On macOS with D177's plain flush, a power loss can lose a vote or an acknowledged entry of a
   replicated group.

## Tests

Each runs the pool's real steps with step hooks like `drop_step` (`pool.h:609`), not counts (N3).

| Test | Proves | Mutant it kills |
|---|---|---|
| T1: a crash at every durable step (found, join, close, drop, leave, ack), under faultlab's faultfs dropping unsynced directory entries | each crash row | row before marker; no ancestor sync; no tombstone |
| T2: rf 1 with the log shrunk (`shard_group.h:206`), then a learner added | the learner's documents equal the leader's | snapshots unset |
| T3: rf 1 → 3 → 1 under writes; a node removed while down, then added again | every acknowledged write reads back; the removed node keeps nothing; the re-added one is fresh | the joiner's `local` as its node id; a join over the old member's rows |
| T4: a drop at rf 1 with a crash at each step; at rf 3 with members down, one partitioned and not restarted, one a learner the record never named | 404; the group never reopens; each member ends with no row, directory or stored entry | record first; pending leaves from the record |
| T5: the root and the first shard on one host; a host holding group 1 | both open; exit 65 | the root id at 1 |
| T6: a first token while a shard group is open | its row never closes; a write in flight completes | a `Node`-owned host |
| T7: a data directory with `.xapiand/journal` | exit 65 | the check removed |
| T8: rf 3 with both followers closed | the next write commits | forget on close |
| T9: start and epoch moves with the root leaderless or past its deadline; a tombstone before the root's drop commit | every live replica serves; every tombstone stays | unknown read as absent; a tombstone removed while its record names it |
| T10: a root salvage that lost an index's creation, then M9's rebuild | the replicas stay unclaimed, then serve | absent deletes |
| T11: delete and create one path at rf 3, a member partitioned through the delete; a crash at each drop step | the new index serves on every member; no old document reads back | a found that replaces another group's marker; no group check on a routed request |
| T12: 1,000,000 closed stored groups | at most 64 B each; start opens none | start recovers |

## Review answers

| Finding | Answered in |
|---|---|
| R1 a read that cannot tell absent from unknown | the Summary's rule; D8 (the scan, its unknown row); D5 (a found reads after its own check); T9 |
| R2 a salvage that lost a creation | D8 (`unclaimed`), the lifecycle; T10; Q1 |
| R3 orphans after a missed leave or drop | D7 (pending leaves from the drop's membership); D8 (pending leaves, the group's membership); T3, T4 |
| R4 path reuse | D3 (never adopts), the lifecycle's other-group row, routed requests; T11 |
| R5 two incarnations of one node | D5's join; the lifecycle's join rows; T3 |
| R6 the marker's directory chain | D3; the first crash row; T1 |
| N1 bytes per stored group | D6; Limits; T12 |
| N2 the root at group 1 on this branch | Migration; T5 |
| N3 the model and the real steps | the model's S1-S7 and mutants; the Tests preamble |
| N4 re-reads per epoch move | D8: pending leaves only, one scan coalesced |

## Open questions

B41 settled the first round: TLS is required (D189), D177's plain flush with
`--full-flush-ordering`, D7's order, D8's reconcile, the file set, and step 3's speed gate (RESTORE
wall time, single-write p50 and p99, A/A under a strict hold).

- **Q1 (owner, B43).** An unclaimed replica stays until a drop, a membership change or M9's rebuild
  settles it (R2 (a) with (c)). Option (b): a salvage epoch on the root and the marker lets start
  delete a replica written after the last salvage. Default: (a) with (c).
- **Q2 (lead).** strata's `drop` answers with the membership in force at its index, a strata
  addition step 4 needs. Default: built on strata's branch, pinned by the cluster quest.

## First steps

1. D2 and the group-1 refusal, with T5.
2. D1: `Groups` moves to the manager, with bind and unbind; T6.
3. D3, D4 and D6, founders at rf 1. Delete `ShardGroups`, add the refusal; T1 (found, close), T7,
   T12 and the speed gate.
4. D7 and D8 with the root's scan, pending leaves and Q2; T4, T9, T10, T11.
5. D5's join and leave, with B38's placement step; T2, T3 and T8.
