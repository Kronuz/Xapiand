# query-fixed-cost-table: The query-fixed-cost final table on master: C-logs agg cells at 0.8x X, C-wiki classes stated (split from query-fixed-cost)

Risk: normal. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status query-fixed-cost-table`.

## Outcome

The final table of query-fixed-cost's work, measured on master after it lands: the C-logs agg_terms and
agg_stats cells against X, and every C-wiki class's p50 and p99 against X with the fixed-cost stages' cut
stated per class, on clean loads, in `docs/perf/query-fixed-cost-table.md`. Split from query-fixed-cost
(its former A3) by the architecture review Xapiand:6b77e9b8d, section 4.

## Acceptance criteria

- A1 The final table under `exclusive` on master's candidate: the C-logs agg cells at most 0.8x X at
  p50 and p99 over at least five rounds (the median round decides; fixed cost has no role there); every
  C-wiki class's p50 and p99 against X with the fixed-cost stages' cut stated per class (median, not
  mean); losses stated; Linux VM rows beside them (cross-platform rule), not gating. Each load is held
  through its stop until its merges commit and passes loadstate.sh unchanged.
- A2 [artifact] `docs/perf/query-fixed-cost-table.md`: the table, each row naming its job, commit and
  the sha256 of the binaries it ran.

## Contracts

Consumes the query path query-fixed-cost lands; changes no code.

## Decisions

- Lead, 2026-12-26: a miss by the rounds' spread (0.60-1.32 of X on C-logs, review F6) is
  speed-floor's row, never a code round here.

## May land early

The harness under .scratch.

## Tasks

- T1 The table (performance, strong tier, high effort).
