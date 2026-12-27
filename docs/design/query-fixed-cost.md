# Query fixed cost

Status: second draft (T1 r2, D231), corrected for its load's state (architecture review Xapiand:6b77e9b8d, section 4):
the engine and the CPU are engine-stage-split's, on a clean load. Measurements:
[docs/perf/query-fixed-cost.md](../perf/query-fixed-cost.md).

## Question

D198 asks S (master) for 0.8x X's (v1.0.0-alpha.11) p50 and p99 per class. D231 scopes this quest to the per-request
fixed cost (routing, gates, resolve, DSL, prepare, headers, write, teardown) and the C-logs agg_terms p50 and
agg_stats p99 cells; C-wiki's 0.8x moved to engine-stage-split. This draft splits the fixed cost by stage at the
median, ranks the changes that cut it, and states how much of each class's gap they close.

## Answer

On a clean load S's engine stage is below X's at the p50 in every C-wiki class (47-56 us against 57-70), and S's
server CPU per request is 0.65-1.01x X's ([engine-stage-split](../perf/engine-stage-split.md)). This draft's r1 and r2
loads were not clean: each kept an uncommitted merge that a worker redid during the passes, which made S's engine read
90-154 us and its CPU twice X's. On those loads S's server fixed cost read 57-78 us per query. r5's stage-delta job
restates it on a clean load (its `pb` arm, master with stamps) at 51.5-86.3 us. The changes below were predicted to
cut 10-15 us of it; changes 2-5, the ones kept, measure 3.4-6.3 us (perf note, "r5"), and change 1 is reverted. What each C-wiki class still misses on a clean
load is engine-stage-split's residual ("Reachability" below); the final table is query-fixed-cost-table's.

The C-logs agg cells take 60-80 ms per query in S, of which the fixed cost is 142-146 us (0.2%); S's engine there is
0.66-0.70x X's on every kept query. The changes move them by 0.02%: agg_stats p99 (0.801 of X's time, 96 us short per
round) gets 10-16% of its gap, agg_terms p50 (0.819, 1.8 ms short) under 1%. Both misses sit inside their rounds'
spread, and query-floor-table's exclusive final meets both (perf note, "The C-logs agg cells").

## Where a request's time goes at the median (S, us per request)

The p40-p60 wall band of each class and pass, from SP's stamps at master on a clean load: the `pb` arm of r5's job
261226-104724-7d34a7 (probe Xapiand:2070cacf8, four passes). Server fixed cost is the band wall less the wire (in,
write, out), the engine, and the results with their serialization. Each cell sums per-stage medians of the passes, so
a row adds up only to within a few tenths of a microsecond. r1 and r2's dirty loads read the server fixed cost at 57.1-77.7 us
(perf note, "S's per-request fixed cost").

| class | band wall | wire | engine | results, serialize | server fixed |
|---|---|---|---|---|---|
| floor (missing-id GET) | 119.2 | 36.0 | 1.1 | 49.7 (the throw, the error object) | 32.4 |
| and/count | 130.3 | 36.7 | 36.5 | 5.6 | 51.5 |
| phrase/count | 142.5 | 39.1 | 43.4 | 5.2 | 54.8 |
| and/search | 336.5 | 76.7 | 43.8 | 129.7 | 86.3 |
| phrase/search | 171.1 | 44.0 | 47.3 | 20.3 | 59.5 |

At the fixed head (the `pa` arm), the server fixed cost is 27.8, 48.2, 49.7, 69.1 and 51.0 us in the same order.
and/search's row is within its A/A, which is 21 us on the total.

The floor is no fixed-cost proxy: 50 of its 119 us are the not-found throw and the error response, which no query pays.

## S against X at the median

The engine is engine-stage-split's, on a clean load: S's engine stage p50 is 47.0, 56.0, 52.0 and 53.1 us on
and/count, and/search, phrase/count and phrase/search against X's 57.0, 69.6, 61.2 and 64.6, and its per-query medians
S over X are 0.83-1.07. S's server CPU per request is 0.65-1.01x X's. The table above reads S's engine at 36.5-47.3 us
on r5's clean load; r1 and r2 read it at 90-154 us on their dirty loads. engine-stage-split's c3 runs one binary on a
clean load and on r1's kind of load and reads 42-158 us more wall and a worker at 0.13-0.51 ms of CPU per request on
the latter. S's and/search hits stage is
below X's (124.5 against 147.9 at r1's band).

SP's probe does not inflate S's stages. r2 (s, sp and sp0, SP with its stamps off) reads the arms within their pass
ranges of one another; the 35 stamps cost about 1 us.

Fixed-cost stages where S pays more than X at the band (us, r1 and r2; perf note has every row):

| stage | S | X | site |
|---|---|---|---|
| header replay | 4.8-7.5 | 1.7-2.1 | search_views.cc:4176-4178 replays every header through process_header (473); Accept becomes a set per request (497-519) |
| gates and records | 2.8-4.5 | (none) | pass_gates, search_views.cc:2962: the path list, the root record read, `IndexGates::pass` |
| resolve | 3.5-5.1 | 3.7-5.2 (names and resolve, one call) | wide_search.cc:108, manager.cc:1835, index_resolver_lru.cc:625, 765 |
| schema | 4.0-4.4 on count | 2.6-3.0 | handler.cc:374-386; on search S equals X (5.4-6.4 against 6.3-6.7) |
| latency summary | 2.8-3.5 | 2.6-3.3 | search_views.cc:367-373, `Family::Add` per request |

X pays what S does not: the handoffs to and from its handler thread (its parse, handle-returns and write rows: 33-45 us
more than S at the band). The engine stage, the results and their serialization are not fixed cost: they stay with
engine-stage-split.

## Changes, ranked by predicted cut per line

Each change keeps every response byte (A2, "Identity" below). Cuts are at the band, per query. Lines are estimates.

| # | change | stage, site | cut (us) | lines | identity also by |
|---|---|---|---|---|---|
| 1 (reverted) | Accept kept as the built `accept_set`, keyed by the raw value; the replay skips headers http_lib applied | header replay, search_views.cc:473-520, 4176 | 3-4 | 20 | the four Accept values of idcross.py, `;indent`, method override |
| 2 | Read fast path in pass_gates (below) | gates and records, search_views.cc:2962-3022 | 2.5-4 | 40 | a read waits out a pending delete; the nested delete |
| 3 | Latency summary child per (method, status) resolved once; Observe only | search_views.cc:367-373 | 2-2.5 | 15 | /metrics after the same requests |
| 4 | Cheaper IndexResolverLRU hit (below) | resolve, index_resolver_lru.cc:625-830 | 1.5-2.5 | 50 | settings change, delete and recreate, shard count change |
| 5 | Schema shared on SchemasLRU's entry for reads (`forget` and a schema update drop it), built once per version | schema, handler.cc:374-386 | 1-2 on count, 0-1 on search | 25 | a schema change read at once; recreate with another type |
| 6 | Not-found by value: `find_docid_term` returns no docid instead of throwing; every caller (GET, HEAD, DELETE, update) writes its 404 | floor only, handler.cc:2054 | 35-40 on the floor | 30 | each caller's 404 bytes |

Changes 1-5 were predicted to sum to 10-15 us per query (9-14 on search). Measured at r5 on a clean load (pa - pb at the band; perf note, "r5"):
- Change 1 cuts 1.0 us on and/search (A/A 0.2) and moves +0.1, +0.1 and -0.2 on and/count, phrase/count and
  phrase/search (A/A 0.2, 0.3, 0.3). By the reading rule (3 of 4 classes beyond the A/A) it is not proved, so it is
  reverted (the lead, 2026-12-26).
- Change 2 cuts 0.2-0.6 us.
- Change 3 cuts 2.1-2.6 us.
- Change 4 cuts 0.6-1.8 us.
- Change 5 cuts 0.5-1.3 us.
- Change 6 cuts the floor's throw by 29.0 us and its error serialization by 14.8 us.

Together changes 2-5 cut 3.4-6.3 us per query. Change 6 cuts the floor only, outside every missed class. The
cuts of 2, 4 and 5 are read from the stage less what remains (a load, a lookup); the implementation round stamps
their sub-steps before and after.

Not ranked:

- The per-request watchdog (L_TIMED_VAR, search_views.cc:3621-3651): X pays the same stage (4.7-4.9 against S's
  3.8-4.9), and a per-reactor scan would be a second timer beside stash's. Owner's call: keep L_TIMED_VAR and cheapen
  its arm and cancel (measured), or the scan with its lifecycle table. 1-2 us either way.
- The draft's direct JSON-to-QueryDSL decode is dropped: S's body decode equals X's (3.8-4.3 against 3.5-4.6 at the
  band), and it would open a second input path into QueryDSL.
- The draft's resolved-route cache is dropped (D231): a gate pass is a wait, not a value, and a route cache would be a
  second cache over the resolver. Changes 2 and 4 replace it.

## The read fast path and the cheaper resolver hit

### What a read pays today

pass_gates (search_views.cc:2962) builds the sorted path list, then per path: `cluster::Server::record` (a coroutine
over `ShardMap::stamped`, whose cache hit copies the whole `namespace_record`), `tombstone_holders` over its
attributes, and `IndexGates::pass` (a coroutine whose first step is `removes_.load(acquire)`, index_delete.cc:198-212).
Every node runs its cluster server, a one-node node being its own root, so a solo read pays the record read too. The
resolve (wide_search.cc:108) nests four coroutines per path: `XapiandManager::resolve_index_endpoints`, its `_impl`
(whose `Server::shards` answers `closed` at once on a node that is its own root), and the resolver's
`resolve_index_endpoints` and `resolve_index_settings`, whose hit copies `IndexSettings` (its shards and their node
name strings) under the resolver's mutex. Each coroutine is a frame allocation.

### Change 2: the read fast path

A read (`!writes`) passes at once, before the path list, when both hold:

1. No delete holds or awaits any gate: `IndexGates::quiet()`, the acquire load of `removes_` that `pass` makes first.
   `remove` and `claim` raise it under the gates' mutex before they hold or wait; `release` lowers it.
2. No record read is due beyond a cache hit: per name, its unsharded path is internal or node-local, or
   `cluster::Server::cached_tombstone(path)` answers synchronously from the shard map's view that its cached record
   carries no tombstone. The view's entry keeps that bit beside the record, computed at its fill, so the hit copies
   nothing.

Anything else (a delete pending anywhere, a view miss, a tombstone) takes today's path unchanged. The fast path adds
no state: it reads the counter and the cache today's path reads, with no suspension between the two.

Against a delete that starts mid-read: a read holds nothing (docs/mechanisms/index-delete.md, "The index gate"). Today
a read passes at its `pass` load; a delete claimed after it is not waited for, and the read meets it at its open: a
shard pinned before the delete's drain serves the old data, a dropped one answers not found (DB_OPEN never creates).
The fast path moves that load before the path list, with nothing suspending after it, so the same holds. A delete
claimed before the load is seen, and the read waits for it as today.

### Change 4: the cheaper resolver hit

The resolver keeps its one cache, `IndexResolverLRU::resolve_index_lru`, with its epoch (D231: never a second). Its
value becomes `std::shared_ptr<const IndexSettings>`: every path already builds a local copy and stores a whole entry,
and nothing mutates an entry in place. A read hit (`!writable`, no settings, no reload) copies the pointer under the
mutex and builds the endpoints outside it in a plain function, `Node::is_active` per node at that moment: no frame,
no copy of the node names. `_impl` skips `Server::shards` by a synchronous check when the node is its own root, where
it answers `closed` today. A miss takes today's coroutines.

### Lifecycle (states x events)

A read's path p is **quiet** (no delete pending anywhere, and p's record cached without a tombstone or p node-local),
**pending** (a delete holds or awaits some gate), **tombstoned** (p's cached record names holders) or **unseen** (p's
record not cached). p's resolver entry is **cached**, at the epoch it was stored under, or **none**.

| event | what it bumps | the read's gate path | the resolver hit |
|---|---|---|---|
| read of p, quiet | nothing | fast: passes at the load | p's entry; endpoints from the node table now |
| delete of p begins (`remove`, `claim`) | `removes_`, before it holds or waits | slow: `pass(p)` waits until it ends | reached after the wait |
| a delete of another path q runs | `removes_` | slow: `pass(p)` finds no entry for p and passes | p's entry |
| delete of p begins after the read's load | `removes_`, after the load | the read does not wait (as today) | p's old entry: the open meets the drop (old data or not found) |
| delete of p ends (`forget_caches`, then `release`) | `epoch_`, then the erase of p and `p/.__1..N`; SchemasLRU's epoch and entries; `removes_` down | quiet again | none: a miss loads; a load begun before the bump stores nothing (`store_settings`) |
| recreate p (a write after the delete) | p's entry stored at the current epoch | quiet | the new entry: its settings, its shard count |
| settings change of p (a writable resolve with `_settings`, under p's write gate) | p's entry replaced under the mutex | quiet | the replaced entry |
| shard map change (cluster: the root's record of p) | the view drops p's record (RootChange) | unseen: slow path, the record read | recorded endpoints replace the resolver's (manager.cc:1893-1896) |
| cluster delete of p committed | p's record attributes (the tombstone) | tombstoned: slow path; the read answers not found | not reached |
| node becomes inactive | the node table | unchanged | `Node::is_active` per hit: the next active node |
| delete of `twitter` with `twitter/user` live | `removes_` on `twitter`'s gate; the erase of `twitter` and `twitter/.__N` only | `twitter/user` reads take the slow path while it runs and pass (no entry for it) | `twitter/user`'s entry stays |

### Tests

- IndexGates (tests/test_index_delete_node.cc): `quiet()` is false from `remove`'s entry and from `claim` until the
  release, true after; a read of p while p's delete is held completes only after the release; a read of q completes
  while p's delete is held.
- Against a mid-read delete: test_index_delete_http.py's readers during a DELETE (200 or 404, never a server error)
  and its nested index (`live/nested` stays), at the change.
- The resolver: idcross.py's mutation sequence (settings, delete and recreate with two shards and another type,
  nested `twitter` and `twitter/user`), before against after.

### As built (r3)

- Change 1, reverted: b19a26307 made `Request::accept_set` a `std::shared_ptr<const accept_set_t>`, kept per
  reactor by raw Accept value (64 at most), with a shared default set. It cut less than its A/A on 3 of 4 classes
  (above), so the head builds the set per request through http::AcceptCache, as master does.
- Change 2, condition 1 only: a read makes the one `IndexGates::quiet()` load after its record reads, with nothing
  suspending after it, and passes every gate at once; a pending delete sends it through each path's `pass`.
  Condition 2 (a cached record without tombstone, answered synchronously, so the record reads and the path list are
  skipped too) needs a `cluster::Server` method over the shard map's view: the view is reachable only through the
  Server's own node. It waits for src/cluster/server.{h,cc}.
- Change 3: each reactor keeps the summary child of each (method, status) it saw (64 pairs at most).
- Change 4: the resolver's entries are `std::shared_ptr<const IndexSettings>`; `XapiandManager`'s resolve asks
  `IndexResolverLRU::cached_endpoints` first for a read, which copies the pointer under the mutex and builds the
  endpoints outside it with the one `endpoints_of` both paths share. `_impl`'s skip of `Server::shards` waits for a
  Server method: `Server::closed()` is no stand-in for the own-root state that `shards` tests, since before the
  node's start and after its unbind `shards` answers unknown (the read refused as not available), not closed.
- Change 5: each thread keeps the read Schema it built over an index's cached schema, by index (64 at most, then
  cleared). A read (no object, no write flag) whose schema is the same cached MsgPack, by identity, with the same
  origin shares it; readers call only its const members, and `check_stop_words` runs per request as before (with no
  adoption on a read it changes nothing). A new version replaces the index's entry. Writes and schema updates build
  their own. SchemasLRU is unchanged: the entry is found by the pointer `get` answers, so no second lookup runs and no
  lock is taken.
- Change 6: `find_docid_term` answers 0 when no shard holds the term, and so do `get_docid_term`,
  `written_docid_term` and `get_docid`. The GET and HEAD views write the 404 the doc_not_found error maps to
  (`write_document_not_found`, the same bytes). `get_document` and `get_document_term` by id or term still raise
  doc_not_found, so updates, scripts and the settings read answer as before, through the throw; a DELETE's not-found
  comes from the shard's erase by key and is thrown there too. A write of a new id finds no document by value.
- Tests: tests/test_query_fixed_cost.cc, through a node's HTTP port: one per change, the lifecycle rows by value
  (a delete held at its drop with the read of its index waiting and the nested reads passing both ways, recreate,
  a live settings change, recreate with two shards and another type), each change's counter, and a mutant per change
  (`.scratch/xapiand/query-fixed-cost/mutants.py`) that the test fails.

## Identity (A2)

`.scratch/xapiand/query-fixed-cost/idcross.py`: the before and after binaries each serve a clone of one load and answer
the same requests on one keep-alive connection. Reads: every kept query as search and count at the range draws, the
floor's missing-id GETs, and each kept query under four Accept values. Mutations: a sequence over `twitter` and
`twitter/user` (create both, read; a new field, read; delete `twitter`, read both; recreate `twitter` with two shards
and `user` an integer, read; delete `twitter/user`, read both), each read twice so the second is a cache's hit.
Status, headers and body bytes must be equal. Excluded by name: Response-Time, Operation-Time, Date (timing) and
Server's `(rev:...)` and `(git:...)` (the build); the body's `took` value is masked. Proof (`idproof.sh`, job
261224-210820-5b1c3a): S against a copy of S passes, and its self-test catches one flipped header byte and one body
byte; S against SP (another build, the same responses) passes; S against a one-byte mutant of S (`aggregations` ->
`aggregationz`) fails on that byte, 1,042 responses differing. Each change runs it on C-wiki and C-logs, before against after, beside its own
test above.

## Reachability, class by class

The C-wiki residuals are engine-stage-split's, on two clean runs ("The residuals on a clean load"): what each class's
p50 wall still misses of 0.8x X's after this quest's 10-15 us cut, with S's engine at X's, median of four reads (us).
The final table, on master after this landing, is query-fixed-cost-table's.

| class | residual on a clean load (us) | fixed-cost cut (us) |
|---|---|---|
| and/count p50 | none (-7.2..-2.2) | 10-15 |
| and/search p50 | 41.1-46.1 | 9-14 |
| phrase/count p50 | 28.3-33.3 | 10-15 |
| phrase/search p50 | 38.3-43.3 | 9-14 |

The C-logs agg cells, from query-floor-table's strict median on master (five rounds):

| class | target (ms) | S now (ms) | gap (us) | fixed-cost cut (us) | share of the gap | the rest |
|---|---|---|---|---|---|---|
| C-logs agg_terms/search p50 | 84.2 | 78.6 (0.819 of X per round) | 1,800 per round | 10-15 | under 1% | the spread: the engine is 99.6% of the band wall, 0.70x X's per query |
| C-logs agg_stats/search p99 | 79.5 | 76.9 (0.801 of X per round) | 96 per round | 10-15 | 10-16% | the spread: rounds 0.60-1.32 of X; the engine is 99.5% of the band wall, 0.66x X's per query |

S's engine is already below X's on a clean load, so a residual is the request path outside the engine (and/search's
hits and serialize, the phrase classes' stages after the engine), not an engine target (design check F7,
Xapiand:428967fcb, restated by engine-stage-split).

## Open

- XP's 16-45 us over plain X: no named cause; S's split stands on SP, and X's handoff rows are upper bounds.
- S's server CPU: closed by engine-stage-split. On a clean load it is 0.65-1.01x X's; r1's 2x (0.423 against 0.205 ms
  on and/count) was the load's uncommitted merge.
- The watchdog's option (above): owner's call.
