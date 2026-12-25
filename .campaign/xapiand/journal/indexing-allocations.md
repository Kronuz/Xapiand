# indexing-allocations: journal

State: waiting on jobs 261225-132951-6c81eb 261225-132953-2b69da 261225-132955-b481d2 261225-132957-cc4939 261225-133007-18204b 261225-133013-5b47bc 261225-133022-518999 261225-133029-456278 (S5b at 096faf984, ready for review; S5a passed at 661c87eb5)
Quest: .campaign/xapiand/quests/indexing-allocations.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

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

## Next

1. After shutdown-applies-race lands (shard_group.{h,cc} are its), the rest of S5, in this order:
   a. The pin bump, one commit: strata 159c2ff682084e07862da23d76687b3fdeadff10 (:752), prospect
      0113374648961df1ff42a0c0fbbf9d68b2c1e27c (:758). It needs, in the same commit, D4's Xapiand half in
      `ShardApplication::transaction` (shard_group.h:131, .cc:339-430: `bool transaction(const state&, const entry&,
      prospect::transaction& out)`, the log form decoded into member arrays viewing `resolved_.command`, positions in
      one reserved `uint32_t` vector, the restamp patching a member scratch copy), `fill` (strata/shard.cc:696-750) and
      values.h's `put` writing spans from `t.storage`, and the tests that build at the old hook:
      tests/test_group_chunk_group.cc (its App), tests/test_journal_replay.cc:165, tests/test_shard_group.cc,
      tests/cluster/test_root_admit_rate.cc:103, tests/cluster/test_root_pin_index.cc:116. Breakage list from a build
      at those pins: docs/perf/indexing-allocations.md, "S5". The file set needs those six test paths too.
   b. D3.3 (the apply never writes a pended document): needs src/database/shard.cc (:295, :330, :489-493, :1088,
      :1139, :1189, :1234, the group-less write :1100-1105), src/engine/shard.h (`PreparedWrite::record`, `id_slot`,
      `finalise`'s result) and shard_group.cc:126 (`serialize_into` into the command), besides strata/shard.cc :873,
      :930, :961, :963 and handler.cc :2199, :2220, :3324, :3328; then L1.5's seal and its test, N20 (shard.cc:1742),
      N21 (:1189's serial route). None can be built without shard_group.cc:126 and src/database/shard.cc.
   c. The counted shard_group apply of N entries at the bound; a document whose positions outgrow the first capacity
      under ASan; the turn tests and index digests unchanged.
2. One correctness review of the whole quest at the end, then land (after shutdown-applies-race).

## Blocked on

(none)

## Decisions

- Lead, 2026-12-24 (design check c2479a501): S3 is not closed and none of its rows moves to a later stage. Finish
  it: B2 (take `region` before `objs`, with a fails-without ASan test of a Chores seam that throws before running
  `fn` with writes pending, at a mutant keeping the old order and at the fix); the regions' peak test, its bound
  counting the D3.3 interim's uncharged record copies from `finalise_write` and `place_stored` (N24), stated in the
  design's interim paragraph too; the charge's identity at each swap and the count cell (the round-3 ruling's own
  test); N17's `Admitted::fail` charging `error_bytes`; the move's no-allocation count. S5's Steps row takes the
  strata DocField/DocValue 6.0, A3's C-logs margin depending on it (N22).

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A3 | not yet: A3's counting job runs at the landed head (design, "Proof of A3": three loads, the median, peak RSS beside master's). At Xapiand:1c0fcfde9 (S5's names and values; journal e50349d85), all pending: 261225-040128-d6d43e (counted test at the S5 bound, 65.06 / 66.19 and 53.23 / 54.43; local 64.08 / 65.21 and 52.22 / 53.42), 261225-040145-8e12ca (the same `--fails-without` at the mutant mutant/indexing-allocations/s5-pmr, Xapiand:105cd8622: S5's four sources and its resource test reverted, the bound kept), 261225-040146-a49f2d (test_engine_document's `test_names_and_values_in_the_resource`, engine_fields, engine_strata, memory_floor, turn), 261225-040128-fa85dc (identity harness, both corpora), 261225-040128-a8343a (region test, Release), 261225-040129-266392 (counted and region, ASSERTS=ON), 261225-040129-91cce0 (region test under ASan), 261225-040130-85f0ff (Debug: scripted prepares with scratch guards), 261225-040155-99625d (server count by layer, counts_all.sh), 261225-040157-385157 (build-test, `campaign verify`). TSan: S5's piece adds no concurrency (strings inside one document's resource). S3's mutants at refs/scratch/indexing-allocations/ (8b42aa, 5cbe16, 457731, c84b78) and S2's (33a0c8) hold: S5 changes none of the code they revert |
| A3, S5a (strata b0d2321f, prospect 0113374; D4's Xapiand half; Xapiand:661c87eb5) | passed: 261225-123659-fe4341 (refill: 12 allocations at the first entry, 0 over the 63 after; log form equals fill; Release), 261225-123703-6d3260 (mutant s5-jc-copy, Xapiand:2fc4711af: FAIL, 15.6 per document), 261225-123705-3e875c (ASan clean), 261225-123709-52dbb6 (mutant s5-moving-positions, Xapiand:326daa0ec: ASan heap-use-after-free), 261225-123723-3c1ccd (turn, log-full-turn, journal replay, group digests, identity harness: logs and wiki inputs unchanged). Measurement 261225-123724-0d4eba against 261225-044832-8d1ff0: logs 174.25 to 95.83 allocations per document, wiki 336.63 to 124.95 (docs/perf/indexing-allocations.md, "S5: the pin bump") |
| A3, S5b (D3.3, L1.5's seal, N20, N21; Xapiand:096faf984) | pending: 261225-132951-6c81eb (Release: engine, group, turn, replay tests, counted prepare/take at the bound, identity harness), 261225-132953-2b69da (Release region tests: no growth after a swap, peak at 2 x generation), 261225-132955-b481d2 (Debug, the seal's assert), 261225-132957-cc4939 (ASan), 261225-133007-18204b (`--fails-without` at mutant/indexing-allocations/s5b-shards-slot, Xapiand:272de93b6: the shards slot written on the pended document), 261225-133013-5b47bc (`--fails-without` at s5b-finalise-on-doc, Xapiand:b9ed5cc08: finalise's record set on the document, Debug), verify build-test 261225-133029-456278. Measurement 261225-133022-518999 (counts by layer, beside 261225-123724-0d4eba). Probes 261225-124903-84c92f (full Debug build: 641 of 643 targets, the one error mine), 261225-132645-b873a3 (seal runs pass: 120 issued ids each, growth 0) |
| S1 design, B1 (msgpack:4da816d; design at Xapiand:e77070809) | landed as msgpack-map-pool (msgpack:c3a7b36); its row's jobs: 261224-194342-a548d2, 261224-194344-8604d6, 261224-194345-453015, 261224-194346-bec0e6, 261224-162908-08eab6 |
Probes at Xapiand:f26cd00ee (the ruled count's commit): 261224-115641-14e836 (counted, Release), 261224-115642-3f6a4a, 261224-115644-b49fc9 (superseded by the rows above; not cancelled, the lead's rule).

Other jobs: S2's (2dc1e3, f350c0, 66af43, c3eca3, 940a1b, b9a1cb) are explained in
indexing-allocations-history.md; 261224-120238-0007e8 (build-test at Xapiand:c359e8ba6) failed to compile
tests/test_engine_document.cc:199, fixed at Xapiand:de12a2285. Probes: 261224-071315-38c367 (server count at the
parent: 250.53 / 394.97), 261224-075321-832763 (server count at S2). ASan+UBSan and TSan: CI on the pushed head.

## Result

Design step: docs/design/indexing-allocations.md, revision 3 (Limits' class table and one charging rule; revision 1:
D1-D5, L1-L5, Limits, steps S0-S6 at 282.0 / 418.0,
233.0 / 377.9, 202.7 / 356.2, 146.3 / 303.5, unchanged, 77.3 / 171.9, 54.6 / 82.8 per C-logs document / C-wiki
article; the remainder; Decisions; Revision 1); no code.

## Rulings I made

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
