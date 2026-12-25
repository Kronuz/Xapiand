# query-floor-table: C-wiki term/and/phrase at 0.8x X, and the prospect bump's fixed cost (split from query-floor-wiki)

Risk: normal. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status query-floor-table`.

## Outcome

query-floor-wiki's changes (r1-r6) are measured on master after it lands: before = the landing's
first parent, after = the landing. The table in docs/perf/query-floor-wiki.md gives every C-wiki
class and the C-logs agg cells against X, losses stated. r6 change 5 (the body's DOM in
`Request::decode`'s frame, build job 261223-193954-35e2e6) gets its A/B first, at most once more:
if C-wiki phrase and `and` p50 do not reach 0.8x X past the A/A, the experiment budget is spent
(the third loser in a row) and the lead brings the owner the measured table with the choice to
accept it or open a new design quest for the per-request fixed cost.

## Acceptance criteria

Three to five, at outcome level: `- A1 <criterion>: <the test that shows it>`. An untagged one
needs a job tagged `--for A1` passing at the landed code, often the suite; tag one `[artifact]`
(a committed `path`), `[decision]` (a PLAN.md Decisions id), `[manual]` (checked by hand) or `[ci]`
(CI green at the landed commit) when no job can show it.

- A3 [artifact] `docs/perf/query-floor-wiki.md`: "Final table on master". The arms are named commits, not the branch's code, so its jobs are cited in the doc. Before and after per class, speed-floor's driver under `strict`, five rounds, one `exclusive` run for the final table, in `docs/perf/query-floor-wiki.md`, losses stated, each C-wiki class and C-logs agg cell named as meeting or missing 0.8x X at p50 and p99 on macOS (the target itself moved to query-fixed-cost, D230); results identical (an identity test per change).


## Contracts

None.

## Decisions

- Lead, 2026-12-23: split by the converge rule after six evidence rounds on A3, as indexing-table was from indexing-throughput; the profiles and changes (A1, A2, A2b, A4) land with query-floor-wiki.

## May land early

None: measurement and docs only.

## Tasks

One contributor: performance, strong tier, high effort. (files; assignment, tier, effort;
after T0)`. Each merges into the quest branch on its own tests.>
