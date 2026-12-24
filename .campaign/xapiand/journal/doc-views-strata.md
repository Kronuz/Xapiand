# doc-views-strata: journal

State: working (round 1 code in progress: callers' migration uncommitted in the worktree; no jobs yet)
Quest: .campaign/xapiand/quests/doc-views-strata.md (the lead's; never edit it)

## Doing

- Round 1 in strata worktree /Users/kronuz/code/Kronuz/strata-wt/xapiand/doc-views-strata (build/ configured
  RelWithDebInfo with `-Werror=dangling-assignment-gsl -Werror=dangling-gsl`). Committed: strata:f63fe5e4 (core:
  view_storage, views, decode into a transaction, keep_whole, replay reuse, group hook + tx_, root.hh) and
  strata:20937c6e (test/whole_records.hh A1 test, docs/mechanisms/document-views.md A5, kv_test.hh arena helpers,
  blob_app.hh allocation-free fill + `wrote` hook, direct hook callers).
- A caller-migration subagent was editing test/ fuzz/ bench/ (about 30 files, uncommitted, its build running) when
  this session was told to hand back; its edits are in the worktree, unreviewed. Review `git -C <wt> diff` before
  committing it.

## Next

1. Review and finish the callers' migration (test/, fuzz/, bench/); build all targets clean.
2. Wire the tests: A1 `whole_records::whole_records_keep_their_bytes` into test/write_buffer_test.cc's table;
   A2 draft .scratch/xapiand/doc-views-strata/a2_views.cc into test/standalone_turn_log_test.cc (`views` case);
   A3 draft .scratch/xapiand/doc-views-strata/a3_refill.cc into test/group/build_wait_test.cc (`refill` mode,
   counting operator new). New executables need CMakeLists.txt, outside the file set, hence these hosts.
3. A1 mutant branch: keep_whole returns `d` unchanged; `--fails-without --for A1` at it.
4. Commit, State "ready for review", jobs: suite, ASan (write_buffer, standalone_turn_log), TSan (group tests),
   fuzz and bench builds; push the branch.

## Blocked on

Nothing yet; see "Questions for the lead".

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | <no evidence yet> |
| A2 | <no evidence yet> |
| A3 | <no evidence yet> |
| A4 | <no evidence yet> |
| A5 | <no evidence yet> |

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
