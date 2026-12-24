# doc-views-strata: journal

State: working
Quest: .campaign/xapiand/quests/doc-views-strata.md (the lead's; never edit it)

## Doing

- Round 1, strata worktree /Users/kronuz/code/Kronuz/strata-wt/xapiand/doc-views-strata (build/ there,
  RelWithDebInfo, `-Werror=dangling-assignment-gsl -Werror=dangling-gsl` to catch views of temporaries).
  Core: `view_storage` (reader.hh), views in core_part/stored part/operation, `basic_transaction::storage`
  and `clear()`, `command::decode(bytes, t)`, whole records through `keep_whole` (index_apply.hh), replay
  reuses one transaction (index_turns.hh), group hook `bool transaction(s, e, t)` with the group's `tx_`,
  root.hh's decoded command kept. Then: migrate test/fuzz/bench callers, A1-A3 tests, the mechanism doc.

## Next

1. Build all targets; migrate every caller.
2. A1 test (test inverter for the inverting reference), A2 (logged replay under ASan), A3 (counted refill).
3. docs/mechanisms/document-views.md; queue evidence.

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
