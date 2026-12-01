# index-delete: journal

State: round 2 (fd972d0a3): local build and HTTP test running, then jobs
Quest: .campaign/xapiand/quests/index-delete.md (the lead's; never edit it)

## Doing

Round 2 at fd972d0a3 (+ master merge cbf76478c):
- Root cause of E2E 261201-000916-ed3966 (4 of 800 failed, 409): the view deleted the settings
  documents with `delete_document(id, 0)`; 0 expects a missing document (UNKNOWN_REVISION is
  "any"), so a live index's DELETE dropped its shards, then answered 409 and kept its settings
  (which hold its schema). Not open handles: the drop finished. Now UNKNOWN_REVISION.
- `SchemasLRU::forget(path)`: erases `<path>/` and `.xapiand/indexes/<path %2F>` from the schema
  and version caches; the view calls it after `invalidate_settings`.
- `tests/test_index_delete_http.py`: a live node, 21 writes, a search and a GET, 4 readers
  searching during the DELETE; 204, 404, nested kept, a new index has only its own fields.
- journal-durability.md no longer says DELETE answers 501.

## Next

1. Local: test_index_delete_http.py at the round-2 build; then jobs: A1 test + HTTP test,
   two --fails-without mutants (forget removed; version 0 back), docs E2E rerun.
2. "ready for review" once every criterion has its job.

## Blocked on

Nothing. msg-445 answered by the lead (file set widened; A2 job passed).

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | 261201-000849-45ada2 (ctest test_index_delete at 40853858367c: restart, kill -9 at all 6 steps + none, 121 checks) |
| A2 | 261201-000857-6fbde8 (passed: test_index_delete fails at a mutant without `host_->delete_group`, --fails-without, at 40853858367c) |
| A3 | 261201-000849-45ada2 (test_a_missing_index_is_not_found, test_deleting_a_parent_keeps_its_nested_index) |
| A4 | `site/src/content/docs/reference-guide/indexes/delete-api.md` (DELETE 204/404, recreate, nested; E2E blocks); E2E run 261201-000916-ed3966 pending |

Messages: msg-445 (mine to the lead, file set): answered, file set widened.

## Result

<pending>

## Rulings I made

- R1 The deletion runs in the catalog's next open of the key (host `resolve`), after a replace
  close (`catalog::reopen`): strata's catalog has no delete transition, and resolve is the one
  point every open of the key passes with the slot `opening` and the old index's directory lock
  released. No strata change.
- R2 The atomic step is one `rename` of `<key>/strata` into `<journal>.deleted/<group:016x>`; the
  group goes after it, the files last; `set_journal` finishes every entry left there before any
  open. Killed before the move the index is whole and an unanswered DELETE is retried by the
  client (all or nothing; the test retries it).
- R3 A drop refuses (errc::invalid, 400) across volumes (EXDEV), without a journal, and with a
  test IO (`set_index_io`).
- R4 The view answers 204 (as a document DELETE), drops every shard, then deletes the index's
  settings documents in `.xapiand/indexes` (and each shard's), then invalidates the resolver's
  cache; 404 when neither a shard nor a settings document was there. `.xapiand` is refused (400);
  a shard on another node is refused (400).
- R5 The name index keeps the deleted name until the next start: a search skips a missing index
  (handler.cc's not_found skip), so no name-index change.
- R7 The view deletes the settings documents at any version (UNKNOWN_REVISION): DELETE removes
  the index whatever was written to its settings.
- R8 `SchemasLRU::forget` erases the local key and the default foreign key only: a foreign schema
  the user named (`_foreign: other/doc`) is another index's document and stays valid. A schema
  load already in flight for the path when the DELETE runs may cache the old schema again; the
  cache's age bound evicts it. Not closed: a load racing its own index's DELETE.
- R6 `<key>` is removed when empty after the move, and the directory above a shard key
  (`.__N`); nothing above that, so a nested index's directories stay.
