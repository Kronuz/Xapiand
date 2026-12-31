> Status: CURRENT (quests index-delete, one-delete). `DatabasePool::drop_local` in `src/database/pool.cc`,
> `ShardGroups::delete_group` in `src/database/shard_group.cc`, `delete_database_view` in
> `src/server/search_views.cc`, `index_delete::run` and `IndexGates` in `src/database/index_delete.cc`, a create's
> place in `XapiandManager::resolve_index_endpoints_impl` (`src/manager.cc`). Journal:
> `docs/mechanisms/host-delete.md` (`Host::delete_group`).
> Tests: `tests/test_index_delete.cc`, `tests/test_index_delete_node.cc`, `tests/test_index_delete_http.py`.

# Deleting an index (how it works)

`DELETE /<index>/` of a recorded index commits a tombstone on the index's root record and answers `204`; each
holder then drops its replicas with `DatabasePool::drop_local`, deletes the index's settings documents in
`.xapiand/indexes`, and acks. A cluster of one deletes the same way, through its own root, whether its cluster port
is open or closed: there is one delete path for a recorded index. A node-local index (`.`-paths) has no record and
is deleted whole on its node under its gate (below). A missing index answers `404`. A later `PUT` at the same path
creates a new index: a new uuid, so a new group, and nothing of the old one left to replay into it.

## One shard's drop

```
 drop(key):  pin ─▶ drops_[key] = group ─▶ hand the pin back (replace close) ─▶ pin again
 the close:  holders drain ─▶ commit ─▶ group closes (checkpoint, closed in the journal) ─▶ index closes
 the open:   resolve(key) finds drops_[key] ─▶ put dropping (replica list) ─▶ tombstone <key>/group
             ─▶ move <key>/strata to <journal>.deleted/<group> ─▶ Host::delete_group ─▶ remove the moved files
             ─▶ remove the tombstone, rmdir <key> if empty ─▶ erase (replica list) ─▶ index_not_created
```

The drop hands its pin back as a fenced holder does (`catalog::reopen`): new pins wait, the other
holders finish and unpin, and the catalog closes the index. Its next open runs the host's `resolve`
before anything opens the key's files, and that is where the deletion runs: the slot is `opening`, so
no pin can reach the old index, and the close has released its directory lock. The drop's own pin is
that open (or waits on it) and gets `index_not_created`: the drop is done. A request that wanted the
index meanwhile gets the open's outcome: not found, or a new index when it asked to create one.

A pin that finds the index open again met no close (the slot was waking or replacing), so the drop
hands it back once more; the drop's entry tells the two apart, since the open that deletes takes it.

### In a cluster: a tombstone, then each holder's leave

Every recorded index's delete is a committed intent (`index_delete::run`; its lifecycle table is in
docs/design/shard-group-host/routed-write.md, "The cluster delete", and a cluster of one's in
docs/design/one-delete.md):

1. The node that receives the DELETE reads the record at the root's leader and replaces its attributes, at the
   stamp it read, with a tombstone naming every member of every shard (`src/cluster/tombstone.h`). That one root
   write is the delete: a root that does not answer fails it with `503` before anything is dropped anywhere.
2. From then on every node answers the index as deleted (`pass_gates`: a read is not found; a write asks the
   holders, waits for their answers, and answers `503` while the tombstone stays), patterns skip it, and the root
   refuses to create it again.
3. Each holder leaves: it reads the tombstone, takes its own remove gate, writes a `leave.` intent, drops the
   replicas of the record's shards, deletes its settings documents and caches, removes the intent, acks with a
   compare-and-set at the stamp, and releases the gate. The last ack erases the record. The coordinator asks every
   holder that is up at once (a relayed DELETE, 5 s each), its own leave inline, and answers `204` after them;
   it holds no gate while it asks.
4. A holder that was down leaves at its next start (`index_delete::reconcile`, the root's `tombstones` op), and
   one that meets the tombstone in a request leaves then. A start finishes a `leave.` intent's local steps only;
   the record is the root's. The start retries each second for 30 s while the root does not answer, and the
   cluster server's stop ends the retries at once (`Server::stopping()`, requested by the `Server::stop()` that
   stops the node and its reachability probe). A cluster of one is its tombstones' only holder: its start leaves
   each one it finds, so a restart mid-delete completes it once.

A holder's leave acks under its gate, so a create or a second leave that waited at that gate meets no tombstone
naming this node (R6): the last ack erased the record, or the tombstone names only the holders still to leave. A
second leave then acks nothing. A create places first and writes after: its resolve
(`resolve_index_endpoints_impl`) asks the root to place the index before it stores the index's settings document or
follows a record, and a refused place (`deleted` for a tombstone, 503) has written nothing on this node. After the
erase the place records a new index, and the create writes it whole: settings, shards and documents. No settings
document outlives its record (tests/test_index_delete_node.cc, `test_a_create_the_tombstone_refuses_writes_nothing`).

#### Refusals before the place

A request that its settings refuse is neither recorded nor saved. One step makes the refusals: `apply_settings` in
src/index_resolver_lru.cc applies a request's `_settings` and `_strict` to an index's current settings, and writes
nothing. The writable resolve (`resolve_index_settings`) runs it before it saves anything. A clustered writable
resolve (`resolve_index_endpoints_impl`) runs it first, through `requested_settings`, before the place and before
`follow_record`. That run checks against the record when the root names one, as a loaded index of the record's count,
and against this node's settings otherwise. It runs again against a record that a concurrent create placed first.
After that, the writable resolve refuses nothing new: the follow makes this node's settings the ones the record has.

| Refusal | Answer | Where it runs (both runs: the check before the place and the writable resolve) |
|---|---|---|
| `_strict` not a boolean | 400 | `request_settings`, at both runs |
| `number_of_shards` not an integer, 0 or over 9999 | 400 | `apply_settings`, at both runs |
| `number_of_replicas` not a number, or over 9998 | 400 | `apply_settings`, at both runs |
| strict, `number_of_shards` missing, index not loaded | 412 | `apply_settings`, writable: at the check before the place |
| strict, `number_of_replicas` missing, index not loaded | 412 | `apply_settings`, writable: at the check before the place |
| strict, no `_settings`, index not loaded | 412 | `apply_settings`, writable: at the check before the place |
| a `number_of_shards` other than the loaded or recorded index's | 400 | `apply_settings`, at the check before the place (a recorded index: against the record) |
| settings for a `.xapiand/...` index | 400 | `resolve_index_settings`; a node-local index is never placed |
| a relayed write (it names a group) at an index the root's record lacks | 503 | `resolve_index_endpoints_impl`, before the check: its `relayed` bit, set by the view's relay path only |

Failures that are not settings refusals come after the place: a settings save that fails, and a refusal of the
request's schema (a strict index's untyped field answers 412). Each leaves the record and this node's settings,
and the next writable resolve follows them.

tests/test_index_delete_node.cc, `test_a_refused_create_is_neither_recorded_nor_saved`, sends one create per
refusal and reads back 404 for both its DELETE and its settings document.

A second DELETE that finds the tombstone asks its holders again and answers `404`. The node's own indexes
(`.`-paths, `.xapiand/...` among them) and a pool with no cluster server have no record: their delete runs whole on
this node under its gate, as below, with the same `leave.` intent a holder writes.

### What a DELETE and a write answer

| Case | Recorded index (any cluster, one node included) | Node-local index (`.`-path) |
|---|---|---|
| DELETE, the tombstone committed | `204`; each holder's leave runs inline (5 s each), a leave not done by then is logged and finished by the next request that meets the tombstone or the next start | (no tombstone) |
| DELETE whose own drop is held past the request's budget | `204` after the leave ends: the tombstone decided it | `503` if the first pin did not return (nothing dropped); else the request waits for the drop |
| DELETE whose drop fails past its first replica | `204`, the leave logged; the tombstone keeps the path fenced | `500`, the intent kept, the gate released |
| DELETE, the root does not answer | `503`, nothing touched | (no root read) |
| a write (PUT, POST, PATCH, document DELETE, COMMIT) while a leave is pending | `503` with Retry-After until the tombstone is gone (`pass_gates`) | waits at the gate |
| a foreign schema's save or `--restore` into the index while a leave is pending | `503` while the tombstone stands (a save that waited at this node's gate meets it only while another holder's leave is pending): the placement answers `deleted` for a tombstoned record (`ShardMap::place`), before the create writes anything here | waits at the gate (a save); `--restore` takes no gate |

### The root read's states

Every root read through `cluster::Server` (`read`, `record`, `replace_attributes`, `tombstones`) answers one of
three states, and no caller infers one from another. Whether the root can be read is decided in one place, from one
atomic state (shard-groups.md, "The root view"): `Server::Impl::root()` answers the open node, this node's own root
(a cluster of one whose port is closed), or unknown, with no lock; the node lives from the server's start to its
`unbind`. A closed node reads its own root as an open node reads the leader's: the same records, the same
tombstones. These reads, the pool's `IndexRecords` (`record_index`, `read_index`, `index_paths`, `place_index`) and
`serving()` all go through it; only `shards` answers a closed node's `IndexShards::Outcome::closed` (local settings,
no fan-out) until the schema has one home. Closed is the server's identity (node 1 with no `open` marker, `Server::closed`); its
own root is readable from the node's start until `Server::unbind`, after the HTTP drain, so a request admitted
before the stop (a write, a create, a DELETE) completes there. An open node's root closes at `Server::quiesce`: its
reads answer unknown from then on. A delete's or a start's leave that ends unanswered (engine::Error, which is no
std::exception) is logged and left to the next start or request: the DELETE whose tombstone committed answers 204.

| State | When | `run` (DELETE) | `leave` | write gate (`pass_gates`) | schemas (`ClusterSchemas::read`) | `shards`: resolve, fan-out |
|---|---|---|---|---|---|---|
| present | the root's record (from the cache for `record` and `shards`) | tombstone at its stamp | drops if named | a tombstone: deleted, or 503 for a write | the record's schema | the record's shards |
| absent | no record at a root index (`shards`: or a tombstone) | 404, nothing touched | nothing | no tombstone | unknown | local settings (a create places it); no slot |
| unknown | no leader, no answer, a corrupt record, or `root()` unknown: no node (starting), an open node quiesced, a closed node unbound | 503 before any step; a tombstone answered unknown is read back (below) | 503; an ack answered unknown is read back | a write: 503; a read goes on | unknown; a save answered unknown is read back | 503; a failed slot naming the index |

`replace_attributes` answers `unknown` and `tombstones` nullopt when `root()` is unknown. `cluster::open` (a search fans out) reads the identity too, so a stopped open node answers 503 rather
than its local shards. The pool's open of a shard reads the record itself (`IndexRecords::read_index`, whose unknown
refuses with 503).

### A root write answered unknown

A root write conditioned on a stamp whose answer is unknown (proposed, its outcome not read back) is read back within
its caller's deadline before the caller answers. The write is a compare-and-set at the stamp read and versions only
grow, so a second send applies only if the first did not, and a read at the leader after it sees the first if it
committed. Each write is sent at most twice, and a send after the first never past its deadline
(`index_delete::send_root_write`); a second unknown answers 503 with the outcome-unknown text.

| Write | The read finds | Answer |
|---|---|---|
| the delete's tombstone (`run`) | a tombstone, no record, or a record of another group (erased and made anew, which only a delete does) | 204: deleted, by this delete or a concurrent one |
| | the record at the stamp sent, no tombstone | sent once more at that stamp |
| | the same group at a newer version, no tombstone | sent at the new stamp, as a conflict is |
| the leave's ack (`leave`) | a tombstone no longer naming this node, or no record | the ack made: the leave answers it left |
| | the tombstone still naming this node | the drop and the ack again, at the stamp read |
| the schema save (`SchemasLRU::record_schema`) | the bytes sent, at a newer version of the record's group | the save made |
| | the record at the stamp sent | sent once more at that stamp |
| | another stamp | a conflict: the caller reads the schema again |
| any | no answer (the deadline) | 503, the outcome unknown |

The delete reads a tombstone answered `conflict` the same way: the root answers conflict for a placed write whose
read found the record moved, which may be that write's own commit, so after any tombstone sent a tombstone, no record
or a record of another group answers 204. Two racing deletes may then both answer 204: DELETE is idempotent (RFC 9110,
9.2.2). `move_schema`
(src/cluster/server.cc) answers an unknown save as a refusal; it is background work its caller retries, and keeps
that. The seam `index_delete::fault` answers a send unknown, after sending it (`committed`) or unsent (`lost`); unset
by a test, it is the process's switch `XAPIAND_ROOT_WRITE_FAULT`, each tombstone's first send, which the parity
delete cases run under (tests/test_index_delete_node.cc drives each site).

## The decision and the atomic step

The drop's `dropping` entry in the replica list (`<journal>.replicas`, docs/design/shard-group-host/start-store.md,
L3 and L8) is durable first, so a start finds the drop without listing a directory. The tombstone (the marker's state `dropped`, D3 in `docs/design/shard-group-host.md`) decides the drop: from it
on, the index never opens again, and a start finishes the drop. Moving the index's `strata` directory out of its
path (one `rename`, then both directories synced) is the one atomic step on the files. A path on another volume
than `<journal>.deleted` is refused before the entry.

| Killed at | On disk | The next start |
|---|---|---|
| `begin`, `closed` | the index whole, its group closed; maybe `dropping` | serves it; `dropping` with a live marker turns `live`; the client's retry deletes it |
| `tombstoned` | `dropping`, the tombstone, the files at the path | moves the files, deletes the group and the files, the tombstone, then the entry |
| `moved` | `dropping`, the tombstone, the files in `<journal>.deleted/<group>` | deletes the group and the files, the tombstone, then the entry |
| `group deleted` | the files there, no group | removes the files, the tombstone, then the entry |
| `files removed` | `dropping`, the tombstone | removes the tombstone, then the entry |
| `removed` | `dropping` unless a later batch wrote its `erase` | `erase` (no marker) |

`set_groups` reads the list before the first open (`start_replicas`, L4): each `dropping` entry is checked
against its marker. A tombstone naming its group is finished as the table says (`finish_tombstoned`); a live marker
there means the tombstone never became durable: the index is whole and the entry turns `live`; no marker, or
another group's, erases the entry. The erase goes after the marker and the empty directories, unwaited: a crash
that loses it leaves `dropping` with no marker, which the next start erases. The group goes before the files, so no start meets a closed group without its index
directory's files in hand, and an index whose group is gone is never at its path (an index there whose journal
lacks its group refuses to open, `refuse_without_journal`). A group still open in the journal (its close failed)
keeps its files, its tombstone and its `dropping` entry until a later start finds it closed.

A client's retried drop after such a start finds no index (`not_found`), as after a drop that ended.

The moved files are named by the group (`{:016x}`), which is the uuid's first 8 bytes: the next
start needs nothing else to delete the group.

This is the local half of the start reconcile's tombstone row (D8): the tombstone is removed with the files,
without the root's scan, and no ack is sent; the scan, pending leaves and acks come with D7.

## Nested indexes and shards

Only `<key>/strata` moves. `<key>` itself is removed when it is empty afterwards, and so is the
directory above a shard key (`<index>/.__N`): a nested index (`twitter/user` under `twitter`) keeps
both. Deleting `twitter` never touches `twitter/user`.

## The view

`delete_database_view` refuses `.xapiand` and its indexes (`400`) and runs `index_delete::run`
(below), or the tombstone and the holders' leaves in a cluster (above). After the shards, it deletes
the settings documents (the index's, and each shard's when there are several) whatever their
version, then forgets what the process caches of the index: its settings (`invalidate_settings`)
and its schemas (`SchemasLRU::forget`: the local schema at `<index>/` and the default foreign one at
`.xapiand/indexes/<index>`, which the settings document held). Without the forget, a document that
reuses a field name would meet the deleted index's type (`{"user": 7}` refused as text).

## The whole DELETE

`index_delete::run(path)` (`src/database/index_delete.cc`) is the whole DELETE; the view calls it, and
a start finishes a pending one with `index_delete::finish`. Three mechanisms make it whole.

### The index gate: one per index path, in `DatabasePool::gates()`

Every creator holds the gate of each index it creates or writes, shared, for the whole write; a
delete holds it exclusive from before its resolve to after its forget.

- A request's own indexes: the view's resolve helper takes their gates for a writable resolve and
  for COMMIT, in path order, and the `Request` keeps them to its end (`write`).
- A foreign schema's index, learned mid-request from the schema: `save_shared`, and `load_shared`
  when it may create, hold its gate for the call (`foreign_gate` in schemas_lru.cc).
- A read holds nothing: it waits only while a delete holds or awaits its path (`pass`), which costs
  one atomic load when no delete runs. A read opens (`DB_OPEN`): it never creates an index, HEAD
  and CHECK included (D185 in PLAN.md).

| State \ event | write begins | entered write begins | write ends | delete begins | delete ends |
|---|---|---|---|---|---|
| free (no entry) | writing(1) | writing(1) | (none) | deleting | (none) |
| writing(n) | writing(n+1) | writing(n+1) | n=1: free; else writing(n-1) | draining(n) | (none) |
| draining(n) | waits; runs at free | draining(n+1) | n=1: deleting; else draining(n-1) | waits behind it | (none) |
| deleting | waits; runs at free | waits; runs at free | (none) | waits | free; the waiters retry |

The order, so no cycle of waits closes. A waiting delete stops new writes (writes cannot starve it),
so a write that waits while it holds another gate is an edge of a possible cycle:

- A request takes its own gates sorted by path, before it holds any other.
- A foreign index's gate is taken after the request's own (`held`). A path after it (`fs` > `fa`)
  keeps the order, so it is a plain `write`: it waits its turn behind a waiting delete.
- A path at or before it, or one inside another foreign call (the chain's gates are not known), is
  `enter`ed: it waits only while a delete *holds* the path, never behind one that awaits it. A
  holding delete waits on no gate (its drains wait for shard holders, which hold or await no gate),
  so a wait on one ends no cycle. The cost: such a write may join a draining delete's writers.

Backstop: the pool's `resolve` with create refuses a path whose gate a delete holds
(`not_available`, "is being deleted"), so a creator that took no gate meets an error, never a new
index under the delete.

- An entry exists only while its path is held or awaited (`IndexGates::size()`).
- A writer that waited resolves after the delete ends, so it sees no settings and makes a new index:
  it never writes with settings read before the delete.
- `.xapiand` and the paths under it (`index_path::internal`) take no gate.

### The delete intent: durable, in `<journal>.deleted`

| Step of `run` | On disk after it | A start that finds it |
|---|---|---|
| write `leave.<fnv64 of path>` (path, each shard key with its live group; sealed, synced) | the intent; the index whole | finishes it |
| drop each shard (the pool's six steps; step `shard` after each) | the intent; some shards gone | finishes it: a dropped shard is not found |
| delete the settings documents (any version) | the intent; no index, no settings | finishes it: all not found |
| forget the caches (below) | (memory only) | (nothing) |
| remove the intent (synced) | nothing | nothing |

The intent names exactly what it deletes: each shard key with the group of its live marker when the
intent is written, under the gate (`DatabasePool::live_group`), one `<key>\t<group hex>` line each. A
key with no live group (an open in flight, a shard never created) is not named: the delete's own pin
waits for that open and drops what it made, and a resume never touches the key. A resume drops a
key's replica only when it holds the named group (`drop_local`'s `only_group`); a key holding
another live group means the index was created again after the intent, and it stays. A leave's intent
names the record's groups the same way. No intent touches the root's record: a recorded index's record
goes with its tombstone's last ack, never with a local step.

| A kept intent's key, at the resume | The resume |
|---|---|
| holds the named group | drops it |
| holds no live group | nothing: dropped already |
| holds another live group | nothing: created again after the intent |

A key line with no group, or an intent of another kind (the `index.` intents of earlier versions), is refused as a
torn intent is (below): the group is what keeps a resume from deleting an index created after it.

The intent is written as strata's files are, through completion's `PosixIO` with
`posix_io_options()`, so it follows the flush mode (`--full-flush-ordering`, D177): its bytes go to
`<name>.tmp`, then `order_files_and_directory` orders them before the name (a full flush of the file
under the switch, an ordering barrier by default on macOS, `fsync` elsewhere), the rename publishes
it, and a second ordering point puts the name before the delete's first drop. Its removal, and the
directory's creation, sync the directory through the same IO.

The intent's last line is its seal, `crc32c <8 hex digits>`, the CRC-32C of the bytes before it. A
start refuses an intent that is not whole: one with no seal, a CRC that does not match, or an empty
line (a power cut that kept the rename without the bytes, or a torn write). It is treated as no
intent: one warning per start, no gate claimed, no delete resumed from it, and the file left as it is
(a later delete of the same path replaces it). The warning names the file, the index path its first
line holds when the tear left it, and the remedy.

An intent written before the seal existed is refused the same way. A delete in flight across the
upgrade (a node stopped or crashed mid-delete, then upgraded) therefore leaves its index
half-deleted: a shard caught mid-move is finished by `finish_drops`, but the shards not yet dropped
and the settings documents stay, and the index serves what is left. A torn intent under the plain
mode on storage without a real barrier can leave the same state. The remedy is to delete the index
again: every step takes "not found" as done.

### A node-local delete: bounded until the drop begins, then inline

A node-local index's delete (`index_delete::run` on a `.`-path, or with no cluster server) runs inline under its
gate, held exclusive to its end. Its first replica's pin (`DatabasePool::begin_drop`) ends by the request's deadline
or cancel, and then nothing is dropped: the intent goes and the request answers 503. Once that pin returns, the
index is handed back marked `dropping`, so its next open deletes it: the drop is decided. The rest (that drop to its
end, each later replica, the settings documents, the caches, the intent) is unrequested work the request waits for.
A holder's leave runs the same steps under its own remove gate and acks the tombstone before it releases it.

| State \ event | first pin fails (deadline, cancel, any error) | first pin returns (or no replica) | the rest ends | the rest fails | a create at the path | the next start |
|---|---|---|---|---|---|---|
| pinning (the request holds the gate and its fresh intent) | intent removed, gate released: 503 (not_available), cancelled, else the error's answer (500) | begun | (none) | (none) | waits at the gate | (a crash) resumes the intent |
| begun (the request holds the gate) | (none) | (none) | gate released, intent removed: 204, or 404 when nothing was there | intent kept, caches forgotten, gate released: 500 | waits at the gate | (a crash) resumes the intent |
| kept (the intent on disk, the gate free) | (none) | (none) | (none) | (none) | a new index, a new group: no intent names it | resumes: drops the named groups only |

A failure once the drop has begun never answers 503, which says nothing was deleted. A failure before it drops
nothing and removes the intent the delete wrote, so only a drop that began leaves an intent past the gate. A retry
finds the index deleted (404), or deletes what the failed delete left (204), as every step takes "not found" as
done; the next start finishes a kept intent.

Node-local guarantees, as before this delete had one path: a write never lands between the delete's gate and its
end (the gate), a crash at any step resumes the delete once at the next start (the intent, claimed before anything
is served), and a resume never drops an index created after the intent (its groups). One residue stays, and only
here: a delete that fails past its first drop keeps its intent and releases its gate, so a write acknowledged into
a replica the failure left (same group) is dropped by the next start's resume. It needs an I/O fault on the node's
own disk mid-delete of a `.`-path; a recorded index has no such window, since its tombstone fences every write
until the leave ends (docs/design/one-delete.md, Q1).

`set_journal` runs in the manager's constructor, before the control loop and the node exist, so it
cannot run a delete (pins need the loop; the settings index needs the node). It claims each pending
delete's gate there, before anything is served, and posts `finish` to the control loop. Until it
ends, every request on that path waits at the gate, READY or not. A `finish` that fails logs, keeps
the intent for the next start, and releases the gate.

### The cache epochs

Each cache an index delete clears keeps an epoch: `SchemasLRU::forget` and
`IndexResolverLRU::invalidate_settings` bump it before they erase. A call reads the epoch before its
first read and inserts only if it is unchanged, compared under the cache's mutex (`SchemasLRU::slot`,
`IndexResolverLRU::store_settings`). A call that read before the bump caches nothing; one that
inserted before it is erased by the forget; one that reads after it reads after the settings delete.
One counter per cache, not per key: a delete is rare and a refused insert costs one reload.

### The reserved segment

`strata` past the first segment of an index path is the engine's own directory of the index above
it. `index_path::reserved` answers it: the view refuses a write to it (`400`, before its settings are saved), and the pool's `resolve` refuses
to create it, for every other creator.

## Limits

- The index's directory must be on the journal's volume: `rename` across volumes (`EXDEV`) refuses
  the delete, with nothing changed.
- A pool without a journal, or with another IO (`set_index_io`, tests), refuses a drop.
- A gate wait is not cancellable: a write waits for a delete of its index to end.
- An entered write (a foreign schema's save into an index before the request's own) may join a
  delete that awaits its index, so a steady stream of them delays that delete.
- A restore from the command line (`--restore`) takes no gate; into a tombstoned index it is refused by the
  placement (`503`).
- A node-local delete that fails past its first drop can lose a later write to the same group at the next start
  (above).
