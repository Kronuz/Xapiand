> Status: in progress (quest cluster, task shard-map). Built: write routing (`src/cluster/write_route.*`) over
> the shard RPC, tested over three hosts with a fake group. Pending: the shard map over the root's records,
> groups on `rf` nodes, the HTTP write path calling the router, `linearizable` and `prefix` reads.
> Design: `docs/design/cluster-release.md` D5, D8.

# Shard groups (how it works)

Every shard is a `strata::group` (`docs/mechanisms/journal-durability.md`). In a cluster the group has `rf`
members on the nodes the root chose, and any node serves any request: a write goes to the group's leader.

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

`serve_forward_write` buffers the body to `rpc::envelope_bytes` (16 MiB) and refuses more with
`too_large`, and refuses a request whose `hops` exceeds the two attempts with `bad_request`.

Tests: `tests/cluster/test_route.cc` (`cluster_route_*`), three hosts over loopback TLS and a fake group
with a versioned store: fresh and stale hints, the second miss, no quorum, an unknown outcome, a node with
no connection, and the bounds.
