# Cluster membership

How nodes find each other, how the root leader tracks which nodes are alive, and how a node's
process start is admitted. The design is `docs/design/cluster-membership.md` (M5, M7) and
`docs/design/cluster-release.md` (D6); this note describes what `src/cluster/membership_node.*`,
`src/cluster/membership_admission.*` and `src/cluster/membership_liveness.*` do. The token join
exchange (M4) waits on consensus's additions 1 to 3; the server does not run `Membership` yet.

## Wiring: seeds, keepalives and the directory

`Membership` runs on the transport's loop 0 over the shard RPC. Every link is the transport's TLS;
there is no other listener and no plaintext mode. Trust is the cluster CA (D149): a node starts
with its own pin alone, and consensus's `ClusterCa` policy admits a certificate the CA signed whose
URI is the local certificate's prefix (`spiffe://<cluster>/xapiand/node/`) and a node id,
recording its pin at that first join.

| State of a node | Event | What changes |
|---|---|---|
| no leader, no contact | tick | dials the next seed (`--seed`, or `dial()` for a multicast one): TCP and TLS within `dial`, authenticated against the pins; the node found is admitted at the seed's address and becomes the contact; a refusal reports its reason (`on_refused`) |
| contact or leader | tick, every 500 ms | a `keepalive` to the leader, else the contact; the answer names the leader and the directory's version |
| any | answer with a newer version | a `directory` fetch from the answering node; each member's address and pin are admitted on the transport (`admit_node`), members gone are removed (`remove_node`) |
| leader known | a missed keepalive | after `suspect_after` misses, the next member in the directory is the contact; with none, the seeds again |
| root leader | a keepalive from node N | `LivenessTable::heard` for N as its certificate authenticated it, never the body; a node first heard, or at a new cluster port, is recorded in the root with the pin of its first join |
| root leader | sweep, every 250 ms | transitions to `suspect` and `down` go to `on_transition` |
| root leader | a root version above the applied one | the root's members applied, as any node applies a fetched directory |

A directory member carries its pin (M5), so a node pins each member from the directory before it
ever connects to it: a re-keyed certificate for a listed node is refused `repinned` even by a node
that never met it. A refused seed is named by the dialer's view (`cluster`, `unpinned`,
`repinned`, `removed`, `own`, `another`, `unverified`, `tls`, `unreachable`, `unresolved`,
`timeout`) and counted by the refusing node's `NodePins::refused`. Every node answers `keepalive`
and `directory` from what it applied, so any member names the leader and the members it knows.

The `Root` interface is the root group's side: the leader, its version and members, and the record
command. `tests/cluster/test_node.cc` runs it as a fake that commits each record at once; the root
group's records (`strata::placement` node records) implement it in the server.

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

## Tests

`tests/cluster/test_node.cc` over loopback TLS hosts, one ctest entry per case: `form` (nodes 2 and
3 seeded with node 1 alone pin and route each other from the directory), `refused` (another
cluster under the same CA, another CA, and a re-keyed certificate), `retired` (a node the root
removes is refused and its calls end on every node within 2 s), `down` (a killed node is logged
`suspect`, then `down`, within 2 s).
