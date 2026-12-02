# The shard-group host: every consensus group on one journal host

> Status: DESIGN (2026-12-01), task `group-host` of quest `cluster` (lead ruling B40). Not reviewed;
> nothing is built. Lines cite Xapiand:f4574a3d8, strata:f833f5ef, consensus:82cd14e, journal:ad42bb7.

## Summary

A node runs two journal hosts. `ShardGroups` (`.xapiand/journal`) keeps each shard group as a lone
voter (its only voting member), with an id from the index's uuid and no snapshots
(`shard_group.cc:524-538`, `:635`). `cluster::Groups` (`.xapiand/groups`) keeps the root's group
(`groups.cc:105-139`). A shard on the first host cannot take a replica. A learner (a member that
does not vote yet) gets past a cut log only by a snapshot install, and the shard's group is not the
one the root's placement record names (`shard_map.cc:56-90`).

Recommendation: one host. The manager owns one `cluster::Groups`, which hosts the root and every
shard group. A shard group opens with its record's voters and snapshots on, and a cluster of one is
the same shape at rf (replication factor) 1. `ShardGroups` and `.xapiand/journal`
(`shard_group.h:165`) are deleted, with no bridge. A start that finds `.xapiand/journal` exits 65
and names dump and restore. Nothing converts it, and the re-found (D188) is not used.

Three orderings carry the durability:

- a replica's marker before its host row;
- a drop committed by the group before the root erases the record;
- a tombstone before a leaving replica's directory goes.

An exhaustive model checks all three and catches each reversed order (job 261201-215522-de084a,
`.scratch/xapiand/group-host/model.py`).

## Why not keep both hosts

The obvious design keeps rf 1 shards on `ShardGroups` and replicated ones on `Groups`. Then every rf
change from 1 moves a shard's host, id and identity: a re-found, waiting on consensus
`create_from_capture` and completion `flush_device`, beside two flush modes, two id spaces and two
open paths. On one host, an rf change is a membership change and nothing else.

## Decisions

**D1. The manager owns the one host.** `Groups` owns its loops (one by default, `node.h:92`), its
journal `Host` and its chores. It is built where `set_journal` runs today (`manager.cc:309`), and the
pool opens shard groups on it. The `Node` runs on its loops and binds its transport at start
(`node.cc:105`), unbinding at stop; it no longer builds the host (`node.cc:81`). The first token's
port opening replaces the `Node` (`server.cc:469`), so only the root reopens. *Not chosen:* a
`Node`-owned host. The port opening would close every shard group, and no shard could open before
the cluster starts.

**D2. The root's group id moves to 2^64 − 1.** Placement's counter starts at 1 and never reuses an
id (strata `records.hh:133`, `placement-root.md:58`). The root is group 1 (`membership_root.cc:54`),
so on one host the first index's shard would collide with it. strata's own tests keep the root apart
from the counter (`repair_world.hh:31`). No release wrote a root, so nothing migrates. *Not chosen:*
a counter that starts at 2, which couples strata to Xapiand's constant; offset shard ids, which make
two id spaces.

**D3. A marker per replica.** The marker is `<shard directory>/group`, 51 bytes:

- magic `XGRP`, version, state (`live` or `dropped`) and role (founder or joiner);
- cluster id, group id, shard incarnation and member incarnation;
- CRC32C.

It is written to a temporary file, synced, renamed, and its directory synced. It replaces
`group_id(uuid)` (`shard_group.cc:635`) and lets a node open its own groups without the root
(cluster-release D5). It sits beside `strata/`, so a tombstone outlives the files. *Not chosen:*
deriving the id (placement assigns it), asking the root at every open (no restart without it), the
host table (no application data).

**D4. One option set for every shard group.** `shard_group_options(GroupInstall)` replaces
`lone_voter_options`: the record's configuration; `snapshots = {1, 1 MiB, 2}` as the root's
(`membership_root.cc:378`, B39's class); the log bounds unchanged (16 MiB, 65,536 entries,
`shard_group.h:160-161`); consensus's default timing, with `snapshot_timeout` 3 s until msg-587 and
`quiesce` on; the node-gone detector wired to `Driver::leader_gone` (`host_transport.h:471`,
`driver.h:273`). A lone voter campaigns at `Start` (`DRIVER.md:220`), so the slower elections cost
a cluster of one nothing.

**D5. Founders come from the record; joins and leaves come by a call.** A founder's member
incarnation is its node id (`membership.h:68-74`). A learner's is the membership's
`next_incarnation` (`repair.hh:332`), which no record carries. `install_of` gives a joiner its node
id (`shard_map.cc:70`), which is right only by chance. So the repair binding first calls the joining
node, then proposes the change (placement-repair: "a new learner's node opens it as a joiner
first"). The call names the shard's path, its group, its shard incarnation and the member
incarnation. After a removal commits, the binding calls the removed node with `leave`: a leader
stops replicating to a removed member once the removal commits, so that member may never see it
(`DRIVER.md:284-289`).

A node founds a group only when the record names it a voter and it holds neither a marker nor a host
row for the group. Otherwise, a node the record names without a marker opens nothing: its replica
was lost by hand, and repair replaces it. *Not chosen:* member incarnations in strata's record, a
format change for what the binding already knows; leaving on the record's word, which can name a
membership that has not committed.

**D6. Idle groups close and stay stored.** A replica stays in the transport's stored set from its
founding or join until it leaves, whether it is open or closed (D11's idle close). A frame for a
stored, closed group reaches `Deliver` (`host-transport.md:158-163`). `Deliver` posts a wake to the
pool and drops the frame, and Raft resends it. The group reopens from its closed record without an
election when its leader is unchanged (`quiescence.md:142-160`). *Not chosen:* keeping replicated
groups open, which the catalog's open count cannot bound; forgetting on close, after which a closed
follower never wakes, because the transport refuses an unstored group's frames before `Deliver`.

**D7. A drop commits in the group before the root erases the record.** The delete's intent
(`index-delete.md`) runs a `drop` entry through each shard group, calls each recorded member with
D5's `leave`, then erases the record. A member leaves when it applies `drop` or gets the call: it
turns its marker into a tombstone, closes, moves `strata/` into the dropped directory, then deletes
its rows and files (`pool.cc:899-961`). The tombstone stays until the root's record no longer names
this replica. The built order is the reverse (`pool.cc:1006`). Suppose two of three members are
down during a drop. Under the built order, the record goes anyway, and those two can return and
commit a write that a stale route brings (model B). *Not chosen:* the record first, with a read of the root before any replica opens. That is
safe, but no shard would serve after a restart without the root.

**D8. Start reconciles instead of registering.** Where `register_indexes` runs (`manager.cc:960`),
each marker is checked against its record:

| The marker | The record | What start does |
|---|---|---|
| live | names its group and shard incarnation | keeps it; a removal comes by D5's call |
| live | is gone, or names another group or incarnation | finishes it as a drop (ids are never reused, so the group is dead) |
| tombstone | no longer names this replica | removes the tombstone |

A directory with no marker is never opened. Empty, it goes; holding files, it stays and is logged.
Nothing on disk creates a record, so an index deleted while its node was down stays deleted.

## Lifecycle

A replica at this node is *absent*, *marked* (a marker, no host row), *open*, *closed* (a closed
row, still stored) or *tombstoned*. Each state leaves by an event at this node.

| From | Event | This node, durable steps first | To |
|---|---|---|---|
| absent | open as founder: no marker, no row | marker; `create` with the record's voters; store | open |
| absent | join call (learner, member m) | marker; `create` as a joiner; store | open |
| marked | start or open, with an empty index | `create`: a founder with its record's voters, a joiner with none | open |
| open | install | strata stages and activates the image (`ip`, `rd`, `iq.`; group-install.md) | open |
| open | promote: a committed membership names m a voter | nothing local | open |
| open | close (idle, or stop) | closed row; stays stored | closed |
| closed | wake: a frame, a request or start | `recover` | open |
| open or closed | drop applied, or `leave` call | tombstone; close; move; rows; files | tombstoned |
| tombstoned | the root's record no longer names it, checked at start and when the root epoch moves (`shard_map.h:113`) | removes the marker and the empty directories | absent |
| any | node leave (M6 retire) | `erase_retired` | absent |

A member down through a drop finishes it at start (D8).

## Crash points

| Crash after | Recovery finds | Recovery does |
|---|---|---|
| marker | a marker, no row, an empty index | `create`: a founder that never voted, or a learner |
| `create` | a marker and a row | `recover`; its votes are kept |
| an install's stage | strata's markers | strata resumes or discards the stage |
| `drop` committed | a live marker, the entry in the log | replays and applies it |
| tombstone | a dropped marker | never opens; finishes the steps |
| move | the dropped directory | `finish_drops` deletes the rows, then the files (`pool.cc:968`) |
| record erased | the intent | `finish_index_deletes` ends it (`pool.cc:830`) |

## Migration

alpha.10's Xapian files (Xapiand:3fe13a2fb) already stop the start with exit 65 and the
dump-and-restore line (`main.cc:671-677`). No release wrote
`.xapiand/journal` (`cluster-release.md:420-426`). A start that finds it exits 65 before any group
opens, with the same remedy: dump with the build that wrote it, then restore into an empty data
directory.

The re-found is not reused: it would open a second host on `.xapiand/journal` and wait on its two
asks, for data no release wrote. It keeps its own case, a solo node joining another cluster (A9),
whose groups now have one source shape: the "cluster" row of the re-found's D1 table (`'G'` + id +
incarnation, `shard_map.cc:74`).

## Interfaces

| Caller | Calls | Replaces |
|---|---|---|
| manager | `Groups(".xapiand/groups", loops, chores)`, `pool.set_groups`, `ServerOptions::groups` | `set_journal` (`pool.cc:815`) |
| `Node` | `groups.bind(transport)`, `groups.unbind()`, the host's loops | `make_unique<Groups>` (`node.cc:81`) |
| pool | `found(path, GroupInstall)`, `join(path, GroupInstall)`, `leave(group)`, `wake(group)`, `reconcile()`, `drop` | `ShardGroups`, `register_indexes` |
| write path | `ShardGroup::propose_entry` (`shard_group.h:295`), unchanged; a tombstone answers 404 | nothing |
| cluster | `GroupInstall::member`; `IndexRecords::record_index` returns the shard; `join` and `leave` methods | the joiner's `local` in `install_of` |

## Limits

| Limit | Value | Mechanism |
|---|---|---|
| Group ids | 64-bit, never reused | placement's counter; the root at 2^64 − 1 |
| Log per group | 16 MiB, 65,536 entries | a checkpoint at half (`shard_group.h:270`); a follower behind the base installs |
| Install flight | 3 s | validation fits one flight, or the stage resumes on the next (`DRIVER.md:344`) |
| Install image | 1 MiB, 2 chunks in flight | `SnapshotLimits`: a shard's checkpoint capture must fit (`DRIVER.md:365-366`); its files are fetched apart (group-install.md:60); step 3 measures the largest |
| Chores | 2 for shard groups, 1 for the root | a shard's checkpoint never delays a root apply |
| Stored groups | every replica on the node | one transport entry each, open or closed; measured at step 3 |

These failures are silent:

1. A host directory restored from an older copy, for a group with no checkpoint since. strata's open
   refusals cannot see it, and a voter can vote twice in one term.
2. A replica's directory and host rows removed by hand while the node keeps its identity. The node
   founds the replica again, with no record of its votes.
3. On macOS with D177's plain flush, a power loss can lose a vote or an acknowledged entry of a
   replicated group (Q2).

## Tests

| Test | Proves | Mutant it kills |
|---|---|---|
| T1: a crash at every durable step (found, join, close, drop, leave), with step hooks like `drop_step` (`pool.h:609`) | each crash row above | row before marker; no tombstone |
| T2: an install after a log cut: rf 1 with the log shrunk (`shard_group.h:206`), then a learner added | the learner's documents equal the leader's | snapshots unset |
| T3: rf 1 → 3 → 1 under writes | joins and promotions; removed nodes keep no row or directory; every acknowledged write reads back | the joiner's `local` as its node id; removal without `leave` |
| T4: a dropped group never reopens: rf 1 with a crash at each step; rf 3 with members down | 404; the group is never created again; no write commits after the acknowledgment | record first; registration kept |
| T5: the root and the first shard on one host | both open | the root id at 1 |
| T6: a first token while a shard group is open | its row never closes; a write in flight completes | a `Node`-owned host |
| T7: a data directory with `.xapiand/journal` | exit 65 | the check removed |
| T8: rf 3 with both followers closed | the next write commits | forget on close |

## Open questions

- **Q1 (owner, B35 (c)).** Is TLS required? Default: yes. Without TLS there is no root, so there are
  no group ids. If TLS stays optional, the TLS-off build hosts a closed root on `Groups` with no
  transport.
- **Q2 (owner, D177).** The one host has one flush mode. Default: D177's plain, with
  `--full-flush-ordering` for full. The root's `full` (`groups.cc:116`) goes.
- **Q3 (lead).** D7 reverses the built delete order (B35 (a)). Default: yes.
- **Q4 (lead).** D8 replaces B35 (d)'s registration. Default: yes.
- **Q5 (lead).** `src/database/shard.*` and `command.*` join the file set, for the open path and the
  `drop` entry.
- **Q6 (lead).** Step 3's speed gate, since the completion changes from inline to native: RESTORE
  wall time and single-write p50 and p99, before and after.

## First steps

1. D2, with T5.
2. D1: `Groups` moves to the manager, with bind and unbind; T6.
3. D3 and D4, and founders at rf 1. Delete `ShardGroups`, add the refusal, and run T1 (found,
   close), T7 and the measurement.
4. D7 and D8, with T4.
5. D5 and D6, with B38's placement step; T2, T3 and T8.

From review: D7's order, D5's founding guard, and whether D6's stored closed groups fit the
many-indexes budget.
