# doc-views-prospect: prospect's terms, fields and slot values are views borrowed until apply returns; merges reuse one positions buffer (indexing-allocations S4 and S6, prospect half)

Risk: high. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status doc-views-prospect`.

## Outcome

prospect's document carriers own no bytes: `term_entry` (term view, wdf, positions span), `field_part` (field ref,
terms span, length, text view, tokens span, flags) and `slot_value` (slot, bytes view) are borrowed until
`index::apply` returns. The in-place hooks `resolve` and `buffered` (reader.hh:231-235, :264-268) rewrite field
headers in a scratch the buffer path lends instead of a copy of the document. Merges reuse one flat positions
buffer per merge with (offset, count) per posting, cleared per term, and `positions_reader` decodes into a
caller's buffer instead of allocating per call. Design: Xapiand docs/design/indexing-allocations.md (on quest/xapiand/indexing-allocations), D4 (prospect's types, item 2) and D5; Steps rows S4
and S6.

## Acceptance criteria

- A1 A document whose bytes are poisoned after `apply` returns applies and flushes under ASan; it fails with a
  hook keeping a view into the caller's document (`--fails-without` at that mutant).
- A2 A counted apply of N documents allocates none per term.
- A3 A counted merge of two segments allocates none per posting, and the merged segment's bytes equal today's
  (digest against the base commit's merge of the same input).
- A4 The suite, fuzz targets and benches build and pass with every document builder (about 36 files) keeping its
  bytes in storage of its own, at a strata pin of doc-views-strata's head.
- A5 [artifact] `docs/mechanisms/document-views.md`: prospect's borrowing rule, the hooks' scratch, and the merge's
  positions buffer.

## Contracts

Consumes strata:document-views. Provides prospect:document-views, the types above; Xapiand's JC
(indexing-allocations S5) decodes into them.

## Decisions

- Lead, 2026-12-24: filed from indexing-allocations' build order; S6 (D5) joins S4's prospect half here, as the
  design allows ("with S4 or after"). Landing order: as doc-views-strata's Decisions; this quest lands after it.

- Lead, 2026-12-24 (doc-views-strata's Q3): prospect's inverter keeps a document's key until its next flush, past
  `apply`, so it copies the key it keeps; A1's poisoned document covers it.

## May land early

The merge's positions buffer (A3) alone, once its digest and counted tests pass: it changes no public type.

## Tasks

- T1 the whole quest (implementation, Opus, high), after doc-views-strata's contract is on its branch.
