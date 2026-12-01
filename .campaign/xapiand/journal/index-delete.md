# index-delete: journal

State: blocked on lead: design check of the lifecycle table (fix round 1), and the file set
Quest: .campaign/xapiand/quests/index-delete.md (the lead's; never edit it)

## Doing

Fix round 1 (review CHANGES, `.campaign/xapiand/reviews/index-delete-correctness.md`, F1-F5).
Master merged (cc89c1cf9). Lifecycle tables committed at 3b7513a9e in
`docs/mechanisms/index-delete.md`, "Fix round 1 design": the index gate (F2), the durable delete
intent finished before READY (F3), the cache epoch (F4), the reserved `strata` segment (F1). No
code yet.

Reviewer jobs (failed, as the findings): 261201-003806-48d9a8 (race_probe.py), 261201-004121-6da0c5
(race_probe_stop.py, F2b), 261201-004345-d60f23 (race_probe_wedge.py, F2a/F2b), 261201-003918-f25d6a
(half_probe.py, F3), 261201-004047-dc60bd and 261201-004203-cd9bbe (nested strata, F1).

## Next

1. On a pass: build F1-F4 as designed, each with a deterministic test (tests/test_index_delete*,
   an in-process node via tests/utils_node.h with seams in `delete_index`), --fails-without jobs,
   the crash sweep's new kill points, and the reviewer's race_probe_wedge.py rerun as a job.
2. F5: merge master once the lead's ctest registration of `tests/test_*_http.py` lands; one job.

## Blocked on

Lead, design check: the three tables above. One deviation from the ruling: F4 uses one global
epoch, not a per-key generation (reasons in the doc); recommend the global epoch.

Lead, file set (each one a few lines; all needed by the design):
1. `src/database/index_delete.*` (new): `delete_index(path)`, shared by the view and the start.
   `src/database/*` is globbed by CMake, so no CMakeLists change.
2. `src/manager.cc` (cluster's set): one `co_await` running the delete intents in
   `setup_node_task` before `set_ready_impl`. Alternative without it: finish an intent lazily in
   the view's resolve helper; worse, since a wildcard search before it sees half an index.
3. `src/index_resolver_lru.*` (cluster's set): the epoch check in `store_settings` (F4's class:
   a reader's settings load in flight across a DELETE re-caches settings with `saved`, and a
   writer then skips the save and writes shards with no settings document).
4. `src/server/search_views.h`: the `Request` holds the write's gate hold.
5. `src/index_path.h` and `src/database/name_index.cc` (coverage-database-t13's set): the one
   `strata` predicate for create and list (F1).
Recommend widening all five; on 2 and 3 the cluster quest's lead coordinates the overlap.

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | 261201-002301-f70676 (at ab2f7e7b7: ctest test_index_delete, 121 checks, restart + kill -9 at all 6 steps; test_index_delete_http.py on a live node, recreated index types a reused field anew); --fails-without 261201-002314-866556 (no `SchemasLRU::forget`: 3 checks fail, `{"user": 7}` refused as text) and 261201-002316-8e8d0d (settings deleted at version 0: 409, 5 checks fail) |
| A2 | 261201-003405-eab4a6 (the plain test, passing); --fails-without 261201-000857-6fbde8 (at 408538583) and 261201-002324-ed749a (at ab2f7e7b7): test_index_delete fails without `host_->delete_group`, 19 of 121 checks, --fails-without |
| A3 | 261201-002301-f70676 (test_a_missing_index_is_not_found, test_deleting_a_parent_keeps_its_nested_index; HTTP: second DELETE 404, nested index kept) |
| A4 | `site/src/content/docs/reference-guide/indexes/delete-api.md` (DELETE 204/404, recreate, nested; E2E blocks); docs E2E 261201-002334-7c9512 GREEN at ab2f7e7b7 (the round-1 run failed 4 of 800 on the 409, fixed in fd972d0a3) |

Messages: msg-445 (mine to the lead, file set): answered, file set widened. Fix round 1 came by message: no msg id listed.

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
- R9 F2's exclusion is a gate held for the write's whole request, not a check at its resolve or
  pin: a writer that resolved before the delete and pinned after it writes shards with settings
  that no longer exist (F2b), so only holding across both closes it.
- R10 F3: the start reruns the whole `delete_index` for each intent (idempotent), rather than
  finishing only the settings delete: an intent written before any drop is then whole too.
- R6 `<key>` is removed when empty after the move, and the directory above a shard key
  (`.__N`); nothing above that, so a nested index's directories stay.
