# Exploration: cluster_cert_renewal_seed-rejoin fails about 1 in 50

Branch `explore/xapiand/seed-rejoin-expiry`, from master Xapiand:18100397e (no code change to
master's df3abb825, where the confirmation ran). Hunt row: "cluster_cert_renewal_seed-rejoin fails
about 1 in 50".

Two failures share the test and nothing else:

1. The check at `tests/cluster/test_cert_renewal.cc:393` (the dialing context's notAfter differs
   from `node.pem`'s): a test defect, a race with the next renewal.
2. FreeBSD run 51713171756's abort ("uncaught exception of type std::runtime_error" after 24 s):
   `Node::unbind`'s drain bound thrown out of `~Node`, a product defect whose drain hang is not
   root-caused here.

## 1. The check races the next renewal (test defect)

The test reads Membership's context on the home loop, then `node.pem` from disk, and compares them
once. A renewal saves on the writer and reloads one post later on home
(`Renewal::issued`, `src/cluster/cert_renewal.cc:253-284`):

```text
writer: stage, sync, rename node.pem, sync dir | load_identity | post ──► home: reload (transport, Membership)
                                ^ disk is new from here            the context is new from here ^
```

`node.pem` is new from its rename; Membership's context is new only after one full-fsync directory
sync, `load_identity` (reads and parses the files, builds a context) and the post. A read of the
context before the reload and of the file after the rename disagree with no defect; so do the
reads in the other order across a whole renewal.

The test makes that window likely. With a 12 s lifetime, R is notBefore + 8 s - j, j in [0, 1 s),
and notBefore is the issue time less the 1 s backdate, so each renewal lands 6-7 s after the last.
The test's `until` ends at the first notAfter + 1 s, about 12 s after the join, and the second
renewal is due 12-14 s after the join: the comparison runs at the edge of the second renewal's
window in every round.

### The product question: can the context stay older than `node.pem` past a bound?

No, on every path that saves:

1. Saved and reloaded: the gap is the directory sync, the load and one post to home, bounded by
   the writer's and the home loop's latency.
2. `reload` throws (`transport_->reload` refuses the context): Membership keeps the old context
   while `node.pem` is new, logged as a warning, and the backoff's next round (1 s, doubling to
   min(5 min, L/24)) saves and reloads a newer one, as `docs/mechanisms/cert-renewal.md`'s
   lifecycle table states. The old certificate stays valid until its notAfter, and a restart loads
   the new files. One gap the table does not name: `HostTransport::reload` reloads the pins before
   the join service, so a throw from the latter leaves the transport half on the new context; it
   needs a certificate that is not this node's key, which `save_joined`'s `load_identity` already
   rules out.
3. `stop()` between the save and the reload: the node is stopping; the next start loads
   `node.pem`.

So the single change is the test's: reread both until they agree, within a bound, and require the
agreed one to be newer than the first certificate (Xapiand:202a45581, the branch's head
Xapiand:1d4d4aeb3). The 2 s bound covers the directory sync, the load and the post with a wide
margin; renewals 6 s apart cannot keep the reads apart for it.

### Evidence

PENDING (jobs below).

## 2. The abort: `Node::unbind` throws out of `~Node` (product defect)

FreeBSD run 51713171756 at Xapiand:b2c81b478: the test started at 03:38:07.97, logged one renewal
(until 03:38:26, so issued about 03:38:15), printed no FAIL line, and aborted at 03:38:32.15
(24.18 s). The test's checks all passed, so the abort is in the teardown: `two.reset()` runs about
03:38:21 (the first notAfter, about 03:38:19-20, plus 1 s), and 03:38:32 is 10 s later.

The only plain `std::runtime_error` with a 10 s bound on that path is `Node::unbind`'s drain loop,
`src/cluster/node.cc:627-639`: 2000 rounds of a 5 ms sleep waiting for `HostTransport::drained(k)`,
then `throw std::runtime_error("cluster node: the transport did not drain")`. `~Node` calls
`stop()` (quiesce, unbind) with no catch; a destructor is noexcept, so the throw is
`std::terminate`. The multicast seeds' bound (`node.cc:601-605`) is the other such throw, but this
test runs no multicast, so `seeds_` is null. (libcxxrt prints the dynamic type, so it is a plain
runtime_error, not consensus's `std::system_error`.)

Why one of node 2's (or node 1's) transport loops kept a Links task or an incoming connection for
10 s is not found here: `Links::drained()` is `!tasks_ && !incoming_`, and neither the renewal's
exchange (its own socket) nor the test's seed dial (a Connection the coroutine owns) is a Links
task. The second renewal is due at the same moment as the teardown, so a reload's link abort or a
dial racing `transport_->stop()` are the first suspects. It was seen once (FreeBSD); none of the
local loops below aborted.

### Production paths

1. `XapiandManager::join` calls `cluster_server->unbind()` (`src/manager.cc:1653`) with no catch;
   `ManagerScope` (`src/main.cc:827-833`) catches and logs "The manager's join failed", then
   `XapiandManager::reset()` destroys the manager. `Server::~Server` catches its own `stop()`.
   Then `~Node`'s `stop()` finds `running_` and `quiesced_` false (unbind cleared `quiesced_` before
   it threw) and takes the "start that failed" branch: `groups_.unbind()`, `root_.reset()`, return.
   So the throw does not escape uncaught, but the node's members, the transport among them, are
   then destroyed with a Links task live: `Links::~Links` asserts `!tasks_` with ASSERTS on, and
   without them a loop later runs a task over a destroyed Links. Not reproduced; read from the code.
2. The multicast bound (`node.cc:603`) is thrown from `quiesce` before `running_` is cleared, so
   the second `stop()` in `~Node` waits and throws again, out of the destructor: `std::terminate`
   in production, on a node whose multicast seeds do not drain in 10 s twice.

The class: a bounded wait in a teardown path that throws when the bound passes, reached from a
destructor. Its sites are `Node::quiesce`'s seeds wait and `Node::unbind`'s transport wait (and
the test `Host::stop`, which its destructor catches). The fix belongs to whoever owns the
shutdown order: `~Node` must not throw (log and leave the node abandoned, as the manager's
`abandoned_` path does), and the drain hang itself needs a probe that names what the loop still
holds (the Links stats at the bound) before a fix.

## Jobs

| Job | Commit | What | Result |
|---|---|---|---|
| 261225-100029-a80bdd | master df3abb825 | seed-rejoin x50, full output of failures | PENDING |
| 261225-100209-4001ba | Xapiand:7b494a997 | x30, a 500 ms sleep between the save and the reload, master's test | PENDING |
| 261225-100200-23f576 | Xapiand:202a45581 | x50, the same mutant, the fixed test | PENDING |
| 261225-100201-f135fe | Xapiand:1d4d4aeb3 | x50, the fixed test at master's product code | PENDING |
