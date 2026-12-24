# The stop's drain

> Status: CURRENT (2026-12-23). The stop's order and its one bound are in `control-plane.md` ("The stop: its order
> and its one bound", D16); this note covers what the drain waits for and what ends it.

`XapiandManager::join` (`src/manager.cc`) runs the stop in this order, every step inside the one bound
`shutdown_write_bound` (35 s: `DB_TIMEOUT` 30 s, or `SHUTDOWN_GRACE` 5 s, plus `SHUTDOWN_RESERVE` 5 s), counted
from the signal:

1. `cluster::Server::quiesce`: membership and the seeds stop, an open node's root closes, and its root reads answer
   unknown from here.
2. The control drain (`drain_control`), until what is left of the bound is the HTTP stop's two graces.
3. Stop 1, the HTTP service, within those two graces.
4. Stop 2: the autocommits stop, and the autocommit and control drains run to the deadline.
5. Stop 3, the indexes; Stop 4, the journal host; then `Server::unbind`.

A drain waits for two counts: the control loop's tasks and the index registry's detached tasks
(`DatabasePool::run_detached`: a start's reconcile of deleted indexes, a timer's commit, a group frame's wake, a
replica call from the root, a schema move). A task still running at the deadline is reported ("N tasks of the index
registry did not end") and the process exits 75 without closing what it holds.

## Root lookups at the stop

A detached task asks the root through the shard map (`cluster::ShardMap::lookup`), which asks the root leader once
per ask bound (2 s) and asks again, with a backoff of up to 1 s, while no leader answers, until its caller's bound.
A task no request awaits passes `cluster::unrequested`, 30 s. The start's reconcile (`index_delete::reconcile`, and
the leaves it runs) is one: started at the node's admission, its lookups can be in flight when the stop comes.

At an open node's quiesce, `Node::quiesce` quiesces the shard map on its home loop: from there a lookup answers
unknown instead of asking again (a not-leader's redirect included), and a new one answers unknown at once. A lookup
in flight ends within its current ask's bound, 2 s, never at its caller's 30 s, so a stop beside a root that lost
its quorum (the stopping node was one of the two voters left) ends in its own work instead of at the stop's bound
with its writes abandoned. A closed cluster of one keeps its own root open until `unbind`, so its map is not
quiesced: its drain's writes, creates and deletes still read it.

The other waits a detached task can hold at the stop end by their own bounds: a leave's nudge of a holder
(`Server::ask`, 5 s, answered `not_connected` at once after the quiesce), and the local index work (a chore, a turn,
a commit, an open). The workers keep running through the drains, so a chore ends in its own work; a wait for a turn
another task holds ends at the turn timeout (`DB_TIMEOUT`, 30 s). Neither is cut before the drains: Stop 2's drain
waits for them up to the stop's deadline, and what is left then is cancelled by Stop 3.

The drains resume the control's tasks on the join thread (`run_control`), which runs no reactor loop but is a task
scheduler's thread: it must not block. A task that ends there destroys its `IndexChores`, whose group is then reaped
on a worker, as on a loop: `must_not_block()` in `src/database/pool.cc` names the threads that hand the join over,
the rule `engine::check_may_block` enforces.

Tests: `tests/test_stop_quorum.py` (`frozen`: a stop beside a root without quorum, while the start's reconcile waits
on a lookup, exits 0 within 7 s; `ready` and `admitted`: a stop at the restart's "Ready to Rock" or admission, the
drain resuming reconcile's leaves, exits 0 within 7 s; in each, nodes 2 and 3 start again within 30 s and every
acknowledged write reads back) and `tests/cluster/test_shard_map.cc` `quiesce` (a lookup in flight answers unknown
within one backoff of the quiesce).
