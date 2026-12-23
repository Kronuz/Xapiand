# cert-renewal: journal

State: waiting on jobs 261223-040144-233ddd 261223-040147-2d6fb5 261223-040149-8132b8 261223-040152-9333d5 261223-040155-c1a5ec 261223-040158-05f838 261223-040240-12cc8d
Quest: .campaign/xapiand/quests/cert-renewal.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

Round 3, the wiring step, at Xapiand:b541acd6a (master merged at ae40a6bd0: identity.cc toward
master's `ct::found_node`, the founder's until = now + certificate_lifetime(); tests/cluster/CMakeLists.txt
kept both sides). The consensus pin (bc89f1a) carries the seconds Issuer: `.scratch/cert-renewal/consensus-b1`
is no longer used (build reconfigured without FETCHCONTENT_SOURCE_DIR_CONSENSUS).

Built: Node owns the Renewal (node.*: start once the port serves, `listen()` for a closed founder;
stop in quiesce; reset after the writer joins), targets (leader, members, own port, seeds and saved
peers), reload = transport + `Membership::reload` (D2), the cold path `RootRecords::cold_issue`
(membership_root.*) + `sign_renewal` (identity.*) (D3), and a not-newer guard in `Renewal::issued`
(an issuer's cached answer backs off instead of arming a renewal already due).

Process cases (test_cert_renewal.py, L = 30 s): `links` (A1), `crash` (A2), `cold` (D3).
Mutants at b541acd6a: `mutant/cert-renewal/no-renewal` (e0dce3039, renew() starts nothing),
`retry-10min` (e03aa7179, issuer_retry ignores L), `cold-off` (330d0d267, cold_ready false).

## Next

1. Local at b541acd6a: unit renew/skew/issued/retired, process cold, crash, links all pass
   (links: 7-8 serials per node over 4 lifetimes, 4 restarts, 0 failed writes or counts). Queue A1 (links + unit), A2 (crash), A3 (exchange,
   retired), D3 (cold) at the head, and the three mutants `--fails-without`; `campaign verify --for A1`.
2. Later rounds: the D2 `seed-rejoin` case and its `membership-not-reloaded` mutant; D3's retired half
   (a voter whose copy marks it retired) as a unit case.

## Blocked on

- File set (lead): tests/cluster/CMakeLists.txt is outside the set again (msg-5: lent to one-zstd,
  which landed); this round adds `links crash cold` to its renewal foreach. Recommend re-adding it.
- File set (lead): src/cluster/server.cc, to log `Node::on_renewal` lines (renewed, failed, the warn
  past 5/6 L) through the server's `out`, 3 lines beside `on_multicast_unavailable`. Until then the
  renewal logs nothing in a server process; the tests read node.pem instead. Recommend adding it.

## Evidence

Round 3, code at b541acd6a (head c3998733e); branch pushed for CI (build-test, ASan, TSan).

| Criterion | Evidence |
|---|---|
| A1 | 261223-040144-233ddd (unit renew/skew/issued/retired, process links and cold); fails without: 261223-040152-9333d5 (no-renewal, links), 261223-040155-c1a5ec (retry-10min, links), 261223-040158-05f838 (cold-off, cold), 261223-040240-12cc8d (D1 no-skew-check-3 at b541acd6a, skew) |
| A2 | 261223-040147-2d6fb5 (crash: kills at R-3 s .. R+1.5 s, restart past notAfter renews); overlap in A3's `exchange` |
| A3 | 261223-040149-8132b8 (retired unit, exchange process) |
| A5 | [artifact] docs/mechanisms/cert-renewal.md at b541acd6a: adds the Node rows, the not-newer row and the process cases |

Round 2's jobs (261217-031403-4ec453, 261217-031407-7c3d3e, 261217-031412-b2d27b) ran older code;
superseded by the rows above.

## Result

<none yet>

## Messages and review findings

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
