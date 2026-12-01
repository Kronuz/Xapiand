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
