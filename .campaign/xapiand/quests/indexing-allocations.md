# indexing-allocations: allocations per document cut 5x across msgpack, strata and the engine bridge (split from indexing-throughput)

Risk: high. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status indexing-allocations`.

## Outcome

Indexing a document allocates at least 5x less than master at indexing-throughput's merge-base
(295.2 allocations per document on C-logs, 455.3 on C-wiki; job 261223-114700-822810), counted, with
identical output. indexing-throughput's ranked plan (docs/perf/indexing-restructure.md, "the profile at
S7 and the ranked plan") reaches only 2.2x / 2.0x site by site, so this quest starts with a design for a
per-document arena or equivalent across Kronuz/msgpack, strata and src/engine/strata.

## Acceptance criteria

Three to five, at outcome level: `- A1 <criterion>: <the test that shows it>`. An untagged one
needs a job tagged `--for A1` passing at the landed code, often the suite; tag one `[artifact]`
(a committed `path`), `[decision]` (a PLAN.md Decisions id), `[manual]` (checked by hand) or `[ci]`
(CI green at the landed commit) when no job can show it.

- A3 Allocation churn: allocations per document fall by at least 5x (counted, not sampled) with identical output. A Kronuz/msgpack change is its own quest in that repository, named here.

## Contracts

<What this quest provides or consumes (APIs, formats, protocols), stated precisely enough that a
quest depending on it can start before it lands.>

## Decisions

- Lead, 2026-12-25: S5's pin bump pins consensus at 2aa14c68f478 (or a later main commit), not
  strata's f6bc278: cert-ca-replace needs 2aa14c6 (a graceful Control close is no node gone; SSL
  calls on a cleared error queue), a descendant of f6bc278, and drops its own CMakeLists.txt edit
  once this lands (cert-ca-replace is after this quest).
- Lead, 2026-12-25 (supersedes the line above, msg-1474): consensus stays at bc89f1a here.
  2aa14c6 does not build without src/cluster/identity.cc's port to consensus c9620a7's ct::join,
  which is cert-ca-replace's (e9fc2c49b..0ccef3eec). This quest bumps strata and prospect only;
  cert-ca-replace bumps consensus with its identity.cc change and takes CMakeLists.txt back once
  this quest lands.
- Lead, 2026-12-25 (correctness review B1, B2): A3 stays at 5x. The fix round bumps msgpack to a
  main commit with the map pool (msgpack:c3a7b36 or later; S1's Xapiand half), adds the stored-blob
  seal test (B2), and after prospect-merge-positions (S6) lands bumps prospect to it and counts again
  at the head. If the count is above 55 / 83, S7 (Kronuz/task's recycling allocator) is next, per the
  design; past that, the lead brings A3 to the owner with the numbers.

- Lead, 2026-12-23: split from indexing-throughput by converge (its outcome, 2x X, holds on macOS at
  3.4x / 4.3x). First step: a design assignment (strong, high); msgpack and strata changes are their
  own quests in those repositories.
- Owner, 2026-12-23 (D223): in the first release.
- Lead, 2026-12-23: the design step owns docs/design/indexing-allocations.md only; the code files
  (indexing-throughput's set, Kronuz/msgpack and strata as their own quests) join when
  indexing-throughput lands (`after`).

- Lead, 2026-12-23 (design review, CHANGES B1-B4): the revision fixes B1-B4 and folds N1-N10.
  Q1 (a): views only, strata owns what it keeps (B3). Q2 (a) once B2's links no longer own.
  Q3 (a): merges count toward A3 (background work is not free); A3 is measured after
  indexing-throughput lands. Q4: the msgpack, strata and prospect quests start once the revision's
  re-check approves, and S4 lands with S5's pin bump (N8). A3's proof adds peak-memory rows (B1).

Lead, 2026-12-24 (converge): ruling: No fix loop: the six evidence rounds are the design's build order (docs/design/indexing-allocations.md, Build order), each stage a new mechanism with its own counted bound: S2 (counted harness, take path; be824e, 49d2ec, b8d65d, 33a0c8, 832763, b9a1cb) and S3 (pmr documents from a per-thread builder, flat sorted values, the batch Region; f26cd00ee, jobs ff0d55..0007e8). The class that ends it is the design's allocation budget per stage; the S3 rulings (C-logs bound at 71.0/72.2 with S5 taking the strata DocField/DocValue 6.0, since src/engine/strata/shard.cc is held by drop-open-verify; D3.3, L1.5's seal, N20 and N21 to S5 after log-full-turn) are in the design's Build order. Remaining stages S4, S5, S1 (S1 waits on the owner's msgpack decision). One review at the end, per the quest.; the count resets after a design-lens APPROVE reviewed after it.

Lead, 2026-12-25 (converge): ruling: Per reviews/indexing-allocations-architecture.md (Xapiand:f2c06c1a1): not a loop; rule, no split. Land the S6 head when (1) S6's jobs pass; (2) the design's Proof of A3 runs as a pass/fail job tagged --for A3 (three counted loads per corpus, median at most 59.0 / 91.1, merges and request path as rows, peak RSS beside master's), failing at Xapiand:59d2f6a69; counts_all.sh stops being A3's evidence; (3) D3.3 gets a Debug-only seal on each pended document, set at the swap beside region->seal() and asserted by every mutator of engine::Document and StrataDocument, killing mutant b9ed5cc08 and the original B2 placed-record write; (4) CI green: harness/async_allowlist.tsv classifies the Region's four lock sections (handler.cc:3067, 3119, 3130, 3145) and lowers the lock_shard count to 24, the file joining the quest's set; (5) correctness accepted (B1 by the A3 job, B2 by the region runs). S7 and its 55 / 83 trigger leave the quest as hunt rows. A3 stays at 5x (D223); it splits into its own quest only if the wiki median misses 91.1.; the count resets after a design-lens APPROVE reviewed after it.

## May land early

<Internal code behind tests, unless the quest is a format, wire or public API. "None" when
everything waits for the review; `land --upto` refuses then.>

## Tasks

<The steps that build the feature, one agent each: `T1 <what> (files; assignment, tier, effort;
after T0)`. Each merges into the quest branch on its own tests.>
- Lead, 2026-12-24 (converge, design round 3, owner rule V5): ruling: one charging rule for every pended `Admitted`. Limits gains a class table, one row per allocation a pending document holds (region, heap term, `engine::Document`'s fields_/table_/names, `held_bytes`, the body's later zone chunks and key indexes), each naming where it lives and who charges it, deliberate non-charges included (N16). `pend` charges what lives outside the region for every document, plus `held_bytes` when the document's resource is not the current region (L1.5's check). A failed or termless object pended today with no charge (N15, handler.cc:3508-3512) gets a row and a charge: the bound covers every pended object. The test is an identity, not a bound: at each swap in S3's RESTORE runs `pending_held_bytes()` equals the region's taken bytes plus `pend`'s outside charge per pending document, and a count cell (distinct ids each holding about P/8 flush by the ninth: `pending()` <= 9) fails without the heap charge. The next review is a design re-check of this ruling (review re-check 3, Xapiand:194c9f505).
- Lead, 2026-12-24 (re-check 4, B8): ruling: the reviewer's recommended fix. D3.3 states one rule, "the apply never writes to a pended document; every change is an argument of `serialize_into`", with every write site listed (handler.cc:3324, :3328; shard.cc:295, :330, :489, :492, :493, :1088, :1139, :1189 via :1557; strata shard.cc:961, :963), and says how the group-less write (shard.cc:1100-1105) carries them. The seal test reaches each class of site (new id, 2-shard index, stored blob, slice replace, group-less write) with a mutant at :3324. N17 (charge the measured error message), N18 (the move keeps the source's resource, D3.1) and N19 (Debug assert native key equals term) fold into the same revision. No allowance fallback: one rule, no per-document slack. The next review is a scoped re-check of B8 and N17-N19 only.
- Lead, 2026-12-24: design accepted at Xapiand:7d4eb2b6c (re-check 5 APPROVE, Xapiand:466feb469). Build order: S2 now on this branch (its Xapiand files added to the file set); S3 and S5 after it on this branch, each widening the set when it starts; S1 (msgpack) waits on the owner's msgpack-map-blocks decision; S4/S6 are prospect/strata quests filed when S3 lands. N20 (shard.cc:1742, the deferred encode starts from and writes back `prepared.record`, with the stored-blob seal case on the deferred path) and N21 (the :1189 row's serial replace route) are S3's.
