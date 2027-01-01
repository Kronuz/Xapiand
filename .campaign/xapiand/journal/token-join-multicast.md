# token-join-multicast: journal

State: waiting on jobs (evidence round at 7da2486ba; ids follow) 270101-051159-7cf532 270101-051204-4afe61 (A2), 270101-052129-8c0bbc (A3), 270101-063408-0a2f27 (A2 rerun), 270101-063423-f2d9f1 then 270101-063426-73c85b (A4), CI at the pushed head (A5)
Quest: .campaign/xapiand/quests/token-join-multicast.md (the lead's; never edit it)

## Doing

- Round 1 at 6de57bc84 (code): local runs under quiet light passed: test_token_join_multicast `off`, `join`,
  `forged`; test_cluster_process `three`, `multicast_two`, `tokens` (the --seed path, R2);
  ctest cluster_server_{join,resolve,clusters,state_files,multicast,forged}; async_check --strict clean.
- Mutant branch `mutant/token-join-multicast/ignore-announcements` (Xapiand:e656890d6): the round's
  listen drops what it heard (`heard->listen(due);`).
- Round 2 at 7da2486ba (no src change, so A2's jobs at 18eed49f1 still count: their inputs are src/**
  and the tests they run): ctest registers `cluster_token_join_multicast_{join,off,forged}` (180 s, skip 77);
  request-deadline.md's identity.cc rows are `steady_clock::now() +` x1 and `sleep_until(due)` (the listen's
  `listen(due)` named on that row); `tests/test_request_deadline_waits.py` 0 failures, its selftest 24 cases 0
  failures, `harness/async_check.py --strict` 0 unclassified (allowlist counts unchanged: sleep 1, file 39/5);
  gate_vm.py's multicast row: with 3+ nodes node N joins with the token and no `--seed` (README tier 2).

## Next

1. Read the jobs' results and CI (which runs the new ctest rows); a failure is the next round.
2. Reviews (correctness, security) are the lead's to launch once A2-A4 pass.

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
| A2 | 270101-063408-0a2f27 (join, off, forged; the rerun of 270101-051159-7cf532 at the head); fails without: 270101-051204-4afe61 (mutant Xapiand:e656890d6) |
| A3 | 270101-052129-8c0bbc (async_check --strict, test_request_deadline_waits.py at 7da2486ba); A2's test asserts the bound and the directory (270101-051159-7cf532) |
| A4 | 270101-063426-73c85b (vm-check 3, guest 3 launched with no --seed; checklist out under JOB_OUT), after the Linux build 270101-063423-f2d9f1. 270101-052124-18d8f0 never ran: its literal `build/` path read as an unbuilt build dir |
| A5 | CI at the pushed head 0faf035e8+ (pending) |

## Result

<pending>
