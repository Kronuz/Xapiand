# memory-floor-wiki: Peak memory no worse than the final Xapian-only release (split from memory-floor)

Risk: normal. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status memory-floor-wiki`.

## Outcome

Xapiand's indexing peak memory is no worse than the final Xapian-only release on C-wiki as on C-logs (memory-floor measured C-logs at 0.76 of X; C-wiki stays at 1.17, its batch-scaling residual). The residual is indexing's prepared bytes per write, which indexing-restructure phase 4 bounds; this quest measures the result and fixes what remains at its mechanism.

## Acceptance criteria

Three to five, at outcome level: `- A1 <criterion>: <the test that shows it>`. An untagged one
needs a job tagged `--for A1` passing at the landed code, often the suite; tag one `[artifact]`
(a committed `path`), `[decision]` (a PLAN.md Decisions id), `[manual]` (checked by hand) or `[ci]`
(CI green at the landed commit) when no job can show it.

- A2 The peak's cause fixed at its mechanism, each change with before and after footprint (macOS `phys_footprint`) and Linux cgroup `memory.peak`: S no worse than X on both corpora.
- A3 No query or indexing class regresses past D198's margins (speed-floor's driver, strict).


## Contracts

None.

## Decisions

- Lead, 2026-12-17 (converge memory-floor, split): A2's C-wiki row and A3 move here; memory-floor lands A1 (its perf note; c3 reverted, its code equals master). Starts after indexing-restructure phase 4 lands (ruling (a) of memory-floor, 2026-12-16). Start from docs/perf/memory-floor.md "What is left".

## May land early

Tests and the perf note.

## Tasks

None: one contributor (performance, strong, high).
