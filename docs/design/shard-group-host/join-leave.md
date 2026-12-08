# D5's found, join and leave: the calls, their tables and crash points

> Status: ACCEPTED (D192, 2026-12-07). BUILT, the replica's side in the pool (round 48):
> `DatabasePool::join_replica`, `leave_replica`, `check_member` and `member_gone` (positive evidence (1)), with
> J-T1 and J-T3 in tests/test_index_delete.cc; the founder's side (round 50): `DatabasePool::found_replica`, its
> `record` check on `IndexRecords::read_index` (R1's three outcomes), tested by
> `test_a_found_writes_nothing_until_the_record_names_it`; the calls' codecs (`rpc_methods`), and `found`,
> `replica_join` and `leave` served on every node (`src/cluster/replica_calls.*`, bound to the pool in manager.cc,
> tested by cluster_rpc_methods_replicas); the founder's `create` with the record's voters (round 51): the marker holds
> the founding voters, every open passes them (consensus's RFTHARD2 checks them at each reopen of a closed created
> group), and a found stores its group closed so a voter's first frame opens it. Not built: `members` (needs the
> committed membership at the leader, which consensus's Driver does not expose: `GroupState` carries the latest
> membership), the coordinator's and the binding's tables, J-T2, T2, T3, T8; the leave row's ack waits for strata-leave-rows' pin
> (its seam is `drop_files`). How it works: docs/mechanisms/journal-durability.md, "The replica list". Before the
> build: It expands D5 of
> [shard-group-host.md](../shard-group-host.md) into lifecycle tables on both sides of each call,
> with the replica list's steps ([start-store.md](start-store.md), L3). Lines cite
> Xapiand:7a963cd2b, strata:a16bd14, consensus:6f7d92d. The leave rows (`V`) and `drop`'s
> membership are strata-leave-rows'; rows that need them say so.

## What exists

1. **Repair plans; nothing binds it for shard groups.** strata's `plan(recorded, rf, report,
   nodes)` (`placement/repair.hh:445`) gives one step per group: record, add a learner (`joining`,
   with incarnation `next_incarnation`, `repair.hh:330-336`), promote, remove, or transfer.
   Xapiand binds it for the root only (`membership_root.cc:737-783`): the root leader runs
   `change_membership` on its own group.
2. **A found is the pool's own open.** `DatabasePool::found` (`pool.cc:950-995`) records the index
   (`record_index`, rf 1), takes the group and member from the record, and writes the marker; no
   call crosses nodes. `install_of` names the joiner's member as its node id (`shard_map.cc:70`),
   which D5 replaces.
3. **consensus's leave** (`DRIVER.md:277-293`): `leave(id)` closes the group and deletes its log,
   checkpoint and image; the host calls it once the committed membership no longer names this
   replica's incarnation; the Driver does not check.

## The calls (shard RPC, `rpc_methods`)

| Method | Arguments | Answers |
|---|---|---|
| `found` | path, group, shard incarnation, root index of the record | `ok`, or refused: `path` (another group's live marker), `held` (a row for the group with no marker), `record` (the root's record does not name this node a voter at or past the index), `unknown` (no root answer) |
| `join` | path, group, shard incarnation, member incarnation m, the committed membership the caller read (index, members, `next_incarnation`) | `ok`, or refused: `path`, `member` (this node holds G as m0, and the membership does not attest m0's removal) |
| `leave` | group, member incarnation m, the committed membership's index | `done` (left, or nothing to leave) |
| `members` | group | the group's committed membership at its leader (index, members, `next_incarnation`), or `not_leader` with a hint |

Each call is idempotent: a retry after a lost answer finds its own entry and marker and answers
as the first did.

## Positive evidence for a member (B43, applied to D5)

A replica (G, m) at node n is gone from G only on one of:

1. A committed membership of G with `next_incarnation > m` that has no member (m, n). Incarnations
   only grow (`repair.hh:333`), so m was either removed, or proposed and never committed and then
   given to another member; either way no future membership names (m, n).
2. A `leave(G, m)` call, sent after the removal committed.
3. A leave row `V`(n, G) of kind `removed` naming m (strata-leave-rows).

A committed membership with `next_incarnation <= m` says nothing: the join that gave m has not
committed yet. The replica keeps (the pending-join row below).

## Found: the founder's table

| From | Event | The founder, durable steps first | To |
|---|---|---|---|
| absent | `found` call; no marker at the path, no row for G | reads the root (`record`, three outcomes, R1): present naming G and this node a voter at or past the index; then directory chain and marker (founder, member = node id), unsynced; `put pending` with the marker (L3, C1); `strata`; `create` with the record's voters, store; answers `ok` | open |
| absent | `found`; the root answers absent or without this node | refuses `record`; writes nothing | absent |
| absent | `found`; the root unknown | refuses `unknown`; writes nothing | absent |
| pending, open, closed (G, m) | `found` again (a retry) | answers `ok` | unchanged |
| a live marker of G1 at the path | `found` of G2 | G1 on positive evidence (D8): finishes it, then founds G2; else refuses `path` | open, or unchanged |
| a row for G, no marker | `found` | refuses `held` (`pool.cc:990-992`'s check) | unchanged |

## Found: the coordinator's table (any node, the create's request)

| Step | Does | On failure |
|---|---|---|
| 1 | `ShardMap::create(index, shards, rf)`: one root write places every shard (B38 step 2) | the create fails; nothing on any node |
| 2 | `found` to each voter of each shard, in parallel, with the record's root index | a refusal or a timeout: retried with backoff until the request's deadline; past it, the create answers 503 with `Retry-After` and the record stays |
| 3 | answers 201 once each shard has a quorum of founders `ok` | (2) |

A record whose founders never all answered is healed by repair: a founder missing is a member
whose node holds nothing, and the group's leader reports it as a member that never answers; repair
replaces it as a lost member (`repair.hh:398-414`). A create retried after a 503 finds its record
and calls the founders again (idempotent).

### Where the coordinator runs (proposed 2026-12-08, for the lead's design check)

Today no create reaches this table: `DatabasePool::found` records every index with `record_index`'s
hard-coded one shard at rf 1 (`shard_map.cc:429`), indexes the foundings by `.__N` (1-based) where
they are 0-based (`pool.cc:1032`), and falls back to a LOCAL group for every shard past the first;
`foundings_of` never sets the founding's cluster id (`shard_map.cc:313`); no node calls `found`.
Probe 261208-032346-2da5ee shows it: 5-shard creates at rf 1 and 2 all LOCAL.

The coordinator runs in `XapiandManager::resolve_index_endpoints_impl` (src/manager.cc), the one
step every write view takes before it opens a shard, when the node is in a cluster, the endpoints
are writable and the index is not node-local:

| Event | Does | Answers |
|---|---|---|
| a record cached in the ShardMap LRU | nothing (the steady state: no root call per write) | the endpoints |
| no record cached | step 1 with the resolved settings: `num_shards`, `number_of_replicas + 1` (an existing record answers itself, whatever the settings) | the endpoints, after step 2 |
| step 1 refused: rf above the active nodes | nothing written | 400 naming `number_of_replicas` and the node count, as the departure refusal does (`membership_root.cc:296`) |
| step 1 unknown (no root leader, a timeout) | nothing written | 503 with `Retry-After` |
| step 2, a voter that is this node | the pool's own found of that shard path (`found_replica`), no RPC | (step 3) |
| step 2, another voter | `found` RPC with the record's root index, retried until the request's deadline | (step 3); past the deadline 503, the record stays |

The pool's found at an open then reads the record and founds shard N from founding N-1 (a plain
index from founding 0), with the record's cluster id. A record that does not name this node a voter
of the shard refuses the open (`not_available`), never a LOCAL group: LOCAL stays for a node with
no root (no cluster) and for node-local indexes. `IndexRecords::record_index` keeps one shard at
rf 1 for the start's registration of indexes found on disk only (B35), which never founds.

The lead decides one user-visible consequence: until the write path routes (B38 steps 3-4), a write
at a node that holds no voter of the document's shard answers 503, where today it writes a LOCAL
group no other node knows. On one node every shard's voter is the node, so nothing changes there.

## Join: the joiner's table

| From | Event | The joiner, durable steps first | To |
|---|---|---|---|
| absent | `join` (G, m); no marker at the path, no row for G | `put pending` (G, m); directory chain; marker (joiner, m); `create` as a joiner (no log, waits for the leader's install); store; answers `ok` | joined |
| joined (G, m) | `join` (G, m) again | answers `ok` | joined |
| joined (G, m) | the leader's frames: an install, then entries | strata stages and activates the image (group-install.md); `put live` once stored | open (learner) |
| open (learner) | promotion commits | nothing on disk: the role is the group's state | open (voter or witness) |
| joined (G, m) | a scan or `members`: committed `next_incarnation <= m` | keeps: the join has not committed | joined |
| joined, open, closed (G, m) | positive evidence (1-3 above) | the leave's table | leaving |
| open, closed (G, m0) | `join` (G, m), the membership attesting m0 gone (1) | m0 leaves to `erase` first (the leave's table), then as absent | joined |
| open, closed (G, m0) | `join` (G, m), unattested | refuses `member` | unchanged |
| a live marker of G1 at the path | `join` (G2, m) | as found's other-group row | joined, or unchanged |

## Join: the binding's table (at the group's leader, sent by the root's repair)

| Step | Does | On failure |
|---|---|---|
| 1 | the root's pass plans `change` with `joining = n` (`repair.hh:336`) and sends it to G's leader | not the leader: the next pass plans again |
| 2 | the leader calls `join` on n with (G, m = `next_incarnation`, path, its committed membership) | refused or no answer: the step fails; the next pass plans again, maybe another node |
| 3 | the leader proposes `change_membership(next)` (`next` holds (m, n) as a learner) | rejected: the next pass plans again; n's replica waits (pending-join row) until a committed membership passes m |
| 4 | committed: the next pass records the shard (`step::record`) and later promotes | - |

## Leave: the removed member's table

| From | Event | The member, durable steps first | To |
|---|---|---|---|
| open, closed, joined (G, m) | `leave` (G, m), or positive evidence (1, 3) found by a scan | `put dropping` (L3, waited); tombstone; close; consensus `leave(G)` (the host's rows go, `DRIVER.md:279-282`); move `strata/`; files; ack the leave row (when strata-leave-rows lands); answers `done` | tombstoned |
| tombstoned | an answered scan naming G nowhere for this node | marker and empty directories removed; `erase` (unwaited) | absent |
| (G, m0), m0 ≠ m | `leave` (G, m) | nothing: a stale call for an earlier member; answers `done` | unchanged |
| absent | `leave` (G, m) | answers `done` | absent |
| the leader (G, m) | the change removing it | repair moves leadership first (`repair.hh:262-272`); consensus hands off as the leader leaves (D4) | as the first row once removed |

A removed member that misses the call and every scan keeps its replica closed and stored, and
never serves it: a routed request names the group, and the routing reads the record, which no
longer names this node. It leaves at the next answered scan (D8's `ask` row, or the leave row).

## Leave: the binding's table

| Step | Does | On failure |
|---|---|---|
| 1 | the root's pass plans `change` removing (m, n), leadership moved first when m leads | the next pass plans again |
| 2 | the leader proposes `change_membership(next)` | rejected: the next pass plans again |
| 3 | committed: one root write records the shard without n and puts `V`(n, G) `removed` (strata-leave-rows; until then, the record alone) | a failed root write: the next pass records it (`step::record`) |
| 4 | the leader calls `leave` (G, m) on n, and ends without waiting | a lost call: n's next scan finds the leave row (or asks `members`) |

## Crash points

| Crash after | The node finds at start | Does |
|---|---|---|
| a found's or a join's `put pending` | `pending`, the marker lost or torn | writes it again from the entry, then `live` (L4, C1); the caller's retry or the next pass calls again |
| a joiner's marker, before `create` | `pending`, the marker, no row | `create` as a joiner: an empty learner the leader installs |
| a joiner's `create`, before the change commits | `pending` or `live`, a row | keeps; leaves only on positive evidence (1) |
| a leave's `put dropping` | `dropping`, a live marker | `put live`: nothing decided; the call's retry or the scan leaves again |
| a leave's tombstone, before consensus `leave` | `dropping`, a tombstone, the host's rows | finishes the steps: consensus `leave`, move, files |
| consensus `leave`, before the move | `dropping`, a tombstone, no rows | finishes the steps |
| the leader's `change` committed, before the `leave` call | (the member) a live replica | the scan's evidence (1, 3) |
| the root's record write | (the root) a committed change, the old record | the next pass records it (`repair.hh:208-209`) |

## Tests

| Test | Proves | Mutant it kills |
|---|---|---|
| T2: rf 1 with the log shrunk (`shard_group.h:206`), then a learner added | the learner's documents equal the leader's | snapshots unset |
| T3: rf 1 → 3 → 1 under writes; a node removed while down, then added again | every acknowledged write reads back; the removed node keeps nothing; the re-added one joins as a new member | the joiner's member as its node id (`shard_map.cc:70`); a join over the old member's rows; the rejoin without leaving first |
| T8: rf 3 with both followers closed | the next write commits (the wake, L5) | forget on close; no wake hook |
| J-T1: a join whose change is rejected, then a pass that gives m to another node | n's replica keeps until that membership commits, then leaves | `next_incarnation <= m` read as removal |
| J-T2: a crash at each found, join and leave step (faultfs) | each crash row | the steps out of L3's order |
| J-T3: a stale `leave` (G, m) after a rejoin as m' | m' serves on | a leave keyed by group alone |

## Questions for the lead

- **Q9. Where the shard groups' repair runs, at millions of groups.** `plan_all` reads every
  namespace and asks a report of every group's leader (`repair.hh:470-488`): at millions of groups
  a pass is millions of reads. Options: (a) passes plan only the groups an event touched (a node's
  liveness or drain, an rf change, a leader's report of a missing member), found by a records-by-node
  read, the same read the leave rows' range and D8's scan need; (b) a full pass, paced, as the root
  does today. Recommendation: (a), with the read by node in strata-leave-rows' range read if its
  design can carry records too, else a strata quest after it; (b) is the root's only.
- **Q10. A join whose change never commits.** Its replica stays closed and stored until a committed
  membership passes its incarnation (positive evidence only, B43). Options: (a) as written: the
  next pass reuses the incarnation or moves past it, and the replica then leaves; (b) a deadline
  that removes it, which is not positive evidence. Recommendation: (a).
