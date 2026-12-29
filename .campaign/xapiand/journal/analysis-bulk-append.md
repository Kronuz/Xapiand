# analysis-bulk-append: journal

State: ready for review at analysis:a488ba4
Quest: .campaign/xapiand/quests/analysis-bulk-append.md (the lead's; never edit it)
Code: Kronuz/analysis, worktree /Users/kronuz/code/Kronuz/analysis-wt/xapiand/analysis-bulk-append,
branch quest/xapiand/analysis-bulk-append (base analysis:d72eb65). Before side for A/B jobs:
analysis:3f94d05 (the bench's tokenize and digest modes on the old sink API).

## Doing

Round 2 at analysis:a488ba4: CI's linux-tsan link fix (test.cc) and docs/perf/bulk-append.md (A4).

## Next

1. None: every criterion has a passing job at analysis:a488ba4 and CI run 48339774992 is green
   (macos-arm64 rerun passed). Await review.

## Round 3 read (reruns at a488ba4, current toolchain)

- 261214-005510-619611 build-test: 2 of 2 pass.
- 261214-005509-68bdba, 261214-005509-8b939f: digests equal on C-wiki 50k and C-logs 200k.
- 261214-005509-c054b1 strict: Xapiand's median 10,371.7 -> 3,681.1 ns/doc, 0.355 (bound 0.5);
  English 43,542.2 -> 33,333.6, 0.766.
- 261214-005509-6b21b3 fuzz: 2,819,670 runs in 601 s, no crash.

## Round 2 read

- 261209-074302-f0e0f9 build-test at a488ba4: 2 of 2 tests pass.
- 261209-074307-d8062e b6 mutant (frees both stores): fails at test.cc:410
  `CHECK(allocations == before)`, "27 allocations for 126 terms". Counts.

## Round 1 read (jobs at analysis:23cd791)

- A1 digests: 16 of 16 equal on C-wiki 50k (261209-054959-269a67) and C-logs 200k
  (261209-055001-d25fa5) against analysis:3f94d05 (the base's library). build-test green
  (261209-054957-a2a2c9).
- A2 strict A/B (261209-055016-105760): Xapiand's configuration median 9,759.4 -> 3,734.5 ns/doc,
  after/before 0.383 (2.61x faster), every round 0.334-0.412; English 41,127.3 -> 30,844.2,
  0.750 (1.33x).
- A3 fuzz (261209-055018-32c7ad): 2,265,346 runs in 601 s, no crash. Mutants b1-b5, b7-b9 each
  fail with their CHECK lines (test.cc:137 vectors; b5 test.cc:324-325 the append test; b7
  test.cc:156 dropped words). b6 (261209-055059-ade9d3) passed: root cause in the mutant, not the
  code: `entries_ = {}` is vector's initializer-list assign, which keeps the capacity, so the
  mutant was equivalent. The new b6 frees both stores (`entries_ = std::vector<entry>();
  bytes_ = std::vector<char>();`).
- CI red at 23cd791 (run 48316651311): only linux-tsan, a link error: TSan's static runtime on
  Linux defines operator new/delete (tsan_new_delete.cpp.o), colliding with the test's counting
  replacements. Fixed at analysis:ed44d02 as journal's turn_buffers_test does: under TSan the
  replacements are compiled out and the allocation check prints "skipped under TSan"; checked
  locally with a macOS TSan build (prints the skip line, 966 vectors ok).

## Callers and migration (A1)

The bulk path replaces the sink: `index_text(text, sink, field)` becomes `index_text(text, term_buffer&)`;
`field` is gone (`positions` is a generator member; prefix and wdf increment are the caller's, applied as
it reads the terms; a Z stem is flagged `z` instead of spelled `"Z" + prefix`). `word_scanner::scan(p, end)`
plus `text()` becomes `scan(p, end, out)`, appending to the caller's string.

| Repository | Site | Uses | Migration |
|---|---|---|---|
| Kronuz/analysis | bench/bench.cc, test/test.cc, fuzz/fuzz_index.cc | term_generator, word_scanner | in this quest |
| Kronuz/Xapiand | src/multivalue/generate_terms.cc:525-572 `GenerateTerms::text` | term_generator + sink | its own change, at the analysis pin bump: a per-thread `term_buffer`; route `t.z` to the `"Z" + prefix` field instead of testing `term.front() == 'Z'`; wdf = weight. indexing-restructure's phase 1 (S2) builds the generator once per field plan; value.cc:556-580 tokenizes a text value twice (global and field terms): with the buffer it can tokenize once and add to both fields |
| Kronuz/Xapiand | src/engine/text.cc:291-337, src/database/schema.h, src/stopper.* | is_word_char, is_ngram_char, detail::infix_of, stopper, strategies | none: unchanged API |
| Kronuz/queryparser | queryparser/parser_words.hh:36-37 (`scanner_.scan(p, end)`, `w.text = scanner_.text()`) | word_scanner | `w.text.clear(); r = scanner_.scan(p, end, w.text);` at its analysis pin bump |
| Kronuz/prospect | tools/parity.cc:200-210 `analyzed::of` | term_generator + sink | read the buffer: `terms[std::string(t.text)]`, wdf 1 (no stemmer there, so no z terms) |
| Kronuz/strata-oracle | vectors/oracle.cc | Xapian's TermGenerator, not this library | none |
| Detent | AGENTS.md:2389-2400 (documentation of the API; no code) | - | its doc at its next pin bump |

## Blocked on

msg (lead, file set): the set now has analysis.hh, fuzz/**, README.md; thanks. AGENTS.md (the repo map and invariants) is outside the file set the lead fixed; the branch changes
its map lines and the "sink's term view" invariant to match the new API. For the lead: add
`AGENTS.md` to the set (recommended), or I drop those lines and the map goes stale.

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | 261214-005510-619611 (build-test at a488ba4: ctest, the vectors and sweeps through the buffer); 261214-005509-68bdba (digests of 16 configurations equal to analysis:3f94d05 on C-wiki 50k); 261214-005509-8b939f (same, C-logs 200k `request`); callers and migration above |
| A2 | 261214-005509-c054b1 (strict A/B, C-wiki 50k, 5 interleaved rounds, fails unless Xapiand's configuration's median after/before <= 0.5); 261214-005510-619611 (ctest: "No per-token allocation" counts operator new over 3 re-indexings) |
| A3 | 261214-005509-6b21b3 (fuzz_index, ASan+UBSan, Homebrew LLVM, 600 s); mutants B1-B9 (docs/bulk-append.md), each --fails-without at its commit: 261209-055049-1202d1 b1, 261209-055050-97e6fb b2, 261209-055052-99c117 b3, 261209-055054-4e9da3 b4, 261209-055057-532e9a b5, 261209-074307-d8062e b6, 261209-055100-b08bc8 b7, 261209-055102-43cac6 b8, 261209-055104-c148cf b9; CI's linux-asan-ubsan and linux-tsan at a488ba4 (run 48339774992) |
| A4 | [artifact] docs/perf/bulk-append.md at analysis:a488ba4, from the strict job 261209-055016-105760 (0.383, 2.61x on Xapiand's configuration; 0.750, 1.33x on English); the rerun 261214-005509-c054b1 at the current toolchain confirms it (0.355, 2.82x; 0.766, 1.31x), within run-to-run spread |

Examined: 261209-052342-c933a2 (probe, ASCII path draft: 8,272 ns/doc, 1.6x); 261209-053634-029724 (probe, fused copy and emit split: 5,102 ns/doc vs 13,262, 2.6x, digests equal, ctest green; C-wiki 5k, light); 261209-053239-744a42 (sample). 9 mutant jobs 261209-055020..055035 cancelled (ran analysis_test directly; replaced by ctest runs whose log has a FAILED line). 261209-051318-94086e (probe, before side at analysis:3f94d05: C-wiki 5k tokenize
13,262 ns/doc xapiand config, digests recorded); 261209-051658-a170df (probe, first draft without
the ASCII path: identical digests, only 9% faster); 261209-051754-d08e64 (probe, `sample` of that
draft: word() 48%, libc++ string append + memmove 19%, emit 11%, suffix 5%, infix_of 4%).

## Result

analysis:a488ba4 on quest/xapiand/analysis-bulk-append (pushed): `index_text(text, term_buffer&)`
replaces the per-token sink (analysis.hh; tests, bench and fuzz migrated; callers' migrations in the
table above). Tokenizer CPU per C-wiki document 2.61x-2.82x lower on Xapiand's configuration,
1.31x-1.33x with an English stemmer; terms byte-identical on both corpora (D202). Design:
docs/bulk-append.md (rules B1-B9, each with a mutant); numbers: docs/perf/bulk-append.md.

## Rulings I made

- Prefix and wdf increment leave the generator: the buffer holds the word and a `z` flag, and the
  caller applies the field (Xapiand runs prefixless and strips the `Z` today). Bytes a prefix would
  copy per term are not written.
- Terms' bytes are contiguous in entry order, so an entry stores only its end offset (16 bytes per
  term with the position and the flag); a dropped word rewinds the end, so it leaves no bytes.
- One rule, two speeds: `word_scanner::ascii_word_end` says when an ASCII word ends with nothing
  joining, extending or making it an acronym; there the generator lowercases straight into the
  buffer. Every other word takes the scanner's full rule into the buffer's scratch string. A
  differential test checks the two on 50,000 random texts.
- Under TSan the test leaves operator new to the runtime and skips the allocation check (journal's
  turn_buffers_test does the same); the check runs in every other build, ASan and UBSan included.
- The byte store is a `std::vector<char>` sized as room plus a used count, so appends are inline
  stores (libc++'s `std::string::append` is out of line and was 19% of the first draft).
