# log-full-turn: journal

State: blocked on lead: A1 attributes the stall to a follower that never checkpoints, not to the leader's turn; the fix, its test's file set and the quest's premise are the lead's (Blocked on)
Quest: .campaign/xapiand/quests/log-full-turn.md (the lead's; never edit it)

## Doing

- Round 0, attribution (A1), local under quiet light at base 9592ae465 (master 7aa5fb300), build/ in this
  worktree (-G Ninja, ASSERTS=ON). Probe .scratch/xapiand/log-full-turn/probe.py (not committed): a 3-node
  cluster, index /full/ with 1 shard, a 40 MiB streamed blob PUT into the shard's leader over 8 s, then one
  small write. Diagnostic lines (diag.py, applied, run, reverted; the tree is clean) in shard_group.cc's
  checkpoint and propose_entry, and in consensus core.h's `respond` (a refused append, every 64th).

## Next

1. The lead rules on Blocked on; then the lifecycle table (docs/mechanisms/shard-checkpoint.md) for the
   follower's checkpoint trigger, its design check, the A1 process case, the fix, A2's mutant, A3's sweep.

## Blocked on

The lead. A1's attribution refutes the quest's premise (the leader's turn is not in the cycle) and the fix
needs a mechanism and test files outside the file set.

**Attribution (base, logs .scratch/xapiand/log-full-turn/{base,diag,diag-docs}/).**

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

**Options.**

1. Recommended: this quest fixes the cause. A replica that does not lead counts what it applies (bytes and
   entries, on the chore, the leader's L1 measure) and, past half the bound, owes a checkpoint: `modified` set
   and the autocommit scheduled, so commit_group checkpoints in its (free) turn. A mechanism: lifecycle table
   first in docs/mechanisms/shard-checkpoint.md, design check, then code in shard.cc/shard_group.cc. Needs
   tests/cluster/test_cluster_process.py and tests/cluster/CMakeLists.txt in the file set: the stall needs two
   voters, which only the process harness forms (no in-process two-voter shard group exists in tests/). Cases:
   a 40 MiB stream and 40 MiB of documents into a 2-copy shard, then a write in its turn, each read back.
   A3's table still lists every co_await under the turn.
2. Narrow: release or skip the wait under the turn only. Does not end the stall (shown above); not recommended.

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | attribution above (local probe runs, logs in .scratch); no job yet: the test's file is outside the file set |
| A2 | none |
| A3 | none |
| A4 | none |

## Result

None yet.

## Rulings I made

- The attribution probe lives in .scratch (not committed); its diagnostic patch is reverted.
