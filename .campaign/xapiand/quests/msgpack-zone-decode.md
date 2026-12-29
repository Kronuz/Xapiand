# msgpack-zone-decode: Decode a batch of documents into one zone

Risk: normal. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status msgpack-zone-decode`.

## Outcome

Xapiand decodes a RESTORE batch's documents into one zone (arena) owned by the batch: no heap allocation per object, array or string on the decode path, freed at once when the batch ends. indexing-restructure's design (docs/design/indexing-pipeline.md, S1, on its branch) names it: decode accounts for most of the 465-505 allocations per document (job 261209-044306-ed4241).

## Acceptance criteria

- A1 A zone decode API beside nothing: the existing decode path becomes the zone path (one mechanism), with today's owned-object behavior as the zone's default. Every existing test passes; output identical.
- A2 Allocations per decoded document fall by at least 10x on speed-floor's corpora (counted), with a test that fails if a decode path allocates per node.
- A3 Fuzzed under ASan and UBSan; a mutant per ownership rule.
- A4 Before and after decode time per document, strict, in docs/perf/zone-decode.md.

## Contracts

Kronuz/msgpack's public API: callers migrate (all callers are ours: Xapiand, Detent, our libraries), no shims.

## Decisions

D200. Needed by indexing-restructure's phase 2.
