# indexing-restructure: Indexing is our specialty: restructure the per-document pipeline

Risk: high. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status indexing-restructure`.

## Outcome

Indexing is Xapiand's specialty. On speed-floor's harness (C-logs, C-wiki), bulk indexing clearly beats D198's floor against v1.0.0-alpha.11 and closes the measured gap to Quickwit, by a restructured per-document pipeline rather than tuning. The profile (docs/perf/indexing-profile.md, Xapiand:dd7f6662e) puts Xapiand's own layer at 72%/57% of CPU: Schema::index alone 45%/33%, MsgPack churn 466-505 allocations and ~370 KB per document, a double encode plus zstd 9%/11%, and one serial write path per shard (76-80% busy). strata is 19%/30%.

## Acceptance criteria

- A1 [artifact] `docs/design/indexing-pipeline.md`: the pipeline from request body to strata, one mechanism per stage. It covers what Schema::index does per field and what it should do, allocation ownership (no per-document heap churn on the hot path), one encode, and a parallel write path per shard group (its ordering and durability against the group's turn and commit row). Each stage has its measured cost now and its target. Reviewed by the design lens before any phase in cluster's files starts.
- A2 Schema indexing and term generation, phase 1 (schema files): `Schema::index` CPU per document falls by at least half on C-logs, measured in CPU-seconds per 1,000 documents (not share, which moves as other stages shrink), and C-wiki's phase-1 number is stated. C-wiki's half needs phase 3 and Kronuz/analysis's analysis-bulk-append (tokenizer and intern) and is carried by the phase-3 quest of the A3-A6 split (lead entry of 2026-12-16, D220). Documents, terms, values and stored data stay identical (an identity test over both corpora, byte for byte on the index, through the one walk and its per-field memo), with a mutant per mechanism.
- A3 Allocation churn: allocations per document fall by at least 5x (counted, not sampled) with identical output. A Kronuz/msgpack change is its own quest in that repository, named here.
- A4 One encode: each document is encoded once on its way to strata; output identical.
- A5 Parallel per-shard write (after cluster lands): documents for different shards index concurrently; one shard's order, durability and the commit row are unchanged. A TSan run, a crash test and a mutant.
- A6 Before and after on speed-floor's driver, exclusive, macOS and Linux, five rounds, A/A beside each A/B, in `docs/perf/indexing-restructure.md`: docs/s, CPU per document, peak memory and index bytes per phase, losses stated. The final table puts indexing at least 2x X's docs/s on both corpora, or names the remaining limit with its profile.

## Contracts

No format, wire or API change unless the design names it. Formats stay open until release (pre-release version bumps on proof). Results stay identical.

## Decisions

- Owner (D203, 2026-12-14, Q2): O1, stop storing `_version`, lands before the release. O2, one commit
  per RESTORE, only as an opt-in parameter (`refresh=false`); the default keeps "a RESTORE answer means its
  documents are searchable".
D200 (the owner: as soon as possible), D198 (the floor), D196 (release scope).

- Lead, 2026-12-15: src/index_resolver_lru.* and tests/test_loop_yield.cc are lent to cluster until it lands (its round 93 makes DatabaseHandler take a required deadline: signature-only edits). Re-add both to this quest's files right after cluster lands, then merge main.
- Lead, 2026-12-15: src/database/schema/index.cc is also lent to cluster until it lands (round 95: a two-line lock_shard bound pass-through); this quest's schema/** glob is enumerated without it meanwhile. Restore `src/database/schema/**` right after cluster lands, then merge main (expect a trivial conflict at the two lock_shard lines).

Lead, 2026-12-15 (converge): ruling: No open finding. The evidence rounds since the last decision were reruns forced by harness defects (mutant restore keeping the backup's mtime, fixed at Xapiand:6d985c867; missing corpora env; no build in a fresh slot), not code fixes. Remaining: merge main after cluster lands, accept design and correctness with --confirm on the new jobs, land phase 1.; the count resets after a design-lens APPROVE reviewed after it.

Lead, 2026-12-16 (architecture review, reviews/indexing-restructure-architecture.md at Xapiand:20b46feb6): one walk, the other way: today's walk stays the only walk and reads the plan as its per-field memo (folded into index_new_object); plan_walk, plan_covers and S2 steps 2-7 are deleted (step 7 could not delete today's walk, the only code writing the schema from a document). Two walks never land. One A/B of the fold against Xapiand:7943cc6da under strict decides; within noise or better lands; a considerable gap goes to the owner with numbers. A3-A6 split to their phases' quests; A2's C-wiki half goes with phase 3.

Lead, 2026-12-16 (converge): ruling: Architecture review Xapiand:20b46feb6: no invariant fails at Xapiand:7943cc6da; the loop is process-caused plus one scope class (D6, G1). One walk the other way: today's walk stays the only walk and reads the plan as its per-field memo (folded into index_new_object); plan_walk, plan_covers and S2 steps 2-7 deleted. One strict A/B of the fold against 7943cc6da decides; a considerable gap goes to the owner. A3-A6 split to their phases' quests.; the count resets after a design-lens APPROVE reviewed after it.

Lead, 2026-12-17 (converge): extended by 1 rounds: D220.

## May land early

Each phase with its identity test, mutant and measurement. The design doc once its review approves.

## Tasks

T0 design (strong tier, high effort). Then one performance contributor per phase, by file set: phase 1 schema now; one encode and allocation work in src/engine/strata/document.* when memory-floor releases it; the parallel write in handler, pool and shard after cluster lands.

- Lead (2026-12-09, design review CHANGES, reviews/indexing-restructure-design.md): D6 is ruled by the standing rule "one implementation per mechanism": option (a), the plan walk becomes the only indexing walk; the old walk's features migrate to it step by step under the identity test, and the old walk is deleted at the end of phase 1 or 2, never kept beside it. D5: A4's turn side (shard.cc, handler.cc) starts after cluster lands; phase 3 lands its non-turn half first. Q4: the serial per-group JC (apply, inversion, segment build) is the architectural cap; designing it away is strata's quest strata-parallel-ingest, which this quest's A6 final table waits on for the 2x target.
- Lead (2026-12-09, design re-check R1, reviews/indexing-restructure-design.md): superseded or lost entries fail in order, as today (shard.cc:1300-1309); they are never proposed again in a later turn. Phase 4 carries a seam test (slice k superseded after slice k+1 is placed, a key repeated across them) that fails without it. R2 and R3 are text fixes folded into phase 1's first commit. Phases 1-3 start now; the design is not re-reviewed again: phase 4's code review checks S5 against these rows.
