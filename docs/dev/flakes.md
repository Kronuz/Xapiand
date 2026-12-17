# Flakes on a loaded host: causes and fixes

The cluster process tests (tests/cluster/test_cluster_process.py, test_cluster_parity.py) start real nodes
and check what they log and answer. On a shared host at load ~50 on 16 CPUs, or a CI runner under a
sanitizer, each row below failed some gate runs and passed on rerun. Each section names the cause, the
evidence that names it, and the fix. A bound in a test names its mechanism or is replaced by a wait that
does not depend on load.

A case runs alone or in rounds beside busy processes:

```sh
python3 tests/cluster/test_cluster_process.py build/bin/xapiand CASE [ROUNDS [HOGS]]
python3 tests/cluster/test_cluster_parity.py build/bin/xapiand CASE [ROUNDS [HOGS]]
```

ROUNDS runs the case that many times in a row, stopping at the first failure; HOGS starts that many busy
processes beside it. A fix's proof is 20 rounds under load as one job.

## A port the test picks is taken before its node binds it (leader_restart, paused)

`free_port()` bound port 0 and closed the socket, so it handed out a port from the kernel's ephemeral
range. Until the node binds it, any bind to port 0 or any outgoing connect on the host may take the same
port. Two CI runs show it:

- `cluster_process_leader_restart` "node6 joins" (CI 49977371659 attempt 1): node6 started without
  `--cluster-port`, its cluster listener bound port 0 and got 45695, the HTTP port the test had picked
  for it: `The HTTP port 127.0.0.1:45695 cannot be bound: Address already in use`, exit 69. The later
  checks ("five voters", "the original was admitted once") fail from that.
- `cluster_process_paused` under ASan+UBSan "node2 joins" (CI 49949176704 attempt 1): `the cluster port
  127.0.0.1:36575: bind: Address already in use`; with node2 gone the 5-shard create times out at its
  founders (503) and 3 of 5 shards place.

Fix: `free_port()` picks a random port below the ephemeral range's first port (Linux
`net.ipv4.ip_local_port_range`, macOS and FreeBSD `net.inet.ip.portrange.first`), checks it binds, and
never hands one out twice in a process. No port-0 bind or connect takes a port from there.

The same `bind(("127.0.0.1", 0))` picker lives in tests/test_query_dsl_date_http.py,
tests/test_index_delete_http.py and tests/test_index_delete_gate_bench.py, outside this quest's files.

## A follower answers a document its delete removed (multishard)

`cluster_process_multishard` "ms_copies: node2 answers d2 404 after its delete (200 {"x":2,...})" (CI
49977371659 rerun): node2 deleted d2 (204), then one GET of d2 at node2 answered the document, while node1
and node3 answered 404.

A GET of one document is a prefix read (docs/design/cluster-release.md D4, `read=prefix` by default): at a
node holding a replica it is served in place, and at a node holding none (node2 holds no ms_copies shard) it
goes where a write goes first (`first_target`, src/cluster/write_route.cc:220): the hinted leader if it is
up and reachable, else the first replica up (`pickable`, :211, reads membership's liveness). Under load
members flap `up -> suspect` (every node log of these runs shows it), so the hinted leader is skipped and the
read lands at a follower that has not applied the delete yet. Every other read in the case waits for its
value (`reads_value`, 10 s); the delete's check read once.

Fix: the 404 is awaited as every read in the case is (10 s, 250 ms apart), and the message lists the answers
seen, so a stale read and a lost delete read differently. A `read=linearizable` GET would ask the leader, but
a GET at a holder is served in place before the read level is looked at (`Node::route`,
src/cluster/node.cc:583), so it is no check here.

## A delete outlives the request's budget at the solo reference (parity delete)

`cluster_parity_delete` "d5: solo deletes it too" (gate 261216-202058-dd9362): solo's log has
`unhandled exception in DELETE /d5/: The delete of index 'd5' began and did not finish by the request's
deadline: it finishes on its own, and a retry finds it deleted`. That is the 504 of
docs/mechanisms/index-delete.md ("The delete's outcome"): once the first replica's drop begins the rest runs
detached, and the request waits for it only to its deadline, `request_budget` (8 s,
src/cluster/deadline.h:42). A 5-shard drop on a host at load 50 took longer. The check sent one DELETE and
wanted 204, and its label hid which call failed.

Fix: `delete()` (tests/cluster/test_cluster_parity.py) sends the DELETE again on a 504 (the drop began; the
retry waits at the index's gate for it and answers 404, or 204 for what a failed finish left) and on a 503
(nothing dropped), and `deleted()` accepts 204, or 404 after a 504. The PUT and the DELETE report their own
statuses. The case's own DELETE at node2 goes through the same pair, since its 8 s budget is the same.
