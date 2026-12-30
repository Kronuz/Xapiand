# consensus-founding-adopt review: security

Commit: Xapiand:2b7a64002 (code at Xapiand:3b735eec3)
Verdict: APPROVE
Date: 2026-12-22

Threat model: trusted cluster; perimeter and honest faults. Scope: Xapiand's call sites
(src/cluster/identity.cc, groups.cc, CMakeLists.txt pins, docs/mechanisms/cluster-membership.md);
consensus's library code was reviewed in Detent's quest.

## Evidence I relied on

- None of the quest's jobs had ended when I wrote this: suite 261222-204552-fd17a5 was running
  and probe 261222-204557-c23be8 (master vs head fields) was queued. They prove A2 for `land`; this
  verdict rests on the code reads below, which answer the security questions on their own. The
  probe (`.scratch/consensus-founding-adopt/probe.{sh,cc}`) checks the right fields: subject,
  issuer, serial, signature, key type and bits, validity relative to the start, every extension
  with its criticality, and the modes of ca.key, node.key, ca.pem and node.pem. Its pass condition
  is exactly "only the leaf's notBefore differs, -5 min -> -60 min".

## What I checked myself

Script: `.scratch/xapiand/review-consensus-founding-adopt-security/fields.sh` prints both
constructions side by side and greps Xapiand's uses of the moved surfaces. It is a code read, not
a job.

1. Founding fields, master vs head.
   - CA: Xapiand master's `make_ca` (master:src/cluster/identity.cc:232-262) vs `found_ca`
     (consensus:bc89f1a include/consensus/transport/founding.h:80-115). Both use P-256 and v3, a
     16-byte positive random serial, and CN = issuer = "Xapiand cluster <hex>". Extensions match in
     order: critical CA:TRUE, then critical keyCertSign,cRLSign, then SKI hash. Both sign with
     SHA-256. Validity is the same: notAfter is 10*365 days, and notBefore is -3600 s at master and
     min(3600, valid/12) = 3600 s at head. Identical.
   - Leaf: consensus:f6bc278's `Issuer::sign` (admission_join.h:718-750) vs consensus:bc89f1a's
     `sign_leaf` (admission_join.h:761-800), which `found_node` and the Issuer both call. Both use
     CN "node 1" with the issuer set to the CA's subject. Extensions match in order: critical
     CA:FALSE, then critical digitalSignature,keyEncipherment, then EKU serverAuth,clientAuth, then
     a non-critical SAN (the one URI `spiffe://<hex>/xapiand/node/1`, no DNS or IP names since
     `found_node(..., {}, ...)`), then SKI, then AKI keyid. The key is a fresh P-256 from
     `fresh_join_key` on both sides. notAfter is now + 365 days on both. The only difference is
     notBefore: -300 s at master, min(3600, life/12) = 3600 s at head.
   - SPIFFE prefix: `ct::node_prefix(cluster, "xapiand")` gives the same string as master's
     `"spiffe://" + hex + "/xapiand/node/"`. `identity_hex` is master's `hex` byte for byte.
2. The 3600 s backdate is safe here. Joiners get the same 3600 s: Xapiand builds its Issuer with the
   default validity of one year (src/cluster/joins.cc:112), so min(3600, 1 y/12) = 3600 s. The
   founder's leaf therefore matches a joiner's. The leaf's notBefore stays inside the CA's: the CA
   is backdated 3600 s from an earlier `now`. Nothing in src/cluster reads notBefore. The only
   notBefore check in Xapiand is src/tls.cc:68, which covers the client-facing `--tls-cert` and is
   untouched. A wider backdate only widens clock-skew tolerance; under this threat model nobody
   gains from it.
3. Key material.
   - ca.key goes through `publish(dir, "ca.key", ..., secret=true)` (identity.cc:60-64, :318).
     node.key, ca.pem and node.pem go through `Joined::save` (consensus:bc89f1a admission_join.h:905),
     with node.key as the secret.
   - `publish` stages `<name>.new` through `identity_io`, a PosixIO with full flush. It refuses a
     secret file before the first byte if the IO's mode has any 077 bit (EACCES), syncs, renames
     with directory syncs, and removes the staged files on any failure (admission_join.h:432-480).
   - The order is unchanged from master: the CA and leaf are made in memory first, then ca.key is
     written, then `Joined::save`. A founding error before the write leaves nothing on disk.
   - Exception texts name files, the CN and the prefix, never key bytes. Nothing logs PEM.
4. publish's EINVAL (consensus:7c51134). Every Xapiand name passed to publish is a literal and
   valid: admission, peers, removed, retired and ca.key (identity.cc:127, :155, :179, :183, :318),
   incarnation (membership_root.cc:1039), and Joined::save's three fixed names. `check_names`
   cannot fire on any of them. No Xapiand caller catches std::invalid_argument or std::system_error
   around these calls, so any failure propagates. `found_cluster` propagates to
   `resolve_identity`, which ends the startup; it fails closed.
5. groups.cc FetchFile (Xapiand:f9fbe1a10).
   - The reader still looks up the serve under `serves_mutex_` and calls it with the peer's
     unchecked name, as on master.
   - `ct::in_memory` moves the bytes into the closure, so `read` owns them. There is no lifetime
     hazard after the lock is released or the group closes.
   - `size` equals `read().size()` by construction.
   - A fetched file is trusted for exactly what it was trusted for before.
6. Pin cascade.
   - consensus:7ff94c1, consensus:14d4682 and consensus:210b9d4: hello magic is judged on arrival.
     A disjoint-range refusal sends one reply. That reply goes only to a TLS-authenticated peer
     (`adopt` runs "once `peer` is authenticated", links.h:329), under the handshake deadline, and
     a failed reply is swallowed while the refusal is still raised. This tightens validation; it
     adds no surface.
   - consensus:4ed32ba (Peers voters pinned by key_pin instead of certificate digest) and the
     removal of `certificate_fingerprint`: Xapiand calls neither `validate_peer_identity`,
     `authenticated_voter` nor `certificate_fingerprint` (grep src: no hits), so this changes
     nothing for Xapiand.
   - consensus:775a356 (FetchFile, size counted before read), consensus:fee72cb and
     consensus:a3607bd (unknown fetch and stored versions refused by name): these tighten input
     validation.
   - journal 811d0ce -> 9e507b4: version judging (journal:42c656b, journal:496f8be) and durability
     of the owned append.
   - completion 9289796 -> c4d6fab: one CompletionPolicy for both native queues. PosixIO, which the
     identity files' modes depend on, is not touched.
   - faultlab 1704d84 -> b07c702: pin moves only, and it is tests only.
   - Nothing in these moves weakens what Xapiand relies on.

## Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| S1 | no | nit | this branch | The SPIFFE application segment is spelled twice: `application = "xapiand"` (used by node_prefix) and `uri_node = "/xapiand/node/"` (used by certificate_names' parse). A future rename of one would make the founder's own certificate fail to load, which fails closed. | src/cluster/identity.cc:67-68 | Derive uri_node from application, or parse with ct::node_prefix's shape | one place per mechanism | "" |
| S2 | no | nit | main | groups.cc's serve still materializes the whole file under serves_mutex_ before consensus's size-before-read budget (consensus:775a356) sees it, so FetchFile's bound buys Xapiand nothing yet. `in_memory`'s `read` returns a copy, so memory is briefly doubled. Peers are trusted; the memory profile is master's plus one copy. | src/cluster/groups.cc:293-296; consensus:bc89f1a fetch.h in_memory | A streaming FetchFile from strata's serve, in a later quest | fetch memory bound | "" |
| S3 | no | nit | main | A founding that fails or crashes after node.key and ca.pem are renamed but before node.pem is renamed leaves ca.key, node.key and ca.pem with no certificate. The next start refuses with "holds a join key and no certificate", which fails closed, and the operator clears the directory by hand. The order is unchanged from master. This is a durability-lens hunt candidate, not this quest's. | src/cluster/identity.cc:318-320, :437-439 | Hunt row: found_cluster could publish ca.key and the joined files as one publish list, or treat ca.key + node.key without node.pem as a founding to redo | founding crash-whole | "" |

## Not run

- I built and ran nothing. Suite 261222-204552-fd17a5 was running and probe 261222-204557-c23be8
  was queued at review time; A2 needs both to pass before `land`. If the probe prints any field
  difference besides `node notBefore`, this approval does not cover it.
- I did not review consensus's library code beyond the call contracts Xapiand uses (Detent's quest
  covers it). I did not review journal or completion internals beyond their commit subjects and
  the files PosixIO lives in.
- I did not run a malformed or oversized fetch name against groups.cc's reader. The name handling
  there is unchanged from master.
- CI (A3) was not examined.
- This ran as a subagent, so there was no session title of its own.
