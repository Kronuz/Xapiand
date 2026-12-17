# memory-floor: Peak memory no worse than the final Xapian-only release

Risk: normal. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status memory-floor`.

## Outcome

Xapiand on strata's peak physical memory is no worse than v1.0.0-alpha.11's on speed-floor's workload: today S/X peak footprint is 1.05-1.08 on C-logs and 1.32-1.44 on C-wiki over the whole load (X peaks at 126-144 MiB; the dry run's 79.9 MB was taken before X's peak), attribution at Xapiand:c6a68c114. Release item (D198).

## Acceptance criteria

- A1 Where the peak is allocated, attributed by a heap profile at the peak (allocation sites with bytes), in `docs/perf/memory-floor.md`.
- A2 The peak's cause fixed at its mechanism, each change with before and after footprint (macOS `phys_footprint`) and Linux cgroup `memory.peak`: S no worse than X on both corpora.
- A3 No query or indexing class regresses past D198's margins (speed-floor's driver, strict).

## Contracts

No format, wire or API change; results stay identical.

## Decisions

D198; metric per speed-floor's lead row (footprint on macOS, memory.peak on Linux). The file set widens to the files the attribution names; the lead widens it.

Lead (2026-12-16): the C-wiki residual that scales with documents prepared at once is indexing-restructure phase 4's (the parallel write in handler, pool and shard): one prepare mechanism, so no slicing in handler.cc here (option a). Phase 4 bounds prepared bytes per write; memory-floor measures C-wiki again after it lands (this quest is already `after` indexing-restructure).

## May land early

The attribution (A1) alone.

## Tasks

One contributor: performance, strong tier, high effort. (files; assignment, tier, effort;
after T0)`. Each merges into the quest branch on its own tests.>

- Lead (2026-12-08, A1 done at Xapiand:c6a68c114): S's peak is a spike while a request's 4,000 documents are all prepared before the first write, ~50 KiB live each. Fixes in order: fixed first reservations in StrataDocument; the field table in engine::Document as a flat vector; then, once cluster lands (it changes handler.cc and search_views.cc), the empty `prepared` tuple's 8 KiB zone, one zone per parsed chunk, and preparing in PENDING_BYTES slices. The file set widens to handler.cc and search_views.cc then.
