# analysis-bulk-append: Tokenize into a caller's reused buffer, appending in bulk

Risk: normal. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status analysis-bulk-append`.

## Outcome

Tokenization appends terms into a caller-owned, reused buffer in bulk, with interned field and term handles, instead of building per-token objects. indexing-restructure's design (S2t, on its branch) measures C-wiki's term generation at tokenizer 38% and intern 26% of its samples; this is the tokenizer's half.

## Acceptance criteria

- A1 One tokenizer API: the bulk-append path replaces the per-token path (callers migrate, no shims); identical tokens on speed-floor's corpora and the library's own tests.
- A2 Tokenizer CPU per document falls by at least half on C-wiki (counted, strict), with a test asserting no per-token allocation.
- A3 Fuzzed under ASan and UBSan; a mutant per rule.
- A4 Before and after in docs/perf/bulk-append.md.

## Contracts

Kronuz/analysis's public API: callers migrate, no shims.

## Decisions

D200. Needed by indexing-restructure's A2 on C-wiki.
