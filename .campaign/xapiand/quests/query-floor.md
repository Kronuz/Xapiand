# query-floor: Queries meet D198's margin: counts without scores, range counts without whole value lists

Risk: normal. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status query-floor`.

## Outcome

Every query class of speed-floor's harness meets D198 against v1.0.0-alpha.11 (p50 and p99 at most 0.8x), starting with the dry run's misses (speed-floor, Xapiand:37f4fec42): C-logs exact counts over ranges (1.11-1.59x slower), C-logs term_range searches (p50 1.63x), C-wiki `and` (p50 0.93-1.06) and phrase (p99 1.05). Release item (D198).

## Acceptance criteria

- A1 Counts compute no scores: a count's path never scores a match (suspect `src/engine/strata/search.cc:714-715`, 28% of count-scan samples); identical counts on every harness query, and a test that fails if a count scores.
- A2 Range counts and range searches decode only what the range needs (suspect `src/multivalue/range.cc:397-418`, 52% of count-scan samples); identical results.
- A3 The per-request unpacker buffer is reused, not freed per request (`src/server/search_views.h:166`; 32% `madvise`, 20% free on sub-millisecond queries), if the profile still shows it after A1-A2.
- A4 Before and after per class, on speed-floor's driver under `strict` (one `exclusive` run for the final table), five rounds, in `docs/perf/query-floor.md`, losses stated: every C-logs class at most 0.8x X at p50 and p99 on macOS except the agg cells; C-wiki and the C-logs agg cells measured and stated, their 0.8 carried by query-floor-wiki (D221).

## Contracts

No format, wire or API change; results stay identical.

## Decisions

D198. Profile first, one change at a time, an A/A beside each A/B; stop at the margin or the third loser in a row and report.

Lead, 2026-12-17 (converge): ruling: D221: the C-wiki rows and the two C-logs agg cells are a different mechanism (a per-request fixed cost on sub-ms queries in prospect and its pins, plus the bump's +10-15%), split into query-floor-wiki; A4 asks 0.8 of the C-logs classes, which the exclusive finals 2786e1/245dd1 meet (0.008-0.737x X), and states the rest. No further fix rounds here: the gate at the final head, then land.; the count resets after a design-lens APPROVE reviewed after it.

## May land early

Each change with its identity test once it is measured.

## Tasks

One contributor: performance, strong tier, high effort. (files; assignment, tier, effort;
after T0)`. Each merges into the quest branch on its own tests.>

- Lead (2026-12-08): cluster changes `src/engine/strata/search.cc` (231 lines on its branch), so this quest starts with A2 (range.cc) and the measurement; A1's search.cc change starts once cluster lands, when the lead widens the file set.

- Lead (2026-12-08, A2 at its file set's floor, profile job 261208-182657-77a703): the change at Xapiand:6969cdb2e lands early once its identity and mutant jobs pass. Range counts still miss; their time now goes to counts scoring every match (34%, A1, after cluster), value column reads (24%, in prospect), postings (7%), and the range filter leading the scan when its cost ties the term cover's. The column reads and the planner tie are the next experiments, in prospect's repository and src/engine/strata/ respectively, once A1 lands.
