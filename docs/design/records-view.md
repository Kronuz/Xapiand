# Records view: a request reads its index's root record on its own thread

Every request reads its index's root record (the placement record the root group holds per index: shards,
attributes, which carry the schema and the delete's tombstone) by posting to the shard map's home loop. This design
makes the shard map's cache one view that every node keeps in every role, a closed cluster of one included, and that
any thread reads under a shared lock with a reference count. Every root replica empties a path in the apply step
that changes it, so a node never serves a record its replica has replaced, tombstoned or erased.

- Status: revision 1, 2026-12-21, for the design lens; nothing is built. Quest `records-view`, A1.
- Lines at Xapiand:ac882fcf5, consensus f6bc278 and strata 85c64fb (Xapiand's pins, CMakeLists.txt:764-765). Inputs:
  docs/perf/query-floor-wiki.md ("Site R, option 2"), one-delete D2, docs/mechanisms/shard-groups.md.

## Why

Query-floor-wiki's profile p4 puts these reads at 14-35% of the server's busy samples, 0.076-0.091 ms a request; its
probe r1 (a memo, wrong in a cluster) moved every C-wiki class's p50 to 0.58-0.80 of the head's and the server's
wakeups from 8-15 a request to 1-4.

The cost is the path: `ShardMap::stamped` posts to the home loop (shard_map.cc:495) and again (:303), and at the
leader runs `index_at` on the root group's loop (membership_root.cc:1342-1344), a quorum probe and the group's chore
(the thread that applies its entries, strata group.hh:335-358), then posts back. The leader never caches (`!leads()`
guards, shard_map.cc:469, 480, 496, 508, 544, 565, 589, 682, 695), and a closed node leads its own root (one-delete
D2). Its root reads are `pass_gates`' (search_views.cc:2989), one per path, since its schema read is local
(manager.cc:158); an open node adds the schema's (schemas_lru.cc:497-500) and a search's `shards`.

## Decisions

**D1. One view in `ShardMap`, read on the caller's thread, every node, every role.** It replaces `cache_`, `lru_`
and `generation_` (shard_map.h:211-218); the `!leads()` guards go. `record`, `stamped` and `shards` post only on a
miss. Lost: r1's memo (misses another node's replace) and option 1, a read carried from `pass_gates` to the schema
load (one hop fewer, on one node).

**D2. The view is `generation_cache::Cache<std::string, std::shared_ptr<const Kept>>`, with `erase(key)` added to
generation-cache.** `Kept` (record, version) is immutable once built. A writer inserts it under the exclusive
hold; a reader copies the `shared_ptr` under the shared hold and answers after release; a replaced entry is freed
by its last reader, so no lock outlives a lookup and no epoch scheme is needed. `erase` always moves the generation,
as `clear()` does, so a fill in flight is refused even for a path the view did not hold.

| Kronuz library | What it would take | Verdict |
|---|---|---|
| generation-cache | `erase(key)`: backward-shift deletion in its linear-probing table | chosen: `try_insert(key, value, generation)` is today's `keep()` rule (shard_map.cc:173-189) |
| lru-cache | a hit splices the recency list: a write per hit | lost |
| atomic-shared-ptr over one immutable map | a copy of every entry per apply | lost |
| persistent-map | reclaims versions on one executor; readers are on many | lost |
| 64 `shared_mutex` stripes (the wiki's sketch) | a second copy of generation-cache's mechanism | lost: its README measures 72.9 ns a hit, 4 readers, 100,000 keys |

**D3. The fill rule.** A miss takes the generation with its lookup (`get_with_generation`) on the caller's thread,
then today's hop; the answer's continuation (home loop) inserts a present record at that generation. An erase or
clear in between refuses it: the caller is answered, nothing is kept. Absent and unknown are never kept. A create's
record is kept at version 0, which `stamped` reads again (shard_map.cc:497).

**D4. Every root replica erases in the apply step.** `RootChanges::applied` (membership_root.cc:433-459) already
decodes each applied command for its namespace paths (:449-453); the same loop erases them. Strata writes the index,
then calls `advance`, then publishes the applied index and answers the writer (group.hh:917-931): the erase precedes
"applied here" and the writer's answer. A fill's read runs on the chore between entries (group.hh:335-358), before
the write (its insert refused) or after it. A checkpoint install moves the state with no `advance`:
`RootApp::decode`, which `adopt` calls after replacing the index and before moving the applied index
(group.hh:1307-1331, decode at :1327), clears the view. Lost: keepalives alone, one 500 ms tick late at the leader
(membership_node.cc:457-458).

**D5. Keepalive invalidation stays** (`ShardMap::changed`, shard_map.cc:128-158): the only signal of a node with no
replica. At a replica it repeats D4: one extra miss per changed path per tick at most.

**D6. This node's own role change clears the view**, where the node already reads its Driver's role:
`RootRecords::take` (membership_root.cc:1093-1111) when `snapshot_.leader` moves to or from self, and `drop()`
(:1244-1248) when a leading replica leaves. The refresh reads the role every 250 ms (membership_root.h:143, read at
membership_root.cc:601-609), `leads()`'s lag today (shard_map.cc:121-125). A leader change elsewhere needs no clear:
the new leader's ring answers the paths since the node's epoch, or `floor`/`back`. Lost: a clear at each
`Membership::set_leader`, which moves to 0 on a missed keepalive (membership_node.cc:654, 708).

**D7. `read` stays a root read** ("never the cache", shard_map.h:123-126): the delete's scans (index_delete.cc:645,
729, 830) need an answer at a root index. It fills and empties the view.

**D8. A root close clears the view.** `Server::Impl::root()` answers unknown first: an open node at `quiesce`
(server.cc:758-760), the closed node at `unbind` (server.cc:766-768, node.cc:540). `RootRecords::close` clears after
its home step (membership_root.cc:1375-1382), so no caller of the shard map reads a closed root's entries. The view
dies after the drains (node.cc:560-579). root-close-deadline rewrites `close`; the clear goes into the one that lands.

**D9. The bound stays 65,536 entries** (shard_map.h:94): an insert at it clears the view, as `placed_` does
(shard_map.cc:766-768), and is itself refused. generation-cache leaves caps to its user (README, "Not for"). Q1.

**D10. `Node` owns the view**, built before `RootRecords` (node.cc:117), passed by reference to `RootRecords`' and
`ShardMap`'s constructors (node.cc:262), destroyed after both: the hook exists before any group opens, with no
atomic publication.

## Lifecycle of one path's entry in a node's view

States: empty; filling at g (a reader's fill in flight, not stored); held (r, v); held from a create (r, 0).

| Event | Writer (thread) | Bumps | Transition | A read after answers |
|---|---|---|---|---|
| a miss: `record`, `stamped`, `shards`; `stamped` on a create's entry | the reader (any thread) | nothing | empty → filling at g | the hop's answer |
| the fill answers present, generation still g | home loop: `try_insert` | nothing | filling → held | r |
| the fill answers present, generation moved | home loop | nothing | filling → empty | its caller: r, once |
| the fill answers absent | home loop: `erase` | generation | any → empty | a miss |
| the fill answers unknown | home loop (an unknown replace erases, shard_map.cc:538) | nothing (an erase: generation) | filling → empty | unknown |
| a hit | the reader: shared hold, a reference | nothing | held → held | `record`: r; `stamped`: present, v; `shards`: replicas, absent when tombstoned |
| this replica applies a command writing the path: create, repair's `replace_index`, a schema save, a tombstone, a holder's ack, the last ack's erase, a retirement's tombstone edits | the group's chore, `RootChanges::applied` in `advance` | generation | any → empty, before applied and before the writer's answer | a miss that reads the applied record |
| this replica installs a checkpoint | the chore, `RootApp::decode` in `adopt` | generation | all → empty | a miss |
| a keepalive's root change names the path | home loop, `changed` | generation | any → empty | a miss |
| a whole drop: `floor`, `paths`, `back`, `lead` | home loop, `changed` | generation | all → empty | a miss |
| this node gains or loses the root's lead, or drops a leading replica | home loop, `take` or `drop` | generation | all → empty | a miss: the leader reads its applied state, others ask the leader |
| an insert at 65,536 entries | home loop | generation | all → empty | a miss |
| the root closes | `RootRecords::close`, after its home step | generation | all → empty | unknown: `root()` answers it first |
| `Node::unbind` | home loop (`map->stop()`), then the reset | none | destroyed | no reader: the drains ended |

A root write never trusts the view: a schema save is conditioned on the stamp it read (membership_root.cc:801-825),
so a stale one conflicts and reads again; `SchemasLRU` keys schemas by stamp (schemas_lru.cc:351-358).

### The hard case: a role change

D4 holds at every replica in any role. D6 covers what a role adds, in two windows:

- A new leader holds entries filled from the old leader. A write the old leader acknowledged that this replica has
  not applied is in its log, not its view. After D6's clear its fills are linearizable (`read_applied`'s quorum
  probe, group.hh:335-338). Until the refresh sees the role (at most 250 ms) it answers as a follower replica; today
  it answers nothing then (`leads()` still false, it asks a leader that no longer leads).
- A deposed leader that has not heard it answers from its applied state, where today `read_applied` finds no quorum.
  CheckQuorum steps it down within an election timeout (consensus core.h:1569-1573; 500 ms for the root,
  membership_root.cc:530), then D6 clears. Until then it answers as a partitioned follower does today.

### Does `cs::Driver` report its role change?

Yes; strata drops it. The Driver passes `RoleChanged{role, term, leader}` (consensus types.h:283) to its Sink, the
host's notice handler (driver.h:1127-1129), and the Sink concept requires the overload (driver.h:114). Strata's
loop Sink discards it: `void operator()(cs::GroupId, cs::RoleChanged) const {}` (strata group.hh:87). No Xapiand
code hears it; Xapiand reads the role from `loop->driver().state(id)` (driver.h:297-301) at each refresh
(membership_root.cc:601-609), which D6 uses. Forwarding it is a strata change (Q2).

## Tests A2 needs (tests/cluster/test_shard_map.cc unless noted)

| Test | Transition | Checks | Mutant that must fail it |
|---|---|---|---|
| `view_schema_replace` | a schema save | fill p, replace its attributes through `RootRecords`, not the map: `stamped(p)` names the new version and attributes | M1: `RootChanges::applied` skips the erase |
| `view_tombstone` | a tombstone | fill p, commit tombstone({2}): `shards(p)` absent, `stamped(p)` names holder 2 | M1 |
| `view_erase` | the last ack's erase | tombstone({1}), then the erase: `stamped(p)` absent, `cached()` 0 | M2: the erase skips writes that delete their key |
| `view_fill_race` | a fill whose generation moved | home loop blocked, miss on p, `erase(p)`, unblock: `cached()` 0 | M3: the fill takes the generation at its insert |
| `view_hit_no_post` | a hit | p held, home loop blocked: `stamped(p)` answers within 1 s | M4: the hit posts to the home loop |
| `view_lead_loss` | a leading replica drops | fill p at the lone voter, `named()` without it: `stamped(p)` unknown | M5: `drop()` skips the clear |
| `view_close` | the root closes | fill p, `records->close()`: `stamped(p)` unknown, `cached()` 0 | M6: `close` skips the clear |
| `view_bound` | an insert at the bound | capacity 2, 3 paths: `cached()` at most 2, every answer right | M7: no bound check |
| `view_lead_gain`, `view_install` (test_cluster_node.cc, placement fixture) | gaining the lead; an install | kill the root leader: the new leader's `cached()` is 0 after its refresh; a learner's install empties its view | M8: `take` skips the gain's clear; M9: `decode` skips the clear |
| `view_readers` (A3, TSan) | readers against an applying root | 4 threads loop `stamped`, `shards` while 200 replaces apply: no thread's version falls; a read begun after the k-th answer names k or later | none: TSan and the value checks |

generation-cache's own tests: an erase refuses an older generation's `try_insert`; a threaded erase and
`try_insert` race under TSan and ASan.

## Measurement A4 uses

Query-floor-wiki's t3 (`reqcpu.py`: Response-Time, server CPU and wakeups per request, each class 20 times per query
at concurrency 1, a closed cluster of one over C-wiki's first 50,000 documents) at the base and the view's commit:
wakeups back to 1-4 from 8-15. Then `compare.py`: five strict rounds rotating base, view and X (v1.0.0-alpha.11)
over the C-wiki kept set and the C-logs agg cells, p50 and p99 per class; identity is 0 of 876 C-wiki and 0 of 90
C-logs responses differing from the base. All under `quiet strict`, the commits named, into
docs/perf/query-floor-wiki.md.

## Limits

- The guarantee is this node's (what its replica applied or keepalives told it), not linearizable; only `read` is.
- Silent: a node with no replica serves a changed record until its keepalive, up to 250 + 500 ms, as today.
- Silent: past 65,536 hot paths every insert at the bound clears the view, and nothing counts it. The bound counts
  entries, not bytes, and a record carries its schema.
- Each namespace apply refuses every fill in flight (one generation), as `generation_` does today.
- A request on an absent index still hops each time.

## Open questions

- **Q1. The policy at the bound.** (a) A whole clear (D9); (b) CLOCK eviction in generation-cache, readers setting a
  reference bit. Recommend (a), and (b) once a run shows over 65,536 hot paths on a node.
- **Q2. Outside the set.** generation-cache's `erase` is a small library quest, pinned in `CMakeLists.txt`;
  `view_lead_gain` and `view_install` need `tests/cluster/test_cluster_node.cc`. Recommend the library quest first,
  then this set widened by both files. Strata forwarding `RoleChanged` is not needed: it narrows a 250 ms window no
  wider than today's.

## First steps

1. generation-cache `erase(key)` with its tests; the pin.
2. The view: D10's wiring, the hooks (D4, D6, D8), the caller-thread reads (D1, D3). No wire or disk change;
   `Server::record`, `Server::read` and `ShardMap`'s read API keep their signatures; the two constructors take the
   view.
3. A2's tests with their mutants, A3 under TSan, then A4; then shard-groups.md's table.

## What review should check

1. D4's ordering against strata's apply; whether `decode` is the only path moving applied state without `advance`.
2. The role windows against today's answers in them.
3. D9's whole clear, or Q1 (b) first.
