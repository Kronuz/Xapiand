# analysis-bulk-append: journal

State: waiting on jobs 261209-054957-a2a2c9 261209-054959-269a67 261209-055001-d25fa5 261209-055016-105760 261209-055018-32c7ad 261209-055049-1202d1 261209-055050-97e6fb 261209-055052-99c117 261209-055054-4e9da3 261209-055057-532e9a 261209-055059-ade9d3 261209-055100-b08bc8 261209-055102-43cac6 261209-055104-c148cf
Quest: .campaign/xapiand/quests/analysis-bulk-append.md (the lead's; never edit it)
Code: Kronuz/analysis, worktree /Users/kronuz/code/Kronuz/analysis-wt/xapiand/analysis-bulk-append,
branch quest/xapiand/analysis-bulk-append (base analysis:d72eb65). Before side for A/B jobs:
analysis:3f94d05 (the bench's tokenize and digest modes on the old sink API).

## Doing

Round 1 evidence at analysis:23cd791 (code) on the before side analysis:3f94d05.

## Next

1. Read 261209-055016-105760's medians (`grep median` in its log). If xapiand after/before <= 0.5,
   write docs/perf/bulk-append.md in the analysis worktree: method (bench/ab.sh, i9-9980HK, macOS
   15.8.1, Apple clang 17.0.0, -O3 Release, thread CPU, best of 5 passes per run, 5 interleaved
   rounds, corpus sha256 a596a26c... C-wiki 50k), the medians for xapiand and english, the digest
   jobs' equality, the drafts (no ASCII path: -9%; ASCII path: 1.6x; fused copy + emit split: 2.6x
   on 5k probes). Commit it, push, set State ready for review (evidence jobs carry --inputs, so a
   docs commit keeps them counting), fill A4 and Result.
2. If a mutant job does not fail, fix its test and resubmit; if fuzz finds a crash, reproduce from
   build-fuzz/crash-* in the slot and fix with a test.
3. Probe outputs and scripts: /Users/kronuz/code/Kronuz/Xapiand/.scratch/xapiand/analysis-bulk-append
   (mutants.py rebuilds the mutant branches for a new head).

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
| A1 | 261209-054957-a2a2c9 (build-test: ctest, the vectors and sweeps through the buffer); 261209-054959-269a67 (digests of 16 configurations equal to analysis:3f94d05 on C-wiki 50k); 261209-055001-d25fa5 (same, C-logs 200k `request`); callers and migration above |
| A2 | 261209-055016-105760 (strict A/B, C-wiki 50k, 5 interleaved rounds, fails unless Xapiand's configuration's median after/before <= 0.5); 261209-054957-a2a2c9 (ctest: "No per-token allocation" counts operator new over 3 re-indexings) |
| A3 | 261209-055018-32c7ad (fuzz_index, ASan+UBSan, Homebrew LLVM, 600 s); mutants B1-B9 (docs/bulk-append.md), each --fails-without at its commit: 261209-055049-1202d1 b1, 261209-055050-97e6fb b2, 261209-055052-99c117 b3, 261209-055054-4e9da3 b4, 261209-055057-532e9a b5, 261209-055059-ade9d3 b6, 261209-055100-b08bc8 b7, 261209-055102-43cac6 b8, 261209-055104-c148cf b9; CI's linux-asan-ubsan at the pushed head |
| A4 | docs/perf/bulk-append.md (after the A2 job) |

Examined: 261209-052342-c933a2 (probe, ASCII path draft: 8,272 ns/doc, 1.6x); 261209-053634-029724 (probe, fused copy and emit split: 5,102 ns/doc vs 13,262, 2.6x, digests equal, ctest green; C-wiki 5k, light); 261209-053239-744a42 (sample). 9 mutant jobs 261209-055020..055035 cancelled (ran analysis_test directly; replaced by ctest runs whose log has a FAILED line). 261209-051318-94086e (probe, before side at analysis:3f94d05: C-wiki 5k tokenize
13,262 ns/doc xapiand config, digests recorded); 261209-051658-a170df (probe, first draft without
the ASCII path: identical digests, only 9% faster); 261209-051754-d08e64 (probe, `sample` of that
draft: word() 48%, libc++ string append + memmove 19%, emit 11%, suffix 5%, infix_of 4%).

## Result

<pending>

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
- The byte store is a `std::vector<char>` sized as room plus a used count, so appends are inline
  stores (libc++'s `std::string::append` is out of line and was 19% of the first draft).
