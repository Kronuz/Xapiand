# torn-founding: A node whose founding a power cut tore restarts and founds again

Risk: high. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status torn-founding`.

## Outcome

cluster-gate's power-loss seed 1 (job 261231-130051-b39126, the harness fixed at Xapiand:b5bb3ef95) replays the
log to an entry during a lone node's first start, before any write: the restart exits 78 with "cluster: refused:
token (.xapiand/cluster holds a join key and no certificate: run with the token ...)" (src/cluster/identity.cc:581).
`found_cluster` (identity.cc:316-335) publishes ca.key, then consensus's `Joined::save` writes node.key, ca.pem and
node.pem (node.pem last); a cut between them leaves a directory `resolve_identity` reads as a torn join. No write
was acknowledged, but the node never starts again without an operator, so the release's deferred power-loss tier
(cluster-gate r2-powerloss, release A9, D247) cannot pass. After this quest a torn founding is told apart from a
torn join and founds again on restart; a torn join still refuses as it does now.

## Acceptance criteria

- A1 [artifact] The journal lists every file founding and joining write, in order, and each prefix a cut can
  leave, with the start's verdict for each (found again, refuse as a torn join, or load), from the code at
  file:line (identity.cc and consensus's Joined::save at the pinned commit).
- A2 A torn founding (each prefix A1 names for founding) restarts and founds a fresh cluster of one; a torn join
  (node.key from a join, no node.pem) still refuses with today's message; a whole identity still loads. Tests in
  tests/cluster/test_cluster_node.cc, each failing without the fix (a mutant job with a FAIL line).
- A3 [artifact] Founding again never discards what another node could hold: the journal shows the cluster port is not open
  and no peer could hold this cluster's id before founding completes (identity.cc, server.cc at file:line).
- A4 cluster-gate's power-loss seed 1 passes at the fix (a job running harness/power_loss_check.sh from cluster-gate's
  branch or master once it lands, with the Linux build of the fix).
- A5 [ci] CI green at the landed commit.

## Contracts

None.

## Decisions

The lead, 2026-12-31 (D247): release-breaking: the release's power-loss tier fails on it, and a node that
cannot restart after a power cut is a crash in effect.

The lead: the mark that tells founding from joining is a file founding writes first (ca.key today, before any
node.key) or an explicit marker; consensus's Joined::save is not changed here (another repository).

## May land early

None.
