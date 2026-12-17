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
