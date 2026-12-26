# query-fixed-cost review: correctness

Commit: 4894fb683fff4ae67c897441e856f887c2b59d43
Verdict: CHANGES
Date: 2026-12-26

APPROVE: lands as is, at this commit's code, with no blocking finding. CHANGES: lands once each
blocking finding's fix and its test pass the suite at the fixed commit; with only nits, an APPROVE.
REJECT: the approach is wrong; the quest is re-planned. APPROVE pending J1 J2: an APPROVE once the
named jobs pass (a fails-without job by failing); the tool settles it, CHANGES naming a job that does
not pass, and reads it pending until then. A job still running is never a gap, nor a CHANGES. A
re-check after an APPROVE covers the diff since that APPROVE's commit; a new class outside the diff is
a new quest or a hunt row, not a CHANGES.

## Evidence I relied on

- Test 261226-073321-032970 passed test_query_fixed_cost at 6180052fc5ef. The head has the same src/tests.
- Mutant jobs, each failing at its own test: accept 261224-220959-618c74 (test:244), gates 261224-221002-51af26
  (test:304, a read slips past a pending delete), summary 261224-221005-4fcd4a (test:362), resolver
  261224-221009-a1fb74 (test:398), schema 261226-001848-c5cc3d (test:424, 477-501), missing 261226-001902-6699a2
  (test:526, 534, 543). Their mutant commits are a1940d7aa, bc4473318, e313cd20c, c650a28be, d7c9608d2 and d485d816e.
- GitHub CI run 51955923639 at c5231051c. `git diff c5231051c 4894fb683 -- src tests` is empty, so this run tests the
  head's code.
  - "Unit tests under TSan" passed, with test_query_fixed_cost and test_index_delete included (the job log, saved
    under the scratch directory as ci-tsan-unit.log). This is sanitizer evidence for risks 1, 3 and 4, though only
    with `--processors 1`.
  - "Unit tests under ASan + UBSan" failed. See F1.
  - "Build + unit + smoke" failed because the runner shut down (exit 143). That is infrastructure, not code.
- Master's run of the same ASan row is green at the base this branch merged: 3f22590d2, run 51905432807, merged at
  b2ed679ab. The branch ran it green at r3, 82ab8870e (run 51742735477).

## What I checked myself

Scripts and logs are under `.scratch/xapiand/review-query-fixed-cost-correctness/`.

- `share-bypass.sh` is probe job 261226-092310-249a38, still queued. It turns change 5's sharing off
  (handler.cc:443, condition forced false) and runs test_query_fixed_cost. If it passes, no test fails without the
  sharing (F2).
- `ci-51955923639-failed.log` holds the ASan row's failure, read for F1.

Risk 1 (change 5's `thread_local` map and its shared Schema):
- No other thread reaches the map. `ReadSchemas::get` (handler.cc:396-416) is synchronous, so the map is touched only
  on the thread that runs it.
- A coroutine resumes on the scheduler it suspended on. Events, locks and Asio completions all resume that way
  (.deps/task-src/ARCHITECTURE.md:66-69, 99-104; src/engine/sync.h:73-75). Chores run plain `std::function`
  (src/database/pool.h:139). So a read after the `co_await` at handler.cc:439 reads its own reactor's map, and the
  pre-existing `verified_schemas` (schema.cc:414) relies on the same fact.
- The shared Schema is reached only through const members.
  - Every `schema->` call in src is to_string, get_slot_field, get_data_field, get_const_schema, get_origin,
    get_data_script, get_data_id or get_full.
  - The mutators are called only on a handler's own Schema: `update` and `write` (handler.cc:932, 969) behind a
    `DB_WRITABLE` handler (search_views.cc:1929), and `index` behind `get_schema(&obj)` (handler.cc:552).
  - `check_stop_words` returns before any write when `adopt` is false (schema.cc:454).
  - Schema has no `mutable` member (schema.h:673-681).
- Invalidation works by construction. The key is the cached MsgPack's identity plus its origin (handler.cc:398), and
  the entry holds that pointer, so a freed address cannot come back while the entry lives.
  - A settings or schema change, or a delete and recreate, yields a new MsgPack and so a rebuild. `twitter` and
    `twitter/user` are separate keys.
  - The test covers a new field, a delete with a recreate under another type, and nested indexes deleted both ways
    (test:452-503). Mutant c5cc3d shows a stale reuse fails those checks.
- Thread exit is the exception: see F1.

Risk 2 (change 6):
- `write_document_not_found` (search_views.cc:2970-2974) makes the same `write_status_response` call that
  `SearchService::on_error` makes for doc_not_found: the same status and message (http_utils.h:65-67), with
  `current_version` nullopt for this error and `retry_after` only on 503.
- The access log treats a 4xx alike either way, with no L_EXC below 500 (.deps/http_log-src/http_log.h:383-399).
- A relay forwards the leader's answer, and the leader runs the same view.
- The write callers of `written_docid_term` already defaulted a miss to `did = 0` (handler.cc:656, 771, 2178, 2281).
- The APIs that callers expect to throw still throw: `get_document(string_view)`, `get_document_term`,
  `dump_document` and `retrieve_database` (handler.cc:2020, 2033, 1049; search_views.cc:1822). So schemas_lru.cc:135,
  index_resolver_lru.cc:338/362 and lua/processor.cc:542 are unchanged.
- The only visible difference is the census status (N1).

Risk 3 (the fast path and the resolver hit):
- `quiet()` is the same acquire load that `pass()` made first on master. `remove` and `claim` raise `removes_` under
  `mtx_` with acq_rel (index_delete.cc:165-168, 189-193).
- On master, a quiet `pass()` never suspended between paths either. So a delete that starts after the load is ordered
  after the read in both versions.
- The resolver's entries are `shared_ptr<const IndexSettings>`, replaced whole (index_resolver_lru.cc:471, 480) and
  read under the map's mutex.
- `cached_endpoints` returns the entry that master's read hit returned (index_resolver_lru.cc:667-673), through the
  same `endpoints_of`. A request with settings and `.xapiand/` paths bail out as `resolve_index_settings` does.

Risk 4 (the request caches):
- The Accept sets, the default set and the summary children are per thread and touched synchronously. Their values
  are immutable and held by each Request's `shared_ptr`, so clearing a cache at its cap frees nothing a request
  holds.
- The summary pointers point into a family that lives as long as the process (metrics.cc:376), and nothing calls
  `Remove`.
- `missing_by_value` and `quiet_passes` are relaxed counters only.

Risk 5 (tests):
- The tests check bodies, types, totals and schema contents, not only statuses.
- Each of the six mutants fails a check of its own change. F2 is the one gap.

## Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| F1 | yes | defect | this branch | Change 5's `thread_local ReadSchemas read_schemas` (handler.cc:418) outlives the thread-local `SlotValues::spare()` it depends on, which is undefined behavior at reactor thread exit and leaks memory (details below the table). | CI 51955923639, "Unit tests under ASan + UBSan" at c5231051c (= the head's src/tests); green on master 3f22590d2 (run 51905432807) and at r3 82ab8870e (run 51742735477) | Choose one: (a) take the spare only for the span of `Schema::index`, so a read Schema never holds it; (b) touch `SlotValues::spare()` in `ReadSchemas`' constructor, so Buffers is built first and destroyed last; (c) clear the map when the reactor stops. The fails-without is test_query_fixed_cost in the CI ASan row, which fails at c5231051c; ideally also a case where a `std::thread` reads first, then writes and reads the new version, then exits | thread-exit order of thread-local caches | r4 (change 5) |
| F2 | no | gap | this branch | No check fails when change 5's sharing is removed. test:466-481 only checks that `read_schemas_built()` does not advance, and a read that bypasses `ReadSchemas` (handler.cc:443 false) never advances it. Mutant c5cc3d drops the version check, so it proves invalidation, not sharing. | test_query_fixed_cost.cc:466-481; probe 261226-092310-249a38 (queued; a pass confirms it) | Check that `read_schemas_built()` advances by exactly 1 on the first read after a new version (test:476-478), and not after | positive checks per mechanism | |
| N1 | no | nit | this branch | A missing-id GET or HEAD now reaches `ENGINE_CENSUS_STATUS` (search_views.cc:4347) with 404. On master the throw skipped it. This is diagnostic only, and arguably a fix. | search_views.cc:4330-4347 | None needed | | |
| N2 | no | nit | this branch | `index_delete::at` now always frames `Seam::operator()` (index_delete.cc:376, index_delete.h:137), even with no seam set: one coroutine frame per delete step in production. | index_delete.cc:374-377 | Keep the `if (index_delete::step)` check before awaiting | | |
| N3 | no | nit | this branch | `ReadSchemas` keeps up to 64 Schemas per reactor, so a deleted index's schema stays alive until its name is read again or the map clears. Memory is bounded and correctness is unaffected. | handler.cc:376, 407-411 | Optional: forget an index's entry in `schemas->forget` | | |

F1 in detail:

- The Schemas the map keeps own `SlotValues map_values` (schema.h:677). `~SlotValues` hands its buffers back to the
  function-local thread-local `SlotValues::spare()` (schema/index.cc:92-105, 155-166).
- On a thread whose first Schema is a read Schema, `read_schemas` finishes constructing before `Buffers`. `Buffers`
  is first built inside `get`'s `make_shared<Schema>` (handler.cc:402).
- At thread exit, thread-local objects are destroyed in reverse order of construction. `Buffers` goes first, then
  `~ReadSchemas` runs `~Schema` and `~SlotValues`. That swaps into a destroyed object: undefined behavior, and one
  SlotValues' three buffers leak per reactor.
- The CI numbers match one triple per thread:
  - test_query_fixed_cost runs 6 nodes and leaks 144 B in 6 `SlotValues::Entry` and 6 `SlotValues::Value`
    allocations plus 186 B in 6 strings.
  - test_coverage_database, test_lua, test_loop_yield, test_restore_stream, test_indexing_restructure_turn,
    cluster_process_routing and cluster_process_placement each leak "79 byte(s) in 3 allocation(s)".
  - Every leaked block was allocated at `SlotValues::add` from `Schema::index`.

## Not run

- A TSan run with several reactors sharing indexes. The suite's nodes use `--processors 1`, so CI's TSan pass does
  not cover cross-reactor contention. By the code (risk 1), Schemas are built per reactor and read only through const
  members, so I do not hold it as a gap. TSan job 261226-091305-926671 (A4) is still queued.
- The identity jobs (changes 1-6 and master against the head) and the r5 stage and wall jobs are A2's, still queued
  or running, and I did not read them. CI run 51966572889 at the head was still in progress.
- No local sanitizer build: sanitizers are CI's, and F1 stands on CI's ASan row at the head's code.
