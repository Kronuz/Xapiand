# One delete: a cluster of one deletes through its root's tombstone

Xapiand has two index-delete paths: an open cluster commits a tombstone at the root and each holder leaves, while a
cluster of one with its port closed deletes by path with a local `index.` intent, a detached finish and an exclusive
gate. This design deletes the second path. A cluster of one commits the same tombstone at its own root and leaves
like any holder, its port opens in place at the first token, and D2's residue (X1, X3) closes because the stores it
races no longer exist.

- Status: revision 2, 2026-12-16, for the design lens; nothing is built. Quest `one-delete` (T0), ruling D213.
  Revision 2 folds the design review (`reviews/one-delete-design.md`, CHANGES at Xapiand:7db6cca1b): F1 is D10 and the
  class table, F2 is D2's loss and the X3 row, F3 is the restart row's mutant, and N1-N6 are answered in place.
- Read at Xapiand:09dbe9027 (cluster landed at Xapiand:04ccb164d). Line numbers below are at that commit.
- Inputs: the outside diagnosis (campaign-v3 `.scratch/campaign-v3/cluster-architecture/report.md`, sections 2.1 and
  3.1-3.5); reviews `cluster-design.md` (fifth to seventh checks: X1, X2, X3, F1, F2) and `cluster-correctness.md`
  (fifteenth re-check, D2; closure review); `docs/design/shard-group-host/routed-write.md`, "The cluster delete"
  (this design changes its last row); `docs/mechanisms/index-delete.md` (rewritten by T1).
- Model M1: `docs/design/one-delete/model.py`, the delete on a cluster of one as an exhaustive state search
  (`python3 -I docs/design/one-delete/model.py [base|F1|F2|F3]`, under 1 s, exit 0 = PASS).

## Ownership

| Thing | Owner | Rule |
|---|---|---|
| Whether a recorded index exists, and its incarnation | the root's record, the node's own root when it is alone | present, tombstoned or absent; nothing else decides it |
| A recorded index's delete | one compare-and-set at the root that writes the tombstone | applied: 204. Absent: 404. Unknown before sending: 503, nothing touched. Unknown after sending: read back within the request's deadline (a tombstone or no record: 204; at the stamp: sent once more; docs/mechanisms/index-delete.md, "A root write answered unknown") |
| Removing a holder's files | that holder's leave | under its own remove gate, keyed by the record's groups, never bounded by a request past its first pin, resumed from the tombstone |
| A node-local index (a `.` segment, `pool.cc:642`) | this node alone: no record | a local delete under the gate held to its end, inline (D6) |
| The cluster `Node` | one object from `Server::start` to `Server::unbind` | the first token binds and serves its port in place (D8) |

## Decisions

**D1. The port opens in place first, the delete moves second.** The diagnosis orders them the other way (3.2). Once
the closed node's own root answers `read`, `record`, `replace_attributes` and `tombstones`, a request's coroutine
holds a `Node*` across `co_await`. Today `root()` names no node for a request's path on a closed node
(`server.cc:653-657`), because `open_port` may destroy it (`server.cc:609-617`). Making step 1 safe before step 2
needs either the swap's shared hold across a suspension, which is unlocked on another thread (undefined for
`std::shared_mutex`), or a count of readers like `Placements` (`server.cc:137-153`), a new mechanism that step 2
would delete. With the node living from start to unbind, every root read names it and step 1 is a routing change.
Each step still lands alone, in this order.

**D2. On a closed node every root read answers from its own root.** `Server::read`, `record`, `replace_attributes`
and `tombstones` read the closed node's shard map, as `IndexRecords::at_node` already does for records and placements
(`server.cc:683-735`). They answer present, absent or unknown, and `RootRead::Outcome::closed`
(`membership_root.h:86`) is deleted with its cases (`index_delete.cc:781`, `shard_map.cc:675`, `manager.cc:159`).
- Lost: the diagnosis's literal step 1, which changes `read`, `replace_attributes` and `tombstones` only.
  `pass_gates` fences writes with `record` (`search_views.cc:2956`), so the tombstone would be invisible to writes on
  a closed node. The loss needs a leave that failed with a replica left: it keeps its intent and releases its gate, a
  write lands in that replica and is acknowledged, and the leave's resume drops it (M1 `unfenced` at one failure and
  one crash, the X3 case). Without a failed leave the mutant never loses: a write to a dropped replica reaches
  `found`, which refuses a tombstoned record (`pool.cc:1075-1077`; a plain path's `create_index`,
  `membership_root.cc:715-717`), so it answers 503 (M1 `unfenced` at two crashes).
- `ClusterSchemas::read` (`manager.cc:149-172`) picks the shards' metadata from `Server::closed()`, the identity,
  instead of the `closed` outcome. It reads no root while closed, as today, and the schema home stays as it is
  (one-schema-home's, Q3). A foreign schema's save is fenced at its placement instead (D10).
- `IndexShards::Outcome::closed` (`shard_map_view.h:65`) stays. A closed node resolves from local settings and fans
  out nothing (`manager.cc:1754-1777`, `search_host.cc:720`). Changing it changes every request's resolve, which is
  step 3's measurement. The root-read table then has three states for the delete and the fence, and `shards` keeps
  its fourth until one-schema-home.
- Cost: `pass_gates` now reads the record per written index path on a closed node. On a leader `ShardMap::stamped`
  always looks up at the root, with no cache (`shard_map.cc:496-525`). An open cluster of one pays this today. M2
  measures it. A fast path (for example, "the own root holds no tombstone") is added only if M2 shows a loss beyond
  A/A noise.

**D3. `index_delete::run` has one branch for every recorded index.** Read, commit the tombstone at the stamp read,
nudge the holders (this node's leave inline), and answer 204. This is today's open-cluster code (`index_delete.cc:776-811`)
without the `own` flag. A closed node's holders are the record's members, which is itself. The paths that take no
tombstone are a node-local path and a pool with no cluster server (only unit tests: production always starts one,
`manager.cc:1107`). Both take D6's local delete.

**D4. The leave is the one holder-side delete.** `leave` (`index_delete.cc:685-732`) is unchanged in shape:
- its remove gate;
- the record read again under the gate;
- a `leave.` intent naming each shard key with the record's group;
- `drop_local` per key, keyed by the group (`pool.cc:1787`);
- the settings documents and the caches;
- the intent removed, the gate released;
- the ack at the stamp, where the last ack is the erase.

A leave that fails, or whose first pin passes the request's bound, is logged (`nudge`, `index_delete.cc:741-747`).
The DELETE still answers 204: the commit decided it. The leave is finished by:
- the next request that meets the tombstone (`met`, detached);
- a write's `gone` (inline);
- the start (`finish_index_deletes` for a kept intent's local steps, then `reconcile`).

The tombstone fences the path the whole time:
- `pass_gates` answers a read as deleted and a write 503;
- `ShardMap::place` refuses a tombstoned record (D10), which fences every write that resolves with `creates`;
- `found` refuses a missing replica of a tombstoned record (`pool.cc:1075-1077`), and the root's `create_index`
  refuses a tombstone (`membership_root.cc:715-717`);
- `register_indexes` skips a tombstoned record (`pool.cc:1985-1995`).

What this replaces:
- D1's window (the request's deadline against a drop in flight): Finishing, the detach and 504. The answer is decided
  at the commit, before any drop.
- X1 and X3: no write reaches the old incarnation while its intent can resume, and no new incarnation exists before
  the last ack erases the record.
- M1, `tombstone`: 1262 states with one failure and one crash, 648 with two crashes; no loss, and every state
  completes.

**D5. Keying the leave's drop stays; the fence is what is load-bearing.** M1's `by_path` mutant (the leave and its
resume drop whatever group is at a key) never loses on a cluster of one, because no new incarnation can exist while
an intent can resume. Keying stays for the open cluster's retire and resume rows (routed-write.md, "Every step's
key"). On one node, A2's fails-without is the fence mutant instead: `Server::record` answering as today on a closed
node.

**D6. Node-local paths: a local delete under the gate held to its end.** No record exists, so there is no tombstone.
The delete runs inline in the request:
- the remove gate;
- a `leave.`-format intent naming each key with a live marker and its group (`DatabasePool::live_group`,
  `pool.cc:1041`, stays for this);
- `drop_local` per key: the first pin by the request's bound, where a miss drops nothing, removes the intent and
  answers 503;
- the settings documents, the caches;
- the intent removed, the gate released.

There is no detach, no Finishing and no record. Nothing here waits on the cluster, so D1's trigger does not exist. A
crash resumes the intent once under the start's claimed gate (M1 `local` with two crashes: no loss). A failure past
the first drop (a local I/O fault, or a pin failing at shutdown) still keeps the intent and releases the gate: M1
`local` loses a write with one failure injected. That residue is master's D2 on node-local paths, and Q1 rules it.

**D7. One intent kind.** The `index.` prefix and `Intent::leave` go (`index_delete.cc:254`, `index_delete.h:157`).
Every intent is a holder's local delete, and none touches a record.
- Groups are mandatory: a key line without one is refused like a torn intent (X2's rule), and "0: any" goes from the
  format (`index_delete.h:155`).
- An `index.`-named file found at a start is refused the same way: one warning, no resume, the file left, and the
  remedy is to delete again. On a closed node that DELETE commits a tombstone, because round 97 drops the record
  last.
- A refused `index.` intent keeps its replicas. If round 97 had already dropped the record, `register_indexes`
  (`pool.cc:1964-1995`) may record them again; the same remedy applies.
- No tag carries `index.` intents: `git tag --contains 84334ce7b` is empty, and formats stay open until release.
- `created_again` goes. The record and the settings are never deleted by a resume: the leave never touched the
  record, and on a node-local path X1's settings case stays part of Q1's residue.

**D8. `Node::listen()` opens the port in place.** Inside a `Node`, `closed` changes:
- the acceptor's bind and listen (`node.cc:48-60`);
- the transport's serve (`node.cc:322-324`);
- multicast (`server.cc:188`);
- the recorded peer port (`node.cc:121`);
- when the own root closes (`node.cc:486-487`, `:502-503`).

`listen()` binds first, and a failure throws with nothing changed. Then the `open` marker is written
(`replace_marker`, moved after the bind: today a bind failure after the marker leaves an open marker and no node).
Then it sets the membership's peer to the bound port and serves; membership's sweep re-records a changed peer
(`membership_node.cc:462-464`). Multicast starts last. `Node::closed()` becomes an atomic read by `quiesce` and
`unbind`. `Server::open_port` keeps `move_schemas` (step 3's) and then calls `listen()`, `closed = false`,
`running = node`.
- A crash inside `listen()` (`server.cc:544-567`, `:597-618`):

  | Crash after | On disk | The start | The token create |
  |---|---|---|---|
  | (before the bind) or the bind | no `open` marker | starts closed | never answered: the caller retries |
  | the marker | `open` marker | starts open and binds at the start | never answered: a retry finds the node open |
  | the serve | `open` marker | as above | answered once `open_port` returns, as today |

- Lost: binding at start and serving at the token. It reserves the port earlier and leaves a listening socket that
  never accepts on every single node, a user-visible change for no gain.
- Lost: keeping the swap. Its lifetime defects (N25, N26, N29-N31, N34, N35) are the reason for the quest.

**D9. What T1 must verify, not assume** (the diagnosis's "did not verify"):
- (a) `replace_attributes`, `tombstones` and the create refusal answer on a closed node's own root: `move_schemas`
  already replaces attributes there (`server.cc:587`). T1's first job proves it.
- (b) Every recorded index on a closed node names its members, so `holders_of` (`index_delete.cc:617-629`) is never
  empty. An empty tombstone is the erase (`index_delete.cc:721`), and it would delete the record with the files left.
  T1 checks that `record_index`'s create (`shard_map.cc:651-658`) and every placement name this node, and refuses a
  memberless record's delete with 500 rather than erasing it.
- (c) `founding` and `found_root` (`server.cc:191-192`) keep the first start's values across an in-place open.

**D10. Placement refuses a tombstoned record** (the review's F1). `ShardMap::place` answers `placed` for any present
record, tombstoned or not (`shard_map.cc:789-800`); only the root's `create_index` refuses a tombstone, and `place`
never reaches it for a present record. Every write that skips `pass_gates` and resolves with `creates` therefore
writes the old incarnation's replica after a failed leave: a foreign schema's save (`schemas_lru.cc:184-189`, which
then pins an existing replica with no root read) and `--restore` (`handler.cc:1149`). `place` reads the record first
already, so it checks `cluster::tombstoned(record->attributes)` (`tombstone.h:41`) before the `owed_` and `placed_`
branches and answers a new `Placement::Outcome::deleted` (`shard_map_view.h:119`); the resolve maps it to 503 with
"index is being deleted" (`manager.cc:1800-1806`), as `pass_gates` answers a write. It starts no leave: the next
view request or the start does.
- One site fences every creates-resolve: the PUT, POST, PATCH and document DELETE resolves (also fenced by
  `pass_gates`), the foreign save and `--restore`. It is in `src/cluster/shard_map.cc` and `shard_map_view.h`, in the
  quest's set; `src/database/schemas_lru.*` (request-deadline's set) needs no change.
- A follower's `placed_` cache is erased by the tombstone's change (`shard_map.cc:144-146`) and `place` reads the
  record again. A follower that has not yet applied the change answers from the cache: that is the open cluster's
  follower window, which the cluster quest owns (the review's "Not run"); a closed node leads and has no cache.
- Lost: `ClusterSchemas::read` reading the root for a writable read while closed. It fences only the schema read on
  a closed node, not `--restore`, and it moves the closed node's schema home toward one-schema-home (Q3).
- M1's `placed` mutant (`place` as today) loses with one failed leave and one crash; with crashes alone it never
  does, because `found` refuses a dropped replica.

## Lifecycle: a recorded index's delete (a cluster of one, and many)

H is the tombstone's holders: on a closed node, this node alone. "Leaving" is a holder's leave under its remove gate,
from the record read to the intent's removal. Cells name what the event bumps, then what a lookup answers.

| State \ event | DELETE | write (`pass_gates`) | read | create / placement | leave step fails or passes its bound | crash | start | first token (D8) |
|---|---|---|---|---|---|---|---|---|
| live | commit: record → tombstone(H), stamp bumped; then nudge H: tombstoned. Unknown: 503, nothing touched | served (the gate shared) | served | the record answers | (none) | the start serves it | register_indexes records it if missing | port opens in place; root unchanged |
| tombstoned(H), not leaving here | nudge H; 404 | met → leave (detached); gone → leave inline: gone ⇒ served as a create; else 503 | deleted (404, patterns skip) | `place` answers `deleted`: 503 (D10); `found` refuses | (none) | (nothing on disk) | reconcile: leave | port opens; joiners see the tombstone |
| leaving here (gate held, `leave.` intent) | its nudge waits at the gate behind this leave, then reads it without this node | 503 at `pass_gates`, before any gate | deleted | refused | intent kept, gate released: tombstoned(H), not leaving; the next met, gone or start leaves | intent on disk, tombstone at the root | the intent's local steps under the claimed gate, then reconcile's leave acks | waits for nothing: the node is the same |
| tombstoned(H less this node) | nudge the rest; 404 | gone waits for the rest (5 s each), else 503 | deleted | refused | (none) | (nothing here) | (nothing here) | (none) |
| gone (the last ack erased the record) | 404, nothing touched | a create: new record, new groups | 404 | new groups (ids never reused) | (none) | (none) | (none) | (none) |

| `at()` step (crash point) | On disk then | The start |
|---|---|---|
| `committed` | tombstone(H); replicas whole | reconcile's leave drops and acks |
| `intent` (leave) | tombstone, `leave.` intent, replicas whole | finish: keyed drops, settings, intent; reconcile acks |
| `shard` (after each) | some keys dropped | as above: a dropped key is not found |
| `settings`, `forgotten`, `removed` | replicas gone; settings maybe; intent until `removed` | finish when an intent is kept; reconcile acks |
| `acking` | no intent; tombstone names this node | reconcile reads it, drops nothing, acks: the erase |

One DELETE completes once: every step takes "not found" as done, and the ack is a compare-and-set at the stamp, so a
second leave at this node reads the tombstone without it and drops nothing (routed-write.md, "Every step's key").

## Lifecycle: a node-local delete (D6)

| State \ event | DELETE | write | read | step fails past the first drop | first pin misses its bound | crash | start |
|---|---|---|---|---|---|---|---|
| live | gate (exclusive, after writers), intent, drops: deleting | gate shared | served | (none) | (none) | (none) | (none) |
| deleting (gate held, intent) | waits at the gate | waits at the gate | waits (`pass`) | intent kept, gate released: kept (500) | intent removed, nothing dropped: live (503) | intent on disk | claim the gate before serving; finish once |
| kept (intent, gate free) | a new intent replaces it (same name) and deletes what is live now | served on what is left (Q1's residue) | served | (none) | (none) | (none) | finish: keyed drops; a later group stays |
| deleted | 404 | creates a new index, new groups | 404 | (none) | (none) | (none) | (none) |

## What is deleted (A3)

| Mechanism | Sites at Xapiand:09dbe9027 | Step |
|---|---|---|
| the tagged word, `own_bit`, `closing_bit` | `server.cc:128-134`, `:311`, `:598-611`, `:635-666` | 1 |
| `Placements`, `Placing`, `placement_bound` | `server.cc:135-153`, `:659-666`, `:714-727`; `server.h:142-143` | 1 |
| the `swap` lock, `exclusive_for_test`, `root_step` | `server.cc:123`, `:609`, `:631-634`, `:672`, `:812-815`; `server.h:139-141` | 1 |
| `Root::State::own`, `unreadable(own)`, `at_node`'s hold | `server.cc:625-677`, `:683-687` | 1 |
| `make_node(closed)` remake, `cluster->stop(); reset()` at the token | `server.cc:176-198`, `:612-617` | 1 |
| `RootRead::Outcome::closed` | `membership_root.h:83-86`; `server.cc:893-894`, `:909-911`, `:919-920`; `index_delete.cc:781-783`; `shard_map.cc:675`; `manager.cc:159` | 2 |
| `drop_here`, `Finishing`, `failed_past_drop` | `index_delete.cc:492-528`, `:829-888`; `index_delete.h:131-136` | 2 |
| `begin_holding` and `finish_rest` (split), `finish_holding` | `index_delete.cc:378-401`, `:432-488` | 2 |
| `DatabasePool::begin_drop`/`end_drop` as public calls (back inside `drop_local`) | `pool.h:768-772`; `pool.cc:1795-1843` | 2 |
| `created_again`, the record step of a resume | `index_delete.cc:405-417`, `:449-458` | 2 |
| the `index.` intent kind, `Intent::leave`, groupless key lines | `index_delete.cc:254`, `:301-302`, `:596`; `index_delete.h:155-157` | 2 |
| `DatabasePool::drop_record`, `IndexRecords::drop_index`, `DatabasePool::drop` if only tests call them | `pool.cc:1751-1783`; `server.cc:704-706`; `test_index_delete.cc:154` | 2 |
| the root's record erase with no tombstone: `PlacementRequest::Op::drop` and its handler, `ShardMap::drop_index`, `IndexRecords::drop_index`, `RootRecords::drop_index`, `Group::drop_index` (the review's N1; wire ops stay open until release) | `rpc_methods.h:207`; `shard_map.cc:257-261`, `:683-692`; `shard_map.h:139`; `shard_map_view.h:141`; `server.cc:704-706`; `membership_root.h:212`; `membership_root.cc:723-735`, `:1346` | 2 |
| the "delete's outcome" section and the root read's fourth row | `docs/mechanisms/index-delete.md:60-84`, `:231-262` | 2 |

Not deleted here (one-schema-home's, Q3): `Server::closed()`, `IndexShards::Outcome::closed`, `SchemaMoves`,
`move_schemas`, `ClusterSchemas`' modes.

Grep gate (A3), a ctest that greps `src/`:
`drop_here|Finishing|failed_past_drop|created_again|own_bit|closing_bit|Placements|exclusive_for_test|begin_holding|finish_rest|"index\."|Outcome::closed\b|Op::drop\b|drop_index\b|drop_record\b`
must be empty, except `IndexShards::Outcome::closed` until one-schema-home.

## The class this closes, and its sites

Class: *every writer of a recorded index passes the root's tombstone before it writes.* Each site gets a
value-checking test on a closed node and on an open cluster of one.

| Site | Passes it by | Test |
|---|---|---|
| a view's write (PUT, POST, PATCH, DELETE of a document, COMMIT) | `pass_gates` reads `record` (`search_views.cc:2956`) | a write to each shard after a failed leave: 503, then served once the leave ends |
| a create from a resolve (PUT, POST, PATCH, document DELETE) | `pass_gates` first; then `ShardMap::place` answers `deleted` for a tombstoned record (D10) | covered by the view row: `pass_gates` answers first, so this row's test is the save's |
| the pool's open with create (`found`) | `record_index`/`read_index` answer the tombstone (`pool.cc:1069-1093`) | a shard opened with create while tombstoned is refused |
| a foreign schema's save into a tombstoned index (`schemas_lru.cc:184-189`): skips `pass_gates`, resolves with `creates`, pins an existing replica | `place` answers `deleted` (D10); today it answers `placed` and the save writes the old incarnation | `test_a_foreign_save_into_a_tombstoned_index_is_refused`: index A (two shards) whose leave failed at the first `shard`, key 1 left; a PUT to index B whose schema is foreign in A, with the schema document's id routed to A's key 1, answers 503, and A's key 1 is unchanged (document count and group on its marker). Once A's leave ends, the save answers 2xx and A is a new incarnation (new groups). On both fixtures (closed and open). Fails without: `place` as at `shard_map.cc:789-800` (the save answers 2xx into A's old group) |
| `register_indexes` at a start | skips a tombstoned record (`pool.cc:1985-1995`) | a start with a kept `leave.` intent does not record the index again |

The writers that skip `pass_gates` and write no recorded index's documents: the foreign reload (`schemas_lru.cc:126`,
a read), the flushes at `pool.cc:2181` and `shard.cc:1931`, and the node-local writes to `.xapiand/indexes`
(`index_resolver_lru.cc:186`, `:234`, `:327`; `manager.cc:1729`).

The droppers of a recorded index after this quest: the leave (`index_delete.cc:685-732`) and its resume
(`finish_index_deletes`, `pool.cc:950`). Kept beside them, as a different mechanism: `leave_replica`
(`pool.cc:1385-1394`), a replica's retire keyed by the replica list's group with `only_group` 0, which no closed node
reaches. Deleted: `drop_here`, `finish`'s record step, `DatabasePool::drop` and `drop_record` (`pool.cc:1751-1783`),
and the root's `Op::drop` (N1).
| `--restore` (`handler.cc:1149`, `creates`) | `place` answers `deleted` (D10); it still takes no gate (index-delete.md, Limits) | a restore into a tombstoned index fails with 503 and writes nothing; shares D10's fails-without |

## Tests: each criterion and its proof

| Criterion | Test (value-checking) | Fails without |
|---|---|---|
| A1 | this doc; M1 as a job (`python3 -I docs/design/one-delete/model.py`): PASS. `base`: `drop_here` and `local` lose, `tombstone` never does, completes, and every restart alone finishes it. `F1`, `F2`, `F3`: each review finding's rows | M1 is its own control: `unfenced` and `placed` must lose with a failed leave, `noreconcile` must leave a restart unfinished |
| A2 (D2 probe) | `test_a_kept_intent_never_deletes_a_later_write` (`test_cluster_parity_parts.cc:389`) reworked as r96 probe (b) on a closed node. The leave fails at `settings`: DELETE answers 204, the tombstone stays. A PUT while the seam still fails answers 503. Then the seam is cleared: a PUT runs `gone`, finishes the leave and creates; doc3 answers 200 and keeps answering 200 after a restart (finish and reconcile); doc1 answers 404 | a liveness failure, not a lost write: `Server::record` answering as today on a closed node. The leave dropped every shard before `settings`, so the PUT reaches `found`, which refuses the tombstone (503, M1 `unfenced` at two crashes never loses); no request meets the tombstone, so nothing finishes the leave and doc3 stays 503 until a restart. The safety fails-without is X3's row |
| A2 (X3) | a two-shard index on a closed node, the leave failing at the first `shard`. A write routed to each shard answers 503 while the seam fails. After it is cleared, each write is acknowledged into a new incarnation (new groups, checked on the markers). After a restart both documents read 200, the old groups' files are gone, and no intent is left | the safety fails-without (M1 `F2`, `unfenced` at one failure and one crash): with `Server::record` answering as today on a closed node, the write to key 0 answers 503 (`found`), the write to key 1 is acknowledged into the old G2, and the restart's finish drops it: its document is 404 |
| A2 (restart) | `test_a_delete_killed_at_each_step_is_whole_after_a_restart` (`test_index_delete_node.cc:1106`) over `committed`, `intent`, `shard`, `settings`, `forgotten`, `removed`, `acking` on a closed node. After the restart, before any HTTP request, the test reads the record through the node's own root (`IndexRecords::read_index`) until it is absent, within 10 s, and finds no intent. Then a second DELETE answers 404, and a PUT survives a second restart | the start without `reconcile` (`manager.cc:1237`): the tombstone stays, since only a request would meet it, and the root read times out (M1 `F3`, `noreconcile`). The old mutant, `drop_record` kept in `finish`, is not caught: on one node nothing tells its erase from the ack (M1 `droprec`; the review's P4) |
| A2 (one suite, two fixtures) | `test_index_delete_node.cc`'s cases run under both `in_node(..., open=false)` and `open=true` (`:1201`). A case that needs one mode to pass is a finding | (none: a parity harness) |
| A2 / D8 | the first token under load: writers, creates and deletes run across `token create`, 50 times, under TSan and ASan. Every answer is 2xx, 404, or 503 with Retry-After, and no acknowledged write is lost. It replaces the swap tests (`test_index_delete_node.cc:543`, `:645`, `:681`, `:712`) | the remake with the swap deleted (`open_port` destroying and remaking the node, no `swap` lock): TSan or ASan reports the request's `Node*` read against the destruction |
| A2 (F1, D10) | the foreign save's test in the class table, on both fixtures | `place` as at `shard_map.cc:789-800` (M1 `F1`, `placed`) |
| A3 | the grep gate above as a ctest; `docs/mechanisms/index-delete.md` rewritten: one delete, node-local's guarantees and Q1's ruling stated | (none: a gate) |
| A3 (node-local) | `.`-path cases: a crash at each step resumes once (M1 `local`, 0 failures); a first pin past the bound drops nothing and leaves no intent (`test_a_failure_before_the_drop_leaves_no_intent`, `:1183`, on a `.` path) | removing the start's gate claim: a write lands before the finish and is lost |
| A4 | `campaign verify one-delete --for A4`: the `cluster` check at 3 and 5 nodes, and the `^cluster_` suite | (none) |
| A5 | CI green at the landed commit | (none) |
| M2 (D2's cost) | a closed node's PUT p50 and p99, plain and schema-changing, before and after, under `quiet strict` with an A/A (the B50 method) | (none: a measurement; a loss beyond A/A noise adds D2's fast path) |

## Open questions

**Q1 (lead, maybe owner): node-local failure residue.** A node-local delete that fails past its first drop keeps its
intent and releases its gate. A write acknowledged afterwards can then be dropped by the next start (M1 `local`, one
failure). It needs a local fault mid-delete of a `.`-path index, and master has the same shape. The options:
- (a) A hunt row, as the diagnosis proposes (3.3), with the probe adapted to a `.` path.
- (b) A pool-side fence for `.` paths: a write or create on a path with a kept intent answers 503 until a retry DELETE
  or the start finishes it. This is round 98's F1 and F2 for node-local paths only, about 40 lines plus tests.
- (c) Treat a failure past the drop as fatal: the process stops, and the start finishes the intent under its claim.

Recommendation: (a). The trigger is an I/O fault on the node's own disk, (b) brings back a second fence mechanism for
a corner, and (c) turns one index's fault into an outage. A3's "the same guarantees" is read here as no regression
from master, stated in the mechanism note. If the lead reads it as the tombstone's guarantee, (b).

**Q2 (owner, user-visible): a document DELETE creates its index** (hunt.md:694). `delete_document_view` resolves
with `creates = true` and opens `DB_CREATE_OR_OPEN | DB_WRITABLE` (`search_views.cc:945-965`).
Master opened with the same flags before cluster (Xapiand:718d47b2c), and v0.4.0 opened with `DB_WRITABLE | DB_SPAWN`,
"automatically creates the database if it doesn't exist" (v0.4.0 `src/database_utils.h:149`, `client_http.cc:829`).
Cluster adds a placement on top: the five shards are founded.
- (a) Keep the behavior; it matches v0.4.0 (D196 parity).
- (b) Answer 404 with nothing created: resolve without `creates` and open with `DB_OPEN | DB_WRITABLE`.

Recommendation: (b), because a delete with a side effect is surprising, and in a cluster it costs a placement per
mistyped index. It is a user-visible change, so it is the owner's call. It is outside this quest's files and
mechanism, so whichever way it goes, it lands as its own small change or hunt fix, not in one-delete.

**Q3 (lead, D202): whether the closed mode survives.** After this quest, `closed` means only three things:
- no port before the first token;
- schemas in the shards' metadata, moved at the token;
- a resolve from local settings.

One-schema-home (diagnosis step 3) would delete the last two. Moving schemas later is a one-time move at start with
code that exists (`move_schemas`). It reads today's format and needs no reindex, so it is additive under D202's
surface 1. Recommendation: one-schema-home after the release, its measurement first (diagnosis 3.5), unless that
measurement or a format change says otherwise.

**Q4 (lead): the file set.** At Xapiand:646f3f0d3 the set gained `src/cluster/server.*`, `shard_map.cc`,
`shard_map_view.h` and the three docs. It still lacks:
- `src/cluster/membership_root.h` (`RootRead::Outcome::closed`, D2; `RootRecords::drop_index`, N1) and
  `membership_root.cc` (`Group::drop_index` and `RootRecords::drop_index`, N1);
- `src/cluster/shard_map.h` (`ShardMap::drop_index`, N1) and `src/cluster/rpc_methods.h` (`Op::drop`, N1);
- `tests/CMakeLists.txt` (the grep gate);
- `src/cluster/membership_node.*`, only if T1 finds the sweep does not re-record a changed peer (D8).

D10 (F1's fix) needs no file outside the set: it is in `shard_map.cc` and `shard_map_view.h`, and
`src/database/schemas_lru.*` (request-deadline's set) stays untouched. `src/server/search_views.cc` needs no change
for this design, only for Q2.

**Q5 (owner, user-visible): a closed node's status codes change** (the review's N5). They are this design's outcome,
listed here for the owner, not decided here:

| Request on a closed node | Round 97 (master) | After this quest |
|---|---|---|
| DELETE of an index whose drop passes the request's deadline | 504, the delete finishing detached | 204: the tombstone's commit decided it; the leave finishes after |
| DELETE of an index whose finish fails past the first drop | 500, the `index.` intent kept | 204, the leave logged; the tombstone keeps the path fenced |
| a write (PUT, POST, PATCH, document DELETE, COMMIT) while a failed or slow leave is pending | served, into what is left (X3) | 503 with Retry-After until the leave ends (`pass_gates`) |
| a foreign schema's save or `--restore` into that index | served into the old incarnation (F1) | 503 (D10) |

An open cluster's DELETE and view writes answer this way today. Node-local (`.`) paths keep master's codes (D6). Options: (a) accept them as
the quest's outcome and state them in `docs/mechanisms/index-delete.md` when T1 rewrites it; (b) keep 500 for a
closed node's DELETE whose own leave fails, which answers an applied delete as an error. Recommendation: (a).

## Steps (T1)

1. **The port opens in place (D1, D8).** `Node::listen()`, `open_port` on it, the swap machinery deleted, and the
   first-token-under-load test. Lands alone: the delete is unchanged.
2. **The own delete through the tombstone (D2, D3, D4, D7, D9, D10).** D10 first, with the foreign save's test on
   both fixtures (it lands alone; the open fixture shows whether an open cluster has the same gap today). Then root
   reads on the own root, `ClusterSchemas` by identity, `run` with one branch, the A2 tests and M2. D9 (a) and (b)
   are the first jobs after D10.
3. **Node-local and the deletions (D5, D6, A3).** The local delete inline, the intent format, the table above, the
   grep gate, and the mechanism note rewritten.

## Risks

- D2's per-write root read on a closed node (M2 decides).
- A memberless record (D9 b): an empty tombstone erases the record.
- An index on disk with no record would read absent and answer 404 with its files kept. None reaches a request:
  `register_indexes` (`pool.cc:1964`) records every live non-local replica before the start serves
  (`manager.cc:1235-1238`, before `make_servers`).
- A leave stuck on a local fault keeps its path answering 503 until it is fixed or the node restarts, as an open
  cluster's holder does today.
