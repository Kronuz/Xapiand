# doc-views-strata: strata's document key and stored bytes are views borrowed until apply returns, and the group lends one transaction to refill (indexing-allocations S4, strata half)

Risk: high. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status doc-views-strata`.

## Outcome

strata's document carriers own no bytes: `core_part::key` and `stored_plugin::part::stored` (reader.hh:97-99,
:401-403) are `std::string_view`s borrowed until `index::apply` returns, and `group`'s application hook fills one
transaction the group owns and clears with its capacity kept (`bool transaction(const state&, const entry&,
transaction& out) const`, group.hh:1130). Where strata keeps a document past `apply` it copies what it keeps: a
non-inverting index's whole record encodes the document into the write buffer's byte chunks with the existing
`encode_document` and the flush decodes it; replay's `command::decode` returns views into the bytes its callers
keep alive (`whole`, `r.payload`). Design: Xapiand docs/design/indexing-allocations.md (on quest/xapiand/indexing-allocations), D4 (strata's contract, items 1, 3 and 4), Steps row S4.

## Acceptance criteria

- A1 A non-inverting index (`flush_threads = 2`) applies documents whose bytes are poisoned after `apply` returns
  and flushes them under ASan, its segment digests equal to an inverting index's on the same documents; it fails
  with the buffer keeping a view (`--fails-without` at that mutant).
- A2 A logged index replays after reopen under ASan with its documents' bytes views of the decoded entry, and its
  digests equal the pre-close index's.
- A3 N entries refill one group transaction with no allocation after the first (counted), and a retried entry
  refills the same transaction to the same contents.
- A4 The suite, fuzz targets and benches build and pass with every document builder in test/, fuzz/, bench/ and
  include/ keeping its bytes in storage of its own (about 40 files); TSan on the group tests.
- A5 [artifact] `docs/mechanisms/document-views.md`: the borrowing rule, the places strata copies what it keeps,
  and replay's lifetime.

## Contracts

Provides strata:document-views: the two view members and the group hook above, with the rule "every byte is
borrowed until `index::apply` returns". prospect (doc-views-prospect) and Xapiand (indexing-allocations S5) build
against it.

## Decisions

- Lead, 2026-12-24: filed from indexing-allocations' build order (S3 done on its branch). Landing order (design,
  Landing order 2): this quest and doc-views-prospect land on their mains only after indexing-allocations' branch
  bumps both pins to their quest heads in one commit and its suite passes there; until then no other quest bumps
  Xapiand's strata pin past them.

- Lead, 2026-12-24 (contributor's Q1-Q2): R1 accepted: a whole record is encoded into the write buffer's kept
  bytes and decoded there when it is written, so its views point into the buffer and the flush (index_flush.hh,
  index_read.hh) is unchanged; the buffer charges `kept.taken()` (R4). The outcome's "the flush decodes it" reads as
  this. include/strata/core/index_buffer.hh joins the file set for the scratch prospect's rewrite hooks borrow (Q2).

## May land early

None: a shared public API.

## Tasks

- T1 the whole quest (implementation, Opus, high).
