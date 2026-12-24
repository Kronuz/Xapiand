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
(`DatabasePool::run_detached`). Each registry task ends in its own work:

1. The start's reconcile of deleted indexes (`index_delete::reconcile`) ends when the leaves it runs end.
2. A leave of a deleted index that names this node (`index_delete::met`, detached from the request that learned of
   it) ends when its lookups and nudges answer or pass their bounds (30 s unrequested), whether it leaves or fails
   (logged); it then clears its `leaving` entry.
3. A timer's commit (`autocommit_and_rearm`) ends when the index's turn is taken and the commit done (a turn another
   task holds: `DB_TIMEOUT`).
4. A group frame's wake (`wake_index`) ends when the open ends, or logs why it did not.
5. A replica call from the root (`found`, `join`, `leave`) ends when its step answers; a step that fails answers
   `internal`, and a cancelled one `unavailable`.
6. A schema move (`PoolReplicas::run`) ends when the move ends and its `done` is called.

A task still running at the deadline is reported ("N tasks of the index registry did not end") and the process
exits 75 without closing what it holds.

## Root lookups at the stop

A detached task asks the root through the shard map (`cluster::ShardMap::lookup`), which asks the root leader once
per ask bound (2 s) and asks again, with a backoff of up to 1 s, while no leader answers, until its caller's bound.
A task no request awaits passes `cluster::unrequested`, 30 s. The start's reconcile (`index_delete::reconcile`, and
the leaves it runs) is one: started at the node's admission, its lookups can be in flight when the stop comes.

At an open node's quiesce, `Node::quiesce` quiesces the shard map on its home loop, before its root closes: every
lookup in flight answers unknown there, whatever it waits on, and a new one answers unknown at once. The map holds
each lookup's caller in `inflight_` from its start to its one answer, so the quiesce reaches the ones that wait on
an ask of the root leader (2 s), on a backoff (up to 1 s), or on the node's own root, whose op's answer the root's
close drops (`RootRecords::run` answers only while the root is alive). A stop beside a root that lost its quorum (the
stopping node was one of the two voters left) or right after a start ends in its own work instead of at the stop's
bound with its writes abandoned. A closed cluster of one keeps its own root open until `unbind`, so its map is not
quiesced: its drain's writes, creates and deletes still read it.

The caller's lifecycle, on the home loop (states by row, events by column):

| State | lookup begins | a try answers | a try fails, `again_after` allows | quiesce |
|---|---|---|---|---|
| (none) | held, first try; unknown at once if quiesced | - | - | - |
| held | - | caller answered, entry erased | asked again after a backoff, still held | caller answered unknown, entry erased |
| answered | - | late answer finds no entry: dropped | no ask (quiesced): dropped | - |

A try after the quiesce asks nothing (`lookup_from`, `again` and the redirect read `quiesced_`), so a late answer
starts no ask.

The other waits a detached task can hold at the stop end by their own bounds: a leave's nudge of a holder
(`Server::ask`, 5 s, answered `not_connected` at once after the quiesce), and the local index work (a chore, a turn,
a commit, an open). The workers keep running through the drains, so a chore ends in its own work; a wait for a turn
another task holds ends at the turn timeout (`DB_TIMEOUT`, 30 s). Neither is cut before the drains: Stop 2's drain
waits for them up to the stop's deadline, and what is left then stays running: the control loop is not closed and the
process exits 75 (`join`'s "unfinished tasks are left running"), so Stop 3 does not cancel it.

The drains resume the control's tasks on the join thread (`run_control`), which runs no reactor loop but is a task
scheduler's thread: it must not block. A task that ends there destroys its `IndexChores`, whose group is then reaped
on a worker, as on a loop: `must_not_block()` in `src/database/pool.cc` names the threads that hand the join over,
the rule `engine::check_may_block` enforces.

Tests: `tests/test_stop_quorum.py` (`frozen`: a stop beside a root without quorum, while the start's reconcile waits
on a lookup, exits 0 within 7 s; `ready` and `admitted`: a stop at the restart's "Ready to Rock" or admission, the
drain resuming reconcile's leaves, exits 0 within 7 s; in each, nodes 2 and 3 start again within 30 s and every
acknowledged write reads back) and `tests/cluster/test_shard_map.cc` `quiesce` (a lookup in a backoff answers unknown
at the quiesce) and `quiesce_leading` (at the root leader, a lookup whose root op is held answers unknown at the
quiesce).
