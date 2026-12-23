# cert-renewal: Node certificates renew before they expire (M8)

Risk: high. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status cert-renewal`.

## Outcome

A cluster keeps trusting its own nodes past the certificates' one-year lifetime with no operator
step. Each node renews its certificate at two thirds of its lifetime from the cluster CA, through
the root, and peers accept the new certificate while the old one is still valid; the CA itself can
be reissued (cluster-membership.md M8, and the CA's replacement after every root replica is lost).
Source: the owner's D195 (2026-12-08), closing cluster's security finding S2 (Node certificates
expire after 365 days and nothing renews them: `identity.cc:311`, `joins.cc:112`).

## Acceptance criteria

- A1 A node renews at two thirds of its lifetime and stays linked: a cluster test with a short
  lifetime (seconds, a test-only setting) runs past three lifetimes with writes and searches
  between nodes never refused; a fails-without job at the unrenewed code shows the links refused.
- A2 Overlap: during the renewal window, peers accept both the old and the new certificate, and a
  node restarted mid-renewal comes back with a valid one (kill at each renewal step).
- A3 A removed node cannot renew: `node remove` then its renewal is refused, and S1's probe still
  closes it after 0 bytes.
- A5 [artifact] `docs/mechanisms/cert-renewal.md`: how renewal works, its lifecycle and its
  failure rows.

## Contracts

Consumes cluster's identity and join paths (`src/cluster/identity.*`, `joins.*`) and the root's
records. Changes the certificate's lifetime handling; no HTTP API change.

## Decisions

- Lead, 2026-12-22: one-delete and consensus-founding-adopt (the consensus repin) have landed. The wiring step needs src/cluster/node.cc and membership_root.*, which records-view holds (active, in its suite round), so cert-renewal waits for records-view and then takes node.*, membership_node.* and membership_root.* into its set; its branch merges master first.
- D195 (owner, 2026-12-08): its own quest, after cluster, required before the first release.

- Lead, 2026-12-17 (B1-B3): B1 (a): consensus's `Issuer` takes seconds (quest consensus-issuer-seconds), then Xapiand repins consensus; until it lands, jobs build against it with FETCHCONTENT_SOURCE_DIR_CONSENSUS. B2: src/cluster/CMakeLists.txt and tests/cluster/CMakeLists.txt added; `src/cluster/node.*` is one-delete's (73 changed lines): renewal lives in cert_renewal.*, tested by constructing it directly, and the node.* wiring is the last step, after one-delete lands (ordered). B3 (a): A4 (CA replacement, wire and disk formats) is its own quest, cert-ca-replace, after this one; still in the first release (D195).
- Lead, 2026-12-23 (correctness review R6): a reload that throws does not stop renewal: it logs
  a warning and retries on the renewal's backoff, like a failed exchange; errors never end the
  loop silently. D2's seed-rejoin case and D3's retired-copy case are due in this quest (review
  R2, R3), not deferred.

Lead, 2026-12-23 (converge): ruling: The class is renewal admission at every signer. All three signing paths (the exchange at a leader, the copy at a leader, the copy at a leaderless voter) now go through one admission, prepare_admit plus issued() (node.cc:71-92, membership_root.cc:970), so retired, removed, other-node and not-newer refusals hold on each; the re-check at 5714f0fd1 closed R1-R6 with five killed mutants. R7 was tooling (async allowlist rows for writer-thread calls), not the mechanism. No further code rounds: the rounds left are reruns at 494510f42. N1 (the copy path reads applied, the exchange reads pending) is a follow-up quest, not this one.; the count resets after a design-lens APPROVE reviewed after it.

## May land early

None.

## Tasks

One contributor: design check of M8 against cluster's landed code first, then build.
