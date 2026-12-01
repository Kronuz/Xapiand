# index-delete: journal

State: re-check APPROVED at ea7b407d5; CI fixes done (coverage pin, intent I/O off the reactor, allowlist rows below); suite verify pending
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

## CI fixes after the approval (lead, 2026-12-01)

1. Coverage: tests/test_coverage_database_pins.inc, DELETE /id/ is now 204 and an empty body. A capture with
   COVERAGE_DATABASE_CAPTURE and a diff showed no other moved pin (the rest of the diff is curated trims and
   comments). The pins live in the .inc beside the test, outside the file set the lead widened; I edited that one line.
2. async_check defect, fixed in this commit. `index_delete::run` wrote, fsynced and unlinked the intent on the
   request's reactor, and `finish` did the same on the control loop. Both now go through `in_chore`, a WorkPool
   worker.
   Every other new hit is off the reactor:
   - drop_files, finish_dropped, remove_if_empty and sync_directory run in the catalog's open chore.
   - finish_drops and intents() run at set_journal on the main thread.
   - delete_group's cv.wait runs in the open chore or at startup.
   - Gate, drops and forget mutexes guard O(log n) map sections.
3. Allowlist rows. Strict check against a copy of master's harness/async_allowlist.tsv plus these: exit 0,
   unclassified 0, no shrunk rows of mine. New rows go before the generic row of their file; changed rows replace
   their originals:

```tsv
src/database/index_delete.cc	mutex	lk\(mtx_\)	allow	9	IndexGates' map of gated paths: O(log n) sections that add, count or erase an entry, no I/O; taken by requests on their reactors, the control loop, and set_journal's claim on the main thread
src/database/index_delete.cc	file	fs::is_directory\(dropped, ec\)|fs::directory_iterator\(dropped\)|fs::remove\(entry\.path\(\), ec\)|std::ifstream in\(intent\.file\)|std::getline\(in	allow	6	intents() reads the pending deletes' intents at set_journal, in the manager's constructor on the main thread, before the loops
src/database/index_delete.cc	file	.	allow	15	write_intent, remove_intent and sync_directory: the delete runs them through in_chore, on a WorkPool worker, never on the request's reactor or the control loop
src/database/pool.cc	mutex	drops_mtx_	allow	3	the pending drops' map: O(log n) sections that add, take or test a key, no I/O; drop() and dropping() on the request's reactor, take_drop in the catalog's open chore (index-delete)
src/database/pool.cc	file	dropped|::rename\(dir|::rmdir\(dir|fs::exists\(at\)|fs::remove_all\(at\)|starts_with\(\"\.__\"\)|remove_if_empty|sync_directory|fs::path\(path\) / \"strata\";	allow	17	an index's drop (drop_files, finish_dropped, remove_if_empty, sync_directory): the catalog's resolve runs it in its open chore on a WorkPool worker, and finish_drops at set_journal in the manager's constructor on the main thread, before the loops (docs/mechanisms/index-delete.md)
src/database/pool.cc	file	fs	allow	13	the catalog's resolve runs in its open chore on a WorkPool worker: it checks and makes the index directory there (x-pool D6), and on a miss walks the path's existing ancestors (exists, canonical) to refuse the journal's directory under any spelling (J1b); set_journal runs in the manager's constructor on the main thread, before the loops; and three `namespace fs` aliases in the drop's functions, no call
src/database/schemas_lru.cc	mutex	.	allow	27	LRU map lookup, insert and trim under the lock; compare_schema is bounded by one schema (D11); the flights' loads publish into it and their probes read it, O(1) sections with no I/O, taken and released before any await; forget() erases a deleted index's keys, one O(1) section under each lock (index-delete)
src/database/shard_group.cc	mutex	lk\(mtx\)	allow	6	run_blocking's and holds()'s completion flag: an O(1) section on each side, no I/O; and delete_group()'s, the same flag
src/database/shard_group.cc	wait	cv\.wait	allow	3	run_blocking and holds(): the catalog's open chore waits on its WorkPool worker for the group's catch-up, ready-point aborts or the journal's status read on the group loop's thread (D169, A9, J2), never a reactor; delete_group() waits the same way for the journal's delete of a dropped group, in the catalog's open chore or at set_journal on the main thread (index-delete)
```

## Fix round 2 (F6, the last): built at 6387f0d07, master merged at 28f8502d4

The rule, per the lead: every creator holds the gate of each index it creates or writes, shared, for the whole write.
- `foreign_gate` (schemas_lru.cc): `save_shared`, and `load_shared` when it may create, hold the
  foreign index's gate for the call. A path after the request's own is taken with `write`, in order;
  any other (or one inside a foreign chain) is `enter`ed. `enter` waits only while a delete holds the path, and a
  holding delete waits on no gate, so no cycle closes. Table and argument:
  docs/mechanisms/index-delete.md "The index gate" (R17).
- N7: a request takes its own gates sorted and deduplicated by path.
- Backstop: the pool's `resolve` with create refuses a path whose gate a delete holds (not_available, "is being
  deleted"). A refused open backs off like any failed open (10 ms, doubling).
- Class sweep. The class is every pin with create intent (`DB_CREATE_OR_OPEN` is 0, the default). Its members:
  1. View writes and COMMIT: gated since round 1.
  2. `save_shared` and the conflict reload `load_shared(CREATE|WRITABLE)`: now gated.
  3. Foreign loads with the write's flags: now gated.
  4. The local schema's metadata write: under the request's own gate.
  5. HEAD (`document_exists_view`) and CHECK (`check_database_view`): reads that created the index (seen live: HEAD
     /nope/1 made 5 shards). They now open with `DB_OPEN` (R18; owner-approved as D185 in PLAN.md).
  6. `.xapiand/indexes` settings saves: internal, never deleted.
  7. CLI restore: in Limits.
- N8: `index_path::internal`, the exact first segment `.xapiand`, is one predicate for the gates and the delete view.
- Tests (each fails without its fix):
  1. test_a_foreign_schema_save_during_a_delete_waits_for_it: node seam at "dropped"; without the gate the write
     meets the backstop, 503.
  2. test_a_path_being_deleted_is_not_created: the pool.
  3. test_an_entered_write_waits_only_for_a_holding_delete: gate semantics.
  4. test_a_read_creates_no_index.
  5. The live test races foreign-schema writers against a DELETE 10 times.
- Jobs: pass 261201-032352-f54e0a; reviewer's gate_probe_foreign2 (foreign 25) 261201-032355-f07250; fails-without
  no-foreign-gate 261201-032357-329450, no-backstop 261201-032358-775eda, read-creates 261201-032400-650343.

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
version-zero 261201-012254-83c917. A2 still holds: 261201-052512-71e83e passes, and
261201-012500-05bccb fails without `delete_group` (exit 8). A4 docs E2E 261201-012458-e9f831 is green.
Withdrawn: 261201-012246-d557aa (126). The mutant check matched any '}'; fixed in 8a587687a.

## Blocked on

Nothing.

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | 261201-002301-f70676 (at ab2f7e7b7: ctest test_index_delete, 121 checks, restart + kill -9 at all 6 steps; test_index_delete_http.py on a live node, recreated index types a reused field anew); --fails-without 261201-002314-866556 (no `SchemasLRU::forget`: 3 checks fail, `{"user": 7}` refused as text) and 261201-002316-8e8d0d (settings deleted at version 0: 409, 5 checks fail) |
| A2 | 261201-052512-71e83e (the plain test, passing); --fails-without 261201-000857-6fbde8 (at 408538583) and 261201-002324-ed749a (at ab2f7e7b7): test_index_delete fails without `host_->delete_group`, 19 of 121 checks, --fails-without |
| A3 | 261201-002301-f70676 (test_a_missing_index_is_not_found, test_deleting_a_parent_keeps_its_nested_index; HTTP: second DELETE 404, nested index kept) |
| A4 | `site/src/content/docs/reference-guide/indexes/delete-api.md` (DELETE 204/404, recreate, nested; E2E blocks); docs E2E 261201-052511-032e39 GREEN at ab2f7e7b7 (the round-1 run failed 4 of 800 on the 409, fixed in fd972d0a3) |

Messages: fix round 2 (lead, F6 ruling 2026-12-01; no msg id listed): built as ruled, see Fix round 2.
msg-445 (mine to the lead, file set): answered, file set widened.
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
- R17 F6's order (lead's rule 2). Mid-request gates (a foreign index) that would break the path order are entered,
  never queued behind a waiting delete, so the order cannot cycle; one in order waits its turn. The
  request's held gate is its own index (every write view refuses >1 index). Inside a foreign chain the held set
  is unknown, so it enters. Cost: an entered save may join a delete that is draining (Limits).
- R18 (approved by the owner as D185, PLAN.md) HEAD and CHECK open (`DB_OPEN`) and never create an index: they created one on master (5 empty shards
  without settings), the same class as F6. A missing index still answers 404 to HEAD.
- R19 The mutant script restores the file from a copy, not `git checkout`: a local run reverted my uncommitted
  work once.
- R6 `<key>` is removed when empty after the move, and the directory above a shard key
  (`.__N`); nothing above that, so a nested index's directories stay.
