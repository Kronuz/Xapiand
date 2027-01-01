> Status: in progress (quest cluster, task shard-map). Built: write routing (`src/cluster/write_route.*`) over
> the shard RPC, tested over three hosts with a fake group; the shard map over the root's placement records
> on the node holding the root (`src/cluster/shard_map.*`) and what each node opens of a shard's group.
> Pending: the map read from nodes without the root (a placement RPC method and the cache), the HTTP write
> path calling the router and opening the groups (B4), `linearizable` and `prefix` reads.
> Design: `docs/design/cluster-release.md` D5, D8.

# Shard groups (how it works)

Every shard is a `strata::group` (`docs/mechanisms/journal-durability.md`). In a cluster the group has `rf`
members on the nodes the root chose, and any node serves any request: a write goes to the group's leader.

## The group host

One journal host, `cluster::Groups` at `.xapiand/groups`, runs the root and every shard group
(`docs/design/shard-group-host.md`, D1). The manager owns it and hands it to the pool
(`DatabasePool::set_groups`); the cluster's `Node` binds its transport to it. A start that finds
`.xapiand/journal`, the layout before it, exits 65 naming DUMP and RESTORE (`usedir`, main.cc).

- **The marker (D3).** `<index>/group`, 52 bytes and 8 per voter beside `strata/`: magic `XGRP`,
  version 2, state (`live` or `dropped`), role, cluster id, group id, shard incarnation, member
  incarnation, the voter count and the founding voters, CRC-32C. A founder's voters are the
  record's (1 to 64, its own member among them; `{1}` for a group of this node's own), a joiner's
  none: they are the group's fixed configuration, which consensus checks at every open of a closed
  created group (RFTHARD2), so every open passes them, whatever the membership has become. A new index's directory chain and its marker are written, then its
  replica list entry, `pending` and carrying the marker's bytes, is made durable: a start writes a
  marker a cut lost or tore again from it (start-store.md L3, L4). Each made directory's parent and
  the index's own are synced before the engine's first commit, and the marker's file before its
  entry turns `live`, which a start keeps unread. With no replica list, the
  chain's parents are synced and the marker is written to `group.tmp`, synced, renamed and its
  directory synced. The open reads it to name the group; an index holding state
  with no marker refuses to open. A drop rewrites it `dropped` before it moves `strata/`, and
  removes it once the rows and files are gone.
- **Founding (step 3, rf 1).** `DatabasePool::found`: the root's record names the group, its
  incarnation and this node as a voter (a `Founding` per shard). A shard path (`.__N`) only reads
  the record (`IndexRecords::read_index`): its index's create recorded it, so with none there it is
  not created, never recorded as a one-shard index in its place. A plain path may record a
  one-shard index (`record_index`). A path the placed record has no shard at (a plain path of a
  sharded index, `.__N` past its shards) founds nothing. A node-local index, a pool with no root,
  or a record that places nothing gets a group of this node's own (top bit set, never a placement
  id, member incarnation 1, cluster `XLOCAL`). The group's id comes from the marker, never from
  the index's uuid.
- **Options (D4).** `shard_group_options`: the founder's voters, snapshots `{1, 1 MiB, 2}`, the
  log bound (16 MiB, 65,536 entries), consensus's default timing (its 60 s install flight) and
  quiescence on. A lone voter campaigns at its start.
- **Stored and closed (D6).** An open group is stored in the transport (`Groups::store`), its
  install reads served; at its close (`Groups::closing`) it stays stored with no `GroupOpen` or
  serve kept: its open is derived from the cluster and group id (`Groups::shard_open`). A frame
  for a stored closed group calls the wake hook (`Groups::on_wake`) and is dropped, for Raft to
  resend. `Groups::keep` stores closed groups in bulk. Each costs Groups' `GroupTable` entry and
  the transport's.

### The process stop

A group closes, then is forgotten: strata's close checkpoints until one covers the commit index, and one consensus
refuses past a leader's install flight (`Busy`) ends them, the row closing uncovered and the reopen replaying the
log (strata f7b035b4), so a close never waits on a peer. A shard's close blocks its catalog transition's thread until
the close's seal, whose segment builds the pool's workers run, has committed; so the transitions run on threads of
their own (`PoolExecutor` in src/database/pool.cc), and closes past the workers' count still end
(`test_closes_past_the_workers_end`). The root's `Group::close` and the shard's `close_group` close first, then
forget. At the process stop `XapiandManager::join` keeps that order for every group:
`cluster::Server::quiesce` stops membership and the seeds and closes an open node's root (its root reads answer
unknown after), the HTTP side drains, Stop 3 closes the pool's shard groups over the still-bound transport, and only
then `Server::unbind` closes a closed cluster of one's own root, which served the drain's writes, creates and
deletes, and drains the transport and unbinds it (it quiesces first if no quiesce ran), by the stop's one bound,
whose last 1.5 s the steps that go on past their own end leave it (D245, `Server::unbind_reserve`; node-teardown.md
has each wait and its bound). Whether the root can be read
is decided in one place, `Server::Impl::root()` (index-delete.md, "The root read's states"). `Server::stop` (a test)
runs both halves at once.

### The root view

`Server::Impl::root()` answers open, own or unknown from one atomic state; the node it names is the one `Node`,
which lives from the server's constructor to its end. A cluster of one's first token opens that node's port in place
(`Node::listen`, below), so no reader ever meets a node being replaced. A request's read is one acquire load, with
no lock.

| State | Set by | Readers |
|---|---|---|
| unknown | the constructor; `quiesce` (an open node); `unbind` (the closed node, before its own root closes) | every read answers unknown (503) |
| own | `start` on a closed node | `record`, `read`, `tombstones`, `at_node` and `place_index` read the node's own root; `serving()` names no node (a request is served here) |
| open | `start` on an open node; `open_port` once the port listens | every reader, `serving()` included (ask, route, route_stream, up, replace_attributes) |

The node outlives every reader by the drain contract: `quiesce` clears the state of an open node, `join()` drains
the requests and the detached tasks, and only then `unbind` clears the closed node's state and unbinds it. The shard
map's own timers and answers check an alive flag that `Node::unbind` clears on the home loop before it destroys the
map, so a late one is dropped (N26).

`Node::listen` binds the cluster port the closed node's record names (its `--cluster-port`, 9880 when 0), then runs
the `open` marker's write, then serves the transport on it, starts multicast and tells `on_members`. A bind or a
marker that fails throws with the node still closed and its port unbound, and the token create answers 503; a crash
before the marker starts closed, after it starts open.

## The shard map

The root group holds one `strata::placement` namespace record per index (`P` + path): its `rf`, and per
shard a group id, an incarnation and the members, the preferred leader first
(`docs/design/cluster-release.md` D5, D7). `RootRecords` (`src/cluster/membership_root.*`) proposes and
reads them beside the node records:

| Operation | Command or read | Answer |
|---|---|---|
| `create_index(path, shards, rf)` | `strata::placement::create_namespace`: each shard on `rf` active nodes, the fewest leaderships first, then the fewest groups; `rf` 2 takes a witness on a third node; `rf` past the nodes runs short | the record; an existing path answers its record unchanged |
| `index_at(path)` | the applied record | the record, or none |
| `paths(prefix)` | a key range scan: keys store `/` as byte 0, so a path prefix is a key prefix | paths sorted as strings, nested ones included |
| `set_leaving(node)` | `strata::placement::drain`: the node turns `leaving` | placement skips it; its shards stay until repair moves them |
| `replace_index(path, record)` | `strata::placement::replace_namespace`: repair's change of members, roles or incarnations | committed or not |

Reads answer only at the root leader, after its read barrier. `ShardMap` (`src/cluster/shard_map.*`) is
the `ShardMapView` every node reads: `shards(index)` gives each shard's data members (witnesses left out, the
preferred leader first), `paths(prefix)` the paths (nullopt when the root did not answer), and `up` comes from membership.

### The shard map from any node

At the root leader `ShardMap` reads the records. Any other node asks the root leader membership knows by
the `placement` method (record, paths, create, attributes, tombstones); a node that does not lead answers `not_leader` naming the
leader it knows, and the asker follows that once. An ask that gets no answer is asked again, after a backoff
from 100 ms doubling to 1 s, while no leader is known or the ask failed, until the caller's bound passes (below; each ask at most 2 s): a read always, a write (create, attributes) only when the root certainly did not take it
(not sent, not started, refused by a node that does not lead), never after a timeout. Only then does the read answer
unknown: a leader killed or stalled mid-request is not "the root did not answer".

The root copy names its leader up to a refresh after the replica's role moved, so a node may serve as leader
while its replica no longer leads. A write there is refused before it is proposed: the root's `submit` answers it
*unplaced* (the group's writer placed nothing: deposed or not ready at its read or propose, or a consensus refusal),
apart from *failed* (proposed, outcome unknown). The node serves an unplaced write as `not_leader`, and at the
coordinator itself it is asked again with the same backoff: nothing of it can commit, so the next leader's answer is
its outcome. A proposed write whose outcome is unknown still answers unknown and is never asked again:
`membership::placed` draws that line from the writer's own count, unplaced only with no placement and no reply.

A write decided at a replica (applied, or refused at its prepare) reads its answer's record from that replica's own
applied records, on the chore between two entries, not at the leader: the lead may move between the apply and the
read (a leave hands it off), and the replica's records already hold the write whatever its role. A refusal whose
record cannot be read placed nothing, so it answers unplaced too. So does one whose records do not show its cause: the
prepare reads the applied records plus this leader's own writes not applied yet, so a write racing another of the same
index (two deletes, two creates) is refused against the other's entry before it commits, while the applied records
still name the caller's stamp (or no record, for a create). Asked again after the backoff, its prepare refuses against
the applied record, a conflict naming it, or applies if the other write was lost.

### The records view

Every node, the root leader and a closed node of one included, keeps the records it read in one records view
(`membership::RecordsView`, docs/design/records-view.md): a `generation_cache::Cache` of immutable `Kept` records
(record and version) keyed by path under a seeded XXH64. `record`, `stamped` and `shards` read it on the caller's
thread under a shared hold and post to the home loop only on a miss; `read` always asks the root and fills.
`RootRecords` owns the view and its group's chore holds it; a node with no root records has the map's own.

A fill takes the view's generations at its miss; its answer, on the home loop, inserts a present record only if no
erase of its stripe (64 by hash) and no clear came since, erases on absent, and keeps nothing on unknown. Writes
erase and never insert: a create's or an `attributes` answer empties its path whatever it answered, so every fill
begun before it is refused and one begun after reads past the write. The `attributes` op replaces a record's
application attributes (R-P2b's schema, docs/design/shard-group-host/schema-record.md) only at the stamp the
caller read: the root answers the record as read after it, applied or `conflict`. A delete and re-create restarts
the version under another group id, so the old stamp is refused.

| Event | Writer (thread) | What it does |
|---|---|---|
| a hit | the reader (any thread) | a reference to the held record; `stamped` answers it at root index 0 |
| a miss, or any `read` | the reader, then the home loop | asks the root; the answer fills as above |
| a write's answer (create, attributes, placement's create) | home loop | erases the path |
| this replica applies a namespace write | the chore, in `advance` (`RootChanges::applied`) | erases each path, before strata publishes the entry and answers its writer |
| this replica installs a checkpoint | the chore (`RootApp::decode`) | clears |
| this node gains or loses the root's lead, or its replica turns damaged | home loop (`RootRecords::take`, every 250 ms) | clears |
| a leading replica drops, the root closes | home loop (`drop`, `close`) | clears |
| a keepalive names paths; a whole drop (`floor`, `paths`, `back`) | home loop (`changed`) | erases them; clears |
| `forget(index)`: a redirect, an unknown group or an incarnation mismatch | home loop | erases the path |
| an insert at 65,536 records | home loop | clears, counted by `bounded()` |

An erased or cleared record is freed by its last reader, after the lock: no lock outlives a lookup. The guarantee is
this node's (what its replica applied, or a keepalive told it), not linearizable: a node with no replica, or a
damaged follower, serves a changed record up to one refresh and one keepalive (750 ms), as before.

The root epoch is the root group's applied index as the leader's records were last read: every root
command moves it, a leader's election too. The root leader answers each keepalive with it, and a node
takes it only from the root leader's own answer, since another member's may be older.

Path invalidation (docs/design/shard-group-host/schema-record.md has the lifecycle table): every root replica
keeps a ring (`RootChanges`, src/cluster/membership_root.h) of the last 4,096 namespace paths its applied commands
wrote, by applied index. A keepalive carries `root_known`, the epoch the node's cache is at; the root leader answers
the paths changed in `(root_known, root_epoch]`, or a whole drop: `floor` when `root_known` is behind the ring (a new
leader's empty ring too), `paths` past 256 of them. The node forgets the named paths (record and placement), or
drops every record when the answer is whole, when the new epoch is lower (`back`), or when it stops leading the
root (`lead`, which drops the placements; the view's role clear is `take`'s); `ShardMap::drops()` counts the whole
drops by reason. A member's stop, a liveness record or a token moves the epoch with no path: every viewed record and
placed index stays. A record changed at the root reaches a node with no replica within one refresh (250 ms) and one
keepalive (500 ms); until then a route on it meets a redirect or an unknown group, which `forget` turns into a miss.
`create(index, shards, rf)` from any node runs at the root leader, so two nodes creating one index on first
write read one placement (R27).

What a node opens of a shard's group is `install_of(cluster, shard, self)`:

| The node in the record | Role | Configuration |
|---|---|---|
| a voter | founder | the record's voters, `local` this node |
| a learner or a witness | joiner: opens the group to be added by repair's membership change (`strata:placement-repair`) | no voters |
| absent | none | none |

Founders of one incarnation share the configuration id `G` + group id + the incarnation's low 56 bits, so a
group recreated at a new incarnation never meets its old replicas.

Tests: `tests/cluster/test_shard_map.cc` (`cluster_shard_map_*`): rf 3, 2 and 5 on three nodes, a joined
node taking the next shard, a leaving node taking none, the records and paths read back equal after the
root group reopens, and the installs; `view_*` for the records view's transitions (a schema replaced, a tombstone, an
erase, a refused fill, a hit with the home loop held, a lead lost, a close, the bound, four readers against 200
applies). `tests/cluster/test_cluster_node.cc placement`
(`cluster_server_placement`): four `cluster::Node`s over TLS read what the root leader reads after a create
from a non-root node, a record replaced at the root, a join, a leave and the root's restart.

### The create's coordinator

Every writable endpoint resolve of a cluster index (`XapiandManager::resolve_index_endpoints_impl`)
runs `ShardMap::place` with the index's resolved settings: the root's record is read, created with
`number_of_shards` and `number_of_replicas + 1` when absent (more copies than the directory's nodes
places one a node, as v0.4.0 did: the record holds the node count and the node logs a warning naming
the asked and placed counts), and
`found` is called at each voter of each shard, this node's through its own `found_replica`, shard by
shard, the others' by RPC in parallel, each retried until the request's deadline. Every shard needs a quorum
of `ok`, else 503 and the record stays: the next write calls the founders again, and each that founded
answers `ok` at once. An index whose every voter answered is remembered on the home loop, so later
writes make no root call. The open's found then takes shard N from the record's shard N-1 and refuses
(503) a shard placed on other nodes until writes route there. A second write that reads the record while the
first's founds run is told the index is placed and opens a shard, so the open's found and the placement's can
found one replica at once: each checks the path and writes its marker under the path's lock
(`DatabasePool::place_replica`), and the later one finds the earlier's marker (test
`test_two_founders_of_a_replica_both_answer`). The table:
[join-leave.md](../design/shard-group-host/join-leave.md), "Where the coordinator runs".

Tests: `cluster_process_placement` (tests/cluster/test_cluster_process.py): three nodes, explicit
5 shards at 1 replica and implicit defaults placed, 4 copies on 3 nodes placed one a node, two concurrent
creates, and a founder down past the deadline.

## Write routing

`cluster::route_write` runs on the node that received the write (D8). It asks one node, then at most one more:

```
 receiving node ──▶ hinted leader ──▶ serves it                       201, one forward
                          │ not_leader(hint)
                          └──────────▶ the hint ──▶ serves it          201, two forwards
                                            │ not_leader again
                                            └──▶ 503, Retry-After 1 s  (an election in progress)
```

The first node asked is the leader hint the node learned last (`LeaderHints`, by group and incarnation),
else the record's first replica that is up. The receiving node is asked in process when it is that node
(`LocalWrites`), so a write received at its leader takes no forward. A node that does not lead answers
`not_leader` with its own hint; the receiving node follows it once, never the client, and the serving
node never forwards (`serve_forward_write`), so a write takes at most two forwards.

**One request deadline.** A request has one deadline at its receiving node: `request_budget` (8 s, below a client's
10 s) from its arrival (`Request::begins`), made once by the view (`deadline_of`) and passed down; no callee makes
another. Every wait on the request's path takes a share of what remains (`cluster::share`: an equal share for the
waits left in sequence): a pattern's prefix reads (a third, `IndexRecords::index_paths`), pass_gates' record reads
(half), the shard map's reads (`shards`, a search's or count's names through `wide_search::resolve` too), the
placement (its root reads and founds), the schema record's read and save (the handler's bound, below), a script's foreign
document read (`Processor::compile`), the forwards, an index view's relays (one share per shard) and a search's asks
(distributed-search.md, "The request's deadline"). Nothing on the path keeps a
fixed budget of its own. Each forward takes an equal share of what remains for the forwards still possible: this one
and the replicas up and reachable not yet tried, at most two (with a second, the first takes half; the last, or the
only replica's, takes the rest). So a hinted node whose connection never comes up (the transport holds a call to it
until its deadline) leaves the next replica its turn, and a forward with no replica after it is never cut short. Past the deadline the write answers 503 with Retry-After when nothing was
sent, or 504 unknown outcome when a forward was sent; a search answers its `_shards` account. A client sees an answer,
never its own timeout: a forward's serving node runs the write by the forward's call deadline less `reply_allowance`
(250 ms), so its answer reaches the relayer inside the forward's share, and one that arrives with less left is refused
busy, unrun. A bulk's parts each take the budget from their own start: each is a document's write arriving
from the body, which may outlast one budget. Every cluster wait takes a required `cluster::WaitBound` (below,
"Where a wait's bound comes from"); a local lock wait (`ShardEndpoint::take_turn`'s `busy`) is not a cluster wait.
The in-place serve at a leader (no forward) runs by the request's own deadline, as a forward's serving node runs by
its call's; a cut-off leader is bounded by CheckQuorum stepping it down within `election_max`.

**Where a wait's bound comes from.** `cluster::WaitBound` (src/cluster/deadline.h) has private constructors and five
makers, so the compiler, not a grep, rejects a bound a site makes itself:

| Maker | Bound | Where |
|---|---|---|
| `bound_of(request)` | the request's deadline: `request_budget` from its arrival, or a relayed request's relay's (`relayed_deadline`: its forward's call deadline less `reply_allowance` at a peer, the relayer's own in process) | an HTTP view; a relayed request at its serving node (it is one request, never a fresh budget) |
| `WaitBound::rpc_entry(call)` | the caller's deadline the call carries (`ServerCall::deadline`, consensus's `Incoming::deadline`: its timeout from receipt); takes the served call, so only an RPC handler makes one | `found` served by RPC (`serve_replicas`): `found_step` -> `found_replica` -> `read_index`; a placement RPC at the root leader (`ShardMap::serve` -> `answer`'s root read) |
| `WaitBound::control_entry()` | `request_budget` from a control request's arrival at the control socket | `ControlRequest::bound`: a control route's wait for a root leader and its mint retries (server.cc `route`) |
| `part_of(request)` | `request_budget` from where the part starts, made once | a RESTORE's batch at its relayer: the id reads, and each shard's relay |
| `cluster::unrequested` | 30 s from each wait's own start (a private mode: no time point can hold it) | work no request waits on |

| Site | Maker |
|---|---|
| search_views.cc views' handlers, resolves (`resolve_index_endpoints`, `wide_search::resolve`), DELETE's `index_delete::run`, `index_delete::gone` | `bound_of(request)` |
| restore_routed: the batch's id reads; each part's relay | `part_of(request)`, one each |
| a RESTORE's DocIndexer, relayed part / received stream | `bound_of(request)` / `part_of(request)` per batch (`DocIndexer::part`) |
| handler.cc: a search's other index, DocIndexer's placement and committer, a script's compile | the making handler's bound |
| schemas_lru.cc load/save_shared, read/load_metadata, load_foreign, `_update` | the handler's bound |
| resolve -> `place_index` -> `ShardMap::place`; its local found (`node == self_`) | the resolve's bound (one deadline for the placement's retries) |
| resolve -> `follow_record` (node-local `.xapiand/indexes`: decides nothing) | the resolve's bound |
| `found` served by RPC | `rpc_entry(call)` |
| DELETE inline: the root read, the tombstone replace, the leave and nudge | `bound_of(request)` |
| a node's own delete past its first pin (`finish_rest`: later pins, `drop_record`, settings), detached; the request waits for it to its deadline, then 504 | `cluster::unrequested` (index-delete.md, "The delete's outcome") |
| DELETE resumed from its intent (`index_delete::finish`), a holder's detached leave (`met`), the start's reconcile | `cluster::unrequested` |
| the pool's registration at start (`index_paths`, `record_index`, `read_index`) | `cluster::unrequested` |
| the closed node's schema move (`move_schemas`), the command line, index_resolver_lru.cc's node-local handlers | `cluster::unrequested` |
| create-open of a missing directory (pool `found` from the catalog's resolve, shard.cc): shared work, one open serves every pin waiting on its key (D208) | `cluster::unrequested` |
| each pin's wait on that open (`DatabasePool::pin`, from `lock_shard` and `Shard::ready`): a `task::deadline` token on the catalog pin, the open going on for the others | the pinning handler's bound; none for `unrequested`, whose open is bounded by its own waits |
| a search or stats part's shard pins (`PoolShards`): in process from `fan_out`, at a peer from the ask | the coordinator handler's bound / `rpc_entry(call)` |
| a delete's first pin (`begin_drop`): past its deadline, as a cancel, the delete leaves nothing | the DELETE's bound (`bound_of(request)`, `rpc_entry(call)` for a replica's); its later pins `cluster::unrequested`: once a drop began, the delete runs to its end |
| a group's leave (`leave_replica`'s `drop_local`) | `cluster::unrequested` |
| the pins of node-local indexes' handlers (`.xapiand/indexes` at a DELETE, index_resolver_lru.cc): their open never waits on the cluster | `cluster::unrequested` |
| `Shard(IndexPin, ...)`'s default bound: only tests make a Shard outside `lock_shard` | `cluster::unrequested` |
| `resolve_index_endpoints` with no bound given | `cluster::unrequested` (request-deadline A6 makes it required) |


| Answer from the node asked | Hint | Then |
|---|---|---|
| served | learn the node | its answer |
| `not_leader` with a hint | learn the hint | ask the hint, unless it was asked already or this was the second attempt: 503 |
| `not_leader` with no hint | forget | 503 |
| never started (no connection, expired, drained, overloaded) | forget | ask the record's next replica up not yet asked; on the second attempt 503 |
| `unavailable` (no quorum), `unknown_group` | forget | 503 |
| `unknown_outcome`, timed out, cancelled, aborted | kept | 504, `unknown_outcome`: never sent again |
| any other status (`conflict`, `bad_request`, `too_large`, ...) | kept | its HTTP status |

Every 503 carries `Retry-After: 1` (the minimum election timeout). A write the server may have run is
never sent again: its retry is the client's, idempotent by version (the write's expected version, which
a second apply refuses with 409).

Hints are never written to the root (D5). The table holds `leader_hints_capacity` (10^4, D5's shard-map
cache bound) entries; a full table drops its lowest group, whose next write costs one redirect.

`serve_forward_write` buffers a body up to `rpc::envelope_bytes` (16 MiB), refusing a longer buffered one
`too_large` (413), and refuses a request whose `hops` exceeds the two attempts with `bad_request`.

A body past the buffered bound (the HTTP view's streamed body, such as a stored blob over 16 MiB) is routed while it
streams (`route_stream`), never held whole. The receiving node reads the client's body in chunks and pushes each into
one `forward_write` call of the body's length, waiting while more than 1 MiB is queued on the call; its deadline is the
request's plus a second per MiB. The call declares the length in its envelope (`Relayed::streamed`, 0 for a buffered
body), so the serving node streams only what its sender streams, refuses a declared length the call's own contradicts
(`bad_request`), and its view bounds the body by the stored blob's limit. The serving node hands the chunks to the view as its `body_stream` (`StreamedBody`, then
`HttpRelay::serve_stream`): its call stops taking bytes while 4 MiB wait unread, which holds the sender's credit, and
takes them again once half are read. A streamed write goes once: a `not_leader`, a node that never started it, or no
quorum answers 503 with Retry-After (the hint learned), since the body read cannot be sent again. The receiving node
reads the body to its end whatever the answer, so the client never sees a broken pipe. When the receiving node is the
first target it serves the stream in place.

Tests: `tests/cluster/test_route.cc` (`cluster_route_*`), three hosts over loopback TLS and a fake group
with a versioned store: fresh and stale hints, the second miss, no quorum, an unknown outcome, a node with
no connection, and the bounds; the deadline (`deadline`, `dead_hint`, `rf1_share`: a forward to the only replica
answers 201 needing 700, 1100 or 1500 ms of 2000; `lookup_deadline`, `record_deadline`, `paths_deadline`,
`attributes_deadline`: a schema save's replace with no root leader is unknown by its deadline);
`cluster_process_schema_deadline`: an index PUT with `_schema` at an rf-1 shard's holder, the root's other voters
stopped, answers within the 8 s budget (its handler takes the view's deadline). `cluster_process_restore_deadline`:
a RESTORE adding a field there, the part its holder serves itself, answers within the budget it was relayed with.

### Where the HTTP side routes

The document views (PUT, POST, PATCH/UPDATE/UPSERT, DELETE and GET of one document) call `routed_elsewhere`
(src/server/search_views.cc) once the index's endpoints are resolved (a write's placement included). It asks
`Server::route`, which runs `Node::route`: the record's shards from the shard map, and `route_write` unless the
node serves it in place. In place means this node is the shard's lone voter or, for a read, holds any replica
of it (a prefix read). A write at the leader as last heard goes through `route_write` too, served in process, so
a lead it lost is redirected instead of refused. Every hop and refusal: docs/design/shard-group-host/routed-write.md.
The index views (GET and PUT/UPDATE of the index itself: its schema and settings) route the same way by the index's
first shard, whatever its shard count: a node holding none of its shards has no `.xapiand/indexes` entry and no
replica to open, so a holder serves them.

| Request at a node that | Served |
|---|---|
| is the shard's lone voter | in place, no forward |
| holds a replica, a read | in place, no forward |
| holds a replica, a write | `route_write`: the hinted (reachable) or first replica, itself asked in process |
| holds no replica | `route_write` |
| received it relayed | in place, never relayed again, nor placed: the relay's group must be a shard of the record here, else 503 |

`LocalWrites` is `HttpRelay` (src/server/http_relay.*): it rebuilds the relayed request as an
`http::Request` marked relayed in its user data, with the deadline it runs by, and runs `SearchService::handle` on an HTTP reactor (the
caller's when it is one, else the next in turn), capturing the status, content type, headers and body into
the answer. A proposal refused at a replica that does not lead raises `NotLeader` (src/database/shard_group.h)
with the leader its driver knows; the relay answers it as `not_leader` with that hint, and an ordinary request
answers it as any busy refusal, 503 with Retry-After. A relayed request never reaches the router again, so no
forward loop forms; `serve_forward_write`'s hop bound refuses anything past it. A relay names the group its sender
placed (`relayed_shard`, src/server/search_views.cc): the serving node never places the index again, and a group
its record lacks (a sender's stale record, an index deleted and created again) is refused 503 before anything
opens, so a stale relay never creates an unrecorded index or answers from other shards.

Every node's shard map keeps records in the records view; a follower also caches placements (`placed_`), which the
root's changes drop as they reach it. The leader keeps no placements: it reads its records for every placement.

In a cluster an index's endpoints are the root record's shards (`resolve_index_endpoints_impl`, src/manager.cc):
`Server::shards` reads them from the shard map's view, so a node that never saw the create resolves the same
shard count as every other node, not the default 5 its own metadata would give. The node's metadata
(`.xapiand/indexes`) follows the record: a write saves the record's shard count there when the node has none
saved. A count saved for an index the root has since replaced stays as it is, and the record's endpoints serve.
With no record (a new index, or the root unanswered) the node's own settings resolve, and the create's
coordinator records them; if another node recorded it first, its record answers. A cluster of one keeps its
port closed, so `Server::shards` answers none and it resolves from its own metadata as a single server does.

A document request routes by its document's shard (`document_shard`, src/server/search_views.cc), chosen where it
is received, and the serving node reads and writes that shard only (`DatabaseHandler::routed_shard`):

| Request | Shard, chosen at the receiving node | Served by | The serving node reads |
|---|---|---|---|
| PUT, PATCH/UPDATE/UPSERT, DELETE, GET, HEAD of `/i/id` | the id's bucket's, `id_shard(term, n)`: the record's schema serializes the id (R-P2b); a `&docid`'s, `(docid - 1) % n` | the shard's leader; a read at any holder | the key in that shard only: a miss there is a miss |
| POST `/i/` (no id) | the shard this node is the lone voter of, else the next in turn | the shard's leader, which finds it by the relay's group | nothing: the new id is minted (or issued) in that shard |
| RESTORE `/i/` | each object's, as above; new ones in turn | one relayed RESTORE per shard and batch (a MessagePack array), which commits there; counts summed, items in input order | the keys in that shard only |
| a shard path `/i.__k/...` | the named shard | here, not routed | that shard |
| a streamed blob (D12) | | here, not routed | as on a single node |

So the miss scan (`find_docid_term` on a miss, DocIndexer's second placement pass) and `least_used_shard` never
open a shard placed on other nodes: every write places a document in its id's shard, and a new document's shard is
the router's. With no record (a cluster of one, a node-local index) none of this runs and a single node's paths are
unchanged; a routed handler's commit (a RESTORE's closing one) commits its shard only. A relayed request carries its group (`X-Xapiand-Group`, set only by `HttpRelay`), which a new document's
shard is. A schema change routes to no shard: it replaces the record's attributes at the root's leader, from any
node.

Tests: `cluster_process_multishard`, two 5-shard indexes on 3 nodes (one copy, and two), every node lacking some
shard: PUTs, POSTs, an update, a delete and a RESTORE from every node, each read back by id at every node. A search
or count of such an index reads the shards this node holds until the fan-out is wired (B38 step 6). `cluster_process_routing` (tests/cluster/test_cluster_process.py), four nodes and a single-shard index
on three: a write at the fourth lands and reads back from every node; with the first voter's host stopped, a
write at the fourth answers 503 with Retry-After until the group elects, then lands. A fifth node that joins
after the create writes a document and reads it and an earlier one back, holding no replica.
