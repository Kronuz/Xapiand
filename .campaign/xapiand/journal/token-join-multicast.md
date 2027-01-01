# token-join-multicast: journal

State: waiting on jobs 270101-051159-7cf532 270101-051204-4afe61 (evidence round at 6de57bc84, A2); blocked on lead: msg-1723 (files for A3's wait-gate rows, the ctest registration, A4)
Quest: .campaign/xapiand/quests/token-join-multicast.md (the lead's; never edit it)

## Doing

- Round 1 at 6de57bc84: local runs under quiet light passed: test_token_join_multicast `off`, `join`,
  `forged`; test_cluster_process `three`, `multicast_two`, `tokens` (the --seed path, R2);
  ctest cluster_server_{join,resolve,clusters,state_files,multicast,forged}; async_check --strict clean.
  tests/test_request_deadline_waits.py fails 3 rows (identity.cc, expected: msg-1723 item 2), so the
  branch is not pushed until the table changes.
- Mutant branch `mutant/token-join-multicast/ignore-announcements` (Xapiand:e656890d6): the round's
  listen drops what it heard (`heard->listen(due);`).

## Next

1. When msg-1723 is answered: rows for identity.cc in docs/mechanisms/request-deadline.md (`now() +` x1,
   `sleep_until(due)`), the ctest registration (cases join off forged), then push; A3 job: async_check
   --strict and tests/test_request_deadline_waits.py (`--for A3`).
2. A4: gate_vm.py, the last guest joins with the token and no --seed; jobs: `gate.sh linux` (--env JOBS=2,
   --inputs $(gate.sh inputs)), then `gate.sh vm-check 3` --after it, --for A4, inputs with gate_vm.py.
3. Reviews (correctness, security) are the lead's to launch once A2-A4 pass.

## Blocked on

The lead (msg-1723): files outside the set this quest needs:
1. `tests/cluster/CMakeLists.txt`: register `test_token_join_multicast.py` cases `join off forged` (CI runs A2).
2. `docs/mechanisms/request-deadline.md`: identity.cc's rows in "Every wait the gate matches" change:
   `steady_clock::now() +` x2 becomes x1 (the early give-up check is gone), `sleep_for(pause)` becomes
   `sleep_until(due)` (both `join_cluster`'s rounds, not a request's).
3. `harness/async_allowlist.tsv`: identity.cc's rows, if their counts move (to check with async_check).
4. `harness/cluster/gate_vm.py` (+ its README.md): A4's multicast row (the last guest joins with the
   token and no `--seed`).
Optional: `docs/mechanisms/cluster-membership.md` "A join" bullet could link cluster-discovery.md.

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

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | this journal's "A1" section; docs/mechanisms/cluster-discovery.md |
| A2 | 270101-051159-7cf532 (join, off, forged at 18eed49f1); fails without: 270101-051204-4afe61 (mutant Xapiand:e656890d6) |
| A3 | <no evidence yet> |
| A4 | <blocked: harness/cluster outside the file set> |
| A5 | CI green at 0704edb16ee7 (carried) |

## Result

<pending>
