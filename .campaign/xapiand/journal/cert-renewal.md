# cert-renewal: journal

State: waiting on jobs 261217-012115-f2b3c8 261217-012118-2bb076
Quest: .campaign/xapiand/quests/cert-renewal.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

- Design: section "M8's lifecycle" committed (4fbf7bada), revised for the review's D1-D3 and
  N1-N6 in d4c5298f7 (one commit, for the recheck).
- Code (round 1, before the node wiring): `identity.*` (`certificate_lifetime` gated by
  `XAPIAND_CLUSTER_TEST_SWITCHES`, `issuer_retry`, `renewal_times`, `renewal_request`,
  `save_joined` shared with `join_cluster`); `joins.cc` and `found_cluster` pass the lifetime and
  retry window; `cert_renewal.*` (Renewal: injectable clock, skew check before saving, `issued`
  logged as skew, the cold hook, a throwing reload stops); CMake registers `cert_renewal.cc`, the
  switch define under BUILD_TESTS, `xapiand_cluster_test_cert_renewal` (renew, skew, retired) and
  the Python `exchange` case.
- Local builds use `.scratch/cert-renewal/consensus-b1` (the pinned consensus plus
  consensus-issuer-seconds' Issuer diff) through -DFETCHCONTENT_SOURCE_DIR_CONSENSUS.
- Local run of `exchange` at the old binary: renewal issued at both members; "newer" failed because
  the issuer's 10-minute retry cache answered the join's certificate (as designed); the test now
  sets a 240 s lifetime and waits past its 20 s window.

## Next

1. Read jobs 261217-012115-f2b3c8 (A3) and 261217-012118-2bb076 (renew, skew: D1's test); fix and
   rerun only what fails. Both build against `.scratch/cert-renewal/consensus-b1` (pinned consensus
   plus consensus-issuer-seconds' Issuer diff, 1 h backdate cap): keep that directory until the repin.
2. Not pushed: CI builds at the pinned consensus, where `joins.cc` and `found_cluster` passing
   seconds to `Issuer(hours)` do not compile. Push after the repin (one-zstd's pin commit).
3. Last, after one-delete lands: `node.*` wiring (Renewal from the node's start, before admission;
   targets: leader, members, own port, seeds, saved peers; reload calls `HostTransport::reload` and
   a new `Membership::reload`, D2) and the cold signer (`prepare_admit` over the applied copy and a
   `ct::Issuer` in process, D3; needs `membership_root.*`, Blocked on). Then the process cases: A1
   (lifetime 24 s, 3 nodes, rolling restarts, writes and searches over 4 lifetimes, a node through
   a seed past the first notAfter), A2 (crash points per kill row; stopped past expiry), with the
   mutants (no renewal, 10-minute window, no Membership reload, cold path without the predicate).
4. Found while testing: a renewer refuses a member whose own leaf expired (`ca`): the targets
   order and the cold path cover it; worth a row in the mechanism doc once the wiring lands.

## Blocked on

- **File set for D3's cold path:** `src/cluster/membership_root.*` (a read of the applied copy at a
  follower: run `prepare_admit` over it without committing, and the copy's CA and key). Recommend
  adding it to the set for the last wiring step, beside `node.*` and `membership_node.*`; if the
  lead prefers, the cold path moves to cert-ca-replace (which also needs the root's records) and
  this quest states the cold cluster as a limit.

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | <no evidence yet> |
| A2 | <no evidence yet> |
| A3 | 261217-012115-f2b3c8 (pending: exchange process case, retired unit case) |
| A4 | <no evidence yet> |
| A5 | <no evidence yet> |

## Result

<none yet>

## Messages and review findings

- msg-1 (lead rulings B1-B3): B1 taken (consensus-issuer-seconds, local builds against it); B2
  taken (CMake files mine; node.* wiring last, after one-delete); B3 taken (A4 to cert-ca-replace;
  the design keeps its CA steps marked as that quest's).
- D1 (clock skew): the section's "Clock skew" paragraph states the tolerance, the backdate
  min(1 h, L/12); two table rows (issued not valid on this clock: logged with the offset, nothing
  saved; consensus's `issued`: logged as skew past the tolerance); a not-yet-valid own certificate
  at start logged. Test: Renewal with an injected clock lagging past and within the tolerance.
  Limit: when consensus's own check refuses first (`issued`), the offset is unknown to Xapiand
  (the refusal carries no certificate); the line names the tolerance instead.
- D2 (every holder): "Every holder of the context": one reload step for the transport and
  `Membership::reload`; built last after one-delete. Test: A1's process case reaches the cluster
  through a seed past the first notAfter; mutant without the Membership reload.
- D3 (one issuance path): the cold path runs `prepare_admit` over the voter's copy and signs
  through `ct::Issuer` in process; needs `membership_root.*` (Blocked on). Test: retired refused,
  active signed.
- N1: overlap is L/3 + j in [L/3, 5L/12); cold paragraph rewritten. N2: both race rows written
  (also go to docs/mechanisms/cert-renewal.md). N3: "Renewal starts with the node, before M7's
  admission". N4: the variable is read only under `XAPIAND_CLUSTER_TEST_SWITCHES` (BUILD_TESTS).
  N5: one exchange step and save shared with `join_cluster`. N6: rows for malformed, version, a
  busy close, and a reload that throws.

## Rulings I made

- Renewal is the join exchange with the saved key and an empty secret: admission by pin (M4's
  retry rule, `prepare_admit`) already names the node, commits nothing and spends no use. One
  signing path for joins and renewals, no new wire method.
- R is read from the certificate (notBefore, notAfter), never from a setting, so a restart or a
  changed lifetime needs nothing on disk; jitter j uniform in [0, L/12).
- The test lifetime is the environment variable `XAPIAND_CLUSTER_CERT_LIFETIME` (seconds) in the
  signing process, not a CLI option, so it stays out of the user surface.
- The cold-cluster fallback (a root voter past R with no leader signs its own renewal from its
  copy's CA key) is in the design because S2's outage includes it; it is built with the rest.
