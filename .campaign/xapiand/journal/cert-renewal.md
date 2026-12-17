# cert-renewal: journal

State: working: design revised for D1-D3, N1-N6 (one commit); building the renewal in cert_renewal.* against consensus-issuer-seconds
Quest: .campaign/xapiand/quests/cert-renewal.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

- Design: `docs/design/cluster-membership.md`, section "M8's lifecycle: renewal and CA
  replacement" (who signs, R = notBefore + 2/3 L - j, lifecycle table, overlap, kill rows, removed
  node, cold cluster, CA replacement). Committed; the lead launches its `design` review.
- Built ahead of B1/B2, inside the set: `identity.*` (`certificate_lifetime`, `renewal_times`,
  `renewal_request`, `save_renewed`); `cert_renewal.*` (the Renewal state machine; not in any
  CMake target until B2, compile-checked locally by hand); `tests/cluster/test_cert_renewal.py`
  `exchange` (a Python DTJN0002 client: renewal by key at a relaying member and the leader with the
  token used up, a stranger refused `token`, overlap of old and renewed certificates, a removed
  key refused `retired` and its dial closed after 0 bytes: A3, A2's overlap, at current code);
  `docs/mechanisms/cert-renewal.md` draft (A5). The B1 patch for consensus, ready to apply:
  `.scratch/cert-renewal/b1/consensus-issuer-seconds.diff` (in this worktree, untracked).

## Next

1. Register `cert_renewal.cc` in `xapiand_cluster_server` (src/cluster/CMakeLists.txt) with
   `XAPIAND_CLUSTER_TEST_SWITCHES` under BUILD_TESTS (N4); share the exchange step and save with
   `join_cluster` (N5); `joins.cc` and `found_cluster` pass `certificate_lifetime()` and the retry
   window (against consensus-issuer-seconds via -DFETCHCONTENT_SOURCE_DIR_CONSENSUS until the repin).
2. Renewal gains an injectable wall clock (D1's skew check before saving, logged with the offset)
   and the cold path's hook (D3); `tests/cluster/test_cert_renewal.cc` constructs it directly over
   loopback hosts: renew, skew lagging/within tolerance, retired, cold path retired/active.
3. Last, after one-delete lands: the wiring in `node.*` (start with the node, before admission:
   N3) and `Membership::reload` in `membership_node.*` (D2); `RootRecords`' applied-copy read for
   the cold path in `membership_root.*` (see Blocked on).
4. Process tests in `test_cert_renewal.py`: A1 (short lifetime, rolling restarts, writes and
   searches over 4 lifetimes, a node reaching the cluster through a seed past the first notAfter:
   D2), A2 (crash points at each kill row; a node stopped past expiry); jobs and mutants.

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
| A3 | <no evidence yet> |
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
