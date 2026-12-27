# indexing-allocations: journal history

Doing entries trimmed from the journal, oldest first.

- Design step (strong, high): docs/design/indexing-allocations.md. Full by-layer count at the A3 baseline
  (Xapiand:fda5726eb) queued as job 261223-142415-3b03b8 (probe, .scratch/xapiand/indexing-allocations/:
  counts_all.sh, sites_all.py classify every count_interpose site, not the top 60).

- Job 261223-142415-3b03b8 done: 306.3 / 438.5 per document (merges vary by run: 28.6 vs 14.2 on C-logs); layers in
  the design's table (reclassified on the job's binary with the fixed layer order). Design written: class = every
  layer owns a per-document copy (node per element, grown from empty, copy at hand-off); mechanism = four scopes
  (batch region, thread scratch, entry views, write buffer) and flat structures; steps S0-S6 reach about 29 / 46.

- Design review CHANGES (B1-B4, N1-N10; .campaign/xapiand/reviews/indexing-allocations-design.md). Revision 1 of
  docs/design/indexing-allocations.md: region per pending generation (L1, peak 2 x (P + R + width x B), test in S3);
  msgpack in-block links borrowed (L4); strata's contract for the write buffer, hooks, replay, core key/stored (D4,
  L5); `Fields` in the frame, L2 table; N1-N10 folded; recount: about 55 / 83 after S6 (not 29 / 46). Mapping in the
  design's "Revision 1".

- Re-check 1 CHANGES (B5, N11-N14). Revision 2: the bound charges region growth once per round in `pend_range`
  (tails, stragglers, re-prepares), chores hand tails back, swap with nothing pending; S3 peak test at
  `objects_per_prepare = 1` and a schema change every round; `_parent` from the block's owning alias (N11);
  `_region` declared first (N12); 8-key first block, margin uncertainties, conditional S7 (post, `take`) (N13);
  `finalise_write`'s map in S0 (N14): S0 274.0 / 412.0 ... S6 53.6 / 81.8. Mapping in "Revision 2".

- Re-check 2 CHANGES (B6), re-check 3 CHANGES (B6's test, B7, N15, N16); lead's converge ruling 2026-12-24.
  Revision 3 (master merged first, Xapiand:ff9d382fc): Limits' class table, one row per allocation a pended
  `Admitted` holds; one rule, `outside(one)` for every pended object plus `held_bytes()` off the region, checked
  against `pend_range` (:3664, :3685) and `take_one` (:3741); the term stays a heap string charged on both paths;
  the whole `engine::Document` moves to the document's resource (D3.1). Sweep found two more sites: apply-time changes
  (finalise's record shard.cc:330/:489, issued key :492 and strata/shard.cc:961, `stamp_version` :963) grew the
  applying region uncharged, so D3.3 writes them into the command's log form (shard_group.cc:126) and L1.5 seals a
  region at its swap; `_pending_terms` views point at the native's key, not the tuple's SSO term (D3.5). S3 tests:
  the identity (4 mutants), the seal, the count cell. Step counts unchanged (wrapper sites already in S3's row).


- Re-check 4 CHANGES (B8, N17-N19); lead's ruling 2026-12-24 (fix (a), no allowance). Revision 4: D3.3's rule "the
  apply never writes to a pended document; every change is an argument of `serialize_into`", carried by the
  `PreparedWrite` (+`record`, `id_slot`; pre-prepare changes via `WriteArgs`), with a site table: the reviewer's 12
  plus 4 from the sweep (handler.cc:2199, :2220 serial path; shard.cc:1234; stamp_version from strata :873, :930).
  Sweep: grep every engine::Document/StrataDocument mutator in src/database/, src/engine/ at cefb15630, trace each to
  `apply_range`'s slice writes (shard.cc:1557/:1570/:1692) or the serial `apply` (handler.cc:3148). `DB_SLOT_SHARDS`
  becomes a placement argument. Group-less write applies from its log form on the heap (shard_group.cc:375's path).
  N17 measured `error_bytes` via one `Admitted::fail`; N18 move assignment adopts the source's resource; N19 Debug
  key assert in `pend`. S3 seal runs: new id (1 and 2 shards), 2-shard keys, stored blob, slice replace, group-less;
  mutant at :3324.


- S2 (strong, high), design accepted at Xapiand:7d4eb2b6c; master merged (Xapiand:6c49dc4dd). Counted test:
  tests/test_indexing_restructure_counted.cc (libmalloc's logger hook, every malloc/calloc/realloc as count_interpose
  counts; prepare cell = `prepare_plain` on this thread, take cell = `DocIndexer::index` with every write pending, all
  threads; a scripted-prepare cell for L2). `prepare_plain` moved out of handler.cc's anonymous namespace (handler.h) so
  the cell counts the real prepare. msg-1405, msg-1407 to the lead: the file set names src/database/schema/schema.h
  (map_values is in src/database/schema.h) and S2 needs src/multivalue/generate_terms.h (doc_field).

- Parent counts (Xapiand:750694f19, local run under quiet light): prepare 130.62 / 103.91, take 132.85 / 107.16 per
  C-logs document / C-wiki article. Bounds per the rule: prepare 103.32 / 85.31, take 103.55 / 86.56. Scripted cell:
  50 of 50 scripts ran, 49 resumed on another thread (sync_wait resumes on its own thread, so the cell spawns on a
  two-thread ping-pong scheduler). Job 261224-070349-c3eca3 queued at Xapiand:750694f19 (`--fails-without --force`:
  the lead asked for it at the first commit; the tool holds `--for` jobs until State is ready for review).


- Finding (build-test 261224-074434-2dc1e3 at Xapiand:d5764bedb, ASSERTS=ON): test_indexing_restructure_counted aborts
  at src/lua/processor.cc:931 `assert(owner == std::this_thread::get_id())` (its "scripted:" line is lost with the
  abort's stdout buffer; the log shows only the assert). Root cause: the test's driver, not production (question 2).
  - The hop: Processor::operator() passes :890, then a light scope moves to the heavy lane at :896
    (`schedule_on{task::current().with_heavy(true)}`); PingPong (the test's scheduler) has no `post_heavy`, so the
    hop falls back to `post`, which queues on the other thread; `run` then completes there and :931 fires. The
    owner rule is master's (src/lua/processor.cc:865/:890/:931, Xapiand:ad3f375b9 and 309df5cf1, 2026-11-16; src/lua
    unchanged on this branch), and the cache is thread_local (processor.cc:567).
  - Production never resumes a prepare elsewhere: a Reactor is one io_context on one thread (reactor's
    docs/mechanisms/sessions-and-schedulers.md, "Scheduler ownership"); sessions spawn on `reactor.scheduler()`;
    a heavy hop posts to the same asio_scheduler's demoted queue (.deps/task-src/task_asio.hh:86-88); reads hop to
    the group owner and back `home` (shard_group.cc:870/:888, shard_group.h:300/:306); Debug's `counted()` returns to
    the loop (host_asio.h:221/:233). In `take`, scripted objects take `prepare_inline` on the loop (handler.cc:3090,
    :3693, :3740); chores run only `prepare_plain` (handler.cc:2994-3004, `sync_wait`, no script, no suspension).
    The PingPong pattern is new on this branch (Xapiand:750694f19), so no master job applies.
  - Fix (test only, Xapiand: tests/test_indexing_restructure_counted.cc): `test_scripted_prepares_interleave_on_one_loop`
    runs 50 scripted prepares on one io_context + asio_scheduler + AsioHost (bound like a reactor), each with its own
    DatabaseHandler as a request has; checks all ran their script, all started and ended on the loop's thread, and
    more than one was in flight (they suspended and interleaved, the case L2's guards catch). The design's S2 row now
    names that test. Endpoints resolve off the loop (`endpoints_of` sync_waits; the blocking guard fired on the
    loop). Local, ASSERTS=ON RelWithDebInfo build-asserts under quiet light: "scripted: 50 of 50 prepares ran their
    script, 50 on the loop's thread throughout, 50 in flight at most", OK 8 checks (Xapiand:fad1a76b1).



- S2's other jobs (moved from Evidence, 2026-12-24): 261224-074434-2dc1e3 (build-test at Xapiand:d5764bedb) failed
  only in the scripted cell's test-driver assert, fixed at Xapiand:fad1a76b1. 261224-103356-b9a1cb (rerun of a3cc1f)
  runs the old cell under Debug and aborts the same way; it needs a rerun at the head. 261224-074422-f350c0
  (fails-without submitted at the head, so it ran S2's code and passed: proves nothing; replaced by 33a0c8 at the
  mutant). 261224-074124-66af43 (server count at S2) failed before counting: submitted without `--ref CH=...`
  (counts_all.sh:14, `JOB_REF_CH: unbound variable`); resubmitted as 261224-075321-832763. 261224-070349-c3eca3
  (counted test at the design-row bound failed at its parent, as it must; superseded by the ruled bound),
  261224-074133-940a1b (build-test at Xapiand:f7c1f3c81, superseded). Local iteration at S2 (not evidence): harness
  check OK 109 checks; counted 107.32 / 90.08 prepare, 108.47 / 91.29 take.
- S3 (strong, high), at Xapiand:dd0311d16. Built in S3's set (document.{h,cc}, strata/document.{h,cc}, S2's):
  D3.1 (`engine::Document` and `StrataDocument` over a `std::pmr` resource: allocator-aware `Field`, `NativePtr` with
  a resource deleter, the exact copy `Document(const Document&, resource)`, the move assignment that adopts the
  source, `moved_from()`), D3.2's `values_` (a flat vector sorted by slot), the thread builder (index.cc: a
  `BuilderLease` over a thread pool resource, released past 1 MiB; the copy-out at `co_return` into the resource
  `Schema::index`'s caller names), the `Region` (handler.h/.cc: 64 KiB blocks, a chore's `Lease`, tails handed back,
  live and peak stats), and L1 in the indexer: `_region` before `_pending` (N12), the rotation in apply_pending
  (also with nothing pending once the region took bytes), the round reading `_region` at its start (L1.2), stragglers
  dropped after each `accept` (L1.3), the growth charged in `pend_range`, `pend`'s one rule (every pended object:
  `sizeof(Admitted)`, its term, a zone chunk per body and per changed schema; `held_bytes()` off the region), Debug
  checks at the swap (no live document of the region outside `_pending`) and in `pend` (current region or heap).

- S3 counted, local (quiet light, Release, sites): prepare 70.04 / 54.33, take 71.18 / 55.53 against the bound by the
  S2 rule (parent less S3's row as the cells hold it, to about 1, plus 1): 66.01 / 55.09, 67.27 / 56.41. C-wiki passes;
  C-logs misses by 4.0 / 3.9: `DocField::name` and `DocValue::bytes` stay `std::string` (6.0 per C-logs document,
  2.1 per article), because strata/shard.cc's `fill` and strata/values.h build `std::string`s from them, outside the
  set. Per-site table: docs/perf/indexing-allocations.md, "S3". Bound written by the rule, not moved.

- S3 region test (tests/test_indexing_restructure_region.cc; its indexer on a loop bound like a reactor's, prepares in
  IndexChores of the pool, so rounds race past schema changes): N12 (an indexer destroyed with 300 writes pending,
  live region bytes back to zero), L1.3 (a schema change every 5th object, 4 per prepare, bound 1: 2264 / 2336
  stragglers dropped, counted by `stats.stragglers`), L1.2 (bound 1, 2 per prepare: every round overlaps an apply).
  Local, quiet light: Release OK 17 checks; Debug+ASan OK 17 checks. Mutants (refs/scratch/indexing-allocations/,
  Debug+ASan, local): s3-mutant-stragglers (no drop) aborts on the swap's L1 assert (handler.cc:3593);
  s3-mutant-overlap (`when_all(pull_round, apply_pending)`, the round reads the region before the swap)
  heap-use-after-free; s3-mutant-n12 (`_region` after `_pending`) heap-use-after-free in `~Admitted` at the
  indexer's destruction.


- S3 round 2 (design check CHANGES at Xapiand:c2479a501; the lead's amended ruling, Decisions), at Xapiand:de12a2285:
  B2: apply_pending takes `region` before `objs`. N17: `Admitted::fail` sets `error` and measures `error_bytes`
  (ERROR_OBJECT 512 with a `static_assert` on `Exception`, the message and context made at once, `runtime_error`'s
  `what()` copy); its six sites and two resets go through it; `pend` charges it. Seams: `fail_on_field` (a prepare
  fails with the field's string as its message), `at_swap` (before the rotation); stats `largest_round` (R),
  `widest_round` (`width`), `largest_apply_growth` (Q, the D3.3 interim's growth after the swap); a test view
  (`for_each_pending`, `region_taken`, `region_resource`, `admitted_size`). Tests in the region file (IR_REGION_ONLY
  selects tests): B2's unwind (a Chores whose flush throws before `fn`, 300 writes pending, `commit`), the peak with
  the charge's identity at each swap in three runs, the count cell; the move's count in the counted test. Fixed
  tests/test_engine_document.cc:199 (the flat values against the model's map), the build-test 0007e8 failure (lead's
  message). Local (quiet light): Release and Debug+ASan region test OK 76 checks; identity holds at all 60 / 107 /
  282 swaps; peak 1.38 / 1.13 / 1.75 MiB under 3.56 / 2.94 / 3.52 MiB; Q 0; count cell at most 7 pending at
  138 KB per document; move 0 allocations for 20,000 / 5,000 documents; counted bounds hold (70.04 / 71.17, 54.33 /
  55.53); s3-mutant-b2 under ASan heap-use-after-free in a pmr string (exit 134). Numbers in
  docs/perf/indexing-allocations.md, "S3: the regions' peak, ...". Mutants (refs/scratch/indexing-allocations/):
  s3-mutant-b2 (old order), s3-mutant-held-all (`pend` charges `held_bytes()` for every document),
  s3-mutant-inline-uncharged (no `held_bytes()` on the inline path), s3-mutant-error-uncharged (no `error_bytes`).
- S1 redesign under D227 (design assignment), docs/design/indexing-allocations.md D2, L4, the N16 sentence, S1's row,
  Revision 5: main's ownership over one pool per map (msgpack-map-blocks bake-off candidate (b), msgpack:d742bf3;
  msgpack docs/design/map-ownership.md at msgpack:a1e93c8). Every link owns or is weak; the pool owns only its
  chunks, so no cycle; parts moved out hold a pool count. Count per map stays one (walk 10 / 6 per document against
  the block model's 11 / 6, main 65 / 41), so S1 stays 232.0 / 376.9 and A3's margins 5.4 / 9.3; CPU 31% / 26%
  above the block model, 1.44x / 1.25x faster than main; held 26,168 / 15,688 bytes per document.
- S1 re-check 5 (CHANGES at Xapiand:2015f52d2; B1, N27-N32), at Xapiand:e77070809: B1 fixed by grow-only buckets
  on the candidate msgpack:4da816d (branch quest/xapiand/msgpack-map-blocks-b-grow-only from d742bf3, pushed):
  `_init_map` rehashes only when bit_ceil(max(4, capacity)) is over `bucket_count()`; alloc_test's new case (a value
  refilled 1,000 times with maps of 512 and 1 keys keeps no allocation) passes, and keeps 4 chunks with the condition
  removed (local, quiet light). D2.1 says why (no new state, same count); D2 test 6, S1's row, Revision 6. N27-N32
  edited in place: D2.3 new S1 work; two pools per held part; Costs from Xapiand's load (the reviewer's jobs); the
  remainder and Q2 (a) name the pool; the exact first chunk listed; test 2's mutant `Pool::release()`.

## Rulings of S2 and S3 (moved from the journal)

- S3 round 2: tests/test_engine_document.cc is outside the file set; fixed at the lead's message (build-test 0007e8).
- S3 round 2: the identity test measures a pending document by `held_bytes()` (the sum the design's `for_each_held`
  would visit); no per-container visitor is added. Its run with a schema change per document uses P = 8 KiB, so the
  100 × P stream (about 1,100 documents, one schema write each) stays short.
- S3 round 2: `error_bytes` counts a located exception's type inside ERROR_OBJECT (the string is protected and short).
- S3 round 2: the region test selects tests by IR_REGION_ONLY, so each mutant's job runs only the test it must fail.
- Lead's rulings on S3 (2026-12-24, message during the round): (b) S3's C-logs bound is the measured count plus one,
  71.0 prepare / 72.2 take (local count at Xapiand:f26cd00ee: 70.04 / 71.18; job 261224-115641-14e836 counts it at
  that commit); S5 takes the 6.0 of `DocField::name`, `DocValue::bytes` and `fill`'s copy (strata/shard.cc is quest
  drop-open-verify's). (a) D3.3, L1.5's seal and its test, N20 and N21 move to S5 after log-full-turn; the interim
  is stated in the design's build order. Both recorded in docs/design/indexing-allocations.md ("Build order").
- S3: the builder is a thread_local `engine::Document` over a thread `std::pmr::unsynchronized_pool_resource`: its
  `clear()` keeps vector capacities and the pool recycles the strings and nodes a document frees, so the walk
  allocates nothing once warm; released past 1 MiB (L2's 1 MiB rule), with S2's taken/released Debug guards.
- S3: the copy-out stays in `Schema::index`'s `co_return` (the design's :402), the resource a defaulted last
  parameter (heap for the inline path and tests); `finish_prepared`'s record then lands in the region through the
  chore's lease, exact.
- S3: `Region` allocations with no lease on the thread take the region's lock: the apply's writes into a pended
  document (until D3.3) are thread-safe and stay in the rotated region, released after `objs.clear()`.
- S3: one `Region` object per generation (`make_unique` at the swap); `stats.stragglers` counts L1.3's drops so the
  test proves its case ran.
- Lead's ruling (2026-12-24, option (a)): S2's counted bound is the parent's count less S2's rows as each cell holds
  them, plus one per document: prepare 108.30 / 91.04, take 109.53 / 92.29. The record row's out-of-cell 4 and the id
  row's last copy are S3's (hand-off in docs/perf/indexing-allocations.md, "S3: what S2 hands it"); the server count
  at S2 stands beside the design's 201.7 / 355.2.
- S2: `map_values` becomes `SlotValues` (schema.h), a member of the Schema like the map it replaces: one walk uses a
  Schema at a time and nothing in it crosses a suspension, so it keeps its capacity per Schema with no guard. Sorted
  and deduplicated per slot at `take`, the order and bytes `std::set` gave (identity harness proves it).
- S2: the scripted cell drives prepares the way a reactor does (one loop thread), not on a two-thread ping-pong
  scheduler: production never moves a prepare between threads, and the Processor's owner rule (master) forbids it.
- S2: the record scratch (data.cc) is one thread_local pair (packed object, record) behind `ScratchLease`, whose Debug
  asserts are L2's guard (not taken twice; released on the taking thread); capacities above 1 MiB are dropped.
- S2: `finish_prepared` no longer mutates `data`: `Data::record_with(object)` writes the record `set_obj(o, false)` then
  `flush()` would, straight from scratch, copied once into the document.
- S2: `Locator::serialize()` (one caller) becomes `serialize_into(out)`; the locator lists are an inline vector of 2.
- S2: `_pending_terms` is `PendingKeys`, views of the native document's key (stable: `native_` is a unique_ptr held by
  the pending Admitted until `apply_pending`'s swap clears the set) or of `NEW_NUMERIC_KEY`; N19's assert in `pend`.
- S2: `doc_field` names a field under 128 bytes on the stack.
- Fix round after the correctness review (CHANGES B1, B2; the lead's Decision of 2026-12-25): merged origin/master
  (Xapiand:9c4c95b2b, no file of the set); B1 part one, msgpack pinned at c3a7b36 (msgpack main's head, holds the map
  pool; Xapiand:43078e009); B2, `test_seal_stored_blobs` (Xapiand:9d6194fcc) with its mutant b2-blobs-heap
  (Xapiand:35ab8c11a, refs/heads/mutant/indexing-allocations/b2-blobs-heap: objects with a stored blob prepared on the
  heap, so they skip the region); N2's placeholder filled (job 261224-075321-832763: 219.38 / 363.81).


- S6 pin bump (2026-12-25): merged origin/master at Xapiand:cbe17c803 (campaign files only: MAP, hunt, state, the
  prospect-merge-positions journal and review); prospect pinned at 00012a9 (prospect-merge-positions: one positions
  reader per merge input, reopened per term; de44b66), Xapiand:7e7eb1639. strata b0d2321f, consensus bc89f1a,
  msgpack c3a7b36 unchanged; prospect's own pins did not move (0113374..00012a9 touches no CMake file).

## Rulings of S5, S5b and S1 (moved from the journal)

- msg-2 (the S5b probe's caller list, to the lead): informational; no caller was outside the set, nothing changed.

- msg-1473, msg-1475: granted (pool.h, shard.h, test_group_prepare.cc in the set); S5b started. The lead's later
  message put tests/test_engine_strata.cc in the set too (answering my msg-1, the finalise hook's change).
- S5b, D3.3: prepare writes nothing into the document. `WriteArgs::record`/`id_slot` carry the caller's changes
  (`issue_id`, `stage_blobs`), `finalise` returns a record (`std::optional<std::string>`), and the handler's id
  placement is `IdPlacement`, an argument of `replace_document_term`/`do_replace_term`/`SliceWrite`, so
  `DB_SLOT_SHARDS` is never written. `Document::get_data()` returns a view (the record finalise reads, no copy).
  `serialize_into` sizes the log form in a first pass and writes it in a second. The group-less write and
  `engine::Shard::write` apply `Document::logged` (the log form on the heap), one mechanism with the group path.
  The failed push's restore goes away: the document never changed, so a retry stages from it again.
- S5b probes run at a commit-tree ref (wip/indexing-allocations/s5b) while S5a's evidence jobs are queued at
  661c87eb5, so the head does not move past them.

- S5a (2026-12-25): merged origin/master (Xapiand:4e2bd4d86's shutdown-applies-race) clean at Xapiand:17ce08d80.
  Pins: strata b0d2321f (strata main's head, holds 159c2ff6 and b0d2321f), prospect 0113374 (main's head),
  consensus 2aa14c6 (the lead's). D4's arrays come from the transaction's `view_storage`, not a member vector: it is
  strata's one storage for views, kept across a run's refills and freed when the group idles, so an open group holds
  none of it (design D4 edited). The restamp keeps its `Data` decode (rare: a key's version moved since prepare).
  The pin bump is two commits, not one: two tests outside the file set (msg-1472) follow in the next.
- msg-1472: the lead added tests/test_group_chunk.cc and test_restore_batch.cc; their change is Xapiand:205c4ea1d.
- msg-1474 (lead ruled (a)): consensus stays at bc89f1a here; 2aa14c6 needs cert-ca-replace's identity.cc
  (src/cluster/identity.cc:372, probe 261225-120638-e3dfbe failed there). Reverted at Xapiand:661c87eb5.
- Probe 261225-120506-745130 shows cancelled: `campaign job submit` replaced it when I queued 120638 at the
  next commit (the tool's "a --quest job cancels the quest's queued jobs it replaces"); I ran no cancel. From here
  a new probe goes in only after the previous one ends.
- S1 B1: grow-only buckets over free lists for arrays (D2.1): no state, the same count, a refill skips two rehashes.
  The candidate is a new msgpack branch, quest/xapiand/msgpack-map-blocks-b-grow-only (4da816d); map-ownership.md
  (on the block model's branch, msgpack:a1e93c8) is left as the bake-off's record, its :138-140 superseded by D2.1.
- Converge round (the lead's 2026-12-25 converge ruling; reviews/indexing-allocations-architecture.md sections 2-4):
  merged origin/master at Xapiand:765d7ca33 (campaign files only). CI: harness/async_allowlist.tsv classifies the
  Region's four lock sections (one row, count 4) and :5's lock_shard count is 24 (Xapiand:bf29849bd; async_check
  --strict locally: 0 unclassified). D3.3's guard (Xapiand:a9e1c7603): each pended document sealed beside
  region->seal() in Debug; engine::Document's field/clear and StrataDocument's add_term, add_posting, set_key,
  add_value, set_data, clear, stamp, unserialize_from assert it. Mutants on it: guard-finalise-on-doc
  (Xapiand:8bce09e6b, b9ed5cc08's write-back) and guard-b2-placed-record (Xapiand:81064e577, `stage_blobs` setting
  the placed record on the document), refs/heads/mutant/indexing-allocations/. The A3 proof as a pass/fail test,
  tests/test_indexing_restructure_a3.py (Xapiand:0dff4cd42). S7 is out of the quest (hunt row): not started.


- Converge round, the surviving guard mutant (a1e606): root-caused (Rulings), no seal change. Merged origin/master at
  Xapiand:6fad13df5 (docs/dev/explore and campaign files; no src, tests, CMake or harness file since 122c88325). New
  mutant guard-finalise-in-encode (Xapiand:ba61647a3, refs/heads/mutant/indexing-allocations/: the slice's encode chore
  writes finalise's record back, src/database/shard.cc:1845). Docs: design D3.3's finalise row names both sites, L1.5
  item 5 the document seal, S3's row the two finalise mutants; perf doc, "A3's proof at the head".



## Moved from the journal, 2026-12-25 (the B9 round)

- Converge round, the second survival (95e2b5): case 1, no seal test reached `finish`'s finalise. Probe
  261225-192308-5c045d (Xapiand:81609770a, new checks in seal_run: shards placed, serial writes) printed
  "region_seal_two: 1 shards placed of 2 ... 0 on the serial path": every 2-shard seal run (two_shards and the
  blob run's second) indexed into one shard. Cause: seal_run passed `number_of_shards` at the top of the create's
  request (tests/test_indexing_restructure_region.cc:603-605), and the resolver reads a request body's `_settings`
  only (src/index_resolver_lru.cc:529-543 `request_settings`, called at :617 and :633), so the index got the node's
  `--shards 1`. Identical 8791 counts: the same stream on the same one-shard path. Fix (Xapiand:70923f3aa): the
  settings under `_settings`; seal_run checks `endpoints_of(index).size() == shards` and
  `stats.serial_after_join == (shards > 1 ? issued ids : 0)` (Xapiand:81609770a), so a run that misses its path
  fails. Sweep (class: "a seal run reaches the path its shard count names"): the only resolve in tests passing
  settings is :142's; the blob seal's 2-shard run had the same miss and is fixed by the same line. Trace of the
  2-shard path once placed: apply_range splits at each new numeric id (handler.cc:3612-3624) -> apply_serial (:3337)
  -> apply (:3318) -> DatabaseHandler::replace_document_term (:2188, `new_id_shard`) -> Shard::replace_document_term
  (shard.cc:2165) -> do_replace_term (:1311, `deferred` null, so `args.finalise` set at :1342; `issue_id` sets
  `args.record` raw at :473-500) -> write_document (:1228) -> strata Shard::prepare (strata/shard.cc:1189) ->
  prepare_write's replace_key (:999) -> `finish` (:648-656), where finalise_write returns a record for a raw main
  locator (shard.cc:297-334): the mutant's line runs on the sealed native. Mutants rebuilt on the head:
  guard-finalise-on-doc-3 (Xapiand:0d0456579), guard-finalise-in-encode-2 (Xapiand:66d9a1ec6).

Evidence rows before the B9 round (their jobs ran at older code; the fails-without results the brief lists still hold):

| Criterion | Evidence |
|---|---|
| A3 | not yet: A3's counting job runs at the landed head (design, "Proof of A3": three loads, the median, peak RSS beside master's). At Xapiand:1c0fcfde9 (S5's names and values; journal e50349d85), all pending: 261225-040128-d6d43e (counted test at the S5 bound, 65.06 / 66.19 and 53.23 / 54.43; local 64.08 / 65.21 and 52.22 / 53.42), 261225-040145-8e12ca (the same `--fails-without` at the mutant mutant/indexing-allocations/s5-pmr, Xapiand:105cd8622: S5's four sources and its resource test reverted, the bound kept), 261225-040146-a49f2d (test_engine_document's `test_names_and_values_in_the_resource`, engine_fields, engine_strata, memory_floor, turn), 261225-040128-fa85dc (identity harness, both corpora), 261225-040128-a8343a (region test, Release), 261225-040129-266392 (counted and region, ASSERTS=ON), 261225-040129-91cce0 (region test under ASan), 261225-040130-85f0ff (Debug: scripted prepares with scratch guards), 261225-040155-99625d (server count by layer, counts_all.sh), 261225-040157-385157 (build-test, `campaign verify`). TSan: S5's piece adds no concurrency (strings inside one document's resource). S3's mutants at refs/scratch/indexing-allocations/ (8b42aa, 5cbe16, 457731, c84b78) and S2's (33a0c8) hold: S5 changes none of the code they revert |
| A3, S5a (strata b0d2321f, prospect 0113374; D4's Xapiand half; Xapiand:661c87eb5) | passed: 261225-123659-fe4341 (refill: 12 allocations at the first entry, 0 over the 63 after; log form equals fill; Release), 261225-123703-6d3260 (mutant s5-jc-copy, Xapiand:2fc4711af: FAIL, 15.6 per document), 261225-123705-3e875c (ASan clean), 261225-123709-52dbb6 (mutant s5-moving-positions, Xapiand:326daa0ec: ASan heap-use-after-free), 261225-123723-3c1ccd (turn, log-full-turn, journal replay, group digests, identity harness: logs and wiki inputs unchanged). Measurement 261225-123724-0d4eba against 261225-044832-8d1ff0: logs 174.25 to 95.83 allocations per document, wiki 336.63 to 124.95 (docs/perf/indexing-allocations.md, "S5: the pin bump") |
| A3, S5b (D3.3, L1.5's seal, N20, N21; Xapiand:096faf984) | pending: 261225-132951-6c81eb (Release: engine, group, turn, replay tests, counted prepare/take at the bound, identity harness), 261225-132953-2b69da (Release region tests: no growth after a swap, peak at 2 x generation), 261225-132955-b481d2 (Debug, the seal's assert), 261225-132957-cc4939 (ASan), 261225-133007-18204b (`--fails-without` at mutant/indexing-allocations/s5b-shards-slot, Xapiand:272de93b6: the shards slot written on the pended document), 261225-133013-5b47bc (`--fails-without` at s5b-finalise-on-doc, Xapiand:b9ed5cc08: finalise's record set on the document, Debug), verify build-test 261225-133029-456278. Measurement 261225-133022-518999 (counts by layer, beside 261225-123724-0d4eba). Probes 261225-124903-84c92f (full Debug build: 641 of 643 targets, the one error mine), 261225-132645-b873a3 (seal runs pass: 120 issued ids each, growth 0) |
| A3, fix round (B1 part one: msgpack c3a7b36; B2: test_seal_stored_blobs; Xapiand:9d6194fcc) | passed, all 8 (count 561b50: logs 47.72, wiki 94.44 per document): probe 261225-135216-eb299e (full Release test build at the pin, keep going; the blob and one-shard seal runs). Each waits on the probe (`--after`): 261225-135425-be1e6c (Release region tests, the blob seal on 1 and 2 shards included), 261225-135430-24eace (`--fails-without` at mutant b2-blobs-heap, Xapiand:35ab8c11a: test_seal_stored_blobs must FAIL its count of blob documents pended in the region), 261225-135455-34f2bf (Debug: the seal's assert, region tests, engine_strata, group_prepare, apply), 261225-135457-8a8fa7 (ASan: apply over the log form, engine_strata, group_prepare, region tests), 261225-135500-6a1b2c (Release: engine, group, turn, replay tests with their digests, the counted prepare/take cells, the identity harness), verify build-test 261225-135511-e77bbc. Measurement 261225-135502-561b50 (counts_all.sh, as 261225-123724-0d4eba ran it; beside it and the base 261223-114700-822810). The S5b row's jobs still queued run at Xapiand:59d2f6a69, before the merge and the pin: their results no longer count at the head |
| A3, S6 pin bump (prospect 00012a9; Xapiand:7e7eb1639) | pending: probe 261225-155755-e9435e (passed: the slot's .deps at prospect 00012a9). After it: 261225-155815-d29f39 (Release: engine, group, turn, replay tests with their digests, the counted cells, the identity harness; 6a1b2c's command), 261225-155817-565371 (ASan: 8a8fa7's command), verify build-test 261225-155912-2dbf0e. Measurement 261225-155811-b99835 (counts_all.sh as 561b50, $JOB_REF_CH at Xapiand:ec4e6d937; out counts-s6) |
| A3, converge round (Xapiand:122c88325: the A3 proof, the Debug seal guard, the allowlist) | passed: 261225-163659-fa7a05 (the A3 proof: logs median 47.56, bar 59.0; wiki 83.57, bar 91.1; RSS within master's plus the bound; docs/perf/indexing-allocations.md), 261225-163825-10dfbf (its `--fails-without` at mutant a3-without-pins, Xapiand:803808752: FAIL, 90.77 / 125.18), both after 261225-163639-7d35bd; 261225-163724-fa9cde (Debug: the seal runs with the guard, engine_strata, group_prepare, apply), 261225-163737-fe8a45 (`--fails-without` at guard-b2-placed-record, Xapiand:81064e577: aborted), 261225-163740-2577bf (ASan), 261225-163744-bdf40a (Release tests, digests, counted cells, identity harness), verify build-test 261225-163747-6f7dc1. Survived, not evidence: 261225-163730-a1e606 (guard-finalise-on-doc under test_seal_one_shard, whose slice path never reaches the mutant's line; Rulings). Cancelled by the tool, not me: 261225-163703-94d80e |
| A3, the guard's finalise mutants (head Xapiand:6fad13df5, code as 122c88325) | pending: 261225-191201-95e2b5 (`--fails-without` at guard-finalise-on-doc, Xapiand:8bce09e6b, under test_seal_two_shards: the serial path's `finish`; Debug must abort), 261225-191204-f4fbf0 (`--fails-without` at guard-finalise-in-encode, Xapiand:ba61647a3, under test_seal_one_shard: the slice's encode chore; Debug must abort) |
| A3, the seal runs on their shard counts (Xapiand:70923f3aa) | passed: 261225-192720-532263 (`--fails-without` at guard-finalise-on-doc-3, Xapiand:0d0456579, under test_seal_two_shards, now on two shards: aborted, exit 134, `writable()` at set_data), 261225-192725-310a2a (`--fails-without` at guard-finalise-in-encode-2, Xapiand:66d9a1ec6, under test_seal_one_shard: aborted, exit 134). 261225-192730-254f0e (Debug guard run, fa9cde's command: region_seal_two and region_seal_blobs_two "2 shards placed of 2 ... 120 on the serial path", 60017 checks), 261225-192733-a8587a (ASan, 2577bf's: the same lines, clean), verify build-test 261225-195009-31689d (6f7dc1's): failed, 295 of 296, cluster_parity_delete_down alone (FileNotFoundError on node3/x5), hunt.md:790's flake on main, nothing in this quest's change (a region test's settings). Probe 261225-192308-5c045d (failed as it should: "1 shards placed of 2, 0 on the serial path"). Superseded, not evidence: 261225-191201-95e2b5 (survived: one shard), mutant guard-finalise-on-doc-2 (Xapiand:8667b5c22, before the settings fix, never run) |
| S1 design, B1 (msgpack:4da816d; design at Xapiand:e77070809) | landed as msgpack-map-pool (msgpack:c3a7b36); its row's jobs: 261224-194342-a548d2, 261224-194344-8604d6, 261224-194345-453015, 261224-194346-bec0e6, 261224-162908-08eab6 |

## Rulings moved 2026-12-25

- Fix round, B2's mutant: the regression D3.3 forbids at this site (`stage_blobs` setting the placed record on the
  pended document) cannot grow a region: the placed record is shorter than the staged one (the blob's bytes leave
  it), so the string's assign keeps its capacity. The test's growth check stays (any write that allocates), and the
  mutant is the blob skipping the region: objects with `_data` prepared on the heap, which the test's count of blob
  documents pended in the region (at each swap, more than half the writes) fails.
- Fix round: the blob seal test runs on one shard and on two, every object (replaces too) with a stored blob of 13 to
  312 bytes; it reads each back through `dump_document` (the volume read) and its record's locator (placed, volume
  >= 1, no bytes left).
- Revision 4: the group-less write applies from its log form (not a heap copy): one apply input for both paths; it
  runs only on pools without the server's groups (manager.cc:551), so A3's load never takes it.
- Revision 4: `DB_SLOT_SHARDS` leaves the document (a placement argument), since its only reader is shard.cc:1216 and
  finalise clears it; the version-slot clears (:1189, :1234) go, since the stamp writes the slot.
- Revision 4: N18 by a move assignment that destroys and move-constructs in place (covers :3415 too), not by
  constructing `SliceWrite` in place only.

- Revision 3: the term stays a `std::string` in the `Admitted` (charged by `pend` on both paths, today's charge)
  rather than moving into the region: no tuple type change, and the region path keeps :3509's charge.
- Revision 3: `changed` (a schema the prepare left) and a failed object's exception get charges: a zone chunk, and
  a fixed `ERROR_HELD` of 1 KiB; revision 4 replaces it with the measured `error_bytes` (N17).
- Revision 3: apply-time document changes go into the command's log form, not the region (seal at swap). F1's final
  version patch (S0) is not checked against this; S3 verifies it at indexing-throughput's landed code.

- The layer table uses job 261223-142415-3b03b8 (every site) beside the base run 261223-114700-822810 (top 60);
  merges are counted in A3 as written, raised as Q3.
- Revision 1: S0 is counted by its attributable rows (finalise_write's tree and record rows, leadership: -24.3 / -20.5),
  not by F1's own -28 / -22, so no later step counts them again. A step's counted bound is the parent head's measured
  count minus the step's rows less one per document, written by the step's first commit (N3, N4).
- Revision 1: the prepared document is built in thread scratch and copied once (pmr's allocator-extended copy) into
  the region, so the region holds no growth garbage and `pend`'s charge keeps master's meaning (B1, N6).
- Revision 1: C-logs lands at about 55 against 59.0, a thin margin; reserves named (asio post 4.6, take's frames 3.8,
  merge_plan hash 3.3).
- Converge, the surviving mutant guard-finalise-on-doc (job 261225-163730-a1e606): the job's run never executes the
  mutant's line; the seal is right. Not the lead's suspicion: take seals the region and each pended document
  (handler.cc:3649-3656) before `apply_range` runs (:3664), so every apply write follows the seal. `finish`
  (strata/shard.cc:651-656) runs finalise only when `args.finalise` is set. On the group's slice path (restore_slice's
  prepare, src/database/shard.cc:1789, `deferred` set) `do_replace_term` leaves it unset (:1341-1346) and the encode
  chore finalises into `prepared.record` (:1842-1846). test_seal_one_shard sends every pended write through the slice
  (one shard: new numeric ids placed {0, 1, floor} and replaces by `shard_did`, handler.cc:3466-3473), so the mutant
  is dead code there (8791 checks, no abort). Ruled (a) with no seal change: the write-back is a D3.3 violation on a
  pended document wherever it runs, and the guard asserts it on every path that reaches it. Not (b): `finish` runs
  after the swap, never before `pend`; the inline path's documents (`prepare_inline`, handler.cc:3962) are not
  pended, so D3.3 does not cover them. Evidence: the same mutant under test_seal_two_shards, whose new numeric ids
  take the serial path (`apply_serial`, :3620; `replace_document_term`, no `deferred`, finalise in `finish`), must
  abort; the slice's site gets its own mutant, guard-finalise-in-encode, under test_seal_one_shard.
- Converge: no rerun of the Debug guard run, ASan, the Release tests or the suite (fa9cde, 2577bf, bdf40a, 6f7dc1):
  the head's code is 122c88325's (`git diff 122c88325 HEAD -- src tests CMakeLists.txt harness` is empty).

- Converge, the guard: move assignment is not asserted (containers move pended documents; a move carries the seal with
  the native), and copies start unsealed (`clone_into`, `logged`).
