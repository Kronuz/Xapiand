> Status: built (quest log-full-turn), design-checked (reviews/log-full-turn-design.md, D1-D8 folded in).
> Proof: `tests/cluster/test_replica_checkpoint.py`.

# Shard checkpoints (how it works)

A checkpoint (`checkpoint()`, src/database/shard_group.cc:867) commits the shard's index at the position its
group applied and cuts the group's retained log there. The log's bound (16 MiB, 65,536 entries) holds at every
replica, so every replica checkpoints once what it applied since its last cut passes half the bound (the owed
checkpoint). The roles that hold a log are the voters and the learners (a joiner): each runs the same group and
application, so the same path. A witness (strata's `witness`, strata witness.hh:20) applies nothing and has no measure.

## Lifecycle

One measure at every role, the leader included: what a replica applied since its last cut, `applied_bytes -
cut_bytes` and `applied_entries - cut_entries` on `LogMeasure`, `ShardGroup`'s base (`log_bytes()`, `log_entries()`).
It replaces the leader's placement count: both measured one log, the placement count at most a window ahead, and only
what applied can be cut. All counters only grow.

One scheduler: the autocommit. `owed` is one flag: the owed checkpoint's autocommit is scheduled or running. The
invariant is `owes()` implies `owed`, and `owed` implies an autocommit that has not ended: the apply that passes half sets
`owed` and fires the autocommit at once (`owe_autocommit`: the debounce's own call, `committer_commit`, posted to the
control loop); only an end of the autocommit or of the open clears it (`settled`), and that end owes it again while
`owes()` holds: on the debounce (`schedule_autocommit`) after a failed attempt, at once otherwise. `owe` never runs the
autocommit on its caller's thread, and once the stop began it schedules nothing (The stop, below). A checkpoint itself
does not touch `owed`. The
leader's in-turn pressure check is not a second scheduler: a writer that holds the turn and leaves a checkpoint owed pays
it before the turn passes on (L1, journal-durability.md "The log's bound"), on the same measure; the autocommit it fired
then finds little fresh to publish.

An end that holds no pin settles through the pool, which lists each open group's measure by key from the open's end
(`measure_open`, before its `settled`) to the close's start (`measure_closed`, first in `close_group`, in
`refuse_opened_group` and in `~ShardEndpoint`): `settled_unpinned` settles a failed attempt on the measure listed, under
the lock that unlisting takes, so a group is never settled once its close began, and a group whose close was refused
(strata's resident pin answers empty on a slot `closing`, catalog_pin.hh:268, and `close_refused` returns the slot with
its group, catalog_transitions.hh:677-683) owes again on the debounce. The listing costs a map node per open group.

No call leaves the listing while `measures_mtx_` is held (design check D14). Under it run only the map's find, emplace
and erase (`measure_open`, `measure_closed`) and `LogMeasure::settle()`, `settled`'s decision on atomics alone
(`settled_unpinned`). It answers whether the measure owes again, and the autocommit, unlocked, schedules that on the
debounce with its own endpoint (the group may be gone by then; a refused `touch` schedules nothing). That re-arm does
not mark the index modified: the next attempt's pinned end, A4 when its `commit` finds nothing modified, marks it with
`owe` if it still owes.

### Every end of the autocommit and of the open

| # | End (src/database/shard.cc) | `settled` call | What schedules the next attempt |
|---|---|---|---|
| A1 | `autocommit`: the test switch's delay (`XAPIAND_AUTOCOMMIT_DELAY_MS`) ends with the server stopping, before any pin | `settled_unpinned(path)`: on the listed measure, `settle()` under the lock | listed and `owes()`: the debounce, scheduled once unlocked (`owe_autocommit`, the autocommit's endpoint). Not listed (the close began): the close's checkpoints cover what applied (group-close.md), and the next open's replay recounts the log and settles at O4 or O5 |
| A2 | `autocommit`: `pin_chore` answers empty: the index not open, its slot `closing`, its open failed (C25), or the test switch `XAPIAND_OWED_PIN_EMPTY_ONCE` | `settled_unpinned(path)`, as A1 | listed (a slot `closing` whose close is refused keeps its group listed): the debounce, and the next pin finds it open. Not listed: as A1 |
| A3 | `autocommit`: pinned, the pool has no journal (`group()` null) | none: no group, no measure, nothing owed | the debounce's own, on the next write |
| A4 | `autocommit`: pinned, `commit` and `settle_merges` end with no error: a checkpoint published, or `commit` returned early (nothing modified, a commit in flight joined or one since covered it) | `group->settled(false)` | `owes()` still (applies during it): the autocommit at once, since a full log brings no further apply |
| A5 | `autocommit`: pinned, the turn did not come (`busy`) | `group->settled(true)` | the debounce; `autocommit_and_rearm` also re-arms a busy index, and the debounce coalesces both by endpoint |
| A6 | `autocommit`: pinned, a non-busy error before the checkpoint (its turn's ack=none barrier refused, review C1; the test switch `XAPIAND_OWED_CHECKPOINT_FAILS_ONCE`) or in it, or in the merges' settle (review C2) | `group->settled(true)` | the debounce: a failure that persists retries once a debounce period. Once the debounce stopped (S1) nothing: `owe(false)` falls back to no commit, so no failure re-arms at once |
| O1 | the open throws before its group is made (the marker not live, state without a marker, no journal for the group, the found's or the group's construction failing) | none: no measure was made | nothing is owed; the next open makes the measure |
| O2 | the open's group fences itself (`group_fenced`): strata tore the group down before its recovery | none: the group is reset unlisted, with nothing applied | nothing is owed; every open refuses the same way |
| O3 | the open throws after the group's recovery and before its listing (the replay, `stored`, the replica list's `listed_live`) | none on this measure: `~ShardEndpoint` finds it unlisted | an autocommit the replay owed waits on `opening`, gets the open's error and ends at A2, not listed; the next open's replay recounts |
| O4 | the open ends at a replica that does not lead (`catch_up`'s `NotLeader` return) | `group_->settled(false)` after `measure_open` | `owes()` (a replay past half): the autocommit at once, on the listed index |
| O5 | the open ends at the leader, its ready point run | `group_->settled(false)`, as O4 | as O4 |
| O6 | the open refuses its opened group (damaged, a catch-up that throws: `refuse_opened_group`) | the settle at O4's place ran; `measure_closed` unlists before the group closes | the autocommit that settle fired ends at A2, not listed; the next open recounts |

### The stop

`owe(false)` is the re-arm of A5, A6 (`settled(true)`); `owe(true)` that of an apply past half, A4, O4 and O5; the
unpinned re-arm is A1's and A2's. The close checkpoints what applied (group-close.md), so a refusal ends each
(Debounce's contract, control_plane.h:223-224).

| # | Event (manager.cc `join`) | `owe(false)` | `owe(true)` | unpinned end (A1, A2) |
|---|---|---|---|---|
| S1 | Stop 2 stops the debounce (`autocommits->stop()`): its waiting calls end unfired, later `touch`es answer false | `touch` refused: nothing | posted to the control loop, which S2's drain runs; its end re-arms at once only while applies outrun its checkpoint | `settle()` under the lock, then the refused `touch`: nothing |
| S2 | Stop 2's drains run the control loop until no detached or autocommit task runs, or the deadline | as S1 | as S1; a task left at the deadline leaves the loop abandoned (manager.cc:1610) | as S1 |
| S3 | `set_control(nullptr)`: no control loop; the loop's scheduler closes and destroys what did not run | as S1 | `post_detached` refused: nothing, never run inline on the applying chore | as S1 |
| S4 | Stop 3 closes every index (`finish`): `close_group` unlists first, then the close's checkpoints | as S1 | as S3: an apply past half during a close owes nothing | not listed: nothing |

An autocommit destroyed unrun at S3 leaves `owed` set on a group that closes: nothing reads it again.
test_log_full_turn's `test_the_listing_calls_nothing_under_its_lock` lists a measure whose `owe` re-enters the listing
and settles it on a thread joined with a timeout.

test_shard_group's `test_an_owed_checkpoint_stays_scheduled` checks each `settled` value: owed once at half, again on
the debounce after a failure, at once after an end past half, nothing under half. The cluster test's `failed` case is
A6's end and its `unpinned` case A2's (Proof).

### What moves the measure

| Event | Where | Bumps | Watches, then | `owes()` after |
|---|---|---|---|---|
| an entry applies (`ShardApplication::advance`), any kind, the open's replay included | the group's chore, any replica, no turn | `applied_bytes` by its payload, `applied_entries` by 1, `peak_bytes` | past half of either bound and `owed` clear: sets `owed`; `owe` sets `modified`, `applied_` and posts the autocommit; never awaits | true |
| a writer in the turn proposes (the leader) | the loop, then the caller | nothing | `owes()` after its answer: the checkpoint in its turn (L1) | false after it, unless applies past half came during it |
| the owed autocommit runs | a pinned chore task (`pin_chore`) | nothing | `commit(..., TurnUse::chore)`: takes the turn (`turn_timeout`; at a replica that does not lead, no ack=none barrier: D1), `commit_group` checkpoints; its end is A4-A6 | true |
| a checkpoint captures | the chore (strata capture_work, group.hh:1331) | reads `applied_*` before the capture | | unchanged |
| a checkpoint publishes | the loop, then the chore | raises `cut_*` to what was read before the capture, never lowers | `on_checkpoint` on the chore, still in the turn; `owed` stands | false unless applies past half came during it |
| a checkpoint fails in another caller (a pressure or full-log one in the turn, a COMMIT, a FLUSH) | the caller | nothing | `owed` stands: the autocommit that set it is scheduled or running, and its own end decides | true |
| an install activates (D209) | the chore | nothing | the log restarts at the install's boundary; the measure overcounts, so the next apply owes a checkpoint that publishes nothing fresh (group.hh:1460) and raises the cut | true at worst, once |
| the leader changes, mid-checkpoint or not | the loop | nothing | the checkpoint is role-free (below); `owed` and the task stand | unchanged |
| the index reopens (restart, wake) | the open | counters start at 0 | the replay applies the retained suffix through `advance`, so the measure is what the log holds; the open ends at O1-O6 | true when the log was past half |
| the group closes | the catalog's close chore (`close_group`) | nothing | unlists the measure, then the close's own checkpoints (group-close.md); an autocommit still pending ends at A2, not listed. The close notes the measure from the closing thread (`log_bytes`, `log_entries`, `peak_bytes`: atomics, no hop) | true or false; nothing schedules it here: the next open recounts |

`owes()` is `log_bytes() >= bound_bytes / 2 || log_entries() >= LOG_ENTRIES / 2`.

## When a replica owes a checkpoint

Past half the bound of what it applied, by bytes (the entries' payloads, as consensus charges them:
retained_log.h:164) or by entries. It counts at apply, on the chore, because a checkpoint cuts only what applied
(consensus core.h:1035, `through <= applied_`), and because every entry kind reaches `advance` (strata
group.hh:1114-1145, a replay's too). What it received and has not applied is at most consensus's window
(`Flow::window_bytes`, 4 MiB, types.h:131) uncommitted, plus committed entries its chore still applies, which
count once applied and need no new append to be cut.

The other half is headroom, and it is needed: a cut retires stepwise (`charged_bytes` holds the cut until each
step retires about a command's worth), so appends that arrive during the checkpoint and its retirement fit. A
replica that fills anyway refuses appends (core.h:1701-1712) until its own cut retires, a wait on itself and never on
the leader. At the leader it also checkpoints an upload's chunks (pinned, no pressure checkpoint) at half instead of at
a full log.

The trigger never awaits on the chore: it fires the autocommit. That task takes the turn the usual way, so the owed checkpoint is
ordered with the replica's other users like any commit (a checkpoint runs only for a pinned task in the turn,
journal-durability.md "Who writes the index").

## What a follower's cut cuts

Its own retained log through its applied position, which is at or below its commit index (core.h:1032-1045): a
checkpoint past `applied_` or with `applied_ > commit` is `InvalidCheckpoint`. The log keeps every entry after the cut
(core.h:1046-1062). So the cut drops only committed, applied entries, never an uncommitted suffix the leader may
overwrite, and nothing the leader needs: the leader replicates from its own log or bundle, never the follower's.

| A follower that | After its cut |
|---|---|
| lags (the leader resends from below the cut: a lost ack, a retry) | it answers the append with its base as `compacted` (core.h:1659-1660); the leader moves `next` past it (core.h:1790-1797) and sends from there: nothing is lost, it held those entries |
| lags behind the leader's base | the leader installs its bundle (strata group.hh:548-556, 611-621); the follower's cut changes nothing in that path |
| is installing a snapshot | consensus refuses the checkpoint `Busy` while an install is pending (core.h:1033); an install that lands during the seal voids it (group.hh:1407, D209): nothing publishes, the cut is raised over an empty measure |
| becomes leader with a full log | with an old-term suffix above its commit, its NoOp is deferred and the ready point's read is refused `NotReady` (core.h:1292-1295, 1943-1944), so a write answers 503 before it proposes; its owed autocommit cuts the log (at most a window of it is uncommitted, so `owes()` holds), and the next write proposes; laggers below its new base are installed from its bundle, as for any leader's cut |

No library change is needed: consensus's checkpoint is role-free (`checkpoint_rejection` names no role; its one leader
case, a `Sending` flight's bundle, core.h:1042, is the existing Busy wait, group.hh:1474-1492), and strata's checkpoint
captures at the applied position on any replica (group.hh:1331-1345, 438-441).

## A leadership change, a restart

- **Mid-checkpoint.** The capture, the syncs, the commit and the publication run on the chore and the loop, none
  on the role. A leader that lost its lead finishes and cuts its log at or below the commit; a follower that won it
  finishes the same way, and its publication waits behind its own install flight only if it already began one.
- **Restart.** The measure is not persisted: the open's replay recounts the suffix past the last checkpoint, which is
  exactly what the log holds. A crash mid-checkpoint leaves the last published bundle and the whole log; the replay
  owes the checkpoint again.

## Why on_checkpoint's refresh stays under the turn

`on_checkpoint` (`engine::strata::Shard::checkpointed`, src/engine/strata/shard.cc:1093) is a writer call: it clears the
commit's `pending` and refreshes the view. The turn orders the host's users of the index: its holder may read outside a
view (prepare's `find_key`, the buffers), which no writer call may overlap (journal-durability.md, "Who writes the
index"). The checkpoint runs in the turn, so its refresh does, before the turn passes on; released before it, the next
holder's reads could overlap the refresh.

It stays under the turn but leaves `read_applied`. Today it runs as `read_applied`'s function (shard_group.cc:880-882),
a linearizable read: at the leader a quorum probe (consensus core.h:1276), at a follower a read forwarded to the leader
(core.h:1267). That is the A1 cycle: the leader's checkpoint, in its turn, waits for a probe that a full follower never
acknowledges (core.h:1784, a refused append acknowledges no probe). The refresh needs only the chore, between two
items: it runs there through a hop to `ShardGroup::chore()`, the scheduler the engine's chores already run on. The hop
is made on the group's loop, so `ShardGroup::chore()` answers the scheduler read at the open and takes no lock:
`Groups::chore(id)` takes the host's open lock, which `Groups::holds` and `delete_group` hold while they wait on that
loop (an index's open or drop), and read there the loop would wait for the thread that waits for it, stopping every
group of the node (`test_a_checkpoint_takes_no_host_lock_on_the_loop`). A checkpoint then waits on no peer, and a
follower's checkpoint works with no leader.

Leaving `read_applied` drops two things. Its read barrier (the refresh ran once this replica applied through the
leader's commit index) is not needed: `Shard::checkpointed` clears `pending` and refreshes to what applied, on the
chore, serialized with `advance`. Its damage guard (group.hh:410, 414-422) is gone too: a refresh that meets damaged
bytes reaches `commit_group` as a plain error instead of marking the replica damaged, as the engine's other group
chores already do (shard_group.cc's `GroupChores::run`).

## Every co_await under a shard's turn

The lock order is turn, then the group (loop, chore, peers). Nothing the group runs awaits a turn: the chore's items
and `advance` are synchronous, and the loop runs consensus. One task holds one index's turn at most (pool.cc:386). So no
await below can need the turn it is under; each needs the group, the engine's chores on the group's chore, or a peer's
progress, which needs that peer's own turn at most (its owed checkpoint), never this one.

| Site | Awaits | Why it cannot need this turn |
|---|---|---|
| shard_group.cc:870, 888, 1007, 1040, 1047, 1049, 1072, 1081, 1092, 1094, 1103, 1114, 1127, 1135, 807 | `schedule_on` the loop or home | a scheduler hop |
| shard_group.cc:876 `group.checkpoint()` | strata's checkpoint: chore items, the seal's builds, consensus's publication | the chore, a work pool, the loop; a Busy wait on this leader's own install flight |
| shard_group.cc:881 `read_applied` for `on_checkpoint` (moves to the chore hop) | today: a linearizable read | the read needs a quorum's probe acknowledgements, each a peer's log room: the peer's owed checkpoint, in the peer's turn |
| shard_group.cc:794 `read_applied` (`read_caught_up`, the ready point) | a linearizable read, then `at` on the chore | as above; at a replica that does not lead it is forwarded and answered by the leader, or refused `NotLeader` |
| shard_group.cc:823 `propose` (aborts, `ack::none`) | the placement | the loop; a full log refuses it, caught and retired by the next term |
| shard_group.cc:1022 `group.propose` | the placement, at `quorum` this replica's apply | the loop and the chore; `quorum` needs a quorum's acks (peers' log room, their own turns) |
| shard_group.cc:1042 `checkpoint()` (in turn) or `checkpoint_in_turn()` (pinned) | a checkpoint | `in_turn` calls `checkpoint()` directly, never taking the turn; only a pinned proposer, which holds none, takes it (T1) |
| shard_group.cc:1057 the pressure `checkpoint()` | a checkpoint | as shard_group.cc:876 |
| shard_group.cc:1075 `read_applied` (`caught_up`) | a linearizable read | as shard_group.cc:794 |
| shard.cc:428, 1844 `leadership()` | a read on the loop | the loop |
| shard.cc:440 `ready_point()` | shard_group.cc:1099 | as its rows |
| shard.cc:903, 936, 957, 984 `commit_group` / `checkpoint()` | a checkpoint | as shard_group.cc:876 |
| shard.cc:977, 985, 1586, 1641, 1758, 1815 `index_chores().run`, `chores.run` | an engine chore | the group's chore (GroupChores), between its items; an inline chore runs on this task |
| shard.cc:1004, 1006, 1152, 1153, 1159, 1369, 1386, 1403, 1555, 2210-2282 engine calls (`set_metadata`, `commit`, `prepare`, `apply`, spelling, `written_key`, `written_count`, `check`) | the engine through its chores | as above: the engine holds no turn and its chores never take one |
| shard.cc:1042, 1055, 1174, 1367, 1897 `propose`, `propose_command`, `propose_upload_final`, `propose_entry` | proposals (handler.h:397-466) | as shard_group.cc:1022 and 1042 |
| shard.cc:1147, 1256, 1355, 1529, 1540, 1550, 1659 `ensure_ready()` | the ready point, once per term | as shard.cc:428 and 440 |
| shard.cc:1210, 1241, 1297, 1321, 1341, 2210-2282 `do_*`, `write_document` | the rows above | composed of them |
| shard.cc:1801 `task::when_all(encodes)` | a RESTORE slice's encodes | the group's chores, as above |
| pool.cc:414 `caught_up()` in `take_turn`, after an ack=none write (`unapplied_`) | a linearizable read | at the leader as shard_group.cc:1075. The autocommit's turn (`TurnUse::chore`: its `commit` and `settle_merges`) at a replica that does not lead skips it (D1), noting the precondition first (`takes its autocommit's turn with an ack=none write unapplied`): `unapplied_` outlives a lost lead, and there the read is forwarded (core.h:1267), refused `NotLeader` with no leader (core.h:1440), or needs the new leader's quorum probe, which needs this replica's log room, which only this checkpoint gives. The autocommit serves no read, prepares nothing and answers no request; `unapplied_` stays for the next holder. Every other turn takes it at every role (D12): a request's COMMIT or FLUSH, a pinned proposer's `checkpoint_in_turn`; a request's commit joins no flight whose turn skipped it (`CommitFlight::skipped`, shard.cc `commit`; the moved case's second FLUSH, during a flight held by `XAPIAND_SKIPPED_FLIGHT_HOLD_MS`, design check D15). A refusal is noted (`could not apply an ack=none write before its turn`) and fails the holder |
| pool.cc:408 `leadership()` in `take_turn`, the autocommit's turn after an ack=none write | a read on the loop | the loop |
| pool.cc:443 the refresh in `fresh` | an engine refresh | an engine chore |

The awaits a turn's holder makes that wait on peers are the quorum ones: a placement at `quorum` and the linearizable
reads. They end once each peer has log room, which its own owed checkpoint gives with no help from this replica.
`commit()`'s `joined->done` (shard.cc:879) and `take_turn` itself are before the turn.

## Proof

`tests/cluster/test_replica_checkpoint.py`: three nodes, one shard at two copies, both voters; 40 MiB (2.5 times the
bound) of documents written in turn at quorum, each answered within the request's budget, and a 40 MiB blob streamed
in 4 s (the test's fastest upload), answered within the budget of its body's end, each followed by a write served in
its turn and read back at both copies. At that rate a follower may refuse appends for capacity: its peak is half the
bound plus the rate times its checkpoint's latency (about 12.6 MB at 10 MiB/s against the bound less the window,
12 MiB). A quorum write waits for the follower's acknowledgment, so writes answered within the budget show that every
refusal ended within it; the follower's peak is printed. Once the nodes stop, each copy's close notice
(`close_group`, shard.cc) gives its measure: at most half the bound plus the window applied past its last checkpoint. The
peak is Xapiand's measure, not consensus's charged bytes: a cut's stepwise retirement (about a command per step) is
outside it.

Its `moved` case is D1's and D12's: one shard at three copies; a RESTORE at ack=none whose last entry's apply passes
half the bound at the leader A, so no proposal in the turn pays it and the owed checkpoint is left to the autocommit;
A stopped until the others elect and a write lands there; A resumed, following the new leader, then the others
stopped. A FLUSH at A (a request's commit: a COMMIT is relayed to the leader, so a FLUSH is the request that commits
at a replica that does not lead) keeps the barrier: it is refused (`could not apply an ack=none write before its
turn`) and checkpoints nothing. Then A's autocommit notes its turn's precondition (`takes its autocommit's turn with
an ack=none write unapplied, at a replica that does not lead`), present with and without D1, and its owed checkpoint
completes alone, its notice naming the skipped barrier (`checkpointed what it owed: ... its ack=none barrier
skipped`); its close notes its log cut. That checkpoint's flight is held 5 s first (`XAPIAND_SKIPPED_FLIGHT_HOLD_MS`,
shard.cc `commit`), and a second FLUSH sent meanwhile does not join it: it waits for its own turn, whose barrier
refuses it (design check D15). Without D1 the turn's barrier is refused with no leader (`consensus call
rejected`): the case fails on the owed checkpoint's completion. Nothing may take a turn at A while a leader is up, or
its barrier clears `unapplied_` and D1's path is not reached: the test switch `XAPIAND_AUTOCOMMIT_DELAY_MS` (shard.cc
`autocommit`) delays every autocommit, and the write that moves the lead waits until the others note A down, since
one forwarded to A before (its shard rpc `timed_out`) stays in A's socket and is served at A's resume. A later forward
can still reach A, so an attempt whose FLUSH or autocommit finds nothing unapplied (a checkpoint that neither took nor skipped
the barrier), or whose autocommit comes before the FLUSH's refusal (design check D16), proves nothing and runs again in a new cluster, five at most, and five such fail the case. The case reads A's log from before
A's stop, so no owed checkpoint can end unseen.

Its `failed` case is review C1's: A2's cases, the stream first (it makes no merges, whose commit would pay an owed
checkpoint anyway), with the test switch `XAPIAND_OWED_CHECKPOINT_FAILS_ONCE` (shard.cc `commit`): the first owed
checkpoint's turn at each node fails once with a non-busy error, as a barrier refused on a lost lead does (end A6).
The follower's failed end owes the checkpoint again on the debounce, and every A2 check holds; without that, its
`owed` stays set with nothing scheduled and its log fills (A1's stall).

Its `unpinned` case is design check D9's: A2's stream case with the test switch `XAPIAND_OWED_PIN_EMPTY_ONCE`
(shard.cc `autocommit`): the first owed autocommit's pin at each node answers empty once, as a resident pin on a slot
`closing` does before its close is refused (end A2). The end settles the attempt as failed on the group the pool
still lists, which owes it again on the debounce; without that, the follower's `owed` stays set with nothing scheduled
and its log fills.

A replica notes each owed checkpoint (`owes a checkpoint`) and the autocommit that pays it.
