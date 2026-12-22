# Records view: a request reads its index's root record on its own thread

Every request reads its index's root record (shards, and attributes carrying the schema and the delete's tombstone)
by posting to the shard map's home loop. Here the shard map's cache becomes one view every node keeps in every role,
a closed cluster of one included, read by any thread under a shared lock with a reference count. Every root replica
empties a path in the apply step that changes it, so a node never serves a record its replica has replaced.

- Status: revision 2, 2026-12-21: the design review's F1, F5, F6, F8 folded in; F2, F3, F7 decided in place; nothing
  is built. Quest `records-view`, A1.
- Lines at Xapiand:ac882fcf5, consensus f6bc278 and strata 85c64fb (Xapiand's pins, CMakeLists.txt:764-765). Inputs:
  docs/perf/query-floor-wiki.md ("Site R, option 2"), one-delete D2, docs/mechanisms/shard-groups.md.

## Why

Query-floor-wiki's profile p4 puts these reads at 14-35% of the server's busy samples, 0.076-0.091 ms a request; its
probe r1 (a memo, wrong in a cluster) moved every C-wiki class's p50 to 0.58-0.80 of the head's and the server's
wakeups from 8-15 a request to 1-4. `ShardMap::stamped` posts to the home loop (shard_map.cc:495, :303); the leader
runs `index_at` on the root's loop (membership_root.cc:1342-1344), a quorum probe and the chore (the thread applying
entries, strata group.hh:335-358), then posts back. The leader never caches (`!leads()`, shard_map.cc:469-695), and
a closed node leads its own root (one-delete D2): its reads are `pass_gates`' (search_views.cc:2989), its schema
read local (manager.cc:158); an open node adds the schema's (schemas_lru.cc:497-500) and `shards`.

## Decisions

**D1. One view in `ShardMap`, read on the caller's thread, every node, every role.** It replaces `cache_`, `lru_`
and `generation_` (shard_map.h:211-218) and their `!leads()` guards; `record`, `stamped` and `shards` post only on a
miss. `placed_` stays the home loop's, behind its `!leads()` guard (shard_map.cc:745-748): placement is no
request's read. Lost: r1's memo (misses another node's replace); a read carried from `pass_gates` to the schema load.

**D2. The view is `generation_cache::Cache<ViewKey, std::shared_ptr<const Kept>>`, with `erase(key)` and stripe
generations added to generation-cache.** `Kept` (record, version) is immutable. A writer inserts under the exclusive
hold; a reader copies the `shared_ptr` under the shared hold and answers after release; its last reader frees a
replaced entry, so no lock outlives a lookup and no epoch scheme is needed. `erase(key)` moves its key's stripe
generation (64 by hash), `clear()` the global one; `try_insert` refuses when either moved since the lookup's
`get_with_generation`, so a fill in flight is refused even for a path the view did not hold. Today differs:
`forget` moves `generation_` only when the path was cached (shard_map.cc:162-170), a keepalive once per tick that
names paths (:143). A hit costs 72.9-125 ns at 4 threads (README) against 76-91 µs a request removed. Lost: lru-cache
(a write per hit), atomic-shared-ptr over one map (a copy per apply), persistent-map (one reclaiming executor), the
wiki's 64 `shared_mutex` stripes (a second generation-cache).

- **F2, in scope (the library quest).** One generation would let every 404, create and namespace apply refuse every
  fill in flight; the many-indexes workload makes those steady, and A4's (present indexes, no writes) cannot show it.
- **F8.** `ViewKey`'s `std::hash` is XXH64 under a per-process random seed (lz4's xxhash.h, CMakeLists.txt:979):
  paths are client-chosen, string `std::hash` is unseeded, and generation-cache folds its seed in after it
  (generation_cache.hh:148), so equal hashes would collide in every table.

**D3. Reads fill; writes erase.** A miss, and every `read` (D7), takes the generations on the caller's thread, then
today's hop; the answer's continuation (home loop) inserts a present record at them, or erases on absent; unknown
is never kept. A write's answer erases its path and never inserts: `create` (today a keep at version 0,
shard_map.cc:589-590) and `replace_attributes` whatever its outcome (today a keep or a forget, :538, :544-548). The
version-0 state and `stamped`'s skip of it (:497) go; a write costs its coordinator one miss.

- **F3, in scope.** `try_insert` assigns (generation_cache.hh:298-302): on main a coordinator that has not applied
  its own write can keep an older fill over the write's answer, and serve the pre-tombstone record after a DELETE's
  204. The erase refuses every fill begun before it; one begun after reads past the write. Two fills with no write
  still land in arrival order, bounded by D5. Lost: a version guard (a re-create can repeat a version,
  membership_root.h:214).

**D4. Every root replica erases in the apply step.** `RootChanges::applied` (membership_root.cc:433-459) already
decodes each applied command's namespace paths (:449-453); the same loop erases them, before strata publishes the
applied index and answers the writer (group.hh:917-931). A fill's read runs on the chore between entries: before the
write (its insert refused) or after. Two paths move the state with no `advance`: an install's `RootApp::decode`,
before the applied position moves (group.hh:1307-1331, :1327), which clears; and `adopt_damaged` (:1344-1350), when a
staged file fails its check or the damage marker is found (:1315, :1317, :1325; from `activate_image`, :1683), which
moves the applied position with no `decode` and no call to the app.

- **F1 (a): the refresh clears a damaged replica's view.** Its `read` (membership_root.cc:601-609) reports
  `group->damaged()` (an atomic load, group.hh:448), and `take` clears when it turns true; that also covers
  `become_damaged` at a read or apply. Without it a follower's bound is D5's 250 + 500 ms, and a damaged leader,
  which hears no keepalive, has none. Cost: a load and a bool per 250 ms.

**D5. Keepalive invalidation stays** (`ShardMap::changed`, shard_map.cc:128-158): the only signal of a node with no
replica, or a damaged one (it applies nothing, group.hh:856). At a replica it repeats D4. Lost: keepalives alone,
one 500 ms tick late at the leader (membership_node.cc:457-458).

**D6. This node's own role change clears the view, in one place**: `RootRecords::take` (membership_root.cc:1093-1111)
when `snapshot_.leader` moves to or from self, and `drop()` (:1244-1248) when a leading replica leaves. The refresh
reads the role every 250 ms (membership_root.h:143, membership_root.cc:601-609), `leads()`'s lag today. **F5:**
`Membership::tick`'s `Whole::lead` (membership_node.cc:467-476) reads the snapshot `take` sets and misses a gain and
loss between two ticks (`liveness_` unset); `changed` keeps it for `placed_` and the epoch only. A leader change
elsewhere needs no clear: the new leader's ring answers the paths since the node's epoch, or `floor`/`back`.
`cs::Driver` does report its role change, and strata drops it: `RoleChanged{role, term, leader}` (consensus
types.h:283) reaches the Sink (driver.h:114, 1127-1129), and strata's loop Sink discards it (group.hh:87). Xapiand
reads `loop->driver().state(id)` (driver.h:297-301) at each refresh instead; forwarding it is a strata change (Q2).

**D7. `read` stays a root read** ("never the cache", shard_map.h:123-126) for the delete's scans
(index_delete.cc:645, 729, 830): never a hit; its answer fills and erases as a miss's (shard_map.cc:565-570). Found's
`read_index` and `record_index` stay root lookups that never touch the view (shard_map.cc:630-658, pool.cc:1075).

**D8. A root close clears the view.** `Server::Impl::root()` answers unknown first (server.cc:758-768, node.cc:540).
`RootRecords::close` clears after its home step (membership_root.cc:1375-1382); the view dies after the drains
(node.cc:560-579). root-close-deadline rewrites `close`; the clear goes into the one that lands.

**D9. The bound stays 65,536 entries** (shard_map.h:94): an insert at it clears the view, as `placed_` does
(shard_map.cc:766-768), and is refused. generation-cache leaves caps to its user (README, "Not for"). Q1.

- **F7, in scope.** The clear counts as a `bound` reason in `xapiand_cluster_cache_drops_total` (shard_map.h:144),
  and generation-cache's `clear()` destroys the old table after release (the library quest), so no reader or apply
  waits on 65,536 destructions.

**D10. `Node` owns the view**, built before `RootRecords` (node.cc:117), passed to it and `ShardMap` (node.cc:262),
destroyed after both: it exists before any group opens, with no atomic publication.

## Lifecycle of one path's entry in a node's view

States: empty; filling at g (a fill in flight, not stored: the global and stripe generations); held (r, v).

| Event | Writer (thread) | Bumps | Transition | A read after answers |
|---|---|---|---|---|
| a miss (`record`, `stamped`, `shards`), or any `read` (D7) | the reader (any thread) | nothing | → filling at g | the root's answer |
| its fill answers present, g unmoved | home loop: `try_insert` | nothing | filling → held | r |
| its fill answers present with g moved, or unknown | home loop | nothing | refused | its caller: that answer, once |
| its fill answers absent | home loop: `erase` | the path's stripe | any → empty | a miss |
| a write's answer, any outcome: `create`, `replace_attributes` (schema, tombstone, ack, erase) | home loop: `erase` (D3) | the path's stripe | any → empty at the answer; earlier fills refused | a miss past the write |
| a hit | the reader: shared hold, a reference | nothing | held → held | `record`: r; `stamped`: present, v; `shards`: replicas, absent when tombstoned |
| this replica applies a namespace write of the path (create, `replace_index`, schema, tombstone, ack, erase, retirement) | the chore, `RootChanges::applied` in `advance` | the path's stripe | any → empty, before applied and the writer's answer | a miss reading the applied record |
| this replica installs a checkpoint | the chore, `RootApp::decode` in `adopt` | global | all → empty, before the applied position moves | a miss |
| this replica turns damaged: `adopt_damaged` (D4), `become_damaged` | home loop: `take`, when the refresh first reports `damaged()` | global | all → empty within 250 ms | a miss: unknown at a damaged leader (group.hh:340); at a follower the leader's answer, D5 bounding it until a reinstall's `decode` |
| a keepalive's root change names the path | home loop, `changed` | the path's stripe | any → empty | a miss |
| a whole drop: `floor`, `paths`, `back` | home loop, `changed` | global | all → empty | a miss |
| this node gains or loses the root's lead, or drops a leading replica | home loop, `take` or `drop` | global | all → empty | a miss: the leader reads its applied state, others ask it |
| an insert at 65,536 entries | home loop | global; counted | all → empty | a miss |
| the root closes | `RootRecords::close`, after its home step | global | all → empty | unknown: `root()` answers it first |
| `Node::unbind` | home loop (`map->stop()`), then the reset | none | destroyed | no reader: the drains ended |

A root write never trusts the view: a schema save is conditioned on the stamp it read (membership_root.cc:801-825),
so a stale one conflicts and reads again; `SchemasLRU` keys schemas by stamp (schemas_lru.cc:351-358).

### The hard case: a role change

- A new leader's entries came from the old leader; an acknowledged write it has not applied is in its log, not its
  view. After D6's clear its fills are linearizable (`read_applied`, group.hh:335-338). Until the refresh (250 ms)
  it answers as today: `leads()` is still false, it serves hits (shard_map.cc:469-474), a miss asks the old leader.
- A deposed leader answers from its applied state, where today `read_applied` finds no quorum, as a partitioned
  follower does. CheckQuorum steps it down within the root's 500 ms `election_max` (consensus core.h:1569-1573,
  membership_root.cc:530), and D6 clears at the next refresh: about 750 ms.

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
| `view_bound` | an insert at the bound | capacity 2, 3 paths: `cached()` at most 2, every answer right, the `bound` drop counted | M7: no bound check |
| `view_lead_gain`, `view_install` (test_cluster_node.cc, placement fixture) | gaining the lead; an install | kill the root leader: the new leader's `cached()` 0 after its refresh; a learner's install empties its view | M8: `take` skips the gain's clear; M9: `decode` skips the clear |
| `view_damaged` (test_cluster_node.cc) | turning damaged | `view_install`'s learner, the damage marker written before activation (group.hh:1317): `cached()` 0 after its next refresh | M10: `take` skips the damaged clear |
| `view_write_answer` (test_cluster_node.cc, a non-replica coordinator) | a write's answer | a fill of p held until a replace of p answers: `stamped(p)` names the replace's version | M11: the write's answer inserts |
| `view_readers` (A3, TSan) | readers against an applying root | 4 threads loop `stamped`, `shards` while 200 replaces apply: no thread's version falls; a read begun after the k-th answer names k or later | none: TSan and the value checks |

generation-cache's own tests: an erase refuses an older `try_insert` on its stripe, not on another; `clear()`
destroys after release; a threaded erase and `try_insert` race under TSan and ASan.

## Measurement A4 uses

Query-floor-wiki's t3 (`reqcpu.py`, 20 per class and query at concurrency 1, a closed cluster of one over C-wiki's
first 50,000 documents) at the base and the view's commit: wakeups back to 1-4 from 8-15. Then `compare.py`, five
strict rounds rotating base, view and X (v1.0.0-alpha.11), C-wiki kept set and C-logs agg cells, p50 and p99 per
class; identity 0 of 876 and 0 of 90 differing. Under `quiet strict`, commits named, into query-floor-wiki.md.

## Limits

- The guarantee is this node's (what its replica applied or keepalives told it), not linearizable; only `read` is.
- Silent: a node with no replica, or a damaged follower, serves a changed record up to 250 + 500 ms, as today.
- Past 65,536 hot paths each insert at the bound clears the view (counted, D9); the bound counts entries, not bytes.
- An erase refuses the fills in flight on its stripe (1/64 of the paths); a clear refuses them all.
- A request on an absent index still hops each time.

## Open questions

- **Q1. The policy at the bound.** (a) A whole clear (D9); (b) CLOCK eviction in generation-cache, readers setting a
  reference bit. Recommend (a), and (b) once the `bound` counter shows a node past 65,536 hot paths.
- **Q2. Outside the set.** The generation-cache library quest (`erase`, stripe generations, `clear()` destroying
  after release), pinned in `CMakeLists.txt`; four tests in `tests/cluster/test_cluster_node.cc`. Recommend the
  library quest first, then this set widened by both files. Forwarding `RoleChanged` is not needed (a 250 ms window).

## First steps

1. The generation-cache library quest (Q2) with its tests; the pin.
2. The view: D10's wiring, `ViewKey`, the hooks (D4, D6, D8, F1 (a)), the reads and the write erase (D1, D3). No
   wire or disk change; `Server::record`, `Server::read` and `ShardMap`'s read API keep their signatures.
3. A2's tests with their mutants, A3 under TSan, then A4; then shard-groups.md's table.
