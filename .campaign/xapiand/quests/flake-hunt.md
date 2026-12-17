# flake-hunt: Master's suite passes under load: each flake in the hunt list has a named cause and a fix

Risk: normal. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status flake-hunt`.

## Outcome

Master's suite passes on a loaded shared host. Each intermittent failure in the hunt list (.campaign/xapiand/hunt.md rows 15 and 697-707: test_loop_yield :855 serial model, cluster_process_schema_record, cluster_process_paused under ASan, cluster_parity_delete's solo delete, cluster_process_three's leader and down-time checks, cluster_process_cold_lagging's stop) has a named cause, in the product or in the test, and a fix at that cause. A timing bound names its mechanism (probe period, suspect count, stop deadline) or becomes a load-independent measure. The foreign-schema delete race (row 698) is one-delete's D10 and the exit-order use-after-free (row 705) is clean-close's: this quest checks they are routed, not fixed here.

## Acceptance criteria

Three to five, at outcome level: `- A1 <criterion>: <the test that shows it>`. An untagged one
needs a job tagged `--for A1` passing at the landed code, often the suite; tag one `[artifact]`
(a committed `path`), `[decision]` (a PLAN.md Decisions id), `[manual]` (checked by hand) or `[ci]`
(CI green at the landed commit) when no job can show it.

- A1 Each row's cause, with the evidence that names it (a log, a trace, a reproduction under `quiet light` with load), in docs/dev/flakes.md: one section per row, present tense.
- A2 A product cause gets a fix with a test that fails without it (a mutant or the reverted fix, on a FAIL line); a test cause gets a fix whose bound names its mechanism.
- A3 Each fixed case passes 20 consecutive runs under load (beside a light build of the suite), as one job per case; the full suite passes 3 consecutive runs as jobs.
- A4 [artifact] docs/dev/flakes.md, and each fixed hunt row marked DONE by the lead with its commit.

## Contracts

None. A product fix outside the file set goes to the lead first (Blocked on), which widens the set or routes it to the quest holding the file.

## Decisions

- Lead, 2026-12-17: master flakes now fail most gate runs (three different ones on memory-floor's code, which equals master, on one evening; host load ~50 on 16 CPUs). Starts after parity-rows lands (it holds tests/cluster/test_cluster_process.py). test_loop_yield.cc (row 15) is indexing-restructure's until it lands and test_index_delete* is one-delete's: their rows are diagnosed here (A1) and fixed when the file comes free, which the lead adds to the set.

## May land early

Each case's fix with its evidence, by increment: a flake fixed is worth landing alone.

## Tasks

None: one contributor (implementation, strong, high), cases in order of how often they fail gates.
