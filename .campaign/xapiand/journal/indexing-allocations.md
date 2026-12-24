# indexing-allocations: journal

State: waiting on jobs 261224-130323-8fc0dc 261224-130327-271e7c 261224-130330-9ab01c 261224-130334-9feab8 261224-130337-65dff9 261224-130344-8b42aa 261224-130351-5cbe16 261224-130358-457731 261224-130405-c84b78 261224-130409-12550b
Quest: .campaign/xapiand/quests/indexing-allocations.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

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

## Next

1. S3: this round's jobs (State); then the lead's review of S3.
2. Lead: the S3 mutant jobs of the last round (8a27c8, c07542, bc67d7, 6b3062) ran mutants of Xapiand:c359e8ba6;
   if the tool no longer counts them at the head, rebase those four refs onto it and resubmit.

## Blocked on

Nothing.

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
| A3 | not yet: A3's counting job runs at the landed head (design, "Proof of A3"). S2's step evidence at the ruled bound: 261224-103126-be824e (counted test at the bound, Xapiand:ae23878c6, pending; rerun of 261224-074418-f7383b, which ran Xapiand:d5764bedb), 261224-075320-33a0c8 (the same fails with S2's code reverted, `--fails-without` at the mutant Xapiand:1f22ca709: the head with the eight S2 sources at Xapiand:750694f19, the test kept; ref refs/scratch/indexing-allocations/s2-mutant, pending), 261224-103128-49d2ec (build-test at Xapiand:ae23878c6, pending), 261224-074128-b8d65d (identity harness, queued at Xapiand:f7c1f3c81; its test and the code under it are unchanged since), 261224-103356-b9a1cb (rerun of a3cc1f at the head) (Debug: scripted prepare resumed elsewhere with scratch guards, take cell with N19's assert; queued at Xapiand:f7c1f3c81, the counted test's Debug run checks no bound) |
| S3 (step, at Xapiand:ed9f131d1, code Xapiand:de12a2285) | 261224-130323-8fc0dc (counted test at 71.0 / 72.2 and 55.09 / 56.41, the move's zero count), 261224-130327-271e7c (identity harness, both corpora), 261224-130330-9ab01c (region test, Release: B2, peak and identity in three runs, count cell), 261224-130334-9feab8 (counted and region tests, ASSERTS=ON), 261224-130337-65dff9 (region test under ASan: B2 at the fix, N12, L1, peak, identity, count cell), `--fails-without` at refs/scratch/indexing-allocations/: 261224-130344-8b42aa (s3-mutant-b2, ASan), 261224-130351-5cbe16 (s3-mutant-held-all, identity), 261224-130358-457731 (s3-mutant-error-uncharged, identity), 261224-130405-c84b78 (s3-mutant-inline-uncharged, count cell); 261224-130409-12550b (build-test, `campaign verify`); all pending. Last round's mutants at Xapiand:c359e8ba6 failed as they must: 261224-120300-8a27c8 (heap document), 261224-120314-c07542 (stragglers), 261224-120321-bc67d7 (overlap), 261224-120331-6b3062 (n12); its passes (ff0d55, 0065d8, 6978d5, 7e4665) are superseded by the rows above |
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
