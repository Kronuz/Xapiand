# cert-renewal: journal

State: blocked on lead: design check of M8's lifecycle; B1 (consensus Issuer in seconds), B2 (file set), B3 (CA replacement formats)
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

1. Lead: rule B1-B3 below; launch the design review of the section.
2. After B1 and B2: build `src/cluster/cert_renewal.*` (Renewal on the home loop: the table's
   states), `identity.cc` (`certificate_lifetime()`, the renewal exchange and save), `joins.cc`
   (issuer lifetime and retry window), the founder's lifetime (`found_cluster`), the wiring in
   `node.cc` (start after membership, stop in quiesce, reload on the transport, targets from the
   directory, own port, seeds, saved peers).
3. Tests: `tests/cluster/test_cert_renewal.py` (process: A1 three nodes at a short lifetime,
   rolling restarts, writes and searches across 4 lifetimes; A2 a kill at each row of the kill
   table and a node stopped past expiry; A3 `node remove`, then its renewal refused `retired` and
   the removed identity's dial closed after 0 bytes). Mutants: no renewal (A1), the 10-minute
   retry window kept (A1), a retired key admitted (A3).
4. A5: `docs/mechanisms/cert-renewal.md`.

## Blocked on

- **B1 (consensus API; no wire or disk change).** A1's test lifetime is seconds, but consensus's
  `Issuer` (`admission_join.h:680`, at the pinned `f6bc278` and at main `0b4995f`) takes `valid` as
  `std::chrono::hours` and `retry` as `std::chrono::minutes`, and backdates notBefore by 300 s, so
  at a 30 s lifetime the certificate is born past its renewal point. Needed: `valid` and `retry` as
  `std::chrono::seconds` (source compatible for callers passing hours or minutes) and a backdate of
  min(300 s, valid/12). Then Xapiand repins consensus (`CMakeLists.txt:765`, outside this file set;
  strata pins `f6bc278`). Options: (a) a consensus quest or lead commit on consensus main, then the
  repin; (b) A1 at a 1-hour lifetime, a 4-hour test: rejected. Recommend (a).
- **B2 (file set).** Renewal needs, beyond the set: `src/cluster/node.*` (construct, start and
  stop the Renewal; `HostTransport::reload`), `src/cluster/CMakeLists.txt` (cert_renewal.cc into
  `xapiand_cluster_server`), `tests/cluster/CMakeLists.txt` (register `test_cert_renewal.py`
  cases as the `cluster_process` ones are). Recommend adding the three.
- **B3 (A4, CA replacement: wire and on-disk formats).** Steps 1-5 of the design need: the
  directory answer carrying the CA bundle (wire, `rpc_methods.*`); the root's cluster record
  holding the bundle and the replacement's progress (root record, `tokens.*`); `ca.pem` as a
  bundle (state file); consensus's `join` pinning any CA of a bundle (library); a control route
  and `xapiand cluster ca replace [--ca FILE]` (`control.*`, the CLI). Options: (a) split A4 into
  its own quest after renewal lands (S2's outage is renewal; the CA certificate's own reissue is
  due at 6.7 years and keeps its key); (b) extend this quest's set with those files and rule the
  formats now. Recommend (a).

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
