# The stop's drain

> Status: CURRENT (2026-12-23). The stop's order and its one bound are in `control-plane.md` ("The stop: its order
> and its one bound", D16); this note covers what the drain waits for and what ends it.

`XapiandManager::join` (`src/manager.cc`) runs the stop in this order, every step inside the one bound
`shutdown_write_bound` (35 s: `DB_TIMEOUT` 30 s, or `SHUTDOWN_GRACE` 5 s, plus `SHUTDOWN_RESERVE` 5 s), counted
from the signal. Each step's share of it is `XapiandManager::stop_bounds`, the table below.

1. `cluster::Server::quiesce`: membership and the seeds stop, an open node's root closes, and its root reads answer
   unknown from here.
2. The control drain (`drain_control`), until what is left of the bound is the HTTP stop's two graces and the
   reserve.
3. Stop 1, the HTTP service: its graces sized from what is left before the reserve, its wait to the deadline.
   Then the chores' cancel waits for the running chores to the deadline; one still running there is in the awaiter
   of a task suspended on a stopped loop, so the stop is abandoned and no task is destroyed.
4. Stop 2: the autocommits stop, and the autocommit and control drains run to the deadline.
5. Stop 3, the indexes, to the deadline; then `Server::unbind` (a closed node's own root closes, the cluster
   transport drains and unbinds) by the bound itself (D245), past which the stop exits abandoned; Stop 4, the
   journal host.

## The bound of each step

A step either goes on at its end (the next step runs) or abandons the stop (the process exits 75 after Stop 3, and
no unbind runs). With a cluster whose quiesce was not left, the bound's last `Server::unbind_reserve` (1.5 s) is
`Server::unbind`'s, and only the steps that go on leave it: they end by S = `Server::before_unbind(D)`, the bound D
less the reserve. A step that abandons keeps D: a reserve kept there would end the stop early for an unbind that
does not follow. The quiesce keeps master's slice ahead of Stop 1's graces, since Stop 1 to 3 still run after a quiesce
that was left. Unbind has at least the reserve whenever the abandoning steps finished by S; one that finishes later
leaves it what is left. With no cluster, or after a left quiesce, S is D.

| Step | Bound (`stop_bounds`) | At its end |
|---|---|---|
| `Server::quiesce` | min(D, max(D - http_stop, start + 250 ms)) | abandons (no unbind; Stop 1 to 3 run) |
| the control drain ahead of Stop 1 | S - http_stop | goes on (Stop 2 drains the rest) |
| Stop 1's graces | sized from S - now | goes on (the requests are cut) |
| Stop 1's wait for the work in flight | D | abandons |
| the chores' cancel (`IndexChores::cancel_all`) | D | abandons (no task is destroyed) |
| Stop 2's drains | D | abandons |
| Stop 3's pool join | D | abandons |
| `Server::unbind` | D | abandons (nothing unbound) |

`http_stop` is Stop 1's two graces at the full bound. Tests: test_node's `test_the_stop_bounds_follow_the_lifecycle_table`
(every row, with and without an unbind to follow), `shutdown_abandons...` (Stop 1's wait), `a_chore_running_into...`
(the cancel), `autocommit_during_the_shutdown_drain...` (Stop 2 at D), `registry_that_cannot_close...` (Stop 3 at D),
and tests/cluster/test_cert_renewal.cc `unbind-reserve` (a closed node's unbind within the reserve).

## What the drains wait for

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
an ask of the root leader (2 s), on a backoff (up to 1 s), or on the node's own root, whose op the root's close
answers with its fallback (node-teardown.md). A stop beside a root that lost its quorum (the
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

### The shard map's life

A quiesce answers a lookup's caller while its machinery is still pending: a backoff's timer, an ask of the root
leader, its own root's op. The map's owner can then destroy it, from any thread, while that machinery fires later on
the home loop. The map's life is one guard, `ShardMap::Life` (`src/cluster/shard_map.h`): a mutex and an `alive` flag
that every handler shares by `shared_ptr`.

1. Every handler that runs `this` runs on the home loop and holds the guard from its first line (`hold`); it returns
   at once, naming nothing of the map, when `alive` is false.
2. `end()` clears `alive` under the guard, from any thread: the destructor runs it, and `stop()` runs it early. A
   handler running then ends first; none runs `this` after. Never from inside a handler of the map: the guard is a
   plain mutex, which no hold takes twice (the root, the replies and the timers post their answers, and `asio::post`
   never runs inline), so an end there hangs where it happens.
3. A callback that starts off the home loop (an ask's reply, a found's answer, a served call) names no member: it
   hops to the home loop with the executor and guard it copied, and holds the guard there.
4. `quiesced_` and `inflight_` are the home loop's, read and written only under a hold or by the owner's calls there.

The map's states by row, its events by column:

| State | lookup posted | backoff or found-retry timer | ask reply, found answer (off the loop) | its root's op answers | place or served call posted | quiesce | end (`~ShardMap`, `stop`) |
|---|---|---|---|---|---|---|---|
| live | held in `inflight_`, first try | next try | hops home; next try or answer | answer, or asked again | runs | callers answered unknown; quiesced | ended |
| quiesced | answered unknown at once | the try asks nothing; its answer finds no entry | hops home; no redirect; answer dropped | answer dropped | a place's lookups answer unknown; a served call is answered | - | ended |
| ended | returns at its hold | returns at its hold | hops home, returns at its hold | returns at its hold | returns at its hold | - | no change |

A lookup in flight at `end` without a quiesce is not answered: its caller's bound is the owner's (a closed cluster of
one, at `unbind`, after its drains). A served call the map holds at `end` is not answered either: it ends at its
caller's deadline, or with the transport's stop.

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
at the quiesce), `quiesce_leading` (at the root leader, a lookup whose root op is held answers unknown at the
quiesce) and `destroyed` (a map destroyed off its home loop with a backoff's timer, its root's op, a found's retry, a
found's answer, a place's post, a lookup's post, an ask's reply, a served call's post or a served call's root op
pending: each finds it gone, and a served call ends at its caller's deadline; ASan names a handler that runs it).
`destroyed PART` runs one part alone: `timer`, `root_op`, `found`, `found_answer`, `place`, `lookup`, `ask`,
`served`, `served_op`.
