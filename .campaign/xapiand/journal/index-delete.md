# index-delete: journal

State: ready for review: fix round 1 (F5's suite job 261201-024056-3fc689 running)
Quest: .campaign/xapiand/quests/index-delete.md (the lead's; never edit it)

## Doing

Fix round 1 (review CHANGES, F1-F5) is done; the design passed (msg-1). The code is 84334ce7b; the tests and
mutants are b3fbde3f0, 8a587687a and the mutant trap fix; master is merged (097746536).
- F1 `index_path::reserved` (one predicate): name_index's `listable`, the view (400 before the
  settings save) and the pool's create (backstop).
- F2 `IndexGates` in the pool: writes (writable resolve, COMMIT) hold shared until the request
  ends (`Request::gate_holds`); `index_delete::run` holds exclusive; reads `pass`.
- F3 synced intent `<journal>.deleted/index.<fnv64>` (path + shard keys); `set_journal` claims
  each pending intent's gate and posts `index_delete::finish` to the control loop (R12).
- F4 per-cache epoch (R11): `SchemasLRU::forget`, `IndexResolverLRU::invalidate_settings` bump it;
  inserts check it under the cache's mutex (`slot`, `store_settings`).
- Tests: test_index_delete (+ reserved paths, gate ordering), test_index_delete_node (write
  during delete; schema load, settings reload across a delete; kill -9 at intent, shard,
  dropped, settings, forgotten, removed, none + restart), live-node test (+ strata 400; portable:
  default TMPDIR, nobody as root). Mutants: tests/test_index_delete_mutants.sh NAME.

## Confirmations (fix round 1)

| Finding | Passes at the head | Fails without the fix |
|---|---|---|
| F1 strata nested | 261201-012237-1893b3 | 261201-012241-79aa2a (pool check), 261201-012243-824a51 (view check) |
| F2 write/delete race | 261201-012237-1893b3; race_probe_wedge recreate 25: 0 broken, 0 wedged 261201-012239-3b6384 | 261201-012244-1d0c3f (no gate) |
| F2 gate cost | A/B+A/A, exclusive: 261201-012510-33c239 (R15: not measurable, no striping) | (none: a cost) |
| F3 whole or none | 261201-012237-1893b3 (kill -9 at 7 points + restart) | 261201-013553-24a0be (no recovery) |
| F4 load across a delete | 261201-012237-1893b3 (schema load, settings reload) | 261201-012248-c07e03 (schema epoch), 261201-012250-5988a8 (settings epoch) |
| F5 in the suite | 261201-024056-3fc689 (ctest test_index_delete_http, registered at 097746536) | (none: registration) |

Same head: round-2 fixes still fail without them, no-forget 261201-012252-7f8772 and
version-zero 261201-012254-83c917. A2 still holds: 261201-012502-aceca4 passes, and
261201-012500-05bccb fails without `delete_group` (exit 8). A4 docs E2E 261201-012458-e9f831 is green.
Withdrawn: 261201-012246-d557aa (126). The mutant check matched any '}'; fixed in 8a587687a.

## Blocked on

Nothing.

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | 261201-002301-f70676 (at ab2f7e7b7: ctest test_index_delete, 121 checks, restart + kill -9 at all 6 steps; test_index_delete_http.py on a live node, recreated index types a reused field anew); --fails-without 261201-002314-866556 (no `SchemasLRU::forget`: 3 checks fail, `{"user": 7}` refused as text) and 261201-002316-8e8d0d (settings deleted at version 0: 409, 5 checks fail) |
| A2 | 261201-003405-eab4a6 (the plain test, passing); --fails-without 261201-000857-6fbde8 (at 408538583) and 261201-002324-ed749a (at ab2f7e7b7): test_index_delete fails without `host_->delete_group`, 19 of 121 checks, --fails-without |
| A3 | 261201-002301-f70676 (test_a_missing_index_is_not_found, test_deleting_a_parent_keeps_its_nested_index; HTTP: second DELETE 404, nested index kept) |
| A4 | `site/src/content/docs/reference-guide/indexes/delete-api.md` (DELETE 204/404, recreate, nested; E2E blocks); docs E2E 261201-002334-7c9512 GREEN at ab2f7e7b7 (the round-1 run failed 4 of 800 on the 409, fixed in fd972d0a3) |

Messages: msg-445 (mine to the lead, file set): answered, file set widened.
- msg-1 (lead, design check passed, rulings): answered. Built as designed; F4 per-cache epoch
  recorded as R11; F2 entries exist only while held (IndexGates::size, tested), cost A/B queued;
  F3 recovery runs from set_journal (R12: claims the gates there, finishes on the control loop);
  F5 test made portable (default TMPDIR, nobody as root); manager.cc untouched.

## Result

DELETE /<index>/ drops each shard (DatabasePool::drop, Host::delete_group), deletes its settings
documents at any version, forgets its cached settings and schemas, answers 204 (404 when missing).
Under the index's gate, with a synced intent that a start finishes, and with cache epochs.
Code: src/database/index_delete.*, pool.*, shard_group.*, schemas_lru.*, src/index_resolver_lru.*,
src/index_path.h, src/server/search_views.*. Tests: tests/test_index_delete.cc, test_index_delete_node.cc,
test_index_delete_http.py, test_index_delete_mutants.sh, test_index_delete_gate_bench.py. Docs: docs/mechanisms/index-delete.md,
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
- R11 F4 (lead msg-1 accepted the global epoch over per-key): built as one epoch per cache
  (SchemasLRU, IndexResolverLRU), each bumped by its own forget/invalidate, same rule in both.
- R12 F3: `set_journal` runs in the manager's constructor, before the control loop and the node
  (`init`) exist, so a delete cannot run there: pins need the loop, the `.xapiand/indexes` endpoints
  need the local node. It claims each pending delete's gate there, before anything is served, and
  posts `index_delete::finish` to the control loop; requests on the path wait at the gate until it
  ends (reads `pass`, writes hold), so READY first exposes nothing. No manager.cc change.
- R13 Reads wait out a delete (`IndexGates::pass`: one atomic load when no delete runs), so a read
  during a delete or a start's recovery never sees half an index.
- R14 A recreate's settings reload (the resolver's conflict retry) is the path the F4 settings test
  drives: a first-use load joins the flight the DELETE's own resolve awaits, so it cannot overtake it.
- R15 (lead, 2026-12-01) The gate cost is not measurable at this resolution, so there is no striping. Job
  261201-012510-33c239 ran 256 indexes and 8 writer processes, with 6 rotating rounds of 10 s. Paired per
  round, head vs base: -5.5, +2.4, -2.8, -1.7, -3.6, +5.9% (median about -2.2%). A/A, base' vs base:
  -7.3, -1.6, -4.8, +1.4, +2.6, -6.0% (median about -3.2%). The A/B is inside the A/A's spread. The
  script's "outside the noise" verdict compares medians only, which overstates the difference.
- R16 The mutant script restores the source from the root (`git -C $root`). Its exit trap had run
  git from .scratch/mutant, which left the mutated file in the slot.
- R6 `<key>` is removed when empty after the move, and the directory above a shard key
  (`.__N`); nothing above that, so a nested index's directories stay.
