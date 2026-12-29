# indexing-table: Indexing is our specialty: restructure the per-document pipeline (split from indexing-restructure) (split from indexing-throughput)

Risk: high. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status indexing-table`.

## Outcome

indexing-throughput's before/after speed table exists, measured on master: before is master at indexing-throughput's landing's first parent, after is the landing commit, so no commit of the branch moves under the measurement. macOS and Linux (document-gate's qemu VM, D105), exclusive, five rounds with an A/A beside each A/B, on C-logs and C-wiki. A step that loses on Linux is reverted on master by its own commit (T2 Xapiand:b0ed1f27c, T3 9bf6c55c5, S7 aa02789cc, F1 d5c831e67), so indexing-throughput lands as a merge, not a squash.

## Acceptance criteria

Three to five, at outcome level: `- A1 <criterion>: <the test that shows it>`. An untagged one
needs a job tagged `--for A1` passing at the landed code, often the suite; tag one `[artifact]`
(a committed `path`), `[decision]` (a PLAN.md Decisions id), `[manual]` (checked by hand) or `[ci]`
(CI green at the landed commit) when no job can show it.

- A6 [artifact] Before and after on speed-floor's driver, exclusive, macOS and Linux, five rounds, A/A beside each A/B, in `docs/perf/indexing-restructure.md`: docs/s, CPU per document, peak memory and index bytes per phase, losses stated. The final table puts indexing at least 2x X's docs/s on both corpora, or names the remaining limit with its profile.


## Contracts

None: measurement and docs only.

## Decisions

- Lead, 2026-12-23 (converge, architecture review reviews/indexing-throughput-architecture.md at Xapiand:3d6626a7f): A6 split from indexing-throughput because head moves cancelled its measurement and two commits of master cannot move under it. The bar stays at least 2x X on both corpora, or the remaining limit named with its profile; the last Linux number on record is S at 0.645 of X on C-logs (indexing-throughput Decisions, 2026-12-22), so this can fail.

- Lead, 2026-12-23 (branch run before the split, job 261223-180317-00f6b4, macOS C-logs 200,000
  documents, five rounds, S = Xapiand:f86ba3cdb against its merge-base): 2.29x the docs/s
  (25,410 against 11,120), CPU per 1k documents 24% lower (0.119 against 0.157 s), and peak memory
  28% higher (143.8 against 112.2 MiB). D198 requires memory no worse, so the table states the
  peak per phase and, if master shows the same rise, names its cause (the write buffer's budget or
  the pipeline's in-flight documents) for a follow-up quest; this quest measures, it does not fix.

- Lead, 2026-12-23 (job 261223-182239-18e6f0, the VM build of the merge-base): it failed at configure because its FetchContent directory (/home/strata/it/deps-B) holds a CMakeCache.txt made in another build's directory (/home/strata/mf/deps-S). Each VM build here uses its own fresh FETCHCONTENT_BASE_DIR (or one created by this quest's own build), never a copied one.

## May land early

None.

## Tasks

None: one contributor (performance, strong, high), started at indexing-throughput's landing. (files; assignment, tier, effort;
after T0)`. Each merges into the quest branch on its own tests.>
