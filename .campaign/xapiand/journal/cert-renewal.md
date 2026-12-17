# cert-renewal: journal

State: waiting on jobs 261217-031403-4ec453 261217-031407-7c3d3e 261217-031412-b2d27b
Quest: .campaign/xapiand/quests/cert-renewal.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

Round 2 (the design re-check's items that need no node.*/membership_*): D1's mutant, N8's
`issued` test, N5 (`join_exchange` shared by `join_cluster` and the renewal round), N7 (design's
cold paragraph), A5's row, and the wiring step's plan below.

Local builds use `.scratch/cert-renewal/consensus-b1` (the pinned consensus plus
consensus-issuer-seconds' Issuer diff) through -DFETCHCONTENT_SOURCE_DIR_CONSENSUS: keep it until
the repin.

## Next

1. Read jobs 261217-031403-4ec453 (A3 at the round-2 head), 261217-031407-7c3d3e (renew, skew,
   issued) and 261217-031412-b2d27b (D1 mutant, must fail); then State "blocked on lead: wiring
   step waits for one-delete (node.*, membership_node.*, membership_root.*) and the consensus
   repin". Locally all four unit cases passed at f618e9803 and the mutant failed its 3 checks.
2. Blocked: the wiring step (plan below) waits for one-delete (node.*, membership_node.*,
   membership_root.* join the set, msg-2) and the consensus repin (CI then builds; push then).

## Wiring step plan (one round, once one-delete lands)

Line numbers at Xapiand:1f4846ed5 (master's node.*, membership_*): re-read after one-delete's merge.

1. Node owns a Renewal (`src/cluster/node.h` beside `joins_`, node.h:241). In `Node::start`
   (node.cc:76), after `writer_.thread` starts (node.cc:319) and before `membership_->start()`
   (node.cc:333), on the home loop: Options {state, node, cluster, name}, `options_.tls`, targets,
   reload; `start()`. Only with a state directory and not `closed` (a closed founder never renews).
   `quiesce()` stops it on the home loop beside `membership_->stop()` (node.cc:478-481); `unbind()`
   destroys it after the writer joins (node.cc:524-525).
2. Targets, on the home loop, in the design's order: the root leader's cluster address from
   `membership_->directory()` (membership_node.h:179), the other directory members, this node's own
   `m.peer` (node.cc:122-123), then `m.seeds` with the saved peers (node.cc:124-132, kept in a
   member for the lambda).
3. D2, every holder: reload = `transport_->reload(tls)` (host_transport.h:528-537) then
   `membership_->reload(tls)`: a new `Membership::reload(std::shared_ptr<asio::ssl::context>)` in
   membership_node.h (beside `stop()`, :146-150) replacing `tls_` (membership_node.h:229), which
   `dial()` reads per dial (membership_node.cc:553), so the next seed dial presents the new
   certificate. Node keeps `options_.tls` current too (read only at start today).
4. D3, the cold path: `RootRecords::cold_issue(Join, done)` in membership_root.* (on the home
   loop; `done` there): when this replica is a voter and has heard no leader within the suspect
   window (the rule `cold()` and the local read use, membership_root.cc:1126-1150), it runs on the
   group's chore, as the local read does (membership_root.cc:622-631), `prepare_admit(sp::view,
   join, now, decided)` (membership_root.cc:160-191, committing nothing) and reads the cluster
   record's CA and key from the same view (`decode_cluster_record`, membership_root.cc:197). The
   node's hooks: `renewal_->cold_ready` = a voter replica with no leader in its snapshot;
   `renewal_->cold` = `cold_issue` with the request's key pin, then for an admitted node a
   `ct::Issuer` over that CA and key, assigning the admitted node, issues for a CSR of the saved key
   (`csr_der`, as `found_cluster` does, identity.cc:373-381; `Joins::issue` builds its Issuer the
   same way, joins.cc:99-113); the answer becomes `Renewal::Issued` (`retired` from
   `decided.refusal`).
5. Tests:
   - D3 (unit, test_cert_renewal.cc `cold`): a Node whose RootRecords copy marks node 2 retired
     answers `cold_issue` retired and the Renewal stops; an active node 2 gets a certificate signed
     in process and renews. Mutant `cold-no-predicate` (cold_issue signs the pin it finds, without
     prepare_admit): the retired half fails (`--fails-without`).
   - A1 (process, test_cert_renewal.py `links`): 3 nodes, XAPIAND_CLUSTER_CERT_LIFETIME=24, rolling
     restarts, writes and searches from every node over 4 lifetimes, none refused. Mutants
     `no-renewal` (Renewal never started: links refused) and `retry-10min` (issuer_retry ignores L:
     a renewal answered with the cached certificate, links refused past its notAfter), each
     `--fails-without`.
   - D2 (process, `seed-rejoin`): past the first certificate's notAfter, a node whose contacts are
     gone (its peers restarted) reaches the cluster through a seed, no `tls` refusal in its log.
     Mutant `membership-not-reloaded` (reload calls the transport's only) must fail, which also
     proves the case reaches `nobody()` (`--fails-without`).
   - A2 (process, `crash`): kill at each row of the design's kill table (before the exchange; after
     the leader signed; during the save, by a test switch that exits between renames; after the
     save, before the reload); each restart comes back with a valid certificate and links; a node
     stopped past its notAfter renews at start.
   - A3 stays `exchange` + `retired` (passed, 261217-015338-75c2dd); rerun at the wiring head.
6. Then: `campaign verify cert-renewal --for A1` (suite, ASan, TSan) and push.

## Blocked on

- Nothing for this round. The wiring step needs `src/cluster/node.*`, `membership_node.*` and
  `membership_root.*` in the set (msg-2: the lead adds them when one-delete lands) and the
  consensus repin (consensus-issuer-seconds).

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | partial, unit level only: 261217-031407-7c3d3e (renew, skew, issued at 137af1d84); D1 mutant `--fails-without` 261217-031412-b2d27b (mutant/cert-renewal/no-skew-check, 5aa31c5b8). The criterion's process case and its mutants are the wiring step's |
| A2 | <no evidence yet: the wiring step's `crash` case> |
| A3 | 261217-031403-4ec453 (exchange process case and the retired unit case, at 137af1d84; join_exchange changed the path since 261217-015338-75c2dd passed at 1f4846ed5) |
| A5 | [artifact] docs/mechanisms/cert-renewal.md at f618e9803: the exchange, when, clock skew, the lifecycle table, overlap, races, kill rows, evidence; the wiring step adds its node rows |
| D1 test | 261217-012118-2bb076 (renew, skew; passed at cca4f7a2e), rerun in 261217-031407-7c3d3e |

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
