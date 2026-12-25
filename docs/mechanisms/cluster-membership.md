# Cluster membership

How nodes find each other, how the root leader tracks which nodes are alive, and how a node's
process start is admitted. The design is `docs/design/cluster-membership.md` (M5, M7) and
`docs/design/cluster-release.md` (D6); this note describes what `src/cluster/membership_node.*`,
`src/cluster/membership_root.*`, `src/cluster/node.*`, `src/cluster/membership_admission.*` and
`src/cluster/membership_liveness.*` do. The token join exchange (M4) is not built; `cluster::Node`
is what the server runs, and the server's startup does not construct it yet.

## Wiring: seeds, keepalives and the directory

`Membership` runs on the transport's loop 0 over the shard RPC. Every link is the transport's TLS;
there is no other listener and no plaintext mode. Trust is the cluster CA (D149): a node starts
with its own pin alone, and consensus's `ClusterCa` policy admits a certificate the CA signed whose
URI is the local certificate's prefix (`spiffe://<cluster>/xapiand/node/`) and a node id,
recording its pin at that first join. A retired node is the exception: the directory carries the
retired ids, every node removes them from its pins when it applies a directory (known to it or
not) and saves them in its state directory (`removed`), and a start removes the saved ones before
the transport serves. So a node retired while a member was down is refused once that member
applies a directory, and one retired before a member's last directory is refused from its start.
A `directory` answer carries only the retired lists the node applied (the root's, at the leader):
the saved file drops this node's own pins and is never served on, so a damaged file cannot cut a
member off at the others (S7). The file holds the saved ids and every applied one, less the applied
directory's members (retired is final, so a member was never retired), ascending, then a CRC-32C
seal line; `admission` carries the same seal. A start refuses a file whose seal or lines do not
check, naming it: the node stops (EX_CONFIG) rather than trust a retired node until its first
directory; removing the file is the remedy, and the next directory saves it again. A founder's
`ca.pem` and `ca.key`, which the root records for every member, are checked as a self-signed
certificate and its key before they are recorded.

| State of a node | Event | What changes |
|---|---|---|
| any not leading the root | tick, every 500 ms | a `keepalive` to the node "Whom a node asks" names; the answer names the leader and the directory's version |
| any | answer with a newer version | a `directory` fetch from the answering node; each member's address and pin are admitted on the transport (`admit_node`), members gone are removed (`remove_node`), and so is each retired node not removed yet; the retired set is saved, and served from then on |
| root leader | a keepalive from node N | `LivenessTable::heard` for N as its certificate authenticated it, never the body; a node first heard, or at a new cluster port, is recorded in the root with the pin of its first join |
| root leader | sweep, every 250 ms | transitions to `suspect` and `down` go to `on_transition` |
| root leader | a root version above the applied one | the root's members and retired nodes applied, as any node applies a fetched directory |
| any with a state directory | start | the saved retired nodes are removed from its own pins before the transport serves, not served on; a damaged `removed` or `admission` stops the start (exit 78) naming the file, read when the Node is built: before it binds, admits or serves |
| root leader | tick, its own entry missing or at another cluster port | records itself, as it records a node it hears |
| any | a multicast seed announced | `dial()` as for a `--seed`; the node found becomes the contact when there is none |

### Whom a node asks

A node that does not lead the root asks one node at a time: the leader it knows (`leader L`), else
a contact (`contact C`), else the seeds (`nobody`). The leader it knows moves only on evidence: an
answer, a miss, its own replica's leader, or this node's replica ceasing to lead. Every state leaves
by an event at this node, never by waiting for the asked node to change its mind: a node asked
forever that keeps answering "no leader" is no way to one. Next member: the next other member in
the directory after the given node; before the directory names one, the next node a seed's dial
reached.

| Event | `leading` | `leader L` | `contact C` | `nobody` |
|---|---|---|---|---|
| tick | records and admits itself; no keepalive | keepalive to L | keepalive to C | members and seeds by turns, members first: the next member after the last one asked becomes the contact and is asked; on the other turn the next seed (`--seed`, or `dial()` for a multicast one) is dialed, authenticated against the pins, a refusal reported (`on_refused`). With no member, the seeds every tick; with no seed, the members |
| answer from X naming X | | leader X, heard: named in this node's answers; counts for standing | leader X, heard | |
| answer from X naming Y, another node | | leader Y, asked at once; not named in this node's answers until Y answers it as the leader | leader Y, asked at once; not named until Y answers | |
| answer from X naming none or this node | | X is L, which no longer leads (stepped down, removed): no leader; the next member after L is the contact, asked at once | the next member after X is the contact; with none, `nobody` | |
| miss from X | | no leader; the next member after L is the contact, asked at once (at most two hurried asks a tick); with none, `nobody`, the seeds dialed | the next member after C, asked at once; with none, `nobody`, the seeds dialed | |
| its replica names a new leader R (adopted once per change) | | leader R | leader R | leader R |
| its replica stops leading | no leader: `nobody`, whose tick row runs in the same tick | | | |
| a seed's dial reaches N | | | | contact N, asked at once |

"Asked at once" is a hurried ask, whichever row asks it: at most two a tick across every row
(`hurry`, the one place that sends them), later ones wait for the next tick, so nodes whose stale
views name each other cost at most three keepalives a tick.

`nobody` is reachable with members known: a replica that stops leading (a leader removed from the
root keeps its directory and may have no seed), and an answer naming none from the only other
member. So its tick asks the members before the seeds, never the seeds alone; two nodes that found
each other first still reach the seeds on every other tick.

What a keepalive answers, as the leader's name, only on that leader's own evidence: `leading`, this
node; else its replica's leader; else the leader it knows once that leader answered this node as the
leader; else none. A leader learned by redirect is asked, never echoed before it answers, so two
members never hand a stale leader back and forth; a node whose replica stops leading names none at
once, not at its next tick. Tests: `cluster_node_leader_none` (a leader that answers
naming none is left), `cluster_node_leaders_crossed` (two nodes naming each other: hurried asks
bounded, the real leader followed), `cluster_server_root_leave_early` (a leader removed from the
root finds the new one before the sweep counts it down).

A directory member carries its pin (M5), so a node pins each member from the directory before it
ever connects to it: a re-keyed certificate for a listed node is refused `repinned` even by a node
that never met it. A refused seed is named by the dialer's view (`cluster`, `unpinned`,
`repinned`, `removed`, `own`, `another`, `unverified`, `tls`, `unreachable`, `unresolved`,
`timeout`) and counted by the refusing node's `NodePins::refused`. Every node answers `keepalive`
and `directory` from what it applied, so any member names the leader and the members it knows.

The `Root` interface is the root group's side: the leader, its version and members, and the record
command. `tests/cluster/test_node.cc` runs it as a fake that commits each record at once.

## The root's records

`RootRecords` implements `Root` over `strata::placement`'s node records in the root group, which the
node's `Groups` hosts (below): its journal is the node's one journal host for transport groups, at
`.xapiand/groups`, and
its records' index is under `records/` of the root's directory. A node record holds the keepalive's name, its
addresses (the cluster port, then the HTTP port when it has one: strata refuses an empty address) and its pin; the directory record's strata version,
which every node record write bumps, is the directory's version. Members are the nodes not
`retired`.

| Event | What happens |
|---|---|
| `open()` | once the loops and `Groups` run, before the cluster port serves: the group recovers what its journal holds and elects itself; the transport stores it and serves its installs; the records are read once, so the first tick answers from them |
| `record(node)` | prepared at the leader through `strata::group::writer` from the records plus its own pending commands: a new node at its own id, the directory's counter moved past it, with a zero load record; a known one updated in place; a retired one refused; an unchanged one skipped. A full log takes a checkpoint and one more try |
| every 250 ms, and after a record | the leader the Driver knows, and at the leader the records once applied (`read_applied`), copied to the home loop; a copy never goes back to an older version. At the leader the read also takes the nodes its checkpoint is being installed at (`installs_needed`); each change of that set is logged (`cluster: root install under way to node N`, then `no root install under way`) |
| `close()` | while the loops run: the refresh timer goes on the home loop, where each call still in the group answers its fallback (a join's admission answers unavailable, so the join service's hook returns and the transport drains), the group closes, then the transport forgets it, then its index. A closing group never waits on a peer (strata f7b035b4): its checkpoints repeat until one covers the commit index, and one consensus refuses behind a learner's install flight (`Busy`) ends them, the row closing uncovered; the log stays in the journal and the reopen replays it. The close takes the stop's deadline (`close(deadline)`): at an open node's quiesce it is the process stop's bound less the HTTP stop's two graces (src/manager.cc, 5 s of the 35 s, shared with the control drain; Stop 1 sizes the graces from what is left), 250 ms at least. A closed node's own root closes at unbind with no deadline: it serves no cluster port, so no learner's flight holds it, and its checkpoint's own I/O (about 0.5 s on APFS) must not be cut by a stop deadline already spent. The deadline bounds the home step and the group's own close: one not done by then leaves the group on its loop, unclosed and never destroyed, its journal holding everything committed: the close answers false, the stop logs `The cluster's root close did not end by the stop's deadline`, unbinds nothing and exits as an abandoned stop (75) (tests/cluster/test_cluster_node.cc close_home_late). A learner's held install flight no longer reaches it: the leader exits 0 at once and the next leader installs the learner (tests/cluster/test_root_close.py) |

Root's calls answer from that copy on the home loop, so a tick never waits on the group.

## This node's own liveness

Each node judges itself as the leader's table judges it: `up` while it leads the root or the root
leader answered a keepalive within `suspect_after` intervals, `suspect` past that, `down` past
`down_after`, judged at every tick and sweep (250 ms), so a node cut off from the root leader knows it within 2 s.
Only the leader's answer counts: every member answers keepalives, and one naming a dead leader is
no proof of the cluster. Changes go to `on_standing`.

## The node

`cluster::Node` (`src/cluster/node.*`) is what the server runs, on the loops of the manager's
`Groups` (below): the transport on the cluster port with only its own pin (the cluster CA admits
the rest), the shard RPC, `Membership`, and on the node holding the root, `RootRecords`. The
`Groups` outlives it. A founder's closed Node serves no cluster port; its first token opens the port in place
(`Server::open_port` calls `Node::listen`), and every group, the root included, runs on.

| Step | `start()` | `stop()` |
|---|---|---|
| 1 | the transport on `Groups`' loops, bound to it (every hosted group stored in it); the RPC and membership's handlers | membership stops on the home loop, and the multicast seeds, which then drain |
| 2 | the root's records open, opening `Groups`' host if the node holds a replica | the root closes, on the loops |
| 3 | the cluster port served | the transport stops, drains on every loop and unbinds |
| 4 | the root's refresh, membership, then multicast | one step on each loop, then the RPC and the transport go; the loops run on |

Multicast is consensus's `Seeds` (its `docs/mechanisms/seeds.md`) on the home loop, announcing the
service `xapiand` at the cluster port and seeding the same: each announced seed is dialed by
`Membership::dial` over TLS and answered `joined` or `failed`, so a forged announcement costs a dial
per backoff and adds no member. An announcement of another cluster is dropped by its cluster id.

## The server

`src/cluster/server.h` is the server's one seam: std types only, so no consensus, asio or msgpack
header reaches `src/manager.cc`, and the cluster libraries keep their own msgpack definitions
(`src/cluster/CMakeLists.txt`). Its state directory is `.xapiand/cluster` of the data directory,
made `0700`: `node.key`, `node.pem`, `ca.pem`, a founder's `ca.key`, the `open` marker and the local
socket `control.sock`. `resolve_identity` (`src/cluster/identity.h`) reads it by the design's table:

| The state directory holds | Without a token | With `--token` or `XAPIAND_TOKEN` |
|---|---|---|
| nothing | founds a cluster of one (`found_cluster`), logged as a warning naming the id | joins through `--seed`, waiting 100 ms doubling to 5 s and logging `waiting on cluster <id>` each round; never founds |
| a key and no certificate | refused: `token` | joins with the saved key: the same node |
| an identity of the token's cluster | runs | runs, ignoring the token |
| an identity of another cluster | runs | refused: `cluster`, naming both ids |

A node's name is its own in the cluster (v0.4.0's rule, compared without case; a retired node's name is free, so a wiped node gets its name back through `xapiand node remove ID`). The root
refuses a join whose `--name` another live node holds, as `refused: name` before the token is spent, so the same token joins
a node under a free name. A node started without `--name` draws a generated name, and a join the cluster refuses for it draws
another (up to 16 times, `ServerOptions::rename`); a given name ends the start as `cluster: refused: name (...)`, exit 78, and
the directory keeps no name (`.xapiand/node` is removed) for the next start's `--name`.

A join refusal ends the start (`EX_CONFIG`) as `the token is refused: <name>`, the name one of
`malformed`, `version`, `token`, `expired`, `revoked`, `used`, `ca` (the member's CA is not the
token's pin; the secret never went out) or `cluster`. No message, log line or listing holds a token
or its secret: tokens are printed only by `token create`, and the root keeps each secret's SHA-256.

A founder keeps its cluster port closed (HTTP alone, no UDP socket) until its first `token create`:
it runs a closed node, which binds no port, announces nothing and holds the root as its lone voter,
so its indexes are recorded like any node's (distributed-search.md, "Patterns from the root"). The
first `token create` writes `open`, replaces the closed node with one that binds the port and
announces on the same root replica, and mints; every start after opens it too. A joined node always opens it. Node 1 holds the root group in `.xapiand/root`,
as the founder's id does until tokens place the root's replicas.

| Option | What it gives the node |
|---|---|
| `--token`, `XAPIAND_TOKEN` | the join of an empty state directory; ignored by a member of its cluster |
| `--cluster-port` | the cluster port, 9880 by default, bound on `--bind-address` or the node's detected address, which is also the address it reports |
| `--seed HOST[:PORT]` | a seed, repeatable; the port defaults to 9880 |
| `--no-multicast` | no announcements and no announced seeds |

`XapiandManager::run` starts it on the main thread before the node is set up, so the cluster port
listens before the HTTP one; a refusal or a port that fails ends the start with `EX_CONFIG`, and a
signal ends a join's wait at its next round. `join()` stops it first, before the HTTP side drains,
so no keepalive or announcement leaves a stopping node. Liveness transitions, refusals and each
directory applied are logged (`cluster: node 3 suspect -> down`, `cluster: directory version 3, 3
members`).

The HTTP port is claimed before the node is set up: a bind without `SO_REUSEPORT`, held until the
reactors bind it, so a port another process listens on ends the start (`EX_UNAVAILABLE`, naming it)
instead of being shared by the reactors' `SO_REUSEPORT` on Linux; with no `--port`, the next of ten
ports is tried (`cluster_process` `http_port_taken`). The cluster port's acceptor binds without
`SO_REUSEPORT`, so a taken one already fails the start.

`GET /` (and `:info`) lists the directory as `nodes`: each member's id, name, cluster port,
whether it leads the root, as this node knows, and its role in the root (`root`: `voter`, `learner`
or `witness`; absent for a node holding no replica) as the applied directory's root list records it. The name is its keepalive's, which its node record
holds; the `directory` answer carries it. The HTTP side never waits on a cluster loop: the server
hands each new view to `ServerOptions::on_members` on the home loop, and the manager keeps the last
one in an atomic shared pointer that `node_obj` reads.

| Event (home loop unless named) | `nodes` reads |
|---|---|
| a founder starts with its port closed (constructor, main thread) | this node alone, leading, with no cluster port |
| a directory applied (`on_directory`) | its members, the leader flag on the root leader this node knows |
| the root leader this node knows moves (`Membership::on_leader`, 0 for none) | the same members, the flag moved or on none |
| the server stops | the last view, until the process exits |

## The local socket

The membership routes are served only on `control.sock` (`src/cluster/control.h`), never on HTTP,
where a local proxy would forward remote requests from loopback; on HTTP they answer 404. One
HTTP/1.1 request per connection, at most 4,096 bytes, on a thread of its own:

| Route | `xapiand` command | Answer |
|---|---|---|
| `POST /:cluster/tokens?ttl=D&uses=N` | `token create [--ttl D\|never] [--uses N]` | opens a closed founder, mints at the root leader, prints the token and `XAPIAND_TOKEN=... xapiand --seed HOST:PORT` |
| `GET /:cluster/tokens` | `token list` | id, state, expiry, uses left; never a secret |
| `DELETE /:cluster/tokens/ID` | `token revoke ID` | revoked, or 404 for no such token |

A non-local caller is refused three ways: the socket is a Unix socket, so nothing off the host
reaches it; it is mode `0600` inside a `0700` directory, so another user cannot connect; and each
connection's peer credentials (`SO_PEERCRED` on Linux, `getpeereid` elsewhere) must be the server's
effective uid, or it answers 403 before any route runs. A node that does not lead the root group
answers 503 naming the leader. The command `chdir`s into the state directory and connects by the
relative name, so the socket's path fits `sun_path` wherever the data lives.

## Admission: three steps per boot

Each process start is a boot with a random id. Its directory holds the admission number it last
saved. The root's node record holds the confirmed number (`record`), a pending offer and the boot
the offer was made to, and the admitted boot. `admit(node, next, boot, number)` is one root
command:

| Presented number | Answer | Record change |
|---|---|---|
| below `record` | `stale` | none |
| the pending offer, by the boot it was made to | `admitted` | `record` = number, the boot admitted, the offer cleared |
| anything else | `offer` | a fresh offer above the record, the number and every number issued, to this boot |

The node saves an offer before it presents it, and opens groups only once admitted. Only the boot
an offer was made to completes it, so a copy of a directory that saved an offer gets its own offer,
and whichever confirms first makes the other's number fall below the record. Every directory older
than the last confirm is therefore `stale`. A running boot refreshes hourly with the same two
steps.

A number above the record means the record lags the node, as after a root salvage that lost a
refresh or the join (review F17); it gets an offer like any other number and the node is
re-admitted with its data. The largest `uint64` has no offer above it and is `stale`; the root's
counter never issues it.

While the root has no leader, a root voter answers another voter against its own copy of that
voter's record (`cold_check`): `stale` below it, `accepted` at the record or the pending offer, and
`wait` above it, since the copy may lag and only a leader decides.

The unit test `histories` runs the model's random histories (`m7_admission.py` `explore()`, without
salvages): 4,000 histories of 40 steps of starts, refreshes and kills at each step, and copies. It
checks that no directory is admitted after another confirmed since the two diverged, and that the
last directory to confirm is never locked out.

### Wiring the admission

The pure steps above (`membership_admission.*`) and the table's `duplicate` (below) are built; this
is how a running node uses them. The node record's `attributes` hold `AdmissionRecord` (four
`u64`: record, offered, offer boot, admitted boot); the cluster record holds `next`. The state
directory holds `admission`, the number this directory last saved (replaced by rename, synced).

A boot's states, at the node:

| State | Keepalives | Groups | Hellos carry |
|---|---|---|---|
| `starting`: identity loaded, leader unknown | sent, marked unadmitted | none | boot, directory 0 |
| `presenting n`: the saved number sent by `admit` | as above | none | boot, directory 0 |
| `offered o`: `o` saved, then presented | as above | none | boot, directory 0 |
| `admitted` | sent as admitted | opened | boot, the directory version that admitted it |
| `refused duplicate`, retrying | as above | none | boot, directory 0 |
| exited `duplicate`, `stale` | none | none | none |

Events and what each does:

| Event | Node | Root leader (one command unless said) | What a lookup answers after |
|---|---|---|---|
| start | `starting`; dials seeds, finds the leader | nothing | the leader's table keeps the admitted boot's entry |
| `admit(node, boot, n)` | waits | reads the record; on the home loop, `duplicate(node, record.boot, boot, now)` refuses with no commit; else commits `admit()` if the record's boot is still the one checked (else asks again) | `offer o`, `admitted r`, `stale` or `duplicate` |
| answer `offer o` | saves `o` on the node's writer thread (no file write runs on a loop), sending no keepalive meanwhile, then presents it | the offer and its boot recorded, `next` bumped | the record unchanged; a copy presenting the old `n` gets its own offer |
| answer `admitted r` | opens groups; hellos carry the boot and the version | `record` = r, `boot` = this boot, the offer cleared, directory version bumped | `duplicate` for any other boot while this one is heard within 2 s |
| answer `stale` | exits `stale`, naming what to do, at once: nothing was opened, so no serving teardown | nothing | unchanged |
| answer `duplicate` | retries for 2.5 s from the first answer of one leader's election (the answer names the leader's election; another leader or election starts the clock again, as its 2 s window does), then exits `duplicate` (at once before serving; after, C1, through the full stop) | nothing | unchanged |
| keepalive from the admitted boot | | `heard(node, boot)` | the window restarts |
| keepalive from an unadmitted boot | | answered (the leader's address and version), never `heard`: a copy cannot replace the original's entry | unchanged |
| kill (any state) | gone | nothing; silence counts | the window closes 2 s after the last keepalive, then the next start is admitted |
| clean stop | `release(node, boot)` before the transport stops | clears `boot` when it is this boot | the next start is never `duplicate` |
| root leader change | at the first missed keepalive asks the next member at once (500 ms deadlines, at most two such asks a tick); a root replica's new leader is adopted once, and answers name it; with no member left, the seeds again | a new table, every admitted boot counted heard at the election | `duplicate` for 2 s from the election |
| hourly refresh | `admit` with the saved number again | as `admit` | a backup older than one refresh is `stale` |
| hello from a peer | | each end's `check_boot`: refuses a peer boot other than the admitted one in the directory it holds; a hello newer than that directory passes and starts a fetch | `duplicate` to the dialer |

The hello check (`check_hello`, the transport's `check_boot` at both ends, answered on the home
loop): the directory's members carry their admitted boot, and a hello carries its boot and the
directory version that holds its admission (0 until the node applies one that does). At the root
leader, another boot than the record's is refused `duplicate` (code 1) while the record's boot is
heard within the window, or at once when the hello claims an admission (C1); else an unadmitted boot
passes and presents. At a member, unadmitted hellos pass (a restart finds the leader through any
member); an admitted one whose version is newer than the member's passes and starts a fetch (a
newcomer dials members newer than itself; a refusal would cut the link it fetches over), and
otherwise its boot must be the directory's. A replaced boot that reaches a member still behind is
ended by the leader's answer to its next keepalive (C1). Only `duplicate` reaches the dialer's
admission; a refusal without a code is the tie-break, which keeps an
established link, so a cut-off original's link holds its slot until the transport's `dead_after`
(5 s) ends it.

Not in this wiring: a clean stop's `release` (a restart within 2 s of a clean stop waits out the
window as a killed one does); re-admission after a root salvage needs salvage (M9). Root voters
checking each other while the root has no leader (`cold`) is in "Root replicas" below.

## Leaving and removal (M6)

A node's record moves `active` -> `leaving` -> `retired`, and `retired` is final: the record stays,
so its id is never reused and its pin is refused everywhere. Every change is one root command at
the root leader; a node asks it by the `departure` method (its own leave, retire and state; any
node's removal), answered `not_leader` elsewhere and followed once.

| Event | Root leader (one command) | The node | What a lookup answers after |
|---|---|---|---|
| `node leave` on it | refused `root` when it holds the root group's only replica; refused naming every index whose `rf` (`number_of_replicas` + 1) exceeds the active nodes left, counting none leaving, retired or down (the leader's table); else marks it `leaving` (strata's `drain`). The check reads the view with the commands still pending, so two leaves see each other | drives its leave: asks its state every interval | `leaving` (or `drained` once its load holds no group); placement skips it |
| the drain | repair moves its members and leaderships off (the group binding, B4) | waits | `drained` once its load is 0 |
| `drained`, seen by the node | | saves the `retired` marker (synced, on the writer thread), then asks `retire` once | |
| `retire` from a drained node | marks it `retired`: the directory drops it, every node removes its pin and closes its links (M5) | answers the `node leave` caller, stops, deletes the data directory but the marker, exits 0 | `retired`; joins by its key refused `retired` |
| a leaving, drained node `down` | retires it (each interval at the leader), as above | gone; its marker is saved or it is still leaving | as above |
| kill while `leaving` | nothing; the drain goes on | on restart, admitted as any boot, asks its state and drives the leave again | `leaving` |
| `node remove N` (any node) | refused `root` for the root's node, `up` for a node not `down` unless `--force`; else marks it `retired` with what it holds (lost until repaired or salvaged) | | as `retire` |
| restart of a retired directory | | `retired` marker: exits `retired`, token or not, until emptied by hand | |
| join by a retired node's key | refused `retired` before any token check | | |

Not in this wiring: moving members and leaderships off a leaving node (the repair binding over
running groups, B4); handing off a root replica and the CA key (A10's root replicas: until then the
root's node is refused `root`); `node leave --cancel`; a removed node that still runs learning it
(its handshakes fail its pin; M7's join exchange by key answers `retired`, but no node asks it yet).

## Root replicas (A10, D151, D5)

Design passed the lead's check (B24); the binding, repair, root timing, `peers` and the `ca.key`
deletion and `cold` are built. The root is a `strata::group` like any shard:
its voters are 1 while fewer than 3 nodes are active, 3 from 3 and 5 from 5 (D5), chosen by
strata's repair at the root leader (`plan(nullptr, voters, ...)`, as for a shard with no record).
No node is special: a node is a root member because the root's configuration names it, and it
reopens the root at start because its state holds `.xapiand/root`, never because it founded.

One journal host, `cluster::Groups` (`src/cluster/groups.*`), owned by the manager, hosts every
strata group that rides the transport: the root now, shard groups with B4
(docs/design/shard-group-host.md). It owns the group loops (one by default, threads `JL`) and one
bulk loop (thread `JB`), and binds to whichever
Node's transport runs on them (`bind` stores every hosted group in it; `unbind` drops sends and the
gates until the next). The root is group 2^64 − 1, past every id placement's counter gives a shard
group (D2). A data directory whose host holds the root at group 1 with its records, a layout no
release wrote, is refused before any group opens (`LayoutRefused`, exit 65, naming DUMP and
RESTORE): the root's open finds records with state and no row for its id (strata's fence) while
the host holds group 1. The bulk loop carries no group: consensus runs each peer's Bulk
connection there, with its RPC calls (shard RPC, membership's calls) and the install fetches it
serves and asks, so a send the kernel holds on Bulk never delays a group's heartbeats. Per group
loop a `strata::group::loop`
on that loop's scheduler, whose Driver serves the groups the transport and the journal host place
on that loop (both by the group id's slot); one journal host for every group, at
`.xapiand/groups`, the root's and every shard group's (`docs/mechanisms/shard-groups.md`, "The
group host"), synced per `--full-flush-ordering` (D177), its IO off the loops (consensus's
`AsioCompletionDriver` over the platform's completion queue); one chore thread for the root's
apply, captures and checkpoints, and two for shard groups. `open_of` answers the open
a hosted group was stored with, `member_of` the member its Driver's membership names. A Send goes
to the node its membership names for the peer incarnation, else the node whose authenticated
frames came from that incarnation (a joiner's leader); deliveries go to `Driver::receive`, transfer
frames to `Driver::transfer`; installs fetch on the lane as `<group>:<name>`, served by the group's
`serve` under one mutex, so `forget` waits for a read in flight. `store` and `forget` per group, on
its loop. The journal host opens off the loops once the boot is a member (admitted, or listed by the
directory without M7's admission; `Groups::open` on the Node's writer thread), or at the first hosted
group (`loop_of` or `chore`) if that comes first; never at start: its open recovers the turn logs
and preallocates their segments (64 MiB of zeros each, flushed; 1.4 to 2.5 s on a loaded host), and
a boot that hosts nothing yet (a joiner, a copy being refused) must reach its first hello without it
(M7's "nothing opened before admission"). Opened ahead, it is off a learner's path: a root learner
on a loaded host opened in 2.5 to 3.4 s with the host's open in it (B42). A node holding a root replica opens it at start, before
the port serves. `RootRecords` keeps its records and commands and has no loop thread or journal host of
its own.

Repair and roles (built): every node that hosts groups has a `RootRecords`; it holds a replica while
`.xapiand/root/incarnation` names one. The founder's is incarnation 1, the lone voter of a fixed
configuration; any other opens as a joiner (no voters, `local` its incarnation). Each refresh at the
leader runs one repair pass: the root's members are recorded in the cluster record (`root`, by
incarnation) whenever they differ from the configuration, which bumps the directory version; else
one step of `plan(nullptr, root_voters(usable), report, nodes_of(view, liveness, now))` runs
(`change_membership` or `transfer_leadership`). The keepalive table gives the liveness: down nodes
by when last heard, and none known up until three intervals past the election. The directory
answer carries the recorded `root` list; a node named in it with no replica opens one on the writer
thread, and a node holding one it is not named by drops it there (close, forget, journal rows
deleted, then the directory, incarnation first). `leader()` is the leader's node, mapped through
the membership. A leave or remove is refused `root` only for a cluster of one, and a leaving node
is drained only once the recorded root no longer names it.

A node's root role, as the root's configuration and its state directory hold it:

| Role | `.xapiand/root` | At start | Votes | Holds the CA key |
|---|---|---|---|---|
| none | absent | opens no root group | no | no |
| learner | present (catching up) | reopens it, as a joiner until promoted | no | as its records reach it |
| voter | present | reopens it and recovers; elects with the others | yes | yes (the cluster record) |
| removed | deleted once the removal applied here | opens none | no | no |

Events, at the root leader unless said; "lookup" is what `directory` and `keepalive` answer after:

| Event | What changes (and what it bumps) | What is watched next | Lookup |
|---|---|---|---|
| repair pass, each interval at the leader | one step from `plan(nullptr, voters(active), report, table)`: a learner added on the active node with the fewest groups, a learner promoted beside the member it replaces, a member removed, or leadership moved; a membership change bumps the root's configuration epoch | the step's commit, then the next pass | the directory's `root` list: each member's node and role |
| a node finds itself named learner and holds no `.xapiand/root` | creates the directory and the group as a joiner; catches up from the log or installs from the leader's bundle | its applied index in the leader's report | unchanged until promoted |
| removal of this node applied here | closes the root group, then deletes `.xapiand/root` on the writer thread | nothing | `root` without it |
| start with `.xapiand/root` | opens the group (recover) before admission, as the authority admission needs | an election | its role from the recovered configuration |
| cold start, no leader | voters exchange root frames only with a peer whose boot this voter accepted by `cold_check` on its own copy (the peer's saved admission number and boot, sent by a `cold` request each keepalive interval before the sender's admission or while no root leader answers it, until the peer accepts it): `stale` below the record, accepted at it or the pending offer, `wait` above. A follower answers from its own applied copy only while no root leader answered it within the suspect window (consensus keeps a dead leader's id until an election succeeds, and a closed record reopens naming it, so the replica's own leader is no evidence), the copy read on the chore once asked and once applied reaches what it knows committed; the leader answers from its records, `wait` while another admitted boot of the node is heard. A `stale` answer ends the boot. A majority of copies accepts every voter, elects, and the leader admits every voter by the three steps before serving | the election | no leader until one is elected; members answer `leader 0` |
| the leader's host dies | the voters elect within the election timeout (root timing: heartbeat 50 ms, election 250 to 500 ms); the new leader counts every admitted boot heard at its election (M7, built) | keepalives: each node asks the next member at each missed keepalive (built) | the new leader within 1.5 s |
| `node leave` on a root member | the size check refuses `root` only when no other active node remains; else `drain` as today, and the pass replaces its root membership like a shard's, moving leadership off first when it leads | `drained` waits for load 0 and no root role | `leaving`, then `root` without it |
| `node remove N`, or N down past `replace_after` | the pass replaces N's root membership (refused `root` only for a cluster of one) | the replacement's install | `root` without N |
| founding | `ca.key` stays the founder's file until the cluster record holds the CA (`found` committed, or the record already holds the same CA at a restart), then it is deleted on the writer thread and the directory synced (`Joins::on_founded`, `erase_ca_key`); from then the key is in the root's records alone, on every root member. The founder leads when it commits: no node joins before the record holds the CA | nothing | unchanged |
| a token join at any member | relayed to the root leader (built); the joiner gets the next id | its admission | the new member |
| a directory applied | the members' cluster addresses saved to `peers` in the state directory (writer thread), dialed as seeds at the next start besides `--seed` | nothing | unchanged |

The root gate (M7, on with an admission, `Groups::gate`): a node holding a root replica takes a
peer's root frames and transfers only while that peer's boot, as its last hello carried it, is the
boot a `cold` answer here accepted, or the boot the applied directory admitted (`RootGate`,
membership_admission.h). The last hello per peer wins: when another boot dials, the transport's last
`check_boot` call per peer names the boot that links (consensus c4d1833), so the gate follows it
(test `cluster_membership_gate`). A boot's own
replica opens before admission (it is the authority admission needs), so this is what keeps a
stale copy of a voter, or a copy of a running one, out of the root's elections and commits: its
number is below the record in the copies that hold it (`stale`), and its boot is in no directory.
A warm restart beside a leader is admitted by it (keepalives ride no root frames) and passes by
the directory; a restart that leaves the leader without a quorum ends its term (CheckQuorum), and
the copies answer `cold` again.

| Event, at a node holding a root replica | What changes | Frames from the peer |
|---|---|---|
| a peer's hello (the transport's `check_boot`) | the peer's boot recorded | pass if that boot was accepted cold or is admitted in the directory; else dropped |
| a `cold` request answered `accepted` here | the peer's accepted boot | pass while its hello's boot is that one |
| a directory applied | the admitted boots | each peer re-judged |
| a peer restarts (a new boot's hello) | | dropped until the new boot is accepted or admitted |
| before admission, or no root leader answers | its `cold` to each peer that has not accepted it, each interval; a follower's answers from its own applied copy | |

A10's run, by this table: five nodes, the root on all five; all stop; node 1's directory is
emptied; all five start with one live token. Nodes 2 to 5 reopen the root from `.xapiand/root`,
accept each other by `cold_check`, elect (4 of 5), admit each other and serve; node 1's empty
directory joins with the token through whichever member answers first, as node 6; id 1 stays a
down root voter until `replace_after` or `node remove 1`.

Proofs planned, one test and one mutant per claim:

| Claim | Test | Mutant that fails it |
|---|---|---|
| the root grows to 3 and 5 voters as nodes join, and back when they leave | `cluster_server_root_grow` (in process, 5 nodes): the configuration after each join and leave | `voters-fixed-1` |
| a learner catches up and holds the records | the same: every member votes and applies what the leader applied | `learner-unopened` |
| no node is special (A10) | `cluster_process` `founder_emptied` (built) as above: four serve, the emptied directory is node 6, a write of the root (token create) commits | `founder-root-only` (only the founder's replica reopens at start) |
| a killed root leader's host restarts and is admitted again | `cluster_process` `leader_restart`: three rounds, each killing the leader's host | `leader-follow-reverted` (the leader its replica names is re-adopted forever, the seeds never dialed) |
| members find a restart from their state | `cluster_process` `peers` (built): three nodes, all stop, nodes 2 and 3 restart with `--seed` naming node 1 alone, down; they elect and serve | `peers-undialed` |
| a cold start admits every voter with one copy behind (B15), and a voter's backup older than its last admission never votes | `cluster_process` `cold_lagging` (built): node2 down while node3 restarts under a new number; node3's earlier backup beside node1 alone exits `stale` and no leader answers `token list`; then node2 and node3, then node1, cold: all admitted | `cold-any-number` (the copy accepts any number), `cold-stale-above` (above the record answers `stale`) |
| a hot copy exits `duplicate` within 3 s across 20 root leader changes (B15) | `cluster_process` `leader_changes`: each round kills the leader's host, starts a copy | `election-forgets-heard` |
| a root member's leave hands its root role off (B21) | `cluster_server_root_leave`: the leaving voter (the leader) is replaced, then retired | `leave-keeps-root` |
| concurrent leaves see each other (A12's guard over a root committing over the network) | `cluster_server_departure_voters`: 20 rounds of 5 leaves at the leader of three voters, exactly 2 pass | `check-then-mark` (`committed-view` passes: each prepare waits for a read index that already covers the previous leave's commit, so the pending list is empty in practice; it stays for a read index that does not) |
| the CA key is on root members alone | `cluster_process` `founder_emptied` (built): a byte scan of every state directory for a base64 line of the key | `ca-key-kept` |

The root's 50 ms heartbeat is one group's, the root's, once per cluster: no index or shard adds
a heartbeat to it, so its cost does not grow with indexes.

Not in this design: re-admission after a root salvage (B15's last clause, with A13), and the
shard groups' use of `Groups` (B4).

## Liveness: the keepalive table

Every node sends a `keepalive` to the root leader every 500 ms. The leader's `LivenessTable` keeps,
per node, the boot it last heard and when. A sweep judges each node by its silence: `suspect` after
two intervals (1 s), `down` after three (1.5 s), and returns only the transitions, which are what is
logged. A keepalive from a suspect or down node returns its transition back to `up`; a new boot (a
restart) replaces the entry. A new leader builds its table at its election and counts every
directory node's silence from then, so an election marks nobody down before 1.5 s. With sweeps
every 250 ms, a killed node is logged `down` within 2 s of its last keepalive (A4).

The same table answers M7's `duplicate`: another boot of a node is refused while the node's
admitted boot was heard within 2 s. A boot the table never heard counts as heard at the election,
so a new leader refuses copies for 2 s before it can know the original is gone. The admitted boot
comes from the directory, the last-heard time from the table; a clean stop clears the admitted
boot, so the next start is never `duplicate`.

The table is linear in nodes at the leader (cluster-release section 10) and owned by one loop.

## Joining with a token

A node's identity is three files in its state directory, as consensus's `Joined::save` writes
them: `node.key` (0600), `ca.pem` and `node.pem`, whose URI names
`spiffe://<cluster id>/xapiand/node/<id>` (`src/cluster/identity.*`). `load_identity` reads them;
the certificate alone names the node and the cluster.

- **Founding** (`found_cluster`): consensus's founding API (`consensus/transport/founding.h`): a
  random 16-byte cluster id (`fresh_identity`), a P-256 CA for ten years (`found_ca`), and node 1's
  key and certificate for a year, signed as the `Issuer` signs a join's (`found_node`). The CA
  key is saved as `ca.key` (0600) and handed to the node as `NodeOptions::founding`; once the root
  leads, `Joins` writes it into the cluster record (`RootRecords::found`, a no-op once a CA is held).
- **The cluster record** (`src/cluster/tokens.*`): the root directory record's `attributes` hold the
  name, the CA certificate and key, and the tokens: id, the secret's SHA-256, expiry, uses left,
  revoked, and when it died. At most 1,024 are kept; dead ones go a day after they died, at a mint.
- **A token** is consensus's version 2 text: the cluster id, the CA key's pin and a 32-byte secret.
  `Node::mint_token` at the root leader adds one (`RootRecords::mint`) and answers its id and text;
  the root keeps the digest. `Node::revoke_token` revokes one by id (`RootRecords::revoke`).
- **A join** (`join_cluster`): the joiner saves `node.key` before its first request, then runs
  consensus's DTJN0002 exchange with each seed in turn, 100 ms doubling to 5 s between rounds.
  Every member serves joins on its cluster port (`HostTransportOptions::join` to `Joins::request`):
  the root leader answers with an `Issuer` over the record's CA, any other member relays the request
  by the `join` method (0x5853000A), following one `not_leader` redirect.
- **Admission** (`RootRecords::admit`, one root command): a node whose record holds the request's
  key pin answers itself and spends no use (a retry after a lost answer or a crash); otherwise the
  token is checked (`token`, `expired`, `revoked`, `used`), one use spent, and the key takes the
  directory's next id (at least 2: node 1 is the founder's) with its pin recorded.

- **The join pool** (`cluster::join_limits()`, `NodeOptions::joins`, consensus's `JoinService`):
  joiners have no certificate, so their connections leave the handshakes' pool at their first
  byte, the join magic's, for a pool of their own. At most 64 are served at once and 8 from one
  address; past either a joiner is closed at once, and no slot is evicted, so a flood from one
  address cannot push out others. Each address has a bucket of 10 refilled at 10 a second; a
  joiner taken past it waits `-tokens / 10` seconds before its magic is read, holding its slot. A
  slot whose request has not arrived 10 s after its accept is closed (`cut`), and the answer gets
  10 s more.

| Joiner's directory | Token | What happens |
|---|---|---|
| `node.pem` present | ignored | runs as its node |
| `node.key` alone | needed | joins with that key: the same node if its pin was recorded |
| empty | needed | saves a fresh key, then joins |
| empty | none | founds a cluster of one |

A refusal reaches the joiner as consensus's `JoinRefused`: `token` for a secret no token has,
`refused` with the reason (`expired`, `revoked`, `used`) for the rest, `malformed` or `version` for
a token that is not version 2's text. A refusal whose reason starts `unavailable: ` (`join_unavailable`:
the member knows no root leader, the leader did not answer or issue, or the admission did not commit)
is no verdict on the token: the joiner waits and asks again, as for a seed that does not answer, so a
member that just restarted and has not yet heard the root leader never turns a joiner away. Not yet: the run command's `--token`, the local socket's
`token create/list/revoke`, and carrying a cluster of one's indexes (M3).

## Tests

`tests/cluster/test_node.cc` over loopback TLS hosts, one ctest entry per case: `form` (nodes 2 and
3 seeded with node 1 alone pin and route each other from the directory), `refused` (another
cluster under the same CA, another CA, and a re-keyed certificate), `retired` (a node the root
removes is refused and its calls end on every node within three keepalive intervals and the
directory fetch's deadline: the leader's tick, the member's keepalive and fetch, one of them
retried), `down` (a killed node is logged `suspect`, then `down`, within 2 s).

`tests/cluster/test_cluster_node.cc` runs `cluster::Node`: `multicast` (three nodes with no seed form
by announcements), `forged` (another cluster's announcement naming a genuine node and this
cluster's naming another CA's node add no member; the second fails the TLS handshake, `tls`), `root` (node 1
restarted reopens its records at the version and members it stopped with, and nothing is rewritten),
`standing` (with the root leader stopped, nodes 2 and 3 are `down` within 2 s and stay `down` for 3 s
while they answer each other, and `up` again after its restart), `join` (a founder's token joins node 2,
which forms and restarts from its files; `token`, `expired`, `used`, `malformed` and `revoked`
refused by name; node 3's retry with its saved key is node 3 and spends no use), `joincap` (8
joiners held from one address and the 9th closed at once, none evicted; idle slots freed 10 s
after their accept, not before; a burst of 16 from one address delays at least every joiner past
`10 + 10 T`, T its measured length, and none of the first 10; 64 held at once and the 65th closed,
with the per-address cap lifted, and with the real caps from 8 addresses of 127/8 where the host
has them, as on Linux CI). The multicast cases skip (77) where
no interface carries multicast, except under CI.

`tests/cluster/test_cluster_process.py` runs the server binary: `single` (no cluster option: the HTTP
port alone, no UDP socket, no root directory, `GET /` lists it alone, leading) and `three` (three
processes from one seed apply a directory of three, each `GET /` lists the three by name and the same
one leader, node 1 holds the root, a killed node is logged `down` within 2 s, each stops on
SIGTERM with exit 0), `rejoin` (a joiner of a one-use token killed once it runs, its directory cut
back to the key alone, as a kill after the root's commit leaves it, comes back as the same node
with the same token, and the use stays spent). `leave` (A12: `node leave` on the root's node refused
naming the root; on a member it exits 0 holding the `retired` marker alone, the others drop it, a
restart with the token or without exits `retired`; `node remove` refuses an up node, retires a
killed one, and its restarted directory is never admitted).

`tests/cluster/test_shard_map.cc`'s `departure_*` cases run M6's root commands: the check naming
each short index and the root, counting no down node (`size`); two leaves issued together on 4
nodes at `rf = 3` (`race`); retirement only once drained, a retired key's join refused
(`retire`); removal refusing `up` and the root's node (`remove`).
