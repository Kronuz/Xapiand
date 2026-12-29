# Certificate renewal

How a node keeps a valid certificate past its lifetime with no operator step. The design is
`docs/design/cluster-membership.md`, M8 and "M8's lifecycle"; this note describes what
`src/cluster/cert_renewal.*` and the renewal helpers in `src/cluster/identity.*` do.

## The exchange

A renewal is the join exchange (consensus's DTJN0002, `Joins` on every member) with the node's
saved `node.key` and an empty secret. `renewal_request` reads the key and the pins of every CA in
the node's own `ca.pem` (a bundle of one or two, `read_bundle`, docs/design/ca-replace.md D5), so
the node checks the member's leaf chains to one of them before it sends anything. The member relays the request to the root leader (`join`
method), whose admission command (`prepare_admit`) finds the key's pin recorded for the node and
answers that node before any token check: nothing is committed and no token use is spent. The
leader's `Issuer` signs a certificate for the same node and key with the cluster record's signer
(`ClusterRecord::signer`). The exchange with one member is `join_exchange` and the save is
`save_joined`, the pair `join_cluster` uses too: `join_exchange` runs consensus's `join` over the
pins and refuses an answer naming another node than the one asked. `save_joined` is every path's
one save, the exchange's and the root copy's alike: it refuses, saving nothing, a certificate that
does not chain to a CA of the bundle it is given on this node's clock, whose key is not `node.key`'s,
or that names another cluster or node; then it writes it as a join's (`Joined::save`: `node.key`,
`ca.pem` as that bundle, then `node.pem`, each by rename and synced) and loads it back. A renewal
gives it the applied directory's bundle, else the saved `ca.pem` byte-equal (`save_source`); a join
gives it the offer's CAs, the issuing one first. During a CA replacement the Renewal also writes
each applied directory's bundle and rotates links after a renewal under another CA:
`docs/mechanisms/ca-replace.md`. `sign_renewal` (the copy path) answers the certificate alone, never a CA.

| Request | Admission answers | The renewer |
|---|---|---|
| a member's key | its node, no commit, no use spent | saves and reloads |
| a key the root holds for no node, no secret | `token` | backs off at the cap, logged (M7's `unknown`) |
| a retired node's key | `refused` (`retired`), before the token check | stops renewing, logged |
| no root leader, or it did not answer | `refused` (`unavailable: ...`) | asks the next target |
| (a member's pool full, a closed connection, `malformed`, `version`, `ca`, `cluster`) | | asks the next target |
| (the issued certificate fails consensus's check on this node's clock or CA) | `issued` | asks the next target, logged as clock skew past the backdate or a CA this node lacks |

## When

`renewal_times` reads notBefore and notAfter from the certificate (L = notAfter − notBefore):
it renews at notBefore + 2/3 L − j, with j drawn uniformly in [0, L/12) for each certificate, and
warns on every failed round past notBefore + 5/6 L. `certificate_lifetime()` is the validity a
signer gives: 365 days; a build with tests (`BUILD_TESTS` defines `XAPIAND_CLUSTER_TEST_SWITCHES`)
reads `XAPIAND_CLUSTER_CERT_LIFETIME` seconds instead, and a release build reads nothing. The
issuer's retry window is `issuer_retry`, min(10 min, L/12), so a renewal is never answered with the
certificate it replaces. Renewal starts with the node, before M7's admission.

## Clock skew

The issuer backdates notBefore by min(1 h, L/12); that is the skew tolerated. Consensus's `join`
checks the issued certificate's chain on the renewer's real clock and refuses one not yet valid
`issued`, which the round logs as clock skew past the backdate (or a CA this node lacks) with no
offset, since the refusal carries no certificate. A certificate the exchange returns is checked
again on the renewer's clock (`Options::now`) before it is saved: one not yet valid is logged as
`clock skew` with how far ahead it is, nothing is saved, and the round backs off. A node whose own
certificate is not yet valid at start logs the same.

## The lifecycle

`Renewal` runs on the node's home loop (the transport's loop 0) and does its file reads, name
resolution and saves on the node's writer thread.

| State | Event | Next |
|---|---|---|
| armed | the timer (at most `recheck`, an hour, so a wall-clock step moves R within it) | armed, or due once R passed |
| due | the targets resolved and the files read on the writer, at a node whose `leads` holds (the root leader) | `local`: the root's admission over its copy and an Issuer, in process, with no dial; issued, `retired` or backoff as below |
| due | the targets resolved and the files read on the writer | an exchange with each target in turn, each bounded by 10 s |
| due | issued for this node | saving, on the writer |
| due | refused `retired` | stopped |
| due | issued but not yet valid on this node's clock | backoff, logged as clock skew |
| due | issued no later than the current certificate (an issuer's cached answer) | backoff; nothing saved |
| due | every target failed, at a node whose `cold_ready` holds (a root voter hearing no leader) | `local`, as at the leader |
| due | refused `token`, every target failed, or the files unreadable | backoff |
| saving | saved and loaded | `reload` with the new context (every holder: the transport and Membership's seed dials), armed at its R |
| saving | `reload` throws | backoff, a warning; the node runs on its old context, and the next round saves and reloads a newer certificate |
| saving | the save threw | backoff |
| backoff | the timer: 1 s doubling to min(5 min, L/24); `token` waits the cap | due |
| any | `stop()` | stopped; an answer in flight is dropped |

`cluster::Node` owns the Renewal when it has a state directory. It starts once the node serves its
cluster port (a closed founder at `listen()`), stops beside the membership in `quiesce()`, and is
destroyed after the writer thread joins. Its `reload` hands the new context to the transport (links,
pins' CAs, the join port) and to `Membership::reload` (seed dials). Its `local` is
`renew_from_copy` (node.*): `RootRecords::issue_from_copy` runs `prepare_admit` over the replica's
own copy on the group's chore, committing nothing, only at a voter that leads or knows no leader and
has applied all it knows committed; a key the copy admits as this node gets `sign_renewal`
(identity.*): the leader's Issuer over the copy's CA and key, in process. The root leader signs its
own renewal this way rather than dialing: the exchange needs the member's leaf valid now, and a
leader whose own certificate expired (a cluster of one opened or restarted past its notAfter) has
no other member to ask.

A round's targets, in order (a root leader has none): the root leader's cluster address, the other members, this node's own
port, then the seeds and saved peers; a node expired at start has no links, so no directory yet.

## Overlap and restarts

The old and the renewed certificate carry the same key and chain to the same CA. Peers pin keys
(`NodePins`) and verify chain and time at each link's authentication, so both are accepted until
the old one's notAfter; links made with the old one stay up. The reload aborts only links whose
peer's chain no longer verifies.

Two races end well. A renewal admitted just before `node remove` commits saves a certificate for a
removed pin, which every node's pins refuse; the next round is refused `retired`. A root leader that
signs and loses its answer or its leadership leaves the round to its next target; the new leader's
issuer signs a second certificate as valid as the first.

A kill before or during the exchange leaves the old certificate, past R, so the restart renews at
once. A kill after the leader signed loses only the answer. A kill during the save leaves the old
or the new `node.pem`, both of this key and CA. A kill after the save starts from the new one.

## Evidence

`tests/cluster/test_cert_renewal.cc` runs a Renewal directly against a founder's `cluster::Node` at a
12 s lifetime: `renew` (two renewals, each newer, the key unchanged, each reloaded), `skew` (a clock
3 s behind the issuer logs clock skew and saves nothing; 0.5 s behind renews; with the check before
the save removed, the 3 s case saves, so the case fails), `issued` (a member whose issuer's clock
runs an hour ahead: consensus refuses the answer `issued`, the round logs it as clock skew, nothing
is saved), `retired` (after the node's removal the renewal stops, refused `retired`), `copy` (the
cold path through the founder's copy: an active copy signs; after the node's removal it is refused
`retired`, the renewal stops, nothing saved), `seed-rejoin` (a joined `cluster::Node` renews, and
past its first notAfter Membership's own seed dial reaches the founder with no refusal, its context
the saved node.pem's; the dial alone cannot tell, since under TLS 1.3 the dialer's handshake ends
before the seed judges its certificate),
`not-newer` (an issuer caching its answers an hour: the first renewal saves, every later round is
logged "no newer" a backoff apart, nothing saved) and `reload-throws` (a reload that throws warns,
backs off, and the next round renews).

`tests/cluster/test_cert_renewal.py`: `exchange` drives the exchange itself against a live
cluster of four: a member's key renews at a relaying member and at the leader with its token used
up; a stranger's key is refused `token`; the old and the renewed certificate both get a hello; after
`node remove`, the removed key's renewal is refused `retired` and its dial closes after 0 bytes.

`links` runs three nodes at a 30 s lifetime over four lifetimes, a node restarted each lifetime,
writes and counts on a 3-shard index at every node each second: every node.pem renews at least three
times (new serial, later notBefore, the CA as issuer, its own key, valid L + L/12) and nothing is
refused. `crash` SIGKILLs a node at offsets around R and checks each restart's node.pem and writes,
then starts it past its notAfter and sees it renew. `cold` kills the root leader and one voter: the
surviving follower renews from its copy. `closed` keeps a founder closed past its notAfter and then
opens it with a token: the leader renews in process and a second node joins it. `single` stops an
open cluster of one past its notAfter and starts it again: it renews in process.
