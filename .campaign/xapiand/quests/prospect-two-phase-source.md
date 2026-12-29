# prospect-two-phase-source: prospect's source_scorer intersects in two phases: a conjunction's other legs lead, the column only confirms

Risk: normal. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status prospect-two-phase-source`.

## Outcome

prospect's `source_scorer` (include/prospect/operators.hh:585) takes part in a conjunction in two
phases: `approx_next`/`approx_advance` step over the slot's present ordinals and `matches()` runs the
source's `accept`, so a selective term leads and the column confirms its candidates instead of being
scanned forward. Results are identical to today's scorer on every query; a narrow range under a term
gets fast without a wide range under a frequent term paying for it.

## Acceptance criteria

- A1 Identity: for conjunctions of terms with range, prefix and exact column sources (narrow, wide,
  empty, all-documents, multi-segment, deleted documents), the two-phase scorer returns the same
  documents, counts and scores as today's: a new test/two_phase_source_test.cc run by the suite,
  and a mutant (e.g. `matches()` always true, or `approx_advance` skipping one ordinal) failing it
  on a FAIL line.
- A2 Speed, measured in Xapiand by query-floor: Xapiand's C-logs term_range class at the pinned
  prospect, against today's prospect (eef601d) and X, strict, 5 rounds with an A/A beside it:
  term_range/count and /search p50 below X (the probe gave 0.33x and 0.73x), and no range class
  slower than base beyond the A/A's spread. The probe's wide-range loss under `status:200` (10-20%)
  is removed by one cost choice inside the scorer (which phase leads, from the leg's estimated
  cost), or stated with its numbers if it survives.
- A3 [artifact] docs/perf/two-phase-source.md (and its row in docs/perf/README.md): the mechanism,
  the before/after table, and the remaining loss if any.

## Contracts

Provides: `source_scorer`'s two-phase iteration (approximation plus `matches()`) through prospect's
existing scorer interface; no public API, format or wire change. Consumed by query-floor, which
bumps Xapiand's prospect pin (CMakeLists.txt:768) once this lands.

## Decisions

- Lead, 2026-12-16 (query-floor's question, option a): the fix lands in prospect as one mechanism;
  no Xapiand-side wrapper (option b, a second implementation) and no stated loss (option c) unless
  A2's measurement fails. Starting point: query-floor's probe patch
  /Users/kronuz/code/Kronuz/Xapiand/.scratch/xapiand/query-floor/probe/source-scorer-two-phase.patch
  (30 lines, against prospect eef601d) and docs/perf/query-floor.md "Probe" on
  quest/xapiand/query-floor.

## May land early

None: the review sees the scorer change with its identity test.

## Tasks

None: one contributor (performance, strong, high).
