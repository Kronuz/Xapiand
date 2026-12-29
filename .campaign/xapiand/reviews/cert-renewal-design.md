# cert-renewal review: design

Commit: 4fbf7bada
Verdict: CHANGES
Date: 2026-12-17

APPROVE: lands as is, at this commit's code, with no blocking finding. CHANGES: lands once each
blocking finding's fix and its test pass the suite at the fixed commit; with only nits, an APPROVE.
REJECT: the approach is wrong; the quest is re-planned. APPROVE pending J1 J2: an APPROVE once the
named jobs pass (a fails-without job by failing); the tool settles it, CHANGES naming a job that does
not pass, and reads it pending until then. A job still running is never a gap, nor a CHANGES. A
re-check after an APPROVE covers the diff since that APPROVE's commit; a new class outside the diff is
a new quest or a hunt row, not a CHANGES.

## Evidence I relied on

None: a design review before the build, and `campaign status cert-renewal` lists no job for A1-A3,
A5. Read: docs/design/cluster-membership.md "M8's lifecycle" at 4fbf7bada, the journal at 4fbf7bada,
the quest file (B1-B3 ruled), docs/mechanisms/cluster-membership.md (M4 admission, the join pool),
and the code the design builds on: Xapiand `src/cluster/{identity,joins,membership_root,
membership_node,node}.cc` at 4fbf7bada, consensus `include/consensus/transport/{admission_join,
node_pins,links,host_transport,admission}.h` at the pinned f6bc278.

## What I checked myself

All by reading at the commits above; no probe jobs (no code to run before the build).

Q1, links through renewal.
- Trigger: R = notBefore + 2/3 L - j, j in [0, L/12); R read from the certificate, so a restart or a
  changed lifetime needs no state. Sound.
- Signing through the root: one path. The renewer dials any member's join port; the member relays
  by `join` (joins.cc:143) to the leader, whose `Issuer` over the record's CA (joins.cc:112) calls
  the admission; `prepare_admit` answers a recorded pin before any token check and commits nothing
  (membership_root.cc:176-189). An expired certificate is never presented: `ct::join` dials with
  `verify_none` and no client certificate (admission_join.h:826-828). Sound.
- Retry window: `Issuer::issue` keys its cache by key pin (admission_join.h:706-713); the next
  renewal is at least 7/12 L after the last issue, so min(10 min, L/12) never returns the replaced
  certificate. Sound, given B1.
- Overlap: peers compare key pins and verify chain and time per handshake (`NodePins::authenticate`
  and `verifies`, node_pins.h:118-160); `Links::reload` aborts only links whose peer chain no longer
  verifies (links.h:140-147). Holds, within the clock bound of D1.
- Clock skew: not addressed (D1).
- Every holder of the node's context: the reload names `HostTransport::reload` only, which misses
  Membership's own copy (D2).

Q2, failure rows.
- Kill at each step: `Joined::save` stages and syncs all three files, renames `node.key`, `ca.pem`,
  syncs the directory, renames `node.pem` last and syncs again (admission_join.h:431-447,
  801-804); each kill row ends with the old or new certificate of the same key and CA. Holds. An
  own expired certificate does not stop the node starting: `load_identity`, `trust_of` and
  `ClusterCa(SSL_CTX*)` check no time on the local certificate (identity.cc:337-355,
  node_pins.h:185-203, admission.h:63).
- Root unavailable at the trigger: backoff capped at min(5 min, L/24) against at least L/3 of life
  left, warned past 5/6 L. Holds.
- Racing `node remove`: `prepare_remove` sets `retired` (membership_root.cc:330-331, 415-428) and
  `prepare_admit` refuses it `retired` (membership_root.cc:182-191). Admitted just before the removal
  commits, the node saves a certificate for a removed pin, refused by M5's pins; the row is not
  written (N2). The cold path signs around admission (D3).
- Racing a root leader change: the hook checks `leads()` and maps a failed commit to `unavailable`
  (joins.cc:116-126), so the round moves to the next target; a leader that signed and then lost its
  answer leaves the renewer to the new leader, whose fresh `Issuer` signs a second, equally valid
  certificate. Ends valid; not written as a row (N2).

Q3, formats. None for renewal. An empty secret encodes and decodes (length byte 0,
admission_join.h:204-222); `prepare_admit` never reaches `check_token` for a pinned key; `Joined::save`
writes the join's three files; the root record is unchanged. B1 changes consensus's `Issuer` API and
the notBefore backdate inside certificates, neither a format. The design's statement is right.

Q4, a second mechanism. The renewal itself reuses the join's issuance; the cold-cluster self-signing
is a second issuance path with its own admission rule (D3). The per-target exchange duplicates
`join_cluster`'s (N5).

## Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| D1 | yes | gap | this branch | Clock skew between nodes is unstated, and past the backdate renewal fails silently. The renewer checks the issued certificate with its own clock (`chains_to` → `X509_verify_cert`, admission_join.h:859, 331-336), and the issuer backdates notBefore by 300 s (admission_join.h:733). A renewer lagging the root leader by more than the backdate gets `issued` on every round, backs off forever and expires at notAfter: a node that linked fine all year drops out at renewal. Peers lagging by more than the backdate refuse the renewed node's new links (`NodePins::verifies`) until their clocks pass notBefore. The "accepted from the issue" claim holds only for skew below the backdate. | admission_join.h:331-336, 733, 859; node_pins.h:118-130; design "Overlap" and the `issued` row | State the tolerance (the backdate) and choose it with B1: at a year a larger backdate (say min(1 h, valid/12)) costs nothing. Add the row: an issued certificate not yet valid on the renewer's clock is logged as clock skew with the offset, each attempt. Test: `cert_renewal` constructed directly with an injected wall clock lagging the issuer by more than the tolerance logs the skew and saves nothing; within the tolerance it saves. | renewal tolerates bounded clock skew | |
| D2 | yes | defect | this branch | The reload misses Membership's copy of the node's TLS context. node.cc:144 passes `options_.tls` to Membership, which keeps it (`tls_`, membership_node.h:229) and dials seeds with it in `nobody()`, when a node has no leader and no contact (membership_node.cc:543-553). `HostTransport::reload` replaces only the transport's context, its JoinService's and the pins' trust (host_transport.h:528-537). After a renewal, seed dials still present the old certificate, refused once it expires (L/3 to 5L/12 after the renewal, before the next one), so a node that loses its leader and contacts can no longer reach the cluster through its seeds. | membership_node.cc:58-87, 553; membership_node.h:229; node.cc:89-144; host_transport.h:528-537 | The reload step replaces every holder of the node's context: Membership takes the new context (a `reload`, or it dials through the transport's current one). The design table's `saving → reload` row names both. Test: in A1's process test, past the first certificate's notAfter, a node whose contacts are gone (its peers restarted) reaches the cluster through a seed with no `tls` refusal; fails without the Membership reload. | every holder of the node context is reloaded | |
| D3 | yes | gap | this branch | The cold-cluster self-signing is a second issuance path with its own admission rule. A root voter signs "for the pin that copy records for it" with no `retired` check, so the section's own claim "Renewal adds no path around either: the issuer signs only what admission names" is false for it: a voter removed while it was down signs itself a certificate from its stale copy. Harmless under the trusted-cluster model (M5's pins refuse it), but it contradicts A3's statement and the one-mechanism rule. | design "A cold cluster" vs "A removed node"; membership_root.cc:160-191 (`prepare_admit`, a pure function of `sp::view`); identity.cc:373-377 (the founder already signs in process through `ct::Issuer`) | One path: the cold path runs the same `prepare_admit` predicate over the voter's applied copy (refusing `retired` and an unknown pin) and signs through the same `ct::Issuer`, in process, as `found_cluster` does. State it in the section. Test: `cert_renewal`'s cold path over a copy that marks the node retired refuses, logged `retired`; over an active one it signs. | one issuance path and one admission predicate | |
| N1 | no | nit | this branch | Overlap arithmetic: from R to notAfter is L/3 + j, in [L/3, 5L/12), not "at least L/3 - L/12 = L/4". The cold paragraph's "(past R, at most L/3 after the last renewal)" does not parse. | design "Overlap", "A cold cluster" | Correct both. | | |
| N2 | no | gap | this branch | Two race rows end well but are unwritten: admitted just before `node remove` commits (a new certificate for a removed pin, refused by M5's pins; `retired` at the next R), and a leader change mid-issue (the new leader's fresh retry cache signs a second valid certificate). | joins.cc:116-126; membership_root.cc:182-191 | Add both to the table and to docs/mechanisms/cert-renewal.md (A5). | | |
| N3 | no | nit | this branch | The renewal must start independently of M7's admission: an expired node has no links, so admission never completes. The journal's "start after membership" can be read as after admission. A2's stopped-past-expiry case catches it. | journal Next 2 | Say "from the node's start, before admission". | | |
| N4 | no | nit | this branch | `XAPIAND_CLUSTER_CERT_LIFETIME` is honored in release builds, so it is a user-reachable knob. Owner's call: keep it, or read it only in test builds. | design "The lifetime setting" | Options, not blocking. | | |
| N5 | no | nit | this branch | The per-target exchange (`ct::join`, the check that the answer names this node, `Joined::save`) is `join_cluster`'s; share that function and keep only the retry loop separate. | identity.cc:414+ | Reuse. | | |
| N6 | no | nit | this branch | The table has no row for `malformed`, `version` or a busy close (next target, as for a member that does not answer), nor for a reload that throws (`HostTransport::reload` throws when the key differs). | host_transport.h:528-531 | Add the rows. | | |

## Not run

- No probes: there is no renewal code at 4fbf7bada. The branch head 76a10129a adds
  `src/cluster/cert_renewal.*`, identity.cc helpers and docs/mechanisms/cert-renewal.md; I did not
  review it.
- CA replacement (steps 1-5, B3) is quest cert-ca-replace's, not checked.
- Not checked: how a root voter reads the CA key and its own record from its applied copy while no
  leader exists (D3's fix relies on it); the join pool's limits under a cold cluster's simultaneous
  renewals (bounded by backoff, not measured).
- Session: a subagent of the lead, not a session titled `xapiand · reviewer cert-renewal design`.

## Re-check

Commit: d4c5298f7
Verdict: APPROVE pending 261217-012118-2bb076
Date: 2026-12-17

Scope: the fixes only. Read the design diff at d4c5298f7 ("M8's lifecycle"), the journal's answers
by id, and the code at 1f4846ed5 (`src/cluster/cert_renewal.*`, `identity.*` helpers,
`tests/cluster/test_cert_renewal.cc`, docs/mechanisms/cert-renewal.md). D2 and D3 are judged as
plans: their code is the wiring step after one-delete (`node.*`, `membership_node.*`,
`membership_root.*`, msg-2). No probe jobs: every claim below settled by reading. The approval is
of the design; landing still needs the wiring step's code, D2's and D3's tests and mutants (named
in the design's Criteria), A1-A3 and A5, which are the correctness review's to check.

Evidence: 261217-012118-2bb076 (`renew`, `skew`: D1's test) is queued at cca4f7a2e (same code as
1f4846ed5); the verdict is pending it. 261217-012115-f2b3c8 (A3) is running and is not a design
condition.

| ID | Status | Blocking | Kind | Where | Test, and whether it fails without the fix | Class | Regression |
|---|---|---|---|---|---|---|---|
| D1 | closed | no | gap | Design "Clock skew" and the two `due` rows; cert_renewal.cc:228-236 (issued certificate checked on the injected clock before saving, offset logged), :78-79 (consensus's `issued` logged as skew past min(1 h, L/12)), :128-130 (own certificate not yet valid at start) | test_cert_renewal.cc:189-202: 3 s lag (past the 1 s backdate at L = 12 s) logs skew, saves nothing, `renewed == 0`; 0.5 s lag renews. Fails without: consensus's own check in `ct::join` runs on the real clock, so under the injected lag only cert_renewal.cc:231 stands between the answer and `save_joined`; removed, the 3 s case saves and `CHECK_EQ(renewed, 0)` fails. Pending 261217-012118-2bb076 passing; no mutant job yet (the correctness review should ask for one). | renewal tolerates bounded clock skew | none: the check sits before the save only |
| D2 | closed (design); code and test owed at the wiring step | no | defect | Design "Every holder of the context" and the `saving` row. Holder list verified complete at 1f4846ed5: node.cc:112 (transport) and :144 (Membership's `tls_`, membership_node.h:229, dialed at membership_node.cc:553); NodePins holds a shared X509_STORE, not the context (node_pins.h:176-191), and `HostTransport::reload` rebuilds it; server.cc:180 copies `identity.tls` only in `make_node`, rebuilt only by `open_port` for a closed founder (server.cc:597-617), which never renews; src/tls.cc:38 is the operator's HTTP `--tls-cert`, not the node's | Planned: A1's process case reaches the cluster through a seed past the first notAfter, with the mutant "Membership not reloaded" which must fail. It fails without the fix only if the case actually reaches `nobody()`; the mutant is what proves that, so it is required, not optional. Not yet written. | every holder of the node context is reloaded | none at this code: `Renewal` takes one `reload` callback (cert_renewal.h:73-75) for the node to fan out |
| D3 | closed (design); code and test owed at the wiring step | no | gap | Design "A cold cluster": `prepare_admit` over the voter's applied copy without committing, signed by a `ct::Issuer` in process as `found_cluster` signs node 1; the copy holds the CA and its key (tokens.h:64, read by joins.cc:100-113). The hook exists: cert_renewal.h:89-94, cert_renewal.cc:205-221 (taken only after every target failed, never after `token`) | Planned: cold path refuses a node its copy marks retired, signs an active one; mutant "cold path without the admission predicate". Not yet written (the journal's earlier plan put it in test_cert_renewal.cc; the head has only renew, skew, retired). | one issuance path and one admission predicate | none at this code |
| N1 | closed | no | nit | Design "Overlap": L/3 + j after R, in [L/3, 5L/12), less backoff; cold paragraph rewritten | | | |
| N2 | closed | no | gap | Design "Two races end well"; docs/mechanisms/cert-renewal.md:76-80 at 1f4846ed5 | | | |
| N3 | closed | no | nit | Design "When": renewal starts with the node, before M7's admission | | | |
| N4 | closed | no | nit | identity.cc:394-396 reads the variable only under `XAPIAND_CLUSTER_TEST_SWITCHES`, defined for `xapiand_cluster_server` under BUILD_TESTS (src/cluster/CMakeLists.txt:41-42; BUILD_TESTS defaults OFF, CMakeLists.txt:51). A BUILD_TESTS=ON `xapiand` honors it, as the process tests need | | | |
| N5 | partially closed | no | nit | The save is shared (`save_joined`, identity.cc:434, used at :497 and cert_renewal.cc:243); the exchange step is not: `ct::join` is called at identity.cc:495 and cert_renewal.cc:64, the node check only in the latter. The design's "one pair of functions in identity.cc" overstates it: share the step or correct the sentence | | | |
| N6 | closed | no | nit | Design table: `malformed`, `version`, a busy close (next target), a throwing reload (stopped, logged; cert_renewal.cc:254-262) | | | |
| N7 | new | no | gap | D3's predicate is only as current as the voter's copy: a voter removed while it was down, its copy not yet holding `retired`, still signs itself; M5's pins refuse it (trusted-cluster model). "Neither path below goes around it" holds up to the copy's lag: state that limit in the cold paragraph | design "A cold cluster" | | |
| N8 | new | no | gap | The real-world skew path (consensus refusing `issued` on the renewer's own clock) is untested: the injected clock reaches only Renewal's second check, so the `issued` annotation (cert_renewal.cc:78-79) runs in no test. Optional: a consensus-side clock hook, or accept it as a log line | test_cert_renewal.cc | | |

Session: a subagent of the lead, not a session titled `xapiand · reviewer cert-renewal design`.

## Converge ruling review (Commit: 3dad24a5c)

Commit: 3dad24a5c
Verdict: APPROVE
Date: 2026-12-23

Scope: the lead's converge ruling (Xapiand:974f2476f): the class is renewal admission at every
signer; the exchange at a leader, the copy at a leader and the copy at a leaderless voter go through
`prepare_admit` plus `Renewal::issued()`; no further code rounds; N1 (copy reads applied, exchange
reads pending) is a follow-up. Code at 3dad24a5c is 5714f0fd1 plus Xapiand:494510f42's allowlist
rows (`git diff --stat 5714f0fd1 3dad24a5c`: the journal and harness/async_allowlist.tsv only).
Read the whole renewal mechanism (cert_renewal.{cc,h}), its wiring (node.cc, membership_root.cc,
joins.cc, identity.cc, server.cc), consensus's `Issuer` and `join`
(.deps/consensus-src/include/consensus/transport/admission_join.h), and both docs.

### Evidence I relied on

The correctness re-check's jobs at f7973f200 (same code as 5714f0fd1): A1 261223-045625-76f00b and
A3 261223-045627-a08b6c passed; mutants 9a3c94 (no `leads`), 3a6e94 (Membership not reloaded),
b19488 (renew_from_copy without its retired and node checks), 587945 (no not-newer guard), fea925
(reload stops) each failed their case. They prove each path's behavior; this review asks only
whether the boundary is right. Still queued at this head and not a condition of this verdict
(landing waits on them): A2 crash 246ac3 / 910774, TSan 7f70b2, A1 920846 / 4f592b, A3 8190be, CI.

### What I checked myself

No probes: every question settled by reading. Nothing under `.scratch/xapiand/review-cert-renewal-design/`.

1. Every path that signs or installs a node certificate (grep of `ct::Issuer`, `found_node`,
   `sign_renewal`, `save_joined`, `Joined::save`, `reload` over src/):
   - Founding: `found_cluster` signs node 1 with `ct::found_node` (identity.cc:318) and saves it
     (:322). The root of trust, before any root records exist; `prepare_admit` reserves node 1 for
     it (membership_root.cc:229). Not an admission path by construction.
   - Join: `join_cluster` → `join_exchange` (identity.cc:466) → a member's `Joins::answer`, relayed
     to the root leader (joins.cc:74-85) → the leader's `Issuer` (joins.cc:113) whose assign hook
     re-checks `leads()` and calls `RootRecords::admit` → `submit(prepare_admit)` over
     `sp::view(ix, pending)` (membership_root.cc:959, :703); saved by `save_joined` (identity.cc:468).
     The joiner checks the answer in consensus's `join` (admission_join.h:946-952, 962-964).
   - Renewal exchange (relaying member or leader): `Renewal::round` → `exchange` → `join_exchange`
     (cert_renewal.cc:64), the same Joins/Issuer/`prepare_admit` path as a join, with an empty
     secret; the answer goes through `issued()` (cert_renewal.cc:211).
   - Copy at the leader: `leads` (node.cc:319) → `from_copy` (cert_renewal.cc:196-197) → `local` =
     `renew_from_copy` (node.cc:71-92) → `RootRecords::issue_from_copy` → `prepare_admit` over the
     applied copy (membership_root.cc:966-987, :978) → `sign_renewal`'s `Issuer` (identity.cc:388-414)
     → `issued()` (cert_renewal.cc:232).
   - Copy at a leaderless voter: every target failed and `cold_ready` (node.cc:320) →
     `from_copy` (cert_renewal.cc:212-215), then identical to the leader's copy path.
   - Cold start (a node past R or past notAfter at start): `Renewal::start` → `arm` → `wait` →
     `round` at once (cert_renewal.cc:126-159); no path of its own, it reaches one of the three above.
     Open nodes start at node.cc:414, a closed founder at `listen()` (node.cc:117).
   - Seed rejoin: installs, never signs. Every installer of a renewed context is the one `reload`
     (node.cc:309-313: transport, Membership's seed dials, `options_.tls`). The server's
     `identity.tls` is read only by `make_node` (server.cc:161), called once (server.cc:728); a
     founder opens in place (`open_port` → `listen`, server.cc:607), so no stale copy is reinstalled.

   So there are three signers (`found_node`, the Joins `Issuer`, `sign_renewal`'s `Issuer`). Every
   signer except the founding one gets its node from `prepare_admit`, and every renewal answer goes
   through `issued()`. The design holds because each caller fails closed: the exchange signs only
   for `a.node` (joins.cc:124-128), and the copy signs only when `admission.node == node`
   (node.cc:81-85). A refusal added to `prepare_admit` later, or a new record state, leaves node 0
   and is refused on both paths without a code change. Only `retired` is special-cased, the same
   way at both ends (cert_renewal.cc:67-68 and node.cc:78-80, both → stopped). That is the
   boundary the ruling claims, and I found no signer outside it that a further instance fix would
   have to patch.

2. N1 does not break "one admission". It is one predicate (`prepare_admit`) read at two
   snapshots, not two predicates. The removal guarantee does not rest on the admission's
   snapshot. It rests on M5's pins: the renewed certificate carries the same key, which every
   node refuses once the removal commits. The exchange path has the same race one step earlier: a
   removal proposed just after its `prepare_admit` read (design "Two races end well";
   docs/mechanisms/cert-renewal.md:95-97). `issue_from_copy` signs only at a voter that has applied
   everything it knows committed (membership_root.cc:970), so the copy is read before the removal
   commits, just as the exchange's pending read is. Under the trusted-cluster model (honest leader,
   no compromised nodes) a window of one commit latency gains nothing. A follow-up is the right
   home. At a leader, passing the writer's `pending` view would make the two reads identical. A
   leaderless voter has no pending to read, so its view is already the freshest it can have.

3. Lifecycle (armed, due, saving, backoff, stopped). I walked every transition in
   cert_renewal.cc:126-301 against docs/mechanisms/cert-renewal.md:56-71. All are described
   except C3 and C4 below. Timer cancels and `!alive` drops return without a transition and only
   follow `stop()` (the "any | stop()" row). The `state_ != due` / `!= saving` guards
   (cert_renewal.cc:190, 203, 225, 264) can be false while alive only after `stop()`.

### Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| C1 | no | gap | this branch | The ruling names N1 a follow-up quest, but nothing records it: hunt.md has no cert-renewal row, and .campaign/xapiand/quests/ has only cert-renewal.md and cert-ca-replace.md. | grep of hunt.md and quests/ | A hunt row, or a quest: at a leader, `issue_from_copy` prepares over the writer's pending view (membership_root.cc:976-978 vs :703). | one admission predicate at every signer | |
| C2 | no | nit | this branch | The design doc's M8 lifecycle disagrees with the code and the mechanism doc. (a) "reload throws → stopped, logged as an error" (docs/design/cluster-membership.md:331), but the code backs off with a warning (cert_renewal.cc:273-276; mechanism doc :68). (b) "Who signs" (:268) and the table have no row for the leader's in-process path (`leads`, cert_renewal.cc:196). (c) "a closed node never renews" (:306), but a closed founder renews at `listen()` (node.cc:117). | file:line as given | Point the design's table at docs/mechanisms/cert-renewal.md, so the table exists in one place, or correct the three rows. | | R6 and R1 fixes |
| C3 | no | nit | this branch | An undocumented exit: `arm` goes to stopped when the certificate's validity does not read (cert_renewal.cc:145-149). That happens at `start` and after every reload (cert_renewal.cc:279). Neither table has the row. | cert_renewal.cc:145-149 | Add "armed: the certificate's times do not read → stopped, logged". | | |
| C4 | no | nit | this branch | The copy path's `token` refusal (an unknown key in the copy, node.cc:82) backs off from 1 s doubling with a plain failure line (cert_renewal.cc:233-234). The doc's `token` row instead says it backs off at the cap with M7's `unknown` log (mechanism doc :25, :66, :70). At a root leader every round takes the copy path (cert_renewal.cc:196), so the documented row never applies there. | node.cc:76-86; cert_renewal.cc:212-234 | Have `Issued` carry `unknown` and call `failed(..., true)` as the exchange does, or document the difference. | | R1 fix |
| C5 | no | nit | this branch | For quest cert-ca-replace: the copy path ignores the request's token, which pins the CA in the renewer's saved `ca.pem` (node.cc:73 uses only `request.key`). It writes `record.ca` as the new `ca.pem` (identity.cc:413), so consensus's checks on the renewer's side (the leaf chains to the pinned CA, admission_join.h:946-952, 962-964) do not run. The two are equivalent while the cluster has one CA. Design step 3 has the leader renew in process under the bundle's first CA, so the gap is that quest's to decide. | node.cc:71-73; identity.cc:388-414 | None here; note it in cert-ca-replace's quest file. | | |

## Not run

No probe jobs. A2's crash, TSan and the A1/A3 reruns at 3dad24a5c are queued or running (listed
above); they are landing conditions, not this verdict's. CI at 3dad24a5c is running. Not checked:
the copy path's read of the index on the group's chore while the writer applies (correctness and
TSan's), the join pool under a cold cluster's simultaneous renewals, and CA replacement (quest
cert-ca-replace). Session: a subagent of the lead, not a session titled
`xapiand · reviewer cert-renewal design`.
