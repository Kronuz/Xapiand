# log-full-turn: journal

State: blocked on lead: design check of the replica checkpoint table (A1 job 261224-120838-2c3b0a queued)
Quest: .campaign/xapiand/quests/log-full-turn.md (the lead's; never edit it)

## Doing

- Round 1 (design, A1's test), at base 9592ae465: docs/mechanisms/shard-checkpoint.md (A3's lifecycle table) and
  tests/cluster/test_replica_checkpoint.py (A1). No fix code: the table is design-checked first.

## Next

1. The lead's design check of docs/mechanisms/shard-checkpoint.md (the `design` lens).
2. Then the fix: `ShardApplication::advance` counts applied bytes and entries; past half, `owed` set, `modified`
   and `applied_` raised, the owed task spawned (pin_chore, commit in its turn); checkpoint() raises
   `cut_applied_*` and runs `on_checkpoint` through the chore hop (GroupChores::within), not `read_applied`;
   the open's end checks `owes()`; a failed owed checkpoint retries through schedule_autocommit while `owes()`.
3. A2: the same test passes at the fix; a mutant that never owes a checkpoint at a replica that does not lead
   fails it (`--fails-without`); the log-bound check (each replica's log under its bound) added with the fix
   through a count the fix exposes. A4: build-test ASSERTS=ON and TSan on the touched tests.

## Blocked on

The lead: design check of the replica checkpoint table (docs/mechanisms/shard-checkpoint.md). Two choices in it
to rule on, both inside the quest's scope as I read it:

1. Recommended: `on_checkpoint` leaves `read_applied` for the chore hop, still in the turn. `read_applied` is a
   linearizable read (a quorum probe at the leader, a forwarded read at a follower): it makes every checkpoint wait
   on a peer, which is A1's cycle, and makes a follower's checkpoint need a leader. The refresh needs only the chore.
2. The measure counts at apply on every replica (one role-free trigger) beside the leader's placement trigger,
   which stays as it is; at the leader it also checkpoints an upload's chunks at half instead of at a full log.

No library change is needed (the table's "What a follower's cut cuts": consensus's checkpoint is role-free,
core.h:1032-1062; strata captures at the applied position on any replica, group.hh:1331-1345).

## Attribution (A1, round 0)


| Run | Result |
|---|---|
| 1 copy, 40 MiB stream | 204 in 8.1 s; next write 204 in 0.0 s |
| 2 copies, 40 MiB stream | stalls at 22.2 MiB sent (23,265,280 B): client timeout at 132 s; next write 503 "its turn did not come in time" at 30 s (the F4 symptom) |
| 2 copies, 40 MiB stream, diag | same stall; the follower node2 refuses every append from entry 18 on: `base=0 last=17 commit=17 applied=17 log_bytes=15728829`, `probe=83` (321+ refusals); the leader's LogFull checkpoint publishes through 17 in 65 ms, then `read_applied` never returns |
| 2 copies, 192 KiB random documents in turn at quorum, diag | the same stall with no upload and no LogFull: the follower refuses entry 46 at `log_bytes=16439264`, `base=0`; the leader's pressure checkpoint published through 24; the next document write times out (60 s) |

What `read_applied(on_checkpoint)` (shard_group.cc:881) waits for: strata's `read_applied`
(strata 153f0d02 include/strata/group/group.hh:411) awaits consensus's `Driver::read`, a linearizable read.
consensus bc89f1a core.h:1276 `admit_read` sends a correlated quorum probe on the next append to each voter;
`ready_reads` (:2072) answers only once a quorum acknowledged it. The follower's log holds its whole history
(`base=0`), so it refuses the append that carries the probe for capacity (core.h:1701, the retention check
against the 16 MiB bound), and a refused append acknowledges no probe (core.h:1784, the failure branch of
`receive_answer`, which never calls `acknowledge_read` :1821) and is retried each `rpc_timeout`. The read waits
until the follower's log is cut, and only the follower's own checkpoint cuts it.

Why that never comes: Xapiand starts no checkpoint at a replica that does not lead. A checkpoint runs only for a
pinned task in the turn (docs/mechanisms/journal-durability.md:238): the leader's writes in turn (pressure,
LogFull), a COMMIT, or the autocommit's commit_group (shard.cc:884), which runs only when `modified`
(shard.cc:770-776). At a follower nothing sets it: its applies reach `app.applied` (shard.cc:585,
`applied_by_group`, marks the engine's view) and only `app.freed` (shard.cc:586-591, an abort or an old term's
open command) raises `modified`. So past 16 MiB applied, every replicated shard stalls: the follower refuses all
appends, the commit index stops, quorum writes and linearizable reads wait forever, and an upload's chunks
(ack=none) fill the leader's log to LogFull.

The leader's turn is not in the cycle: the follower's turn is free, and nothing the leader awaits needs the
leader's turn. Holding it only spreads the stall to the next writer (the 503). Releasing it before the read (the
quest's option) would not end the stall, and is unsafe: `on_checkpoint` (`Shard::checkpointed`, a refresh) is a
writer call that must not overlap the turn holder's lease-less reads (journal-durability.md "Who writes the
index"). Not prospect's or consensus's defect: the read and the refusal behave as their contracts say; the
missing piece is Xapiand's follower checkpoint.


## Evidence

| Criterion | Evidence |
|---|---|
| A1 | attribution above (round 0, logs in .scratch/xapiand/log-full-turn/{base,diag,diag-docs}/); the test at base, local (run3, logs .scratch/xapiand/log-full-turn/a1/): 6 checks FAILED, as the stall predicts: document 43 of 160 (10 MiB) times out at 30 s, the next write 503 "its turn did not come in time", the follower misses the last acknowledged document (404), the stream times out at 33,685,504 bytes sent and the next write 503; job 261224-120838-2c3b0a (`--fails-without`, at 09a0c6140, the test with no fix; pending) |
| A2 | none (the fix waits on the design check) |
| A3 | [artifact] docs/mechanisms/shard-checkpoint.md, the lifecycle table first; design check pending |
| A4 | none |

## Result

- docs/mechanisms/shard-checkpoint.md: the replica checkpoint's lifecycle, the follower's cut, leadership and
  restart, on_checkpoint under the turn, every co_await under a shard's turn.
- tests/cluster/test_replica_checkpoint.py: A1's test (3 nodes, one shard at two copies, 40 MiB of documents and a
  40 MiB stream, the next write in its turn, read back at both copies, deadlines).

## Rulings I made

- Seen once (run2, not this quest's): a fresh index's leader answered its own 40 MiB stream 503 `shard rpc: not_leader: 3`
  naming itself, 8 s in, with Retry-After 1, right after its ready point. The test now lands a write at the leader
  before its bulk writes. For the lead to file if it matters (routing of a fresh lead's own write).

- The attribution probe lives in .scratch (not committed); its diagnostic patch is reverted, and build/ was rebuilt
  at base before the A1 run.
- The threshold counts what a replica applied, not what it received: a checkpoint cuts only what applied
  (consensus core.h:1035), and every entry kind reaches `advance` (strata group.hh:1114-1145).
- The test runs both cases in one cluster on two indexes (independent groups), so it runs once under 30 minutes;
  its whole-run deadline is 20 minutes (SIGALRM), every call has its own.
