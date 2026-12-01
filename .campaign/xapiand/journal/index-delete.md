# index-delete: journal

State: waiting on jobs 261201-000857-6fbde8 261201-000916-ed3966
Quest: .campaign/xapiand/quests/index-delete.md (the lead's; never edit it)

## Doing

Round 1 code at quest/xapiand/index-delete 408538583 (pushed). Local run green (121 checks).
Jobs queued: A2 mutant 261201-000857-6fbde8 (--fails-without), docs E2E 261201-000916-ed3966 (A4 row).

## Next

1. Read 261201-000857-6fbde8 (A2) and 261201-000916-ed3966 (E2E). The E2E's schema check on
   the recreated index is expected to fail until SchemasLRU::forget lands (Blocked on 2).
2. SchemasLRU::forget once msg-445 widens the file set; then rerun the E2E job.

## Blocked on

Lead, msg-445 (file set):
1. `docs/src/content/docs/reference-apis/**` is stale after the site move (D176). The API
   reference lives in `site/src/content/docs/`; DELETE's 501 is described in
   `reference-guide/indexes/delete-api.md`, `reference-guide/documents/delete-api.md`,
   `reference-guide/api.md`, `faq.md` and `manipulation.md` (whose E2E asserted 501 on
   `/twitter/user/`, which DELETE would now delete under later pages). Edited all five as the
   re-mapped equivalent; recommend re-mapping the glob to `site/src/content/docs/**`.
2. `src/database/schemas_lru.*`: SchemasLRU caches a schema by path with no eviction, so a
   recreated index serves the deleted one's schema in the same process. Recommend adding it;
   the fix is `SchemasLRU::forget(path)` called by the view. Not edited.
3. `docs/mechanisms/index-delete.md`, the how-it-works note: written as the re-mapped equivalent.
4. `docs/mechanisms/journal-durability.md` says "Pending: deleting a group with its index (the
   index DELETE answers 501 ...)": stale once this lands; outside the file set, not edited.

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | 261201-000849-45ada2 (ctest test_index_delete at 40853858367c: restart, kill -9 at all 6 steps + none, 121 checks) |
| A2 | 261201-000857-6fbde8 (pending: same test at a mutant without `host_->delete_group`, --fails-without) |
| A3 | 261201-000849-45ada2 (test_a_missing_index_is_not_found, test_deleting_a_parent_keeps_its_nested_index) |
| A4 | `site/src/content/docs/reference-guide/indexes/delete-api.md` (DELETE 204/404, recreate, nested; E2E blocks); E2E run 261201-000916-ed3966 pending |

Messages: msg-445 is mine to the lead (file set).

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
- R6 `<key>` is removed when empty after the move, and the directory above a shard key
  (`.__N`); nothing above that, so a nested index's directories stay.
