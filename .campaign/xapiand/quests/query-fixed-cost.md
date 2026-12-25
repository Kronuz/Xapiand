# query-fixed-cost: C-wiki's sub-millisecond queries run at most 0.8x X: the per-request fixed cost

Risk: high. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status query-fixed-cost`.

## Outcome

Every C-wiki class and the C-logs agg cells run at most 0.8x X's (v1.0.0-alpha.11) time at p50 and
p99 on macOS, under speed-floor's driver with the C client (D224), as D198 asks. query-floor-table's
"Final table on master" (docs/perf/query-floor-wiki.md, Xapiand:6547f23e0) leaves C-wiki and/count,
and/search, phrase/count and phrase/search at p50 5-14% slower than X (24-30% cuts needed), phrase/count
p99 40% slower, and the C-logs agg_terms p50 and agg_stats p99 at 0.80-0.82x within their spread. The
profiles there (r4, r5's stage split, r6 p8, the reverted change 5) and latclient's missing-id GET
(54-67% of S's time on and/count and phrase/count) put the remainder in the per-request fixed cost,
not the query's own work. This quest finds that cost's parts and removes them by mechanism.

## Acceptance criteria

- A1 [artifact] `docs/design/query-fixed-cost.md`: the request's fixed cost split by stage (parse,
  routing, lookup, open or pin, serialize, write, teardown) for a missing-id GET and an and/count at S
  and X, measured under `strict` at master, each stage at file:line, with the change per stage and its
  predicted cut; reviewed (lens design) before code.
- A2 Per change, an identity test (every response equal before and after, speed-floor's idcheck) and
  a before/after under `strict`, A/A beside it, in `docs/perf/query-fixed-cost.md`.
- A3 The final table under `exclusive` on master's candidate: every C-wiki class and the C-logs agg
  cells at most 0.8x X at p50 and p99 on macOS, losses stated; Linux VM rows beside them
  (cross-platform rule), not gating.
- A4 The suite passes at the landed code; TSan on the changed request path when a change touches
  threads or loops.

## Contracts

Consumes the HTTP request path and the shard map lookup; changes no wire or disk format and no
response byte (A2's identity).

## Decisions

- Lead, 2026-12-24 (D230): D198's floor stands; query-floor-table lands its table as the record and
  this quest carries the misses. Design first (A1), since the remaining cost is spread across stages.

## May land early

Measurement harness and docs (A1's profile scripts, the design doc).

## Tasks

- T1 A1's stage split and the design (docs; performance, strong tier, high effort).
