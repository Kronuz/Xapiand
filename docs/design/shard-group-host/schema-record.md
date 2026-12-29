# A multi-shard index's schema in the root's record (R-P2b)

Status: the schema record's table was approved (2026-12-08) with path invalidation, option (b); the path
invalidation table below was approved at Xapiand:4d4b528ef and is built (`RootChanges` in
src/cluster/membership_root.h, `ShardMap::changed`). strata's `namespace_record::attributes`,
`create_namespace(..., attributes)` and `replace_attributes(view, path, namespace_stamp, attrs, current)` are
pinned (strata:85c64fba). A cached record is keyed by its stamp, (path, version, first shard's group id): a
delete and re-create restarts the version at 1 under a new group id, so (path, version) alone is not unique.

In a cluster a multi-shard index's schema is the root index record's `attributes` (MsgPack bytes of the schema
object), beside the record's shards and rf. A schema change is `replace_attributes(path, read_version, bytes)`:
it applies only at the record version the caller read, else it is refused naming the current version. A
document write then opens and proposes on its one shard: the receiving node names the shard from the cached
schema's `_id` type and routes there (D8). A cluster of one has no running node and keeps today's per-shard
schema metadata.

## Where it is built

`SchemasLRU` (src/database/schemas_lru.*) reads a cluster index's schema through `SchemaRecords`, which the manager
implements over `cluster::Server::record` and `Server::replace_attributes` (src/manager.cc, `ClusterSchemas`): the
shard map's stamped record, cached, or the root leader's answer. A node-local index (`.xapiand/...`) and a cluster of
one (no cluster port) answer `local` and keep the shards' metadata; a node that served its cluster port and stops
answers `unknown`, never the metadata. In a cluster nothing writes a schema to a shard: the metadata save is not on
the path, and a schema has no default foreign link to `.xapiand/indexes` (the record holds it inline; an explicit
foreign link is held as the record's attributes and its document saved where it lives).

The decoded schema is cached under its stamp, `(path, first group id, version)`, its flags the version. A change
(`SchemasLRU::set`) reads the record again: when the schema the change was merged from is not the record's (the cache
moved between the read and the change), it fails as a refused replace does, and `DatabaseHandler`'s schema loop reads
and merges again. A replace applied keeps the new schema under the new stamp; refused, the record it names is kept
and the loop merges again; unknown (no root leader, no answer) answers 503. A write needing the record when the root
holds none or did not answer answers 503 too; a read without one uses the initial schema.

## What a node holds

Per index, the shard map's cached record (ShardMap's LRU, or the root leader's own records) now with its
version: `(record, version)`. The schema is `record.attributes` decoded; empty attributes are the initial schema
a new single-node index starts from. The placement RPC's `record` answer carries the version (a new field of
`PlacementAnswer`), and a new op `attributes` carries `path`, `read_version` and the bytes.

## Lifecycle

States of one index's schema at one node: **none** (no cached record), **cached v** (record at version v),
**proposing v** (a field-adding write's replace in flight, read at v).

| Event | none | cached v | proposing v |
|---|---|---|---|
| A document write that adds no field | read the record (one RPC; cached v) | shard from the schema, route; no root call | as cached v (its own proposal is another request's) |
| A write that adds fields (A' = A merged with them) | read the record, then as cached v | propose `attributes` at v -> proposing v | a second writer proposes on its own at v |
| `attributes` applied at v' | - | - | keep the answer's record at v' (cached v'); the write routes by A' |
| Refused: version_conflict, current c | - | - | forget, read (cached c), merge again: no change left -> route by A_c; a type conflict -> 400 as a single node; else propose at c; at most `SCHEMA_RETRIES` rounds (DatabaseHandler), then its "Too many retries" error, as a single node |
| Refused: unknown (no root leader, no answer) | - | - | 503 with Retry-After; the document is not written |
| Root epoch moves, the path named or a whole drop (path invalidation below) | - | drop -> none | the answer still settles it; the cache drops |
| Redirect, unknown group, incarnation mismatch | - | forget -> none | as left |
| Repair replaces members (`replace_namespace` keeps attributes, bumps the version) | - | stale until the epoch drops it | refused version_conflict -> re-read, merge, retry |
| Index dropped | - | the epoch drops it -> none | refused (version 0): the write resolves again and its create records the index anew, as a single node's write creates it |

The shard's leader runs the relayed view itself and resolves the schema from its own cache. A leader holding an
older record sees the fields as new, proposes at its stale version, is refused, re-reads and finds nothing left
to add: one extra root round trip, no new version. The document's command names the record version it was
indexed by (D3's schema version), so a replay never indexes by a schema older than the one it was written with.

### What a change writes

The record stands where a single node's default schema document (`.xapiand/indexes/<path>`) stands, so a change is
saved as that document is: merged into it (`save_shared`'s document update, `MsgPack::update`). A PUT's schema
(`Schema::write`) names only its fields, and the merge keeps the record's others; a field it names takes its spec, so
a PUT that retypes a field answers 204 as on a single node, and UPDATE's merge (`Schema::update`) refuses the same
retype with its 400. A merge that changes nothing replaces nothing. A foreign link replaces the record's schema whole,
as it replaces a single node's metadata.

### The stamp

The stamp is `(first shard's group id, version)` of the root's namespace record (strata's `namespace_stamp`); the
version is the record key's version in the root's index, so every write of the record moves it.

| Event at the root | absent | present (g, v) |
|---|---|---|
| `create_namespace` (a create's coordinator) | present (g', 1), attributes empty: the initial schema; g' is the groups counter's next, never an earlier index's | refused: version_conflict (the create's coordinator reads the record) |
| `replace_attributes` at (g, v) | refused: version_conflict, current (0, 0) | applied: present (g, v + 1), the attributes the caller sent |
| `replace_attributes` at any other stamp | refused: version_conflict, current (0, 0) | refused: version_conflict, current (g, v); nothing written |
| `replace_namespace` (repair) | refused | present (g, v + 1), attributes kept |
| `delete_namespace` | refused | absent |
| Re-create after a delete | present (g'', 1), g'' > g | - |

Who reads and writes it, each against this table:

1. `ShardMap::stamped` (a node's read): the cached record with its version, or the root leader's answer. A create's
   answer carries no version and is cached at version 0, which `stamped` never answers: it asks the root.
2. `SchemasLRU::record_schema` (a change): reads the stamp, merges the change into the schema at that stamp, and
   replaces at it. Applied: the merged schema is cached under (g, v + 1). Refused: the answer's current record is
   cached under its own stamp and the call fails, so `DatabaseHandler`'s schema loop reads it, merges again and
   replaces at the new stamp; of two changes read at one stamp exactly one applies. Unknown: 503.
3. The root's `replace_attributes` (membership_root.cc): applied only when the command committed with `accepted`; a
   command refused at prepare or at apply answers conflict when the record's stamp is not the caller's, unknown
   when it still is (nothing was decided).
4. `Server::move_schemas` (growing from one): replaces at the stamp read, on the closed node that leads the root
   alone; anything but applied refuses the token.
5. The schema cache's key is the whole stamp, so a re-created index (version 1 again under g'') never reads the
   schema cached for g.

## Rows (the lead's R-P2b)

1. Concurrent field-adding writes to one index at two nodes: both land, both fields are in the record; a
   conflicting type answers the single node's 400. `cluster_process_schema_record` (two nodes race each);
   `test_concurrent_cluster_schema_changes_both_land` (tests/test_node.cc, a refused replace merged again, and the
   type conflict) and `test_a_cluster_schema_change_read_before_the_record_moved_merges_again`.
2. A write adding no field makes no root call: `cluster_process_schema_record` reads
   `xapiand_cluster_root_asks_total` on every node around such writes; `test_a_cluster_write_adding_no_field_replaces_nothing`.
   One job measures a field-adding write's root commit (owed).
3. A schema change through node A, then a write at node B using the new field: `cluster_process_schema_record`
   (a schema PUT at each node that does not lead the shard lands; every node reads every field) and
   `cluster_process_ready_term` (node1's positive `_id`, numeric ids from every node).
4. A single node: per-shard metadata as today; the schema tests unchanged (`test_node`, `test_index_delete_node`).

The incarnation row: `test_a_recreated_index_reads_its_new_schema`, the same version under another group id reads
the new schema. The change at a node that does not lead: `test_a_cluster_schema_change_replaces_the_record_not_the_shards`
(the record replaced once, no shard holds `_schema`). Mutants (harness/cluster/replica_list_mutants.sh):
record-bypassed, conflict-as-applied, stale-base-kept, key-without-group.

## Growing from one

A cluster of one (its port closed until the first token) keeps each index's schema in its shards' metadata, and its
records' attributes stay empty. The first token (`xapiand token create`, `Server`'s `grow`) moves them once, before the
port opens (`cluster::SchemaMoves`, the manager's `ClusterSchemas`). Steps 1 and 2 are one task on the pool's loop
(`run`, a detached task the shutdown drains before the indexes close); none blocks a thread. Step 3 runs on the control
socket's thread once the task ends; a token create while it runs waits for the same move's answer.

1. `hold`: a schema write that would save metadata answers 503 with Retry-After; the saves already in flight end
   (each counted from its record read, so a save either is waited for or sees the hold). The hold awaits the count's
   drain: the last save to end while holding requests the hold's sleep token. A save still in flight past its
   turn's bound (DB_TIMEOUT + 5 s) refuses the token (503), and the node stays closed.
2. Every recorded index (the root's `paths`, `ShardMap::paths`): its schema as the metadata holds it (`SchemasLRU::metadata_attributes`:
   the default link to `.xapiand/indexes` resolved inline, an explicit foreign link as the link, the initial schema
   as empty attributes) replaces the record's attributes at the stamp read. A record already holding them is left.
3. The port opens; `release(true)`: from then on every write reads the record, and a metadata save of a cluster index
   is never made again. A step that fails releases the hold with the port closed and refuses the token: the next
   token moves again, the metadata still the schema's source.

Row: `cluster_process_grown_schema` (an index created and its schema changed alone, then two nodes join: every node
reads the changed schema; a field added at a joined node lands beside it). Mutant: schemas-unmoved.

## Open for the lead

- Every root command moves the root epoch, and a node drops its whole placement cache on any move (R31). With
  schemas in records, each field-adding write anywhere drops every node's cache of every index, so each node's
  next request per index costs one root RPC: under the many-indexes workload with dynamic schemas, a steady
  storm. Options: (a) accept it for the first release and measure; (b) invalidate by path: the root answers
  and keepalives carry the paths changed since an epoch (a bounded list, the whole drop past it); (c) leave
  attributes-only changes out of the epoch and refresh a record on a version mismatch named by the shard's
  leader. Recommendation: (b), the one that keeps row 2's "no root call in steady state" true across indexes.

## Path invalidation (the lead's (b))

Every root command moves the root epoch (its applied index). A node's placement cache drops only the paths a
namespace command changed, so a field-adding write to X leaves every node's cached Y in place.

At every root replica, as it applies: a namespace command (create, replace, replace_attributes, drop, a repair's
replace) appends `(applied index, path)` to a ring of `CHANGES` = 4,096 entries. The ring's **floor** is the
index before its oldest entry, or the replica's applied index at its open while the ring is empty: an epoch below
the floor cannot be answered by paths.

A node's keepalive carries `root_known`, the epoch its cache is consistent with. The root leader answers
`root_epoch` and, when `root_known` is at or past its floor and at most `PATHS` = 256 paths changed in
`(root_known, root_epoch]`, those paths; else `whole`.

States of a node's cache: **at e** (consistent with the root's epoch e), with each entry keyed by its stamp.

| Event | at e |
|---|---|
| Keepalive answer, root_epoch e' = e | nothing |
| Keepalive answer, e' > e, paths P | forget each path in P; `generation_` moves (an answer in flight is used, not kept); at e' |
| Keepalive answer, e' > e, `whole` (behind the floor, past `PATHS`, or a new root leader's empty ring) | drop every record; `generation_` moves; at e' |
| Keepalive answer, e' < e (a new root leader that applied less) | drop every record; at e' |
| Placement answer for path X at root index r | keep X with its stamp unless `generation_` moved since the ask; the epoch is unchanged |
| Redirect, unknown group, incarnation mismatch, a stamp refused by `replace_attributes` | forget X |
| This node leads the root | reads its own records; its own ring's paths forget its placements as its epoch moves; on losing the lead, drop every record, at 0 |

What a lookup answers: a cached record of X answers at once and no root call is made (R-P2b row 2), until a
keepalive names X, a whole drop, or a refusal forgets it. The staleness bound is one keepalive (500 ms), as with
today's whole drop; a write by a stale stamp is refused at the root, never applied.

The whole drops are counted by reason (`ShardMap::drops()`: floor, paths, back, lead), exported on `/:metrics` as
`xapiand_cluster_cache_drops_total{reason}`. `placed_` caches the root's record, never a second source: a placed
index stays placed across every epoch move that names another path, and a miss (another node's create, a whole
drop, a restart) reads the record and founds nothing; only the create's coordinator founds, again at its next write
while a voter it called is still owed (join-leave.md, the coordinator's table).

Test rows: `cluster_server_paths` (tests/cluster/test_cluster_node.cc), a field-adding write to index X at node 3
leaves node 2's cached record of index Y in place (node 2's placement RPC count does not move on its next read of
Y) and X is read again with the new attributes; then a whole drop past PATHS and a lower-epoch new leader's answer,
each counted under its reason. `cluster_shard_map_changes` (tests/cluster/test_shard_map.cc) holds the ring's
rows: paths since an epoch, the floor (empty ring, a gap, CHANGES overflow) and past PATHS. `cluster_server_placed`:
the create's coordinator makes 3 `found` calls, another node's place none; across a member's stop, another index's
create and the coordinator's restart with that member still down, no write makes a `found` call.
`cluster_process_ready_term` reads the counter family from every node's `/:metrics`.
