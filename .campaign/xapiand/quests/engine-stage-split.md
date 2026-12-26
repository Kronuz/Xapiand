# engine-stage-split: C-wiki's query engine stage split into Xapiand's adapter, prospect and strata at the median

Risk: normal. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status engine-stage-split`.

## Outcome

C-wiki's engine stage (S's `engine::search` span in query-fixed-cost's stamps) is split into
Xapiand's adapter, prospect's matcher and strata's postings and document reads, per class (and/count,
and/search, phrase/count, phrase/search) at the median query and p99, S against X, so each repository's
share of the gap to 0.8x X is a measured number with a file:line. It names, per part, the change and
its predicted cut, and sets the first criterion of the quests D231 names: prospect-phrase-cost,
prospect-and-cost, and, only if still missing, and-search-hits and phrase-p99-tail.

## Acceptance criteria

- A1 [artifact] `docs/perf/engine-stage-split.md` "Split": the parts sum to the engine stage within
  2% per class under `strict` (median, not mean), each part at file:line with its repository named,
  S's probe overhead placed by stage (query-fixed-cost's design check F2), A/A beside it.
- A2 [artifact] `docs/perf/engine-stage-split.md` "Quests": per part, the change, its predicted cut
  and the quest's first measurable criterion; the per-thread CPU split behind the hunt row on S's
  doubled server CPU per request (2x X's on C-wiki).

## Contracts

None: a measurement; probe builds stay on local branches.

## Decisions

- Lead, 2026-12-24 (D231): the engine stage carries C-wiki's misses at the median (query-fixed-cost
  design check Xapiand:8908f7b79, F1); this quest measures before any engine quest starts.

- Lead, 2026-12-24 (query-fixed-cost design check F7, Xapiand:428967fcb): engine parity is not
  enough; each class's target is X's engine stage less its residual (and/count 3-8 us at the band,
  10-15 by per-query medians; phrase/count 3-20, 7.6-12.6; and/search 26-31), so the quests this one
  names set their first criterion below X's engine by that residual.

- Lead, 2026-12-25 (the clean-load rerun, jobs 261225-084934-31a3a2 to 261225-084942-1f2ea9): the
  clean-load residuals rule (median of the four estimates: and/count none, and/search 41-46,
  phrase/count 28-33, phrase/search 38-43); the recomputed and F7 sets stay beside them. The note's
  "The named quests' first criteria" table with that column is the first criterion of each quest it
  names.

## May land early

The note and its scripts.

## Tasks

- T1 The split and the note (performance, strong tier, high effort).
