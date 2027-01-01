# token-join-multicast: journal

State: waiting on jobs (evidence round at 86a51cdea; ids follow) 270101-080346-923cc6 (fix: ports + cluster_server x5 + crossed/placement x20), 270101-080348-79d68f (mutant must fail), 270101-080405-728bbc (hog probe at master 9576c37dc), 270101-080407-ffc1d5 (hog probe at the fix), CI at the pushed head (A5)
Quest: .campaign/xapiand/quests/token-join-multicast.md (the lead's; never edit it)

## Doing

- Rounds 1-2 (6de57bc84, 7da2486ba): A1-A4 passed (Evidence); both reviews accepted at 9f4055fde.
- Fix round 1 (86a51cdea): branch CI 53131340664 at 9f4055fde failed cluster_server_crossed (Build + unit +
  smoke, serial ctest), cluster_server_placement (ASan, -j4): "the cluster port 127.0.0.1:N: bind: Address
  already in use", and cluster_server_departure_voters (TSan, :767 passed != 2). See "Fix round 1" below.

## Next

1. Read the round's jobs (ids in State); push once they pass, then CI at the head is A5.
2. departure_voters: pre-existing (hunt.md:751, :787); the lead's, not this quest's. A CI rerun of the TSan row.

## Blocked on

None. msg-1723 answered by the lead (file set widened).

## A1: where a token join gets its seeds, and the design

- Cause (F6): `join_cluster` (src/cluster/identity.cc) asked only `seeds`, the `--seed`s that
  `Server::Server` (src/cluster/server.cc) passes to `resolve_identity`; empty, it threw "no seed to
  ask". Multicast announcements are heard only by a running node: `Node::multicast` (src/cluster/node.cc)
  makes consensus's `Seeds` after `Node::listen` serves the cluster port, i.e. after `make_node`, which
  runs only after `resolve_identity` returned a whole identity.
- Decision (the quest's open one): listen in `resolve_identity`'s thread, before the join. A
  `SeedListener` (src/cluster/seed_listen.h): consensus's `Seeds` with no service to announce and
  `wanted = {"xapiand"}`, on an `io_context` of its own that runs only inside `listen(until)`, on the
  Server constructor's thread. It opens two UDP sockets (the group receiver, an unused sender) and no
  TCP socket; it is destroyed (stop, drained) before `join_cluster` returns, so before `make_node`
  binds the cluster port. torn-founding's A3 order holds unchanged: no cluster port, no control socket
  until `resolve_identity` returns.
  The other option, starting the node's seed listener first, needs a `Node`, which needs the identity
  (node id, certificate, cluster TLS) the join is there to obtain, and its `Seeds` announces the
  cluster port, which would have to be open: it breaks the order, so it is out.
- How-it-works note: docs/mechanisms/cluster-discovery.md.

## Fix round 1: the cluster_server bind flakes (not F6's)

- Not on F6's path: crossed, placement and departure_voters build `cluster::Node` directly
  (tests/cluster/test_cluster_node.cc `Cluster`/`Member`); none calls `Server::Server` or `resolve_identity`,
  so server.cc:187 and :817 (the lead's hypothesis) never run in them, and no multicast group is joined
  (`by_multicast` false). crossed failed in a serial ctest (Build + unit + smoke), so no other test ran beside it.
- Cause (crossed, placement): the test's ports came from the kernel's ephemeral range. `free_port()` bound port 0
  and closed it (crossed's p1-p3, bound 0-2 s later); `Cluster`'s node 1 bound port 0 and rebound that port at
  each restart (placement's `stop(1)`/`start(1)`, 44747). Any TCP bind to port 0 on the host in that window takes
  it (Linux hands port-0 binds the odd ports, both failed ports are odd; connects take the even ones). In ASan's
  -j4 run, cluster_cert_renewal_retired started 0.5 s before placement's rebind failed. docs/dev/flakes.md's
  Python class, never fixed at the C++ harness.
- Probe (~/.scratch/xapiand/token-join-multicast/port_hog.py: 4000 TCP sockets bound to 127.0.0.1:0, rolling,
  beside the case), local macOS under quiet light: crossed before the fix 1 of 10 rounds "bind: Address already
  in use" (127.0.0.1:59749, 705k binds); at 86a51cdea 0 of 10 (1.38M binds). Jobs below repeat it at master.
- Invariant: a port a test hands a node (now or for a restart) is one no port-0 bind or connect on the host can
  take and no other harness process holds. Sites in test_cluster_node.cc: `free_port()` (crossed); `Cluster::port1`
  (node 1's start and every restart: placement, root*, standing, placed, first_token's closed-then-open node);
  no other case rebinds a port (the rest bind 0 once and only dial `node->port()`). Outside the file set, checked:
  test_cert_renewal.cc, test_node.cc, test_route.cc only dial `one->port()`, never rebind it.
- Fix (86a51cdea): `free_port()` as the Python harness's: random below `ephemeral_first()`, bind-checked, never
  twice in the process, reserved by its byte of /tmp/xapiand-test-ports.lock (the same file and lock the Python
  harness takes, so both share one reservation); `Cluster::port1 = free_port()`. Case `ports` (ctest
  cluster_server_ports) checks all four; mutant Xapiand:2b1205054 (branch
  mutant/token-join-multicast/ephemeral-ports) restores the port-0 pick.
- departure_voters (TSan): round 18 "a record refused ... a later term", then 22 rounds passed != 2 with no
  refusal logged: the class hunt.md:787 records at master aa42f704a (8 of 20), and :751 at 50788814b. No port
  involved; not changed here.

## Rulings I made

- R1: a heard seed's failure ends the join only for an answer from a member that proved the token's CA
  (consensus's `join: refused by the member: ` prefix, or `issued`); every other failure (connect, TLS,
  `cluster`, `ca`, a malformed offer) is skipped and `failed(id)` hands it to Seeds' backoff. A
  `--seed` keeps its behavior (a `cluster`/`ca` refusal ends the join: test_three relies on it).
- R2: each attempt is bounded by min(10 s, time left), and the round's wait ends at the limit
  (`due = min(until, now + pause)`), so the join never outlives its limit; the old early give-up
  (when the next pause would pass the limit) is gone, for `--seed`s too.
- R3: the `--seed`s are asked on their own due times (100 ms doubling to 5 s), not at every heard
  seed, so a forger's stream of new targets cannot make the joiner hammer the `--seed`s.
- R4: with multicast unavailable the join keeps waiting to its limit (Seeds retries setup), naming
  the unavailability in every waiting line and in the final message.
- R5: test switches `XAPIAND_CLUSTER_MULTICAST=ADDRESS:PORT` (interface, group port, TTL 0) and
  `XAPIAND_CLUSTER_JOIN_LIMIT_MS`, in identity.cc (the library built with XAPIAND_CLUSTER_TEST_SWITCHES);
  a malformed value throws. The test binds loopback only; a loopback without multicast skips (77),
  a failure under CI.
- R6: the C++ port class is fixed here though pre-existing: test_cluster_node.cc is in the file set and A5
  needs a green CI. departure_voters' flake is left to hunt.md (another class, not in the file set's scope).

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | this journal's "A1" section; docs/mechanisms/cluster-discovery.md |
| A2 | 270101-063408-0a2f27 (join, off, forged; the rerun of 270101-051159-7cf532 at the head); fails without: 270101-051204-4afe61 (mutant Xapiand:e656890d6) |
| A3 | 270101-052129-8c0bbc (async_check --strict, test_request_deadline_waits.py at 7da2486ba); A2's test asserts the bound and the directory (270101-051159-7cf532) |
| A4 | 270101-063426-73c85b (vm-check 3, guest 3 launched with no --seed; checklist out under JOB_OUT), after the Linux build 270101-063423-f2d9f1. 270101-052124-18d8f0 never ran: its literal `build/` path read as an unbuilt build dir |
| A5 | CI at the pushed head (pending). Fix round 1 probes (A5 takes no job: [ci]): 270101-080346-923cc6 at the fix; 270101-080348-79d68f mutant Xapiand:2b1205054 (passes when `ports` fails); cause: 270101-080405-728bbc (master) vs 270101-080407-ffc1d5 (fix) |

## Result

<pending>
