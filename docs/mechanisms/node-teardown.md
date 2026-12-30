# A node's teardown

How a cluster node stops without leaving a caller waiting and without throwing: who answers the calls a closing
root still holds, the order the teardown runs in, and each wait's bound. The process stop's order around it is in
shard-groups.md, "The process stop"; the manager's one stop bound (D16) in stop.md.

## A closing root answers every call it holds

Every call into the root replica (`RootRecords::run`: a record, a read, a token, an admission, a departure, a
CA step) runs on the replica group's loop and answers on the home loop. At its start, on the home loop, it
registers its fallback answer in `RootRecords::pending_` under a call number. Exactly one of two answers it:

1. The work's completion, posted to the home loop: while the replica is alive it removes the entry and answers
   with the work's result (the fallback when the work failed).
2. `close()`'s step on the home loop: it marks the replica dead (`alive_`), releases the group, then runs every
   fallback left in `pending_`, before the group's close and before `close()` waits for the work in flight. A
   completion that arrives after finds the replica dead and the entry gone, and answers nothing.

A call made once the group is closed or gone answers its fallback at once, posted to the home loop. The fallbacks
are each call's "did not commit" answer: nullopt for a record, a read, a mint or a cluster record; `unavailable`
for an admission, which the joiner retries; a refused departure. `record()` runs through `run()`: there is one path.

The join hook needs this. `Links::accept` holds a transport task across `JoinService::serve`, which awaits the hook
(`Joins::request`); the hook waits for the root's cluster record and the issuer's admission. A close that dropped
the admission's answer left that task suspended for good, so the transport never drained. `close()` left at its
deadline before its home step (a join or drop under way) answers nothing: the node is then left as it is, and the
process exits without destroying it.

## The teardown order

`Node::stop()` is `quiesce()`, then `unbind()`, each with no deadline; `~Node` calls it.

| Step | What runs | Its wait | Past the deadline |
|---|---|---|---|
| `quiesce`: the stops | On the home loop, once: the probe, the shard map's quiesce (an open node), departures, membership, the renewal, the CA driver, the seeds | the home loop runs the step | false; the step runs when the loop does |
| `quiesce`: the seeds | polls `seeds->drained()` on the home loop every 5 ms | until drained | false; a later `quiesce` polls on |
| `quiesce`: the root | an open node's `RootRecords::close(deadline)`: the fallbacks answered, then the group's checkpoint | its own (RootRecords::close) | false, the root left: nothing more stops or goes |
| `unbind`: the stop | once: a closed node's own root closes (no deadline), then `transport->stop()`, posted to every loop | none | |
| `unbind`: the drain | polls `transport->drained(k)` on each loop every 5 ms; each poll's answer waited for until the deadline | until drained | false; nothing goes, and a later `unbind` polls on |
| `unbind`: the parts | the groups unbound, the writer joined, two rounds on every loop, then the parts destroyed, the transport last | none | |

Each step that returns false leaves the node as it is, and the next call takes up where it stopped
(`stopping_`, `draining_`). Neither call throws, so `~Node` never does. `~Node` waits with no deadline, so it
never destroys the transport under a live task: a holder that never ends shows as a hung test, not a crash.

## The bounds

1. `quiesce`'s deadline is the manager's: the slice of the stop's bound ahead of the HTTP stop's graces, at least
   `SHUTDOWN_GRACE_MIN` (250 ms). The stops, the seeds' drain and the root's close share it. Past it
   `XapiandManager::join` logs the quiesce left and exits through its abandoned path without unbinding.
2. `unbind`'s deadline is `unrequested`'s (30 s from the call, src/cluster/deadline.h): no request waits on it, and
   the stop's own deadline may be spent by the time the drains end. Past it the manager logs the transport's tasks
   left running and exits through the same abandoned path (`_Exit(EX_TEMPFAIL)`), nothing unbound or destroyed.
3. A wait on a loop is bounded too: each poll posts its check and waits for the answer until the deadline, so a
   loop held by a step that does not end answers false instead of hanging the caller (`unbind-bound` in
   tests/cluster/test_cert_renewal.cc).

The tests are `close-run`, `close-record`, `close-join` and `unbind-bound` in tests/cluster/test_cert_renewal.cc.
