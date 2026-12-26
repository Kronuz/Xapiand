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


