# cluster--parity-views: journal

State: working (F1, F2, F5 design written; code next)
Quest: .campaign/xapiand/quests/cluster.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

2026-12-09 (contributor parity-views, round 1): the correctness review's blockers (reviews/cluster-correctness.md
at Xapiand:f44466cea).

View table (F1), written before the code. "Recorded" = `resolve_index_endpoints` returned the root's record (an
open cluster); with no record every view keeps today's local path. "Per shard" = one relayed request per shard k,
`relay.group` = the record's group k, through `Server::route` (a read: in place at a holder, else the leader; a
write: the leader) or, when route answers "served here", `HttpRelay::serve` in process: restore_routed's loop,
factored out as `relay_shard` and reused. The serving node sees `relayed_group` and sets
`DatabaseHandler::routed_shard` to that shard (no second fan-out); the handler then touches that shard only.

| View | Reaches shards | Merge at the receiving node |
|---|---|---|
| `GET /i/:info` | per shard, read | `DatabaseHandler::merge_database_info` over the shards' single-shard infos (the one merge the local multi-shard path also runs): counts summed, last id unsharded, bounds and positions as today |
| `GET /i/id:info` | the document's shard (`document_shard` + `routed_elsewhere`, as GET /i/id) | none |
| `HEAD /i/` | the root's record: present is 200 | none |
| `COMMIT /i/` | per shard, write (its leader) | 200 when every shard answered 2xx, else the first failure's status and message |
| `DUMP /i/` | per shard, read | the shards' arrays concatenated in shard order (the local dump's order) |
| `DUMP /i/id` | the document's shard, as GET /i/id | none |
| `CHECK /i/` | per shard, read | the shards' `errors` maps joined (keys are shard paths) |
| `GET /i/:key`, `GET /i/:` | the index shard (the first), read | none: metadata lives in the first shard of a recorded index |
| `PUT /i/:key` | the index shard's leader, writable (F5) | none |

F2, defined before the code (DELETE /i/ of a recorded index):
- Who removes replicas: the receiving node (the coordinator) relays `DELETE /i/` (forward_write, `Server::ask` to a
  named node) to every other node the record names in any shard; each runs the local half of `index_delete::run`
  (gate, intent, drop of the replicas it holds, settings documents, cache forget) and never touches the record. The
  coordinator runs the same local half. "Not found" counts as done everywhere.
- Ordering: every replica is dropped before the root erases the record (D7's order, record last), then the
  coordinator's settings, caches and intent. A re-create after the 204 finds no record and no replica at the path,
  so it founds fresh groups.
- A node down (directory `down`, or its ask fails or passes 30 s): the delete answers 503 with Retry-After naming
  the node; the record stays, so the index is still listed and the retry, once the node is back, finishes it (the
  dropped replicas answer not found). The deleted documents never come back: a replica is gone only once dropped,
  and the record (what routes to it) goes only after all are.
- Not built here, D7's full shape: a `drop` entry through each group and the root's pending leaves (a member down
  at a 3-copy group would then not stop the delete). Window left: a write relayed to a node after its drop and
  before the record goes refounds an empty replica of the old group, which then stays unclaimed (B43); the record
  goes milliseconds later. Named as a limit in docs/mechanisms/index-delete.md.

F5: `write_metadata_view` opens without `DB_WRITABLE`; `Shard::set_metadata` asserts `is_writable()`. Master has
the same view flags and assert (master's search_views.cc write_metadata_view `DB_OPEN`, shard.cc:1597); a job at
master's commit shows it (Evidence).

## Next

1. <step>

## Blocked on

<What, and who decides. "Nothing" when nothing.>

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| <A1> | <from `campaign brief`> |

## Result

<When the round's jobs pass: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Rulings I made

<Decisions inside the quest's scope, so the reviewer can check them.>
