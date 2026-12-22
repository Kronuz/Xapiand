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

- A2 The peak's cause fixed at its mechanism, each change with before and after footprint (macOS `phys_footprint`): S no worse than X on both corpora. Linux cgroup `memory.peak` is memory-floor-linux's.
- A3 No query or indexing class regresses past D198's margins (speed-floor's driver, strict).

## Contracts

None.

## Decisions

- Lead, 2026-12-22: Linux `memory.peak` moves from A2 to its own quest, memory-floor-linux (needs this one), as the owner's default said: a local qemu VM, later. It measures the landed 8 MiB bound; a Linux miss reopens the bound there.
- Lead, 2026-12-22 (pipelined-flush probe 261222-093337-16c6be, C-logs, 3 rounds, docs/s: master 14928/14222/14455; serial 4 MiB 13785/13463/12887; pipelined 4 MiB 13319/13637/12343; unbounded 15081/14746/14753 at 200 flushes against about 595): pipelining recovers nothing, so the serial wait is not the cost; each flush's fixed cost is. Pipelining is dropped. Two things in parallel: (1) the ruled fallback, bound 8 MiB, with A2 on both corpora and A3 on every D198 class; (2) one profile of a 4 MiB run against an unbounded one that names the per-flush fixed cost by function (a sync, a commit, a per-batch allocation or lookup). If (2) finds a cost a flush need not pay, remove it at 4 MiB and measure again; otherwise 8 MiB lands if A3 passes.
- Lead, 2026-12-22 (option 2's bound costs C-logs 7.7% docs/s and the agg_terms p99 verdict; no bound value meets both corpora: 16 MiB fails C-wiki at 137.7 vs X 131.2, 8 MiB keeps 4-6% of the C-logs loss): option 1, pipeline the flush. At the bound, DocIndexer::take starts the pending writes' apply and keeps preparing; it awaits that apply only at the next bound, before an update of a pending id, before any stored read and at the close, so at most two bounds' worth is held; the bound stays 4 MiB. First a probe on a probe branch that proves the serial wait is the cost (one C-logs sweep); if it does not recover at least half the loss, take option 2 (8 MiB) and rerun A3. This is the bound mechanism's third round (owner rule V5): a lifecycle table of every pending state (idle, preparing, applying, both) and each transition's trigger goes in the journal before code, and A3 reruns every D198 class at the result. Owner informed.
- Lead, 2026-12-17 (converge memory-floor, split): A2's C-wiki row and A3 move here; memory-floor lands A1 (its perf note; c3 reverted, its code equals master). Starts after indexing-restructure phase 4 lands (ruling (a) of memory-floor, 2026-12-16). Start from docs/perf/memory-floor.md "What is left".

Lead, 2026-12-22 (converge): ruling: The design is final: the pending count is each document's held_bytes() plus the per-write constants, bounded at 8 MiB per child (Decisions Xapiand:f6eb04730, 3c169adc5). The 4 MiB flush cost is strata's merges per small batch (hunt row), not DocIndexer's; no more bound rounds here. Remaining: the review's F1 test with its fails-without mutant, then accept and land; Linux memory.peak is memory-floor-linux's.; the count resets after a design-lens APPROVE reviewed after it.

## May land early

Tests and the perf note.

## Tasks

None: one contributor (performance, strong, high).
