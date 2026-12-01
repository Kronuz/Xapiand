# index-delete: journal

State: ready for review (round 2 at ab2f7e7b7, every criterion has its job)
Quest: .campaign/xapiand/quests/index-delete.md (the lead's; never edit it)

## Doing

Round 2 code at ab2f7e7b7 (fd972d0a3 fix, cbf76478c master merge, ab2f7e7b7 test). Local: the
live-node test passes at the fix and fails at the forget mutant (3 checks).
- Root cause of E2E 261201-000916-ed3966 (4 of 800 failed, 409): the view deleted the settings
  documents with `delete_document(id, 0)`; 0 expects a missing document (UNKNOWN_REVISION is
  "any"), so a live index's DELETE dropped its shards, then answered 409 and kept its settings
  (which hold its schema). Not open handles: the drop finished. Now UNKNOWN_REVISION.
- `SchemasLRU::forget(path)`: erases `<path>/` and `.xapiand/indexes/<path %2F>` from the schema
  and version caches; the view calls it after `invalidate_settings`. Without it a new field heals
  the cache (the schema write meets the missing settings document, a version conflict, a reload),
  but a reused field name keeps the deleted type: `{"user": 7}` refused as text (probe, local).
- `tests/test_index_delete_http.py`: a live node, 21 writes, a search and a GET, 4 readers
  searching during the DELETE (~900 requests, all 200/404); 204, 404, nested kept, the recreated
  index types `user` anew.
- journal-durability.md no longer says DELETE answers 501.

Jobs (round 2, at ab2f7e7b7): 261201-002301-f70676 (A1, A3: ctest test_index_delete + the
live-node test), 261201-002314-866556 (A1 --fails-without: no forget), 261201-002316-8e8d0d (A1
--fails-without: version 0 back), 261201-002324-ed749a (A2 rerun), 261201-002334-7c9512 (docs E2E).

## Next

1. Lead: correctness review. CI (build-test) runs at the pushed head.

## Blocked on

Nothing. msg-445 answered by the lead (file set widened; A2 job passed).
Recommendation (not blocking): register `tests/test_index_delete_http.py` in ctest (CMakeLists.txt,
outside the file set), as the suite does not run it; the jobs run it by name.

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | 261201-002301-f70676 (at ab2f7e7b7: ctest test_index_delete, 121 checks, restart + kill -9 at all 6 steps; test_index_delete_http.py on a live node, recreated index types a reused field anew); --fails-without 261201-002314-866556 (no `SchemasLRU::forget`: 3 checks fail, `{"user": 7}` refused as text) and 261201-002316-8e8d0d (settings deleted at version 0: 409, 5 checks fail) |
| A2 | 261201-003405-eab4a6 (the plain test, passing); --fails-without 261201-000857-6fbde8 (at 408538583) and 261201-002324-ed749a (at ab2f7e7b7): test_index_delete fails without `host_->delete_group`, 19 of 121 checks, --fails-without |
| A3 | 261201-002301-f70676 (test_a_missing_index_is_not_found, test_deleting_a_parent_keeps_its_nested_index; HTTP: second DELETE 404, nested index kept) |
| A4 | `site/src/content/docs/reference-guide/indexes/delete-api.md` (DELETE 204/404, recreate, nested; E2E blocks); docs E2E 261201-002334-7c9512 GREEN at ab2f7e7b7 (the round-1 run failed 4 of 800 on the 409, fixed in fd972d0a3) |

Messages: msg-445 (mine to the lead, file set): answered, file set widened.

## Result

DELETE /<index>/ drops each shard (DatabasePool::drop, Host::delete_group), deletes its settings
documents at any version, forgets its cached settings and schemas, answers 204 (404 when missing).
Code: src/database/pool.*, shard_group.*, schemas_lru.*, src/server/search_views.cc. Tests:
tests/test_index_delete.cc, tests/test_index_delete_http.py. Docs: docs/mechanisms/index-delete.md,
site/src/content/docs/reference-guide/indexes/delete-api.md.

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
