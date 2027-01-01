# Cluster discovery: a token join's seeds from multicast

A node started with a join token and no `--seed` finds its cluster on a LAN by the members' multicast
announcements (D141: multicast is a seed source only). The announcements are hints. A seed learned this
way is asked exactly as a `--seed` is, over TLS, against the token's CA pin, so a forged or stale
announcement costs a failed attempt and never an admission.

## Where the seeds come from

`Server::Server` (`src/cluster/server.cc`) calls `resolve_identity` before `make_node`, the only path
that binds the cluster port. An empty state directory with a token joins there, in `join_cluster`
(`src/cluster/identity.cc`). Its seeds are:

1. The `--seed`s, asked in order each round: 100 ms, doubling to 5 s between rounds.
2. With multicast on (the default; `--no-multicast` turns it off), the members heard announcing the token's
   cluster: a `SeedListener` (`src/cluster/seed_listen.h`) asks each one as soon as it is heard.

A member announces its cluster port from the moment it serves it (`Node::listen`, then `Node::multicast`
in `src/cluster/node.cc`), on D141's group and port, 239.192.168.1:58880, in consensus's `DTSD0001`
datagram (`docs/mechanisms/seeds.md` at consensus's pin). The joiner reads the same datagram. Nothing
on the wire changes.

## The listener

`SeedListener` is consensus's `Seeds`, listening only. It announces no service, so it sends nothing. It
runs on an `asio::io_context` of its own, on the thread that runs `resolve_identity`, and that loop runs
only inside `listen(until)`. The joiner opens two UDP sockets, a receiver bound to the group's port and
an unused sender, and no TCP socket. The cluster port opens only after the identity is whole, after
`resolve_identity` returns, as torn-founding's order requires
(`docs/mechanisms/cluster-identity.md`). The listener is destroyed, its sockets closed and its loop
drained, when `join_cluster` returns or throws.

`Seeds` drops every datagram that is malformed, oversized, of another version, or for another cluster
id. It keeps a seed (the source address and the announced port) in a set bounded at 256 entries and 16
per address, and offers it through `on_dial` once. The joiner answers `failed(id)` for every attempt
that does not join. Seeds then offers that target again only after its backoff, 1 s doubling to 60 s,
and only if it is still announced. A forger who repeats an announcement gets one attempt per backoff
step, not one per datagram.

## The rounds

```text
ask --seeds (when due) -> ask each heard seed -> past the limit? throw -> wait until due, listening
```

Each round asks the `--seed`s when they are due, then each heard seed in the order heard. The wait
runs until the next due time and never past the join's limit. With multicast, the wait is
`listen(due)`, which returns early when a seed is heard. Without multicast, it is `sleep_until(due)`.
Each attempt is bounded by `min(10 s, the time left)`, so the join's limit holds whatever the seeds do.

What an attempt's failure does:

| Failure | A `--seed` | A heard seed |
|---|---|---|
| connect, TLS, timeout, a name that does not resolve | next round | skipped, asked again after its backoff |
| the member claims another cluster (`cluster`), or holds no pinned CA (`ca`), or sends a malformed offer | the join ends, naming it | skipped, asked again after its backoff |
| the member's answer (it proved the token's CA first): `unavailable: ...` | waits, asks again | waits, asks again after its backoff |
| the member's answer: the name is taken, with a generated name | draws another name, asks again | the same |
| the member's answer: any other refusal (`token`, `expired`, `revoked`, `used`, ...), or a certificate issued for another key | the join ends, naming it | the same |

Consensus's `join` checks the member before the secret goes out: the offer's cluster id, then the TLS
leaf chaining to an offered CA whose key pin is the token's. A refusal the member sends after that
check reads `join: refused by the member: `. For a heard seed, only that refusal, or `issued`, ends the
join. Anyone on the link can announce, but only a holder of the cluster's CA can answer for it. Each
skip is logged as `cluster: joining <id>: multicast seed skipped: <host:port>: <why>`.

## What a joiner holds before a verified join

The join key, `node.key`, is saved before the first request so that a retry is the same node. It is
made locally and holds nothing heard. The certificate and `ca.pem` are saved only from an answer
`save_joined` verifies: the certificate chains to a CA of the offer, holds the saved key, and names
the token's cluster. The announcements' addresses are kept in memory only. The `peers` file is
written later by the running node, from the applied directory (`docs/mechanisms/cluster-identity.md`).

## When nothing answers

| Start | Exits with |
|---|---|
| no `--seed`, `--no-multicast` | at once: `cluster: joining <id>: no seed to ask (no --seed, and multicast is off)` |
| no `--seed`, nothing heard within the limit | `cluster: joining <id>: no seed to ask: multicast heard no member within <limit>` |
| the same, multicast unusable (no route, no such interface, a sandbox) | the same, then ` (multicast unavailable: <step>: <error>)` |
| seeds asked, none joined within the limit | `cluster: no member of <id> answered: <the last failure>` |

Every round logs `cluster: waiting on cluster <id>: <the last failure, or "multicast heard no member
yet">`, plus the unavailability when there is one, and a stop (SIGINT, SIGTERM) ends the wait at the
next line. Seeds retries a failed setup with its backoff while the join waits, so a network that comes
up late is still heard. The limit is `ServerOptions::join_limit`, a year by default. The join waits
for its cluster to come up, as with `--seed`.

## Test switches

In a test build (`XAPIAND_CLUSTER_TEST_SWITCHES`), `multicast_options()` reads
`XAPIAND_CLUSTER_MULTICAST=ADDRESS:PORT`: the group's port, the interface to join and send on, and TTL
0. Members and joiners then announce and listen on that interface alone. `join_limit()` reads
`XAPIAND_CLUSTER_JOIN_LIMIT_MS`. A release build reads neither.

## Tests

`tests/cluster/test_token_join_multicast.py` runs the server binary on loopback, at TTL 0, on a port
the run holds:

- `join`: three members, the fourth with a token and no `--seed` joins as the cluster's node (its
  `ca.pem` is the cluster's) and serves a write that every node reads back.
- `off`: `--no-multicast` exits at once. Nothing heard exits after the 3 s limit, with the waiting
  lines. An interface no device has (192.0.2.1) exits after the limit, naming the unavailability. None
  saves a certificate.
- `forged`: a forger announces the token's cluster at a port no one serves and at another cluster's
  member, every 50 ms. The joiner asks and skips both (`join: connect`, `join: the member is another
  cluster's`), holds only `node.key` meanwhile, and asks each again only after its backoff. A member
  started afterwards is joined through, and no forged port appears in the joined node's `peers`.

A host whose loopback carries no multicast skips (77). That is a failure where `CI` or
`XAPIAND_MULTICAST_REQUIRE` is set. Consensus's own `seeds_test.cc` covers the datagram's drops and the
per-target backoff.
