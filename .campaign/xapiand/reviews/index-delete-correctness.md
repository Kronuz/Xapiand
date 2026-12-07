# index-delete review: correctness

Commit: Xapiand:24585ea3ec184fcc69a3dcace314ac523cfbe7ab (the branch head; its code is 02f4a369e49a's, only the journal differs)
Verdict: CHANGES
Date: 2026-12-01

APPROVE: lands as is, at this commit's code, with no blocking finding. CHANGES: lands once each
blocking finding's fix and its test pass the suite at the fixed commit; with only nits, an APPROVE.
REJECT: the approach is wrong; the quest is re-planned.

The pool's drop (one rename, then `Host::delete_group`, then the files, finished by `set_journal`)
holds up: no crash point of its own resurrects records, and startup recovery is idempotent. What
fails is around it: the view's settings delete races writers that recreate the index, and a
one-shard parent's `strata` directory is also where a nested index named `strata` lives.

## Evidence I relied on

- 261201-002301-f70676 (at ab2f7e7b7, same code): ctest `test_index_delete`, 121 checks. It covers a
  restart, a kill -9 at all six pool steps (`begin` to `removed`) with the journal checked for the
  old group, a 404, and a nested `user` child kept. It also runs `test_index_delete_http.py`. This
  settles Q1 at the pool level, so I did not rerun it.
- 261201-003405-eab4a6 (A2 plain run), plus 261201-002324-ed749a and 261201-000857-6fbde8 (A2
  `--fails-without`: 19 of 121 checks fail without `host_->delete_group`).
- 261201-002334-7c9512 (docs E2E, GREEN at ab2f7e7b7).
- I read `finish_drops` and `finish_dropped` (pool.cc). A rerun after a crash inside them finds
  `delete_group` false and `holds` false, so it removes the files: idempotent. `set_journal` runs it
  before any open.

## What I checked myself

The scripts are in `.scratch/xapiand/review-index-delete-correctness/` (home checkout). Every job
ran at 24585ea3e on a live node (RelWithDebInfo, asserts on).

- 261201-003806-48d9a8 (`race_probe.py`), three modes:
  1. `nested`: a five-shard parent keeps a `nst/strata` child. Passed.
  2. `recreate`: writers kept writing 150 ms past the 204. All 30 iterations passed, because the
     later writes heal the state, so this mode masks F2.
  3. `schema`: 15 iterations passed, then the client ran out of ephemeral ports (macOS TIME_WAIT).
     That is not a server failure.
- 261201-004121-6da0c5 (`race_probe_stop.py`): writers stop at the DELETE's 204. 2 of 25 iterations
  broken (F2b), and 5 more answered 500, which this version did not yet count.
- 261201-004345-d60f23 (`race_probe_wedge.py`): the same race, with each 500 checked again after
  2 s and DELETEd once more. 13 of 25 iterations broken: 8 wedged (F2a) and 5 that lost their
  schema (F2b).
- 261201-003918-f25d6a (`half_probe.py`): the state a crash leaves between the view's drops and its
  settings delete, simulated by removing the index directories while the node is down (F3).
- 261201-004047-dc60bd (`nested_strata_probe.py`) and 261201-004203-cd9bbe
  (`nested_strata_restart_probe.py`): a one-shard parent with a nested `<parent>/strata` index
  (F1).

## Findings

| ID | Blocking | Kind | Finding | Evidence | Fix |
|---|---|---|---|---|---|
| F1 | yes | defect | DELETE of a one-shard parent destroys a nested index named `strata` (Q3). The parent's files are `<parent>/strata`, and a child `<parent>/strata` lives inside that directory, whether it has 1 or 5 shards (`one1/strata/strata`, `one5/strata/.__N/strata`). `drop_files` renames the whole directory into `<journal>.deleted` and removes it. Until the child closes it keeps serving from unlinked files, so writes acknowledged to it in that time are lost too. After a restart the child answers 404. The two paths overlapping is older than this quest, but DELETE is what turns it into loss of another index's data. | 261201-004203-cd9bbe: `one1/strata` and `one5/strata` 404 after a restart. 261201-004047-dc60bd: 200 before the restart while `data/one1` is gone. `src/database/pool.cc:841-858` | Reserve `strata` as an index path segment past the first. name_index.cc:49 already refuses to list such a name; the open with create in `resolve` should refuse it too. Alternatively, refuse the drop when `<key>/strata` holds a directory. Test: a one-shard parent with a `<parent>/strata` child. Either its create is refused, or after the parent's DELETE and a restart the child still reads. |
| F2 | yes | defect | Writers racing a DELETE corrupt the index's settings (Q2). The view deletes the settings documents one by one, after the drops. A write that recreates the index in that window re-saves the settings (`save_settings` and `save_shards`), and the two interleave. Two outcomes after the 204: **(a)** the main settings document survives while shard records are gone, and GET, PUT and a second DELETE all answer 500 ("Inconsistency in number of replicas"), so the path is wedged and DELETE cannot clear it; **(b)** the index holds documents but no settings document, so its schema is lost and `{"user": 7}` is accepted into an index whose documents hold `user` as text. Before this quest DELETE answered 501, so the race is new. | 261201-004345-d60f23: 8 of 25 wedged (still 500 after 2 s and after a second DELETE), 5 of 25 lost the schema. 261201-004121-6da0c5: 2 of 25 lost the schema, 5 answered 500. `src/server/search_views.cc:1567-1600`, `src/index_resolver_lru.cc:174-260, 356-377` | Make the whole DELETE one exclusive step against the path's resolve-for-write and creation: the drops, the settings delete, `invalidate_settings` and `forget`. For example, a per-path delete fence in the resolver that writable resolves wait on. Another option is to delete the settings documents in one step that `save_settings` cannot interleave with. Test: `race_probe_wedge.py`'s race in the suite with 0 broken, plus a deterministic test that forces a create between the drop and the settings delete. |
| F3 | yes | gap | A crash between the view's drops and its settings delete is not all-or-nothing, but `delete-api.md` says a node "keeps the whole index or none of it". The documents are gone while the settings and schema stay: GET of the index answers 200, and a recreate is refused (`Format invalid for text type: 7`). A retried DELETE answers 204 and clears it. The crash sweep covers only the pool's six steps, so A1's "kill -9 at each step" has no evidence for this step. | 261201-003918-f25d6a (the state was simulated: index directories removed while the node was down). `src/server/search_views.cc:1567-1596`, `site/src/content/docs/reference-guide/indexes/delete-api.md` | Either have startup finish the settings delete (record the index path with the dropped entry), or document the contract precisely (an unanswered DELETE must be retried; until then the schema stays) and add the view step to the crash sweep: kill after the drops, restart, retry DELETE, expect 204 and a recreate that types `user` anew. |
| F4 | yes | defect | A schema or settings load in flight across the DELETE re-caches the deleted index's schema after `SchemasLRU::forget` (Q4; the contributor's R8, left open). `load_foreign` and `load_metadata` insert whenever the slot is empty, whenever their read happened. `IndexResolverLRU`'s settings cache follows the same pattern after `invalidate_settings`. The stale entry lives up to `schema_pool_timeout` (3,600,000 ms by default), and in that time a recreated index refuses or mistypes a reused field. My 15 racing iterations did not hit the window; it is shown by reading the code, and a deterministic test would show it by a run. | `src/database/schemas_lru.cc:238-248, 266-278`, `src/opts.cc:54`; schema mode of 261201-003806-48d9a8 (15 clean iterations, window not reached) | Keep a per-key generation that `forget` (and `invalidate_settings`) bumps. A load records the generation when it starts and does not insert if the generation has moved. Test: a seam between the read and the insert forces the load to finish after `forget`; it fails without the generation check. |
| F5 | yes | gap | The round-2 fixes have no test in the suite. Their fails-without jobs rest on `tests/test_index_delete_http.py`, which ctest does not run: CMakeLists.txt registers only `sortable_xlang.py` as a Python test. CI therefore guards neither the `forget` fix nor the `UNKNOWN_REVISION` fix. | 261201-002314-866556, 261201-002316-8e8d0d; `CMakeLists.txt:1934` | Register the HTTP test in ctest. CMakeLists.txt is outside the file set, so the lead widens it, as the journal recommends. Alternatively, add a docs E2E example that recreates the index with a reused field of another type. |
| N1 | no | gap | A drop whose loop pin fails before the open runs `resolve` (busy, `too_many_open`) leaves `drops_[key]` behind. A later reader's open then deletes the index silently after the DELETE answered an error, and the settings stay. | `src/database/pool.cc` (`drop` loop, `take_drop`) | Take the entry back on that path, or delete only from the drop's own open. |
| N2 | no | gap | A crash past the move leaves `<key>` and `<index>/.__N` as empty directories: `finish_drops` removes only the moved files. The walk lists a directory that holds `.__N` as an index (index_pattern.cc:410-412), so a ghost name remains. Read only, not run. | `src/database/pool.cc` `finish_drops`; `src/index_pattern.cc:410` | Record the key in the dropped entry and remove its empty directories at startup. |
| N3 | no | nit | A group still open in the journal at the drop (status `stored` or `bounded`) keeps its files in `<journal>.deleted` forever, with a warning at every start: no index at a path will ever close it. This is a leak, not a resurrection. | `src/database/pool.cc` `finish_dropped` | Delete such a group at startup once no index can own it, or say so in the Limits section. |
| N4 | no | gap | The crash model is kill -9 only. Power loss is not exercised: whether the group's close record is durable before the rename, and `Host::delete_group` before `remove_all`. By reading, the worst case is a leaked closed group, not a resurrection. | `src/database/pool.cc:841-890` | Note it in the mechanism doc, or add a durability-lens crash model later. |

## Answers to the lead's questions

1. Crash safety at the pool level holds. No crash point resurrects records or desynchronizes the
   journal from the files, and `set_journal` finishes every partial delete idempotently. At the view
   level, a crash between the drops and the settings delete leaves the schema without documents
   until a retry (F3).
2. Concurrency breaks. A write that recreates the index during the DELETE leaves it wedged at 500 or
   without its schema (F2). A load in flight can re-cache the deleted index's schema (F4). Readers
   after the 204 saw no deleted documents in the contributor's HTTP test. I did not check the old
   documents separately under the writer race.
3. Nested indexes break. A one-shard parent's DELETE destroys a nested `<parent>/strata` index
   (F1). A child named anything else is kept.
4. Settings and schema: one path still serves a deleted index's schema, the race in F4. The
   settings delete itself races recreation (F2b).

## Not run

- A restart after the F2a wedge: I did not check whether the 500 survives one, though the settings
  documents are on disk.
- Power-loss crash points (N4), and TSan.
- A real kill -9 between the view's drops and its settings delete; F3 simulates that state.
- The race in F4 by a run.
- Sharded indexes under the writer race (the probes used the default five shards; F2a is the
  shard-records case).

## Notes

I ran as a subagent, not a session of my own, so the session-title rule does not apply.

## Re-check (fix round 1)

Commit: Xapiand:6ca49f73a3aa67d28103a49600790d58f1dee2c6
Verdict: CHANGES
Date: 2026-12-01

This is a scoped re-check of the diff 24585ea3e..6ca49f73a, the "Whole DELETE" design in
docs/mechanisms/index-delete.md, and the journal's confirmations. The fix-round proof jobs ran at
b3fbde3f0, whose `src/` is identical to 6ca49f73a's (only CMakeLists.txt, tests and docs differ),
so they count at this commit.

F1, F3, F4 and F5 are closed. F2 is closed for every writer that goes through the view's gate, but
one writer takes no gate: a foreign-schema save into a user index. A DELETE of that index still
leaves it with shard files and no settings (F6).

### Evidence I relied on

- 261201-012237-1893b3: ctest `test_index_delete` and `test_index_delete_node` pass. They cover the
  F2 gate, both F4 epochs, and F3's kill -9 at 7 points with a restart.
- Fails-without jobs:
  - F1: 261201-012241-79aa2a and 261201-012243-824a51.
  - F2: 261201-012244-1d0c3f.
  - F3: 261201-013553-24a0be.
  - F4: 261201-012248-c07e03 and 261201-012250-5988a8.
- 261201-012239-3b6384: my `race_probe_wedge.py`, 0 of 25 broken. Before the fix it found 13 of 25.
- 261201-024056-3fc689: `test_index_delete_http` runs as ctest #95 (the `tests/test_*_http.py` glob,
  CMakeLists.txt:1990), and CI's ctest steps run it.

### What I checked myself

Scripts are in `.scratch/xapiand/review-index-delete-correctness/`.

- 261201-025344-8471e2, three probes:
  - `gate_probe.py keepalive`: a writer's keep-alive connection stays open and idle while another
    client DELETEs. The DELETE answered 204 in 0.06 s and a read meanwhile 404. The gate is released
    when the request ends, not when the connection closes.
  - `gate_probe.py foreign`: inconclusive. It judged by SEARCH, and SEARCH of a missing index
    answers 200 with 0 documents.
  - `nested_strata_restart_probe.py`: creating `one1/strata` and `one5/strata` now answers 400
    (reserved). Its "FAIL after a restart" is the probe's own bug: it expects a child that was
    refused, so never existed, to read after the restart. Root-caused; not a finding.
- 261201-030015-1b2559 (`gate_probe_foreign2.py`): index `fa` keeps its schema in `fs/schema1`, and
  3 writers add a field per write, each saving the schema into `fs`, while `fs` is DELETEd. Writers
  stop at the 204. In 23 of 25 iterations, `fs` was left with all 5 shards' `strata` directories
  recreated, but no settings document, and GET `/fs/` answered 404. Data sits on disk under an index
  that is invisible until a later write re-saves default settings over it. That is F2's class
  (files without settings) through a writer the gate does not cover.
- Code read: the gate (`IndexGates`, index_delete.cc), `pass_gates` (search_views.cc:2327-2348), the
  intent recovery (`finish_index_deletes`, `finish`), and the epoch slots in both caches. Every
  insert into `schemas` and `resolve_index_lru` goes through `slot` or `store_settings`; the other
  `schemas[...]` uses only read. `invalidate_settings` has one caller, the delete, so a global
  counter costs nothing elsewhere.

### Findings

| ID | Blocking | Kind | Finding | Evidence | Fix |
|---|---|---|---|---|---|
| F1 | no | closed | A `strata` segment past the first is refused at the view (400) and at the pool's `resolve` with create, so the collision cannot be created. | 79aa2a, 824a51 (fail without); 261201-025344-8471e2 (400 on both); 1893b3 | (none) |
| F2 | no | partly closed | Closed for writes through the view's resolve helper: no wedge and no lost schema in 25 iterations, and the gate test fails without the gate. What remains is F6. | 3b6384 (0 of 25); 1d0c3f; 1893b3 | See F6. |
| F3 | no | closed | The synced intent is finished by the next start, with the gate claimed before anything is served. The crash sweep at 7 points ends whole, and fails without recovery. | 1893b3; 24a0be | (none) |
| F4 | no | closed | Each cache's epoch is read before the first read and checked under the cache mutex at every insert. The seam tests fail without either epoch. | 1893b3; c07e03, 5988a8; code read | (none) |
| F5 | no | closed | ctest registers the live-node test, and CI's ctest steps run it. | 3fc689; CMakeLists.txt:1990 | (none) |
| F6 | yes | defect | A foreign-schema save into a user index takes no gate. `save_shared` calls `resolve_index_endpoints(endpoint, true)` and opens with DB_CREATE_OR_OPEN, ungated. A write to `fa` whose schema lives in `fs` recreates `fs`'s shards during `fs`'s DELETE, and the DELETE's settings delete then leaves `fs` with shard files and no settings: invisible (GET 404) until a later write re-saves default settings over them. The design's claim, "a request that may create or write an index holds its gate", misses this writer. | 261201-030015-1b2559: 23 of 25 broken; `src/database/schemas_lru.cc:159-162` | Options: **(a)** take the foreign index's gate shared in `save_shared`. This acquires a second gate while holding the request's own, so take gates in a fixed order or show the ordering cannot cycle. **(b)** Fence creation at the pool, which covers every creator, current and future: `resolve` with `op.create` waits on, or refuses, a path whose gate is held exclusive. Test: `gate_probe_foreign2.py`'s race in the suite with 0 broken, plus a deterministic seam test that forces a foreign save between a drop and the settings delete. |
| N5 | no | gap | A DELETE whose first drop fails after the intent is written, for example EXDEV (400) or busy, answers an error but keeps the intent. The next start then finishes the delete (or fails it again each start), so an index the client was told could not be deleted is deleted at a restart. | `index_delete.cc` `finish_holding` (the intent is removed only on cancel) | Remove the intent when nothing was dropped yet and the error is final (invalid), or document "an errored DELETE may complete at the next start". |
| N6 | no | gap | If `finish` fails at startup, it logs and releases the gate with the intent kept, so the path serves the half-deleted state until the next start. | `index_delete.cc` `finish` | Retry on a timer, or keep the gate until it succeeds (and say so in Limits). |
| N7 | no | nit | `pass_gates` takes the gates of several paths in request order. Two multi-index writes and two DELETEs could cycle, since a waiting delete blocks new writers. Read only, not run; whether any write view takes more than one path is unverified. | `search_views.cc:2327-2348` | Sort the paths before acquiring them. |
| N8 | no | nit | The `.xapiand` exemption is a string prefix, so it also exempts user indexes named `.xapiandfoo`. | `search_views.cc:2333` | Compare `.xapiand` or `.xapiand/`, as the view's refusal does. |

### Not run

- TSan on the gate.
- Lua writers and the HTTP RESTORE view under a DELETE. Both resolve through the view helper by my
  reading.
- A control run without the DELETE to show `fs` keeps its settings. The settings were present before
  the DELETE (iterations 5 and 18 show the same index with settings 200 after a DELETE whose race
  missed the window).

## Re-check (ea7b407)

Commit: Xapiand:ea7b407d5cebc28edc5584adc392bd9140f519f0 (code at bcc3f8868; ea7b407 adds only the D185 citation in docs)
Verdict: APPROVE
Date: 2026-12-01

This is a scoped re-check of fix round 2 (F6, N7, N8, and R18/D185). The proof jobs ran at
28f8502d4, whose `src/`, `tests/` and CMakeLists.txt are identical to bcc3f8868's.

### Evidence I relied on

- 261201-032352-f54e0a: ctest `test_index_delete`, `test_index_delete_node` and
  `test_index_delete_http` all pass. Together they cover F1 to F5 and the new cases: a foreign save
  during a delete, the backstop, and reads that create nothing.
- Fails-without jobs:
  - 261201-032357-329450: no foreign gate.
  - 261201-032358-775eda: no backstop.
  - 261201-032400-650343: reads create the index.
- 261201-032355-f07250: my `gate_probe_foreign2.py`, 0 of 25 broken. Before this round it found
  23 of 25.

### What I checked myself

- 261201-045902-b206a5 at ea7b407, three probes:
  - `deadlock_probe.py`, 15 iterations. A parent `dlN` keeps its schema in its nested index
    `dlN/user`, a foreign path after its own, so its gate is taken in order. `dlN/user` keeps its
    schema in the parent, a foreign path before its own, so its gate is entered. Four writers add a
    field per write to both indexes while both are DELETEd at once. Every DELETE answered 204, no
    request timed out (30 s bound), and nothing answered 5xx. Some writes answered 400; I did not
    root-cause these, and the probe tolerates 400 by design.
  - `race_probe_wedge.py`: 0 of 25 broken (F2 regression).
  - `gate_probe.py keepalive`: DELETE 204 in 0.04 s.
- The gate order, by reading `IndexGates::write`, `enter` and `remove`, `foreign_gate` and
  `pass_gates`:
  - A writer waits behind an awaiting delete only through `write()`. A request takes `write()` for
    its own gates in sorted order, and for a foreign path only when it sorts after the request's
    own. A write view holds one index: any view resolving several paths throws "single indexes".
  - `enter()` waits only on a delete that holds its path. A holding delete has no writers on that
    path and waits on no gate, only on pins, the `.xapiand` settings index and the caches.
  - Every gate wait therefore either climbs in path order or ends at a delete that needs no gate.
    No cycle can close, including the case that worried the lead: a creator holding A waits on B
    while B's delete waits on A. A delete waiting for A blocks only `write(A)`, never `enter(A)`.
  - A self-foreign schema (`A/doc` in A) enters A while holding A, which cannot wait. Nested paths
    are separate gates, and `twitter` sorts before `twitter/user`.
- The backstop throws before `create_index_directory`, so it creates nothing. Every gated creator
  holds its gate, so a delete cannot hold that gate while the creator creates; only an ungated
  creator can meet the backstop, and it then gets a clean 503.
- R18: HEAD and CHECK resolve read-only, so they save no settings. Opening with DB_OPEN on a missing
  index now answers 404 and leaves nothing behind, so no half-created state. Every remaining view
  that opens with DB_CREATE_OR_OPEN is a writable or COMMIT view and holds its gate
  (search_views.cc:900, 978, 1080, 1501, 1643, 1762 at bcc3f8868).

### Findings

| ID | Blocking | Kind | Finding | Evidence | Fix |
|---|---|---|---|---|---|
| F1 | no | closed | Holds: `test_index_delete` passes, with the reserved-segment cases. | f54e0a | (none) |
| F2 | no | closed | Holds through the sorted `pass_gates`. | b206a5 (wedge 0 of 25); f54e0a | (none) |
| F3 | no | closed | Holds: the crash sweep passes. | f54e0a | (none) |
| F4 | no | closed | Holds: the epoch seam tests pass. | f54e0a | (none) |
| F5 | no | closed | Holds: `test_index_delete_http` passes in ctest. | f54e0a | (none) |
| F6 | no | closed | Every creator, `save_shared` and `load_shared` included, holds the gate of the path it creates, and the pool refuses to create a path a delete holds. The race is gone, and both mechanisms fail without their tests. | f07250 (0 of 25); 329450, 775eda; b206a5 (no deadlock with nested foreign schemas both ways) | (none) |
| N5 | no | gap | Still open: a DELETE that errors after its intent is written may be completed by the next start. | `index_delete.cc` `finish_holding` | As before. |
| N6 | no | gap | Still open: if finishing at startup fails, the gate is released with the intent kept. | `index_delete.cc` `finish` | As before. |
| N7 | no | closed | A request's gates are taken sorted and deduplicated. | `search_views.cc` `pass_gates` | (none) |
| N8 | no | closed | `index_path::internal` matches `.xapiand` exactly or as a first segment. | `index_path.h` | (none) |
| N9 | no | nit | `enter()` admits writers while a delete awaits the path. Steady foreign-schema traffic from indexes that sort after it could, in principle, keep a DELETE of a schema-holding index waiting. Each entered hold lasts one foreign load or save, and in b206a5 every DELETE ended. | `index_delete.cc` `IndexGates::enter` | Accept, or bound the delay in Limits. |

### Not run

- TSan on the gates.
- A schema chain of more than one foreign hop with deletes on both hops while pins are held.
  Cyclic schema references are refused, which I believe rules out the pin-wait cycle that
  would need.
- The 400s in `deadlock_probe.py` were not root-caused (the probe tolerates 400 by design).

## Re-check (4735a74)

Commit: Xapiand:4735a74056f1e91d4d43ccfdb8a58b56bf2908e9 (code at 809f6eb87; 4735a74 adds only the journal)
Verdict: APPROVE
Date: 2026-12-01

This is a scoped re-check of the CI fix after the approval at ea7b407. `write_intent` and
`remove_intent` (file I/O and fsync) now run through `in_chore`, a WorkPool chore, instead of on the
request's reactor or the control loop. The coverage pin change is not reviewed here.

### Evidence

- 261201-052149-8418ce at 4735a74: the slot rebuilt `xapiand` and both test binaries (its
  `bin/xapiand` contains `in_chore`). ctest `test_index_delete`, `test_index_delete_node` and
  `test_index_delete_http` all pass. The node test's kill -9 sweep includes the "intent" and
  "removed" steps, and its restart child runs the startup `finish` through the new chores.

### Answers

1. **The order and crash contract hold.** Each `in_chore` call is `co_await`ed before the next
   step. `ChoreAwaiter` resumes the coroutine only after `fn` returns, posting the resume to the
   awaiting scheduler. So the intent is written and synced (with its rename and directory sync)
   before `finish_holding` starts at index_delete.cc:449-450. It is removed only after "forgotten"
   (index_delete.cc:384). On the cancel path, the intent is removed before the cancellation is
   rethrown (index_delete.cc:360-362).
   - **Errors.** An exception thrown inside the chore is caught in `ChoreAwaiter::invoke` and
     rethrown from `await_resume`. A failed write throws from `run` before any drop, as before.
   - **Cancellation.** The `catch` now stores the `task::cancelled` and breaks, because a coroutine
     cannot `co_await` inside a handler. It then removes the intent in a chore and rethrows the
     same exception. `dropping` is still false there, so no shard was dropped. This matches the
     old `remove_intent(); throw;`, and a `remove_intent` error still replaces the cancellation as
     it did before.
   - **The token.** The request's token does not reach a chore. Only teardown's
     `IndexChores::cancel_all` drops an unrun chore, which resumes it with `task::cancelled`.
   - **No new concurrency.** The gate `hold` lives in `run`'s frame from `gates().remove(path)`
     until `finish_holding` returns, and at startup in `finish`'s frame until `gate.release()`.
     Every chore runs inside that span. A second DELETE of the path, or a writer, waits at the
     gate while the intent write is in flight, exactly as it waited during the synchronous write.
2. **Startup is unchanged.** At ea7b407, `finish` did not complete before serving either.
   `finish_index_deletes` (pool.cc:786-796, unchanged) claims each pending path's gate
   synchronously in `set_journal`, before anything is served, and posts `finish` detached to the
   control loop. That gate is what keeps requests out, and docs/mechanisms/index-delete.md says
   so. The chores run inside the held gate. A chore error, or a `task::cancelled` at teardown, is
   caught by `finish`'s `catch (...)`, which logs it, keeps the intent and releases the gate (N6
   as before). The restart child in 8418ce runs this path and passes.
3. **No new lifetime hazard.** `[&]` captures `intent` and `pool` (the caller's frames) and is
   moved into the `std::function` held by `ChoreAwaiter`. That awaiter lives in the suspended
   frame of `IndexChores::run`, which `in_chore`'s frame awaits, which the caller awaits. No frame
   is resumed or destroyed before the chore resumes it. `in_chore`'s own `IndexChores` outlives the
   await, and its destructor reaps the WorkGroup on a worker when inside a loop. This is the same
   shape as the existing per-call chores (pool.cc:1082, shard.cc:1126, search_views.cc:2405). The
   only residual case is a task destroyed on a stopped loop while its chore still runs past
   `cancel_all`'s limit. That case is shared by every chore, and debug builds catch it in
   `~IndexChores`.

### Findings

| ID | Blocking | Kind | Finding | Evidence | Fix |
|---|---|---|---|---|---|
| C1 | no | closed | The intent I/O runs in a chore, and every step awaits it in order: durable before the first drop, removed after the caches are forgotten, under the held gate. | index_delete.cc:326-334, 345-362, 384, 449; 261201-052149-8418ce | (none) |
| C2 | no | closed | A startup `finish` still runs under the gate claimed in `set_journal` before serving, which is unchanged. | pool.cc:786-796; index_delete.cc:455-463; 8418ce (restart child) | (none) |
| C3 | no | gap | The cancel-before-the-first-drop path (store, chore remove, rethrow) has no test, at ea7b407 or now. No test fires the request's cancel token during a delete. Reading shows it equals the old path. | index_delete.cc:352-362; `grep cancel tests/test_index_delete*` is empty | Optional: a node test that disconnects during the first drop's pin wait and checks the intent is gone and the index is whole. |
| C4 | no | nit | At teardown, `cancel_all` can drop the cancel path's remove chore unrun. The intent then stays, and the next start completes a DELETE the client cancelled. A kill -9 at the same point does the same thing (N5's class), and the request was never answered. | index_delete.cc:361; pool.cc `ChoreAwaiter::cancel` | Accept, as N5. |

### Not run

- A probe of the cancel path (C3). Reading left no concrete doubt, so I wrote none.
- TSan and the strict async check on the new chores. CI's strict check runs at the head.
