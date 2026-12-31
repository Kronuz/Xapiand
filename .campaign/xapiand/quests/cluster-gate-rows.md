# cluster-gate-rows: the cluster gate's failover, Xapian-era comparison and scale rows have a harness and run at the release candidate

Risk: normal. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status cluster-gate-rows`.
Split from cluster-gate's A5, A8 and A10 (architecture review .campaign/xapiand/reviews/cluster-gate-architecture.md,
section 4 and its addendum).

## Outcome

Three of the release gate's rows had no harness when the gate went active. This quest builds it first (a failover
timing loop, an ingest/search/aggregation driver against the final Xapian release's Linux build, per-group samplers),
lands it with smokes, then runs the rows at the release candidate under the gate's rule: after every first-release
quest whose file set meets the rows' job inputs has landed. Results go to `docs/gates/cluster-rows.md`, which
cluster-gate's report cites. VMs: our VM range only (port 18782's), never Detent's or strata's.

## Acceptance criteria

- A1 R5 Failover: write unavailability after a leader kill, p99 over 100 kills on VMs, stated
  against the old 300 s stall plus a 10 to 30 s election (jobs)
- A2 R8 Against the Xapian-era cluster: ingest, search and aggregation on the same 3 VMs, beating
  the final Xapian release on every row, ingest at `ack=none` with `quorum` beside it; the old
  cluster on D14's multicast L2; five interleaved trials (`exclusive` jobs)
- A3 R10 Scale statement: memory, descriptors and idle CPU per group at 10^4 groups per node;
  first-write latency for a new index and after a reopen, against master; the per-host retained turn
  log after 10^4 write-once indexes go idle; keepalives per second against the node count; the
  root's records, memory, checkpoint and install, a node's cache, and end-to-end index creations per
  second against index and shard counts (`placement`'s measurements, and the scale rows folded from the old shard-groups A8 and A9,
  distributed-search A5 and A7 and cluster-membership A5; one `exclusive` job of at most 10 minutes
  each, and the statement)
- A4 [artifact] `docs/gates/cluster-rows.md`: each row's command, commit, jobs and result.
- A5 [ci] CI green at the landed commit.

## Contracts

None: harness and measurements.

## Decisions

The lead: the harness lands early with smokes (one short run per row); the measured runs happen once, at the
release candidate. A defect a row finds is its own quest.

## May land early

The harness with its smokes.
