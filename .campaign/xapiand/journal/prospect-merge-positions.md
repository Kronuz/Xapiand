# prospect-merge-positions: journal

State: ready for review at prospect:00012a9
Quest: .campaign/xapiand/quests/prospect-merge-positions.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- Found at start: the flat buffer ((offset, count) per posting, cleared per term) and
  `positions_reader::append` into the caller's buffer already landed with doc-views-prospect
  (prospect:7b0b2fc, on main, so in this branch's parent 0113374); its jobs: A3 80abb0 (digest +
  counted), per-posting-positions mutant 57b6b8. The design's 22.7 / 89.1 were counted at prospect:4e676ab.
- Probe at 0113374 (local Release, rare-term merge, two inputs of 1,500 docs, 20 draws of 200,000
  words): ~0.93 allocations per input term with positions (positions_reader built per term and
  input: `tail_values_.reserve` on first read, `count_tail_` growth where counts differ from wdf);
  without positions the same merge allocates 3,448 (per document, strata's). That is the design's
  `positions_reader::read` row (0.6 / 22.0) surviving 7b0b2fc.
- Round 1 (prospect:de44b66): `positions_reader::open(seg, info)` resets every cursor and cache and
  keeps the buffers; the constructor calls it; the merge keeps one `std::optional<positions_reader>`
  per input, reopened per term. merge_positions_test gains `terms` (A1) and `reuse` (A2/A3, digest
  pinned at 0113374); docs/mechanisms/merge-positions.md (A5).
  Reset sweep (local, Release, one mutant per reset in `open`): count_tail_ (corrupt throw),
  tail_values_ (digest + reuse FAIL), decoded_counts_ (reuse FAIL; digest survived), decoded_block_
  (reuse FAIL; digest survived), tail_p_ (corrupt throw). `reuse` exists because `digest` missed two.
  Proof and mutant commits (plumbing, local branches): proof/prospect-merge-positions/parent aa7fe5d
  (0113374 + this test), mutant/prospect-merge-positions/past-count b99922e (merge reads count + 1),
  mutant/prospect-merge-positions/stale-block 536bdaa (open keeps decoded_block_); each single-parent.

## Next

1. Lead: rerun CI 51840645826's macos-arm64 (runner never acquired); launch the review.

## Blocked on

Nothing. document-views.md was added to the file set; its merge section links to merge-positions.md at prospect:00012a9.

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A1 | 261225-140404-f7880a (head, Release: `terms` +48 for 55,729 input terms, `counted`); fails without: 261225-143635-ff919e (mutant reader-per-term on 00012a9: `terms` +51,616, FAIL); the parent measurement 261225-140401-0896d7 (proof aa7fe5d: +51,616) |
| A2 | 261225-140404-f7880a (head: `digest` and `reuse`); 261225-140407-aa384a (the parent, proof aa7fe5d: the same two digests) |
| A3 | 261225-140410-b357c9 (ASan+UBSan: merge_positions, merge, background_merge, multi_phrase, phrase_expansion, postings, segment); fails without: 261225-140413-235399 (past-count b99922e), 261225-140417-eb0523 (stale-block 536bdaa) |
| A4 | 261225-140423-755e2a (build-test, `campaign verify`: 64 of 64; holds at 00012a9, docs-only); [ci] CI run 51840645826 at de44b66: 8 of 9 green (both sanitizers, FreeBSD, Linux, macOS x86_64); macos-arm64 "not acquired by Runner" (infrastructure, no test ran): rerun for the lead; no run for the docs-only 00012a9 |
| A5 | [artifact] docs/mechanisms/merge-positions.md (prospect:de44b66) |

## Result

Round 1, prospect:de44b66. The flat buffer and `append` were doc-views-prospect's (prospect:7b0b2fc);
this round reopens one positions reader per merge input, which removes what was left: about one
allocation per input term with positions. Counts are operator new on the merging thread,
deterministic, Release, macOS x86_64:

| Cell (merge of two inputs) | Parent 0113374 (job 0896d7) | Head de44b66 (job f7880a) |
|---|---|---|
| `terms`: 55,729 input terms, 59,997 postings, with positions minus without | +51,616 (0.86 per posting, 0.93 per input term) | +48 (0.0008 per posting) |
| `terms`, whole merge with positions | 55,064 (0.92 per posting) | 3,497 (0.058 per posting; the rest is per document, strata's) |
| `counted`, 44,956 postings | 7,905 | 6,979 (-926, 12%) |
| `counted`, +135,044 postings | +1,962 | +1,835 |

The per-posting vector (removed by 7b0b2fc) cost about 1 per posting more: doc-views' mutant
per-posting-positions counted +113,252 for those +135,044 postings. In Xapiand's terms this round
removes the design's `positions_reader::read` row (0.6 / 22.0 per C-logs document / C-wiki article,
indexing-allocations D5); the 22.1 / 67.1 vector row went with 7b0b2fc. Neither is measured in
Xapiand yet: that needs indexing-allocations' prospect pin at or past de44b66 and its counting job.
Bytes unchanged: `digest` (4e676ab's pin) and `reuse` (0113374's) at both commits (f7880a, aa384a).
Mechanism note: docs/mechanisms/merge-positions.md. prospect:00012a9 replaces document-views.md's merge section with a link (msg from the lead).

## Rulings I made

- Scope: the per-posting vector was already gone (doc-views-prospect), so this round removes what
  remains of the merges' positions cost, the reader built per term and input, by reopening one
  reader per input. Queries still build a reader per cursor (sizeof unchanged, so phrase
  expansion's byte charge per cursor, phrase_expand.hh:163, is unchanged).
- Not inline arrays for the two tails: +1 KiB per reader would change query cursors' charged size.
- The readers' buffers (two tails of under a block each, per input) are not charged to `m.memory`:
  bounded by 1 KiB per input for the whole merge, as the per-term readers were uncharged before.
- A1 bound: positions over the same documents without positions, under one allocation per 64 input
  terms (head +48 for 55,729; parent +51,616). A constant per term with room for the buffers' growth.
- A2: `digest` keeps its 4e676ab pin; `reuse` is pinned at 0113374 (20,184 bytes, fnv1a
  6a7b33e3561fbcb5), proved there by the proof commit's job.
- No clang-format config in prospect; files keep their existing style.
