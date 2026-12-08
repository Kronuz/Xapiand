# memory-floor: Peak memory no worse than the final Xapian-only release

Risk: normal. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status memory-floor`.

## Outcome

Xapiand on strata's peak physical memory is no worse than v1.0.0-alpha.11's on speed-floor's workload: today 149.5 MB vs 79.9 MB footprint at load (speed-floor dry run, Xapiand:37f4fec42), 1.26-1.37x on RSS. Release item (D198).

## Acceptance criteria

- A1 Where the peak is allocated, attributed by a heap profile at the peak (allocation sites with bytes), in `docs/perf/memory-floor.md`.
- A2 The peak's cause fixed at its mechanism, each change with before and after footprint (macOS `phys_footprint`) and Linux cgroup `memory.peak`: S no worse than X on both corpora.
- A3 No query or indexing class regresses past D198's margins (speed-floor's driver, strict).

## Contracts

No format, wire or API change; results stay identical.

## Decisions

D198; metric per speed-floor's lead row (footprint on macOS, memory.peak on Linux). The file set widens to the files the attribution names; the lead widens it.

## May land early

The attribution (A1) alone.

## Tasks

One contributor: performance, strong tier, high effort. (files; assignment, tier, effort;
after T0)`. Each merges into the quest branch on its own tests.>
