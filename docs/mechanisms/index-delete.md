> Status: CURRENT (quest index-delete). `DatabasePool::drop` in `src/database/pool.cc`,
> `ShardGroups::delete_group` in `src/database/shard_group.cc`, `delete_database_view` in
> `src/server/search_views.cc`. Journal: `docs/mechanisms/host-delete.md` (`Host::delete_group`).
> Tests: `tests/test_index_delete.cc`, `tests/test_index_delete_http.py` (a live node).

# Deleting an index (how it works)

`DELETE /<index>/` deletes each of the index's shards with `DatabasePool::drop`, then the index's
settings documents in `.xapiand/indexes`, and answers `204`. A missing index answers `404`. A later
`PUT` at the same path creates a new index: a new uuid, so a new group, and nothing of the old one
left to replay into it.

## One shard's drop

```
 drop(key):  pin ─▶ drops_[key] = group ─▶ hand the pin back (replace close) ─▶ pin again
 the close:  holders drain ─▶ commit ─▶ group closes (checkpoint, closed in the journal) ─▶ index closes
 the open:   resolve(key) finds drops_[key] ─▶ move <key>/strata to <journal>.deleted/<group>
             ─▶ Host::delete_group ─▶ remove the moved files ─▶ rmdir <key> if empty ─▶ index_not_created
```

The drop hands its pin back as a fenced holder does (`catalog::reopen`): new pins wait, the other
holders finish and unpin, and the catalog closes the index. Its next open runs the host's `resolve`
before anything opens the key's files, and that is where the deletion runs: the slot is `opening`, so
no pin can reach the old index, and the close has released its directory lock. The drop's own pin is
that open (or waits on it) and gets `index_not_created`: the drop is done. A request that wanted the
index meanwhile gets the open's outcome: not found, or a new index when it asked to create one.

A pin that finds the index open again met no close (the slot was waking or replacing), so the drop
hands it back once more; the drop's entry tells the two apart, since the open that deletes takes it.

## The atomic step

Moving the index's `strata` directory out of its path (one `rename`, then both directories synced)
is the deletion's point of no return:

| Killed at | On disk | The next start |
|---|---|---|
| `begin`, `closed` | the index whole, its group closed | serves it; the client's retry deletes it |
| `moved` | the files in `<journal>.deleted/<group>`, the group closed | deletes the group, removes the files |
| `group deleted` | the files there, no group | removes the files |
| `files removed`, `removed` | nothing of it | nothing |

`set_journal` finishes every entry of `<journal>.deleted` before the first open, so a crash past the
move never leaves the group in the journal. The group goes before the files, so no start meets a
closed group without its index directory's files in hand, and an index whose group is gone is never
at its path (an index there whose journal lacks its group refuses to open, `refuse_without_journal`).
A group still open in the journal (its close failed) keeps its files until a later start finds it
closed.

The moved files are named by the group (`{:016x}`), which is the uuid's first 8 bytes: the next
start needs nothing else to delete the group.

## Nested indexes and shards

Only `<key>/strata` moves. `<key>` itself is removed when it is empty afterwards, and so is the
directory above a shard key (`<index>/.__N`): a nested index (`twitter/user` under `twitter`) keeps
both. Deleting `twitter` never touches `twitter/user`.

## The view

The shards go first, then the settings documents (the index's, and each shard's when there are
several): a `DELETE` retried after a crash between them resolves the shards from the settings,
finds them gone, and removes the settings. `.xapiand` and its indexes are refused (`400`), and so is
an index with a shard on another node. The settings documents are deleted whatever their version.

Last, the view forgets what the process caches of the index: its settings (`invalidate_settings`)
and its schemas (`SchemasLRU::forget`: the local schema at `<index>/` and the default foreign one at
`.xapiand/indexes/<index>`, which the settings document held). A new index at the path then loads
its own schema. Without the forget, the cached schema outlives the settings document: a new field
rewrites the schema and finds it gone (a version conflict that reloads it), but a document that
reuses a field name meets the deleted index's type (`{"user": 7}` refused as text).

## Limits

- The index's directory must be on the journal's volume: `rename` across volumes (`EXDEV`) refuses
  the delete, with nothing changed.
- A pool without a journal, or with another IO (`set_index_io`, tests), refuses a drop.
- The index's name stays in the name index until the next start; a search that names it skips the
  missing index, as it skips any.

## Fix round 1 design (pending the design check)

The correctness review (`.campaign/xapiand/reviews/index-delete-correctness.md`) found the DELETE
not whole: writers interleave with it (F2), a crash between the drops and the settings delete
leaves half (F3), and a load in flight re-caches what it forgot (F4). One routine,
`delete_index(path)` in `src/database/index_delete.cc`, is the whole DELETE; the view and the
startup recovery both run it. It uses three mechanisms.

### The index gate (F2): one per index path, in `DatabasePool`

A write to an index holds the gate shared from before its resolve (settings read or saved) to the
end of its request. `delete_index` holds it exclusive from before its resolve to after its forget.
A waiting delete stops new writers, so writers cannot starve it. Reads take no gate: their caches
are fenced by the epoch below.

| State \ event | write begins | write ends | delete begins | delete ends |
|---|---|---|---|---|
| free (no entry) | writing(1) | (none) | deleting | (none) |
| writing(n) | writing(n+1) | n=1: free; else writing(n-1) | draining(n) | (none) |
| draining(n) | waits; runs at free | n=1: deleting; else draining(n-1) | waits behind it | (none) |
| deleting | waits; runs at free | (none) | waits | free; the waiters run in order |

- Held by: the view's resolve helper for `query_field.writable` (the hold lives in the `Request`),
  RESTORE, and a Lua write; `delete_index` itself. `.xapiand/*` paths take no gate.
- A writer that waited resolves after the delete ends, so it sees no settings and makes a new
  index: it never writes with settings read before the delete.
- The state is an entry in a map under a mutex, with a `task::event` per waiter; an entry goes
  when it is free.

### The delete intent (F3): durable, in `<journal>.deleted`

| Step of `delete_index` | On disk after it | A start that finds it |
|---|---|---|
| 1. write `index.<hex path>` (synced) | the intent; the index whole | runs `delete_index(path)` |
| 2. drop each shard (the pool's six steps) | the intent; some shards gone | runs it: the dropped shards are not found, the rest drop |
| 3. delete the settings documents (any version) | the intent; no index, no settings | runs it: all not found |
| 4. bump the epoch, forget the caches | (memory only) | (nothing) |
| 5. remove the intent (synced) | nothing | nothing |

- The start runs every intent before READY (`setup_node_task`, before `set_ready_impl`), so no
  request sees half an index. Running it again is idempotent: each step treats not found as done.
- `finish_drops` (the pool's six steps) still runs first, in `set_journal`.
- The crash sweep kills at steps 1, 2 (between two shards), 3 and 5, restarts, and expects no
  documents, no settings, a `{"user": 7}` recreate typed anew, and no intent left.

### The cache epoch (F4): one counter, read by every cache an index delete clears

| Event | Epoch | The schema cache (`SchemasLRU`) | The settings cache (`IndexResolverLRU`) |
|---|---|---|---|
| a load starts its read | read into the load | | |
| a load inserts | compared under the cache's mutex | inserts only if unchanged | inserts only if unchanged |
| `delete_index` step 4 | bumped, then the caches forget | `forget(path)` | `invalidate_settings(path)` |
| a lookup | | answers what is cached | answers what is cached |

- One bump suffices: a load that read before the bump and inserts after it is refused, one that
  inserts before it is erased by the forget that follows, and one that reads after it reads after
  the settings delete.
- A global counter, not one per key: a delete is rare, a refused insert costs one reload, and it
  needs no per-key map with its own aging. This differs from the lead's per-key ruling; the design
  check decides.
- The loads it covers: `load_metadata`, `load_foreign`, the non-flight metadata read in `_update`,
  and the resolver's `load_and_publish`. A schema save (`SchemasLRU::set`) runs inside a write's
  gate hold, so a delete never overlaps it.

### The reserved segment (F1)

`strata` past the first segment of an index path is the engine's own directory of an index.
`index_path::nested_engine_dir(path)` (one predicate) answers it; the walk's `listable`
(name_index.cc) uses it to not list, and a create refuses it (`400`): the view's resolve helper for
a write, and the pool's `resolve` on create as the backstop for every other creator.
