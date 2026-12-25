# doc-views-prospect: journal

State: waiting on jobs 0c983d 9022cf 9e4dc7 24e167 80abb0 b095bf 2b8c9f 1905e2 8cfd3d at prospect:0113374; passed: 0c983d 9022cf 9e4dc7 24e167 80abb0 b095bf 2b8c9f, mutants d782e5 d9cfb7 4b730d 57b6b8 failing as required; CI 51736398977 green
Quest: .campaign/xapiand/quests/doc-views-prospect.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- Round 1 (prospect:7b0b2fc): library done (reader.hh views + hooks' thread scratch + inverted codec,
  values.hh views + codec, merge.hh flat positions, positions_reader::append, inverter.hh keep_values
  span), strata pinned at 159c2ff6, test/owned_document.hh (owning builder, `view(storage)`, `kept()`).
- Round 1 (prospect:8ea3f97, 89fa94c): every builder in test/, fuzz/ (phrase_expansion_fixture.hh),
  tools/ (prospect_engine.cc, parity_terms.cc) builds views; bench/ needed none (segment_writer only).
  Tests document_views_test (A1), counted_apply_test (A2), merge_positions_test (A3), count_new.hh;
  docs/mechanisms/document-views.md (A5). Goldens re-pinned for strata's segment format 0x8000000E
  (bytes 8-15 only, checked per fixture with cmp). Debug suite locally: 59/64 before the re-pin, the
  5 failures all goldens; after it fixtures, format13, reorder, docids, segment pass.
  Local runs: counted apply (Release) +1,051 allocations for 44,800 more terms inverting, +360 whole
  (decode-copies-terms mutant: +45,174); merge +1,962 for +135,044 postings (base and the
  per-posting-positions mutant: +113,252). Mutants fail locally: hooks-in-place (caller's encoding
  changed), key-view (digest key invariant), decode-copies-terms, per-posting-positions.

- Fix round 1 (prospect:a207ae4, 0113374), review doc-views-prospect-correctness at 89fa94c:
  F1 a207ae4: tuple_buffer.hh copies a term's bytes only when it has some (an empty term's view has
  null data); document_views_test's titles carry the empty term now and then. macOS UBSan does not
  flag it (Apple's memcpy has no nonnull; local probe of the unguarded copy passed fields and
  document_views), so the fails-without is Linux: CI 51726547320 linux-asan-ubsan `fields` at 89fa94c.
  F2+F3 0113374, class "allocation counting under sanitizers": a plain build replaces every form of
  new/delete (nothrow added); under ASan/TSan count_new.hh replaces nothing and counts through
  `__sanitizer_install_malloc_and_free_hooks` (pthread_self + atomics: a thread_local's first touch
  inside malloc allocates on macOS, which overflowed the stack in a first try). Sites: each new form
  (plain, aligned, nothrow) x each build (Release replaces, ASan hooks, TSan hooks); the value check
  per site is `count_news_counts()` (exactly 3 for a plain, an aligned and a nothrow new), run first
  by both counted tests in each build's job. Local: Debug, ASan (alloc_dealloc_mismatch=1) and TSan
  give the same counts (A2 +2,251/+360 for 44,800 terms; A3 +1,962 for +135,044 postings).
  Mutants merged up to 0113374 (plumbing, no checkout): hooks-in-place 2f606f5, key-view c4e02d5,
  decode-copies-terms b614818, per-posting-positions e397eb3; new count-new-plain 6bbe824 (89fa94c's
  harness at the head: the nothrow new goes uncounted, count_news_counts fails).

## Next

1. Jobs in Evidence and CI run 51736398977 (linux-asan-ubsan, linux-tsan) at prospect:0113374;
   then `campaign accept doc-views-prospect correctness --confirm F1=<CI asan>/9e4dc7
   F2=2b8c9f F3=1905e2`, suite 0c983d (lead).

## Blocked on

Nothing. For the lead: F1's fix is in include/prospect/tuple_buffer.hh, outside the file set the
brief lists; the assignment named it, so I made it. Please add it to the quest's file set.

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A1 | 261225-000225-9e4dc7 (ASan+UBSan: document_views, counted_apply, merge_positions, fields), 261225-000222-9022cf (Release); fails without (ASan): 261225-000241-d782e5 (hooks-in-place), 261225-000244-d9cfb7 (key-view) |
| A2 | 261225-000228-24e167; fails without (ASan): 261225-000247-4b730d (decode-copies-terms); 261225-012124-8cfd3d (count-new-nothrow prospect:b0b486c, Release: the plain harness replaces no nothrow new, so count_news_counts fails); 44930d (count-new-plain) did not compile: it reverted the harness count_news_counts lives in |
| A3 | 261225-000230-80abb0 (head: counted + digest), 261224-224533-5040ad (base commit's merge, same digest, proof/doc-views-prospect/base-digest prospect:dac374e; rerun at dac374e returned it reused); fails without (ASan): 261225-000250-57b6b8 (per-posting-positions) |
| A4 | 261225-000533-0c983d (check suite, `campaign verify`), 261225-000233-b095bf (Release suite, every target; the same run as 0c983d, queued before I saw verify was the tool's way), 261225-000235-2b8c9f (ASan+UBSan suite, every target, alloc_dealloc_mismatch=1), 261225-000238-1905e2 (TSan suite, every target); CI 51736398977 at prospect:0113374 |
| A5 | [artifact] docs/mechanisms/document-views.md (prospect:0113374) |

Correctness review findings:
- C-F1 (prospect:a207ae4): confirm 9e4dc7 (fields + document_views under UBSan) and CI 51736398977
  linux-asan-ubsan `fields`; fails without: CI 51726547320 job 159905591844 at 89fa94c.
- C-F2 (prospect:0113374): confirm 2b8c9f and CI 51736398977 linux-asan-ubsan `merge_positions`;
  fails without: CI 51726547320 job 159905591844 (alloc-dealloc mismatch) and 44930d.
- C-F3 (prospect:0113374): confirm 1905e2 and CI 51736398977 linux-tsan (builds counted_apply_test);
  fails without: CI 51726547320 job 159905591877 (duplicate operator new at link).
- N1 not folded: narrowing needs the manifest log's framing to find the CRC (strata's
  manifest_log.hh), or offsets hard-coded into one fixture; neither is small. Open for the lead.
- N2 folded: the four mutants rerun in the ASan build (d782e5, d9cfb7, 4b730d, 57b6b8).
- N3 not folded: the scratch is private to the hooks, so a trim has no test that fails without it
  short of exposing it; one vector per applying thread, sized by the widest document.
- Superseded at 89fa94c, not cancelled (contributors cancel none here): fcfec5, f3f006, 690127,
  1fb78d, d7d8ee, ce0838 and mutants 63f7db, 53a192, 782add, 2a3269.

Messages: msg-1445 (mine, file set) resolved by the widened file set.

## Result

<When the round's jobs pass: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Rulings I made

- Hooks' scratch: strata 159c2ff6 lends no scratch to `resolve`/`buffered`, so the first hook on a
  part copies its field headers into a thread-local vector (`inverted_plugin::headers`) and both
  rewrite there; strata encodes the part (keep_whole) before the next document's hooks run
  (index_apply.hh:311-322), so nothing kept points into it. Goes when strata lends one.
- Whole-record codec (encode_part/decode_part, in memory and logged commands only, not a segment
  format): layout in docs/mechanisms/document-views.md; decode validates ref kind, flags, counts.
- Test builders: test/owned_document.hh (owning document, `view(storage)`, `kept()` process arena
  for documents that outlive their builder); tools build into the transaction's storage, cleared
  after each apply.
- Thresholds: A2 under one allocation per 10 extra terms (16 vs 128 terms, same documents: a
  debug build's repeat check grows one vector per document); A3 under one per 20 extra postings
  (same documents, 4x postings: per-block impacts and strata's per-document key map cancel or stay
  under it). Mutants sit at ~1 per term / posting.
- A3 digest: FNV-1a of the merged bytes past strata's 16-byte prefix (bytes 8-15 carry strata's
  format version, bumped 0x8000000D to 0x8000000E by the pin); full files equal past byte 16
  (cmp at base and head). Base proof: branch proof/doc-views-prospect/base-digest (prospect:dac374e,
  base + the test).
- Goldens: re-pinned (PROSPECT_WRITE_FIXTURES); fixtures_test's C17 accepts a files-family change
  with a segments bump (the manifest log embeds the segments' version: bytes 162, 167 0x8D->0x8E);
  reorder T7 hashes past the prefix, equal at base (08bd84ce840e6fe7).
- Mutants (merged up to the head, one file each): hooks-in-place (reader.hh, A1), key-view
  (tuple_buffer.hh, A1, the lead's inverter key decision), decode-copies-terms (reader.hh, A2),
  per-posting-positions (merge.hh = base's, A3).
