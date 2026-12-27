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

## Re-check: the correctness round (Commit 0852760b7)

Commit: 0852760b7fd4a2176bb094a0a833f1cac4fd6721
Verdict: APPROVE
Date: 2026-12-26

Scope: `git diff 4894fb683 0852760b7 -- src tests` (2bd0a5f6f the lease, b28ed336e the F2 checks and N2). 62f4e8a4a,
the commit of the test, TSan and suite jobs, differs from the head only in the journal.

### Evidence I relied on

- 261226-151018-e57720: ASan + UBSan + LSan test_query_fixed_cost at the head, 192 checks, exit 0, no leak.
- 261226-151020-413370: the same at a2cf10b53, which reverts only schema.h and schema/index.cc. It leaks 432 B in 6
  allocations, all under `test_a_read_schema_is_shared_by_identity_on_a_thread_that_exits`'s thread (log:42501-42632).
  That is F1's fails-without.
- 261226-104707-c95bde: the sharing bypass e61fef36c (handler.cc:443 `false &&`, nothing else) fails at test:482.
  261226-104703-169d23: the test passes at 62f4e8a4a.
- 261226-104742-80657d: TSan of test_query_fixed_cost and test_index_delete at 62f4e8a4a, passed.
  261226-104754-2a58fb: the suite with `-DASSERTS=ON`, 297/297 passed, so the lease asserts ran.
- GitHub CI run 51977834289 at the head: "Unit tests under ASan + UBSan" succeeded. That is the row that failed at
  c5231051c in all eight binaries, so F1 is closed beyond test_query_fixed_cost. The TSan, ASan, TSan-unit and E2E rows
  also succeeded. "Build + unit + smoke" failed because the runner shut down mid-compile: `ninja: build stopped:
  interrupted by user`, then exit 143. See N4 (log saved in `.scratch/xapiand/review-query-fixed-cost-fix/`).

### Question 1: the lease

- Every user of the spare holds a lease.
  - `spare()` is called only by `Lease`'s constructor and destructor (schema/index.cc:99-128), and `SlotValues` now has
    a default constructor and destructor (schema.h:562), so `~SlotValues` never touches the thread's spare.
  - The only `SlotValues` is `Schema::map_values` (schema.h:688). Its `add` and `merge_geospatial_values` calls are all in
    value.cc's `index_item`, which is reached only through the walk: `index_fields`, then `index_new_object`,
    `index_memo` (plan.cc:201), `index_object` and `index_array`, all taking the builder's `engine::Document&`. The one
    root call is index.cc:475, inside the lease that opens at index.cc:471, and `take` (index.cc:478) is also inside.
  - update.cc:95 and :582 only `clear()` an empty SlotValues (no allocation).
- It is exception-safe. The constructor is noexcept (swaps plus a noexcept `clear`, schema.h:586). If the walk throws,
  unwinding runs `~Lease` before the catch (index.cc:492), which gives the buffers back and resets `lent`.
- It is never held across a co_await. Schema::index's only suspensions are index.cc:271-272, 335-336 and 410, all
  before line 471. `co_return` (index.cc:490) destroys the try block's locals before final suspend, on the same thread,
  so a lease can never be borrowed on one thread and returned on another.
- Re-entrancy (a nested index on one thread) cannot happen. The walk gets no `db_handler`, and its only uses
  (index.cc:240-410) come before the lease, so no synchronous path re-enters `Schema::index` mid-walk. A coroutine
  resumed inside another's walk would trip `assert(!s.lent)`, the same guard `BuilderLease` already has. In an NDEBUG
  build a nested lease would only move capacity between buffers: no UB, no leak, since `~SlotValues` frees its own.
- A read Schema in `ReadSchemas` now holds no thread-local state.
  - Outside a lease its SlotValues holds the empty buffers the spare held during the walk. Either the spare's empties
    came back from the constructor's swap, or they were freed in the >1 MiB branch.
  - Its other members are heap `shared_ptr`s, strings, `specification_t`, and `memo_` set back to null
    (index.cc:476, 494).
  - `Region` is reached only through an explicit resource (handler.cc:3126-3200), never as a default allocator.
  - So the thread-exit order of `read_schemas` (handler.cc:418) against `spare()`'s `Buffers` no longer matters, and
    the LSan run at the head confirms it.

### Question 2: the F2 checks

- They test values.
  - test:479-486 checks that the first read after a new version builds exactly one Schema (`built + 1`) and that the
    next reads build none, while `size:3` and `color:blue` each find their document.
  - The thread test checks by identity that two reads of one version get the same Schema and that a new version gets
    a new one. It also checks content: the first version lacks `"size"`, the second has it, and `GET /thr/2` answers
    200.
- Each fails with the sharing bypassed. c95bde fails at test:482, where `built + 1` is never reached. Under the bypass
  every `get_schema` builds a new Schema, so the thread test's `shared` and `renewed_shared` cannot hold either.

### Question 3: N2

- Production never sets the seam. The only assignments to `index_delete::step` are in tests (test_index_delete*,
  test_query_fixed_cost, tests/cluster/test_cluster_parity_parts.cc). No file under src assigns it, and
  `Seam::fn_` starts null (index_delete.h:121-150).
- Skipping the await does not reorder a real delete. Tasks start lazily and finish by symmetric transfer
  (.deps/task-src/task/coroutine.hh:44-59), so awaiting an unset seam's coroutine completed inline. Skipping it removes
  one frame and no scheduler hop.
- The shape is master's own: master's `at` has the same `if (index_delete::step)` guard over a plain `std::function`.
- TSan 80657d ran test_index_delete, the seam's main user, at the head's code.

### Findings

| ID | Blocking | Kind | Status | Finding | Evidence |
|---|---|---|---|---|---|
| F1 | no | defect | closed | Read Schemas no longer hold the thread's spare: the buffers are lent only for the synchronous walk (index.cc:471), and `~SlotValues` is the default. | LSan e57720 clean, mutant 413370 leaks 432 B; CI 51977834289 ASan row green |
| F2 | no | gap | closed | Sharing has positive checks of value and identity that fail when it is bypassed. | test:479-486 and the thread test; c95bde fails at test:482 |
| N1 | no | nit | closed (no change, as offered) | The census counts a missing id at 404. | journal: Review findings |
| N2 | no | nit | closed | The seam is awaited only when set, as on master. | index_delete.cc:376-378 |
| N3 | no | nit | closed (no change) | The contributor answered: the map is per reactor, so one thread's `forget` cannot clear the others; the 64-entry cap bounds it. | journal: Review findings |
| N4 | no | gap | open | CI's "Build + unit + smoke" row at the head was lost to a runner shutdown mid-compile (exit 143), not to a test. Local suite 2a58fb (same src) passed 297/297. The same row is also red on master at 2d5c8fbc0 and e50280421 (cause not read). Rerun the row before landing. | CI 51977834289 job 160707288328, log lines 3353-3355 |

Not run: no new probes. The jobs above answer all three questions, and I left nothing running.


## Re-check: change 1 reverted (Commit a24ce6b83bd300ca2d40bf2027e13aa525ddc7eb)

Commit: a24ce6b83bd300ca2d40bf2027e13aa525ddc7eb
Verdict: APPROVE

Scope: only the revert (`git diff 0852760b7 HEAD -- src tests`, 3 files). No rebuild; evidence is the head's jobs: test 261226-160436-2e43f0, suite 261226-174227-46963a (297 passed), identity vs master 261226-171149-c986ce (wiki) and 261226-171151-2550f3 (logs).

### Question 1: search_views equals master except the kept changes

- `git diff master HEAD -- src/server/search_views.{cc,h}` holds only kept mechanisms, and nothing of change 1:
  - change 3's per-reactor summary cache (cc:349-385, the `emit_via_writer` call near cc:402, `summaries_found` in the .h);
  - change 6's by-value miss (`write_document_not_found` cc:187 and cc:2907-2922; the `did == 0` branches at cc:983, cc:1769, cc:2523; `missing_by_value` in the .h);
  - change 2's gate fast path (`quiet_gate_passes` cc:3017-3024, the `gates.quiet()` return at cc:3079; `quiet_passes` in the .h).
- Master's Accept code is back in full, so nothing is half-removed:
  - `#include <unordered_map>` is gone and the `http::AcceptCache` include comment is restored (cc:68);
  - `accept_set_t accept_set` is a plain member (.h:129);
  - the `static http::AcceptCache` branch is in `process_header` (cc:525-551, `static http::AcceptCache` at cc:531);
  - the default set is built inline in `dispatch_request` (cc:736-741);
  - `get_accepted(request.accept_set, ...)` (cc:2533) and `get_acceptable_type` read the member directly (cc:3562-3570).
- `grep` finds no `accept_sets_built`, `accepts()`, `build_accept_set`, `accept_set_of` or `default_accept_set` under src or tests.

### Question 2: the test lost only change 1's test

- The diff of tests/test_query_fixed_cost.cc deletes one block: `test_an_accept_value_is_built_once_per_reactor` and its section comment, plus its line in `TEST_MAIN`.
- The file defines 6 tests and `TEST_MAIN` registers the same 6 (test:552-559): gates, latency summary, resolver, schema build, schema identity on a thread that exits, missing document by value. Each is unchanged, so every remaining check still runs.
- Test 261226-160436-2e43f0 passed at the head.

### Question 3: other changed paths

- `git diff --name-only 0852760b7 HEAD` outside the three files above lists docs/design/query-fixed-cost.md, docs/perf/query-fixed-cost.md, `.campaign/xapiand/**` and `.scratch/xapiand/query-fixed-cost/harness/**` only. There is no other product code. The merge of master (a10b518f0) changes no file under src or tests.

### Findings

| ID | Blocking | Kind | Status | Finding | Evidence |
|---|---|---|---|---|---|
| R1 | no | check | closed | The revert removes only change 1's mechanism and leaves nothing half-removed. | search_views.cc:531, 736, 2533, 3562-3570; .h:129 |
| R2 | no | check | closed | The test file lost only change 1's test; the other 6 tests all run. | test:552-559 |
| R3 | no | check | closed | Paths changed since 0852760b7 are docs, campaign state and the tracked harness only, besides the revert. | `git diff --name-only 0852760b7 HEAD` |

N4 of the earlier section (rerun CI's "Build + unit + smoke" row before landing) stays open and is unchanged by this re-check.

Not run: no new probes; I left nothing running.
