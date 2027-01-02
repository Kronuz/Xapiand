# The pool's shutdown

`DatabasePool::begin_shutdown` (src/database/pool.cc) ends every open index in this order:

1. The turn. A closer takes the index's turn, so no writer, refresh or chore of the engine runs.
2. The group's catch-up. Under the turn, strata's `group::close` checkpoints until a checkpoint covers the commit
   index (strata group.hh, `close`). It waits on no peer, so it covers what this replica applied of its own
   placements and of a remote leader's appends.
3. `close_group`. The same close refuses proposals, closes the row and idles the group's chore. Under the turn,
   the engine's chores go back to the device chores (`group_chores_off`). No entry applies after it returns.
4. The close chore. With the turn and the pin released, the catalog's shutdown runs `run_close(close_mode::shutdown)`:
   its chore scope (strata catalog_transitions.hh, `run_close`), `commit_blocking`, which commits nothing on a closed
   group, `close_payload`, whose `close_group` is a no-op once the group closed, and the index's close.

## The rule

The shutdown closes a group before the catalog's close chore takes its index's chore bit. The closer
(`ShardEndpoint::close_for_shutdown`) does it under the index's turn. The reason is strata's lease contract
(index.hh, `check_in`): the owner's lease-less reads must not overlap a check-in's chores on another thread. A
group's apply is such a read (`ShardApplication::transaction` reads `find_key` off the lease, on the group's chore).
The close chore's scope is such a check-in. Debug builds catch the overlap in `write_lease::check_read` (owner.hh).
Catching up alone is not enough: at a follower, the remote leader's appends keep arriving until the group closes,
because the transport carries the groups through Stop 3 (manager.cc, `join`).

The closer skips the turn's ack=none barrier (`TurnUse::shutdown`). That barrier is a linearizable read, and at a
leader of several copies it waits for a quorum that may be stopping too. The close's own checkpoints catch up
without a peer. What they do not cover stays in the log, and the next open replays it. That includes an
uncommitted suffix, a checkpoint refused Busy, and a close whose syncs fail.

## No open after the snapshot

Each closer walks one snapshot of its partition, but the catalog takes pins and opens until its own shutdown begins,
after the walk. So no index opens once `begin_shutdown` ran: the pool's `resolve`, the first step of every open (a
new key, a failed key's retry, a reopen after a close), refuses it with `not_available`. That covers each late
opener in one place: a group's frame's wake (`wake_index`), a drop's last open (`end_drop`), and a pin that read
`finished_` just before `finish()` set it.

The check reads `shutdown_` under `shutdown_mtx_`, which `begin_shutdown` holds while it sets it and starts the
closers. The catalog registers a key's slot (state `opening`) before its open runs `resolve`. So an open that passed
the check has its slot in the snapshot, and the closer's resident pin waits for that open's end and then closes its
group: the walk drains the opens in flight without a step of its own.

## Who runs it

`begin_shutdown`'s first call starts one closer thread per catalog partition, detached, and returns. `join` and the
destructor wait on the `Shutdown` state as before, and the destructor also waits for every closer's end
(`Shutdown::closing` at 0) before the catalogs go. Each closer, on a thread of its own:

1. Takes its partition's snapshot and pins every key of it resident (`pin_chore`; a closed key gives an empty pin
   and is skipped).
2. Starts its partition's `catalog.shutdown()`. From then on the catalog takes no pin, and it closes each key once
   its last holder lets go. The closer holds a pin on every key whose group it has not closed, so no close chore
   runs before the key's early close.
3. Runs `close_for_shutdown` for each pinned key under `engine::sync_wait`, then lets go of its pin. A turn that does
   not come within 100 ms (`CLOSE_TURN_TRY`) is asked for again once the other keys had their try, until it comes. So
   a held turn holds back no other key's close, and the catalog's close waits on the holder's pin anyway.

The closers are threads of their own. A closer waits on opens, which run on the transition pool, and on
checkpoints, whose seal builds run on the work pool. On either pool it could starve the work it waits for.

The closers are detached because a stop can end while one runs. When the bound passes or a second signal comes,
`join` returns false and the manager exits 75 (`_Exit`) without destroying the pool, as `shutdown_wait` leaves its
stop thread. A joinable closer that ended by then would be a leaked thread (ThreadSanitizer aborts on it), and a
joinable closer destroyed unjoined is `std::terminate`. A detached one owes nobody a join: what it uses outlives it,
because the process exits or the destructor waits for its end.

A close that throws, whatever it throws, is logged, and the closer goes on to the next key. Such a key is reported
with the failed commits ("its journal replays it at the next open"), once even when the catalog's close reports it
uncommitted too. A stop that gives up at its bound reports what still holds each index (`busy`): the closers' own
pins are left out, so a key waiting for its turn is "pinned" by its turn's holder.

## Lifecycle

The states of one open grouped index: **open** (the group applies), **turned** (the closer holds the turn),
**closed** (`group_closed_`, the group torn down, the pin still held), **closing** (the catalog's `run_close`).

| Event | In state | Who, holding what | Waits on | Woken by | Effect |
|---|---|---|---|---|---|
| The early `close_group` while other pins are live (`group_chores_off`'s swap) | turned | the closer: its chore pin and the turn | the group's loop and chore (close: checkpoints, `close_row`, `leave`, the chore idle) | the close task's end (`run_blocking`) | `group_closed_` set; the engine's chores swap to the device chores and `group_chores_` goes. Safe: every user of the engine's chores holds the turn (writes, `fresh`'s refresh, `check`, `set_metadata`, `settle_merges`, a RESTORE slice's `InlineEngine`), or holds no pin (`commit_blocking`). The other pins' reads (views, `get`, `find_key`, `written_key`, `written_count`, `stats`, `metadata`) take no chores → closed |
| `begin_shutdown`, first call | - | the joiner (`join`, `~DatabasePool`) | nothing | - | detached closer threads start, `Shutdown::closing` set to their count; `join` waits on `Shutdown::cv` |
| The closer's `pin_chore` | open | the closer: nothing | an open in flight (a transition worker) | the open's end | a resident pin, or none for a closed key |
| An open in flight at the closer's snapshot | opening | a transition worker | - | - | it passed `resolve`'s check, so its slot is in the snapshot; the closer's pin below waits for it |
| An open that begins after the closer's snapshot (a wake, `end_drop`, a late pin, a failed key's retry) | free, failed, closing | a transition worker (`resolve`) | - | - | refused `not_available`: the slot fails, its pins get the error, no group opens |
| The closer's `take_turn(TurnUse::shutdown)` | open | the closer: its pin | the turn's holder, `CLOSE_TURN_TRY` a try | the holder's release | → turned; on a timeout the key keeps its pin and its turn is asked for again after the other keys' |
| A local placement (ack=none) applying | open, turned | the group's chore | - | - | applied, then covered by the close's checkpoints; if a checkpoint fails, kept in the log |
| A remote leader's append arrives | open, turned | the group's loop | - | - | applied as above |
| A remote leader's append arrives | closed, closing | the transport | - | - | dropped: the row is closed; its frame calls the wake hook, which `finish()` and the destructor cut (`stop_wakes`) |
| Another pin's `take_turn` | closed | its task | the turn | the closer's release | refused `not_available` ("its group closed") |
| The closer releases the turn and the pin | closed | the closer | - | - | `Turn::release` checks the index in, with no apply left to race it |
| The catalog's `run_close(shutdown)` | closed → closing | a transition worker: the chore bit | - | - | `uncommitted()`, `commit_blocking` (a closed group: returns), `close_payload` (no-op), the index's close; no group thread runs |
| `close_payload` (sweep, bound, replace) | open, no pins | a transition worker | the group's loop and chore | the close's end | the group closes as before, `group_closed_` set |
| A close throws, whatever it throws | turned, closed | the closer: its pin | - | - | logged, the key recorded failed, its pin released; the closer goes on to the next key |
| A closer's thread ends | - | the closer: nothing | - | - | `Shutdown::closing` drops under `Shutdown::mtx`, `cv` notified; `~DatabasePool` waits for 0 after `done`, before the catalogs go |
| The bound passes or a second signal comes (`join` false, manager.cc's abandon) | any | the joiner | - | - | `_Exit(75)` with the pool alive: a closer waiting for a turn and one that ended are both left, detached; nothing joins or destroys them |

## Deadlock check against the journal host's open lock

`Groups::holds` and `delete_group` hold the host's open lock while they wait on a group's loop. The closer adds three
waits: an open in flight, a turn holder, and the group's loop and chore.

1. The closer never takes the open lock. `Groups::closing` takes `serves_mutex_` on the loop, not the open lock
   (docs/mechanisms/shard-checkpoint.md, the rule that nothing on a group loop takes it).
2. Nothing on a loop or a chore waits on the closer. A group's work awaits no turn (shard-checkpoint.md, "Every
   co_await under a shard's turn"). The close's seal builds run on the work pool, which no closer occupies.
3. The closer holds a pin on each key it has not closed yet, and one turn at a time, under one task. A pin waits on
   no other pin, and an open of a key it pins cannot start while it is pinned open. Its turn waits end at
   `CLOSE_TURN_TRY`, so no key waits on another key's turn holder.
4. A turn holder waits on its own group, peers or chores, never on a closer. It needs no open either: one it asks
   for once the shutdown began is refused, not waited on. So the closer's repeated turn wait ends when the holder
   lets go, which the catalog's close waits for too.

The open lock's holders wait only on loops, and no loop waits on a closer, so no cycle forms.

## A deposed turn holder

A write's turn is held across its proposal: `propose_entry` (shard_group.cc) awaits strata's `group::propose`, whose
quorum waiter ends when this replica applies the placement's index. A step-down is no such event, and a leader whose
placement gets no quorum may never see one: both followers down, or a minority partition. So the holder's proposals
carry a token that ends them: `ShardEndpoint::placed_in_turn` (shard.cc) links the holder's token (`turn_cancel_`)
to a deadline at its bound's (`turn_bound_`, set by `take_turn`): the request's deadline, or `unrequested`'s 30 s
from the proposal. strata ends a placed wait at its token with `task::cancelled` (group-propose-wait.md there),
consensus's answer for a proposal whose entry may still commit. The deadline bounds the quorum waits only
(`in_turn_proposer`): an ack=none entry waits for its placement here, which needs no peer, so a chunked command's
abort after its final's wait ended still proposes.

The wait has four ends, and each passes the turn on:

| End | strata's answer | The write answers | The next holder |
|---|---|---|---|
| this replica applies the placement | the verdict | 2xx, or the verdict's refusal | runs at once |
| another term's entry takes the index (truncation) | `superseded` | the refusal (quest superseded-write-503) | runs at once |
| an install's image covers the index unapplied | `compacted` | 504, "The write's outcome is unknown: an install covered its placement" | catches up first (`unapplied_`) |
| the token fires: the deadline, or the request's cancel | `task::cancelled` | 504, "The write's outcome is unknown: its deadline passed" (or "was cancelled") | catches up first (`unapplied_`) |

An unknown outcome is a 504 with no Retry-After (`errc::timeout`; docs/mechanisms/shard-rpc.md): the entry may
commit later, in its own term, so the server never sends the write again, and the client's retry is idempotent by
version. `placed_in_turn` sets `unapplied_` on it, so whoever takes the turn next catches up under its own bound
(`take_turn`'s barrier: the request's deadline, or `NotLeader` at a replica that stepped down).

The stop needs no token of its own: the manager drains HTTP before the pool's closers take the turns, and every
holder's proposal ends by its bound, so a closer's turn comes within one request bound (8 s) of the stop, or 30 s
for work no request waits on, inside the stop's bound (DB_TIMEOUT 30 s + SHUTDOWN_RESERVE 5 s).

The other waits inside a turn end without the leader: `read_applied` (`caught_up`) passes the holder's deadline to
both its quorum probe and its apply wait (`ShardEndpoint::caught_up`); `read_caught_up` (the ready point) is refused
`NotLeader` at step-down; `checkpoint_held`'s flight wait ends when consensus releases its snapshot flights at
step-down; a refresh waits on the group's chore lane, which runs on this replica.

## Tests

- `tests/test_shutdown_applies.cc`: one node in the old crash test's shape. Slice A is checkpointed, then B goes in
  two RESTOREs (B1 applied, B2 placed). The Shard is still pinned when B2's apply begins
  (`ShardApplication::delayed_writes`), and then the power goes or not. The shutdown follows, and every acknowledged
  write reads back after the restart. Each arm runs in a child process, so an owner-check abort is the parent's FAIL
  line. Its late_open arm holds the closer past its snapshot (the pool's `close_step` seam) and opens a key first then.
  The open is refused. Without the refusal the key's group applies B2 while its close chore holds the chore bit.
- `tests/test_shutdown_applies_follower.py`: three nodes. A follower stops while its leader's ack=none RESTOREs keep
  arriving, until 1.5 s past its Stop 3. It exits 0 with no failed assert and no sanitizer report.
- `tests/test_deposed_turn.py`: three nodes; the node leading `dt` is stopped past an election, then resumed
  deposed, and must read every later write within 16 s and stop within 40 s. CASE random does it each round under
  load; CASE install holds the leader's turn on a write past its schema record read while both followers are killed,
  so the write places in the leader's log alone; they restart, elect, commit past it and restart again, each
  closing at a checkpoint that cuts its log, so the deposed node catches up only by an install; the held write
  answers 504 with no Retry-After, "its deadline passed": the node stays stopped past the write's bound, so the
  deadline fires at its resume, before the install. CASE lost_quorum holds the write while both followers are killed
  for good: the write answers 504 "its deadline passed" within its bound, and the stranded node serves and stops.
- `tests/test_deposed_turn_install.cc`: the install's end. Three shard groups in one process over a test network
  that cuts one member off: the cut-off leader places a quorum write, the others elect, commit and checkpoint past
  it, and once healed the cut-off replica installs their image. Its waiter answers `compacted`, and the write answers
  504 "The write's outcome is unknown: an install covered its placement", which carries no Retry-After.
- Their switches: `XAPIAND_GROUP_APPLY_DELAY_US` slows each write's apply on the group's chore (shard_group.cc),
  `XAPIAND_CLOSE_COMMIT_HOLD_MS` holds the close chore's commit inside its chore scope (pool.cc, `h.commit`), and
  `XAPIAND_TURN_HOLD` (a file's path) holds the next group write that finds the file, in its turn before its
  proposal, for `XAPIAND_TURN_HOLD_MS` (2000), and removes the file (shard.cc, `write_document`). It sleeps on its
  host's timer (`engine::sleep_for`): a debug build runs a request on a `Counted` scheduler, which has no task timers.
