# A multi-shard index's schema in the root's record (R-P2b)

Status: lifecycle table for the lead's design check; no code is built on it yet. It waits for strata's
`namespace_record::attributes` and `replace_attributes` (quest strata-index-attributes, strata:ec3e5584 on its
branch) and the pin move here.

In a cluster a multi-shard index's schema is the root index record's `attributes` (MsgPack bytes of the schema
object), beside the record's shards and rf. A schema change is `replace_attributes(path, read_version, bytes)`:
it applies only at the record version the caller read, else it is refused naming the current version. A
document write then opens and proposes on its one shard: the receiving node names the shard from the cached
schema's `_id` type and routes there (D8). A cluster of one has no running node and keeps today's per-shard
schema metadata.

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
| Refused: version_conflict, current c | - | - | forget, read (cached c), merge again: no change left -> route by A_c; a type conflict -> 400 as a single node; else propose at c; at most CONFLICT_RETRIES, then 503 |
| Refused: unknown (no root leader, no answer) | - | - | 503 with Retry-After; the document is not written |
| Root epoch moves (R31) | - | drop -> none | the answer still settles it; the cache drops |
| Redirect, unknown group, incarnation mismatch | - | forget -> none | as left |
| Repair replaces members (`replace_namespace` keeps attributes, bumps the version) | - | stale until the epoch drops it | refused version_conflict -> re-read, merge, retry |
| Index dropped | - | the epoch drops it -> none | refused (version 0): the write resolves again and its create records the index anew, as a single node's write creates it |

The shard's leader runs the relayed view itself and resolves the schema from its own cache. A leader holding an
older record sees the fields as new, proposes at its stale version, is refused, re-reads and finds nothing left
to add: one extra root round trip, no new version. The document's command names the record version it was
indexed by (D3's schema version), so a replay never indexes by a schema older than the one it was written with.

## Rows (the lead's R-P2b)

1. Concurrent field-adding writes to one index at two nodes: both land, both fields are in the record; a
   conflicting type answers the single node's 400.
2. A write adding no field makes no root call (a counter of placement RPCs and `attributes` proposals stays);
   one job measures a field-adding write's root commit.
3. A schema change through node A, then a write at node B using the new field routes by the new schema with no
   extra hop.
4. A single node: per-shard metadata as today; the schema tests unchanged.

## Open for the lead

- Every root command moves the root epoch, and a node drops its whole placement cache on any move (R31). With
  schemas in records, each field-adding write anywhere drops every node's cache of every index, so each node's
  next request per index costs one root RPC: under the many-indexes workload with dynamic schemas, a steady
  storm. Options: (a) accept it for the first release and measure; (b) invalidate by path: the root answers
  and keepalives carry the paths changed since an epoch (a bounded list, the whole drop past it); (c) leave
  attributes-only changes out of the epoch and refresh a record on a version mismatch named by the shard's
  leader. Recommendation: (b), the one that keeps row 2's "no root call in steady state" true across indexes.
- A file outside the quest's set: `src/database/schemas_lru.*` (the schema read and save in a cluster) needs a
  widening; the placement op (src/cluster/rpc_methods.*) and the shard map are inside it.
