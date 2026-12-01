# index-delete: journal

State: working
Quest: .campaign/xapiand/quests/index-delete.md (the lead's; never edit it)

## Doing

Round 1: first build of `xapiand_test_index_delete` (new tests/test_index_delete.cc) and iterating
under quiet light in the worktree (`build/`, deps cloned into `.deps`).

## Next

1. Build and run tests/test_index_delete.cc locally until green.
2. Evidence jobs: A1 (test_index_delete), A2 (`--fails-without`: the test at a mutant without
   `host_->delete_group`), A3 (missing + nested cases), A4 (docs-as-E2E of the delete-api page).
3. SchemasLRU::forget once msg-445 widens the file set (see Blocked on).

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
| A1 | <no evidence yet> |
| A2 | <no evidence yet> |
| A3 | <no evidence yet> |
| A4 | <no evidence yet> |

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
