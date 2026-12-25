# group-commit-flush: Concurrent commits in one index group share one device flush

Risk: high. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status group-commit-flush`.

## Outcome

Commits that reach an index group's `sync_and_commit` (include/strata/group/group.hh:1391, :1415)
while another commit's device flush is pending or running are made durable by one shared flush,
not one each, and every commit is acknowledged only after a flush that started after its bytes
were written. Today each Xapiand restore request pays its own `F_FULLFSYNC`: 14.0% of C-logs'
wall after indexing-throughput's T3 (Xapiand docs/perf/indexing-restructure.md, "What the turn
holds after T3", job ending 0782d5), an upper bound of 1.16× faster.

## Acceptance criteria

- A1 [artifact] A design note `docs/design/group-commit-flush.md`: which flushes are shared (the
  commit's device flush, and whether the log's completion-queue flush already batches), the
  ordering rule (an acknowledgement follows a flush that began after its write), what a failed
  flush answers to every waiter, crash points, and how a waiter that arrives during a running
  flush is handled (joins the next one, never the running one). Reviewed by a design lens before
  any code lands.
- A2 Durability is unchanged per acknowledgement: a crash test at each point the note names (the
  faultlab or sim harness in test/group) shows every acknowledged commit survives and no commit is
  acknowledged before its flush; a --fails-without job with a mutant that lets a waiter join the
  running flush.
- A3 A failed shared flush fails every commit that waited on it, with the error: a test with a
  --fails-without job.
- A4 Measured: strata's ingest bench (test/group/ingest_bench.sh) with concurrent committers, on a
  real directory with flush counts, before and after at named commits, an
  exclusive A/B with an A/A; honest magnitude, including CPU per document. In
  `docs/perf/group-commit-flush.md`.
- A5 The suite and TSan (CI's linux-tsan, and a local TSan job of the group tests) pass at the
  landed code.

## Contracts

Provides: `sync_and_commit` keeps its signature and its durability promise to callers; only the
number of device flushes per commit changes. Xapiand picks it up with a strata pin bump
(indexing-throughput or a pin quest).

## Decisions

- Lead, 2026-12-23: opened from indexing-throughput's ranked steps (second, recommended first: it
  keeps every acknowledged request durable). Apply-after-the-turn (the first, 1.28×) changes when
  a write becomes visible and waits for this one.
- Formats are open until release; this quest changes none. If the design needs an on-disk change
  (a new edit or marker), stop and ask the lead.
- Lead, 2026-12-23 (Q1, option a): Xapiand holds the shard's turn across `checkpoint()`
  (shard.cc:624, :637), so its commits never overlap and this quest alone gains nothing there.
  A4's strata half (the ingest bench with concurrent committers, a real-directory mode and flush
  counts) lands with this quest; its Xapiand half is measured by indexing-throughput's step that
  releases the turn before the checkpoint, at a strata pin with this quest. Q2-Q4 (flushes off the
  chore, a position-based join, a cross-group journal-flush combiner) wait for those numbers.
- Lead, 2026-12-23 (design review CHANGES, B1): parked. The review's model (job ending 27fcc2)
  predicts 1.98 flushes per request and 1.000x calls/s on C-logs with the turn released; the
  bench shares nothing at K=2. Revisit when a workload keeps 4 or more commits per group in
  flight, or indexing-throughput's per-request checkpoint question keeps the checkpoint.
- Lead, 2026-12-24: the model rerun at master's A6 rates (job 261224-144955-43b15c; cycle 141 ms C-logs, 369 ms C-wiki, 4 senders) predicts 1.000x to 1.001x calls/s and 1.97 to 1.99 flushes per call, inside the A/A spread (0.985-0.996): stays parked. Revisit only for a workload whose requests per group in flight overlap their checkpoints (think time near the checkpoint's), measured first.

## May land early

None.

## Tasks

- T1 The design note (docs; design, strong, high).
- T2 The mechanism, tests and measurements (after T1's design review; implementation, strong,
  high).
- Lead, 2026-12-24: indexing-throughput landed (Xapiand:e5864abe0436) and keeps the request's checkpoint (Shard::commit counts it apart from the autocommit, Xapiand:49d498507), so the park's second condition is met. Next: rerun the design review's model (job ending 27fcc2) at master after indexing-table's table lands; unpark only if it predicts more than the A/A spread on C-logs or C-wiki.
