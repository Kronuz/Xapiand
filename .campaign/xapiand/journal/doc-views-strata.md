# doc-views-strata: journal

State: ready to land: correctness APPROVE accepted (Xapiand:702d58264); evidence complete at strata:159c2ff6 (lead)
Quest: .campaign/xapiand/quests/doc-views-strata.md (the lead's; never edit it)

## Doing

- Round 1 in strata worktree /Users/kronuz/code/Kronuz/strata-wt/xapiand/doc-views-strata (build/
  RelWithDebInfo, `-Werror=dangling-assignment-gsl -Werror=dangling-gsl`). Committed before this
  session: strata:f63fe5e4, strata:20937c6e.
- This session: reviewed the helper's 30-file callers' migration (test/, fuzz/, bench/): every view
  points at storage that outlives its apply (t.storage, kv_test.hh's kept(), locals in scope across
  the apply); core_kv_test's put/erase take string_views, every caller applies within one
  full-expression (safe, commented).
- Lead's ruling on group_footprint (bound stays): the apply chore moves `tx_` out under the group's
  lock whenever it stops (queue empty, park, stall, hold, close) and frees it outside; a moved-from
  view_storage is now empty (its defaulted move left at_/used_ stale: a refill after a move would
  have looped allocating).
- A1 wired: write_buffer_test whole_records_keep_their_bytes (whole_records.hh: find_key replaces
  get, which needs the plain stored plugin). A2: standalone_turn_log_test views (drafts were gone
  from .scratch; written anew). A3: group_build_wait_test refill (+ every mode checks its fills;
  operator new counted on the chore between before_write and wrote; blob_app's wrote gains the
  refill flag).

## Next

1. Read the jobs' results (`campaign wait --quest doc-views-strata`); then the lead's correctness review.
- Mutants (local branches, plumbing-built by .scratch/xapiand/doc-views-strata/mutant.sh):
  A1 strata:15e7b6d6 (keep_whole returns the caller's document), A2 strata:feb14272 (a chunk run
  decodes from a temporary), A3 strata:9c0f671b (a fresh transaction per attempt).
- Targeted local results at strata:b6c66894 (quiet light): whole_records ok, views ok, refill
  162 fills / 146 refills / 0 news / 82 retries all the same, group_footprint ok (own heap -502 B,
  was 3722), core_kv, write_buffer_reads ok. Probe: `tx_.storage = {}` per attempt makes refill
  count 292 news in 146 refills (the counter sees allocations).
- Prospect-built benches (bench/eager_open, test/group/ingest_bench, test/prospect_parallel_ingest)
  build only against doc-views-prospect's prospect: not provable in this quest.

## Blocked on

Nothing yet; see "Questions for the lead".

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | 261224-160932-679bf5 (ASan write_buffer_test whole_records_keep_their_bytes); fails-without 261224-160936-5831b5 at mutant strata:15e7b6d6 |
| A2 | 261224-160942-a44485 (ASan standalone_turn_log_test views codec t12); fails-without 261224-160946-7f8d4a at mutant strata:feb14272 |
| A3 | 261224-160950-773e94 (group_build_wait_test refill); fails-without 261224-160955-fc8548 at mutant strata:9c0f671b |
| A4 | suite 261224-164531-bb7a05; ASan fuzz, all five targets 261224-173037-9ff6e6; TSan group tests 261224-175612-c6ba46; bench builds 261224-161018-a297c6 (prospect-built benches wait for doc-views-prospect). Earlier: 731528 timed out at 30 min, c91d90 built four of five targets, e73b9b timed out building the whole tree; the review's probes 8ecbdd and e3828d failed to compile (a name clash in the probe), say nothing of the branch |
| A5 | [artifact] docs/mechanisms/document-views.md at strata:159c2ff6 |

## Result

<pending>

## Rulings I made

- R1. A whole record decodes its kept encoding when it is pushed, not at the flush: the record's
  `document` lies in the lane with views into `buffer::kept`, so the flush, the digest and the segment
  writer read it as before. A flush-time decode needs index_flush.hh and index_read.hh, outside the
  file set (see Questions).
- R2. `basic_operation::key`, `meta_key` and `meta_value` are views too: the contract's rule is
  "every byte is borrowed until apply returns", and an owning key would allocate on every refill (A3).
- R3. One storage type, `view_storage` (blocks that never move, truncate/clear keep them), serves the
  transaction's decode arrays (`basic_transaction::storage`), the buffer's kept bytes and builders that
  copy into the transaction they fill. `decode_part` takes it: `decode_part(in, part, view_storage&)`.
- R4. The buffer charges `kept.taken()` (alignment and skipped block tails included) as `buffer::bytes`;
  the open block's unused tail is uncharged.
- R5. Every layout needs the codec hooks (`static_assert` in keep_whole): any layout can hold a document
  whole (one past a chunk). prospect adds `encode_part`/`decode_part` in doc-views-prospect.

- R6. An idle group frees its transaction in the chore's stop, the one place every idle and close
  path passes (tear_down waits for chore_idle), not separately on close.
- R7. A3's "no allocation after the first" is per chore run: the first fill after a stop refills a
  fresh transaction; the test counts allocations in refills (a fill that found capacity).
- R8. whole_records compares presence by find_key: `get` is for layouts with the plain stored
  plugin; the stored bytes and marks are compared through the flush's builder.

## Questions for the lead

- Q1. The outcome says "the flush decodes it"; the flush is index_flush.hh (and the digest index_read.hh),
  outside the file set. R1 decodes at push instead. Options: (a) accept R1; (b) widen the set to
  index_flush.hh and index_read.hh and decode at the flush (whole records then hold only the encoding,
  positions as varints). Recommendation: (a) for this quest, (b) as a memory follow-up if measured.
- Q2. D4 item 2's "header scratch the buffer path lends": lending one needs index_buffer.hh's
  `has_buffer_hooks` (outside the set). prospect can keep its own thread scratch for its in-place hooks
  (the copy is encoded before the next hook runs). Unchanged here.
- Q3. For doc-views-prospect: prospect's `inverting_buffer::add` keeps the key as a view "until the next flush"
  (prospect inverter.hh), which outlives apply under the new rule; prospect must copy it.
