# prospect-merge-positions: A merge reuses one positions buffer per term, and the reader decodes into the caller's buffer

Risk: high. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status prospect-merge-positions`.

## Outcome

A prospect merge copies a term's postings' positions into one flat buffer per merge, (offset, count)
per posting, cleared per term, instead of a `std::vector` per posting (merge.hh:73); and
`positions_reader::read` decodes into a buffer its caller owns instead of allocating per call. The
merged segment's bytes are unchanged. This is S6 (D5) of Xapiand's indexing-allocations design
(Xapiand docs/design/indexing-allocations.md, "D5. Merges reuse their positions"): merges' positions
cost 22.7 allocations per C-logs document and 89.1 per C-wiki article in its count.

## Acceptance criteria

- A1 A counted merge of two segments allocates nothing per posting for positions: a counted test
  (prospect's allocation counting hooks, prospect:0113374) whose bound is a constant per term, failing
  at the parent.
- A2 The merged segment's bytes equal today's: a digest test of merges over a positions-heavy corpus
  (phrases, repeated terms, many segments), the same digest at the parent and the head.
- A3 The reader into a caller's buffer is safe across growth and reuse: ASan run of the merge and
  phrase-query tests; a mutant that reads past a posting's (offset, count) fails a test.
- A4 The suite passes at the landed code; [ci] CI green (ASan/UBSan, TSan included).
- A5 [artifact] `docs/mechanisms/merge-positions.md` (or the existing merge mechanism note): the buffer,
  its lifetime, and the reader's contract.

## Contracts

Provides prospect:merge-positions. No type Xapiand reads changes (design S6 note 3); Xapiand's
indexing-allocations bumps its prospect pin to the landed commit.

## Decisions

- Lead, 2026-12-25: opened from indexing-allocations' correctness review (B1): A3's 5x needs S6 and
  the msgpack pin; this is S6. No format change: same bytes on disk.

## May land early

None.

## Tasks

- T1 The buffer, the reader's caller buffer, A1-A5 (these files; performance, opus, high).
