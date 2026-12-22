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

- Lead, 2026-12-22 (option 2's bound costs C-logs 7.7% docs/s and the agg_terms p99 verdict; no bound value meets both corpora: 16 MiB fails C-wiki at 137.7 vs X 131.2, 8 MiB keeps 4-6% of the C-logs loss): option 1, pipeline the flush. At the bound, DocIndexer::take starts the pending writes' apply and keeps preparing; it awaits that apply only at the next bound, before an update of a pending id, before any stored read and at the close, so at most two bounds' worth is held; the bound stays 4 MiB. First a probe on a probe branch that proves the serial wait is the cost (one C-logs sweep); if it does not recover at least half the loss, take option 2 (8 MiB) and rerun A3. This is the bound mechanism's third round (owner rule V5): a lifecycle table of every pending state (idle, preparing, applying, both) and each transition's trigger goes in the journal before code, and A3 reruns every D198 class at the result. Owner informed.
- Lead, 2026-12-17 (converge memory-floor, split): A2's C-wiki row and A3 move here; memory-floor lands A1 (its perf note; c3 reverted, its code equals master). Starts after indexing-restructure phase 4 lands (ruling (a) of memory-floor, 2026-12-16). Start from docs/perf/memory-floor.md "What is left".

## May land early

Tests and the perf note.

## Tasks

None: one contributor (performance, strong, high).
