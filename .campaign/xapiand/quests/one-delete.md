# one-delete: one index-delete path: the own delete through the root's tombstone

Risk: high. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status one-delete`.

## Outcome

Xapiand has one index-delete path. A node's own delete, including a cluster of one, goes through
the root's tombstone like every other delete: the closed mode's local intent path (drop_here, the
Finishing struct, the `index.` intent), the tagged root word and the live Node swap at the first token
are deleted, and the port opens in place. D2's residue (X1, X3 in reviews/cluster-design.md) closes by
deletion: an acknowledged write can never be lost to a stale delete. Design first (D213; the outside
diagnosis at /Users/kronuz/code/Kronuz/campaign-v3/.scratch/campaign-v3/cluster-architecture/report.md,
sections 2.1, 3.1-3.3, 3.5).

## Acceptance criteria

- A1 [artifact] `docs/design/one-delete.md`: the design (ownership, steps each landable alone, what is
  deleted, the lifecycle table of a delete on a cluster of one and on many), APPROVEd by the design lens
  before code.
- A2 A cluster of one deletes through the root's tombstone: the fifteenth re-check's D2 probe
  (.scratch/xapiand/review-cluster-correctness/r96_detached.py) and the sixth check's X3 case (two shards,
  failure at `shard`, writes to both after the failure) pass with no acknowledged write lost, each with a
  fails-without; a restart mid-delete completes it exactly once.
- A3 Deleted, not kept beside: drop_here, Finishing, the `index.` intent kind and the Node swap are gone
  (a grep gate in the suite); node-local `.`-paths keep a delete with the same guarantees, stated in
  docs/mechanisms/index-delete.md.
- A4 The `cluster` check (3 and 5 nodes) and the `^cluster_` suite pass at the landed code.
- A5 [ci] CI green at the landed commit.

## Contracts

Consumes cluster's root record, tombstone and leave protocol as landed (cluster quest). Provides no
new wire or format; removes the `index.` intent format (formats stay open until release).

## Decisions

- D213 (lead): freeze cluster at round 97; this quest replaces round 98's fence and incarnation
  (parked at Xapiand:14da6dfe9 on local branch park/xapiand/cluster-r98, reference only).
- Open (design): whether the closed mode survives at all after this, or a later one-schema-home quest
  removes it (diagnosis step 3; D202's on-disk format surface decides release scope).

## May land early

None.

## Tasks

T0 design doc (design, strong, high). T1 build to the approved design (implementation, strong, high; after T0).
