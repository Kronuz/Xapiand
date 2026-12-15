# Distributed search: one node's answer from many

A search that reaches any node of a cluster answers as one node holding every shard would: the
same hits in the same order with the same weights to the bit, the same counts and the same
aggregations (cluster-release D10). The node that received the request is the coordinator;
`src/cluster/search.{h,cc}` is its fan-out, over the shard RPC's `stats` and `search_partial`
(`docs/mechanisms/shard-rpc.md`).

## The two rounds

```
coordinator                                  one replica per shard
  shards(index) from the shard map  ──┐
  stats round ───────────────────────┼──>  gather(): N, total length, df/cf of the query's terms,
                                      │      and the terms each expanding node matches
  sum by index; finish(): each        │
  expansion's limit over the sum      │
  search round (same replicas) ──────┼──>  search() with the sums and the coordinator's terms
  Merge: hits by (key, weight, id),  <┘     hits with keys, count, the spy's serialized results
  counts summed, spies merged
```

1. **Shards.** For each index the request names, `ShardMapView::shards(index)` gives its shards in
   shard order, each with the nodes holding its data. Positions run over all of them, index by
   index, so hit ids are the ids one node's search gives (`(d - 1) * total + position + 1`).
2. **Replica.** `replica_order` asks this node first when it holds the shard, then the others up
   in the record's order, then the down ones. A node's shards go in one ask per round.
3. **Statistics.** `engine::gather` answers, per index of the node's shards, the document count
   and total length (deleted documents included, as weights count them), `df` and `cf` of every
   term the query names, and for each wildcard or edit-distance node the terms it matches there.
   The coordinator sums them by index (`IndexStatistics::operator+=`; expansions join as sorted
   sets).
4. **Expansion, once.** `engine::finish` applies each expanding node's limit to the sum:
   `error` refuses past `max_expansion` (a 400), `first` keeps the first terms, `most_frequent`
   the most frequent by the summed `df`. `engine::limit_expansion` is the one implementation, used
   by a node searching alone too, so the limit sees the whole index, never a shard. A share stops
   answers at most `max_expansion` terms (one more under `error`), since no later term of it can be kept.
5. **Search.** Each node searches its shards under `engine::Merge::part()`: the top of the whole
   window, or all a collapse keeps, with each hit's sort key and collapse value. The strata engine
   weighs through prospect's `term_table` over the supplied sum
   (`docs/mechanisms/supplied-statistics.md` in prospect), and an expanding node takes the
   coordinator's terms by its place in the query (`engine::expanding_nodes`, depth first, every
   place counted, so a fresh parse numbers them the same).
6. **Merge.** `engine::Merge` ranks the parts' hits by key, weight, then id in the request's
   order, collapses again across parts, sums the counts and takes the heaviest weight for the
   percentages. `search_batched` uses the same merge for its batches. Each part's aggregations
   arrive as its spy's `serialize_results()` and merge into the request's spy.

## Failures

A failure of an ask is the replica's, except `errc::syntax`, which is the request's and ends the
search. A failed replica's shards move to their next replica and are asked once more in that
round; a second failure, or no replica left, names the shard in `failed` (`_shards.failed`: index,
shard, last node asked, reason), and `total` and `successful` count the rest. A part is merged
only when its answer arrives whole, so a replica lost mid-search leaves no hits or aggregations
behind and its retry is counted once. A retried search reads the statistics gathered from the
first replica: on a corpus with replaces, ranking may differ for that shard alone (D10's residue);
counts and aggregations stay exact. A shard lost in the statistics round is left out of the sums,
so the rest answers as one node holding the other shards.

### The request's deadline

A search answers by its request's one deadline (shard-groups.md, "One request deadline"; `cluster::request_budget`,
8 s from the request's arrival, `DatabaseHandler::deadline`), never an ask's own wait. The shards' reads take an equal
share of what remains, counting the rounds' attempts after them (the reads, then two rounds of two attempts: a fifth;
the statistics round alone: a third), and each node's ask ends by an equal share of what remains for the attempts its
slots can still make (`cluster::share`), which the RPC binding makes the call's. A slot makes at most two attempts a
round and one per replica left in its order, so with one replica (the default, `num_replicas` 0) a search part's ask
gets everything left and a statistics part's half: no time is held for an attempt that cannot happen. So a first
replica that is routed but never answers
(the transport holds a call to a peer whose connection never comes up until its deadline) costs one share, and the
shard's next replica answers in the next attempt. A shard no replica answered by the deadline is named in `failed`
as any failed shard is (its reason the expired call), and the search answers the rest with `_shards` counting it, as
a lost replica's would: the search's contract past its deadline is its `_shards` account, never a timeout.
A shard whose every replica is unreachable fails before any ask, as "node down": a search over a dead node's shards
answers at once instead of after the attempt. Reachability is the router's (`LeaderHints::reachable`, which the shard
map's `up` reads): a node is unreachable from its liveness transition to `suspect` or `down`, or the transport's report
of its link's end, until it answers again: the router's probe asks every marked node `ping` each second, so the
fast fail lasts only while the node is away (routed-write.md, Reachability). `replica_order` puts unreachable replicas last, so a shard with a live one
asks that first.

## Index views

The index views of an index the root records answer over every shard, as one node answers over its own
(`src/server/search_views.cc`). `fan_view` sends one relayed request per shard naming the shard's group, through the
router (`Server::route`: a read at a holder, else the leader; a write at the leader) or, when the router serves it
here, `HttpRelay::serve` in process; `relay_shard` is that one step, which RESTORE's parts use too. The serving node
reads the group (`fan_part`) and sets `DatabaseHandler::routed_shard`, which limits the handler to that shard.

| View | Reaches shards | Merge at the receiving node |
|---|---|---|
| `GET /i/:info` | each shard, read | `DatabaseHandler::merge_database_info`, the merge a node runs over its own shards; one shard's info as it is |
| `GET /i/id:info`, `DUMP /i/id` | the document's shard, as `GET /i/id` | none |
| `HEAD /i/` | none: the root's record is the index | none |
| `COMMIT /i/` | each shard at its leader | 200 once every shard answered 2xx, else the first failure |
| `DUMP /i/` | each shard, read | the arrays in shard order, a node's own dump order |
| `CHECK /i/` | each shard, read | the `errors` maps joined (keyed by shard path) |
| `GET /i/:key`, `PUT /i/:key` | the first shard (its leader for a write) | none: a recorded index keeps its metadata there |

A shard that does not answer 2xx answers the view with its status and message. With no record (a cluster of one, a
node-local index) every view keeps its local path.

Term statistics over a whole index (`DatabaseHandler::get_term_statistics`: `GET /i/id:info`'s `terms`, `?nearest`,
`?fuzzy` and `_more_like_this`'s df and cf) are the statistics round alone (`cluster::statistics`, through
`fan_out_statistics`): an OR of the terms' leaves, one replica of each shard, summed by index. A shard no replica
answered fails the request with 503 (`not_available`) rather than weigh terms over part of the index. The documents
those views read go where they live too: `?nearest`/`?fuzzy`'s top hits come back with the search (`rebuild_top`, the
fan-out's hit documents), and a liked document by id is a search for its key (`rebuild_document`).

## The shard map view

`src/cluster/shard_map_view.h` is what search reads of the shard map, the contract the shard-map
task implements over the root's namespace records (strata `include/strata/placement/records.hh`):

```cpp
struct ShardReplicas { GroupId group; std::uint64_t incarnation; std::vector<NodeId> replicas; };
class ShardMapView {
	virtual NodeId self() const = 0;
	virtual task::task<std::vector<ShardReplicas>> shards(std::string_view index) const = 0;
	virtual task::task<std::vector<std::string>> indexes(std::string_view prefix) const = 0;
	virtual bool up(NodeId node) const = 0;
};
```

`replicas` are a record's members less its witnesses, the preferred leader first; `indexes` is
the root's prefix scan; `up` is false for a node the directory holds `down`. `StaticShardMap`
stands in for tests that lay out a placement.

## Patterns from the root

The root's namespace records are the cluster's list of indexes, so an index pattern reads them, not
a disk. `IndexRecords` (`src/cluster/shard_map_view.h`) is their blocking face for code off the
loops, implemented by `ShardMap` and served by `cluster::Server::records()`:

| Event | Where | What the root does | What a pattern sees after |
|---|---|---|---|
| Index created | the pool's open with the create intent (`DatabasePool::found`), before the replica's chain, marker and entry (D5: a found reads its record) | `create`: records the path (placed with one shard at rf 1 until the write path places shards, B4); a recorded path answers its record | listed |
| A create killed past its record, before its replica | a start | nothing: start neither founds from a record nor erases one (D8) | listed; a read answers 404 until the create's retry founds the replica |
| Root does not answer a create | same | nothing | the directory made for it is removed; the request answers 503 |
| Index deleted | `DatabasePool::drop`, before the index's files go | `drop`: deletes the record; none there is done | not listed; a nested index's own record stays |
| Root does not answer a delete | same | nothing | the delete answers 503; its intent runs again at the next start |
| Start | `XapiandManager::register_indexes`, before the HTTP listeners open | `create` for each index the replica list holds `live` with no record (L7: the list, never a walk of the data directory); retried 30 s while there is no leader | every listed index recorded |
| Pattern | `expand_paths`, in a query chore | `paths` for each pattern's literal prefix (one read for prefixes that extend another), at most `--max-search-indexes` + 1 names; the reads end together by a third of the request's deadline, else 503 | `index_pattern::expand` matches them; names with a `.` segment (the node's own) are never listed |

Every node goes through the root, a cluster of one included: a founder before its first token runs
a closed node (no cluster port, no announcements) that holds the root as its lone voter, and the
first token replaces it with an open one on the same replica. The node's own indexes (a segment
starting with `.`) are never recorded. A build without TLS has no root: its creates record nothing
and a pattern answers 400.

Evidence: `tests/cluster/test_shard_map.cc` `patterns` (master's walk fixture, nested paths, against
the walk's answers in `tests/cluster/nested_patterns.h`; `tests/test_index_pattern.cc` reads the same
table over memory) and `drop`; `tests/cluster/test_route.cc` `paths_deadline` (no root leader: a prefix read ends by
its deadline); `tests/test_node.cc` `test_a_node_over_the_cap_answers_a_wildcard`
(an index made over HTTP is listed), `test_a_kill_during_create_leaves_the_records_consistent`,
`test_a_kill_at_each_create_step_is_resumed_by_its_retry` and
`test_a_kill_during_registration_registers_every_index_after_the_restart`.

## Serving a part

`serve_stats` and `serve_search` run a node's part in process over `LocalShards` (the shards this
node holds, by group and incarnation), for the coordinator's own shards and for a peer's ask
alike; a shard not held is `errc::not_found`, which the coordinator retries elsewhere. A part's
spy is a clone of the request's. A peer's part (`PoolShards`) opens read-only and never creates; a shard deleted at the
path, or one of another group or incarnation there (a stale map's ask), answers "does not hold group G at incarnation
I", never another copy (tests/cluster/test_cluster_parity_parts.cc).

## Evidence

`tests/cluster/test_search.cc`, nodes in process holding real strata shards, indexes `a` (3, 5 or
6 shards) and `b` (2), 480 documents with replaces and deletes, against `engine::search` over the
same shards on one node: `equal` (10 queries, term to phrase, partial, wildcard, fuzzy and
match_all, in 7 shapes: windows, counts, sorted, collapsed, descending; placements of 3 nodes,
5 nodes at rf 2, and two shards per node), `aggregations` (every kind, nested, three queries),
`expansions` (`first` and `most_frequent` limits a shard alone would apply differently, and
`error` past the index's count but within each shard's), `failover` (each of 5 nodes lost in
either round after doing its work; a shard with both replicas lost, named; a down node asked
last), `deadline` (a silent first replica costs one share) and `rf1_share` (one replica per shard: a part
needing 700, 1100 or 1500 ms of a 2000 ms budget answers whole).

## The RPC binding

`src/cluster/search_host.{h,cc}` is the server's side: in an open cluster `DatabaseHandler::match` hands a search
to `cluster::fan_out` instead of `search_batched` (a closed cluster of one has no records and searches its own
shards). The shards are the root's record (`Server::shards`); a part names each shard's group, incarnation, number,
count and index, and its holder opens `index/.__k` (one shard: `index`) from its pool with the request's flags.

| Piece | How |
|---|---|
| Who serves | the coordinator's own parts in process (`ServerNodes`), the same function a peer runs; a peer's over the shard RPC's `stats` and `search_partial` (node.cc), handed to the server's `SearchParts` (`PoolParts`, on an HTTP reactor) through `Server::set_searches` |
| Query | the coordinator's prepared `engine::Query` tree, never the DSL: schema, more-like-this and the expansions' limits are resolved once, and every node searches the one query. An append chain is encoded as a list, not nested |
| Callbacks | range sources, the sorter and the aggregation spy as `name()` and `serialize()`, rebuilt from fixed prototypes (`MultipleValueRange`, `MultipleValueGE`, `MultipleValueLE`, `GeoSpatialRange`, `Multi_MultiValueKeyMaker`, `AggregationMatchSpy`); another name is a 400 |
| Answer | hits with their keys, the estimate, the top weight, the spy's `serialize_results()`, and each hit's document (data, the `_id` and version slots) read from the snapshot that searched |
| Documents | `cluster::search` keys each part's documents by the hit's id in the whole search and hands them on with the merged hits (`FanoutResult::documents`); the view reads them instead of opening the shard |
| Errors | a `bad_request` answer (the engine's syntax or invalid, a malformed part) ends the search as a 400; any other failure is the replica's |
| Partial | a failed shard is named in `_shards` (`total`, `successful`, `failed`: index, shard, node, reason); a whole answer carries no `_shards`, as one node's |

Evidence: `tests/cluster/test_search.cc` checks each merged hit's document is the one its shard read;
`tests/cluster/test_cluster_process.py` `fanout` compares search (sorted, relevance, a window, a partial term,
descending), count and every aggregation kind from each of 3 nodes, over 5 shards at one and at two copies, with a
closed cluster of one holding the same shards.

## Not yet

- Each part reads its hits' documents before the merge picks the window: up to parts x (offset + limit) reads where
  a fetch round after the merge reads only the window.
- `?volatile` opens each part writable and linearizable as the view does: a follower asked first refuses and the
  shard moves to its next replica; leader-first order for those parts is not built.
- Fan-out trees, cached statistics, threshold sharing and hedging follow the release (D10).
