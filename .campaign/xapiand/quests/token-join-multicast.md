# token-join-multicast: A token join takes its seeds from multicast

Risk: high. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status token-join-multicast`.

## Outcome

A node started with a join token and no `--seed`, on a LAN where multicast works, learns seeds from
the members' announcements (D141's group and port) and joins over TLS exactly as with `--seed`. The
announcements are hints only: a seed learned this way is asked with the token and verified by its node
certificate, so a forged or stale announcement costs a failed attempt, never an admission. With
multicast off or unavailable, the join still exits with "no seed to ask" and says multicast found none
within its limit. Finding F6 of the cluster gate (docs/gates/cluster-release.md), v0.4.0 parity
(D196, D247): the zero-flag LAN demo.

## Acceptance criteria

- A1 [artifact] The cause and design: the journal names where a token join gets its seeds
  (identity.cc join_cluster, server.cc's start order), where multicast announcements are heard
  (node.cc `Node::multicast`), and how a listener runs before the node starts (thread, socket, bound)
  without opening the cluster port early (torn-founding's A3 order holds); docs/mechanisms has a
  how-it-works note.
- A2 A three-process cluster on loopback multicast: a fourth node with a token and no `--seed` joins
  and serves a write; the same with multicast disabled exits with the stated message within its limit;
  a forged announcement (a port no member serves, or a member of another cluster) is skipped and the join
  still completes from a real one: a test tagged `--for A2`, with a fails-without at a mutant where the
  join ignores announcements.
- A3 Bounded and honest: listening for announcements is bounded by the join's limit, every wait is
  classified by async_check and the request-deadline table where they apply, and no announcement
  content reaches the identity directory before a verified join: the same test's assertions plus
  async_check in CI.
- A4 The gate's VM formation keeps one multicast row (a node joins with a token and no `--seed`)
  beside its `--seed` rows: a job on the VMs tagged `--for A4` (cluster-gate's harness at its landed
  commit, `--ref GATE` if it has not landed).
- A5 [ci] CI green at the landed commit, every platform.

## Contracts

Consumes D141 (multicast is a seed source only; joining and membership are TLS with node
certificates). No wire change: the announcement format is the one `Node::multicast` already sends.

## Decisions

- D247 (owner): a v0.4.0 parity behavior that does not work is release work; F6 is one (the
  cluster-gate design review, finding G9). The lead's earlier default (after the release) is withdrawn.
- Open, the contributor's to settle in the journal: listen in resolve_identity's thread before the
  join, or start the node's seed listener first; whichever keeps the port closed until the identity
  is whole.

## May land early

None.

## Tasks

None: one contributor (implementation, strong tier, high effort).
