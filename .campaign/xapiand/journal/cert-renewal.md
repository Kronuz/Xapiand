# cert-renewal: journal

State: waiting on jobs 261223-045625-76f00b 261223-045651-246ac3 261223-045627-a08b6c 261223-045630-9a3c94 261223-045633-3a6e94 261223-045636-b19488 261223-045639-587945 261223-045643-fea925 261223-045653-7f70b2
Quest: .campaign/xapiand/quests/cert-renewal.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

Review fix round 1 (correctness review CHANGES at Xapiand:b541acd6a: R1-R6). Fix commits
Xapiand:a9058aa58 and Xapiand:5714f0fd1 (code at 5714f0fd1).

- R1 (blocking): a root leader renews in process (`Renewal::leads`, node.cc), never dialing;
  the cold path and the leader share `renew_from_copy` (node.*) over
  `RootRecords::issue_from_copy` (renamed from `cold_issue`), which now admits at a leading voter
  too. One admission predicate, one Issuer. Process cases `closed`, `single` (the reviewer's probe).
- R2 (blocking): unit `seed-rejoin`: node 2 as a `cluster::Node` renews; past its first notAfter
  Membership's own `dial` reaches node 1 with no refusal, and Membership's context (new const
  `Membership::tls()`) is the saved node.pem's. Finding: the dial alone cannot fail without the
  reload: under TLS 1.3 the dialer's handshake ends before the seed judges the client's
  certificate, and `dial_seed` returns then (checked: the mutant passed the dial-only case
  locally, 7 of 7). So the review's "no `tls` refusal" is not observable at the dialer; the case
  checks the holder's context by value, which the mutant fails (local: 1 of 8 FAILED, line 393).
- R3 (blocking): unit `copy`: node 2's cold path through node 1's copy (`renew_from_copy`): an
  active copy signs; after node 2's removal it is refused `retired (retired)`, state stopped,
  nothing saved.
- R4: unit `not-newer`: a member whose Issuer keeps answers an hour; one renewal, then
  "no newer" rounds at most 6 in 5 s, one reload, node.pem unchanged.
- R5: `alive_` is `std::shared_ptr<std::atomic<bool>>`; the TSan job covers it.
- R6 (ruled): a reload that throws is `failed(..., warn = true)`: a warning and the backoff; unit
  `reload-throws` (the first reload throws, the next round renews).
- The lead's patch: server.cc logs `on_renewal` lines (warning or notice); `closed` checks the
  "renews from its copy of the root: it leads the root" line in the server log.

Mutants (off 5714f0fd1, `mutant/cert-renewal/*`): `no-leader-copy` (3d92750b2, R1: no `leads`,
the old leader-refusing predicate), `membership-not-reloaded` (0050eb6a7, R2), `copy-no-admission`
(ef6225844, R3: signs without the retired/node checks), `no-not-newer` (5a0276980, R4),
`reload-stops` (a0580dd5c, R6: the old stop).

Local at 5714f0fd1 (quiet light): all 8 unit cases OK (63 checks at a9058aa58), `closed` and
`single` OK.

## Next

1. Wait for the round's jobs (Evidence); then the lead's re-check of the correctness review.

## Blocked on

None. (Both earlier file-set asks were granted: tests/cluster/CMakeLists.txt and server.cc.)

## Evidence

Code at 5714f0fd1.

| Criterion | Evidence |
|---|---|
| A1 | 261223-045625-76f00b (unit: all 8 cases; process links, cold, closed, single); TSan 261223-045653-7f70b2 (unit cases, R5); fails without: 261223-045630-9a3c94 (no-leader-copy, closed), 261223-045633-3a6e94 (membership-not-reloaded, seed-rejoin), 261223-045639-587945 (no-not-newer, not-newer), 261223-045643-fea925 (reload-stops, reload-throws); round 3's 9333d5 (no-renewal, links), c1a5ec (retry-10min, links), 12cc8d (no-skew-check, skew) where the tool counts them |
| A2 | 261223-045651-246ac3 (crash); overlap in A3's exchange |
| A3 | 261223-045627-a08b6c (unit retired, copy; process exchange); fails without: 261223-045636-b19488 (copy-no-admission, copy); round 3's 05f838 (cold-off, cold) where the tool counts it |
| A5 | [artifact] docs/mechanisms/cert-renewal.md at 5714f0fd1: the leader's in-process row, the reload-throws row, the shared in-process signing, the new cases |

Review findings, one job each: R1 261223-045630-9a3c94, R2 261223-045633-3a6e94, R3 261223-045636-b19488, R4 261223-045639-587945, R5 261223-045653-7f70b2, R6 261223-045643-fea925; the fixed code's own cases in 261223-045625-76f00b and 261223-045627-a08b6c. The suite: CI on the pushed branch (build-test, ASan, TSan).

Round 3's jobs at c3998733e (233ddd passed; 2d6fb5, 8132b8 queued) ran the code before this
round; superseded by the rows above. 12cc8d (D1 skew mutant, FAIL as it must) reverts code this
round did not change.

## Result

<none yet>

## Messages and review findings

- R1-R6 (correctness review at b541acd6a): fixed in this round, see Doing; R6 as the lead ruled
  (2026-12-23). R2's process case became a unit case: a process cannot force nobody()'s seed turn
  (a member turn through the reloaded transport races it), and the dialer never sees the refusal
  (TLS 1.3), so the case checks Membership's context by value.
- msg-1 (lead rulings B1-B3): B1 taken (consensus-issuer-seconds, local builds against it); B2
  taken (CMake files mine; node.* wiring last, after one-delete); B3 taken (A4 to cert-ca-replace;
  the design keeps its CA steps marked as that quest's).
- msg-2 (D3 stays; membership_root.* joins with node.* and membership_node.* when one-delete
  lands): taken. The cold path's hook stays in `Renewal` (`cold_ready`, `cold`,
  cert_renewal.h:89-94); membership_root provides `cold_issue` at the wiring step (plan 4).
  `.scratch/cert-renewal/consensus-b1` kept.
- msg-3 (re-check items): D1 mutant, N5, N7, N8 done this round (below); D2 and D3 tests and
  mutants are the wiring step's (plan 3-5).
- msg-7 (unblocked: records-view and consensus-founding-adopt landed, node.*, membership_node.*,
  membership_root.* in the set): taken; master merged, the wiring step is round 3 at b541acd6a.
- msg-5 (tests/cluster/CMakeLists.txt lent to one-zstd): one-zstd landed; master merged at
  ae40a6bd0, both sides kept. Asking for it back under Blocked on.
- msg-6 (wiring after the repin): the repin landed with consensus-founding-adopt; the wiring step is
  round 3 at b541acd6a.
- msg-4 (A3 rerun id): Evidence cites 261217-015338-75c2dd; 261217-012115-f2b3c8 dropped.
- D1, D2, D3, N1-N4, N6: closed in the design re-check (APPROVE at Xapiand:9ac33a493).
- D1 mutant: `mutant/cert-renewal/no-skew-check` drops the check before the save in
  `Renewal::issued`; `skew` must fail on its FAIL line.
- N5: `join_exchange` (identity.*) is the one exchange step: `ct::join` at one address, refusing an
  answer naming another node than the one asked; `join_cluster` and the renewal round both call
  it; with `save_joined` it is the design's "one pair of functions", now true as written.
- N7: the design's cold paragraph states the copy's lag (a voter removed while down signs itself;
  M5's pins refuse it; its next round through a leader is refused `retired`); the removed-node
  paragraph points at it.
- N8: `issued` case: a member whose issuer runs an hour ahead (an in-test HostTransport with node
  1's files and a join hook re-dating the Issuer's certificate) reaches consensus's own `issued`
  refusal on the real clock; the round logs cert_renewal.cc's skew annotation and saves nothing.

## Rulings I made

- A root leader signs its own renewal in process, always (not only once its own leaf expired): the
  exchange through itself adds a dial and nothing else, and one path at the leader is simpler.
- `issue_from_copy` admits at a leading voter whose applied index reached its committed; a leader
  behind its own commit backs off 1 s and asks again.
- R5 by an atomic flag rather than dropping the destructor's write: a Renewal destroyed without
  stop() still silences its callbacks.

- Renewal starts once the node serves its cluster port: a closed founder (a cluster of one before
  its first token) has no links using its certificate and renews from `listen()`, at once if past R.
- The cold path is gated by `cold_ready` = no root leader in the node's copy; `cold_issue` itself
  checks voter, no leader known to consensus, applied >= committed. Signing in process blocks the home
  loop for one ECDSA signature (the leader's Issuer through identity.cc's `run`), only on this path.

- Renewal is the join exchange with the saved key and an empty secret: admission by pin (M4's
  retry rule, `prepare_admit`) already names the node, commits nothing and spends no use. One
  signing path for joins and renewals, no new wire method.
- R is read from the certificate (notBefore, notAfter), never from a setting, so a restart or a
  changed lifetime needs nothing on disk; jitter j uniform in [0, L/12).
- The test lifetime is the environment variable `XAPIAND_CLUSTER_CERT_LIFETIME` (seconds) in the
  signing process, not a CLI option, so it stays out of the user surface.
- The cold-cluster fallback (a root voter past R with no leader signs its own renewal from its
  copy's CA key) is in the design because S2's outage includes it; it is built with the rest.
- N8 by an in-test member whose issuer runs ahead, not a consensus clock hook: it reaches the
  same refusal through consensus's real check, with no consensus change.
