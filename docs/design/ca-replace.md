# CA replacement

How the cluster's CA is replaced while the cluster runs: every live node is re-signed under the
new CA with no link refused, a node down through it rejoins, and a kill of the driving node at any
step completes or leaves nothing.

- Status: revision 1, 2026-12-23, for the design review (lens `design`); nothing is built. Read at
  Xapiand `f07f19a5c` (the cert-renewal landing), consensus `bc89f1a` (Xapiand's pin,
  `CMakeLists.txt:753`) and reactor `886131b`.
- Replaces `docs/design/cluster-membership.md` "M8's lifecycle", **CA replacement** steps 1 to 5
  (its lines 373-396) and M8's "waits for joins in flight" (line 202). Keeps M8's route name,
  "one procedure for a compromise, a loss and an operator's CA", and the revocation of every token.
- Closes the cert-renewal design review's C5 (`.campaign/xapiand/reviews/cert-renewal-design.md`,
  C5): the copy path's certificate gets the same check as the exchange's (D7).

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
6. `sign_renewal` signs with `record.ca` and writes it as `ca.pem` (`identity.cc:388-413`); the
   copy path skips the renewer-side checks (C5): D7.
7. A link made before its peer renewed carries the peer's old leaf, so dropping the old CA aborts
   it (`links.h:152-155`): D9.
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
| trusting | [B, A], kB and kA | A | save `ca.pem` as [B, A], reload: trust both, no link closes | every up node reports `trusts = G`, or 10 min passed: one command makes `resigning`, drops kA |
| resigning | [B, A], kB only | B | a node whose leaf B did not sign renews within W, then drains its links (D9) | every up node reports `signed = G`, or W + 10 min passed: one command makes `settled(B)` |
| settled(B) | [B], kB | B | save `ca.pem` as [B], reload: links with an A-signed peer abort (only nodes that never renewed) | (a next replacement) |

G is the record's CA generation, bumped by the first command. "Up" is the leader's keepalive table:
an active or leaving node not down, counted only once the table is full (`full_at`, `node.cc:278`),
so a new leader never advances on an empty table. W = max(10 s, 5 ms × members): 200 renewals a
second at the leader (Q6). The leader counts itself from its own Renewal.

Every exit:

| At | Event | Next |
|---|---|---|
| settled | `ca replace`, a valid CA (D11) | trusting, or refused (D11's refusals); nothing changes before the commit |
| settled | the leader killed before the command commits | settled, unchanged: the generated key dies with the process |
| trusting | an up node reports `trusts = G` | trusting; the leader checks the rest |
| trusting | every up node trusts G, or the 10 min deadline (warns naming the nodes behind) | resigning |
| resigning | a node's renewal issued under B, saved, loaded, links drained | the node reports `signed = G` |
| resigning | every up node signed under G, or W + 10 min (warns naming them) | settled(B) |
| any but settled | the leader killed, or loses the lead | the same step; the next leader waits `full_at`, then checks |
| any but settled | the root without quorum | the same step: no commit, every node keeps what it trusts; renewals use the copy path (D7) |
| any but settled | `ca replace` | refused `in progress`, naming G, the step and the nodes behind |
| any | a node killed mid-save | its files old or new, each crash-whole (D5) |

Alternatives. M8's five steps renewed nodes as soon as the bundle arrived, jittered over 10 s: a
node that renews before a peer has applied the bundle presents a leaf that peer refuses, so A1
holds only by timing; `trusting` makes it hold by construction, for one extra root commit. A grant
in the keepalive answer, the leader pacing renewals one slot at a time, is exact but adds leader
state per node; W's jitter does the pacing with none (Q6). Recording each signature in the record
is a root commit per node and still not the truth.

**D2. The cluster record, version 3.** `ClusterRecord`'s `ca, ca_key` (`tokens.h:64`) become:

```cpp
struct CaEntry { std::string certificate, key; };  // PEM; key empty once dropped
std::vector<CaEntry> cas;          // newest first: 1 when settled, 2 mid-replacement
std::uint64_t ca_generation = 0;   // the newest CA's: 1 at founding, +1 a replacement
enum class CaStep : std::uint8_t { settled = 0, trusting, resigning } ca_step;
std::int64_t ca_since = 0;         // Unix ms when the step committed: the deadlines' start
```

Bytes, after the version byte (now 3) and `name`: a u64 count of CAs, each CA's certificate and
key as length-prefixed bytes (`put_bytes`), then `ca_generation` (u64), `ca_step` (1 byte),
`ca_since` (u64), then `next_token`, the tokens and the root members unchanged. The one decoder
refuses, naming the field: version 2; a count past 2; count 0 with a generation (only the empty
record has none); settled without exactly one CA holding its key; trusting without two keys;
resigning without the first key or with the second. The signing CA is `signer(record)`: the
second CA while trusting, else the first. No release holds a version 2 record (no tag contains
`src/cluster/tokens.cc`), so none is migrated (Q4). `found_cluster` and `founder_record`
(`identity.cc:310-320`, `:420-434`) write generation 1, settled.

**D3. The directory answer carries the bundle.** `DirectoryAnswer` (`rpc_methods.h:185-201`) gains
`cas` (the record's certificates, newest first, never a key), `ca_generation` and `ca_step`, as
msgpack keys `c` (array of PEM strings), `g` and `s` (`rpc_methods.cc:390-450`). The decoder
refuses a missing key, a count outside 1..2, an entry that is not exactly one certificate, and a
step the count contradicts. `RootSnapshot` (`membership_root.h:93-105`) gets the three from
`collect` (`membership_root.cc:114`), certificates only, and Membership serves and applies them with
the rest (`membership_node.cc:180`, `:783`). Every record write is a write of the directory record
(`prepare_cluster`, `membership_root.cc:245-258`), so it bumps the version and every node fetches.

**D4. The keepalive reports trust and signer.** `Keepalive` (`rpc_methods.h:135-145`) gains
`trusts` (key `t`): the generation of the bundle this node's loaded context trusts, 0 before its
first applied directory; and `signed` (key `s`): the generation of the CA that signed its loaded
leaf (the directory's G under its first CA, G − 1 under its second, else 0). Both are a byte or two
in msgpack, sent every 500 ms (`membership_node.cc:605`). The leader keeps the latest pair per node
in its keepalive table (`membership_liveness.*`), rebuilt from scratch at each election.

**D5. `ca.pem` is a bundle.** The file holds 1 or 2 PEM certificates, newest first, as the applied
directory lists them; an older single-CA file reads as a bundle of one, with no marker and no
migration, since reactor already loads them all. One reader, `read_bundle(dir)`, returns the
certificates (refusing none, or more than consensus's 16 an offer can carry); `renewal_request`
pins every one (D6). Writes go through `Joined::save` or consensus's `publish` (crash-whole by
rename, `admission_join.h:457`), always on the node's writer thread, so a trust write and a
renewal's save are ordered and the last one posted carries the newest bundle. Order matters once:
a node whose leaf its bundle's first CA did not sign renews at start (D10).

**D6. Consensus's `join` over a bundle.** `join` takes the cluster, a set of pins and the secret
in place of one `JoinToken` (a token's caller passes `{token.ca}`):

1. The member is authenticated when its leaf chains to an offer CA whose key pin is in the set
   (`admission_join.h:944-952`, one pin today).
2. The issued certificate must chain to any CA of the offer (`:962-964`, the pinned one today). The
   offer arrived over TLS from a member that proved its leaf's key and chains to a pinned CA, so
   under the trusted-cluster model it vouches for the offer's other CAs.
3. `Joined.ca` is the issuing CA's PEM, then the offer's other CAs (`:969`, one CA today).

No frame changes (DTJN0002 stays), so no exchange version; the printed token (DTJT0002) keeps one
pin, since every token is revoked at `trusting` and minting waits for `settled` (D12), so no token
spans a replacement. Rejected: a pin list in the token codec (a codec version and 32 bytes a pin
for no case); one exchange per pin (doubles dials, and still needs item 2).

**D7. Every signing path, one admission, one signer, one save check.** All three paths sign only
what `prepare_admit` names (`membership_root.cc:181`), as after cert-renewal:

| Path | Admission | Signs with | Saved by |
|---|---|---|---|
| join or renewal exchange, at the root leader | `admit`, one root command (`membership_root.cc:959`) | `Joins`' Issuer over `signer(record)`; rebuilt when that certificate changes (`joins.cc:108`) | the joiner's `save_joined` with the offer, or the renewer's with its bundle |
| `renew_from_copy` at the leader | `prepare_admit` over the copy, no commit (`:978`) | `sign_renewal` over `signer(copy)` | `save_joined` with the node's bundle |
| `renew_from_copy` at a leaderless voter | the same over its own applied copy | `sign_renewal` over `signer(copy)` | the same |

`save_joined(dir, joined, cluster, node, bundle)` (`identity.cc:378`) gains the bundle: the applied
directory's when this process applied one, else `joined.ca` (a join, or a rejoin at start). It
refuses, saving nothing, a certificate that does not chain to a CA of that bundle on this node's
clock (the cert-renewal skew check, then this), whose key is not `node.key`'s, or that names
another node; it writes `ca.pem` as that bundle and `node.pem` last. `sign_renewal` returns the
certificate only, never `record.ca` as the file. This is C5's fix: the copy path's certificate gets
the check consensus gives the exchange's, at one place. A leaderless voter whose copy is a step
behind signs with that step's signer, which every node trusts (both CAs stay trusted until
settled), so a cold start mid-replacement links.

**D8. The Renewal owns the identity files at runtime.** `Renewal` (`cert_renewal.h`) gains
`trust(Bundle)`, called on the home loop from `on_directory` (`node.cc:248`) with the applied
directory's `cas`, G and step, and `Options::token_pin` (D10). Rows added to the cert-renewal
lifecycle (`docs/mechanisms/cert-renewal.md`, "The lifecycle"):

| State | Event | Next, and what it does |
|---|---|---|
| armed, backoff | `trust`, a bundle other than the saved one | the same; the writer saves `ca.pem`, loads, `reload`; reports `trusts = G` |
| armed, backoff | `trust` at `resigning`, the leaf not under the first CA | due at a uniform draw in [0, W) |
| due | `trust` | due; the bundle is held, and the round's save uses it |
| saving | `trust` | saving; the trust write runs after the save on the writer |
| saving | saved, loaded, at `resigning` | `reload` with link rotation (D9), armed at the new R; reports `signed = G` |
| any write | a trust write throws | backoff (1 s doubling), retried while the held bundle differs from the file; reports the old `trusts` |
| start | the leaf not under the saved bundle's first CA, or the token's pin outside the bundle | due at once: one round (D10) |
| due | that round: every target `ca` | armed at R, a warning naming the CA pins this node holds and that its token, if any, pins |
| stopped | `trust` | stopped; nothing written |

One owner means one writer of `ca.pem` and one `reload` path for every holder of the context (the
transport and Membership's seed dials, `node.cc:306-312`).

**D9. A renewed node drains its links once, so settling closes none.** Without this, every link
made before both ends renewed carries an A-signed peer leaf, and the settle reload aborts them all
at once (`links.h:152-155`), failing every call in flight (`aborted`, a 504, `rpc.h:99`). After a
renewal at `resigning`, the reload drains each established link (consensus's `Links::retire`,
`links.h:417-421`): the next call redials with the new leaf. The end that renews last re-makes the
link, so once every up node reports `signed = G` every link is B-signed at both ends and the
settle reload finds nothing to abort. The abort stays as the backstop for a node that never
renewed. The contract consensus must give: a drained link finishes the calls already started and
answers the rest `not_processed` (retry-safe, `rpc.h:100`), bounded by 10 s (Q1). It is a
consensus addition: `HostTransport::reload(tls, rotate)` drains every link established before it.

**D10. A node down through the replacement (A2).** Three cases, by what its `ca.pem` holds:

| Down from | Its files at restart | It rejoins by |
|---|---|---|
| before `trusting` was applied | `ca.pem` [A], leaf A | the token flow: a token minted at `settled(B)` pins B |
| after `trusting` was applied | `ca.pem` [B, A], leaf A | its own start round: it pins B and A, a member under B answers, no token |
| after it renewed | `ca.pem` [B, A] or [B], leaf B | nothing: it links |

The token flow: the operator mints a token after `settled` (`xapiand token create`; `ca replace`
prints this) and restarts the node with it, as every deployment's run command already does (M2,
M11's Secret). `resolve_identity` keeps running the saved identity (`identity.cc:511-517`); the
Renewal gets the token's pin (`Options::token_pin`), and at start, since that pin is outside the
saved bundle, runs one round pinning the bundle and the token's CA. A member under B authenticates;
the root's admission finds the key's pin and answers the same node before any token check, so no
use is spent and a used-up or expired token serves as well (`prepare_admit`, as renewal today); the
certificate under B is saved with the offer as `ca.pem` (no directory applied yet); the node
reloads, links, and its first directory rewrites `ca.pem` in order. A token older than the node's
CA makes every target answer `ca`: one round, then the node runs as before, warning. The start
never blocks on it: a node with no links admits only after the round (M7 waits for links).
Rejected: cross-signing B under kA, so A-trusting nodes verify B leaves (an extra chain on every
leaf and a trust path from a possibly compromised CA, where the token flow costs one restart).

**D11. The CLI and the routes.** At the root leader's host, as the token routes (`server.cc:312`,
`at_leader`, which refuses elsewhere naming the leader):

```text
xapiand cluster ca                    # GET /:cluster/ca
xapiand cluster ca replace [--ca FILE] # POST /:cluster/ca/:replace[?ca=PATH]
```

`cluster ca` prints the generation, the step and since when, each CA (SHA-256 of its SPKI, subject,
notAfter, "signs" or "trusted until settled"), and the up nodes behind (`trusts` or `signed` below
G) and the down nodes (to rejoin by token). `ca replace` makes a P-256 CA for ten years (consensus's
`found_ca`, as `identity.cc:312`) or reads FILE, commits `trusting`, and answers the new CA's
fingerprint, "every token is revoked; mint one once settled for nodes down now". The path goes in
the query, percent-encoded (the request is one line, at most 4096 bytes, `control.h:49`), and the
leader's process reads the file: no key crosses the socket or a log. FILE holds one certificate and
its private key; refused, naming the reason: not self-signed, not CA:TRUE with keyCertSign, no
subjectKeyIdentifier (a leaf's AKID picks its issuer among CAs of one subject), not P-256 (M1),
not valid now, notAfter less than one certificate lifetime away, or the key of a CA in the bundle.
Refusals: 409 `in progress`; 503 off the leader or with no root leader; 400 for the file. A closed
cluster of one refuses, naming `token create` to open it (Q5).

**D12. Tokens.** The `trusting` command revokes every token (M8). Minting is refused from
`trusting` until `settled` (409 `in progress`), so every token pins the one CA every member holds
(D6). A join admitted mid-replacement gets a certificate under that step's signer.

**D13. Forward only.** After `trusting` commits there is no rollback: every step's state is in the
replicated record and the next leader completes it; a wrong CA is fixed by a second replacement.
The only step that can end without effect is the first command, before it commits. A reissue of
the CA certificate with its key kept is this lifecycle with B's key equal to A's: every leaf
already verifies under B, so every node reports `signed = G` at once and `resigning` passes with
no renewal (not built here, Q7).

## Never trusting neither CA (A3)

Two invariants carry it:

1. **Trust before signing.** The leader signs with a CA only once every up node trusts it:
   `trusting` keeps signing with A, `resigning` (signing with B) commits only after every up node
   reports `trusts = G`.
2. **Keep the old until no up node needs it.** A stays in the record, so in every node's bundle,
   until every up node reports `signed = G`.

Each node's `ca.pem` is always either a directory's bundle or, before its first directory, the
offer of a member it authenticated by a CA it held (D7, D10), so its trust always intersects the
record's bundle unless it missed a whole step while down or past a deadline: D10's rows, and the
two deadline rows below. Kill points of the driving node (the root leader; the CLI runs there):

| Killed at | Record | Every node | Ends |
|---|---|---|---|
| K1: before the first command commits | settled(A), byte-equal | unchanged | settled(A); the CLI sees no answer, `cluster ca` shows A |
| K2: after it commits, before the answer | trusting | some applied [B, A] | the next leader drives to settled(B) |
| K3: trusting, some nodes applied | trusting | [A] or [B, A], every leaf A | as K2 |
| K4: after `resigning` commits | resigning | [B, A], leaves A | renewals through the next leader, settled(B) |
| K5: resigning, some renewed | resigning | [B, A], leaves A or B | as K4 |
| K6: after `settled(B)` commits, before applied | settled(B) | [B, A] until fetched | each node applies [B] |
| a node mid-write of `ca.pem` or `node.pem` | any | old or new file, `node.pem` last | restart: a round at start if its leaf is not under the bundle's first CA |

The restarted old leader rejoins as any node of its files' row.

## Failure rows

| What breaks | How it shows | The fix |
|---|---|---|
| a node cannot write `ca.pem` (disk) | warnings, it stays behind in `cluster ca`; the 10 min deadline advances without it | free the disk; its retry saves, or the token flow after settle |
| an up node fails to renew (clock skew past the backdate, D8's `ca`) | `signed` below G in `cluster ca`, skew warnings; after W + 10 min it is cut (links `unverified`) | fix the clock; it renews by its own start round if it holds [B, A], else the token flow |
| a node down since before `trusting` | links `unverified` at it and its peers; its renewal targets answer `ca`; `cluster ca` lists it down | mint a token after settle, restart it with it (D10) |
| a token older than the node's CA | one start round answers `ca`, a warning naming both pins | run with a current token |
| the root loses quorum mid-replacement | `cluster ca` answers 503; the step holds | restore quorum or salvage (M9); the next leader continues |
| a drain loses calls (Q1 unmet) | refused writes or searches during `resigning` (A1's count) | consensus's lane drain, before this lands |
| an operator CA the leaf verifies ambiguously (no SKID) | refused at `ca replace` | regenerate it with SKID |
| a node mints during the replacement | 409 `in progress` | wait for settled |
| `ca replace` off the leader | 503 naming the leader | run it there |
| a copy-path certificate outside the node's bundle (C5) | not saved, a warning; the round backs off | none needed: the next round goes through a leader |
| at 100k nodes, renewals past the leader's rate | renewals refused by full join pools, backing off; `resigning` lasts longer than W | Q6's measurement sets W's rate |

## Tests

Each criterion's test checks values, not liveness. Cluster tests in `tests/cluster/test_ca_replace.py`
with a short certificate lifetime and `XAPIAND_CLUSTER_TEST_SWITCHES` for holds at a step:

- **A1 `live`.** Four nodes (three root voters), a 3-shard rf 2 index, at every node a client writing
  and searching another node's shards every 100 ms through the whole replacement, run once with a
  generated CA and once with `--ca FILE`. Checks: 0 refused or 5xx writes and searches of the
  thousands sent; every node's `node.pem` names its own id and key and chains to B (by SPKI pin);
  `ca.pem` byte-equal to B's PEM everywhere; the record at generation 2, settled; every token made
  before is revoked; a mint during `trusting` answered 409; a node's saved A-signed `node.pem`
  presented on a raw dial is closed after 0 bytes; Links' aborted-by-reload count 0 at every node.
  Mutants: renewing at `trusting` (skip the trusting wait: refusals or `unverified` above 0); no
  drain on renewal (aborts at settle above 0); settling without waiting for `signed` (a node cut).
- **A2 `down-before`.** Node 4 stopped before `ca replace`. After settle, restarted with the old
  token: it stays out (its peers count it `unverified`, `cluster ca` lists it). Restarted with a
  one-use token minted after settle: it runs as node 4 with its old key, `node.pem` under B, the
  token's one use left, and a write routed through it and a search from it succeed.
  **A2 `down-during`.** Node 4 stopped after it reports `trusts = 2` (a hold at `trusting`), restarted
  after settle with no new token: renews at start, the same checks, no token.
- **A3 `crash-K1` to `crash-K6`.** SIGKILL the root leader at each kill point (a hold makes the
  point deterministic), restart it. Checks: K1 ends with the record byte-equal to before and every
  `ca.pem` unchanged; K2 to K6 end settled at generation 2 with A1's file checks; sampled every
  100 ms on every node, its `ca.pem` holds a CA of the record's bundle (the "neither" check). A
  `crash-save` kills a node at offsets around its trust write and its renewal save, as
  cert-renewal's `crash`.

Unit tests in `tests/cluster/test_ca_replace.cc`: the record round-trips each step and the decoder
refuses each shape D2 names, by message; the directory answer and keepalive likewise; a single-CA
`ca.pem` reads as a bundle of one; `signer` per step; `save_joined` refuses a certificate outside
the bundle (C5; mutant: the copy path without the check saves it); two CAs with one subject: a leaf
verifies under its own by AKID. Consensus tests: pins {A, B} at a member under A offering [B, A] with
a certificate issued under B: `Joined.ca` is B then A; pins {B} at a member under A: `ca`; a
certificate under a CA outside the offer: `issued`; a rotating reload drains, with a call in flight
answered and one queued answered `not_processed`.

A4 is `docs/mechanisms/ca-replace.md`, written with the code: the lifecycle and the failure rows.

## File set and landing order

Xapiand: `src/cluster/{tokens,rpc_methods,identity,joins,cert_renewal,node,membership_root,
membership_node,membership_liveness,server,control,ca_replace}.*` (`ca_replace.*`: the leader's
driver and the CA file checks), `src/opts.cc` (the CLI), `CMakeLists.txt` (the consensus pin),
`tests/cluster/test_ca_replace*`, `tests/cluster/test_cert_renewal.*` and
`tests/cluster/test_membership.cc` (formats they build), `docs/design/ca-replace.md`,
`docs/mechanisms/{ca-replace,cert-renewal}.md`, `docs/design/cluster-membership.md` (M8's
replacement text becomes a pointer here).

Consensus: `include/consensus/transport/admission_join.h` (D6), `host_transport.h` and `links.h`
(D9's rotation), their tests and `docs/mechanisms/admission.md`.

Order: consensus first (D6 and D9, no byte change, CI green on its main, its shared-library
owners told); then Xapiand's quest branch bumps the pin (strata keeps its own; Xapiand's
declaration wins, `CMakeLists.txt:751-753`) and lands D2 to D13 as one change, since the record,
directory and keepalive formats move together and no release holds the old ones.

## Questions for the owner

1. **Q1. The drain's contract.** Does consensus's `close()` drain finish started calls and answer
   queued ones `not_processed`? Recommended: consensus adds it if not, as part of D9, proved by its
   test and A1's refusal count; the alternative, aborting at settle, breaks A1.
2. **Q2. Minting mid-replacement.** Recommended: refused until settled (D12). Alternative: mint
   pinning the signer, at the cost of tokens a later step makes useless.
3. **Q3. Deadlines.** Recommended: 10 min per step (W more at `resigning`), then advance, cutting the
   up nodes behind, which rejoin by D10. Alternative: wait for every up node with no deadline, and
   a `--finish` to force.
4. **Q4. Version 2 records.** Recommended: refused, no migration (no release holds one).
5. **Q5. A closed cluster of one.** Recommended: `ca replace` refused naming `token create`.
6. **Q6. Pacing.** Recommended: W = max(10 s, 5 ms × members), its 200 a second confirmed by the
   first build step's measurement of the leader's renewal rate; leader grants only if it falls short.
7. **Q7. The CA's own reissue at two thirds of ten years.** Recommended: not this quest; D13 shows the
   lifecycle carries it with no renewal.

## First steps

1. Consensus: D6 and D9, with their tests (a branch in the consensus repository).
2. Measure the root leader's renewal rate on a four-node cluster with a 12 s lifetime (Q6), and
   write the kill-point model as a job: enumerate the six kill points against two to five nodes,
   each node's apply and renewal order, and check both invariants.
3. D2 to D5 (formats and the bundle file) with their unit tests; then D7 and D8; then D1's driver,
   D11 and D12; then A1 to A3.
