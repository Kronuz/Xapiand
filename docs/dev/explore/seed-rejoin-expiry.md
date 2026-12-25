# Exploration: cluster_cert_renewal_seed-rejoin fails about 1 in 50

Branch `explore/xapiand/seed-rejoin-expiry`, from master Xapiand:18100397e (no code change to
master's df3abb825, where the confirmation ran). Hunt row: "cluster_cert_renewal_seed-rejoin fails
about 1 in 50".

Two failures share the test and nothing else:

1. The check at `tests/cluster/test_cert_renewal.cc:393` (the dialing context's notAfter differs
   from `node.pem`'s): a test defect, a race with the next renewal.
2. FreeBSD run 51713171756's abort ("uncaught exception of type std::runtime_error" after 24 s):
   `Node::unbind`'s drain bound thrown out of `~Node`, a product defect. A holder of the drain is
   found (a root close drops a join's answer) and fixed on this branch with its test.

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

1. Master, 50 runs: 0 failures (261225-100029-a80bdd). The 1-in-50 rate is not reproduced here.
2. The 500 ms save-to-reload mutant with master's test, 30 runs: 0 failures (261225-100209-4001ba).
   The widened window did not make master's comparison fail.
3. The mutant with the fixed test, 50 runs: 0 failures; the first read disagreed in 6 of them and
   the reads agreed after 102 to 188 rereads, about the 500 ms window (261225-100200-23f576).
4. The fixed test at master's product code, 50 runs: 0 failures; the first read disagreed once,
   agreeing after 16 rereads (261225-100201-f135fe).

5. The mutant with master's test, 55 more runs: 8 failures, every one at the hunt row's check,
   `test_cert_renewal.cc:393` (261225-111838-e7eebe). With item 2, 8 of 85: the 0 of 30 was a
   low draw (about 2% at this rate).

What this proves: the save-to-reload window exists at master's product code (seen once in 50 by
the fixed test's first read); widening it makes master's test fail at exactly the hunt row's
check (8 of 55), and the fixed test passes it every time (50 of 50, 6 raced). So the row's
failure is this race, a test defect, and Xapiand:202a45581's test change is its fix. What it does
not prove: that every 1-in-50 failure at master was this window, since master itself did not fail
in 50 here; no other cause of that check's failure is known.

## 2. The abort: `Node::unbind` throws out of `~Node` (product defect)

FreeBSD run 51713171756 at Xapiand:b2c81b478: the test started at 03:38:07.97, logged one renewal
(until 03:38:26, so issued about 03:38:15), printed no FAIL line, and aborted at 03:38:32.15
(24.18 s). Its checks all passed, so the abort is in the teardown: `two.reset()` runs about
03:38:21, and 03:38:32 is 10 s later, the drain bound of `Node::unbind` (`src/cluster/node.cc`
at master: 2000 rounds of 5 ms, then `throw std::runtime_error("cluster node: the transport did
not drain")`). `~Node` calls `stop()` with no catch, so the throw is `std::terminate`. The seeds'
bound in `Node::quiesce` is the other such throw.

### What holds the drain: a root close drops a join's answer

`Links::drained()` is `!tasks_ && !incoming_`; `Links::stop()` aborts every connection, handshake
and race, so the transport's own I/O ends. One Links task waits on something stop() does not end,
the join service's hook:

1. `Links::accept` holds a Task across `co_await joins->serve(...)` (consensus bc89f1a,
   `include/consensus/transport/links.h:264,283`).
2. `JoinService::serve` awaits `hook_` (`admission_join.h:624`); its stop token closes the stream,
   not the hook.
3. The hook is `Joins::request` (`src/cluster/joins.cc:67`), awaiting `done` from the home loop;
   `Joins::issue` asks the root (`cluster_record`, then the issuer's `admit`), each through
   `RootRecords::run`.
4. `RootRecords::run`'s completion posted `done` to the home loop under `if (*alive)`
   (`src/cluster/membership_root.cc:1478-1495` at master), and `close()`'s home step sets
   `*alive_ = false` before it waits for the group's work. A call in the group when the root
   closes is never answered; `RootRecords::record` (`:1455-1475`) had the same guard.

`Node::quiesce` closes the root (`node.cc:607` at master) before `unbind` stops the transport, so
any join or renewal whose admission is in the root at that moment leaves the hook suspended for
good: `await_asio` resumes only when its handler runs, and the dropped handler never does. The
drain then waits forever, and the bound throws.

Production paths: `XapiandManager::join` calls `unbind()` with no catch (`src/manager.cc:1653`);
`ManagerScope` (`src/main.cc:827-833`) catches it and destroys the manager, and `~Node`'s second
`stop()` takes the "start that failed" branch: the transport is destroyed with the Links task
live (`Links::~Links` asserts `!tasks_`). The seeds' throw, from `quiesce`, leaves `running_`
true, so `~Node`'s `stop()` throws again: `std::terminate`.

Whether this is the FreeBSD instance's holder is not proven: node 2's renewals go through node 1,
and node 1 stops after node 2, so it needs a renewal still in node 1's root at node 1's close. The
class is proven; the instance's holder is the likeliest one found.

### The reproduction

`close-join` (`tests/cluster/test_cert_renewal.cc`, Xapiand:305d0e5d1): node 1's root chore waits
on a gate (`Groups::chore().post_call`), a joiner's request reaches the hook (`verified() >= 1`),
node 1's `stop()` runs, and the gate opens 1 s later, after the close's home step. The admission
then completes into a closed root. The test catches what `stop()` throws and checks it ends in
8 s. At master it does both things the code reading predicts (261225-111527-85750f): `stop()`
throws "cluster node: the transport did not drain" after 13.5 s (`FAIL test_cert_renewal.cc:452`,
`:453`), and `~Node` then destroys the transport under the live task: `Assertion failed: (!tasks_
&& "Links destroyed with tasks running ...") ... ~Links, links.h:91`, abort (exit 134).

### The fix (Xapiand:0c0eea2bf)

With it, close-join passes and the teardown suites pass: cert_renewal (unit and process), server,
stop_quorum and root_close, 53 of 53 (261225-111809-06501a), and cluster_process, 29 of 29
(261225-111811-47e50b).


1. The cause: each call in the root registers its fallback answer on the home loop
   (`RootRecords::pending_`); the completion answers and removes it, and close's home step answers
   what is left (unavailable for a join, which the joiner retries). `record()` runs through
   `run()`, one path. The class: a RootRecords call whose `done` is guarded by `alive_`; its sites
   were `run` and `record`, the only two with a caller's `done`.
2. The teardown: `Node::quiesce(deadline)` and `Node::unbind(deadline)` wait for the seeds' and
   the transport's drains until the deadline and answer false past it, nothing more torn down and
   a later call waiting on (`stopping_`, `draining_`). Neither throws; `~Node`'s `stop()` passes
   no deadline, so it waits for the tasks and never destroys the transport under one. The manager
   passes `unbind` 10 s, the old bound, and past it exits through its abandoned path (`_Exit`),
   as for a root close left at quiesce. `Server::unbind` forwards the deadline.

Rulings I made: the seeds' wait now uses `quiesce`'s deadline instead of its own 10 s (the manager
passes at least 250 ms): one bound per call. `~Node` waits without a bound rather than abort: a
holder that never ends shows as a test timeout, not a crash under live tasks.

Not done: a value test of `unbind(deadline)` answering false. With the root's answers fixed, no
holder found here outlives a deadline; a seam for one (a non-leader's 10 s join relay with the
leader's loops frozen) is the candidate.

## Jobs

| Job | Commit | What | Result |
|---|---|---|---|
| 261225-100029-a80bdd | master df3abb825 | seed-rejoin x50, full output of failures | 0 of 50 failed |
| 261225-100209-4001ba | Xapiand:7b494a997 | x30, a 500 ms sleep between the save and the reload, master's test | 0 of 30 failed |
| 261225-100200-23f576 | Xapiand:202a45581 | x50, the same mutant, the fixed test | 0 of 50 failed; raced 6 |
| 261225-100201-f135fe | Xapiand:1d4d4aeb3 | x50, the fixed test at master's product code | 0 of 50 failed; raced 1 |
| 261225-111527-85750f | Xapiand:305d0e5d1 | close-join, the test alone (expected FAIL: the stop throws) | FAIL: "the stop took 13473 ms, threw: cluster node: the transport did not drain", then `~Links` asserts "Links destroyed with tasks running"; abort, exit 134 |
| 261225-111809-06501a | Xapiand:0c0eea2bf | close-join; cert_renewal, root_close, server, stop_quorum suites | 53 of 53 passed, close-join 8.4 s |
| 261225-111811-47e50b | Xapiand:0c0eea2bf | cluster_process_* suite | 29 of 29 passed |
| 261225-111838-e7eebe | Xapiand:7b494a997 | x55, the mutant, master's test (settles Part 1) | 8 of 55 failed, all at :393 |
