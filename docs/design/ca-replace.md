# CA replacement

How the cluster's CA is replaced while the cluster runs: every live node is re-signed under the
new CA with no link refused and no call aborted, a node down through it rejoins, and a kill of the
driving node at any step completes or leaves nothing.

- Status: revision 3, 2026-12-23, answering the design re-check of revision 2
  (`.campaign/xapiand/reviews/cert-ca-replace-design.md`, CHANGES at Xapiand `8203997c6`: blocking
  D7 and D8 as the lead ruled them, notes N11 and N12); revision 2 answered round 1 (CHANGES at
  `d0d04c164`: D1 to D6, Q1 to Q7, N1 to N10). Nothing is built. Read at Xapiand `f07f19a5c`
  (the cert-renewal landing), consensus `bc89f1a` (Xapiand's pin, `CMakeLists.txt:753`) and
  reactor `886131b`.
- In this note "decision D*n*" is this design's and "finding D*n*" is the review's.
- Replaces `docs/design/cluster-membership.md` "M8's lifecycle", **CA replacement** steps 1 to 5
  (its lines 373-396) and M8's "waits for joins in flight" (line 202). Keeps M8's route name,
  "one procedure for a compromise, a loss and an operator's CA", and the revocation of every token.
- Closes the cert-renewal design review's C5 (`.campaign/xapiand/reviews/cert-renewal-design.md`):
  the copy path's certificate gets the same check as the exchange's (decision D7).
- Depends on one consensus quest that lands first ("Consensus quest" below).

## Review round 1: where each finding closed

| Finding | Closed by |
|---|---|
| D1 (a brief down across `trusting`) | decision D1: `trusting` waits for every member, down ones included; "A member behind at a deadline"; test A2 `blip` |
| D2 (`Links::retire` aborts calls) | decision D9 over the rpc lane's Drain; "Consensus quest" (rotating reload, its bound, its tests) |
| D3 (a save of an A leaf at `resigning`) | decision D8's Renewal invariant, replacing the per-event rows; its test and mutant |
| D4 (the copy path's bundle at cold start) | decision D7's bundle source order; test A3 `cold` |
| D5 (A3's "neither" check) | decision D11's node route; A3's pairwise check and `unverified` 0 |
| D6 (W from a four-node run) | "Renewal rate at the root leader": the measurement, the `prepare_admit` scan, the progress deadline |
| Q1 to Q7 | folded into decisions D1, D2, D6, D9, D11, D12, D13 and the measurement; "Owner rulings" lists where |
| N1 to N10 | "Notes" at the end (N11 and N12, the re-check's, too) |

## Re-check of revision 2: where each finding closed

| Finding | Closed by |
|---|---|
| D7 (rotation is break-before-make on the pinned code) | decision D9 and "Consensus quest" item 1 rewritten as break-before-make, each step cited; the stall bound; C2 rewritten, C11 (a Bulk transfer across a rotation) with its mutant; A1 `rotate-stall` reports the p99; make-before-break a follow-up decided by those numbers |
| D8 (a node down through `resigning` restarts cut) | decision D8 "At start": a two-CA bundle whose leaf is not under its first CA makes a round due within [0, W₀); D1's table row 4 and D10 row 2 re-walked; A2 `down-during` and the unit start cell, mutant "membership-only start" |
| N11 (the token's CA "placed first" repeats a CA) | decision D7 row 2: the token's CA is added only when its pin is outside the saved bundle, never reordered; decision D5: `read_bundle` refuses a repeat, as every bundle decoder does |
| N12 (`trusting`'s deadline on the leader's wall clock) | decision D1 "Deadlines": both deadlines on the leader's own steady clock, from the step's commit or the leader's `full_at`; `ca_since` is display only |

## What exists, and what is missing

The transport already trusts a bundle. reactor loads every certificate of `ca.pem`
(`load_verify_file`, reactor `reactor_tls.h:81`); the cluster CA policy takes every certificate the
context trusts (consensus `admission.h:61-72`); `NodePins::reload` takes a new bundle
(`node_pins.h:101-115`); the join service offers up to 16 CAs, "a bundle mid-replacement"
(`admission_join.h:37-38`, `:526-540`); `HostTransport::reload` replaces the context on every loop
(`host_transport.h:534-543`) and `Links::reload` aborts each link whose peer's chain no longer
verifies (`links.h:147-156`). Pins hash keys (M5), so a re-signed node keeps its pin.

Missing, each named by the decision that adds it:

1. The cluster record holds one CA and its key (`tokens.h:62-69`, `tokens.cc:74-136`): D2.
2. The directory answer carries no CA (`rpc_methods.h:185-201`): D3.
3. Nothing reports which CA a node trusts or was signed by: D4.
4. `renewal_request` pins only the first certificate of `ca.pem` (`identity.cc:360-368`): D5.
5. Consensus's `join` pins one CA and accepts an issued certificate only under it; `Joined.ca` is
   that one CA (`admission_join.h:938-970`): D6.
6. `sign_renewal` signs with `record.ca` and returns it as the file (`identity.cc:388-413`); the
   copy path skips the renewer-side checks (C5): D7.
7. A link made before its peer renewed carries the peer's old leaf, so dropping the old CA aborts
   it (`links.h:152-155`); consensus has no reload that moves links without aborting calls: D9.
8. A saved identity ignores a token of its own cluster (`identity.cc:511-517`), so a node holding
   only the old CA has no way back: D10.

## Decisions

**D1. Four steps, driven by the root leader from the record and the keepalives.** A replacement
from CA A to CA B moves the cluster record through `settled(A) → trusting → resigning →
settled(B)`, each step one root command. Whichever node leads the root drives the next step from
the committed record and its keepalive table, so a new leader resumes where the old one stopped.
The record holds the step, not per-node progress: a node's progress is what it reports (D4), since
a signature the leader recorded says nothing of what the node saved and loaded.

| Step | Record: `cas` (newest first), keys | Signs with | Nodes do | The leader advances when |
|---|---|---|---|---|
| settled(A) | [A], kA | A | nothing | `ca replace` at the leader: one command makes `trusting`, revokes every token |
| trusting | [B, A], kB and kA | A | save `ca.pem` as [B, A], reload: trust both, no link closes | every **member** reports `trusts = G`, or its 10 min deadline: one command makes `resigning`, drops kA |
| resigning | [B, A], kB only | B | a node whose leaf B did not sign renews within W, then rotates its links (D9) | every **up** node reports `signed = G` and the rotation bound (35 s) passed since the last of them was first seen, or 10 min passed with no progress: one command makes `settled(B)` |
| settled(B) | [B], kB | B | save `ca.pem` as [B], reload: links with an A-signed peer abort (only nodes that never renewed) | (a next replacement) |

G is the record's CA generation, bumped by the first command. The two steps wait on different sets
(finding D1), because they protect different things:

- **`trusting` waits for every member**: every node of the applied directory that is not retired
  (active or leaving, `strata/placement/records.hh:128`), up or down. A down member has no report,
  so it counts as not trusting. Signing with B before a node trusts B is what cuts it; a node down
  for a restart (5 s) is down after 1.5 s (`membership_liveness.h:50`) and would otherwise miss the
  step. Retiring a member (`DELETE /:cluster/nodes/N`) removes it from the wait.
- **`resigning` waits for every up node**: a member down through `resigning` already holds [B, A]
  (it trusted), so it survives the down and renews by itself when it returns (D10 row 2).

"Up" and "reports" are the leader's keepalive table, counted only once the table is full
(`full_at`, `node.cc:278`), so a new leader never advances on an empty table. W is the renewal
window, set by the measurement ("Renewal rate at the root leader"). The leader counts itself from
its own Renewal.

**Deadlines** (Q3's ruling: deadlines, no `--finish`). Both run on the driving leader's own steady
clock (N12), never a wall-clock time from the record: a leader counts from the step's commit if it
committed it, else from its own `full_at` after an election. A leader whose wall clock runs ahead
cannot end a step early, and an election only lengthens a step, by at most one 10 min term per
election. `trusting` ends 10 min after that start, since its work (a directory fetch and a file
write per node) does not grow with the cluster at the leader. `resigning` ends 10 min after its
**last progress** (finding D6): the latest time the leader saw an up node's `signed` reach G,
starting at the same start. A leader slower than W predicts never settles with nodes unrenewed while
they keep renewing; a step where nothing moves for 10 min settles. `ca_since` (wall clock, the
committing leader's) is for display and logs only.

**A member behind at a deadline** (finding D1). Each deadline commit logs a warning naming the
members still behind and the reason (`down`, or `trusts`/`signed` below G), and `cluster ca` lists
them. What each one then does:

| Behind at | It holds | It ends |
|---|---|---|
| `trusting`'s deadline, down | `ca.pem` [A], leaf A | if it returns while its renewal targets still present A leaves, it applies the directory, trusts [B, A] and renews (D8); otherwise it is cut, and rejoins by the token flow after settle (D10 row 1) |
| `trusting`'s deadline, up (its trust write fails) | [A] on disk and loaded | the same: cut once its peers present B; the token flow after settle |
| `resigning`'s deadline, up | [B, A], leaf A | cut at settle; its Renewal invariant (D8) renews it under B at once, since it pins B |
| `resigning`'s deadline, down | [B, A], leaf A | no peer accepts its A leaf once settled, so it applies no directory; its start evaluation (D8 "At start", row 2) makes a round due within [0, W₀): it pins B and A, a member under B answers by key pin, and it is renewed under B, no token |

The design promises the last two rows; for the first two only the token flow is guaranteed.

Every exit:

| At | Event | Next |
|---|---|---|
| settled | `ca replace`, a valid CA (D11) | trusting, or refused (D11's refusals); nothing changes before the commit |
| settled | the leader killed before the command commits | settled, unchanged: the generated key dies with the process |
| trusting | every member trusts G, or its deadline (warns naming the members behind) | resigning |
| resigning | a node's renewal under B saved, loaded, links rotated | the node reports `signed = G`; the progress time moves |
| resigning | every up node signed under G, or 10 min with no progress (warns naming them) | settled(B) |
| any but settled | the leader killed, partitioned, or loses the lead | the same step; the next leader waits `full_at`, then checks |
| any but settled | the root without quorum | the same step: no commit, every node keeps what it trusts; renewals use the copy path (D7) |
| any but settled | `ca replace` | refused `in progress`, naming G, the step and the nodes behind |

Alternatives. M8's five steps renewed nodes as soon as the bundle arrived: a node renewing before
a peer applied the bundle presents a leaf that peer refuses, so A1 held only by timing; `trusting`
makes it hold by construction, for one root commit. A leader grant per renewal is exact but adds
leader state per node; W's jitter paces with none. `trusting` waiting on up nodes only (revision 1)
cuts every node restarting at the wrong second, which at 100k nodes is every replacement.

**D2. The cluster record, version 3.** `ClusterRecord`'s `ca, ca_key` (`tokens.h:64`) become:

```cpp
struct CaEntry { std::string certificate, key; };  // PEM; key empty once dropped
std::vector<CaEntry> cas;          // newest first: 1 when settled, 2 mid-replacement
std::uint64_t ca_generation = 0;   // the newest CA's: 1 at founding, +1 a replacement
std::int64_t ca_since = 0;         // Unix ms when the step committed: display only, no deadline
CaStep step() const;               // derived: 1 CA settled; 2 with both keys trusting; 2, second key empty, resigning
```

Bytes, after the version byte (now 3) and `name`: a u64 count of CAs, each CA's certificate and
key as length-prefixed bytes (`put_bytes`), then `ca_generation` (u64) and `ca_since` (u64), then
`next_token`, the tokens and the root members unchanged. The step is derived (N1): one field and
three refusals fewer, and no record can state a step its keys contradict. The one decoder refuses,
naming the field: a version other than 3; a count past 2; count 0 with a generation (only the empty
record has none); one CA without its key; two CAs with the first key empty; two CAs with one SPKI pin (N11). `signer(record)` is the
second CA while trusting, else the first. Version 2 is refused, not migrated (Q4's ruling): no tag
contains `src/cluster/tokens.cc` (Xapiand:2a5129366), and this lands before any tag is cut from
master (N7). `found_cluster` and `founder_record` (`identity.cc:310-320`, `:420-434`) write
generation 1, settled.

**D3. The directory answer carries the bundle.** `DirectoryAnswer` (`rpc_methods.h:185-201`) gains
`cas` (the record's certificates, newest first, never a key), `ca_generation` and `ca_step`, as
msgpack keys `c` (array of PEM strings), `g` and `s` (`rpc_methods.cc:390-450`). The step crosses
explicitly here, since the keys it is derived from never leave the root. The decoder refuses a
missing key, a count outside 1..2, an entry that is not exactly one certificate, two entries with
one SPKI pin (N11), and a step the count contradicts. `RootSnapshot` (`membership_root.h:93-105`) gets the three from `collect`
(`membership_root.cc:114`), certificates only, and Membership serves and applies them with the rest
(`membership_node.cc:180`, `:783`). Every record write is a write of the directory record
(`prepare_cluster`, `membership_root.cc:245-258`), so it bumps the version and every node fetches.

**D4. The keepalive reports trust and signer.** `Keepalive` (`rpc_methods.h:135-145`) gains
`trusts` (key `t`): the generation of the bundle this node's loaded context trusts, 0 before its
first applied directory; and `signed` (key `s`): the generation of the CA that signed its loaded
leaf (the directory's G under its first CA, G − 1 under its second, else 0). Each is reported once
every loop has applied the reload that loaded it (the consensus reload's `applied`, N8). Both are a
byte or two in msgpack, sent every 500 ms (`membership_node.cc:605`). The leader keeps the latest
pair per node in its keepalive table (`membership_liveness.*`), rebuilt from scratch at each
election.

**D5. `ca.pem` is a bundle.** The file holds 1 or 2 PEM certificates, newest first, as the applied
directory lists them; an older single-CA file reads as a bundle of one, with no marker and no
migration, since reactor already loads them all. One reader, `read_bundle(dir)`, returns the
certificates, refusing none or more than 2, the record's own bound (N2), and two with one SPKI pin
(N11), naming the file and the pin: no writer makes a repeat, so one is a damaged file, refused at
start like any other. `renewal_request` pins every one (D6). A bundle never repeats a CA at any of
its sites: `ca replace` refuses the key of a CA in the bundle (D11), and the record's (D2) and the
directory's (D3) decoders refuse two CAs with one SPKI pin, as `read_bundle` does. Writes go through `Joined::save` or consensus's `publish` (crash-whole by rename,
`admission_join.h:457`), always on the node's writer thread, so a trust write and a renewal's save
are ordered and the last one posted carries the newest bundle.

`ca.key` is erased before the first write that changes `ca.pem` (N4): the trust write removes it
and syncs the directory first (`erase_ca_key`, `identity.cc:415-418`), and a failed erase fails the
write (backoff, `ca.pem` untouched). So `ca.key` exists only beside the `ca.pem` its key signed,
and `founder_record` (`identity.cc:420-434`, read at every start, `server.cc:172`) never reads a
bundle against a dropped key. The founder's own erase at founding (`node.cc:291-298`) stays.

**D6. Consensus's `join` over a bundle** (the consensus quest's part 2). `join` takes the cluster, a
set of pins and the secret in place of one `JoinToken` (a token's caller passes `{token.ca}`):

1. The member is authenticated when its leaf chains to an offer CA whose key pin is in the set
   (`admission_join.h:944-952`, one pin today).
2. The issued certificate must chain to any CA of the offer (`:962-964`, the pinned one today). The
   offer arrived over TLS from a member that proved its leaf's key and chains to a pinned CA, so
   under the trusted-cluster model it vouches for the offer's other CAs.
3. `Joined.ca` is the issuing CA's PEM, then the offer's other CAs (`:969`, one CA today).

No frame changes (DTJN0002 stays), so no exchange version; the printed token (DTJT0002) keeps one
pin, since every token is revoked at `trusting` and minting waits for `settled` (D12), so no token
spans a replacement. The leaf's AKID picks between two CAs of one subject (`found_ca` sets the SKID,
consensus `founding.h:104-107`; the issuer sets SKID and AKID, `admission_join.h:785-786`).
Rejected: a pin list in the token codec (a codec version and 32 bytes a pin for no case); one
exchange per pin (doubles dials, and still needs item 2).

**D7. Every signing path, one admission, one signer, one save check.** All three paths sign only
what `prepare_admit` names (`membership_root.cc:181`), as after cert-renewal:

| Path | Admission | Signs with | Saved by |
|---|---|---|---|
| join or renewal exchange, at the root leader | `admit`, one root command (`membership_root.cc:959`) | `Joins`' Issuer over `signer(record)`; rebuilt when that certificate changes (`joins.cc:108`) | the joiner's or renewer's `save_joined` |
| `renew_from_copy` at the leader | `prepare_admit` over the copy, no commit (`:978`) | `sign_renewal` over `signer(copy)` | `save_joined` |
| `renew_from_copy` at a leaderless voter (`cold_ready`, `node.cc:320`) | the same over its own applied copy | `sign_renewal` over `signer(copy)` | `save_joined` |

`save_joined(dir, joined, cluster, node, bundle)` (`identity.cc:378`) gains the bundle it checks
against and writes as `ca.pem`. **Its source, in order** (finding D4), one rule for every path:

1. The applied directory's bundle, when this process applied one.
2. Else the saved `ca.pem` (`read_bundle`), byte-equal and never reordered (N11). Only at an
   exchange whose token pin (D10's token rejoin) is outside the saved bundle, and whose offer holds
   a CA with that pin, that CA goes first, then the saved bundle's first CA: two at most, no repeat.
   A token is minted only at `settled` (D12), and an offer is the cluster's current bundle, so a
   token's CA that is in the offer and not in the saved bundle was settled after the node's last
   save: it is the newest. A token pin already in the bundle (a run command older than the
   replacement, the common case) adds nothing.
3. Else the offer's CAs (`Joined.ca`): a join, with no saved identity.

The copy path runs exactly when no root leader exists, the cold start (`cold_ready`, `node.cc:320`;
`cert_renewal.cc:212`), where no directory is applied yet: it takes row 2, the saved `ca.pem`, so a
voter renewing at `trusting` keeps [B, A] and never rewrites it as [A]. `save_joined` refuses,
saving nothing, a certificate that does not chain to a CA of that bundle on this node's clock (the
cert-renewal skew check, then this), whose key is not `node.key`'s, or that names another node; it
writes `ca.pem` as the bundle and `node.pem` last. `sign_renewal` returns the certificate only,
never `record.ca` as the file. This is C5's fix: the copy path's certificate gets the check
consensus gives the exchange's, at one place. A leaderless voter whose copy is a step behind signs
with that step's signer, which every node trusts (both CAs stay trusted until settled). Founding
(`identity.cc:318`) signs node 1 under the cluster's own new CA and admits nobody; its save
(`identity.cc:322`) is the CA's own.

**D8. The Renewal owns the identity files at runtime.** `Renewal` (`cert_renewal.h`) gains
`trust(Bundle)`, called on the home loop from `on_directory` (`node.cc:248`) with the applied
directory's `cas`, G and step, and `Options::token_pin` (D10).

**The Renewal invariant** (finding D3), one rule in place of revision 1's per-event rows. After
every trust, save and load, the Renewal evaluates (a start, with no directory applied, has its own
cells below)

> the applied step is `resigning` or settled, and the loaded leaf is not under `signer` (the
> bundle's first CA) ⇒ a round is due within [0, W) of the event that made it true, at once when
> settled.

The draw, a fraction u in [0, 1), is made once per signer pin (the bundle's first CA: one per
replacement, and known at start, where G is not) and kept across later events, so pacing survives
repeated directories and a start and its first directory use one draw; when the condition is false
the Renewal is armed at R (two thirds of the leaf's life, `identity.cc:344-357`) as today. It
covers, with no row of its own:

- a round issued under A in `trusting` whose save lands after `resigning` applied (a routine
  renewal, or a start round): the save re-evaluates and finds the leaf under A, so it is due again;
- a voter one step behind serving the round under A at `resigning`: the same;
- a node cut at settle that holds B: due at once, and it renews by itself, pinning B;
- a restart at any step: the start cell below, then the invariant at the first applied directory.

**At start** (finding D8). A restarted process has applied no directory, so the step is unknown and
the invariant's premise cannot be read; a node down through `resigning` and restarted after
`settled(B)` never gets one, since every peer trusts only [B] and refuses its A leaf
(`Links::reload` and `reserve` → `current`, consensus `links.h:149-156`, `:519-528`). So the start
evaluation reads only the saved bundle, the loaded leaf and the token's pin:

| Start cell | Due |
|---|---|
| 1. the leaf not under any CA of the bundle, or the token's pin outside it | at once (D10) |
| 2. two CAs, the leaf not under the first | within [0, W₀) by the draw: start + u × W₀ |
| 3. else | armed at R |

W₀ is W's floor, 10 s: W's member count arrives only with a directory. The first applied directory
re-evaluates by the invariant, and its answer replaces a start due time that has not fired: at
`trusting` the condition is false, so a node that links and applies its directory first runs no
round; at `resigning` the round is due at apply + u × W. A start round that fires at `trusting`
re-signs the node under A: one extra signature, harmless. A whole-cluster restart mid-replacement
can fire most rounds within W₀, before directories apply: past the leader's rate the join pool
refuses and each refused round backs off (1 s doubling, `cert_renewal.cc:286-292`; failure row
"renewals past the leader's rate"), so it is slower, never wrong. A node that applies no
directory is what cell 2 is for: its round pins B and A (D5), a member under B answers by key pin
(D10), and it links within W₀ plus one exchange, no token. Revision 2's start condition, by
membership alone ("not under any CA", N3), left that node cut until R; it is test A2
`down-during`'s mutant.

The remaining rows add only the writer's ordering to the cert-renewal lifecycle
(`docs/mechanisms/cert-renewal.md`, "The lifecycle"):

| State | Event | Next, and what it does |
|---|---|---|
| armed, backoff | `trust`, a bundle other than the loaded one | the same; the writer erases `ca.key` if present, saves `ca.pem`, loads, `reload`; reports `trusts = G` once applied; then the invariant |
| due | `trust` | due; the bundle is held, and the round's save uses it |
| saving | `trust` | saving; the trust write runs after the save on the writer |
| saving | saved and loaded, the leaf's issuer changed | `reload` with `rotate` (D9); reports `signed` once applied; then the invariant |
| any write | a trust write throws | backoff (1 s doubling to the cap, `cert_renewal.cc:286-292`), retried while the held bundle differs from the file; reports the old `trusts` |
| due | that round: every target `ca` | a warning naming the CA pins this node holds and that its token, if any, pins; at a root voter hearing no leader, the copy path (a member whose leaf expired answers `ca` too), else backoff at the cap |
| stopped | `trust` | stopped; nothing written |

A trust write persists, then loads (Q8 below): `trusts` means what survives a restart. One owner
means one writer of `ca.pem` and one `reload` path for every holder of the context (the transport
and Membership's seed dials, `node.cc:306-312`).

**D9. A renewed node rotates its links, so settling closes none** (finding D2, Q1's ruling).
Without this, every link made before both ends renewed carries an A-signed peer leaf, and the settle
reload aborts them all at once (`links.h:152-155`), failing every call in flight. Revision 1 drained
through `Links::retire`; that is a TLS close (`connection.h:168-172`: queued frames, then
close_notify), not a drain: the link's end closes the rpc lane, which ends every started call
`connection_aborted` (`rpc.h:474-493`), which Xapiand maps to `aborted` (`rpc.cc:205`), not
retry-safe (`rpc.cc:115-127`).

The contract is the rpc lane's Drain, which exists:

1. Calls already started finish: feed closes the connection gracefully once the lane is drained
   (`host_transport.h:1146-1148`).
2. Own calls not yet sent end `not_processed` (`Lane::drain`, `rpc.h:462-470`), and the peer's
   calls this end had not started end `not_processed` at the peer (`rpc.h:851-868`); Xapiand sends
   those to another replica (`never_ran`, `write_route.cc:194-198`).
3. Calls placed during the drain, at either end, queue for the redial (`host_transport.h:1477-1481`;
   the peer's lane is `draining()` once Drain arrives, `rpc.h:472`, `:856`), never refused.

It is reachable only through the private `start_drain` (`host_transport.h:1540`); the public
`drain()` (`:686-696`) sets `loop.draining`, which refuses every new call (`:1471-1473`): shutdown,
unusable here. So consensus gains a rotating reload ("Consensus quest"). Xapiand calls it with
`rotate` after a save whose leaf's issuer changed (at `resigning`, or a cut node's renewal), with
`drain_by` 30 s. The end that renews last re-makes the link, but the old link drains under the old
leaf for up to `drain_by`, and a handshake in flight at the rotation drains from its own start: a
`signed = G` report does not mean the old links ended. So CaDriver settles only one rotation bound
(`drain_by` plus one handshake deadline, 30 s + 5 s) after the last up member was first seen
`signed = G`; by then every renewed member's old link ended, or was aborted at `drain_by` and
counted in `rotate_aborted`, and the settle reload aborts only links of a node that never renewed
(its backstop) or that the leader judged down (failure rows).

**Break-before-make** (finding D7, the lead's ruling). On consensus as pinned a peer has one rpc
lane and one Bulk link (`RpcPeer`; frames reach the lane only while `peer.link == &link`,
`host_transport.h:1429-1432`), and the draining link keeps its slot until it ends: `find` counts it
while its connection is open (`links.h:165-168`) and `wins` refuses a redial's hello meanwhile
(`:498-499`), at both ends. So the new link is made only after the old one ended; no per-link lanes
are added. Each Bulk link is rotated at most twice per replacement, once at each end's renewal, and
W spreads those over the cluster.

**The stall.** A call placed to a peer while its link rotates waits for, in order:

1. Every call started on the old link, in both directions, to end (`drained()` counts served calls
   too, `rpc.h:470`), bounded by `drain_by`, 30 s: then the connection aborts (`host_transport.h:1823-1824`), and
   the calls still running end `connection_aborted`, counted `rotate_aborted`.
2. The graceful close: queued frames, then close_notify both ways (`connection.h:167-173`, `:348`).
3. One redial, started by `ended` for the queued calls (`host_transport.h:1211-1217`): a TCP connect
   within `dial`, 5 s (`links.h:22`), the TLS handshake and the hellos, plus one `redial` spacing,
   200 ms (`host_transport.h:345`, `:1067-1068`), when both ends dial and one loses the tie
   (`links.h:498-504`). The new link's `open_rpc` hands it the queued calls (`:1529-1533`).

The worst case is about 35.2 s plus one handshake (`drain_by` + `dial` + `redial`), and a queued call
whose own deadline comes first ends `timed_out` unsent (`host_transport.h:1806-1818`). The common
case is the remaining time of the slowest call started on that link plus one connect and handshake
on the cluster's network; with a large streaming write in flight that is the rest of the stream.
A1 `rotate-stall` measures it.

**Make-before-break is a follow-up**, opened only if A1's numbers say the stall costs: the p99 of
writes and searches between nodes during a rotation above twice their p99 outside one, or any call
`timed_out` or refused during it (the default this note proposes; the lead rules). It is a consensus
quest: an rpc lane and group-lane state per link, frames routed by link, and a link that sent or
received Drain stops counting at both ends (in `find` and `wins`), so the redial takes the slot while
old calls finish. With one lane per peer, freeing the slot early is wrong: `established` would reset
the lane onto the new link and `open_rpc` would close the draining lane (`:1184-1189`, `:1512-1514`,
`:1643-1649`), ending every started call `connection_aborted` (`rpc.h:474-493`); C2's mutant is
exactly that.

**D10. A node down through the replacement (A2).** By what its `ca.pem` holds:

| Down from | Its files at restart | It rejoins by |
|---|---|---|
| before it applied `trusting` (cut, D1's deadline rows) | `ca.pem` [A], leaf A | the token flow: a token minted at `settled(B)` pins B |
| after it applied `trusting` | `ca.pem` [B, A], leaf A | D8's start cell 2 (finding D8): a round due within [0, W₀) of its start, whatever the step. After `settled(B)` no peer accepts its leaf, so no directory replaces that due time; the round pins B and A, a member under B answers by key pin, no token. At `trusting` or `resigning` it links first and its directory decides (D8) |
| after it renewed | `ca.pem` [B, A] or [B], leaf B | nothing: it links |

A member down briefly across `trusting` is not in row 1: `trusting` waits for it (D1).

The token flow: the operator mints a token after `settled` (`xapiand token create`; `ca replace`
prints this) and restarts the node with it, as every deployment's run command already does (M2,
M11's Secret). `resolve_identity` keeps running the saved identity (`identity.cc:511-517`); the
Renewal gets the token's pin (`Options::token_pin`), and at start, since that pin is outside the
saved bundle, runs one round pinning the bundle and the token's CA. A member under B authenticates
(the join exchange authenticates neither end in TLS, `admission_join.h:30-34`, `:932`); the root's
admission finds the key's pin and answers the same node before any token check, so no use is spent
and a used-up or expired token serves as well (`prepare_admit`, as renewal today); the certificate
under B is saved with D7's row 2 bundle; the node reloads, links, and its first directory rewrites
`ca.pem` in order. A token older than the node's CA makes every target answer `ca`: backoff at the
cap, warning. The start never blocks on it: a node with no links admits only after the round (M7
waits for links). Rejected: cross-signing B under kA, so A-trusting nodes verify B leaves (an extra
chain on every leaf and a trust path from a possibly compromised CA, where the token flow costs one
restart).

**D11. The CLI and the routes.** At the root leader's host, as the token routes (`server.cc:312`,
`at_leader`, which refuses elsewhere naming the leader), plus one node-local route:

```text
xapiand cluster ca                     # GET /:cluster/ca, at the leader
xapiand cluster ca replace [--ca FILE] # POST /:cluster/ca/:replace[?ca=PATH], at the leader
xapiand cluster ca --local             # GET /:cluster/ca/:local, answered by the node asked
```

`cluster ca` prints the generation, the step and since when, the last progress, each CA (SHA-256 of
its SPKI, subject, notAfter, "signs" or "trusted until settled"), the members behind (`trusts` or
`signed` below G, or down) and the members a deadline left behind. `ca replace` makes a P-256 CA for
ten years (consensus's `found_ca`, as `identity.cc:312`) or reads FILE, commits `trusting`, and
answers the new CA's fingerprint, "every token is revoked; mint one once settled for nodes down
now". The path goes in the query, percent-encoded (the request is one line, at most 4096 bytes,
`control.h:49`), and the leader's process reads the file: no key crosses the socket or a log. FILE
holds one certificate and its private key; refused, naming the reason: not self-signed, not
CA:TRUE with keyCertSign, no subjectKeyIdentifier, not P-256 (M1), not valid now, notAfter less
than one certificate lifetime away, or the key of a CA in the bundle. Refusals: 409 `in progress`;
503 off the leader or with no root leader; 400 for the file. A closed cluster of one refuses,
naming `token create` to open it (Q5's ruling).

`cluster ca --local` (finding D5) answers from the node's **loaded** state, never its files: the
bundle its context trusts (SPKI pins, newest first), its leaf's issuer pin, `trusts`, `signed`,
Links' `unverified` (links a reload closed, `links.h:50`, summed over loops), NodePins'
`unverified` refusals (`node_pins.h:143-148`, `:182`), and the transport's `rotated` and
`rotate_aborted`. A3 and A1 read their checks here.

**D12. Tokens** (Q2's ruling). The `trusting` command revokes every token (M8). Minting is refused
from `trusting` until `settled` (409 `in progress`), so every token pins the one CA every member
holds (D6). With every token revoked and minting refused, the only joins admitted mid-replacement
are key-pin rejoins (N5); each gets a certificate under that step's signer.

**D13. Forward only** (Q7's ruling: the reissue is not this quest). After `trusting` commits there
is no rollback: every step's state is in the replicated record and the next leader completes it; a
wrong CA is fixed by a second replacement. The only step that can end without effect is the first
command, before it commits. A reissue of the CA certificate with its key kept would need two
changes this design refuses (N6): D11 refuses "the key of a CA in the bundle", and the two CAs
would share a SKID, so AKID no longer picks the issuer. Its own quest changes both.

## Renewal rate at the root leader (finding D6, Q6's ruling)

W must come from the leader's throughput at the cluster's size, not a four-node latency. A renewal
at the leader runs `prepare_admit`, which scans every node record (`v.scan(sp::nodes_begin(),
sp::nodes_end(), ...)`, `membership_root.cc:196-208`) for the key's pin and the name's owner, so
its cost grows with members and a whole replacement costs O(N²) record decodes at the leader
(10¹⁰ at 100k).

**The measurement** (first step 2, `docs/perf/ca-replace-renewal-rate.md`). A 3-voter root whose
record holds N = 1k, 10k and 100k synthesized node records (each a fresh P-256 key, admitted by a
test switch's batched commands, so the keys are the load client's). A load client runs K = 8, 16,
32 and 64 concurrent renewal exchanges against the leader (the raw exchange of
`test_cert_renewal.py:67`, `renew`), each key once per pass, for 60 s per point, under
`quiet strict` on Linux (a local VM, `QUIET_VM`) and macOS. Reported per (N, K): the sustained
renewals a second, p50 and p99 latency, join-pool refusals, and the share of leader CPU in
`prepare_admit`'s scan (a profile at the 100k point). The record and its file are committed.

**What it sets.**

1. **W** = max(10 s, members × c), with c = 2 / r₁₀₀ₖ: r₁₀₀ₖ is the best sustained rate at
   N = 100k over K, on the slower platform, and the factor 2 keeps a replacement at half the
   leader's capacity, leaving the rest to joins and routine renewals. The four-node 200 a second of
   revision 1 is not used.
2. **The index.** If the scan's CPU share at 100k is above half, or r₁₀₀ₖ is below 111 a second
   (100k renewals at twice the load in 30 min), a pin-to-node index is needed: root keys
   `pin/<32 bytes>` and `name/<lowercase>` → node id, written by the commands that write the node
   record, making `prepare_admit` O(log N). It is a hunt row filed by the lead, or, when r₁₀₀ₖ is
   below the 111 floor, a predecessor of this quest's landing (the lead rules; this note's
   contributor writes it under "Blocked on" with both numbers).
3. **The deadline** counts from the last progress (decision D1), so a leader slower than W
   predicted lengthens `resigning` instead of settling with most nodes unrenewed.

**The result** (`docs/perf/ca-replace-renewal-rate.md`). The in-process bound came first: the
scan alone, `prepare_admit` on a root index of N synthesized records (macOS arm64, quiet strict),
costs a p50 of 363 us at 1k, 3.2 ms at 10k and 38 to 41 ms at 100k, linear at about 0.4 us per
record. It caps r₁₀₀ₖ at 24 to 26 a second before any exchange, TLS or signature cost, below the
111 floor, so the end-to-end run was not needed to decide item 2. The lead's ruling: the pin and
name index is a predecessor, quest root-pin-index. With its index a renewal's admission is
10.5 us at 100k (`docs/perf/root-admit-rate.md`), so the signature (538 us) dominates: r₁₀₀ₖ =
1,823 a second, and c = 2 / r₁₀₀ₖ = 1.1 ms (W = members × 1.1 ms, 110 s at 100k), in
`Renewal::Options::per_member`.

## Never trusting neither CA (A3)

Two invariants carry it:

1. **Trust before signing.** The leader signs with a CA only once every member trusts it:
   `trusting` keeps signing with A, and `resigning` (signing with B) commits only after every
   member, down ones included, reports `trusts = G`, or at the deadline, which names the members it
   leaves behind (D1).
2. **Keep the old until no up node needs it.** A stays in the record, so in every node's bundle,
   until every up node reports `signed = G` and their old links ended (the rotation bound, 35 s,
   after the last first report), or no node made progress for 10 min.

Each node's `ca.pem` is always a directory's bundle or, before its first directory, D7's row 2 or 3
(a bundle it held, or the offer of a member it authenticated by a CA it held), so its trust always
intersects every peer's leaf issuer unless a deadline left it behind (D1's table). The check A3
runs is that statement on loaded state, pairwise. Kill points of the driving node (the root leader;
the CLI runs there):

| Killed at | Record | Every node | Ends |
|---|---|---|---|
| K1: before the first command commits | settled(A), byte-equal | unchanged | settled(A); the CLI sees no answer, `cluster ca` shows A |
| K2: after it commits, before the answer | trusting | some applied [B, A] | the next leader drives to settled(B) |
| K3: trusting, some nodes applied | trusting | [A] or [B, A], every leaf A | as K2 |
| K4: after `resigning` commits | resigning | [B, A], leaves A | renewals through the next leader, settled(B) |
| K5: resigning, some renewed | resigning | [B, A], leaves A or B | as K4 |
| K6: after `settled(B)` commits, before applied | settled(B) | [B, A] until fetched | each node applies [B] |
| a node mid-write of `ca.key`, `ca.pem` or `node.pem` | any | old or new file, `ca.key` first, `node.pem` last | restart: the start evaluation (D8) |

The restarted old leader rejoins as any node of its files' row. A leader partitioned from the other
voters (no kill) loses the lead; the two others elect and continue from the record (A3's
`partition-K3`, `partition-K5`, N10).

## Failure rows

| What breaks | How it shows | The fix |
|---|---|---|
| a node cannot write `ca.pem` (disk) | warnings, it stays behind in `cluster ca`; `trusting`'s deadline advances without it | free the disk; its retry saves before peers present B, else the token flow after settle |
| an up node fails to renew (clock skew past the backdate) | `signed` below G in `cluster ca`, skew warnings; after 10 min with no progress it is cut | fix the clock; the invariant renews it (it holds B) |
| a node down since before `trusting` and past its deadline | links `unverified` at it and its peers; its targets answer `ca`; `cluster ca` lists it | mint a token after settle, restart it with it (D10) |
| a member down for good, not retired | `trusting` lasts its 10 min, the warning names it | retire it (`DELETE /:cluster/nodes/N`) |
| a token older than the node's CA | rounds answer `ca`, a warning naming both pins | run with a current token |
| the root loses quorum mid-replacement | `cluster ca` answers 503; the step holds | restore quorum or salvage (M9); the next leader continues |
| a call outlives the rotation's `drain_by` (30 s) | `rotate_aborted` above 0, that call `aborted` | none: the client retries (D236, A1's stated limit; process `slow-stream`, its retry through the suite's `resent`); `drain_by` is not derived from the longest deadline |
| calls queue behind a rotation's drain (break-before-make, D9; superseded by make-before-break, consensus 9093b49) | latency during the rotation, up to the slowest started call plus one dial; a call whose deadline is shorter ends `timed_out` unsent | A1 `rotate-stall` reports it; make-before-break if its numbers rule it (D9) |
| a copy-path certificate outside the node's bundle (C5) | not saved, a warning; the round backs off | none needed: the next round goes through a leader |
| at 100k nodes, renewals past the leader's rate | join-pool refusals, backoff; `resigning` lasts longer than W | the measurement's W; the index if it rules one |

## Tests

Each criterion's test checks values, not liveness. Cluster tests in `tests/cluster/test_ca_replace.py`
with a short certificate lifetime and `XAPIAND_CLUSTER_TEST_SWITCHES` for holds at a step, W, and
the deadlines. Every cluster test samples, every 100 ms through the run, `cluster ca --local` at each
up node and checks **the pair check** (finding D5): for every ordered pair (i, j) of up nodes, the
issuer pin of j's loaded leaf is in i's loaded bundle; and Links' `unverified` is 0 at every node
until `settled(B)` commits (after it, only at nodes a deadline left behind).

- **A1 `live`.** Four nodes (three root voters), a 3-shard rf 2 index, at every node a client writing
  and searching another node's shards every 100 ms through the whole replacement, run once with a
  generated CA and once with `--ca FILE`. Checks: 0 refused or 5xx writes and searches of the
  thousands sent; the pair check; every node's `node.pem` names its own id and key and chains to B
  (by SPKI pin); `ca.pem` byte-equal to B's PEM everywhere and no `ca.key` at the founder; the
  record at generation 2, settled; every token made before revoked; a mint during `trusting`
  answered 409; a node's saved A-signed `node.pem` presented on a raw dial closed after 0 bytes;
  `unverified` and `rotate_aborted` 0 at every node, `rotated` above 0. Mutants: renewing at
  `trusting` (refusals or the pair check fail); no rotation on renewal (`unverified` above 0 at
  settle); settling without waiting for `signed` (a node cut).
- **A1 `rotate-stall`** (finding D7). A1 `live`'s cluster and load, plus one streaming write of
  64 MiB (at least 16 MiB) from node 1 into a shard on node 2, started so a switch holds node 2's
  renewal save until the write has streamed its first MiB; the rotation then drains that link with
  the write in flight; run once with node 2 rotating and once with node 1. Reports, in
  `docs/perf/ca-replace-rotation-stall.md` (committed with the run's raw latencies): the p50, p99 and
  max latency of the writes and searches between nodes inside the rotation window (Drain sent to
  the redial's link established, from `rotated`'s log line) and outside it, the window's length,
  and the count of calls queued in it. Each run is sent once, never resent: a record-read 503
  (request-deadline's A9, master's) fails the case and is attributed until A9 lands. Checks: the
  streaming write answered `ok` and its documents searchable; 0 refused, 5xx or `timed_out` calls; `rotate_aborted` 0; each window shorter than the
  streaming write's remaining time plus 5 s (one `dial`). Mutant: the rotation's `drain_by` at
  consensus's default 5 s with the stream throttled by switch to last 10 s: the write ends
  `aborted` and `rotate_aborted` is 1, so the 30 s bound is load-bearing.
- **A2 `blip`** (finding D1). Node 4 stopped just before `ca replace`, restarted 5 s later with no
  token; W set to 0 by switch, so a premature `resigning` would renew every other node before it
  returns. Checks: `resigning`'s `ca_since` is after node 4's first `trusts = 2` report; node 4
  runs with no token, its `node.pem` under B; the pair check; A1's file checks. Mutant: the
  `trusting` guard counts up nodes only; node 4 ends cut (`unverified` above 0 at its peers, leaf A).
- **A2 `down-before`.** Node 4 stopped before `ca replace` and kept down past `trusting`'s deadline
  (20 s by switch). After settle, restarted with the old token: it stays out (its peers count it
  `unverified`, `cluster ca` lists it). Restarted with a one-use token minted after settle: it runs
  as node 4 with its old key, `node.pem` under B, the token's one use left, and a write routed
  through it and a search from it succeed.
- **A2 `down-during`** (finding D8). Node 4 stopped after it reports `trusts = 2`, kept down
  through `resigning`, and restarted after `settled(B)` commits, with no new token (its run
  command's token, if any, pins A, in its bundle). Checks: its start round begins within W₀ (10 s)
  of its start; its `node.pem` under B, by SPKI pin; its `ca.pem` [B] once its first directory
  applies; no token use spent; the pair check from its first link on, and `unverified` 0 at its
  peers 30 s after its start. Mutant: the membership-only start (revision 2: a round only when the
  leaf is under no CA of the bundle); node 4 stays cut, leaf A, `unverified` above 0 at its peers.
- **A2 `late-save`** (finding D3). A switch holds node 3's routine renewal round, issued under A at
  `trusting`, before its save, until `resigning` has applied at node 3. Checks: node 3's `node.pem`
  chains to B before `settled(B)` commits, and `unverified` 0 at settle. Mutant: after a save, arm
  at R; node 3 reports `signed = 1` until the progress deadline (20 s by switch), and is cut.
- **A3 `crash-K1` to `crash-K6`.** SIGKILL the root leader at each kill point (a hold makes the
  point deterministic), restart it. Checks: K1 ends with the record byte-equal to before and every
  `ca.pem` unchanged; K2 to K6 end settled at generation 2 with A1's file checks; the pair check
  throughout. A `crash-save` kills a node at offsets around its `ca.key` erase, its trust write and
  its renewal save, as cert-renewal's `crash`.
- **A3 `partition-K3`, `partition-K5`** (N10). The root leader's links to the other voters dropped
  by switch at `trusting` (some nodes applied) and at `resigning` (some renewed); healed after the
  others elect. Checks: A1's file checks and the pair check.
- **A3 `cold`** (finding D4). Every node stopped at `trusting` (all applied) and, in a second run,
  at `resigning` (some renewed), held down until every leaf expired, then all started. Checks: every
  node links (the pair check passes within 30 s), `ca.pem` holds [B, A] at every node until settle,
  then A1's file checks. Mutant: the copy path's bundle from `joined.ca` (empty); a voter saves
  nothing and has no links.

Unit tests in `tests/cluster/test_ca_replace.cc`: the record round-trips each step and the decoder
refuses each shape D2 names, by message; the directory answer and keepalive likewise; a single-CA
`ca.pem` reads as a bundle of one, and three CAs or a repeated CA ([A, A], N11) are refused by
message, as the record's and the directory's decoders refuse a repeat; `signer` and `step()` per
shape; `save_joined` takes each of D7's three sources and refuses a certificate outside it (C5;
mutant: the copy path without the check saves it); D7 row 2 with a token whose CA is in the saved
bundle leaves `ca.pem` byte-equal, and with one outside it writes [token's CA, saved first] (N11);
the Renewal invariant over every (step, leaf issuer, event) cell, with a fake clock, as the due time
it answers; the start cells (finding D8): [B, A], leaf A, no directory applied: due within W₀ by the
draw (mutant: the membership-only start, never due); the same, then a `trusting` directory applied
before the draw fires: armed at R; then a `resigning` one: due at apply + u × W, the same u; [A],
leaf A, token pin B: due at once; and the leader's deadlines on a fake steady clock, unmoved by a
wall-clock step (N12); a trust write with `ca.key` present erases it
first, and a failed erase leaves `ca.pem` unchanged.

A4 is `docs/mechanisms/ca-replace.md`, written with the code: the lifecycle, the invariant and the
failure rows.

## Consensus quest: rotating reload and join over a bundle

Lands in consensus first; Xapiand's quest bumps the pin after it. Proposed id `consensus-rotate`,
repository consensus, `needs` none, risk high (every link of every host passes through it).

**Outcome.** `HostTransport::reload(tls, Reload{.rotate = true})` moves every link of a host to a new
context with no call aborted: Bulk lanes drain through the rpc lane's Drain, break-before-make on
the transport as it is (one rpc lane per peer, no per-link lanes), Control links close gracefully,
and no handshake begun under the old context becomes a lasting link. `join` takes a set
of pins and accepts a certificate issued under any CA of the offer.

**API.**

```cpp
struct Reload {
	bool rotate = false;                        // move every link made under the old context
	std::chrono::milliseconds drain_by{5'000};  // rotate: started calls end by then, else abort
	std::function<void()> applied;              // on loop 0, once every loop ran the reload
};
void reload(std::shared_ptr<asio::ssl::context> tls, Reload how = {});
```

On each loop, after `Links::reload(tls)` (which still aborts links that no longer verify):

1. **Bulk, break-before-make** (finding D7; superseded by make-before-break at consensus 9093b49, N16's follow-up). Every peer's lane with a link gets `start_drain`
   without `loop.draining`; `start_drain` takes the rotation's `drain_by` as an argument, since it
   reads `options_.rpc.drain_deadline` today (`host_transport.h:1546`), and an idle drain already
   under way keeps its own (`:1542`). Then, step by step on the pinned code:
   1. Drain ends this end's unsent calls `not_processed` (`rpc.h:462-468`); at the peer it makes the
      lane `draining()` and ends the peer's calls above its id `not_processed` (`rpc.h:851-857`).
   2. Calls placed at either end go to `pending` (`host_transport.h:1477-1481`); the old link keeps
      its slot, counted by `find` (`links.h:165-168`), and `wins` refuses a hello for the lane
      meanwhile (`:498-499`), so no redial starts.
   3. Started calls finish in both directions; `feed` closes the connection gracefully once the
      lane is drained (`host_transport.h:1146-1148`); the reader runs to the peer's close_notify,
      which the peer answers with its own once its queue is out (`connection.h:167-173`, `:348`).
   4. `ended` closes the lane, which now holds no call (`close_rpc`, `:1212-1213`, `:1643-1649`),
      and pumps a redial for the pending calls and the groups' queued frames (`:1216-1217`); the
      new link's `open_rpc` hands it the pending calls (`:1529-1533`).
   5. At `drain_by` the connection aborts (`:1823-1824`): the calls still started end
      `connection_aborted`, counted `rotate_aborted`.

   Groups on Bulk (snapshot transfers, `send_transfer`, one RFTXFR frame each, `:1853-1858`) cross
   the rotation as frames: what `feed` put before the close arrives whole and in order (step 3);
   what it had not put stays in the lane's `active` and goes out on the redial, the rings rebuilt
   and the credit reset (`reset`, `:992-1012`); and the old link's frames are never refused as
   stale (`:1264-1266`), since the new link exists only after the old one ended. Idle drain never
   meets this, since it skips grouped lanes (`lane_idle`, `:1551-1557`); rotation does not: C11.
   The stall a call sees is decision D9's (at most `drain_by` + `dial` + `redial`).
   Make-before-break is a follow-up quest, opened by A1 `rotate-stall`'s numbers (decision D9).
2. **Control.** Every Control link is closed gracefully (`Links::retire`): its queued frames, then
   close_notify. Control carries Raft messages (`send_message`, `host_transport.h:1845-1851`),
   which Raft resends (`:392`); a send to a closing link goes to the redial, never "send after close"
   (`connection.h:160`). Its end calls `gone` on each group (`:1218-1225`); the quest checks that a
   rotation changes no group's term.
3. **Handshakes in flight.** `Links::reload` walks established and offered slots only (`links.h:151`).
   Each link records the rotation count at its handshake's start; a link that becomes established
   with a count below the loop's is rotated as in 1 or 2 at once. The bound on a stale link's life
   is one handshake deadline plus `drain_by`.
4. **Stats.** `rotated` (links rotated), `rotate_aborted` (calls a rotation's `drain_by` ended).
5. `applied` runs after the last loop's post, so a caller reports a reload only once every loop
   uses it (N8).

The bound defaults to `drain_deadline` (5 s, `host_transport.h:307`). Xapiand passes 30 s: its
write deadlines grow by a second per MiB streamed (`write_route.cc:540`), so a 5 s drain would abort
a large write that idle draining (D7 there) never meets, since an idle lane has no call.

Part 2 is decision D6 (`admission_join.h:938-970`): `join` over a set of pins.

**Criteria and tests** (values; consensus's own test files):

1. **C1.** A call started before a rotate is answered `ok`, its body byte-equal.
2. **C2.** A call placed during the drain, at each end in turn, while a call started before the
   rotate is held by the test's handler: it is answered `ok` on the new link (another wire id), not
   `not_processed`, and only after the held call's answer (break-before-make, by order); the new
   link is established after the old one ended; one placed after the drain also `ok`. Mutant: the
   draining link stops counting in `find` at Drain (the slot freed early, with one lane per peer):
   the redial resets the lane and the held call ends `connection_aborted`.
3. **C3.** The peer's calls this end had not started end `not_processed` at the peer, by count.
4. **C4.** A handshake held mid-way (test hook) across a rotate ends with its link rotated: it
   carries no call past the bound, 0 aborts.
5. **C5.** Control: every frame queued before the rotate arrives (count), a send during the close
   reaches the peer on the new link, no group's term changes.
6. **C6.** Across C1 to C5, `connection_aborted` outcomes 0, `rotate_aborted` 0, Links `unverified`
   0. Mutant: rotate by `Links::retire` on Bulk; C1 ends `connection_aborted`.
7. **C7.** A call outliving `drain_by` ends `connection_aborted` with `rotate_aborted` 1.
8. **C8.** `applied` runs once, after every loop's reload (a loop held by a hook delays it).
9. **C9 (D6).** Pins {A, B} at a member under A offering [B, A] with a certificate issued under B:
   `Joined.ca` is B then A; pins {B} at a member under A: `ca`; a certificate under a CA outside the
   offer: `issued`. `NodePins::verifies` accepts a leaf under the second CA of a same-subject pair
   by AKID (the review's "Not checked").
10. **C10.** `docs/mechanisms/rpc-lane.md` gains "Rotation" (this lifecycle), `admission.md` the
   pin set; CI green on consensus main; Detent's lead told (a shared library).
11. **C11. A Bulk group transfer survives a rotation** (finding D7). A snapshot transfer of at least
   64 MiB, over several frames within the group's credit, from a leader to a follower on Bulk, with
   a call held on the same link; a rotate at the sender mid-transfer, and in a second run at the
   receiver. Checks: the transfer completes and the follower's snapshot is byte-equal; every frame
   the sender put on the old connection is received on it (the counts match); `refused` and
   `malformed` 0 at the receiver; no group's term changes; the held call `ok`. Mutant: the
   rotation's drained close by `abort()` in place of `close()` (`host_transport.h:1148`): the frames
   queued in the connection are lost, and the counts differ or the transfer restarts.

## File set and landing order

Xapiand: `src/cluster/{tokens,rpc_methods,identity,joins,cert_renewal,node,membership_root,
membership_node,membership_liveness,server,control,ca_replace}.*` (`ca_replace.*`: the leader's
driver and the CA file checks), `src/opts.cc` (the CLI), `CMakeLists.txt` (the consensus pin),
`tests/cluster/test_ca_replace*`, `tests/cluster/test_cert_renewal.*` and
`tests/cluster/test_membership.cc` (formats they build), `docs/design/ca-replace.md`,
`docs/mechanisms/{ca-replace,cert-renewal}.md`, `docs/perf/ca-replace-{renewal-rate,rotation-stall}.md`,
`docs/design/cluster-membership.md` (M8's replacement text becomes a pointer here). The lead sets
the quest's globs; today's cover only `ca_replace.*`, the tests and the two notes.

Order:

1. The consensus quest, CI green on its main.
2. Xapiand bumps the pin (strata keeps its own; Xapiand's declaration wins, `CMakeLists.txt:751-753`)
   and lands decisions D2 to D13 as one change, since the record, directory and keepalive formats
   move together and no release holds the old ones.
3. Before any tag is cut from master (N7, Q4's ruling).

## Owner rulings, and what remains open

Ruled in round 1, folded: Q1 (the drain, not as written: decision D9, consensus quest); Q2 (minting
refused until settled: D12); Q3 (deadlines, no `--finish`, amended: D1); Q4 (no version 2
migration: D2, landing order 3); Q5 (a closed cluster of one refused: D11); Q6 (W from the leader's
measured rate: "Renewal rate at the root leader"); Q7 (the reissue is another quest: D13).

Open, each with a default this design takes:

1. **Q8. A trust write on a full disk** (N9). Default: persist, then load, so `trusts` means what
   survives a restart; a disk-full node is named behind and cut at the deadline. Alternative: load
   first and persist on retry, which keeps it linked through settle, at the cost of a `trusts` a
   restart can undo.
2. **Q9. The record's step** (N1). Default: derived from the CAs and keys (D2). Alternative: an
   explicit `ca_step` byte with its three cross-check refusals.

## Notes (N1 to N12)

N1: the step is derived (D2; Q9). N2: `read_bundle` refuses more than 2 (D5). N3: "not under any CA
of the bundle" is D8's start cell 1; cell 2 (finding D8) adds the two-CA bundle whose leaf is not
under its first CA. N4: `ca.key` is erased before the first
`ca.pem` rewrite, a failed erase failing the write (D5). N5: only key-pin rejoins mid-replacement
(D12). N6: D13 names the two changes a same-key reissue needs. N7: landing precedes any tag
(landing order 3). N8: `trusts` and `signed` are reported once every loop applied the reload (D4,
the consensus `applied`). N9: persist, then load (Q8). N10: A3 `partition-K3`, `partition-K5`.
N11: a bundle never repeats a CA; the token's CA is added only when outside the saved bundle (D7
row 2), and every decoder refuses a repeat (D5). N12: the leader's deadlines run on its steady
clock; `ca_since` is display only (D1).

## First steps

1. The consensus quest, with its tests (a branch in the consensus repository).
2. The renewal-rate measurement at the root leader, and the kill-point model as a job: enumerate
   K1 to K6, a partition at K3 and K5, against two to five nodes, each node's apply, trust write and
   renewal order, a brief down across `trusting` (finding D1) and a save held across `resigning`
   (finding D3), and a restart with no directory applied at each step (finding D8); check both
   invariants and the pair check in every state.
3. Decisions D2 to D5 (formats and the bundle file) with their unit tests; then D7 and D8; then D1's
   driver, D11 and D12; then A1 to A3.
